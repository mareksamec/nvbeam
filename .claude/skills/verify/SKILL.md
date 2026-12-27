---
name: verify
description: Build and exercise nvbeam headless to verify changes end-to-end - offscreen GUI runs, category-gated debug traces, RPC-level Lua testing against a live nvim.
---

# Verifying nvbeam changes

nvbeam is a Qt6 GUI wrapping an embedded `nvim --embed` over msgpack-RPC. It can be exercised without a display. Use this for wiring, RPC and log checks; ask the user to check visuals, input feel, Wayland and HiDPI.

## Build

```bash
cmake --preset dev          # once, and after CMake changes
cmake --build --preset dev
ctest --preset dev
```

clangd needs the preset configured (`.clangd` points at `build-dev/`). The cmake build is the source of truth.

## Run headless (offscreen)

```bash
export XDG_CONFIG_HOME=$(mktemp -d) XDG_STATE_HOME=$(mktemp -d)  # keep the user's session.ini and shada untouched
QT_QPA_PLATFORM=offscreen \
QT_FORCE_STDERR_LOGGING=1 \
QT_LOGGING_RULES="nvbeam.*.debug=true" \
timeout -k 2 8 ./build-dev/nvbeam <file-or-dir> > /tmp/nb.log 2>&1
grep -a "nvbeam\." /tmp/nb.log
```

Traps that cost time before, in order of obscurity:

- **Use throwaway XDG directories.** The app rewrites `session.ini` (recent files, window layout) in the config directory. They also hide the user's nvim config; when a check needs a specific nvbeam config, pass it with `-c`.
- **Arch Qt logs to journald** when stderr is not a tty. Without `QT_FORCE_STDERR_LOGGING=1` the log file is completely empty even though the app runs fine.
- **Redirect to a file, never a pipe.** The app spawns children (nvim, zsh via QTermWidget) that inherit stderr; a pipe into `grep`/`head` never sees EOF and the shell hangs until the outer timeout.
- **Use `timeout -k 2 <secs>`.** The app does not exit on its own, and teardown (`NvimProcess::stop` waitForFinished) can survive plain SIGTERM.
- The app behaves normally under `QT_QPA_PLATFORM=offscreen`: nvim attaches, timers fire, widgets report `isVisible() == true`. Give it 6-8 s so debounced timers (e.g. the 300 ms minimap scan) get to fire.

## Debug traces

Permanent `QLoggingCategory` trace points live in `src/logging.h`/`logging.cpp`, silent by default (threshold `QtWarningMsg`). Enable per run via `QT_LOGGING_RULES`:

- `nvbeam.minimap.debug=true` - minimap view polls + content scans
- `nvbeam.redraw.debug=true` - every nvim redraw event name (very chatty)
- `nvbeam.messages.debug=true` - nvim's `ext_messages` stream, including `E...:` errors
- `nvbeam.title`, `nvbeam.focus`, `nvbeam.session`, `nvbeam.config`, `nvbeam.review` - the matching feature

Add new categories there instead of sprinkling temporary `qDebug()` calls; they cost nothing when disabled.

## New signal or RPC wiring

For a Qt signal (focus, resize, activation...) newly wired to `m_nvim->request(...)` or `notify(...)`:

1. Trace the call site with a fitting category, or a new `nvbeam.<feature>` one. It can stay in permanently.

   ```cpp
   qCDebug(nbFeature) << "<trigger>" << "-> sending" << method << args;
   ```

2. Run headless as above with `QT_LOGGING_RULES="nvbeam.<feature>.debug=true;nvbeam.messages.debug=true"`.
3. The feature's line proves the handler fired and shows the method and arguments sent. An `E...:` line from `nvbeam.messages` means nvim rejected the command.

This proves the wiring, not the visible result: `doautocmd FocusGained` firing does not show that a file was reloaded. When the effect is nvim state, query it with a further RPC call (buffer lines, `&modified`). When it depends on real focus changes or other things offscreen mode cannot simulate, say so and ask the user for a manual check.

## Testing bundled Lua (lua/*.lua)

Syntax check (compiles, does not execute):

```bash
nvim --clean --headless "+lua assert(loadfile('lua/minimap.lua'))" +q
```

Full-fidelity RPC test - registers and calls the scripts through real msgpack-RPC, exactly like the GUI does (conversions Lua<->msgpack included, which `luafile` alone does not exercise):

```bash
nvim --headless --listen /tmp/nb.sock somefile.lua &
sleep 1
nvim --clean --headless +'lua
local chan = vim.fn.sockconnect("pipe", "/tmp/nb.sock", {rpc=true})
local src = table.concat(vim.fn.readfile("lua/minimap.lua"), "\n")
print(pcall(vim.rpcrequest, chan, "nvim_exec_lua", src, {}))
print(vim.inspect(vim.rpcrequest(chan, "nvim_exec_lua", "return nvbeam and nvbeam.minimap_view()", {})))
vim.rpcrequest(chan, "nvim_command", "qa!")' +q
```

The helper scripts register functions into `_G.nvbeam` (see the ready handler in `src/mainwindow.cpp`); the GUI then calls one-line `return nvbeam.*()` chunks.

## Config validation

```bash
./build-dev/nvbeam -k          # validates ~/.config/nvbeam/nvbeam.toml, exit != 0 on issues
./build-dev/nvbeam -c path -k  # validate a specific config file
```

## Known behavioral gotcha

nvim re-emits a `win_viewport_margins` + `tabline_update` + `flush` redraw batch after every RPC request it serves. `GridWidget` therefore only emits `flushed()` for batches carrying real content events (`m_flushDirty`); anything that reintroduces polling on bare flushes recreates an infinite RPC feedback loop (the historical 20-25% idle CPU bug). When touching poll/flush plumbing, verify with `nvbeam.redraw.debug=true` that event traffic goes quiet a few seconds after startup.
