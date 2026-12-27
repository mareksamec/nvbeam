#include "configreload.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace {

enum class Applies { Live, NextStart };

/// The single list of config options: visit(name, member of Config, when a
/// change applies). An option is Live when MainWindow::reloadConfig() passes it
/// on to the widgets, or when the code reads it from the config on each use.
template <typename Visit>
void visitOptions(Visit visit)
{
    using enum Applies;
    visit("[font] family", &Config::fontFamily, Live);
    visit("[font] size", &Config::fontSize, Live);
    visit("[font] hinting", &Config::hinting, Live);
    visit("[font] antialiasing", &Config::antialiasing, Live);

    visit("[terminal] follow_cwd", &Config::terminalFollowCwd, Live);
    visit("[terminal] start_expanded", &Config::terminalStartExpanded, NextStart);
    visit("[terminal] height", &Config::terminalHeight, NextStart);
    visit("[terminal] font", &Config::terminalFont, Live);
    visit("[terminal] font_size", &Config::terminalFontSize, Live);
    visit("[terminal] color_scheme", &Config::terminalColorScheme, NextStart);
    visit("[terminal] foreground", &Config::terminalForeground, NextStart);
    visit("[terminal] background", &Config::terminalBackground, NextStart);
    visit("[terminal] shell", &Config::terminalShell, NextStart);
    visit("[terminal] shell_args", &Config::terminalShellArgs, NextStart);
    visit("[terminal] exec_command", &Config::terminalExecCommand, NextStart);
    visit("[terminal] right_click_paste", &Config::terminalRightClickPaste, Live);
    visit("[terminal] copy_on_select", &Config::terminalCopyOnSelect, Live);
    visit("[terminal] word_characters", &Config::terminalWordCharacters, Live);
    visit("[terminal] antialiasing", &Config::terminalAntialiasing, Live);
    visit("[terminal] hinting", &Config::terminalHinting, Live);
    visit("[terminal] scrollback", &Config::terminalScrollback, Live);
    visit("[terminal] refresh_prompt_on_git_change", &Config::terminalRefreshPromptOnGitChange,
          Live);

    visit("[side_terminal] width", &Config::sideTerminalWidth, NextStart);
    visit("[side_terminal] font", &Config::sideTerminalFont, Live);
    visit("[side_terminal] font_size", &Config::sideTerminalFontSize, Live);

    visit("[review] width", &Config::reviewWidth, NextStart);
    visit("[review] refresh_ms", &Config::reviewRefreshMs, NextStart);
    visit("[review] timeout_ms", &Config::reviewTimeoutMs, NextStart);
    visit("[review] base", &Config::reviewBase, NextStart);
    visit("[review] mode", &Config::reviewMode, NextStart);
    visit("[review] base_branch", &Config::reviewBaseBranch, NextStart);
    visit("[review] font", &Config::reviewFont, NextStart);
    visit("[review] font_size", &Config::reviewFontSize, NextStart);
    visit("[review] max_lines", &Config::reviewMaxLines, NextStart);
    visit("[review] max_files", &Config::reviewMaxFiles, NextStart);
    visit("[review] file_max_height", &Config::reviewFileMaxHeight, NextStart);
    visit("[review] show_context", &Config::reviewShowContext, NextStart);
    visit("[review] context_lines", &Config::reviewContextLines, NextStart);
    visit("[review] image_preview", &Config::reviewImagePreview, NextStart);
    visit("[review] image_max_bytes", &Config::reviewImageMaxBytes, NextStart);
    visit("[review] syntax", &Config::reviewSyntax, NextStart);
    visit("[review] file_color", &Config::reviewFileColor, NextStart);

    visit("[ui] ext_popupmenu", &Config::extPopupmenu, NextStart);
    visit("[ui] ext_tabline", &Config::extTabline, NextStart);
    visit("[ui] ext_messages", &Config::extMessages, NextStart);
    visit("[ui] bufferline", &Config::bufferline, NextStart);
    visit("[ui] statusline", &Config::extStatusline, NextStart);
    visit("[ui] git_status", &Config::uiGitStatus, NextStart);
    visit("[ui] gitsigns_branch", &Config::uiGitsignsBranch, NextStart);
    visit("[ui] window_title", &Config::uiWindowTitle, Live);
    visit("[ui] theme", &Config::uiTheme, NextStart);
    visit("[ui] accent_color", &Config::accentColor, NextStart);
    visit("[ui] statusline_divider", &Config::statuslineDivider, NextStart);
    visit("[ui] focus_border_color", &Config::focusBorderColor, NextStart);
    visit("[ui] branch_switcher_font", &Config::branchSwitcherFont, NextStart);
    visit("[ui] branch_switcher_font_size", &Config::branchSwitcherFontSize, NextStart);

    visit("[mouse] terminal_selection", &Config::mouseTerminalSelection, Live);
    visit("[mouse] auto_copy", &Config::mouseAutoCopy, Live);
    visit("[mouse] selection_color", &Config::mouseSelectionColor, Live);

    visit("[session] restore_window", &Config::sessionRestoreWindow, NextStart);
    visit("[session] restore_terminal", &Config::sessionRestoreTerminal, NextStart);

    visit("[switcher] keep_running", &Config::switcherKeepRunning, Live);
    visit("[switcher] max_recent", &Config::switcherMaxRecent, Live);
    visit("[switcher] path_max_depth", &Config::switcherPathMaxDepth, Live);
    visit("[switcher] path_max_entries", &Config::switcherPathMaxEntries, Live);

    visit("[[projects]]", &Config::projects, Live);
}

