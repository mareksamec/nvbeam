#include "pathinput.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

/// The switcher's path mode input: "~" handling, restarting a path midway and
/// resolving it against nvim's cwd. HOME is redirected by the test runner, so
/// expectations are built from QDir::homePath() rather than a fixed path.
class TestPathInput : public QObject
{
    Q_OBJECT

private slots:
    void restartsAtANewRoot_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("restarted");

        QTest::newRow("home typed after the prefill") << "~/~/Projects" << "~/Projects";
        QTest::newRow("root typed after the prefill") << "~//etc" << "/etc";
        QTest::newRow("root inside an absolute path") << "/a//b" << "/b";
        QTest::newRow("deeper prefill") << "~/code//etc" << "/etc";
        QTest::newRow("last restart wins") << "/a//b/~/c" << "~/c";
        QTest::newRow("home as the last thing typed") << "/srv/~" << "~";
        QTest::newRow("no restart") << "~/Projects/nvbeam" << "~/Projects/nvbeam";
        QTest::newRow("trailing separator kept") << "~/Projects/" << "~/Projects/";
        QTest::newRow("tilde inside a name") << "~/a~b/c" << "~/a~b/c";
        QTest::newRow("relative") << "src/app" << "src/app";
        QTest::newRow("plain tilde") << "~" << "~";
        QTest::newRow("empty") << "" << "";
    }

    void restartsAtANewRoot()
    {
        QFETCH(QString, text);
        QFETCH(QString, restarted);
        QCOMPARE(restartPath(text), restarted);
    }

    void resolvesAgainstTheBase_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("resolved");

        const QString home = QDir::homePath();
        QTest::newRow("home typed after the prefill") << "~/~/Projects" << home + "/Projects";
        QTest::newRow("root typed after the prefill") << "~//etc" << "/etc";
        QTest::newRow("root inside an absolute path") << "/a//b" << "/b";
        QTest::newRow("relative is anchored at the base") << "src" << "/base/dir/src";
        QTest::newRow("empty is the base") << "" << "/base/dir";
        QTest::newRow("blank is the base") << "  " << "/base/dir";
        QTest::newRow("plain tilde") << "~" << home;
        QTest::newRow("trailing separator kept") << "~/Projects/" << home + "/Projects/";
    }

    void resolvesAgainstTheBase()
    {
        QFETCH(QString, text);
        QFETCH(QString, resolved);
        QCOMPARE(resolvePath(text, QStringLiteral("/base/dir")), resolved);
    }

    void collapsesAndExpandsHome()
    {
        const QString home = QDir::homePath();
        QCOMPARE(collapseHome(home), QStringLiteral("~"));
        QCOMPARE(collapseHome(home + "/x/y"), QStringLiteral("~/x/y"));
        // A sibling whose name only starts with the home directory's.
        QCOMPARE(collapseHome(home + "ish/x"), home + "ish/x");
        QCOMPARE(collapseHome(QStringLiteral("/etc")), QStringLiteral("/etc"));

        QCOMPARE(expandHome(QStringLiteral("~")), home);
        QCOMPARE(expandHome(QStringLiteral("~/x")), home + "/x");
        QCOMPARE(expandHome(QStringLiteral("~x")), QStringLiteral("~x"));
        QCOMPARE(expandHome(QStringLiteral("rel")), QStringLiteral("rel"));
    }

    /// The switcher's new-folder action: nested creation, and the cases that
    /// must leave the filesystem alone or report failure.
    void createsFolders()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());

        const QString single = root.filePath(QStringLiteral("new"));
        QCOMPARE(createFolder(single), CreateFolderResult::Created);
        QVERIFY(QFileInfo(single).isDir());
        QCOMPARE(createFolder(single), CreateFolderResult::AlreadyExists);

        const QString nested = root.filePath(QStringLiteral("a/b/c"));
        QCOMPARE(createFolder(nested), CreateFolderResult::Created);
        QVERIFY(QFileInfo(nested).isDir());

        const QString file = root.filePath(QStringLiteral("file.txt"));
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QCOMPARE(createFolder(file), CreateFolderResult::NotAFolder);
        // A file in the middle of the path blocks mkpath.
        QCOMPARE(createFolder(file + QStringLiteral("/below")), CreateFolderResult::Failed);
    }

    void reportsAFolderItCannotCreate()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString locked = QDir(tmp.path()).filePath(QStringLiteral("locked"));
        QVERIFY(QDir().mkdir(locked));
        QVERIFY(QFile::setPermissions(locked, QFile::ReadOwner | QFile::ExeOwner));
        // root ignores permission bits, so the check means nothing there.
        if (QFileInfo(locked).isWritable()) {
            QFile::setPermissions(locked, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            QSKIP("Directory permissions are not enforced for this user");
        }
        const CreateFolderResult result = createFolder(locked + QStringLiteral("/new"));
        QFile::setPermissions(locked, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QCOMPARE(result, CreateFolderResult::Failed);
    }

    /// Start directory of the file dialog for a half-typed path.
    void findsTheNearestExistingFolder()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());
        QVERIFY(root.mkpath(QStringLiteral("a/b")));
        QFile f(root.filePath(QStringLiteral("a/file.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();

        const QString ab = root.filePath(QStringLiteral("a/b"));
        QCOMPARE(nearestExistingFolder(ab), ab);
        QCOMPARE(nearestExistingFolder(ab + QStringLiteral("/")), ab);
        QCOMPARE(nearestExistingFolder(ab + QStringLiteral("/not/yet")), ab);
        QCOMPARE(nearestExistingFolder(root.filePath(QStringLiteral("a/file.txt"))),
                 root.filePath(QStringLiteral("a")));
        QCOMPARE(nearestExistingFolder(QString()), QString());
    }

    /// Dolphin's Places file: local folders in order, everything else left out.
    void readsPlacesFromXbel()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());
        for (const char *name : {"one", "two", "hidden"})
            QVERIFY(root.mkdir(QLatin1String(name)));
        const auto url = [&](const char *name) {
            return QUrl::fromLocalFile(root.filePath(QLatin1String(name))).toString();
        };

        const QString xbel = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE xbel>\n"
            "<xbel xmlns:bookmark=\"http://www.freedesktop.org/standards/desktop-bookmarks\">\n"
            " <info><metadata owner=\"http://www.kde.org\">"
            "<GroupState-Places-IsHidden>false</GroupState-Places-IsHidden></metadata></info>\n"
            " <bookmark href=\"%1\"><title>Two</title></bookmark>\n"
            " <bookmark href=\"trash:/\"><title>Trash</title></bookmark>\n"
            " <bookmark href=\"remote:/\"><title>Network</title></bookmark>\n"
            " <bookmark href=\"%2\"><title>Hidden</title><info>"
            "<metadata owner=\"http://www.kde.org\"><IsHidden>true</IsHidden></metadata>"
            "</info></bookmark>\n"
            " <bookmark href=\"%3\"><title>Gone</title></bookmark>\n"
            " <bookmark href=\"%4\"><title>One</title><info>"
            "<metadata owner=\"http://www.kde.org\"><IsHidden>false</IsHidden></metadata>"
            "</info></bookmark>\n"
            " <bookmark href=\"%1\"><title>Two again</title></bookmark>\n"
            "</xbel>\n")
            .arg(url("two"), url("hidden"), url("gone"), url("one"));

        const QString path = root.filePath(QStringLiteral("user-places.xbel"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(xbel.toUtf8());
        f.close();

        QCOMPARE(placesFromXbel(path),
                 QStringList({root.filePath(QStringLiteral("two")),
                              root.filePath(QStringLiteral("one"))}));
    }

    void ignoresAMissingOrBrokenXbel()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());
        QCOMPARE(placesFromXbel(root.filePath(QStringLiteral("absent.xbel"))), QStringList());

        const QString path = root.filePath(QStringLiteral("broken.xbel"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QStringLiteral("<xbel><bookmark href=\"%1\">")
                    .arg(QUrl::fromLocalFile(root.path()).toString()).toUtf8());
        f.close();
        QCOMPARE(placesFromXbel(path), QStringList());
    }
};

QTEST_MAIN(TestPathInput)
#include "tst_pathinput.moc"
