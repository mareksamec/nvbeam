# Task 019: send the terminal cwd to the project switcher

## Problem

The terminal toolbar's `↓` button (Ctrl+Shift+Down) sends nvim's cwd to all
terminals. There is no way back: after `cd`-ing somewhere in a terminal, the
user has to retype that path in the switcher (Ctrl+Shift+P, Ctrl+D) to open
it as a project or to create a folder there.

## Change

1. **Button:** an `↑` action next to `↓` in the bottom terminal's toolbar
   (`TerminalPanel` constructor, `src/terminalpanel.cpp`), tooltip
   "Open terminal cwd in project switcher" with the shortcut hint. Not added
   to the side terminal: it usually runs a CLI agent, not a shell the user
   navigates with.
2. **Shortcut:** `Shortcuts::terminalCwdToSwitcher()` = Ctrl+Shift+Up in
   `src/shortcuts.h`, the mirror of `broadcastCwd()` (Ctrl+Shift+Down). Bound
   in `MainWindow` the same way as `termCwdShortcut`, acting on the bottom
   panel.
3. **Reading the cwd:** `TerminalPanel::currentWorkingDirectory()` returns
   `QTermWidget::workingDirectory()` of the active split. On Linux qtermwidget
   reads it from `/proc/<shell pid>/cwd`; where that is not available it
   returns the directory the shell started in, so fall back to `m_cwd` when
   it is empty. Note the BSD limitation in a comment, as `runningCommand()`
   does.
4. **Opening the switcher:** `TerminalPanel` emits
   `cwdToSwitcherRequested(dir)`. `MainWindow` opens the switcher in path mode
   with `dir` as the base directory, so the input reads `<dir>/` with its
   contents listed. `SwitcherWidget` gets a public way to open in path mode
   (e.g. `openPath(items, baseDir)`), sharing the body of `open()`; `Mode`
   stays private. Using `dir` as the base directory also makes relative paths
   typed afterwards resolve against the terminal's cwd, which is what the
   user is looking at.
5. **Next steps reuse existing flows:** Enter opens the folder as a project,
   Ctrl+N creates a subfolder (task 018), Ctrl+P pins it.
6. If the switcher is already open, the action reopens it in path mode at the
   terminal's cwd, replacing what was typed.

## Decisions

- Bottom terminal only, with a shortcut (agreed 2026-11-30).
- No config key.

## Verification

- Manual: `cd` into a folder in a bottom terminal split, click `↑`: the
  switcher opens in path mode at that folder; Enter opens it in nvim and the
  terminals follow. Same with Ctrl+Shift+Up while the terminal and while the
  grid has focus. With two splits in different folders, the active split's
  folder is used. Tooltip shows the shortcut.