/// Colours the theme fills in when the file does not set them. A new theme
/// changes them too, and they have to wait for the next start together with it.
bool followsTheme(const char *name)
{
    static const QStringList names{
        QStringLiteral("[terminal] color_scheme"), QStringLiteral("[ui] accent_color"),
        QStringLiteral("[ui] focus_border_color"), QStringLiteral("[mouse] selection_color")};
    return names.contains(QLatin1String(name));
}

} // namespace

QString ConfigSource::filePath() const
{
    return QFileInfo(path.isEmpty() ? Config::configPath() : path).absoluteFilePath();
}

void ConfigSource::applyOverrides(Config &cfg) const
{
    if (!fontFamily.isEmpty())
        cfg.fontFamily = fontFamily;
    if (fontSize > 0)
        cfg.fontSize = fontSize;
    if (nativeUi) {
        cfg.extPopupmenu = true;
        cfg.extTabline = true;
        cfg.extMessages = true;
    }
}

std::optional<Config> rereadConfig(const ConfigSource &source, QList<ConfigIssue> *issues)
{
    if (!QFile::exists(source.filePath()))
        return std::nullopt;
    QList<ConfigIssue> found;
    Config cfg = Config::load(source.filePath(), &found);
    if (issues)
        *issues = found;
    // On a parse error load() returns defaults, which are not what the user has.
    if (std::any_of(found.cbegin(), found.cend(), [](const ConfigIssue &issue) {
            return issue.severity == ConfigIssue::Error;
        }))
        return std::nullopt;
    source.applyOverrides(cfg);
    return cfg;
}

ConfigChanges takeLiveOptions(const Config &running, const Config &loaded)
{
    ConfigChanges changes{running, {}};
    const bool themeChanged = running.uiTheme != loaded.uiTheme;
    visitOptions([&](const char *name, auto member, Applies applies) {
        if (running.*member == loaded.*member || (themeChanged && followsTheme(name)))
            return;
        if (applies == Applies::Live)
            changes.config.*member = loaded.*member;
        else
            changes.nextStart.append(QLatin1String(name));
    });
    return changes;
}

QStringList reloadableOptionNames()
{
    QStringList names;
    visitOptions([&](const char *name, auto, Applies) { names.append(QLatin1String(name)); });
    return names;
}

ConfigWatcher::ConfigWatcher(const QString &filePath, QObject *parent)
    : QObject(parent)
    , m_path(filePath)
    , m_content(read().value_or(QByteArray()))
{
    // One save is several events, and between them the file can be empty or
    // missing. Look at it once they stop.
    m_settle.setSingleShot(true);
    m_settle.setInterval(200);
    connect(&m_settle, &QTimer::timeout, this, &ConfigWatcher::check);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_settle, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_settle,
            qOverload<>(&QTimer::start));
    watch();
}

void ConfigWatcher::watch()
{
    // The file catches writes in place. The directories catch editors that save
    // by renaming a new file over it, which also ends the watch on the file.
    // The second one matters when the config is a symlink into a dotfiles
    // repository.
    const QFileInfo info(m_path);
    const QStringList watched = m_watcher.files() + m_watcher.directories();
    for (const QString &path : {m_path, info.absolutePath(),
                                QFileInfo(info.canonicalFilePath()).absolutePath()}) {
        if (!watched.contains(path) && QFileInfo::exists(path))
            m_watcher.addPath(path);
    }
}

void ConfigWatcher::check()
{
    watch();
    // The directory also holds session.ini and projects.toml, so most events
    // are not about this file.
    const std::optional<QByteArray> content = read();
    if (!content || *content == m_content)
        return;
    m_content = *content;
    emit changed();
}

std::optional<QByteArray> ConfigWatcher::read() const
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    return file.readAll();
}
