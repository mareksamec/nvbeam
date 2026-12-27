#include "switcher.h"
#include "fuzzy.h"
#include "pathindex.h"
#include "pathinput.h"
#include <algorithm>
#include <QAction>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProcess>
#include <QThread>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace {

/// Best score for an item: its label counts double (matching the project or
/// file name should beat matching somewhere in a long path).
int itemScore(const QString &query, const SwitcherItem &item)
{
    const int labelScore = fuzzyScore(query, item.label);
    const int pathScore = fuzzyScore(query, item.path);
    return qMax(labelScore >= 0 ? labelScore * 2 : -1, pathScore);
}

/// Folder/File switcher item for an existing filesystem path. Kind follows
/// what is on disk, so MainWindow opens a directory as a project directory and
/// a file as a file.
SwitcherItem itemForPath(const QFileInfo &info)
{
    SwitcherItem item;
    item.kind = info.isDir() ? SwitcherItem::Folder : SwitcherItem::File;
    item.label = info.fileName();
    item.path = info.absoluteFilePath();
    return item;
}

/// Row marker. A project pinned from here is hollow, a project declared in
/// nvbeam.toml is filled: only the hollow ones can be unpinned with Ctrl+P.
QChar itemGlyph(const SwitcherItem &item)
{
    switch (item.kind) {
    case SwitcherItem::Project: return item.pinned ? QChar(u'◇') : QChar(u'◆');
    case SwitcherItem::Folder:  return QChar(u'▸');
    case SwitcherItem::File:    return QChar(u'·');
    case SwitcherItem::CreateFolder: return QChar(u'+');
    }
    return QChar(u' ');
}

constexpr int kMaxVisibleRows = 12;
/// How long a pin message stays in the footer before the hints return.
constexpr int kStatusMs = 2500;
/// Rows built per directory in path mode. Only the ones that survive the
/// fragment match and the score sort are counted, so this caps widget work,
/// not the directory read itself.
constexpr int kMaxPathEntries = 200;
/// Fragment length at which path mode searches the whole tree below the
/// listed directory instead of the directory alone. Shorter keeps the plain
/// listing, so browsing one folder at a time works as before.
constexpr int kRecursiveMinChars = 2;

/// Input button icons: drawn in a kIconUnits x kIconUnits box, rendered at
/// these device pixel ratios so they stay sharp on HiDPI screens.
constexpr int kIconUnits = 16;
constexpr qreal kIconStroke = 1.3;
constexpr int kIconScales[] = {1, 2, 3};

/// An input button icon in the theme's text colour, drawn by `draw` with a
/// round-capped pen and no brush. Painted rather than shipped as a file: it
/// follows the theme (light and dark) and needs neither Qt6::Svg nor an icon
/// theme, which BSD and Windows lack.
template<typename Draw>
QIcon paintedIcon(const QColor &color, Draw draw)
{
    QIcon icon;
    for (const int scale : kIconScales) {
        QPixmap pix(kIconUnits * scale, kIconUnits * scale);
        pix.setDevicePixelRatio(scale);
        pix.fill(Qt::transparent);

        QPainter p(&pix);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPen pen(color, kIconStroke);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        draw(p);
        p.end();

        icon.addPixmap(pix);
    }
    return icon;
}

/// New-folder button: a folder outline with a "+" inside.
QIcon newFolderIcon(const QColor &color)
{
    return paintedIcon(color, [](QPainter &p) {
        // Folder: tab on the top left, body below it.
        QPainterPath folder;
        folder.moveTo(1.5, 3.5);
        folder.lineTo(6.0, 3.5);
        folder.lineTo(7.5, 5.0);
        folder.lineTo(14.5, 5.0);
        folder.lineTo(14.5, 13.5);
        folder.lineTo(1.5, 13.5);
        folder.closeSubpath();
        p.drawPath(folder);

        // Plus, centered in the body.
        p.drawLine(QPointF(8.0, 7.0), QPointF(8.0, 11.5));
        p.drawLine(QPointF(5.75, 9.25), QPointF(10.25, 9.25));
    });
}

/// Browse button: the rows of a detailed file list, a dot and a line each.
QIcon browseIcon(const QColor &color)
{
    return paintedIcon(color, [](QPainter &p) {
        for (const qreal y : {4.0, 8.0, 12.0}) {
            p.drawPoint(QPointF(2.5, y));
            p.drawLine(QPointF(5.5, y), QPointF(13.5, y));
        }
    });
}

