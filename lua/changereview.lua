-- Review of the changes an agent has already written (tasks/task-004-change-review.md).
--
-- This is not the approval diff in agentdiff.lua: nothing is pending and
-- nothing is answered back to a CLI. The source is git, so it works in
-- auto-accept mode, with the Claude bridge built out, and for any tool that
-- edits files in the project.
--
-- diffview.nvim renders it when it is installed, since it already is the
-- file-list-plus-side-by-side view this wants. neobeam cannot depend on a user
-- plugin, so there is a built-in fallback: `git diff` in a scratch buffer,
-- folded per file.
--
-- While the view is on screen a timer keeps it current, so changes written by
-- an agent appear without pressing anything. Files written by another process
-- touch neither .git nor an nvim buffer, so there is no event to hang this on;
-- see watch_start() for what keeps the polling bounded.
--
-- Entry point: neobeam.change_review_open(base, refresh_ms).

neobeam = neobeam or {}

local BUF_NAME = 'neobeam://changes'
-- Cap on the fallback buffer, so a huge diff cannot be pulled into memory and
-- rendered line by line. The remainder is reported instead of shown.
local MAX_LINES = 20000
-- Floor on the refresh interval: each tick runs two git commands, and below
-- this they would start overlapping on a large repository.
local MIN_INTERVAL_MS = 250

-- The open view and its refresh loop. mode is 'diffview' or 'fallback';
-- signature is the last diff text rendered, which is what decides whether
-- anything needs redrawing.
local watch = { timer = nil, base = '', mode = nil, signature = nil, busy = false, missing = 0 }
-- How many consecutive ticks may fail to find the view before the loop gives
-- up. More than one because a tick can land while the view is being built: a
-- timer callback runs during :tabnew, before the window has its buffer.
local MISSING_TICKS = 3

