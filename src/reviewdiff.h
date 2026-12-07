#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>

/// Bytes of an untracked file read to count its lines or to preview it. Past
/// this the file is almost certainly not something to review line by line.
constexpr qint64 kMaxUntrackedBytes = 1 << 20;

/// One changed file, as parsed out of `git diff` (or listed as untracked).
struct FileDiff {
    QString path;          // repository-relative path, as git reports it
    QString name;          // basename, shown first in the header row
    QString dir;           // parent directory, shown dimmed next to the name
    QString tag;           // "new", "deleted", "renamed", "untracked"; empty for a plain edit
    int added = 0;
    int removed = 0;
    bool untracked = false;
    bool binary = false;   // git could not diff it as text ("Binary files ... differ")
    QString absolutePath;  // read from disk when expanded (untracked files, images)
    QString body;          // the file's hunks; empty for an untracked file, whose
                           // content is read from disk when it is first expanded
};

/// What was last counted for one untracked file. The count is reused while the
/// file's size and modification time stay the same, so a poll over a large
/// untracked tree does not read every file again.
struct UntrackedStat {
    qint64 size = -1;
    QDateTime modified;
    int lines = 0;
};

/// Untracked line counts keyed by repository-relative path.
using UntrackedCache = QHash<QString, UntrackedStat>;

/// Split `git diff` output into one FileDiff per file. At most `maxLines` body
/// lines are kept per file (0 = no cap); the rest are replaced by a single
/// truncation note, while the added/removed counts still cover every line.
/// absolutePath is left empty: the caller knows the working directory.
QList<FileDiff> parseDiff(const QByteArray &diff, int maxLines);

/// Turn `git ls-files --others --exclude-standard` output, run in `dir`, into
/// one FileDiff per untracked file, with its line count as the "added" count.
/// Files larger than `maxBytes` are not read and count 0 lines.
///
/// `cache`, when given, supplies counts for files whose size and modification
/// time have not changed and is replaced with the counts for exactly the files
/// listed this time, so it never grows past the current untracked set.
QList<FileDiff> listUntracked(const QString &dir, const QByteArray &lsFilesOutput,
                              qint64 maxBytes, UntrackedCache *cache = nullptr);
