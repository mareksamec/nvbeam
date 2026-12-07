#include "reviewdiff.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

/// parseDiff() and listUntracked(): turning git's output into the review
/// panel's file list, off the UI thread.
class TestReviewDiff : public QObject
{
    Q_OBJECT

private slots:
    void emptyDiffHasNoFiles();
    void plainEditCountsLines();
    void tagsNewDeletedAndRenamed();
    void binaryFileIsFlagged();
    void bodyIsTruncatedButCountsAreNot();

    void untrackedFilesAreCounted();
    void untrackedFileOverTheLimitCountsZero();
    void cacheIsReusedUntilTheFileChanges();

private:
    /// Write `content` to `name` under the temporary directory, creating the
    /// parent directories it needs.
    void write(const QString &name, const QByteArray &content);

    QTemporaryDir m_dir;
};

void TestReviewDiff::write(const QString &name, const QByteArray &content)
{
    const QString path = m_dir.filePath(name);
    QVERIFY(QDir().mkpath(QFileInfo(path).path()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(content);
}

void TestReviewDiff::emptyDiffHasNoFiles()
{
    QVERIFY(parseDiff(QByteArray(), 0).isEmpty());
}

void TestReviewDiff::plainEditCountsLines()
{
    const QByteArray diff =
        "diff --git a/src/main.tf b/src/main.tf\n"
        "index 1111111..2222222 100644\n"
        "--- a/src/main.tf\n"
        "+++ b/src/main.tf\n"
        "@@ -1,3 +1,3 @@\n"
        " keep\n"
        "-old\n"
        "+new\n"
        "+more\n";
    const QList<FileDiff> files = parseDiff(diff, 0);
    QCOMPARE(files.size(), 1);
    const FileDiff &file = files.first();
    QCOMPARE(file.path, QStringLiteral("src/main.tf"));
    QCOMPARE(file.name, QStringLiteral("main.tf"));
    QCOMPARE(file.dir, QStringLiteral("src"));
    QVERIFY(file.tag.isEmpty());
    QCOMPARE(file.added, 2);
    QCOMPARE(file.removed, 1);
    // git's file header stays out of the body; the hunk itself is kept.
    QVERIFY(file.body.startsWith(QStringLiteral("@@ -1,3 +1,3 @@")));
    QVERIFY(!file.body.contains(QStringLiteral("+++ ")));
}

void TestReviewDiff::tagsNewDeletedAndRenamed()
{
    const QByteArray diff =
        "diff --git a/added.tf b/added.tf\n"
        "new file mode 100644\n"
        "@@ -0,0 +1 @@\n"
        "+x\n"
        "diff --git a/gone.tf b/gone.tf\n"
        "deleted file mode 100644\n"
        "@@ -1 +0,0 @@\n"
        "-y\n"
        "diff --git a/old/name.tf b/new/name.tf\n"
        "similarity index 100%\n"
        "rename from old/name.tf\n"
        "rename to new/name.tf\n";
    const QList<FileDiff> files = parseDiff(diff, 0);
    QCOMPARE(files.size(), 3);
    QCOMPARE(files.at(0).path, QStringLiteral("added.tf"));
    QCOMPARE(files.at(0).tag, QStringLiteral("new"));
    QVERIFY(files.at(0).dir.isEmpty());
    QCOMPARE(files.at(1).tag, QStringLiteral("deleted"));
    QCOMPARE(files.at(1).removed, 1);
    // A rename is filed under its new path, the b-side.
    QCOMPARE(files.at(2).path, QStringLiteral("new/name.tf"));
    QCOMPARE(files.at(2).tag, QStringLiteral("renamed"));
}

void TestReviewDiff::binaryFileIsFlagged()
{
    const QByteArray diff =
        "diff --git a/logo.png b/logo.png\n"
        "index 1111111..2222222 100644\n"
        "Binary files a/logo.png and b/logo.png differ\n";
    const QList<FileDiff> files = parseDiff(diff, 0);
    QCOMPARE(files.size(), 1);
    QVERIFY(files.first().binary);
    QCOMPARE(files.first().added, 0);
}

void TestReviewDiff::bodyIsTruncatedButCountsAreNot()
{
    QByteArray diff = "diff --git a/big.tf b/big.tf\n@@ -0,0 +1,10 @@\n";
    for (int i = 0; i < 10; ++i)
        diff += "+line\n";
    const QList<FileDiff> files = parseDiff(diff, 4);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().added, 10);
    const QStringList body = files.first().body.split(QLatin1Char('\n'));
    // Four kept lines (the hunk header included), then one truncation note.
    QCOMPARE(body.size(), 5);
    QVERIFY(body.last().contains(QStringLiteral("truncated at 4 lines")));
}

void TestReviewDiff::untrackedFilesAreCounted()
{
    QVERIFY(m_dir.isValid());
    write(QStringLiteral("infra/modules/vpc/main.tf"), "a\nb\nc\n");
    write(QStringLiteral("README.md"), "one line\n");

    const QList<FileDiff> files = listUntracked(
        m_dir.path(), "infra/modules/vpc/main.tf\nREADME.md\n", kMaxUntrackedBytes);
    QCOMPARE(files.size(), 2);

    const FileDiff &nested = files.at(0);
    QCOMPARE(nested.name, QStringLiteral("main.tf"));
    QCOMPARE(nested.dir, QStringLiteral("infra/modules/vpc"));
    QCOMPARE(nested.tag, QStringLiteral("untracked"));
    QVERIFY(nested.untracked);
    QCOMPARE(nested.added, 3);
    QCOMPARE(nested.absolutePath, m_dir.filePath(QStringLiteral("infra/modules/vpc/main.tf")));

    QVERIFY(files.at(1).dir.isEmpty());
    QCOMPARE(files.at(1).added, 1);
}

void TestReviewDiff::untrackedFileOverTheLimitCountsZero()
{
    QVERIFY(m_dir.isValid());
    write(QStringLiteral("provider.bin"), QByteArray(64, '\n'));
    const QList<FileDiff> files = listUntracked(m_dir.path(), "provider.bin\n", 16);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.first().added, 0);
}

void TestReviewDiff::cacheIsReusedUntilTheFileChanges()
{
    QVERIFY(m_dir.isValid());
    write(QStringLiteral("cached.tf"), "1\n2\n");
    write(QStringLiteral("dropped.tf"), "x\n");

    UntrackedCache cache;
    QCOMPARE(listUntracked(m_dir.path(), "cached.tf\ndropped.tf\n", kMaxUntrackedBytes, &cache)
                 .first().added, 2);
    QCOMPARE(cache.size(), 2);

    // A count planted in the cache is what comes back while the size and
    // modification time match: the file is not read again.
    cache[QStringLiteral("cached.tf")].lines = 99;
    QCOMPARE(listUntracked(m_dir.path(), "cached.tf\n", kMaxUntrackedBytes, &cache)
                 .first().added, 99);
    // A file no longer listed leaves the cache.
    QCOMPARE(cache.size(), 1);
    QVERIFY(!cache.contains(QStringLiteral("dropped.tf")));

    // A different size invalidates the entry, so the file is counted again.
    write(QStringLiteral("cached.tf"), "1\n2\n3\n");
    QCOMPARE(listUntracked(m_dir.path(), "cached.tf\n", kMaxUntrackedBytes, &cache)
                 .first().added, 3);
}

QTEST_GUILESS_MAIN(TestReviewDiff)
#include "tst_reviewdiff.moc"
