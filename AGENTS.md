# nvbeam

Qt6/C++20 GUI for `nvim --embed` over msgpack-RPC, with a native terminal,
minimap, git UI and change review panel. Neovim 0.10+, Qt 6.2+. Unix first
(Linux, then the BSDs); keep code portable, Windows is planned.

## Commands

```sh
cmake --preset dev         # once, and after CMake changes; writes build-dev/
cmake --build --preset dev
ctest --preset dev
```

clangd reads its flags from `build-dev/`. If it reports missing Qt headers, the
preset has not been configured. `build/` is the user's own release build.

## Architecture

- `nvbeam_core` (list in `CMakeLists.txt`): config, session, git, diff and path
  handling. No widgets, no nvim. A change there comes with a test in `tests/`.
- `NvimProcess` speaks RPC, `GridWidget` paints the multigrid UI, `MainWindow`
  owns the widgets and the wiring between them.
- Widgets emit signals and do not call Neovim themselves. Anything that would
  take several RPC round trips belongs in a helper in `lua/`.
- The terminal is nvbeam's qtermwidget fork, pinned in
  `cmake/BundledQTermWidget.cmake`. The two PKGBUILDs repeat the pinned commit
  as `_qtw_commit`; bump all three together.

## Invariants

- Never poll or send RPC on a bare nvim `flush`: every request makes nvim emit
  another one, which becomes an endless loop (see `m_flushDirty`).
- Never block the UI thread on git, file scans or diff parsing.
- Work added to a redraw, poll or resize needs a measurement.
- The build must work with `NVBEAM_TERMINAL` and `NVBEAM_SYNTAX` off, and with
  `NVBEAM_SYSTEM_QTERMWIDGET` on.
- Values a user may want to change go in `Config`. A new key also needs
  `nvbeam.toml.example` (commented out), README, `tests/tst_config.cpp` and the
  list in `src/configreload.cpp`, which says if it changes without a restart.
- Text input through IME, dead keys and compose keys is not implemented yet
  (`PROJECT.md`). Look at how other Neovim GUIs handle it before changing input.

## Code

- Readable over clever: less experienced programmers maintain this too.
- Comment main functions and non-obvious methods; explain why, not what.
- Search the web for current docs when adding or upgrading a dependency, or when
  relying on an API or repository state that the installed headers and the
  sources here do not show.

## Verification

- Run the build and `ctest` yourself.
- Run the app offscreen yourself for wiring, RPC and log checks (`verify` skill
  in `.claude/skills/`). Never start it on the user's display.
- Ask the user to check what offscreen cannot show: visuals, input feel,
  Wayland and HiDPI. Say exactly what to try.
- Report what was not verified.

## Planning

Open work is in `PROJECT.md`, active specs in `tasks/`. `docs/history.md` and
`tasks/completed/` are history: read them for the reasoning behind a feature.
