#include "branchswitcher.h"
#include "fuzzy.h"
#include <algorithm>
#include <QEvent>
#include <QKeyEvent>
#include <QColor>
#include <QFontMetrics>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace {

/// Row glyphs, matching the project switcher's vocabulary: a filled marker for
/// the branch that is checked out, an outline for the other local ones, a dot
/// for remote-only branches (whose "<remote>/" prefix already names them).
QChar branchGlyph(const GitBranch &branch)
{
    if (branch.current)
        return QChar(u'◆');
    return branch.remote ? QChar(u'·') : QChar(u'▸');
}

/// How much larger the input line is than the list rows, in points. The rows
/// are the configured size ([ui] branch_switcher_font_size); the field above
/// them reads as the popup's heading at one point more.
constexpr int kInputSizeBump = 1;
/// Minimum separation between a name and its date, in character cells, and
/// the narrowest the name column is allowed to get before dates start being
/// pushed off the edge instead.
constexpr int kNameGapCells = 2;
constexpr int kMinNameCells = 12;
/// Horizontal space a row's text loses to the popup margins, the item
/// padding and the list's scrollbar. An allowance, not an exact sum: it only
/// has to keep the widest date clear of the right edge.
constexpr int kRowInset = 54;

constexpr int kMaxVisibleRows = 12;
constexpr int kMinWidth = 320;
constexpr int kMaxWidth = 560;
/// Share of the window width the popup takes, between those two bounds.
constexpr int kWidthPercent = 40;
/// Gap between the popup and the segment it hangs under.
constexpr int kAnchorGap = 4;
/// A click on the git segment closes an open popup by taking focus away from
/// its input, which happens before the click reaches toggle(). Within this
/// window a close counts as the whole toggle, so the click does not reopen
/// what it just closed.
constexpr int kReopenGuardMs = 250;
/// How long open() waits for the branch list before showing the popup with
/// its "Loading branches…" line anyway. Short enough that a slow repository
/// still feels answered, long enough that the usual few-millisecond
/// for-each-ref never paints the loading state at all.
constexpr int kRevealFallbackMs = 150;
/// Longest git message shown verbatim; a refusal listing every conflicting
/// file would otherwise grow the popup past the window.
constexpr int kMaxStatusChars = 400;

/// Opacity of the popup's border and of the selected row's background, both
/// derived from the highlight colour: enough to read as tinted, not enough to
/// compete with the row text.
constexpr int kBorderAlpha = 110;
constexpr int kSelectionAlpha = 56;

/// `color` as a Qt style sheet rgba() literal at the given alpha. Named
/// colours and #rrggbb both work, and an unparseable one falls through as
/// written rather than turning the rule into a syntax error.
QString rgbaOf(const QString &color, int alpha)
{
    const QColor parsed(color);
    if (!parsed.isValid())
        return color;
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(parsed.red()).arg(parsed.green()).arg(parsed.blue()).arg(alpha);
}

} // namespace

BranchSwitcherWidget::BranchSwitcherWidget(const Theme &theme, const QString &highlightColor,
                                           const QString &fontFamily, int fontPointSize,
                                           QWidget *parent)
    : QFrame(parent)
{
    setObjectName("nbBranchSwitcher");

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(6);

    m_input = new QLineEdit(this);
    m_input->setFont(QFont(fontFamily, fontPointSize + kInputSizeBump));
    m_input->setPlaceholderText(QStringLiteral("Switch branch or type a new name"));
    m_input->installEventFilter(this);
    layout->addWidget(m_input);

    m_list = new QListWidget(this);
    m_list->setFont(QFont(fontFamily, fontPointSize));
    // Focus stays in the line edit; clicks on rows still activate them, and
    // they must not steal focus (focus loss dismisses the popup).
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem *) {
        activateCurrent();
    });
    layout->addWidget(m_list);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setContentsMargins(2, 0, 2, 0);
    m_status->hide();
    layout->addWidget(m_status);

    connect(m_input, &QLineEdit::textChanged, this, &BranchSwitcherWidget::refilter);

    m_revealTimer.setSingleShot(true);
    m_revealTimer.setInterval(kRevealFallbackMs);
    connect(&m_revealTimer, &QTimer::timeout, this, &BranchSwitcherWidget::reveal);

    setTheme(theme, highlightColor);

    parent->installEventFilter(this); // reposition on parent resizes
    hide();
}

