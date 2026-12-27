#include "config.h"
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QDebug>
#include <QColor>
#include <toml.hpp>

namespace {

void report(QList<ConfigIssue> *issues, ConfigIssue::Severity sev, const QString &msg)
{
    if (issues)
        issues->append({sev, msg});
    else
        qWarning().noquote() << (sev == ConfigIssue::Error ? "Config error:" : "Config warning:") << msg;
}

const char *typeName(const toml::value &v)
{
    switch (v.type()) {
    case toml::value_t::boolean:  return "boolean";
    case toml::value_t::integer:  return "integer";
    case toml::value_t::floating: return "float";
    case toml::value_t::string:   return "string";
    case toml::value_t::array:    return "array";
    case toml::value_t::table:    return "table";
    default:                      return "value";
    }
}

void warnType(QList<ConfigIssue> *issues, const char *sec, const char *key,
              const char *expected, const toml::value &got)
{
    report(issues, ConfigIssue::Warning,
           QStringLiteral("[%1] %2: expected %3, got %4 (using default)")
               .arg(QLatin1String(sec), QLatin1String(key), QLatin1String(expected),
                    QLatin1String(typeName(got))));
}

/// Point-size bounds accepted for a configurable font, matching what the
/// editor and terminal font zoom clamps to at runtime.
constexpr int kMinFontPointSize = 4;
constexpr int kMaxFontPointSize = 72;
// [review] context_lines upper bound: the context git diff writes by default.
constexpr int kMaxReviewContextLines = 3;
// [switcher] path_max_depth / path_max_entries bounds. A deeper or larger walk
// of the home directory would take seconds and fill memory for no use.
constexpr int kMaxPathDepth = 20;
constexpr int kMinPathEntries = 100;
constexpr int kMaxPathEntries = 1000000;

bool readBool(const toml::value &sec, const char *secName, const char *key,
              bool &out, QList<ConfigIssue> *issues)
{
    if (!sec.contains(key))
        return false;
    const auto &v = sec.at(key);
    if (!v.is_boolean()) {
        warnType(issues, secName, key, "boolean", v);
        return false;
    }
    out = v.as_boolean();
    return true;
}

bool readInt(const toml::value &sec, const char *secName, const char *key,
             int &out, QList<ConfigIssue> *issues)
{
    if (!sec.contains(key))
        return false;
    const auto &v = sec.at(key);
    if (!v.is_integer()) {
        warnType(issues, secName, key, "integer", v);
        return false;
    }
    out = static_cast<int>(v.as_integer());
    return true;
}

/// readInt() for a value with a valid range: one outside [min, max] is
/// clamped to it, with a warning naming the value used.
void readBoundedInt(const toml::value &sec, const char *secName, const char *key, int min,
                    int max, int &out, QList<ConfigIssue> *issues)
{
    if (!readInt(sec, secName, key, out, issues) || (out >= min && out <= max))
        return;
    const int clamped = qBound(min, out, max);
    report(issues, ConfigIssue::Warning,
           QStringLiteral("[%1] %2: %3 is out of range (%4-%5), using %6")
               .arg(QLatin1String(secName), QLatin1String(key))
               .arg(out).arg(min).arg(max).arg(clamped));
    out = clamped;
}

bool readString(const toml::value &sec, const char *secName, const char *key,
                QString &out, QList<ConfigIssue> *issues)
{
    if (!sec.contains(key))
        return false;
    const auto &v = sec.at(key);
    if (!v.is_string()) {
        warnType(issues, secName, key, "string", v);
        return false;
    }
    out = QString::fromStdString(v.as_string());
    return true;
}

void readStringList(const toml::value &sec, const char *secName, const char *key,
                    QStringList &out, QList<ConfigIssue> *issues)
{
    if (!sec.contains(key))
        return;
    const auto &v = sec.at(key);
    if (!v.is_array()) {
        warnType(issues, secName, key, "array of strings", v);
        return;
    }
    QStringList result;
    for (const auto &el : v.as_array()) {
        if (!el.is_string()) {
            warnType(issues, secName, key, "array of strings", el);
            return;
        }
        result.append(QString::fromStdString(el.as_string()));
    }
    out = result;
}

/// Returns true when the key held a valid colour (or an empty string), which
/// tells an explicit setting from a default.
bool readColor(const toml::value &sec, const char *secName, const char *key,
               QString &out, QList<ConfigIssue> *issues)
{
    QString c;
    if (!readString(sec, secName, key, c, issues))
        return false;
    if (!c.isEmpty() && !QColor(c).isValid()) {
        report(issues, ConfigIssue::Warning,
               QStringLiteral("[%1] %2: \"%3\" is not a valid color (using default)")
                   .arg(QLatin1String(secName), QLatin1String(key), c));
        return false;
    }
    out = c;
    return true;
}

void readHinting(const toml::value &sec, const char *secName, const char *key,
                 QFont::HintingPreference &out, QList<ConfigIssue> *issues)
{
    QString h;
    if (!readString(sec, secName, key, h, issues))
        return;
    if (h == "none") out = QFont::PreferNoHinting;
    else if (h == "slight") out = QFont::PreferVerticalHinting;
    else if (h == "full") out = QFont::PreferFullHinting;
    else if (h == "medium" || h == "default") out = QFont::PreferDefaultHinting;
    else {
        out = QFont::PreferDefaultHinting;
        report(issues, ConfigIssue::Warning,
               QStringLiteral("[%1] %2: unknown value \"%3\" (expected none, slight, medium, full or default)")
                   .arg(QLatin1String(secName), QLatin1String(key), h));
    }
}

struct KnownSection {
    const char *name;
    std::initializer_list<const char *> keys;
};

const KnownSection kKnownSections[] = {
    {"font", {"family", "size", "hinting", "antialiasing"}},
    {"terminal", {"follow_cwd", "start_expanded", "height", "font", "font_size",
                  "color_scheme", "foreground", "background", "shell", "shell_args",
                  "exec_command", "right_click_paste", "copy_on_select",
                  "word_characters", "antialiasing", "hinting", "scrollback",
                  "refresh_prompt_on_git_change"}},
    {"side_terminal", {"width", "font", "font_size"}},
    {"review", {"width", "refresh_ms", "timeout_ms", "base", "mode", "base_branch", "font",
                "font_size", "max_lines", "max_files", "file_max_height", "show_context", "context_lines", "syntax", "file_color", "image_preview",
                "image_max_bytes"}},
    {"ui", {"ext_popupmenu", "ext_tabline", "ext_messages", "bufferline", "statusline",
            "git_status", "gitsigns_branch", "theme", "accent_color", "statusline_divider",
            "focus_border_color", "window_title", "branch_switcher_font",
            "branch_switcher_font_size"}},
    {"mouse", {"terminal_selection", "auto_copy", "selection_color"}},
    {"session", {"restore_window", "restore_terminal"}},
    {"switcher", {"keep_running", "max_recent", "path_max_depth", "path_max_entries"}},
};

void warnUnknownKeys(const toml::value &data, QList<ConfigIssue> *issues)
{
    for (const auto &kv : data.as_table()) {
        const QString name = QString::fromStdString(kv.first);
        // [[projects]] is an array of tables, validated in readProjects().
        if (name == QLatin1String("projects"))
            continue;
        // Moved option: point at the replacement instead of a generic warning.
        if (name == QLatin1String("side_terminal") && kv.second.is_table()
            && kv.second.contains("command")) {
            report(issues, ConfigIssue::Warning,
                   QStringLiteral("[side_terminal] command was removed; set side_command "
                                  "on a [[projects]] entry instead"));
        }
        const KnownSection *known = nullptr;
        for (const auto &s : kKnownSections) {
            if (name == QLatin1String(s.name)) {
                known = &s;
                break;
            }
        }
        if (!known) {
            if (kv.second.is_table())
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("unknown section [%1]").arg(name));
            else
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("unknown top-level option \"%1\"").arg(name));
            continue;
        }
        if (!kv.second.is_table()) {
            report(issues, ConfigIssue::Warning,
                   QStringLiteral("%1: expected a [%1] section table").arg(name));
            continue;
        }
        for (const auto &entry : kv.second.as_table()) {
            // Already reported above with a pointer to the replacement.
            if (name == QLatin1String("side_terminal") && entry.first == "command")
                continue;
            bool found = false;
            for (const char *k : known->keys) {
                if (entry.first == k) {
                    found = true;
                    break;
                }
            }
            if (!found)
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[%1] unknown option \"%2\"")
                           .arg(name, QString::fromStdString(entry.first)));
        }
    }
}

