# Nvbeam history

Completed work by phase, moved out of `PROJECT.md` on 2026-12-27. Items still
open at that point are listed in `PROJECT.md`, which is the current plan; the
unchecked boxes were left out here. Details of finished tasks are in
`tasks/completed/`.

## Phase 1: Skeleton + Connection ✓
- [x] CMake project scaffold with Qt6
- [x] Neovim process management (`nvim --embed`, msgpack-RPC over stdin/stdout)
- [x] `nvim_ui_attach` with `ext_linegrid`
- [x] Grid renderer painting the character grid from `grid_line` events

## Phase 2: Input + Usability ✓
- [x] Keyboard input (Qt key events → Neovim input notation)
- [x] Mouse input (clicks, scroll, drag)
- [x] Cursor rendering (block/beam/underline per mode, blinking)
- [x] Resize handling (`nvim_ui_try_resize`)

## Phase 3: Visual Polish ✓
- [x] Font configuration (family, size, bold/italic, hinting, antialiasing)
- [x] `ext_hlstate` semantic highlights
- [x] Smooth scrolling
- [x] TOML config loading (`~/.config/nvbeam/nvbeam.toml`)

## Phase 4: Multi-grid + UI Chrome ✓
- [x] `ext_multigrid` (per-window grids, floating windows, z-ordering)
- [x] Native `ext_cmdline`, `ext_popupmenu`, `ext_tabline` and `ext_messages`, configurable in `[ui]`
- [x] Native statusline (mode, file, position, diagnostics, configurable segments)

## Phase 5: Terminal + Advanced
- [x] Embedded QTermWidget (splits, follows nvim cwd)
- [x] Minimap (buffer content + highlight data)

## Phase 7: Improvements
- [x] Statusline dividers and selectable statusline text
- [x] Terminal-like mouse selection in nvim buffers when `mouse=` is empty, with auto-copy (`[mouse]` config)
- [x] Terminal splits: Ctrl+Shift+E splits, Ctrl+Shift+W closes, a button sends nvim's cwd to all terminals
- [x] Opening a folder ignores session restore and points nvim and the terminals at it
- [x] Ctrl+Tab cycles between the terminals and the nvim area
- [x] Side terminal next to the minimap for CLI agents, with per-project command and its own font
- [x] Ctrl+-/Ctrl+= and Ctrl+wheel change the terminal font size
- [x] Keep nvbeam running when nvim exits (`[switcher] keep_running`)
- [x] Project switcher: KRunner-style fuzzy search over pinned projects and recents, per-project side command
- [x] Window title `<project> - ~/path`, configurable via `[ui] window_title` placeholders
- [x] Config validation (`nvbeam -k`), unknown or invalid options reported as warnings
- [x] Terminal copy-on-select to PRIMARY + CLIPBOARD (`[terminal] copy_on_select`)
- [x] Fixed buffer separator artifacts and clipped error messages (`ext_messages` log below the buffer)
- [x] Git status in the statusline, push-updated via nvim autocmds and a `.git` watcher

## Phase 8: Text selection mode
- [x] Text selection mode (Ctrl+Shift+. or ⌶ button, Shift+drag one-shot): terminal-style selection without nvim visual mode, copied to CLIPBOARD + PRIMARY
- [x] Selection is clamped to its starting grid and follows the text on scroll
- [x] Fixed multi-line selections copying empty lines (grid 1 excluded from hit testing)
- [x] Shift+double-click selects and copies a word

## Pipeline adjustments
 - [x] Allow to publish release build from branch
 - [x] Do not run build pipelines in PR/branch when only .md files are updated (`paths-ignore` in `ci.yml`, also covers `tasks/`, `packaging/` and sample configs)
 - [x] OpenBSD build pipeline (manual `.github/workflows/openbsd.yml`) and port skeleton in `packaging/openbsd/`

## Fixes/Adjustments

