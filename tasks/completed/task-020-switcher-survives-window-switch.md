# Task 020: keep the project switcher open when the window loses focus

## Problem

Switching to another desktop window (Alt+Tab, clicking another app) closes
the project switcher, and the typed query or path is lost: reopening starts
again in empty project mode. The same happens when the input's right-click
menu opens.

Cause: `SwitcherWidget::eventFilter` (`src/switcher.cpp`) calls `dismiss()` on
every `QEvent::FocusOut` of the input, whatever the reason.

## Change

1. In the `FocusOut` branch, read `QFocusEvent::reason()` and keep the
   switcher open for:
   - `Qt::ActiveWindowFocusReason`: another top-level window was activated
     (another app, or a dialog of nvbeam's own such as the file dialog of
     task 021).
   - `Qt::PopupFocusReason`: a popup such as the line edit's context menu.
   Every other reason (a click on the grid, a terminal or the bufferline;
   Tab focus moves) still dismisses, as do Esc and Ctrl+Shift+P.
2. When the window is activated again, Qt hands focus back to the window's
   last focus widget, which is the input, so the text, the mode, the
   highlighted row and the cursor are all as they were. Check this holds on
   Wayland and X11; if focus does not come back, refocus the input on
   `QEvent::WindowActivate` of the parent window (the switcher already
   filters parent events for recentering).
3. Nothing else changes: `hideEvent()` still drops the path index walks, but
   it is no longer reached on a window switch, so a walk in progress keeps
   running.

## Decisions

- Persistence is only across focus loss. Dismissing on purpose (Esc, a click
  elsewhere in nvbeam) still clears the query on the next opening; restoring
  the last query on every opening would get in the way of the usual
  open-type-Enter use.
- No config key.

## Verification

- No unit test (widget focus behaviour, no core change).
- Manual on Wayland and X11: type a path in path mode, Alt+Tab to another
  app and back: the switcher is still open with the path, typing continues
  in it. Right-click in the input, close the menu: still open. Click on the
  nvim grid: dismissed. Esc: dismissed.
