#include "reviewdiff.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

namespace {

/// Fill a FileDiff's name (the basename) and dir (the parent directory, empty
/// at the repository root) from its path.
void splitPath(FileDiff &file)
{
    const QFileInfo info(file.path);
    file.name = info.fileName();
    file.dir = info.path();
    if (file.dir == QLatin1String("."))
        file.dir.clear();
}

/// Count the lines of the file at `absolutePath`, or 0 when it cannot be read
/// or is larger than `maxBytes`. Counted as bytes rather than decoded text: a
/// newline is one byte in UTF-8, so the count is the same and much cheaper.
int countLines(const QString &absolutePath, qint64 size, qint64 maxBytes)
{
    if (size > maxBytes)
        return 0;
    QFile handle(absolutePath);
    if (!handle.open(QIODevice::ReadOnly))
        return 0;
    return int(handle.readAll().count('\n'));
}

} // namespace

QList<FileDiff> parseDiff(const QByteArray &diff, int maxLines)
{
    QList<FileDiff> files;
    if (diff.isEmpty())
        return files;

    FileDiff current;
    bool inFile = false;
    QStringList body;
    int kept = 0;
    bool truncated = false;

    auto flush = [&]() {
        if (!inFile)
            return;
        current.body = body.join(QLatin1Char('\n'));
        files << current;
        current = FileDiff{};
        body.clear();
        kept = 0;
        truncated = false;
    };

    const QStringList lines = QString::fromUtf8(diff).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.startsWith(QLatin1String("diff --git "))) {
            flush();
            inFile = true;
            // "diff --git a/<old> b/<new>": the b-side is the current path, and
            // is what a rename should be filed under. A path containing " b/"
            // is rare enough to accept the ambiguity.
            const int bIndex = line.indexOf(QLatin1String(" b/"));
            current.path = bIndex >= 0 ? line.mid(bIndex + 3) : line.mid(11);
            splitPath(current);
            continue;
        }
        if (!inFile)
            continue;
        // Header lines carry the file's status but say nothing a reader needs
        // inside the body, where the row's own header already names the file.
        if (line.startsWith(QLatin1String("new file"))) {
            current.tag = QStringLiteral("new");
            continue;
        }
        if (line.startsWith(QLatin1String("deleted file"))) {
            current.tag = QStringLiteral("deleted");
            continue;
        }
        if (line.startsWith(QLatin1String("rename "))) {
            current.tag = QStringLiteral("renamed");
            continue;
        }
        // git's own marker for a file it did not diff as text. Kept as a flag
        // rather than as body text: a row that can show the image has no use
        // for the sentence, and one that cannot puts it back below.
        if (line.startsWith(QLatin1String("Binary files "))
            || line.startsWith(QLatin1String("GIT binary patch"))) {
            current.binary = true;
            body << line;
            ++kept;
            continue;
        }
        if (line.startsWith(QLatin1String("index ")) || line.startsWith(QLatin1String("--- "))
            || line.startsWith(QLatin1String("+++ ")) || line.startsWith(QLatin1String("old mode"))
            || line.startsWith(QLatin1String("new mode"))
            || line.startsWith(QLatin1String("similarity "))
            || line.startsWith(QLatin1String("copy ")))
            continue;

        if (line.startsWith(QLatin1Char('+')))
            ++current.added;
        else if (line.startsWith(QLatin1Char('-')))
            ++current.removed;

        if (maxLines > 0 && kept >= maxLines) {
            if (!truncated) {
                truncated = true;
                body << QStringLiteral("... truncated at %1 lines ([review] max_lines)")
                            .arg(maxLines);
            }
            continue;
        }
        body << line;
        ++kept;
    }
    flush();
    return files;
}

QList<FileDiff> listUntracked(const QString &dir, const QByteArray &lsFilesOutput,
                              qint64 maxBytes, UntrackedCache *cache)
{
    QList<FileDiff> files;
    UntrackedCache fresh;
    const QDir root(dir);
    const QStringList names =
        QString::fromUtf8(lsFilesOutput).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    files.reserve(names.size());

    for (const QString &name : names) {
        FileDiff file;
        file.path = name;
        splitPath(file);
        file.tag = QStringLiteral("untracked");
        file.untracked = true;
        file.absolutePath = root.absoluteFilePath(name);

        // Counted without building the body: its size in lines is what an
        // "added" count would be anyway. The body is read when the row opens.
        const QFileInfo info(file.absolutePath);
        UntrackedStat stat;
        stat.size = info.size();
        stat.modified = info.lastModified();
        const UntrackedStat known = cache ? cache->value(name) : UntrackedStat{};
        if (cache && known.size == stat.size && known.modified == stat.modified)
            stat.lines = known.lines;
        else
            stat.lines = countLines(file.absolutePath, stat.size, maxBytes);
        file.added = stat.lines;
        fresh.insert(name, stat);
        files << file;
    }

    if (cache)
        *cache = std::move(fresh);
    return files;
}
