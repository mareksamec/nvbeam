#pragma once

#include <QWidget>
#include <QLabel>
#include <QListWidget>
#include <QTabBar>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QVariant>
#include <QPainter>
#include <QPaintEvent>
#include "gitstatus.h"
#include "theme.h"
#include <QTextFormat>
#include <QToolBar>

class QPlainTextEdit;
class QPushButton;

/// Native popup menu widget
class PopupmenuWidget : public QWidget
{
    Q_OBJECT
public:
    explicit PopupmenuWidget(const Theme &theme, QWidget *parent = nullptr);
    void setTheme(const Theme &theme);
    void show(const QVariantList &items, int selected, int row, int col,
              int grid, int cellWidth, int cellHeight);
    void select(int idx);
    void hidePopup();

private:
    QListWidget *m_list;
};

/// Native tabline widget (can show tabpages or buffers)
class TablineWidget : public QTabBar
{
    Q_OBJECT
public:
    explicit TablineWidget(const Theme &theme, QWidget *parent = nullptr);
    void setTheme(const Theme &theme);
    void update(int curtab, const QVariantList &tabs);
    void updateBuffers(const QVariantList &buffers, int currentBuf);

signals:
    void tabSelected(int tabId);
    void bufferSelected(int bufId);
    /// Buffers the user asked to close from the context menu, in bufferline
    /// order. The widget itself performs no Neovim call.
    void closeBuffers(const QVector<int> &bufIds);

private:
    /// Right-click menu (buffer mode only): close the tab under the cursor,
    /// the others, or everything on one side of it.
    void showContextMenu(const QPoint &pos);

    Theme m_theme;
    QVector<int> m_tabIds;
    bool m_bufferMode = false;
};

/// Native command line bar (ext_cmdline, implied by ext_messages): renders the
/// active : / ? / prompt line with a block cursor while nvim keeps handling
/// the input. Hidden when no cmdline is active. cmdline_block_* events
/// (multi-line :function input) are not rendered.
class CmdlineWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CmdlineWidget(const Theme &theme, QWidget *parent = nullptr);
    void setTheme(const Theme &theme);

public slots:
    void showCmdline(const QVariantList &content, int pos, const QString &firstc,
                     const QString &prompt, int indent, int level);
    void setPos(int pos, int level);
    void hideCmdline();
    void setSpecialChar(const QString &c, bool shift);

private:
    void render();

    QLabel *m_label;
    QString m_accent;
    QString m_onAccent;   // text drawn on the accent: the block cursor's character
    QString m_firstc, m_prompt, m_content, m_special;
    int m_bytePos = 0; // cursor position, a byte offset into m_content's UTF-8
    int m_indent = 0;
};

/// Toolbar of a side or bottom panel. Keeps its margins and spacing when a style
/// sheet changes, its own or a parent's: Qt would take new ones from the sheet,
/// and the buttons would move on every theme change.
class PanelToolBar : public QToolBar
{
    Q_OBJECT
public:
    using QToolBar::QToolBar;

protected:
    void changeEvent(QEvent *event) override;
};

/// Native message area (ext_messages): a timestamped log of msg_show events,
/// two lines tall by default, expandable via a "Messages" header button.
/// Text is mouse-selectable and auto-copies on release like the statusline.
class MessageWidget : public QWidget
{
    Q_OBJECT
public:
    explicit MessageWidget(const Theme &theme, QWidget *parent = nullptr);
    /// Also recolours the messages already in the log.
    void setTheme(const Theme &theme);
    /// Move keyboard focus into the log, expanding it first so arrow/page
    /// keys have something to scroll (Ctrl+Shift+M).
    void focusLog();
    bool logHasFocus() const;
    /// Collapse back to the two-line view (Ctrl+Shift+M out; a plain click
    /// away leaves the pane expanded).
    void collapse();
    /// Fully hide the panel (the "x" button), handing its space back to the
    /// grid. Restored via Ctrl+Shift+M / showPanel().
    void hidePanel();
    /// Restore a panel hidden by hidePanel(), at its previous expand state.
    void showPanel();
    /// An nvim message: `content` is a list of [attr_id, text, ...] chunks.
    void showMsg(const QString &kind, const QVariantList &content, bool replaceLast);
    /// A message of nvbeam's own, with one of nvim's kinds ("echomsg", "wmsg",
    /// "echoerr") to pick its colour.
    void showText(const QString &kind, const QString &text);
    void clear();
    void showMode(const QVariantList &content);
    void showRuler(const QVariantList &content);

signals:
    /// Emitted just before a height-affecting change (expand/collapse,
    /// hide/show) is applied, carrying the panel's total height in pixels
    /// once the change lands. Lets the grid's nvim-side resize be requested
    /// immediately instead of waiting for Qt's deferred layout pass to fire
    /// GridWidget::resizeEvent.
    void aboutToResize(int newHeightPx);

private:
    /// What a piece of log text is, stored in its format so its colour can
    /// follow the theme.
    enum class LogRole { Text, Stamp, Warning, Error };
    QTextCharFormat logFormat(LogRole role) const;

