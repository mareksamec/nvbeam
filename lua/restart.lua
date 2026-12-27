-- restart.lua
-- Registered once by nvbeam (mainwindow.cpp). The restart shortcut calls
-- `nvbeam.restart()`, which runs Neovim's own :restart and keeps the session.
-- The GUI then follows the "restart" UI event to the new server.
_G.nvbeam = _G.nvbeam or {}

-- Neovim 0.12's :restart does not keep the session, so save one here and let
-- the new instance source it. Returns only when the restart was refused.
local function restart_with_session()
    -- Not tempname() itself: its directory is removed when this nvim exits.
    local tmproot = vim.fs.dirname(vim.fs.dirname(vim.fn.tempname()))
    local session = ("%s/nvbeam_restart_%d_%d.vim"):format(tmproot, vim.fn.getpid(), vim.uv.hrtime())
    local previous = vim.v.this_session
    local ok, err = pcall(function()
        vim.cmd.mksession({ args = { vim.fn.fnameescape(session) }, bang = true })
        -- This chunk runs in the new instance, which has no nvbeam helpers yet.
        vim.cmd(("restart lua vim.cmd.source(vim.fn.fnameescape(%q)); os.remove(%q); vim.v.this_session = %q")
            :format(session, session, previous))
    end)
    if not ok then
        os.remove(session)
        error(err, 0)
    end
end

function nvbeam.restart()
    if vim.fn.exists(":restart") ~= 2 then
        vim.notify("Restarting Neovim needs version 0.12 or newer", vim.log.levels.WARN)
        return
    end
    local previous = vim.v.this_session
    -- Refused when a buffer has unsaved changes or a :terminal job is running.
    local ok, err = pcall(vim.fn.has("nvim-0.13") == 1 and vim.cmd.restart or restart_with_session)
    if not ok then
        -- Saving the session pointed this at a temporary file that is gone now.
        vim.v.this_session = previous
        -- Drop the "...: Vim(qall):" prefix, the error number says enough.
        vim.notify("Not restarted: " .. tostring(err):gsub("^.-(E%d+:)", "%1"), vim.log.levels.ERROR)
    end
end

return true
