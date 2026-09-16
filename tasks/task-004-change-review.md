# Task 004: review the changes an agent already made

## Why

Task 002/003 built the approval diff: the CLI calls `openDiff`, neobeam renders
it as a Neovim diff tab and the CLI blocks until the user accepts or rejects.
That only happens when Claude asks for permission. In auto-accept mode (and in
bypass mode) there is no permission request, so `openDiff` is never called and
the diff button stays dark, which is exactly what the first end-to-end test
showed: the bridge connected, served `tools/list` and `closeAllDiffTabs`, and
was never asked for a diff.

The Claude Code web client still shows a diff in that mode, because it is not
showing an approval prompt. It shows the changes that are already on disk,
taken from git: a file list with `+N -M` per file, each expandable into a
side-by-side diff. Nothing in the IDE protocol is involved.

This task adds that second view to neobeam. The two complement each other:

| | approval diff (task 003) | change review (this task) |
|---|---|---|
| when | before the write, CLI blocked | any time, after the fact |
| source | contents sent by the CLI | git |
| accept/reject | yes | no, review only |
| auto-accept mode | never fires | works |

## Non-goals

- No accept/reject. The changes are already written; undoing them is git's job.
- No new diff engine. Neovim renders it, as in task 003.
- No filesystem watcher. A file written by an agent touches neither `.git` nor
  any nvim buffer, and inotify does not recurse, so watching a project tree
  means one watch per directory and a rebuild on every mkdir. The view polls
  git instead; see "Staying current" below for what keeps that cheap.

## Rendering

`diffview.nvim` is that exact UI (file panel with per-file counts, side-by-side
diff, its own tab) and it is a common plugin. When it is loadable, use it.

neobeam must not depend on a user plugin, so there is a built-in fallback: the
output of `git diff` in a scratch buffer with `filetype=diff` and one fold per
file, plus the untracked files listed at the end (`git diff` does not report
them, and a file an agent has just created is exactly the interesting case).

Both live in `lua/changereview.lua`, behind one entry point:

```
neobeam.change_review_open(base, refresh_ms)  -- base: "" (worktree vs HEAD) or a git revision range
```

It reuses whatever it opened last time rather than stacking tabs: an existing
diffview view is focused and refreshed (`lib.views`, matched on `view.tabpage`),
and the fallback buffer is re-rendered in place.

## Staying current

An open view refreshes itself, so changes an agent writes appear without
pressing anything. The loop is a `vim.uv` timer started when the view opens and
stopped when it goes away, and it is bounded on three sides:

- It runs git only while the view is the current tab. A review left open in a
  background tab costs nothing; returning to it (`TabEnter`, `FocusGained`)
  checks immediately instead of waiting out the interval.
- Git runs through `vim.system`, never `systemlist`, so a slow repository
  cannot stall typing. A tick that is still running blocks the next one.
- The output is compared against what was last rendered, and the buffer is only
  rewritten when it differs. A quiet repo costs one `git diff` per interval and
  no redraw. On redraw each window's cursor is restored, so a refresh never
  moves the line being read.

`[ui] review_refresh_ms` sets the interval (default 2000, floor 250); 0 turns
the loop off and leaves the button refreshing on press.

Losing the view is not always terminal: a tick can fire while `:tabnew` is
still running, before the window has its buffer. The loop tolerates
`MISSING_TICKS` consecutive misses before it stops.

## Base revision

Default is the worktree against `HEAD`: uncommitted changes, which is what an
agent that has not committed yet has produced. A project where the agent commits
as it goes wants the branch against its base instead, so the range is
configurable:

```toml
[ui]
review_base = "main...HEAD"
```

Empty (the default) means the worktree. The value is passed through to
`DiffviewOpen` / `git diff` as written.

## Wiring

- `TerminalPanel`: a third side-panel toolbar button next to `±` and `≡`,
  emitting `changeReviewRequested()`. Always enabled; unlike the approval diff
  there is no "pending" state to gate it on.
- `MainWindow::openChangeReview()` leaves maximized-terminal mode (the grid is
  hidden there), calls the Lua entry point with the configured base and puts
  focus on the grid.
- Keyboard: `Ctrl+Shift+.`, handled in `MainWindow::eventFilter` for the same
  reason `Ctrl+Shift+,` is - QTermWidget eats `Ctrl+key` before a QShortcut
  sees it, and a punctuation key has no control-code meaning to lose. It sits
  next to the approval diff's `Ctrl+Shift+,` on the keyboard, which is also how
  the two relate.
- `lua/changereview.lua` is registered with the other channel-less helpers in
  the nvim ready handler.

None of this is behind `NEOBEAM_HAS_CLAUDE_IDE`: it is pure git and works with
the bridge disabled, with Codex, or with an editor the user drives themselves.

## Acceptance

1. Side terminal toolbar shows the review button; it works with the Claude
   bridge built out (`-DNEOBEAM_CLAUDE_IDE=OFF`).
2. With diffview installed, the button and `Ctrl+Shift+.` open a diffview tab
   showing the uncommitted changes; pressing again refreshes that tab instead
   of opening a second one.
3. Without diffview, the same opens the `git diff` scratch buffer, folded per
   file, with untracked files listed at the end.
4. In a directory that is not a repository, the user gets a message, not an
   error trace.
5. `review_base = "main...HEAD"` shows the branch against its base.
6. With the view open, a file written by another process appears within the
   refresh interval; one written while the view sits in a background tab
   appears on returning to it; `review_refresh_ms = 0` leaves it stale until
   the button is pressed again.

## Risks

- diffview's `lib.views` is not a documented API. Every call into it is wrapped
  in `pcall`, and failure degrades to the built-in fallback.
- A very large diff in the fallback buffer is one `git diff` read into memory.
  The output is capped, with the remainder reported as a trailing line.
- The refresh loop keeps running while the view is open. It stops when the view
  is closed, and skips its git run while the view is not the current tab, but a
  review left open on the current tab does run git every interval.