/// Where KDE keeps the Places panel shared by Dolphin and the file dialogs.
QString userPlacesFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
        + QStringLiteral("/user-places.xbel");
}

/// Sidebar of Qt's own file dialog, for when no platform dialog replaces it:
/// the usual folders, then the user's Dolphin bookmarks. Native dialogs
/// ignore it and show their own Places.
QList<QUrl> fallbackSidebarUrls()
{
    QStringList dirs;
    for (const auto location : {QStandardPaths::HomeLocation, QStandardPaths::DesktopLocation,
                                QStandardPaths::DocumentsLocation,
                                QStandardPaths::DownloadLocation}) {
        const QString dir = QStandardPaths::writableLocation(location);
        if (!dir.isEmpty() && QFileInfo(dir).isDir() && !dirs.contains(dir))
            dirs << dir;
    }
    for (const QString &dir : placesFromXbel(userPlacesFile())) {
        if (!dirs.contains(dir))
            dirs << dir;
    }
    QList<QUrl> urls;
    for (const QString &dir : dirs)
        urls << QUrl::fromLocalFile(dir);
    return urls;
}

} // namespace

SwitcherWidget::SwitcherWidget(const Theme &theme, QWidget *parent)
    : QFrame(parent)
{
    setObjectName("nbSwitcher");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    m_input = new QLineEdit(this);
    m_input->setPlaceholderText(QStringLiteral("Search projects and recent files…"));
    m_input->installEventFilter(this);
    layout->addWidget(m_input);

    // Folder button at the right edge of the input. QLineEdit's action buttons
    // take no focus, so a click keeps focus in the input and does not trip the
    // focus-loss dismiss below.
    m_newFolderAction = m_input->addAction(QIcon(), QLineEdit::TrailingPosition);
    m_newFolderAction->setToolTip(QStringLiteral("New folder (Ctrl+N)"));
    connect(m_newFolderAction, &QAction::triggered, this, &SwitcherWidget::newFolder);
    // Browse button next to it: the file dialog (Ctrl+O). Folders have their
    // own key (Ctrl+Shift+O), since one native dialog cannot pick both.
    m_browseAction = m_input->addAction(QIcon(), QLineEdit::TrailingPosition);
    m_browseAction->setToolTip(QStringLiteral("Browse files (Ctrl+O) · folders (Ctrl+Shift+O)"));
    connect(m_browseAction, &QAction::triggered, this, [this]() { browse(false); });

    m_list = new QListWidget(this);
    // Focus stays in the line edit; clicks on items still select and activate,
    // and they must not steal focus (focus loss dismisses the switcher).
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
        selectCurrent();
    });
    layout->addWidget(m_list);

    // Footer: the keys that are not discoverable from the input line, and
    // where a pin reports what it did.
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("nbSwitcherStatus"));
    layout->addWidget(m_status);

    // A pin message reverts to the key hints on its own; the switcher is
    // usually gone before it fires, which is why it is single-shot and not a
    // state the list has to carry.
    m_statusTimer = new QTimer(this);
    m_statusTimer->setSingleShot(true);
    m_statusTimer->setInterval(kStatusMs);
    connect(m_statusTimer, &QTimer::timeout, this, [this]() { setStatus(); });

    connect(m_input, &QLineEdit::textChanged, this, &SwitcherWidget::refilter);

    setTheme(theme);

    parent->installEventFilter(this); // recenter on parent resizes
    hide();
}

void SwitcherWidget::setTheme(const Theme &theme)
{
    setStyleSheet(QStringLiteral(
        "QFrame#nbSwitcher { background: %2; border: 1px solid %5; border-radius: 6px; }"
        "QLineEdit { background: %3; color: %4; border: 1px solid %5; "
        "border-radius: 4px; padding: 6px 8px; font-size: 12pt; }"
        "QLineEdit:focus { border-color: %1; }"
        "QListWidget { background: transparent; color: %6; border: none; font-size: 10pt; }"
        "QListWidget::item { padding: 5px 8px; border-radius: 4px; }"
        "QListWidget::item:selected { background: %7; color: %1; }"
        "QLabel#nbSwitcherStatus { color: %8; font-size: 9pt; }")
            .arg(theme.accent.name(), theme.background.name(), theme.surface.name(),
                 theme.text.name(), theme.border.name(), theme.subtext.name(),
                 theme.selection.name(), theme.dim.name()));
    m_newFolderAction->setIcon(newFolderIcon(theme.subtext));
    m_browseAction->setIcon(browseIcon(theme.subtext));
}