// Section accessor that tolerates a non-table value (warned by warnUnknownKeys)
const toml::value *sectionTable(const toml::value &data, const char *name)
{
    if (!data.contains(name))
        return nullptr;
    const auto &v = data.at(name);
    return v.is_table() ? &v : nullptr;
}

QString expandTilde(const QString &path)
{
    if (path == QLatin1String("~"))
        return QDir::homePath();
    if (path.startsWith(QLatin1String("~/")))
        return QDir::homePath() + path.mid(1);
    return path;
}

void readProjects(const toml::value &data, QList<ProjectEntry> &out,
                  QList<ConfigIssue> *issues)
{
    if (!data.contains("projects"))
        return;
    const auto &v = data.at("projects");
    if (!v.is_array()) {
        report(issues, ConfigIssue::Warning,
               QStringLiteral("projects: expected an array of tables ([[projects]] entries)"));
        return;
    }
    int index = 0;
    for (const auto &entry : v.as_array()) {
        ++index;
        const char *sec = "projects";
        if (!entry.is_table()) {
            report(issues, ConfigIssue::Warning,
                   QStringLiteral("[[projects]] entry %1: expected a table").arg(index));
            continue;
        }
        for (const auto &kv : entry.as_table()) {
            if (kv.first != "path" && kv.first != "name"
                && !sideCommandKeys().contains(QString::fromStdString(kv.first)))
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[[projects]] entry %1: unknown option \"%2\"")
                           .arg(index).arg(QString::fromStdString(kv.first)));
        }
        ProjectEntry project;
        if (!readString(entry, sec, "path", project.path, issues) || project.path.isEmpty()) {
            report(issues, ConfigIssue::Warning,
                   QStringLiteral("[[projects]] entry %1: missing required \"path\" (entry ignored)")
                       .arg(index));
            continue;
        }
        project.path = QDir::cleanPath(expandTilde(project.path));
        if (!QDir(project.path).exists())
            report(issues, ConfigIssue::Warning,
                   QStringLiteral("[[projects]] entry %1: path does not exist: %2")
                       .arg(index).arg(project.path));
        readString(entry, sec, "name", project.name, issues);
        // side_command, side_command_2, side_command_3: one split per command,
        // in this order. A gap (only side_command_2 set) is not an error, it
        // just contributes one command.
        for (const QString &key : sideCommandKeys()) {
            QString command;
            readString(entry, sec, key.toUtf8().constData(), command, issues);
            if (!command.isEmpty())
                project.sideCommands.append(command);
        }
        if (project.name.isEmpty())
            project.name = QFileInfo(project.path).fileName();
        out.append(project);
    }
}

} // namespace

