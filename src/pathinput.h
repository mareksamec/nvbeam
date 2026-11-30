#pragma once

#include <QString>
#include <QStringList>

// What the switcher's path mode makes of the line the user types: a path that
// may start with "~", may be relative to nvim's cwd, and may restart midway.

/// An absolute path with the home directory shown as "~": "/home/me" is "~",
/// "/home/me/x" is "~/x". Any other path is returned unchanged.
QString collapseHome(const QString &path);

/// Inverse of collapseHome(): "~" and "~/..." become absolute. Anything else,
/// including a relative path, is returned as typed.
QString expandHome(const QString &path);

/// Drop everything before the last point where the text starts a new path, the
/// way the Emacs minibuffer does: a "//" restarts at the root and a "/~/" (or a
/// "/~" at the end) restarts at home. "~/~/Projects" is "~/Projects",
/// "~/code//etc" is "/etc". Text without a restart is returned unchanged.
QString restartPath(const QString &text);

/// The typed text as a path to look at: trimmed, restarted (restartPath()) and
/// with "~" expanded. Still relative when the text is, and a trailing
/// separator is kept, since path mode reads it as "list this directory".
QString expandPathInput(const QString &text);

/// The typed text as an absolute path: expandPathInput(), with an empty text
/// meaning `base` and a relative path anchored at `base` (nvim's cwd) rather
/// than at the process working directory.
QString resolvePath(const QString &text, const QString &base);

/// What createFolder() did.
enum class CreateFolderResult {
    Created,        // the folder (and any missing parents) now exists
    AlreadyExists,  // a folder was already there, nothing was changed
    NotAFolder,     // a file or other non-folder entry has that name
    Failed          // mkpath failed, e.g. no write permission
};

/// Create the folder `path` names, parents included, so "a/b/c" works in one
/// step. `path` is expected absolute (resolvePath() gives one).
CreateFolderResult createFolder(const QString &path);

/// The closest existing folder at or above `path`: the path itself when it is
/// a folder, else the first parent that is. Used as the file dialog's start
/// directory for a half-typed path. `path` is expected absolute
/// (resolvePath() gives one); empty in, empty out.
QString nearestExistingFolder(const QString &path);

/// Local folders bookmarked in an XBEL file such as KDE's
/// ~/.local/share/user-places.xbel (Dolphin's Places panel), in file order.
/// Skips non-local entries (trash:/, remote:/, search URLs), entries marked
/// hidden (<IsHidden>true</IsHidden> in their metadata) and folders that no
/// longer exist. A missing or malformed file gives an empty list.
QStringList placesFromXbel(const QString &path);
