# Nvbeam project plan

Open work, in order. Finished work is in `docs/history.md`, task write-ups in
`tasks/completed/`. When an item is done, move it to `docs/history.md`.

## Now

- [ ] Kitty images in the terminal ([task 022](tasks/task-022-terminal-graphics.md), step 3)
  - Done when: `chafa -f kitty` and `kitten icat` show images in the bottom and side terminals, oversized images
    are rejected, and the key parsing, chunk joining and decoding have tests.

## Next

- [ ] `[terminal]` image options, the user's image rendering preferences (task 022, step 5)
  - Done when: images on/off, memory limits and scaling quality are in `Config`, `nvbeam.toml.example` and README, with config tests.
- [ ] Image support detection by tools such as yazi (task 022, step 5)
  - Done when: yazi previews images in the terminal without user configuration.
- [ ] Test the light themes on a light KDE system
  - Done when: both light themes are checked by hand there and any unreadable element is fixed or listed under Bugs.

## Bugs

- [ ] Minimap sometimes does not show the whole file
- [ ] Side terminal has scaling issues when the window is resized, e.g. during tiling

## Later

- [ ] IME, dead key and compose key input: no widget code handles `inputMethodEvent` for the nvim grid yet
- [ ] Native image preview for file browsers (see below)
- [ ] iTerm2 inline images, optional (task 022, step 4)
- [ ] OpenBSD build with the terminal: the fork's pty code is untested there, the port still builds with the terminal off
- [ ] FreeBSD and NetBSD builds
- [ ] Full X11/XLibre support
- [ ] Windows support
- [ ] Fast large file handling
- [ ] Ligatures
- [ ] Ueberzug preview support
- [ ] Comprehensive project documentation with examples on GitHub, approach to be decided
- [ ] Evaluate an alternative to QTermWidget (better font hinting; libghostty-vt is a candidate, see task 022)

### Native image preview

nvbeam handles neither notification yet; `lua/nvbeam-plugin.lua` is an example sender (netrw only).

- [ ] Custom RPC notification handler (`nvbeam_image_show`, `nvbeam_image_hide`)
- [ ] Signal pipeline: NvimProcess → MainWindow → ImageRenderer
- [ ] Bundled Lua plugin (`nvbeam_preview.lua`) with adapter pattern for file browsers: netrw / Lexplore, oil.nvim,
  neo-tree.nvim, snacks.nvim explorer, telescope.nvim (preview pane)
- [ ] Configurable preview position (right half, floating, fixed column)
- [ ] Supported formats: PNG, JPEG, GIF, BMP, WebP, SVG
- [ ] Graceful fallback (no-op when file is not an image)
- [ ] Config option `[preview]` section: enable/disable, max size, position preference

## Blocked or parked

- Image rendering in nvim buffers: waits for the `vim.ui.img` API. Only a placeholder `ImageRenderer` overlay exists.
- Codex file change events: the `codex` TUI exposes none to a third party; only the process that starts
  `codex app-server` receives them (task 001). The review panel covers Codex edits like any other change on disk.

## Decisions

- Claude Code IDE bridge dropped (tasks 002 and 003, unmerged branch `feat/claude-ide-bridge`): `openDiff` only
  arrives when the agent asks for approval, so the diff stayed empty in auto-accept modes. The review panel (task 005)
  reads `git diff` instead and works with any agent.
- The terminal is nvbeam's own qtermwidget fork, built into the binary, until upstream ships image support. Reasoning
  and rejected alternatives are in task 022.

## Upstream issues

### qtermwidget
- `QTermWidget::copyAvailable(bool)` is never emitted (verified in 2.4.0 sources). The only
  emitter is the `TerminalDisplay::selectionChanged()` slot, but the connection from
  `ScreenWindow::selectionChanged` to it is missing in `TerminalDisplay::setScreenWindow()`,
  so there is no usable selection-change notification in the public API.
  - Workaround in nvbeam: copy-on-select (`[terminal] copy_on_select`) installs an event
    filter on the internal `Konsole::TerminalDisplay` widget and copies the selection on
    left-button release (`TerminalPanel::eventFilter`).
  - If fixed upstream, the event filter can be replaced with a plain connect to
    `QTermWidget::copyAvailable`.
- Upstream qtermwidget has no sixel image support ([issue 552](https://github.com/lxqt/qtermwidget/issues/552)); nvbeam's bundled fork adds it (task 022). A build with `-DNVBEAM_SYSTEM_QTERMWIDGET=ON` shows no images.
- No OSC 8 hyperlink support (verified in 2.4.0: `Vt102Emulation` parses no `ESC ] 8 ; ; uri ST`
  sequence, so the URI is discarded and only the display text reaches the screen buffer). TUI
  applications that print a label with a hidden URL are therefore unclickable in nvbeam, and no
  workaround is possible from the outside - the filter chain that produces link hotspots is not
  reachable through the public API either (`TerminalDisplay::filterChain()` needs a header
  qtermwidget does not install).
  - Workaround for the cases that *are* recoverable (scheme-less URLs, links an application wrapped
    across lines): select the link and press Ctrl+Shift+L (`TerminalPanel::openSelectedLink`).
