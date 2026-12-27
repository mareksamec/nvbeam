#pragma once

#include <QWidget>
#include <QSplitter>
#include <QVBoxLayout>
#include <QToolBar>
#include <QAction>
#include <QList>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QColor>
#include <QFrame>

#ifdef NVBEAM_HAS_TERMINAL
#include <qtermwidget.h>
#endif

class QKeyEvent;

struct TerminalConfig {
    QString fontFamily = "Monospace";
    int fontSize = 10;
    bool followCwd = true;
    int height = 300;
    QString colorScheme = "Neoblue";
    QString foreground;       // override scheme text color (e.g. "#f8f8f2"); empty = scheme default
    QString background;       // override scheme background color; empty = scheme default
    QString shell;            // empty = system default
    QStringList shellArgs;
    // Commands to run after the shells start: the panel opens one split per
    // entry and each split remembers its own command. Empty = a single plain
    // shell. Splits the user opens later run nothing.
    QStringList execCommands;
    bool rightClickPaste = false;  // PuTTY-style right-click paste
    bool copyOnSelect = true;      // copy selection to PRIMARY + CLIPBOARD as it is made
    // Non-alphanumeric characters that count as part of a word for
    // double-click selection. Konsole's default is ":@-./_~"; the query-string
    // characters are added so a double-click grabs a whole URL, which is what
    // openSelectedLink() then works on.
    QString wordCharacters = ":@-./_~?&=%#+";
    bool antialiasing = true;
    QFont::HintingPreference hinting = QFont::PreferDefaultHinting;
    int scrollback = 1000;    // scrollback buffer size in lines (>= 1)
    // See Config::terminalRefreshPromptOnGitChange: gates
    // refreshPromptOnBranchChange() itself, so it's a no-op even if MainWindow
    // connects the signal regardless.
    bool refreshPromptOnGitChange = false;
    QColor focusBorderColor = QColor("#61afef"); // 1px border around the focused split
    // Side-panel mode (terminal docked next to the minimap): the panel
    // enforces a minimum width instead of a minimum height, and its toolbar
    // carries the change review toggle.
    bool sidePanel = false;
};

/// VSCode-like embedded terminal panel with split support
class TerminalPanel : public QWidget
{
    Q_OBJECT

public:
    explicit TerminalPanel(const TerminalConfig &cfg, QWidget *parent = nullptr);

    /// Update the working directory (called when nvim cwd changes)
    void setWorkingDirectory(const QString &dir);

    /// Toggle panel visibility
    void toggle();

    /// Whether the panel is currently expanded (visible).
    bool isExpanded() const { return isVisible(); }

    // --- Session save/restore of the split layout ---

    /// Number of terminal splits currently open (>= 1).
    int splitCount() const;
    /// Opaque QSplitter state capturing split proportions.
    QByteArray splitterState() const;
    /// Recreate {count} terminal splits (in addition to the initial one already
    /// present), then optionally reapply saved split proportions.
    void restoreSplits(int count, const QByteArray &splitterState);

    /// Paste system clipboard into the active terminal widget
    void pasteClipboard();

    /// Give keyboard focus to the active terminal widget
    void focusTerminal();

    /// Focus the terminal split at the given index (0-based, in split order).
    /// Returns false if the index is out of range.
    bool focusTerminalAt(int index);

    /// Index (0-based, in split order) of the terminal split that contains
    /// the given widget, or -1 if it is not one of the open terminal splits.
    int indexOfFocused(QWidget *focused) const;

    /// Change the working directory of every open terminal split, regardless
    /// of the followCwd setting (explicit user action via the toolbar button).
    void broadcastCwd(const QString &dir);

    /// Grow (+1) or shrink (-1) the font size of every terminal split in this
    /// panel. The new size is clamped to a sane range and also applies to
    /// splits opened later.
    void changeFontSize(int delta);

    /// Take over the options that can change while shells are running: font,
    /// colours, scrollback, word characters, copy/paste and cwd behavior. The rest of
    /// cfg is ignored. A zoomed font size survives unless the configured size
    /// itself changed.
    void applyLiveConfig(const TerminalConfig &cfg);

    /// Point the panel at a project: dir becomes the working directory and
    /// commands the exec commands (side terminal: the per-project
    /// side_command keys, one split each).
    /// Shells that haven't started yet just get their startup dir/command
    /// fixed up. Running shells are kept and cd'd when neither the old nor
    /// the new command is set; otherwise they are replaced with one fresh
    /// shell per command in dir (typing "cd" into a running interactive tool
    /// would corrupt its input).
    void adoptProject(const QString &dir, const QStringList &commands);

    /// What the active split is running: the command that split was started
    /// with when it has one, otherwise the command line of the foreground
    /// process, so a tool the user launched by typing into a plain shell is
    /// reported too. Empty when only the shell itself is running, and
    /// on platforms without /proc (BSD support is still to come).
    QString runningCommand() const;

    /// Working directory of the active split's shell. qtermwidget reads it
    /// from /proc/<shell pid>/cwd on Linux; elsewhere (BSD) it only knows the
    /// directory the shell started in. Falls back to the panel's own cwd when
    /// there is no split or the shell has not started.
    QString currentWorkingDirectory() const;