--- Split a configured base into separate git arguments ("main...HEAD -- src"
--- is three).
local function base_args(base)
  local args = {}
  for word in tostring(base or ''):gmatch('%S+') do
    args[#args + 1] = word
  end
  return args
end

--- Run git in nvim's cwd. Returns the output lines, or nil plus the error
--- output when git failed.
local function git(args)
  local cmd = { 'git', '--no-pager' }
  vim.list_extend(cmd, args)
  local out = vim.fn.systemlist(cmd)
  if vim.v.shell_error ~= 0 then
    return nil, table.concat(out, '\n')
  end
  return out
end

--- Same, without blocking the editor: the refresh loop runs on a timer, so it
--- must never stall typing. cb receives the output lines, or nil plus the
--- error output.
local function git_async(args, cb)
  local cmd = { 'git', '--no-pager' }
  vim.list_extend(cmd, args)
  vim.system(cmd, { text = true }, function(res)
    local out = vim.split((res.code == 0 and res.stdout or res.stderr) or '', '\n', { plain = true })
    -- Trailing empty element from the final newline.
    if out[#out] == '' then
      table.remove(out)
    end
    vim.schedule(function()
      if res.code == 0 then
        cb(out)
      else
        cb(nil, table.concat(out, '\n'))
      end
    end)
  end)
end

--- Collect the diff to show: `git diff <base>`, plus the untracked files when
--- the base is the worktree (git diff never reports them, and a file the agent
--- has just created is the interesting case). Asynchronous; cb receives the
--- lines, or nil plus the error output.
local function collect(base, cb)
  local extra = base_args(base)
  local args = { 'diff' }
  vim.list_extend(args, extra)

  local function finish(lines, untracked)
    if #untracked > 0 then
      lines[#lines + 1] = ''
      lines[#lines + 1] = 'Untracked files (' .. #untracked .. '):'
      for _, path in ipairs(untracked) do
        lines[#lines + 1] = '  ' .. path
      end
    end
    if #lines > MAX_LINES then
      local dropped = #lines - MAX_LINES
      lines = vim.list_slice(lines, 1, MAX_LINES)
      lines[#lines + 1] = ''
      lines[#lines + 1] = '... ' .. dropped .. ' more lines not shown'
    end
    if #lines == 0 then
      lines = { 'No changes against ' .. ((base and base ~= '') and base or 'HEAD') .. '.' }
    end
    cb(lines)
  end

  git_async(args, function(lines, err)
    if not lines then
      return cb(nil, err)
    end
    if #extra > 0 then
      return finish(lines, {})
    end
    git_async({ 'ls-files', '--others', '--exclude-standard' }, function(untracked)
      finish(lines, untracked or {})
    end)
  end)
end

--- The scratch buffer the fallback renders into, created on first use.
local function review_buf()
  for _, b in ipairs(vim.api.nvim_list_bufs()) do
    if vim.api.nvim_buf_is_valid(b) and vim.api.nvim_buf_get_name(b):sub(-#BUF_NAME) == BUF_NAME then
      return b
    end
  end
  local buf = vim.api.nvim_create_buf(false, true)
  vim.api.nvim_buf_set_name(buf, BUF_NAME)
  vim.bo[buf].buftype = 'nofile'
  vim.bo[buf].swapfile = false
  vim.bo[buf].bufhidden = 'hide'
  vim.bo[buf].filetype = 'diff'
  return buf
end

--- Put fresh diff text in the fallback buffer, keeping each window's cursor
--- where it was: a refresh fired by the timer must not move the line the user
--- is reading.
local function render(lines)
  local buf = review_buf()
  local saved = {}
  for _, win in ipairs(vim.api.nvim_list_wins()) do
    if vim.api.nvim_win_get_buf(win) == buf then
      saved[win] = vim.api.nvim_win_get_cursor(win)
    end
  end

  vim.bo[buf].modifiable = true
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, lines)
  vim.bo[buf].modifiable = false

  for win, pos in pairs(saved) do
    if vim.api.nvim_win_is_valid(win) then
      pcall(vim.api.nvim_win_set_cursor, win, { math.min(pos[1], #lines), pos[2] })
    end
  end
  return buf
end

--- Where the fallback buffer is: 'current' (a window of the current tab),
--- 'background' (open, but in another tab) or 'gone' (no window shows it,
--- which is how the user closes this view).
local function fallback_where()
  local buf = nil
  for _, b in ipairs(vim.api.nvim_list_bufs()) do
    if vim.api.nvim_buf_is_valid(b) and vim.api.nvim_buf_get_name(b):sub(-#BUF_NAME) == BUF_NAME then
      buf = b
      break
    end
  end
  if not buf then
    return 'gone'
  end
  for _, tab in ipairs(vim.api.nvim_list_tabpages()) do
    for _, win in ipairs(vim.api.nvim_tabpage_list_wins(tab)) do
      if vim.api.nvim_win_get_buf(win) == buf then
        return tab == vim.api.nvim_get_current_tabpage() and 'current' or 'background'
      end
    end
  end
  return 'gone'
end

--- The tabpage of an open diffview view, or nil. lib.views is not a documented
--- API, hence the pcall: losing it costs the reuse and the refresh, not the
--- view itself.
local function diffview_tab()
  local ok, lib = pcall(require, 'diffview.lib')
  if not ok or not lib or not lib.views then
    return nil
  end
  for _, view in ipairs(lib.views) do
    if view.tabpage and vim.api.nvim_tabpage_is_valid(view.tabpage) then
      return view.tabpage
    end
  end
  return nil
end

local watch_stop

--- One refresh check. Runs git only when the view is the tab the user is
--- actually looking at, so a review left open in a background tab costs
--- nothing, and redraws only when the diff text has changed, so a quiet repo
--- costs one git run per interval and no editing of the buffer.
local function tick()
  if watch.busy then
    return
  end

  local where
  if watch.mode == 'diffview' then
    local tab = diffview_tab()
    where = (not tab and 'gone')
        or (tab == vim.api.nvim_get_current_tabpage() and 'current')
        or 'background'
  else
    where = fallback_where()
  end

  if where == 'gone' then
    -- The user closed the view, or it is not on screen yet.
    watch.missing = watch.missing + 1
    if watch.missing >= MISSING_TICKS then
      watch_stop()
    end
    return
  end
  watch.missing = 0
  if where == 'background' then
    return
  end

  watch.busy = true
  collect(watch.base, function(lines, err)
    watch.busy = false
    if not lines then
      -- A transient failure (an index.lock held by a concurrent git) is not
      -- worth a message on a timer; the next tick picks it up.
      return
    end
    local signature = table.concat(lines, '\n')
    if signature == watch.signature then
      return
    end
    watch.signature = signature
    if watch.mode == 'diffview' then
      pcall(vim.cmd, 'DiffviewRefresh')
    else
      render(lines)
    end
  end)
end

--- Stop the refresh loop. Called when the view is gone, and when a new one
--- replaces it.
watch_stop = function()
  if watch.timer then
    watch.timer:stop()
    watch.timer:close()
    watch.timer = nil
  end
  watch.busy = false
  watch.missing = 0
end

--- Keep the open view current. interval_ms of 0 disables the loop entirely
--- (the button then refreshes on press, as before). Returning to the view's
--- tab, or to the window, checks immediately instead of waiting out the
--- interval.
local function watch_start(mode, base, interval_ms, signature)
  watch_stop()
  watch.mode = mode
  watch.base = base
  watch.signature = signature
  if not interval_ms or interval_ms <= 0 then
    return
  end

  local group = vim.api.nvim_create_augroup('neobeam_change_review', { clear = true })
  vim.api.nvim_create_autocmd({ 'TabEnter', 'FocusGained' }, {
    group = group,
    callback = function()
      if watch.timer then
        tick()
      end
    end,
  })

  watch.timer = vim.uv.new_timer()
  local interval = math.max(interval_ms, MIN_INTERVAL_MS)
  watch.timer:start(interval, interval, function()
    vim.schedule(tick)
  end)
end

--- Hand the review to diffview when it is loadable. Returns true when it took
--- it. An existing view is focused and refreshed rather than stacked, so the
--- button is idempotent.
local function open_with_diffview(base)
  if not pcall(require, 'diffview') then
    return false
  end
  local tab = diffview_tab()
  if tab then
    vim.api.nvim_set_current_tabpage(tab)
    pcall(vim.cmd, 'DiffviewRefresh')
    return true
  end
  return pcall(vim.cmd, 'DiffviewOpen ' .. (base or ''))
end

--- Built-in fallback: the diff in its own tab, one fold per file so the file
--- list can be collapsed to an overview with zM.
local function open_fallback(base, interval_ms)
  collect(base, function(lines, err)
    if not lines then
      vim.notify('neobeam: git diff failed: ' .. (err or '?'), vim.log.levels.ERROR)
      return
    end
    local buf = render(lines)

    -- Reuse the window the buffer is already in, in any tab, before opening a
    -- new tab for it.
    local shown = false
    for _, tab in ipairs(vim.api.nvim_list_tabpages()) do
      for _, win in ipairs(vim.api.nvim_tabpage_list_wins(tab)) do
        if vim.api.nvim_win_get_buf(win) == buf then
          vim.api.nvim_set_current_tabpage(tab)
          vim.api.nvim_set_current_win(win)
          shown = true
          break
        end
      end
      if shown then
        break
      end
    end

    if not shown then
      vim.cmd('tabnew')
      local win = vim.api.nvim_get_current_win()
      vim.api.nvim_win_set_buf(win, buf)
      vim.wo[win].foldmethod = 'expr'
      vim.wo[win].foldexpr = "getline(v:lnum)=~#'^diff '?'>1':'1'"
      vim.wo[win].foldlevel = 99 -- start expanded; zM collapses to the file list
      vim.wo[win].wrap = false
    end

    -- Started last: a tick that fires while :tabnew is running would not find
    -- the view yet.
    watch_start('fallback', base, interval_ms, table.concat(lines, '\n'))
  end)
  return true
end

--- Show the changes already on disk. base is a git revision range, or an empty
--- string for the worktree against HEAD; refresh_ms is how often the open view
--- re-checks git, 0 to only refresh when opened.
function neobeam.change_review_open(base, refresh_ms)
  base = base or ''
  if not git({ 'rev-parse', '--is-inside-work-tree' }) then
    vim.notify('neobeam: ' .. vim.fn.getcwd() .. ' is not a git repository', vim.log.levels.WARN)
    return false
  end
  if open_with_diffview(base) then
    -- Nothing rendered by us to compare against, so the first tick refreshes.
    watch_start('diffview', base, refresh_ms, nil)
    return true
  end
  return open_fallback(base, refresh_ms)
end