void BranchSwitcherWidget::setTheme(const Theme &theme, const QString &highlightColor)
{
    m_error = theme.error.name(); // used by the next setStatus()
    m_dim = theme.dim.name();
    // Same shape as the project switcher, tinted with the highlight colour
    // instead of the green accent so the two are not mistaken for each other.
    // The border and the selected row derive from that one colour, at the
    // alphas below, so configuring it recolours the whole popup coherently.
    const QString border = rgbaOf(highlightColor, kBorderAlpha);
    const QString selection = rgbaOf(highlightColor, kSelectionAlpha);
    // Fonts are set on the widgets rather than in the style sheet below: a
    // style sheet font wins over the widget's own at paint time, which would
    // leave showRows() aligning the date column with metrics that are not the
    // ones being drawn. They are also configurable, which a hardcoded style
    // sheet rule would not be.
    setStyleSheet(QStringLiteral(
        "QFrame#nbBranchSwitcher { background: %4; border: 1px solid %2; border-radius: 6px; }"
        "QLineEdit { background: %5; color: %6; border: 1px solid %7; "
        "border-radius: 4px; padding: 5px 8px; }"
        "QLineEdit:focus { border-color: %1; }"
        "QListWidget { background: transparent; color: %8; border: none; }"
        "QListWidget::item { padding: 4px 8px; border-radius: 4px; }"
        "QListWidget::item:selected { background: %3; color: %1; }")
            .arg(highlightColor, border, selection, theme.background.name(),
                 theme.surface.name(), theme.text.name(), theme.border.name(),
                 theme.subtext.name()));
}

void BranchSwitcherWidget::open(QWidget *anchor)
{
    m_anchor = anchor;
    m_branches.clear();
    m_busy = false;
    m_input->setReadOnly(false);
    {
        // Blocked: refilter() runs once below through showRows(), and on an
        // already-empty field textChanged would not fire at all.
        QSignalBlocker blocker(m_input);
        m_input->clear();
    }
    m_sideFrozen = false;   // re-pick above/below for this open
    showRows({});
    setStatus(QStringLiteral("Loading branches…"));
    // Deliberately not shown yet - see reveal(). The layout above still runs,
    // so the branch list only has to fill rows into a popup that is already
    // sized and placed.
    m_pendingOpen = true;
    m_revealTimer.start();
    // Asked for on every open rather than cached: branches come and go through
    // the embedded terminal, and a fetch changes the remote ones.
    emit branchesRequested();
}

void BranchSwitcherWidget::reveal()
{
    m_revealTimer.stop();
    m_pendingOpen = false;
    if (isVisible())
        return;
    show();
    raise();
    m_input->setFocus();
}

void BranchSwitcherWidget::cancelPendingOpen()
{
    m_revealTimer.stop();
    m_pendingOpen = false;
}

void BranchSwitcherWidget::toggle(QWidget *anchor)
{
    if (isVisible() || m_pendingOpen) {
        dismiss();
        return;
    }
    if (m_dismissed.isValid() && m_dismissed.elapsed() < kReopenGuardMs)
        return;   // this call is the tail of the click that just closed it
    open(anchor);
}

void BranchSwitcherWidget::dismiss()
{
    // A pending open never took focus and never painted, so cancelling it is
    // the whole job - there is nothing to hide and no focus to hand back.
    cancelPendingOpen();
    if (!isVisible())
        return;
    hide();
    m_dismissed.start();
    emit dismissed();
}

void BranchSwitcherWidget::setBranches(const QList<GitBranch> &branches, const QString &error)
{
    if (!isVisible() && !m_pendingOpen)
        return;   // answer to an open that was dismissed in the meantime
    m_branches = branches;
    refilter(m_input->text());
    if (!error.isEmpty())
        setStatus(error, true);
    else if (branches.isEmpty())
        // Unborn HEAD (`git init` with nothing committed): no ref exists to
        // list yet. Creating one still works - `git checkout -b` just moves
        // the unborn HEAD - so the create row stays useful here.
        setStatus(QStringLiteral("No branches yet - type a name to create one"));
    else
        setStatus(QString());
    // Sized and placed for the real list now, so this is the first and only
    // geometry the popup is ever seen at - and the side it landed on is the
    // one it keeps while the user filters.
    reveal();
    m_sideFrozen = true;
}

