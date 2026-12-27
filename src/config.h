#pragma once

#include <QString>
#include <QStringList>
#include <QList>
#include <QFont>

#include "theme.h"

/// A problem found while loading the config file
struct ConfigIssue {
    enum Severity { Warning, Error };
    Severity severity;
    QString message;
};

/// A pinned project from [[projects]] in nvbeam.toml. Shown at the top of
/// the project switcher list.
struct ProjectEntry {
    QString path;         // absolute, tilde-expanded folder path
    QString name;         // display name; empty = folder basename
    // Side terminal commands, in the order they were configured (side_command,
    // side_command_2, side_command_3). The side terminal opens one split per
    // command; an empty list means a single plain shell.
    QStringList sideCommands;

    bool operator==(const ProjectEntry &) const = default;
};

/// The TOML keys a [[projects]] entry may carry side terminal commands under,
/// in the order the side terminal opens its splits. Shared by the config
/// parser and the switcher's own projects.toml, so both files spell the
/// option the same way.
inline const QStringList &sideCommandKeys()
{
    static const QStringList keys{QStringLiteral("side_command"),
                                  QStringLiteral("side_command_2"),
                                  QStringLiteral("side_command_3")};
    return keys;
}

/// Application configuration loaded from TOML
struct Config {
    // Font settings
    QString fontFamily = "Monospace";
    int fontSize = 10;               // points
    QFont::HintingPreference hinting = QFont::PreferDefaultHinting;
    bool antialiasing = true;

    // Terminal settings
    bool terminalFollowCwd = true;
    bool terminalStartExpanded = false;   // open with terminal panel visible
    int terminalHeight = 300;             // startup height in pixels
    QString terminalFont;                 // empty = use global font
    int terminalFontSize = 0;             // 0 = use global fontSize
    QString terminalColorScheme = "Neoblue"; // QTermWidget color scheme (Neoblue, OneDark, Dracula ship with nvbeam)
    QString terminalForeground;           // override scheme text color (e.g. "#f8f8f2"); empty = scheme default
    QString terminalBackground;           // override scheme background color; empty = scheme default
    QString terminalShell;                // empty = system default shell
    QStringList terminalShellArgs;        // args passed to shell
    QString terminalExecCommand;          // command executed after shell starts (e.g. "tmux")
    bool terminalRightClickPaste = false; // PuTTY-style right-click paste
    bool terminalCopyOnSelect = true;     // copy selection to PRIMARY + CLIPBOARD as it is made
    // Non-alphanumeric characters that count as part of a word when
    // double-clicking in the terminal. The default extends Konsole's
    // ":@-./_~" with the query-string characters so a double-click selects a
    // whole URL (which Ctrl+Shift+L then opens).
    QString terminalWordCharacters = ":@-./_~?&=%#+";
    bool terminalAntialiasing = true;     // font antialiasing in terminal
    QFont::HintingPreference terminalHinting = QFont::PreferDefaultHinting;
    int terminalScrollback = 1000;        // scrollback buffer size in lines (>= 1)
    // Send a bare Enter to any bottom-terminal split with nothing unsubmitted
    // typed into it after a branch switch (checkout/switch made in nvim or in
    // the terminal itself), so a branch-aware shell prompt picks up the new
    // name. Off by default: it injects a keystroke into a live shell.
    bool terminalRefreshPromptOnGitChange = false;

    // Side terminal (docked next to the minimap, for CLI tools like claude).
    // The commands it runs come from the matching [[projects]] entry's
    // side_command/side_command_2/side_command_3; there is no global default.
    int sideTerminalWidth = 400;          // startup width in pixels
    QString sideTerminalFont;             // empty = use terminal font
    int sideTerminalFontSize = 0;         // 0 = use terminal font size