void SwitcherWidget::open(const QList<SwitcherItem> &items, const QString &baseDir)
{
    openInMode(items, baseDir, Mode::Projects);
}

void SwitcherWidget::openPath(const QList<SwitcherItem> &items, const QString &baseDir)
{
    openInMode(items, baseDir, Mode::Path);
}

void SwitcherWidget::openInMode(const QList<SwitcherItem> &items, const QString &baseDir, Mode mode)
{
    m_items = items;
    m_baseDir = baseDir.isEmpty() ? QDir::homePath() : baseDir;
    resetPathIndexes();   // the tree may have changed since the last opening
    // Always reopen fresh: setMode() replaces the text (empty in project
    // mode, the base directory in path mode) and refilters, including the
    // already-empty case that textChanged would not cover.
    setMode(mode);
    recenter();
    show();
    raise();
    m_input->setFocus();
}

void SwitcherWidget::setItems(const QList<SwitcherItem> &items)
{
    const int row = m_list->currentRow();
    m_items = items;
    // Project mode reads m_items directly; path mode's candidates come from
    // the filesystem, so only the pinned marks its rows carry need refreshing.
    refilter(m_input->text());
    if (row >= 0 && row < m_list->count())
        m_list->setCurrentRow(row);
}

SwitcherWidget::~SwitcherWidget()
{
    resetPathIndexes();
    for (QThread *walk : std::as_const(m_walks))
        walk->wait();
}

void SwitcherWidget::setPathLimits(const PathIndexLimits &limits)
{
    m_pathLimits = limits;
}

void SwitcherWidget::hideEvent(QHideEvent *event)
{
    resetPathIndexes();
    QFrame::hideEvent(event);
}

void SwitcherWidget::resetPathIndexes()
{
    ++m_pathGeneration;
    m_pathIndexes.clear();
    m_pathIndexing.clear();
    // The running walks hold the old flag and stop at their next folder; new
    // ones get a fresh flag.
    m_cancelWalks->store(true);
    m_cancelWalks = std::make_shared<std::atomic<bool>>(false);
}

void SwitcherWidget::requestPathIndex(const QString &root)
{
    if (m_pathIndexes.contains(root) || m_pathIndexing.contains(root))
        return;
    m_pathIndexing.insert(root);

    // Inside a repository git already knows the files and what .gitignore
    // leaves out; anywhere else (exit code 128) or without git, walk.
    const quint64 generation = m_pathGeneration;
    auto *git = new QProcess(this);
    git->setWorkingDirectory(root);
    connect(git, &QProcess::finished, this,
            [this, git, generation, root](int code, QProcess::ExitStatus status) {
        git->deleteLater();
        if (generation != m_pathGeneration)
            return;
        if (status == QProcess::NormalExit && code == 0)
            pathIndexReady(generation, root,
                           pathIndexFromGitLsFiles(git->readAllStandardOutput(),
                                                   m_pathLimits.maxEntries));
        else
            startPathWalk(root);
    });
    // FailedToStart (no git installed) never reaches finished().
    connect(git, &QProcess::errorOccurred, this,
            [this, git, generation, root](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        git->deleteLater();
        if (generation == m_pathGeneration)
            startPathWalk(root);
    });
    git->start(QStringLiteral("git"),
               {QStringLiteral("ls-files"), QStringLiteral("-z"), QStringLiteral("--cached"),
                QStringLiteral("--others"), QStringLiteral("--exclude-standard")});
}

void SwitcherWidget::startPathWalk(const QString &root)
{
    const quint64 generation = m_pathGeneration;
    const PathIndexLimits limits = m_pathLimits;
    const std::shared_ptr<std::atomic<bool>> cancel = m_cancelWalks;
    // A home directory can take a noticeable moment to walk, so it happens on
    // a thread of its own; the result comes back to this one queued.
    QThread *walk = QThread::create([this, generation, root, limits, cancel]() {
        const PathIndex index = walkPathIndex(root, limits, cancel.get());
        if (cancel->load())
            return;
        QMetaObject::invokeMethod(this, [this, generation, root, index]() {
            pathIndexReady(generation, root, index);
        }, Qt::QueuedConnection);
    });
    m_walks.append(walk);
    connect(walk, &QThread::finished, this, [this, walk]() {
        m_walks.removeOne(walk);
        walk->deleteLater();
    });
    walk->start();
}