void BranchSwitcherWidget::checkoutFinished(bool ok, const QString &branch, const QString &error)
{
    if (!isVisible())
        return;
    m_busy = false;
    m_input->setReadOnly(false);
    if (ok) {
        dismiss();
        return;
    }
    setStatus(error.isEmpty()
                  ? QStringLiteral("Could not switch to %1").arg(branch)
                  : error.left(kMaxStatusChars),
              true);
    reposition();
}

bool BranchSwitcherWidget::canCreate(const QString &name) const
{
    if (name.isEmpty() || name.contains(QLatin1Char(' ')) || name.contains(QLatin1Char('\t')))
        return false;
    // Branch names are case-sensitive, so the comparison is too. Both fields
    // are checked: typing "feature-x" must not offer to create a branch that
    // already exists as the remote-only "origin/feature-x".
    for (const GitBranch &branch : m_branches) {
        if (branch.name == name || branch.target == name)
            return false;
    }
    return true;
}

void BranchSwitcherWidget::refilter(const QString &text)
{
    const QString query = text.trimmed();

    struct Scored {
        int index;
        int score;
    };
    QList<Scored> scored;
    scored.reserve(m_branches.size());
    for (int i = 0; i < m_branches.size(); ++i) {
        const int score = fuzzyScore(query, m_branches.at(i).name);
        if (score >= 0)
            scored.append({i, score});
    }
    // Stable, so an empty query keeps git's own order: locals by commit date,
    // then the remote-only branches.
    if (!query.isEmpty()) {
        std::stable_sort(scored.begin(), scored.end(),
                         [](const Scored &a, const Scored &b) { return a.score > b.score; });
    }

    QList<int> indices;
    indices.reserve(scored.size() + 1);
    for (const Scored &s : scored)
        indices.append(s.index);
    // The create row goes last: an existing branch matching what was typed is
    // the far more common intent, so Enter must not create a branch by
    // surprise. It is selected by default only when nothing else matched.
    if (canCreate(query))
        indices.append(kCreateRow);
    showRows(indices);
}