    // Change review panel (opens to the right of the side terminal and shows
    // the worktree diff, so an agent's changes are reviewable in auto-accept
    // mode, where the IDE bridge never asks for approval).
    int reviewWidth = 600;                // startup width in pixels
    int reviewRefreshMs = 2000;           // poll interval in ms; floored at 250, 0 = no poll
    int reviewTimeoutMs = 10000;          // a git run is killed after this long; 0 = no timeout
    QString reviewBase;                   // revision to diff against; empty = worktree vs HEAD
    QString reviewMode = "unstaged";      // startup comparison: "unstaged" (worktree vs HEAD)
                                          // or "branch" (merge base with the default branch)
    QString reviewBaseBranch;             // branch mode's comparison branch; empty = auto-detect
    QString reviewFont;                   // empty = use terminal font
    int reviewFontSize = 0;               // 0 = use terminal font size
    int reviewMaxLines = 20000;           // cap on the diff lines kept per file
    int reviewMaxFiles = 500;             // rows the panel builds; the rest are counted only (0 = no cap)
    int reviewFileMaxHeight = 600;        // tallest an expanded file grows before it scrolls itself
    bool reviewShowContext = false;       // expand a file to the full hunks instead of the
                                          // changed lines only
    int reviewContextLines = 2;           // unchanged lines kept around each change (0-3)
    bool reviewImagePreview = true;       // show a changed image as an image instead of git's
                                          // "Binary files ... differ" line
    int reviewImageMaxBytes = 10485760;   // larger images are not decoded (10 MiB)
    bool reviewSyntax = true;             // color the code in a diff line by the file's
                                          // language (build with KSyntaxHighlighting only)
    // The panel otherwise has no colors of its own: it draws in the terminal's
    // color scheme (plus the [terminal] foreground/background overrides).
    QString reviewFileColor;              // file name in a row's header; empty = the
                                          // scheme's magenta

    // UI extensions (native chrome)
    bool extPopupmenu = true;
    bool extTabline = true;
    bool extMessages = true;
    bool bufferline = true;           // show open buffers instead of tabpages
    bool extStatusline = true;        // native statusline widget
    bool uiGitStatus = true;          // git branch/status segment in the statusline (push-updated)
    bool uiGitsignsBranch = false;    // take the branch name from gitsigns (vim.b.gitsigns_head)
                                      // instead of the built-in git provider; gitsigns then
                                      // becomes a required plugin for the branch to show at all
    QString uiWindowTitle;            // window title template: %p project, %d cwd (~), %D cwd,
                                      // %f file name, %F file path (~), %% literal; empty = default title
    QString uiTheme = defaultThemeName();  // [ui] theme: palette of nvbeam's own chrome
    Theme theme = *findTheme(defaultThemeName());  // that theme, with the explicit
                                                   // colour keys below applied
    QString accentColor = "#50fa7b";  // greenish accent for native elements; unset = the theme's
    QString statuslineDivider = "powerline"; // "powerline", "pipe", "none"
    QString focusBorderColor = "#61afef"; // 1px border around the focused grid/terminal pane;
                                          // unset = the theme's

    // Git branch switcher popup (the picker under the statusline's git segment).
    // A monospace family is what lets its commit-date column line up; a
    // proportional one still works, the dates just stop aligning exactly.
    QString branchSwitcherFont = "monospace";
    int branchSwitcherFontSize = 10;      // list rows, in points; the input line above them
                                          // renders one point larger

    // Mouse settings
    bool mouseTerminalSelection = true;  // terminal-style selection when vim mouse= empty
    bool mouseAutoCopy = true;           // auto-copy selection to clipboard on release
    QString mouseSelectionColor = "#44475a"; // selection highlight color

    // Session restore
    bool sessionRestoreWindow = true;    // window geometry + editor/terminal split proportions
    bool sessionRestoreTerminal = true;  // terminal split count, proportions, expanded state

    // Project switcher
    QList<ProjectEntry> projects;        // pinned projects, shown on top of the list
    bool switcherKeepRunning = true;     // show the switcher instead of quitting when nvim exits
    int switcherMaxRecent = 20;          // recent files/folders kept in the list (each)
    int switcherPathMaxDepth = 6;        // folder levels path mode's recursive search walks
                                         // outside a git repository
    int switcherPathMaxEntries = 50000;  // paths collected for the recursive search

    // Load config from given path, or standard path if empty.
    // Problems (unknown options, wrong types, invalid values) are collected
    // into issues when given, otherwise logged via qWarning. A bad value
    // never aborts the load; the affected option keeps its default.
    static Config load(const QString &path = {}, QList<ConfigIssue> *issues = nullptr);

    // Returns the configured QFont
    QFont font() const;

    // Every option the file accepts, as "[section] key"
    static QStringList knownOptionNames();

    // Returns the default config file path
    static QString configPath();
};