void SwitcherWidget::pathIndexReady(quint64 generation, const QString &root,
                                    const PathIndex &index)
{
    if (generation != m_pathGeneration)
        return;
    m_pathIndexing.remove(root);
    m_pathIndexes.insert(root, index);
    // Replace the plain listing shown meanwhile, unless the user is already
    // cycling or moving through it.
    if (m_mode == Mode::Path && isVisible() && !m_completionPending && !m_selectionMoved)
        refilter(m_input->text());
}

QList<int> SwitcherWidget::recursiveRows(const QString &root, const PathIndex &index,
                                         const QString &fragment)
{
    m_pathItems.clear();
    QList<int> indices;
    const QDir dir(root);
    for (const QString &relative : rankPaths(index.paths, fragment, kMaxPathEntries)) {
        SwitcherItem item;
        const bool folder = relative.endsWith(QLatin1Char('/'));
        item.kind = folder ? SwitcherItem::Folder : SwitcherItem::File;
        // The relative path, not just the name: two files called main.cpp in
        // different folders have to be told apart.
        item.label = folder ? relative.chopped(1) : relative;
        item.path = dir.filePath(item.label);
        indices.append(m_pathItems.size());
        m_pathItems.append(item);
    }
    if (index.truncated)
        setStatus(QStringLiteral("Searched the first %1 paths ([switcher] path_max_entries)")
                      .arg(index.paths.size()));
    return indices;
}

void SwitcherWidget::dismiss()
{
    if (!isVisible())
        return;
    hide();
    emit dismissed();
}

void SwitcherWidget::setMode(Mode mode)
{
    m_mode = mode;
    const bool path = mode == Mode::Path;
    m_input->setPlaceholderText(path
        ? QStringLiteral("Path to open - Tab completes, Ctrl+D returns to projects")
        : QStringLiteral("Search projects and recent files… (Ctrl+D: open a path)"));
    // Path mode starts at the base directory with a trailing separator, so
    // its contents are listed right away. The prefill is selected, so typing
    // a path of its own replaces it instead of being appended to it. Blocked
    // because refilter() is called once below either way (setText is silent
    // when nothing changes).
    {
        QSignalBlocker blocker(m_input);
        m_input->setText(path ? collapseHome(m_baseDir) + QLatin1Char('/') : QString());
        if (path)
            m_input->selectAll();
    }
    refilter(m_input->text());
    setStatus();
}

void SwitcherWidget::showMessage(const QString &message)
{
    setStatus(message);
}

void SwitcherWidget::askSideCommand(const QString &dir, const QString &suggestion)
{
    m_pinDir = dir;
    m_pinReturnMode = m_mode;
    m_pinReturnText = m_input->text();
    m_mode = Mode::PinCommand;

    m_input->setPlaceholderText(QStringLiteral("Side command for %1 (empty = plain shell)")
                                    .arg(QFileInfo(dir).fileName()));
    {
        // Blocked: the text is a command, and refilter() would read it as a
        // query or a path. The list stays hidden for the same reason.
        QSignalBlocker blocker(m_input);
        m_input->setText(suggestion);
        m_input->selectAll();
    }
    m_newFolderAction->setVisible(false);   // the line holds a command now
    m_browseAction->setVisible(false);
    m_list->hide();
    setStatus();
    adjustSize();
    recenter();
}

void SwitcherWidget::cancelPin()
{
    m_pinDir.clear();
    m_mode = m_pinReturnMode;
    m_newFolderAction->setVisible(true);
    m_browseAction->setVisible(true);
    {
        QSignalBlocker blocker(m_input);
        m_input->setText(m_pinReturnText);
    }
    // setMode() would reset the text; this restores the interrupted line and
    // rebuilds the list under it.
    m_input->setPlaceholderText(m_mode == Mode::Path
        ? QStringLiteral("Path to open - Tab completes, Ctrl+D returns to projects")
        : QStringLiteral("Search projects and recent files… (Ctrl+D: open a path)"));
    refilter(m_input->text());
    setStatus();
}