### General
- [x] `-c` switch for a custom config file path
- [x] Example config file in the project root
### Term
- [x] Sixel images in the terminal through the bundled qtermwidget fork (task 022, v0.3.5), tested in the app with `chafa`, also on a scaled monitor
- [x] Shift+Insert and Ctrl+Shift+V paste the clipboard into the terminal
- [x] Optional PuTTY-style right-click paste
- [x] Terminal font antialiasing and hinting options
### Improvements 2026-08-03
- [x] Shift+Tab reaches the terminal instead of moving Qt focus (`MainWindow::focusNextPrevChild()`)
- [x] Terminal links: right-click Open/Copy Link, Ctrl+Shift+L opens the selected link, `[terminal] word_characters`
- [x] Side terminal starts collapsed when the launch has no `side_command`
- [x] `[side_terminal] width` is per split and remembered across sessions
- [x] Ctrl+Shift+X maximizes the editor, restoring the previous panel state on the second press
- [x] Bottom terminal prompt refresh on branch change (`[terminal] refresh_prompt_on_git_change`, off by default)

### Git segment 2026-08-21
- [x] Git segment follows checkouts made outside the app (directory watches, refresh on window activate)
- [x] Branch name comes from the built-in provider; `[ui] gitsigns_branch` restores gitsigns precedence

### Improvement segment 2026-08-31
- [x] Git segment tooltip lists changed and untracked files (capped at 20) and ahead/behind counts
- [x] Git branch switcher (click the git segment or Ctrl+Shift+B): fuzzy list, checkout, create branch
- [x] Ctrl+-/Ctrl+= and Ctrl+wheel change the nvim buffer font size (session only)
- [x] Ctrl+Shift+X also maximizes the bottom or side terminal
- [x] Project switcher path mode (Ctrl+D) with Tab completion against the directory tree
- [x] Create a new folder from the project switcher (Ctrl+N or the folder button)

## Side TERM - AI agent features

### Claude
[x] **Support diff view**
- [x] Diff view can be expanded next to the side term
- [x] Add button and a keyboard shortcut for it
- [x] Change review panel (Ctrl+Shift+R): live per-file diffs of the worktree or branch, syntax colors, image diffs
- Dropped: the Claude Code IDE bridge (tasks 002 and 003, unmerged branch `feat/claude-ide-bridge`). It needed no CLI
  detection (Claude connects through environment variables, whatever the alias), but `openDiff` only arrives when the
  agent asks for approval, so the diff stayed empty in auto-accept modes. The review panel (task 005) reads `git diff`
  instead and works with any agent.

### Codex (ChatGPT)
- Parked: the `codex` TUI exposes no file change events to a third party; only the process that starts
  `codex app-server` receives them (task 001). The review panel covers Codex edits like any other change on disk.


## Project rename
- [x] Renamed neobeam -> nvbeam across build, app identity, packaging, Lua/RPC names and docs; no migration of old user state


## New feature pack

[x] **Diff view adjustment**
- [x] Add some context to diff viewer to see 1-2 lines before and after added/removed content 
- [x] Fix bug, where nvbeam would freeze when diff viewer is expanded a file is being edited.
- [x] Diff viewer sometimes causes High CPU spikes when many new lines are added to a file or when a big new file is created.

[x] **File switcher**
- [x] After pressing Ctrl+P and then Ctrl+D the file switcher always prepends ~/ when the user is typing. Sometimes two ~/~/ end up being in front of the path
- [x] Real fzf search tree in Ctrl+D mode - show more fuzzy options and sub-folders

[x] **Light theme**
- [x] Create a light themes: Catpuccin Late and vim-paper

## Feature pack 2026-11-30 (v0.3.2)

[x] **Terminal to switcher**
- [x] ↑ button next to ↓ (Ctrl+Shift+Up) opens the bottom terminal's cwd in the switcher's path mode

[x] **Persistent project switcher**
- [x] Switcher stays open, with its text, when switching to another window or opening the input's context menu

[x] **File dialog**
- [x] Browse button in the switcher (Ctrl+O file, Ctrl+Shift+O folder) opens the system file dialog: KDE's dialog with Dolphin's Places and bookmarks on Plasma
- [x] Qt's fallback dialog lists the standard folders and the user-places.xbel bookmarks

## Releases 2026-12 (v0.3.3 - v0.3.6)
- [x] Release deb and rpm ship the embedded terminal, Ubuntu CI job builds with the terminal on Ubuntu 26.04
- [x] README screenshot
- [x] Review panel stays responsive on large change sets and no longer hangs in a layout loop

## Unreleased
- [x] `:restart` and Ctrl+Shift+F5 restart nvim in place: nvbeam follows the "restart" UI event to the new server.
  Before, it opened an empty nvim and left the new server running
- [x] Saving `nvbeam.toml` applies fonts, themes, colors, mouse, terminal, review and switcher options and projects to
  the running window, and names the changed options that need a restart