QStringList Config::knownOptionNames()
{
    QStringList names{QStringLiteral("[[projects]]")};
    for (const KnownSection &section : kKnownSections) {
        for (const char *key : section.keys)
            names.append(QStringLiteral("[%1] %2").arg(QLatin1String(section.name),
                                                       QLatin1String(key)));
    }
    return names;
}

QString Config::configPath()
{
    QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    return configDir + "/nvbeam.toml";
}

Config Config::load(const QString &customPath, QList<ConfigIssue> *issues)
{
    Config cfg;
    QString path = customPath.isEmpty() ? configPath() : customPath;

    if (!QFile::exists(path)) {
        // Write default config as commented-out reference
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write(
                "# Nvbeam configuration\n"
                "\n"
                "# [font]\n"
                "# family = \"Monospace\"\n"
                "# size = 10\n"
                "# hinting = \"default\"  # none, slight, medium, full, default\n"
                "# antialiasing = true\n"
                "\n"
                "# [terminal]\n"
                "# follow_cwd = true  # terminal follows nvim working directory\n"
                "# start_expanded = false  # open with the terminal panel visible\n"
                "# height = 300  # startup height in pixels\n"
                "# font = \"\"  # terminal font (empty = use global font)\n"
                "# font_size = 0  # terminal font size (0 = use global)\n"
                "# color_scheme = \"Neoblue\"  # QTermWidget color scheme (default: the [ui] theme's; Neoblue, OneDark,\n"
                "#                           # Dracula, CatppuccinLatte, VimPaper ship with nvbeam)\n"
                "# foreground = \"\"  # override scheme text color, e.g. \"#f8f8f2\" (empty = scheme default)\n"
                "# background = \"\"  # override scheme background color (empty = scheme default)\n"
                "# shell = \"\"  # shell program (empty = system default)\n"
                "# shell_args = []  # arguments passed to shell\n"
                "# exec_command = \"\"  # command to run after shell starts (e.g. \"tmux\")\n"
                "# right_click_paste = false  # PuTTY-style right-click paste\n"
                "# copy_on_select = true  # copy selection to PRIMARY + CLIPBOARD as it is made\n"
                "# word_characters = \":@-./_~?&=%#+\"  # non-alphanumerics kept when a double-click selects a word\n"
                "# antialiasing = true  # font antialiasing in terminal\n"
                "# hinting = \"default\"  # font hinting: none, slight, medium, full, default\n"
                "# scrollback = 1000  # scrollback buffer size in lines\n"
                "# refresh_prompt_on_git_change = false  # WARNING: sends Enter to the bottom terminal's\n"
                "#   command line after a branch switch, to refresh a branch-aware shell prompt. Only\n"
                "#   sent to splits with nothing typed into them; off by default since it injects a\n"
                "#   keystroke into a live shell.\n"
                "\n"
                "# [side_terminal]\n"
                "# width = 400  # startup width in pixels\n"
                "# font = \"\"  # side terminal font (empty = use terminal font)\n"
                "# font_size = 0  # side terminal font size (0 = use terminal font size)\n"
                "\n"
                "# [ui]\n"
                "# ext_popupmenu = true\n"
                "# ext_tabline = true\n"
                "# ext_messages = true\n"
                "# bufferline = true  # show open buffers instead of tabpages\n"
                "# statusline = true  # native statusline (mode, file, position, diagnostics)\n"
                "# git_status = true  # git branch + status counts in the statusline (push-updated, no polling)\n"
                "# gitsigns_branch = false  # take the branch name from gitsigns instead of the built-in git provider\n"
                "# theme = \"dark\"  # chrome palette: dark, catppuccin-latte, vim-paper\n"
                "#                  # (also picks the terminal color_scheme when that is not set)\n"
                "# accent_color = \"#50fa7b\"  # overrides the theme's accent\n"
                "# statusline_divider = \"powerline\"  # powerline, pipe, none\n"
                "# focus_border_color = \"#61afef\"  # 1px border around the focused grid/terminal pane\n"
                "# branch_switcher_font = \"monospace\"  # git branch switcher popup font family\n"
                "# branch_switcher_font_size = 10  # its list rows; the input line is one point larger\n"
                "# window_title = \"\"  # custom title template (empty = default \"Nvbeam - ~/path\",\n"
                "#                     # or \"<project> - ~/path\" after a switcher project pick).\n"
                "#                     # Placeholders: %p project name, %d cwd (~-shortened), %D cwd,\n"
                "#                     # %f file name, %F file path (~-shortened), %% literal %\n"
                "\n"
                "# [mouse]\n"
                "# terminal_selection = true   # terminal-style select/copy when vim mouse= is empty\n"
                "# auto_copy = true            # auto-copy selection to clipboard on release\n"
                "# selection_color = \"#44475a\" # selection highlight color\n"
                "\n"
                "# [session]\n"
                "# restore_window = true    # window size + editor/terminal proportions (WM/Wayland may override)\n"
                "# restore_terminal = true  # terminal split count, proportions, expanded state\n"
                "\n"
                "# [switcher]\n"
                "# keep_running = true  # show the project switcher instead of quitting when nvim exits\n"
                "# max_recent = 20      # recent files/folders kept in the switcher list (each)\n"
                "# path_max_depth = 6   # folder levels path mode searches outside a git repository\n"
                "# path_max_entries = 50000  # cap on the paths path mode searches\n"
                "\n"
                "# Pinned projects, shown on top of the project switcher list.\n"
                "# Repeat the [[projects]] block once per project.\n"
                "# [[projects]]\n"
                "# path = \"~/work/myproject\"\n"
                "# name = \"myproject\"      # optional display name (default: folder name)\n"
                "# side_command = \"claude\" # optional command for the side terminal in this project\n"
                "# side_command_2 = \"nanocoder\" # optional second side terminal split\n"
                "# side_command_3 = \"\"          # optional third side terminal split\n"
                "#\n"
                "# [[projects]]\n"
                "# path = \"~/work/otherproject\"  # only path is required; side terminal runs a plain shell\n"
            );
            file.close();
            qDebug() << "Created default config at:" << path;
        }
        return cfg;
    }

    // Colour settings given explicitly; everything else comes from the theme.
    bool schemeSet = false;
    bool accentSet = false;
    bool focusSet = false;
    bool selectionSet = false;
    try {
        auto data = toml::parse(path.toStdString());

        warnUnknownKeys(data, issues);

        if (const auto *font = sectionTable(data, "font")) {
            readString(*font, "font", "family", cfg.fontFamily, issues);
            readInt(*font, "font", "size", cfg.fontSize, issues);
            readHinting(*font, "font", "hinting", cfg.hinting, issues);
            readBool(*font, "font", "antialiasing", cfg.antialiasing, issues);
        }

        if (const auto *term = sectionTable(data, "terminal")) {
            readBool(*term, "terminal", "follow_cwd", cfg.terminalFollowCwd, issues);
            readBool(*term, "terminal", "start_expanded", cfg.terminalStartExpanded, issues);
            readInt(*term, "terminal", "height", cfg.terminalHeight, issues);
            readString(*term, "terminal", "font", cfg.terminalFont, issues);
            readInt(*term, "terminal", "font_size", cfg.terminalFontSize, issues);
            schemeSet = readString(*term, "terminal", "color_scheme", cfg.terminalColorScheme,
                                   issues);
            readColor(*term, "terminal", "foreground", cfg.terminalForeground, issues);
            readColor(*term, "terminal", "background", cfg.terminalBackground, issues);
            readString(*term, "terminal", "shell", cfg.terminalShell, issues);
            readStringList(*term, "terminal", "shell_args", cfg.terminalShellArgs, issues);
            readString(*term, "terminal", "exec_command", cfg.terminalExecCommand, issues);
            readBool(*term, "terminal", "right_click_paste", cfg.terminalRightClickPaste, issues);
            readBool(*term, "terminal", "copy_on_select", cfg.terminalCopyOnSelect, issues);
            readString(*term, "terminal", "word_characters", cfg.terminalWordCharacters, issues);
            readBool(*term, "terminal", "antialiasing", cfg.terminalAntialiasing, issues);
            readHinting(*term, "terminal", "hinting", cfg.terminalHinting, issues);
            if (readInt(*term, "terminal", "scrollback", cfg.terminalScrollback, issues)) {
                // Clamp to >= 1: the unlimited (-1) and disabled (0) history
                // modes are intentionally not exposed yet.
                cfg.terminalScrollback = qMax(1, cfg.terminalScrollback);
            }
            readBool(*term, "terminal", "refresh_prompt_on_git_change",
                     cfg.terminalRefreshPromptOnGitChange, issues);
        }

        if (const auto *side = sectionTable(data, "side_terminal")) {
            if (readInt(*side, "side_terminal", "width", cfg.sideTerminalWidth, issues))
                cfg.sideTerminalWidth = qMax(150, cfg.sideTerminalWidth);
            readString(*side, "side_terminal", "font", cfg.sideTerminalFont, issues);
            readInt(*side, "side_terminal", "font_size", cfg.sideTerminalFontSize, issues);
        }

        if (const auto *review = sectionTable(data, "review")) {
            if (readInt(*review, "review", "width", cfg.reviewWidth, issues))
                cfg.reviewWidth = qMax(150, cfg.reviewWidth);
            // 0 turns the poll off entirely; anything else is floored in the
            // panel itself, so a tiny value cannot spawn a git run per frame.
            if (readInt(*review, "review", "refresh_ms", cfg.reviewRefreshMs, issues)
                && cfg.reviewRefreshMs < 0) {
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[review] refresh_ms: expected 0 or more (using 0)"));
                cfg.reviewRefreshMs = 0;
            }
            if (readInt(*review, "review", "timeout_ms", cfg.reviewTimeoutMs, issues)
                && cfg.reviewTimeoutMs < 0) {
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[review] timeout_ms: expected 0 or more (using 0)"));
                cfg.reviewTimeoutMs = 0;
            }
            readString(*review, "review", "base", cfg.reviewBase, issues);
            if (readString(*review, "review", "mode", cfg.reviewMode, issues)
                && cfg.reviewMode != QLatin1String("unstaged")
                && cfg.reviewMode != QLatin1String("branch")) {
                // A warning rather than an error: the panel still has to open,
                // and the worktree diff is the mode that always works.
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[review] mode: expected \"unstaged\" or \"branch\" "
                                      "(using \"unstaged\")"));
                cfg.reviewMode = QStringLiteral("unstaged");
            }
            readString(*review, "review", "base_branch", cfg.reviewBaseBranch, issues);
            readString(*review, "review", "font", cfg.reviewFont, issues);
            readInt(*review, "review", "font_size", cfg.reviewFontSize, issues);
            if (readInt(*review, "review", "max_lines", cfg.reviewMaxLines, issues))
                cfg.reviewMaxLines = qMax(0, cfg.reviewMaxLines);
            // A cap on the rows built, not on what is counted: the summary still
            // covers every file. 0 lifts the cap.
            if (readInt(*review, "review", "max_files", cfg.reviewMaxFiles, issues)
                && cfg.reviewMaxFiles < 0) {
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[review] max_files: expected 0 or more (using 0)"));
                cfg.reviewMaxFiles = 0;
            }
            if (readInt(*review, "review", "file_max_height", cfg.reviewFileMaxHeight, issues))
                cfg.reviewFileMaxHeight = qMax(24, cfg.reviewFileMaxHeight);
            readBool(*review, "review", "show_context", cfg.reviewShowContext, issues);
            // The panel filters the context git already wrote, so it can show
            // fewer lines than git, never more.
            readBoundedInt(*review, "review", "context_lines", 0, kMaxReviewContextLines,
                           cfg.reviewContextLines, issues);
            readBool(*review, "review", "image_preview", cfg.reviewImagePreview, issues);
            if (readInt(*review, "review", "image_max_bytes", cfg.reviewImageMaxBytes, issues))
                cfg.reviewImageMaxBytes = qMax(0, cfg.reviewImageMaxBytes);
            readBool(*review, "review", "syntax", cfg.reviewSyntax, issues);
            readColor(*review, "review", "file_color", cfg.reviewFileColor, issues);
        }

        if (const auto *ui = sectionTable(data, "ui")) {
            readBool(*ui, "ui", "ext_popupmenu", cfg.extPopupmenu, issues);
            readBool(*ui, "ui", "ext_tabline", cfg.extTabline, issues);
            readBool(*ui, "ui", "ext_messages", cfg.extMessages, issues);
            if (readString(*ui, "ui", "theme", cfg.uiTheme, issues) && !findTheme(cfg.uiTheme)) {
                report(issues, ConfigIssue::Warning,
                       QStringLiteral("[ui] theme: unknown theme \"%1\" (expected %2; using \"%3\")")
                           .arg(cfg.uiTheme, themeNames().join(QStringLiteral(", ")),
                                defaultThemeName()));
                cfg.uiTheme = defaultThemeName();
            }
            accentSet = readColor(*ui, "ui", "accent_color", cfg.accentColor, issues);
            readBool(*ui, "ui", "bufferline", cfg.bufferline, issues);
            readBool(*ui, "ui", "statusline", cfg.extStatusline, issues);
            readBool(*ui, "ui", "git_status", cfg.uiGitStatus, issues);
            readBool(*ui, "ui", "gitsigns_branch", cfg.uiGitsignsBranch, issues);
            QString divider;
            if (readString(*ui, "ui", "statusline_divider", divider, issues)) {
                if (divider == "powerline" || divider == "pipe" || divider == "none")
                    cfg.statuslineDivider = divider;
                else
                    report(issues, ConfigIssue::Warning,
                           QStringLiteral("[ui] statusline_divider: unknown value \"%1\" "
                                          "(expected powerline, pipe or none)").arg(divider));
            }
            focusSet = readColor(*ui, "ui", "focus_border_color", cfg.focusBorderColor, issues);
            readString(*ui, "ui", "branch_switcher_font", cfg.branchSwitcherFont, issues);
            if (readInt(*ui, "ui", "branch_switcher_font_size",
                        cfg.branchSwitcherFontSize, issues)) {
                // Same bounds the editor and terminal font zoom clamps to. A
                // zero or negative point size makes Qt pick an arbitrary
                // fallback rather than fail, so it is worth catching here.
                if (cfg.branchSwitcherFontSize < kMinFontPointSize
                    || cfg.branchSwitcherFontSize > kMaxFontPointSize) {
                    report(issues, ConfigIssue::Warning,
                           QStringLiteral("[ui] branch_switcher_font_size: %1 is out of range "
                                          "(%2-%3), clamped")
                               .arg(cfg.branchSwitcherFontSize)
                               .arg(kMinFontPointSize).arg(kMaxFontPointSize));
                    cfg.branchSwitcherFontSize = qBound(kMinFontPointSize,
                                                        cfg.branchSwitcherFontSize,
                                                        kMaxFontPointSize);
                }
            }
            if (readString(*ui, "ui", "window_title", cfg.uiWindowTitle, issues)) {
                // Unknown placeholders render literally; flag them so a typo
                // like %P is caught by `nvbeam -k` instead of shipping as-is.
                const QString &tpl = cfg.uiWindowTitle;
                for (int i = 0; i + 1 < tpl.size(); ++i) {
                    if (tpl.at(i) != QLatin1Char('%'))
                        continue;
                    const QChar token = tpl.at(++i);
                    if (!QStringLiteral("pdDfF%").contains(token))
                        report(issues, ConfigIssue::Warning,
                               QStringLiteral("[ui] window_title: unknown placeholder \"%%1\" "
                                              "(expected %p, %d, %D, %f, %F or %%)")
                                   .arg(token));
                }
            }
        }

        if (const auto *mouse = sectionTable(data, "mouse")) {
            readBool(*mouse, "mouse", "terminal_selection", cfg.mouseTerminalSelection, issues);
            readBool(*mouse, "mouse", "auto_copy", cfg.mouseAutoCopy, issues);
            selectionSet = readColor(*mouse, "mouse", "selection_color", cfg.mouseSelectionColor,
                                     issues);
        }

        if (const auto *session = sectionTable(data, "session")) {
            readBool(*session, "session", "restore_window", cfg.sessionRestoreWindow, issues);
            readBool(*session, "session", "restore_terminal", cfg.sessionRestoreTerminal, issues);
        }

        if (const auto *switcher = sectionTable(data, "switcher")) {
            readBool(*switcher, "switcher", "keep_running", cfg.switcherKeepRunning, issues);
            if (readInt(*switcher, "switcher", "max_recent", cfg.switcherMaxRecent, issues))
                cfg.switcherMaxRecent = qBound(0, cfg.switcherMaxRecent, 200);
            readBoundedInt(*switcher, "switcher", "path_max_depth", 1, kMaxPathDepth,
                           cfg.switcherPathMaxDepth, issues);
            readBoundedInt(*switcher, "switcher", "path_max_entries", kMinPathEntries,
                           kMaxPathEntries, cfg.switcherPathMaxEntries, issues);
        }

        readProjects(data, cfg.projects, issues);
    } catch (const std::exception &e) {
        report(issues, ConfigIssue::Error,
               QStringLiteral("failed to parse %1:\n%2").arg(path, QString::fromUtf8(e.what())));
    }

    // The theme fills in every colour the file does not set; an explicit one
    // wins and is written back into the theme, so a widget reading either
    // gets the same colour.
    cfg.theme = *findTheme(cfg.uiTheme);
    const auto resolve = [](bool set, QString &key, QColor &role) {
        if (set && !key.isEmpty())
            role = QColor(key);
        else
            key = role.name();
    };
    resolve(accentSet, cfg.accentColor, cfg.theme.accent);
    resolve(focusSet, cfg.focusBorderColor, cfg.theme.focus);
    resolve(selectionSet, cfg.mouseSelectionColor, cfg.theme.mouseSelection);
    if (!schemeSet)
        cfg.terminalColorScheme = cfg.theme.terminalScheme;

    return cfg;
}

QFont Config::font() const
{
    QFont f(fontFamily, fontSize);
    f.setStyleHint(QFont::Monospace);
    f.setFixedPitch(true);
    f.setHintingPreference(hinting);
    if (!antialiasing) {
        f.setStyleStrategy(QFont::NoAntialias);
    }
    return f;
}