    /// Open the first link found in the active split's selection. This is the
    /// fallback for links qtermwidget's own URL filter does not detect (TUI
    /// applications that wrap a URL themselves, or links written without a
    /// scheme): select the link text, then trigger this. Returns false when the
    /// selection holds no link.
    bool openSelectedLink();

signals:
    void visibilityChanged(bool visible);
    /// Emitted when the user clicks the "send cwd" toolbar button; MainWindow
    /// resolves the current nvim cwd and calls broadcastCwd() with it.
    void cwdBroadcastRequested();
    /// Emitted when the user clicks the "terminal cwd to switcher" toolbar
    /// button (bottom panel only); MainWindow opens the project switcher in
    /// path mode at currentWorkingDirectory().
    void switcherAtCwdRequested();
    /// Emitted when the user clicks the review button (side panel only):
    /// MainWindow toggles the change review panel next to this one.
    void changeReviewRequested();

protected:
    void showEvent(QShowEvent *event) override;
    /// Watches the internal terminal display widgets for the copy-on-select
    /// CLIPBOARD copy (qtermwidget only handles PRIMARY itself; see
    /// createTermWidget()).
    bool eventFilter(QObject *watched, QEvent *event) override;

public slots:
    /// Open a plain shell split. This is what the "+" button and its shortcut
    /// do: no exec command is run, so splitting a panel that started an agent
    /// does not start a second copy of it.
    void addTerminal();
    void removeCurrentTerminal();

    /// Refresh every split's shell prompt after a branch switch made outside
    /// nvim (GitStatus::branchChanged). Sends a bare Enter to whichever
    /// splits have no unsubmitted input typed, so a branch-aware prompt
    /// (zsh vcs_info, etc.) picks up the new branch; splits with something
    /// typed are left alone rather than risk submitting it.
    void refreshPromptOnBranchChange();

private:
    /// Background color for the panel chrome (toolbar, splitter, panel
    /// widget): the configured background override, else the scheme's
    /// [Background] color, else black. Keeps areas not covered by the
    /// terminal display from showing through as black bands.
    QColor panelBackgroundColor() const;
    /// Text color for the same chrome, by the same precedence: the configured
    /// foreground, else the scheme's [Foreground], else light grey. The
    /// button, hover and border shades are mixed from it and the background,
    /// so a light scheme gets a light panel without colors of its own.
    QColor panelForegroundColor() const;

    /// Style sheets of the panel chrome, from the colours above.
    void applyPanelStyle();

    /// Add a split running `command` (empty = plain shell) and give every
    /// split an equal share of the panel again.
    void openSplit(const QString &command);

#ifdef NVBEAM_HAS_TERMINAL
    /// `command` is remembered on the widget (property "_nb_command") so a
    /// shell started later - the panel was still hidden - runs the command
    /// belonging to its own split, and runningCommand() can report it.
    QTermWidget *createTermWidget(const QString &command);
    /// Build the terminal QFont from the current config (family, size,
    /// hinting, antialiasing).
    QFont terminalFont() const;
    /// Color scheme name/path to pass to QTermWidget::setColorScheme(). When
    /// foreground/background overrides are configured, this generates a
    /// derived .colorscheme file in the cache dir and returns its full path;
    /// otherwise it returns the configured scheme name unchanged. The result
    /// is computed once and cached in m_schemeResolved.
    QString effectiveColorScheme();
    /// Wrap a terminal widget in a QFrame so its border is paintable via
    /// stylesheet (QTermWidget itself does its own custom painting and
    /// ignores QSS border properties).
    QFrame *wrapTerminal(QTermWidget *term);
    /// Apply the focus-highlight border to the split containing `focused`
    /// and clear it on every other split.
    void updateFocusHighlight(QTermWidget *focused);
    /// Right-click handler: offers Open/Copy Link when a link was detected
    /// under the cursor, and otherwise falls back to the configured
    /// PuTTY-style paste.
    void showContextMenu(QTermWidget *term, const QPoint &pos);
    /// Update the "unsubmitted input" heuristic for `term` from a key event
    /// on its internal display widget. The classification itself lives in
    /// lineInputEffect() (terminalkeys.h), which is where the rules and their
    /// rationale are documented.
    void markLineDirty(QTermWidget *term, QKeyEvent *event);

    QTermWidget *m_currentTerm = nullptr;
    QList<QTermWidget *> m_terminals;
    QHash<QTermWidget *, QFrame *> m_wrapperFor;
    QHash<QTermWidget *, bool> m_lineDirty;
#endif

    QSplitter *m_splitter = nullptr;
    QToolBar *m_toolbar = nullptr;
    TerminalConfig m_cfg;
    int m_configuredFontSize = 0; // m_cfg.fontSize before any zooming
    QString m_cwd;
    QString m_schemeResolved; // cached result of effectiveColorScheme()

    static constexpr int kMinHeight = 80;  // minimum panel height in pixels when resizing
    static constexpr int kMinWidth = 150;  // minimum panel width in side-panel mode
    static constexpr int kMinFontSize = 4;   // font-size clamp for Ctrl+-/Ctrl+=/Ctrl+wheel
    static constexpr int kMaxFontSize = 72;
};