void SwitcherWidget::setStatus(const QString &message)
{
    if (!message.isEmpty()) {
        m_status->setText(message);
        m_statusTimer->start();
        return;
    }
    m_statusTimer->stop();
    switch (m_mode) {
    case Mode::PinCommand:
        m_status->setText(QStringLiteral("Enter pins with this command · Esc cancels the pin"));
        break;
    case Mode::Path:
        m_status->setText(
            QStringLiteral("Tab completes · Ctrl+P pins · Ctrl+N new folder · "
                           "Ctrl+O / Ctrl+Shift+O browse · Ctrl+D projects"));
        break;
    case Mode::Projects:
        m_status->setText(QStringLiteral(
            "Ctrl+P pins · Ctrl+N new folder · Ctrl+O / Ctrl+Shift+O browse · Ctrl+D opens a path"));
        break;
    }
}

const QList<SwitcherItem> &SwitcherWidget::source() const
{
    return m_mode == Mode::Path ? m_pathItems : m_items;
}

void SwitcherWidget::refilter(const QString &text)
{
    if (m_mode == Mode::Path)
        refilterPath(text);
    else
        refilterProjects(text);
}

void SwitcherWidget::refilterProjects(const QString &query)
{
    struct Scored {
        int index;
        int score;
    };
    QList<Scored> scored;
    for (int i = 0; i < m_items.size(); ++i) {
        int score = itemScore(query, m_items.at(i));
        if (score < 0)
            continue;
        // Projects float above equally scored recents.
        if (m_items.at(i).kind == SwitcherItem::Project)
            score += 1;
        scored.append({i, score});
    }
    if (!query.isEmpty()) {
        std::stable_sort(scored.begin(), scored.end(),
                         [](const Scored &a, const Scored &b) { return a.score > b.score; });
    }

    QList<int> indices;
    indices.reserve(scored.size());
    for (const Scored &s : scored)
        indices.append(s.index);
    showRows(indices);
}

void SwitcherWidget::refilterPath(const QString &raw)
{
    // Split at the last separator: what precedes it names the directory to
    // list, what follows is the fragment to match. "~/Proj" lists the home
    // directory and matches "Proj"; "~/Projects/" lists that folder and
    // matches everything in it. Without a separator the text is a name
    // relative to the base directory.
    const QString text = expandPathInput(raw);
    const int slash = text.lastIndexOf(QLatin1Char('/'));
    const QString dirText = slash < 0 ? QString() : text.left(slash + 1);
    const QString fragment = slash < 0 ? text : text.mid(slash + 1);
    const QDir dir(resolvePath(dirText, m_baseDir));

    // A longer fragment searches the whole tree below the directory, once its
    // file list is ready. Until then the directory alone is listed below.
    if (fragment.size() >= kRecursiveMinChars) {
        const QString root = QDir::cleanPath(dir.absolutePath());
        requestPathIndex(root);
        if (const auto it = m_pathIndexes.constFind(root); it != m_pathIndexes.constEnd()) {
            QList<int> indices = recursiveRows(root, *it, fragment);
            appendCreateRow(raw, indices);
            showRows(indices);
            return;
        }
    }

    QDir::Filters filters = QDir::AllEntries | QDir::NoDotAndDotDot;
    if (fragment.startsWith(QLatin1Char('.')))
        filters |= QDir::Hidden;   // dotfiles only once the fragment asks for them
    const QFileInfoList entries =
        dir.entryInfoList(filters, QDir::Name | QDir::DirsFirst | QDir::IgnoreCase);

    struct Scored {
        SwitcherItem item;
        int score;
    };
    QList<Scored> scored;
    scored.reserve(entries.size());
    for (const QFileInfo &info : entries) {
        const int score = fuzzyScore(fragment, info.fileName());
        if (score >= 0)
            scored.append({itemForPath(info), score});
    }
    // Stable, so an empty fragment (every score 0) keeps QDir's directories-
    // first, name-ordered listing.
    std::stable_sort(scored.begin(), scored.end(),
                     [](const Scored &a, const Scored &b) { return a.score > b.score; });

    m_pathItems.clear();
    QList<int> indices;
    for (const Scored &s : scored) {
        if (m_pathItems.size() >= kMaxPathEntries)
            break;
        indices.append(m_pathItems.size());
        m_pathItems.append(s.item);
    }
    appendCreateRow(raw, indices);
    showRows(indices);
}