void BranchSwitcherWidget::showRows(const QList<int> &indices)
{
    m_visible = indices;
    m_list->clear();

    // Two passes, so every date starts at the same x. The first builds and
    // measures "<glyph> <name>", the second pads each one out to the widest
    // of them. Measured in pixels rather than counted in characters because
    // the row glyphs are geometric shapes a monospace font often lacks: they
    // come from a fallback whose advance need not be one cell wide.
    const QFontMetrics fm(m_list->font());
    const int cell = qMax(1, fm.horizontalAdvance(QLatin1Char(' ')));

    // The name column gets whatever the popup has left once the widest date
    // and the gap are reserved, so a date is never pushed past the right
    // edge. A name too long for that is middle-elided - it keeps its head and
    // tail, and the row's tooltip still carries the name in full.
    int dateWidth = 0;
    for (int index : indices) {
        if (index != kCreateRow)
            dateWidth = qMax(dateWidth, fm.horizontalAdvance(m_branches.at(index).detail));
    }
    const int nameCap = qMax(kMinNameCells * cell,
                             popupWidth() - kRowInset - dateWidth - kNameGapCells * cell);

    QStringList prefixes;
    prefixes.reserve(indices.size());
    int column = 0;
    for (int index : indices) {
        if (index == kCreateRow) {
            prefixes.append(QString());   // create row has no date to align
            continue;
        }
        const GitBranch &branch = m_branches.at(index);
        QString prefix = QStringLiteral("%1 %2").arg(branchGlyph(branch)).arg(branch.name);
        if (fm.horizontalAdvance(prefix) > nameCap)
            prefix = fm.elidedText(prefix, Qt::ElideMiddle, nameCap);
        column = qMax(column, fm.horizontalAdvance(prefix));
        prefixes.append(prefix);
    }

    for (int row = 0; row < indices.size(); ++row) {
        const int index = indices.at(row);
        if (index == kCreateRow) {
            m_list->addItem(QStringLiteral("+ Create branch \"%1\"").arg(m_input->text().trimmed()));
            continue;
        }
        const GitBranch &branch = m_branches.at(index);
        const int shortfall = qMax(0, column - fm.horizontalAdvance(prefixes.at(row)));
        const QString gap(kNameGapCells + qRound(qreal(shortfall) / cell), QLatin1Char(' '));
        auto *item = new QListWidgetItem(prefixes.at(row) + gap + branch.detail);
        item->setToolTip(branch.remote
            ? QStringLiteral("%1 - checks out %2, tracking the remote branch")
                  .arg(branch.name, branch.target)
            : branch.name);
        m_list->addItem(item);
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
    // The popup height follows the list; keep it against its anchor as it
    // changes.
    adjustSize();
    reposition();
}

void BranchSwitcherWidget::setStatus(const QString &text, bool error)
{
    m_status->setText(text);
    m_status->setStyleSheet(QStringLiteral("color: %1; font-size: 9pt;")
                                .arg(error ? m_error : m_dim));
    m_status->setVisible(!text.isEmpty());
    adjustSize();
    reposition();
}

void BranchSwitcherWidget::moveSelection(int delta)
{
    if (m_list->count() == 0)
        return;
    m_list->setCurrentRow(qBound(0, m_list->currentRow() + delta, m_list->count() - 1));
}

void BranchSwitcherWidget::activateCurrent()
{
    const int row = m_list->currentRow();
    if (m_busy || row < 0 || row >= m_visible.size())
        return;
    const int index = m_visible.at(row);
    const bool create = index == kCreateRow;
    const QString target = create ? m_input->text().trimmed() : m_branches.at(index).target;
    if (target.isEmpty())
        return;
    // Already on it: nothing to run, just close.
    if (!create && m_branches.at(index).current) {
        dismiss();
        return;
    }
    // Frozen rather than disabled: disabling the line edit would move focus
    // out of it, and focus loss dismisses the popup before the answer lands.
    m_busy = true;
    m_input->setReadOnly(true);
    setStatus(create ? QStringLiteral("Creating %1…").arg(target)
                     : QStringLiteral("Switching to %1…").arg(target));
    emit checkoutRequested(target, create);
}

int BranchSwitcherWidget::popupWidth() const
{
    QWidget *p = parentWidget();
    const int share = p ? p->width() * kWidthPercent / 100 : kMinWidth;
    return qBound(kMinWidth, share, kMaxWidth);
}

void BranchSwitcherWidget::reposition()
{
    QWidget *p = parentWidget();
    if (!p)
        return;
    setFixedWidth(popupWidth());
    adjustSize();

    QPoint topLeft;
    if (m_anchor && m_anchor->isVisible()) {
        // Hangs under the statusline's git segment, VSCode-style, and goes
        // above it when the window has no room below - which is the usual
        // case, the statusline sitting at the bottom of the editor column.
        // The choice follows the height until the branch list has landed and
        // freezes there, at the popup's tallest: filtering only ever shrinks
        // it, and re-deciding each time would send the popup hopping across
        // the statusline as the user types.
        const QPoint anchorTopLeft = m_anchor->mapTo(p, QPoint(0, 0));
        const int below = anchorTopLeft.y() + m_anchor->height() + kAnchorGap;
        if (!m_sideFrozen)
            m_placeAbove = below + height() > p->height();
        topLeft = QPoint(anchorTopLeft.x(),
                         m_placeAbove ? anchorTopLeft.y() - height() - kAnchorGap : below);
    } else {
        // No git segment on screen (not a repository): bottom-left corner,
        // where the segment would have been.
        topLeft = QPoint(kAnchorGap, p->height() - height() - kAnchorGap);
    }
    move(qBound(0, topLeft.x(), qMax(0, p->width() - width())),
         qBound(0, topLeft.y(), qMax(0, p->height() - height())));
}

bool BranchSwitcherWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) {
        reposition();
        return false;
    }
    if (watched != m_input)
        return QFrame::eventFilter(watched, event);

    if (event->type() == QEvent::FocusOut) {
        dismiss();
        return false;
    }
    if (event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        switch (ke->key()) {
        case Qt::Key_Escape:
            dismiss();
            return true;
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            // Swallowed so Tab never moves focus out of the input, which would
            // dismiss the popup. There is nothing to complete here.
            return true;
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
            activateCurrent();
            return true;
        default:
            break;
        }
    }
    return QFrame::eventFilter(watched, event);
}
