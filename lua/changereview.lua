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
-- Entry point: neobeam.change_review_open(base), where base is a git revision
-- range ("main...HEAD") or an empty string for the worktree against HEAD.

neobeam = neobeam or {}

local BUF_NAME = 'neobeam://changes'
-- Cap on the fallback buffer, so a huge diff cannot be pulled into memory and
-- rendered line by line. The remainder is reported instead of shown.
local MAX_LINES = 20000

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

--- Hand the review to diffview when it is loadable. Returns true when it took
--- it. An existing view is focused and refreshed rather than stacked, so the
--- button is idempotent.
local function open_with_diffview(base)
  if not pcall(require, 'diffview') then
    return false
  end
  local ok, lib = pcall(require, 'diffview.lib')
  if ok and lib and lib.views then
    for _, view in ipairs(lib.views) do
      if view.tabpage and vim.api.nvim_tabpage_is_valid(view.tabpage) then
        vim.api.nvim_set_current_tabpage(view.tabpage)
        pcall(vim.cmd, 'DiffviewRefresh')
        return true
      end
    end
  end
  return pcall(vim.cmd, 'DiffviewOpen ' .. (base or ''))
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

--- Collect the diff for the fallback view: `git diff <base>`, plus the
--- untracked files when the base is the worktree (git diff never reports
--- them, and a file the agent has just created is the interesting case).
local function collect(base)
  local args = { 'diff' }
  local extra = base_args(base)
  vim.list_extend(args, extra)
  local lines, err = git(args)
  if not lines then
    return nil, err
  end

  if #extra == 0 then
    local untracked = git({ 'ls-files', '--others', '--exclude-standard' }) or {}
    if #untracked > 0 then
      lines[#lines + 1] = ''
      lines[#lines + 1] = 'Untracked files (' .. #untracked .. '):'
      for _, path in ipairs(untracked) do
        lines[#lines + 1] = '  ' .. path
      end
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
  return lines
end

--- Built-in fallback: the diff in its own tab, one fold per file so the file
--- list can be collapsed to an overview with zM.
local function open_fallback(base)
  local lines, err = collect(base)
  if not lines then
    vim.notify('neobeam: git diff failed: ' .. (err or '?'), vim.log.levels.ERROR)
    return false
  end

  local buf = review_buf()
  vim.bo[buf].modifiable = true
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, lines)
  vim.bo[buf].modifiable = false

  -- Reuse the window the buffer is already in, in any tab, before opening a
  -- new tab for it.
  for _, tab in ipairs(vim.api.nvim_list_tabpages()) do
    for _, win in ipairs(vim.api.nvim_tabpage_list_wins(tab)) do
      if vim.api.nvim_win_get_buf(win) == buf then
        vim.api.nvim_set_current_tabpage(tab)
        vim.api.nvim_set_current_win(win)
        return true
      end
    end
  end

  vim.cmd('tabnew')
  local win = vim.api.nvim_get_current_win()
  vim.api.nvim_win_set_buf(win, buf)
  vim.wo[win].foldmethod = 'expr'
  vim.wo[win].foldexpr = "getline(v:lnum)=~#'^diff '?'>1':'1'"
  vim.wo[win].foldlevel = 99 -- start expanded; zM collapses to the file list
  vim.wo[win].wrap = false
  return true
end

--- Show the changes already on disk. base is a git revision range, or an empty
--- string for the worktree against HEAD.
function neobeam.change_review_open(base)
  if not git({ 'rev-parse', '--is-inside-work-tree' }) then
    vim.notify('neobeam: ' .. vim.fn.getcwd() .. ' is not a git repository', vim.log.levels.WARN)
    return false
  end
  if open_with_diffview(base) then
    return true
  end
  return open_fallback(base)
end