void SwitcherWidget::appendCreateRow(const QString &raw, QList<int> &indices)
{
    // Only for a path that is not there yet: "~/Projects/" names an existing
    // folder, "~/Projects/newthing" does not. The row goes last, so Enter on a
    // fuzzy fragment still opens the best match; it is the highlighted row
    // only when nothing else matched.
    if (expandPathInput(raw).isEmpty())
        return;
    const QString path = QDir::cleanPath(resolvePath(raw, m_baseDir));
    if (QFileInfo::exists(path))
        return;
    SwitcherItem item;
    item.kind = SwitcherItem::CreateFolder;
    item.label = QStringLiteral("Create folder");
    item.path = path;
    indices.append(m_pathItems.size());
    m_pathItems.append(item);
}

void SwitcherWidget::fillFromRow(int row)
{
    if (m_mode != Mode::Path || row < 0 || row >= m_visible.size())
        return;
    const SwitcherItem &item = m_pathItems.at(m_visible.at(row));
    // A directory gets the trailing separator that makes refilterPath list its
    // contents once the completion is confirmed, which is what turns Enter on
    // a folder into descending the tree.
    QString text = collapseHome(item.path);
    if (item.kind == SwitcherItem::Folder)
        text += QLatin1Char('/');
    // Blocked: refiltering here would rebuild the candidate list from the text
    // just written, so the next Tab would cycle a different set (for a folder,
    // its children) instead of the alternatives to this one.
    {
        QSignalBlocker blocker(m_input);
        m_input->setText(text);
    }
    m_list->setCurrentRow(row);
    m_completionPending = true;
}

void SwitcherWidget::cycleCompletion()
{
    if (m_mode != Mode::Path || m_list->count() == 0)
        return;
    // First Tab takes the highlighted candidate as it is; each Tab after that
    // steps to the next one, wrapping, so Tab alone walks the whole list.
    const int row = m_completionPending
        ? (m_list->currentRow() + 1) % m_list->count()
        : qMax(0, m_list->currentRow());
    fillFromRow(row);
}

void SwitcherWidget::completePath()
{
    fillFromRow(m_list->currentRow());
    if (m_completionPending) {
        m_completionPending = false;
        refilter(m_input->text());   // confirm in the same keystroke
    }
}

void SwitcherWidget::showRows(const QList<int> &indices)
{
    const QList<SwitcherItem> &src = source();
    m_visible = indices;
    m_selectionMoved = false;
    m_completionPending = false;   // the candidate set is being replaced
    m_list->clear();
    for (int index : indices) {
        const SwitcherItem &item = src.at(index);
        auto *row = new QListWidgetItem(QStringLiteral("%1 %2   %3")
                                            .arg(itemGlyph(item))
                                            .arg(item.label, collapseHome(item.path)));
        row->setToolTip(item.path);
        m_list->addItem(row);
    }

    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
        const int rowHeight = m_list->sizeHintForRow(0);
        const int rows = qMin(m_list->count(), kMaxVisibleRows);
        m_list->setFixedHeight(rows * rowHeight + 2 * m_list->frameWidth());
        m_list->show();
    } else {
        m_list->hide();
    }
    // The box height follows the list height; keep it centered as it changes.
    adjustSize();
    recenter();
}

void SwitcherWidget::moveSelection(int delta)
{
    if (m_list->count() == 0)
        return;
    const int row = qBound(0, m_list->currentRow() + delta, m_list->count() - 1);
    m_list->setCurrentRow(row);
    m_selectionMoved = true;
}

void SwitcherWidget::selectCurrent()
{
    const int row = m_list->currentRow();
    // Enter after Tab confirms the completion rather than opening it: the
    // filter runs on the completed text, so a folder's contents come up and
    // the next Enter opens whatever the confirmed path names.
    if (m_completionPending) {
        m_completionPending = false;
        refilter(m_input->text());
        return;
    }
    // Path mode, selection still on the row the filter picked: an exactly
    // typed path wins over the highlighted entry, so "~/Projects/" + Enter
    // opens that folder instead of its first child. Once the user has moved
    // the selection, the highlighted entry is what they mean.
    if (m_mode == Mode::Path && !m_selectionMoved) {
        const QFileInfo info(resolvePath(m_input->text(), m_baseDir));
        if (info.exists()) {
            hide();
            emit itemSelected(itemForPath(info));
            return;
        }
    }
    if (row < 0 || row >= m_visible.size())
        return;
    const SwitcherItem item = source().at(m_visible.at(row));
    if (item.kind == SwitcherItem::CreateFolder) {
        newFolder();   // the switcher's own row: nothing for MainWindow to open
        return;
    }
    hide();
    emit itemSelected(item);
}