    void applyHeight();
    /// Predicts the panel's total height once applyHeight()/hide()/show()
    /// takes effect, from the current geometry and m_expanded — used to
    /// populate aboutToResize() before the change actually happens.
    int targetHeight() const;

    QPlainTextEdit *m_log;
    QPushButton *m_toggle;
    QPushButton *m_hideButton;
    QLabel *m_modeLabel;
    // Document position where the last message starts, so replace_last can
    // overwrite it in place (nvim uses it for progress-style updates).
    Theme m_theme;
    int m_lastMsgPos = -1;
    bool m_expanded = false;
};

/// Native statusline widget displaying mode, file, position, diagnostics
class StatuslineWidget : public QWidget
{
    Q_OBJECT
public:
    explicit StatuslineWidget(const Theme &theme, const QString &dividerStyle = "powerline",
                              QWidget *parent = nullptr);
    void setTheme(const Theme &theme);

    /// Update all statusline segments from Neovim state
    void updateStatus(const QVariantMap &data);

    /// Take the branch name from gitsigns (vim.b.gitsigns_head, pushed by
    /// lua/statusline.lua) instead of the built-in GitStatus provider. Off by
    /// default: the provider runs `git` itself, so no plugin is needed and the
    /// name cannot lag behind gitsigns' own detection.
    void setGitsignsBranch(bool enabled);

    /// Update the current mode display
    void setMode(const QString &mode);

    /// Turn the git segment into a click target for the branch switcher
    /// (VSCode-style). Enabled by MainWindow only when a branch switcher
    /// exists, so the segment does not advertise a click that does nothing.
    void setGitSegmentClickable(bool clickable);

    /// The git segment widget, for anchoring the branch switcher popup under
    /// it. Hidden while the current directory is not a repository.
    QWidget *gitSegment() const { return m_branchLabel; }

signals:
    /// The git segment was clicked (no text selected). MainWindow answers by
    /// toggling the branch switcher.
    void gitSegmentClicked();

public slots:
    /// Update the git segment (branch + staged/modified/untracked and
    /// ahead/behind counts) from the push-model GitStatus provider.
    void updateGit(const GitStatusInfo &info);

private:
    // Per-segment selectable labels (concrete types live in the .cpp).
    QLabel *m_modeLabel = nullptr;
    QLabel *m_branchLabel = nullptr;
    QWidget *m_branchIcon = nullptr;   // git glyph leading the branch segment
    QLabel *m_fileLabel = nullptr;
    QLabel *m_diagLabel = nullptr;
    QLabel *m_encLabel = nullptr;
    QLabel *m_posLabel = nullptr;
    // One trailing divider per segment slot, in slot order.
    QVector<QWidget *> m_dividers;

    QString m_dividerStyle;
    Theme m_theme;
    QString m_mode = "NORMAL";
    QString m_file;
    QString m_branch;   // from statusline.lua (gitsigns); used only when m_gitsignsBranch
    bool m_gitsignsBranch = false;
    bool m_gitClickable = false; // git segment opens the branch switcher
    GitStatusInfo m_git; // from the Qt-side GitStatus provider
    QString m_diag;
    QString m_pos;
    QString m_encoding;
    QColor modeColor() const;

    /// Rebuild label text/colours/visibility and divider colours in place.
    void refresh();
};
