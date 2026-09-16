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
- No worktree watcher. The view refreshes when it is opened, not continuously.
  A file written by an agent touches neither `.git` nor any nvim buffer, so a
  live refresh would need a recursive filesystem watch over the project, which
  is a much larger change than this view is worth.

## Rendering

`diffview.nvim` is that exact UI (file panel with per-file counts, side-by-side
diff, its own tab) and it is a common plugin. When it is loadable, use it.

neobeam must not depend on a user plugin, so there is a built-in fallback: the
output of `git diff` in a scratch buffer with `filetype=diff` and one fold per
file, plus the untracked files listed at the end (`git diff` does not report
them, and a file an agent has just created is exactly the interesting case).

Both live in `lua/changereview.lua`, behind one entry point:

```
neobeam.change_review_open(base)   -- base: "" (worktree vs HEAD) or a git revision range
```

It reuses whatever it opened last time rather than stacking tabs: an existing
diffview view is focused and refreshed (`lib.views`, matched on `view.tabpage`),
and the fallback buffer is re-rendered in place.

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

## Risks

- diffview's `lib.views` is not a documented API. Every call into it is wrapped
  in `pcall`, and failure degrades to the built-in fallback.
- A very large diff in the fallback buffer is one `systemlist` into memory. The
  output is capped, with the remainder reported as a trailing line.
