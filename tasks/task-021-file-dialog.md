# Task 021: browse for a file or folder from the project switcher

## Problem

The switcher finds files and folders by typing (fuzzy search, path mode).
There is no way to browse visually: a detailed list, the Places sidebar
(Home, Documents, Downloads, ...) and the user's own bookmarks, as in Dolphin.

Depends on task 020: without it, the modal dialog takes focus from the
switcher input and dismisses the switcher.

## Change

1. **Dialog: `QFileDialog`, native first.** On KDE Plasma, Qt loads the
   plasma-integration platform theme, and the native `QFileDialog` is KDE's
   own file dialog (`KFileWidget`, the widget Dolphin's dialogs use): the
   Places panel from `~/.local/share/user-places.xbel` (the same bookmarks
   Dolphin shows), detailed view, Dolphin's view preferences. This needs no
   new dependency. Under the xdg-desktop-portal platform theme the portal's
   dialog appears instead, which on Plasma is the same KDE dialog.
2. **Fallback sidebar.** Where no platform dialog exists (other desktops
   without a portal, BSD, Windows builds without it), Qt shows its own widget
   dialog. Fill its sidebar with `setSidebarUrls()`: Home, Desktop,
   Documents, Downloads (`QStandardPaths`), then the `file://` bookmarks from
   `user-places.xbel` when the file exists. Native dialogs ignore
   `setSidebarUrls()`, so this costs nothing on KDE. Use a `QFileDialog`
   instance, not the static helpers, since the sidebar needs the instance.
3. **Places parser in the core:** `placesFromXbel(path)` in `nvbeam_core`
   (e.g. `src/pathinput.cpp`, next to the other path helpers) reads the XBEL
   file with `QXmlStreamReader` and returns the local folder bookmarks in
   order. It skips non-`file://` entries (`trash:/`, `remote:/`, search
   URLs), entries marked hidden (`<IsHidden>true</IsHidden>` in the
   freedesktop metadata) and folders that no longer exist.
4. **Triggers, in the switcher:**
   - a "Browse" icon button in the input, next to the new folder button
     (`QLineEdit::addAction`, painted with QPainter like the task 018 icon,
     takes no focus). Hidden in the side command prompt.
   - Ctrl+O: file dialog (`QFileDialog::ExistingFile`). The button opens this
     one.
   - Ctrl+Shift+O: folder dialog (`QFileDialog::Directory`,
     `ShowDirsOnly`).
   The footer hints mention both keys.
5. **Start directory:** in path mode, the typed path if it is an existing
   folder, else its existing parent; in project mode, the switcher's base
   directory (nvim's cwd).
6. **Result:** a picked file or folder becomes a `SwitcherItem` (`File` or
   `Folder`) and goes out through the existing `itemSelected` signal, so
   `MainWindow::applySwitcherSelection` handles it as if it had been picked
   from the list: a folder opens as a project (terminals follow), a file
   opens with `:e`. The switcher hides. Cancel returns to the switcher with
   its text unchanged.

## Decisions

- Native platform dialog instead of an embedded KIO `KDirOperator`: KF6KIO
  would be a heavy KDE-only dependency, against the BSD and Windows targets,
  and the native dialog already is Dolphin's widget on KDE.
- A file opens in nvim, a folder opens as a project (agreed 2026-11-30). One
  native dialog cannot pick both, hence two keys.
- Button in the switcher only (agreed 2026-11-30). No config key.

## Verification

- Unit tests for `placesFromXbel` in `tests/tst_pathinput.cpp`: ordinary
  bookmarks in order, hidden entry skipped, `trash:/` and `remote:/`
  skipped, missing folder skipped, missing or malformed file gives an empty
  list.
- Manual on KDE: the button opens the KDE dialog with Dolphin's Places and
  bookmarks in detailed view; picking a file opens it in nvim; Ctrl+Shift+O
  picks a folder and opens it as a project; Cancel keeps the switcher and its
  text. With Qt's widget dialog (a non-Plasma session without a portal, or a
  local build with `QFileDialog::DontUseNativeDialog` set): sidebar shows Home, Desktop, Documents, Downloads and the xbel
  bookmarks. Icon readable in dark and Catppuccin Latte themes.