void SwitcherWidget::newFolder()
{
    if (m_mode == Mode::PinCommand)
        return;
    // Project mode has no path to create: switch to path mode, prefilled with
    // the base directory, and let the name be typed after it.
    if (m_mode == Mode::Projects) {
        setMode(Mode::Path);
        setStatus(QStringLiteral("Type the new folder's path · Ctrl+N creates it"));
        return;
    }

    // Path mode creates exactly what is typed, like Ctrl+P pins what is typed,
    // whatever row the list below highlights.
    const QString path = QDir::cleanPath(resolvePath(m_input->text(), m_baseDir));
    const QString shown = collapseHome(path);
    switch (createFolder(path)) {
    case CreateFolderResult::Created:
        // The cached file lists predate the folder; drop them so the
        // recursive search finds it.
        resetPathIndexes();
        // Refilters and lists the new, empty folder. Enter then opens it (an
        // exactly typed path wins) and Ctrl+P pins it.
        m_input->setText(shown + QLatin1Char('/'));
        setStatus(QStringLiteral("Created %1 · Enter opens · Ctrl+P pins").arg(shown));
        break;
    case CreateFolderResult::AlreadyExists:
        setStatus(QStringLiteral("%1 already exists").arg(shown));
        break;
    case CreateFolderResult::NotAFolder:
        setStatus(QStringLiteral("A file named %1 already exists").arg(shown));
        break;
    case CreateFolderResult::Failed:
        setStatus(QStringLiteral("Could not create %1").arg(shown));
        break;
    }
}

void SwitcherWidget::browse(bool folders)
{
    if (m_mode == Mode::PinCommand)
        return;
    // Start where the switcher points: the typed path (or the part of it that
    // exists) in path mode, nvim's cwd in project mode.
    QString startDir = m_mode == Mode::Path
        ? nearestExistingFolder(resolvePath(m_input->text(), m_baseDir))
        : QString();
    if (startDir.isEmpty())
        startDir = m_baseDir;

    // An instance, not the static helpers: the fallback sidebar needs one. On
    // KDE the platform theme swaps in KDE's own dialog (Dolphin's Places,
    // bookmarks and detailed view); the portal gives the same dialog there.
    QFileDialog dialog(window(), folders ? QStringLiteral("Open folder")
                                         : QStringLiteral("Open file"), startDir);
    dialog.setFileMode(folders ? QFileDialog::Directory : QFileDialog::ExistingFile);
    if (folders)
        dialog.setOption(QFileDialog::ShowDirsOnly);
    dialog.setSidebarUrls(fallbackSidebarUrls());

    // The switcher stays open behind the modal dialog: its focus leaves for
    // another window, which does not dismiss it. Cancel returns to it as is.
    const bool accepted = dialog.exec() == QDialog::Accepted;
    const QStringList picked = dialog.selectedFiles();
    if (!accepted || picked.isEmpty() || !isVisible())
        return;
    const QFileInfo info(picked.first());
    if (!info.exists())
        return;
    // Same path as a picked row: MainWindow opens a folder as a project and
    // a file with :e.
    hide();
    emit itemSelected(itemForPath(info));
}

void SwitcherWidget::togglePin()
{
    // Path mode pins what is typed, even when the list below it highlights a
    // child entry: the input line is what the user is looking at. Project
    // mode pins the highlighted row.
    QString dir;
    bool pinned = false;
    if (m_mode == Mode::Path) {
        dir = QDir::cleanPath(resolvePath(m_input->text(), m_baseDir));
        for (const SwitcherItem &item : m_items) {
            if (item.path == dir) {
                pinned = item.pinned;
                // A folder already declared in nvbeam.toml is a project the
                // app must not touch, and saying so beats a silent no-op.
                if (item.kind == SwitcherItem::Project && !item.pinned) {
                    setStatus(QStringLiteral("Already a project in nvbeam.toml"));
                    return;
                }
                break;
            }
        }
    } else {
        const int row = m_list->currentRow();
        if (row < 0 || row >= m_visible.size())
            return;
        const SwitcherItem &item = source().at(m_visible.at(row));
        if (item.kind == SwitcherItem::File) {
            setStatus(QStringLiteral("Only folders can be pinned"));
            return;
        }
        if (item.kind == SwitcherItem::Project && !item.pinned) {
            setStatus(QStringLiteral("Declared in nvbeam.toml, remove it there"));
            return;
        }
        dir = item.path;
        pinned = item.pinned;
    }

    if (dir.isEmpty())
        return;
    if (!QFileInfo(dir).isDir()) {
        setStatus(QStringLiteral("Only folders can be pinned"));
        return;
    }

    if (pinned)
        emit unpinRequested(dir);
    else
        emit pinRequested(dir);
}

