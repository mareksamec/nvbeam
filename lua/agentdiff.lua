-- Diff view for file changes proposed by Claude Code (src/claudeide.h).
--
-- Neovim renders the diff rather than a Qt widget: diffthis already gives
-- syntax highlighting, ]c/[c navigation and do/dp, and the tab opens in the
-- editor area, right next to the side terminal Claude runs in.
--
-- Accept is `:w` in the proposal buffer, which writes the real file and
-- answers FILE_SAVED. Reject is closing the tab, which answers DIFF_REJECTED.
-- Both travel back to the CLI through the neobeam_diff_result notification.
--
-- Registered once per nvim instance with the neobeam RPC channel as argument.

local channel = ...

neobeam = neobeam or {}

-- Open diffs by tab name: { tab, buf, path, resolved }.
local diffs = {}
neobeam._agent_diffs = diffs

--- Report the outcome of one diff back to neobeam, at most once per diff. On
--- accept the saved text travels with it: the CLI wants the content that was
--- actually written, which is not necessarily what it proposed (the user may
--- have edited the buffer first).
local function resolve(tab_name, result, contents)
  local entry = diffs[tab_name]
  if entry then
    if entry.resolved then
      return
    end
    entry.resolved = true
  end
  if channel and channel > 0 then
    vim.rpcnotify(channel, 'neobeam_diff_result', tab_name, result, contents or '')
  end
end

--- Close a diff tab and forget it. Safe to call from an autocmd: the actual
--- window/buffer teardown is scheduled, since wiping a buffer from inside its
--- own write handler is not allowed.
function neobeam.agent_diff_close(tab_name)
  local entry = diffs[tab_name]
  if not entry then
    return false
  end
  diffs[tab_name] = nil
  vim.schedule(function()
    if vim.api.nvim_buf_is_valid(entry.buf) then
      pcall(vim.api.nvim_buf_delete, entry.buf, { force = true })
    end
    -- Closing every window of the tab closes the tab itself, as long as it is
    -- not the only one left.
    if vim.api.nvim_tabpage_is_valid(entry.tab) and #vim.api.nvim_list_tabpages() > 1 then
      for _, win in ipairs(vim.api.nvim_tabpage_list_wins(entry.tab)) do
        pcall(vim.api.nvim_win_close, win, true)
      end
    end
  end)
  return true
end

--- Close every open diff tab. Returns how many there were.
function neobeam.agent_diff_close_all()
  local names = {}
  for name in pairs(diffs) do
    names[#names + 1] = name
  end
  for _, name in ipairs(names) do
    resolve(name, 'rejected')
    neobeam.agent_diff_close(name)
  end
  return #names
end

--- Jump to an open diff tab (the toolbar button and Ctrl+Shift+, land here).
function neobeam.agent_diff_focus()
  for _, entry in pairs(diffs) do
    if vim.api.nvim_tabpage_is_valid(entry.tab) then
      vim.api.nvim_set_current_tabpage(entry.tab)
      return true
    end
  end
  return false
end

--- Open a proposed change as a diff tab: the file on disk on the left, the
--- proposal on the right. Returns false when the diff was refused outright,
--- in which case the rejection has already been reported.
function neobeam.agent_diff_open(old_path, new_path, contents, tab_name)
  -- The path the accepted content is written to. old_file_path is what the
  -- diff is taken against; new_file_path is the fallback for a file Claude is
  -- creating, where there is nothing on disk yet.
  local target_path = (old_path ~= nil and old_path ~= '') and old_path or (new_path or '')
  if tab_name == nil or tab_name == '' then
    tab_name = 'Proposed changes: ' .. vim.fn.fnamemodify(target_path, ':t')
  end
  if diffs[tab_name] then
    neobeam.agent_diff_close(tab_name)
  end

  -- Accepting writes the file, so unsaved edits to it would be lost. Refuse
  -- instead and let the user save or discard first.
  local target = target_path ~= '' and vim.fn.bufnr(target_path) or -1
  if target ~= -1 and vim.api.nvim_buf_is_loaded(target) and vim.bo[target].modified then
    vim.notify('neobeam: refused a Claude diff, ' .. target_path .. ' has unsaved changes',
      vim.log.levels.WARN)
    resolve(tab_name, 'rejected')
    return false
  end

  vim.cmd('tabnew')
  local tab = vim.api.nvim_get_current_tabpage()
  if target_path ~= '' and vim.fn.filereadable(target_path) == 1 then
    vim.cmd('edit ' .. vim.fn.fnameescape(target_path))
  end
  local left = vim.api.nvim_get_current_buf()
  vim.cmd('diffthis')

  -- Right window: the proposal. acwrite so that `:w` runs our handler instead
  -- of writing the scratch buffer somewhere.
  vim.cmd('vsplit')
  local buf = vim.api.nvim_create_buf(false, true)
  vim.api.nvim_win_set_buf(0, buf)
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, vim.split(contents, '\n', { plain = true }))
  vim.bo[buf].buftype = 'acwrite'
  vim.bo[buf].swapfile = false
  vim.bo[buf].filetype = vim.bo[left].filetype
  vim.bo[buf].modified = false
  pcall(vim.api.nvim_buf_set_name, buf, tab_name)
  vim.cmd('diffthis')

  diffs[tab_name] = { tab = tab, buf = buf, path = target_path, resolved = false }

  local group = vim.api.nvim_create_augroup('neobeam_agent_diff_' .. buf, { clear = true })
  -- Accept: write the proposal over the real file and tell the CLI it landed.
  vim.api.nvim_create_autocmd('BufWriteCmd', {
    group = group,
    buffer = buf,
    callback = function()
      if target_path == '' then
        return
      end
      local lines = vim.api.nvim_buf_get_lines(buf, 0, -1, false)
      vim.fn.mkdir(vim.fn.fnamemodify(target_path, ':h'), 'p')
      vim.fn.writefile(lines, target_path)
      vim.bo[buf].modified = false
      resolve(tab_name, 'saved', table.concat(lines, '\n'))
      neobeam.agent_diff_close(tab_name)
      vim.cmd('checktime')
    end,
  })
  -- Reject: the proposal buffer went away without being written.
  vim.api.nvim_create_autocmd({ 'BufWipeout', 'BufUnload' }, {
    group = group,
    buffer = buf,
    callback = function()
      resolve(tab_name, 'rejected')
      diffs[tab_name] = nil
    end,
  })

  vim.notify('neobeam: ' .. tab_name .. '  (:w accepts, closing the tab rejects)',
    vim.log.levels.INFO)
  return true
end

--- Show the bridge's diagnostics in a scratch buffer, in a vertical split on
--- the right. Reuses the same buffer and window on every call, so the log
--- button refreshes what is already open instead of stacking splits.
function neobeam.agent_log_show(lines)
  local name = 'neobeam://claude-log'
  local buf
  for _, b in ipairs(vim.api.nvim_list_bufs()) do
    if vim.api.nvim_buf_is_valid(b) and vim.api.nvim_buf_get_name(b):sub(-#name) == name then
      buf = b
      break
    end
  end
  if not buf then
    buf = vim.api.nvim_create_buf(false, true)
    vim.api.nvim_buf_set_name(buf, name)
    vim.bo[buf].buftype = 'nofile'
    vim.bo[buf].swapfile = false
    vim.bo[buf].bufhidden = 'hide'
  end

  vim.bo[buf].modifiable = true
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, lines)
  vim.bo[buf].modifiable = false

  local win
  for _, w in ipairs(vim.api.nvim_tabpage_list_wins(0)) do
    if vim.api.nvim_win_get_buf(w) == buf then
      win = w
      break
    end
  end
  if not win then
    vim.cmd('botright vsplit')
    win = vim.api.nvim_get_current_win()
    vim.api.nvim_win_set_buf(win, buf)
    vim.wo[win].wrap = false
    vim.wo[win].number = false
  end
  vim.api.nvim_set_current_win(win)
  -- Follow the tail, which is where a freshly logged event lands.
  vim.api.nvim_win_set_cursor(win, { vim.api.nvim_buf_line_count(buf), 0 })
  return true
end