void SwitcherWidget::recenter()
{
    QWidget *p = parentWidget();
    if (!p)
        return;
    const int w = qMin(640, qMax(360, p->width() * 55 / 100));
    setFixedWidth(w);
    adjustSize();
    // Slightly above center, KRunner-style.
    move((p->width() - width()) / 2, qMax(0, p->height() / 5));
}

bool SwitcherWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) {
        recenter();
        return false;
    }
    if (watched != m_input)
        return QFrame::eventFilter(watched, event);

    if (event->type() == QEvent::FocusOut) {
        // Focus that leaves the whole window (another app, or a dialog of our
        // own) or goes to a popup (the input's context menu) comes back to
        // the input by itself: Qt restores the window's focus widget on
        // reactivation. Stay open so the typed text and mode survive it.
        // Only focus moved elsewhere inside the window dismisses.
        const Qt::FocusReason reason = static_cast<QFocusEvent *>(event)->reason();
        if (reason != Qt::ActiveWindowFocusReason && reason != Qt::PopupFocusReason)
            dismiss();
        return false;
    }
    if (event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        // The side command prompt is a plain edit line: only Enter and Esc
        // mean anything, everything else is ordinary text editing.
        if (m_mode == Mode::PinCommand) {
            switch (ke->key()) {
            case Qt::Key_Escape:
                cancelPin();
                setStatus(QStringLiteral("Pin cancelled"));
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter: {
                const QString dir = m_pinDir;
                const QString command = m_input->text().trimmed();
                cancelPin();
                emit pinConfirmed(dir, command);
                return true;
            }
            default:
                return QFrame::eventFilter(watched, event);
            }
        }

        switch (ke->key()) {
        case Qt::Key_Escape:
            dismiss();
            return true;
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            // Path mode: the completion key. Project mode: nothing to
            // complete, and swallowed anyway so Tab never moves focus out of
            // the input (focus loss dismisses the switcher).
            cycleCompletion();
            return true;
        case Qt::Key_P:
            // Ctrl+P pins (or unpins) the folder the switcher points at.
            if (ke->modifiers().testFlag(Qt::ControlModifier)) {
                togglePin();
                return true;
            }
            break;
        case Qt::Key_N:
            // Ctrl+N creates the typed folder (path mode) or switches to path
            // mode to type one (project mode).
            if (ke->modifiers().testFlag(Qt::ControlModifier)) {
                newFolder();
                return true;
            }
            break;
        case Qt::Key_O:
            // Ctrl+O browses for a file, Ctrl+Shift+O for a folder.
            if (ke->modifiers().testFlag(Qt::ControlModifier)) {
                browse(ke->modifiers().testFlag(Qt::ShiftModifier));
                return true;
            }
            break;
        case Qt::Key_D:
            // Ctrl+D toggles the two modes. It shadows QLineEdit's X11
            // delete-forward binding, which Del already covers.
            if (ke->modifiers().testFlag(Qt::ControlModifier)) {
                setMode(m_mode == Mode::Path ? Mode::Projects : Mode::Path);
                return true;
            }
            break;
        case Qt::Key_Right:
            // Fill and confirm at once, and only at the end of the line, so
            // Right keeps working as cursor movement while editing mid-string.
            if (m_mode == Mode::Path
                && m_input->cursorPosition() == m_input->text().size()
                && !m_input->hasSelectedText()) {
                completePath();
                return true;
            }
            break;
        case Qt::Key_Up:
            moveSelection(-1);
            return true;
        case Qt::Key_Down:
            moveSelection(1);
            return true;
        case Qt::Key_PageUp:
            moveSelection(-kMaxVisibleRows);
            return true;
        case Qt::Key_PageDown:
            moveSelection(kMaxVisibleRows);
            return true;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            selectCurrent();
            return true;
        default:
            break;
        }
    }
    return QFrame::eventFilter(watched, event);
}
