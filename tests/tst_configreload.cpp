#include "configreload.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <memory>

/// Reloading nvbeam.toml in a running window: which options are taken over,
/// when the file is refused, and when a change on disk is noticed at all.
class TestConfigReload : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void everyOptionIsListed();
    void liveOptionsAreTakenOver();
    void otherOptionsKeepTheRunningValue();
    void aNewThemeBringsItsColors();

    void aBrokenFileIsRefused();
    void aMissingFileIsRefusedAndNotCreated();
    void commandLineOptionsWinAgain();

    void noticesAWriteInPlace();
    void noticesAReplacedFile();
    void noticesAReplacedSymlinkTarget();
    void ignoresOtherFilesAndSameContent();
    void aFileMissingForAMomentIsOneChange();

private:
    void write(const QString &name, const QByteArray &body);
    /// Save the way many editors do: write a new file, rename it over the old.
    void replace(const QString &name, const QByteArray &body);
    QString file(const QString &name) const { return m_dir->filePath(name); }

    std::unique_ptr<QTemporaryDir> m_dir;
};

/// Longer than the watcher waits for a save to settle.
static constexpr int kSettled = 500;

void TestConfigReload::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_dir->isValid());
}

void TestConfigReload::write(const QString &name, const QByteArray &body)
{
    QFile f(file(name));
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(body);
}

void TestConfigReload::replace(const QString &name, const QByteArray &body)
{
    write(name + ".new", body);
    QCOMPARE(std::rename(file(name + ".new").toLocal8Bit(), file(name).toLocal8Bit()), 0);
}

void TestConfigReload::everyOptionIsListed()
{
    // Fails when an option was added to config.cpp only: it would then be
    // ignored by a reload without telling the user.
    QStringList known = Config::knownOptionNames();
    QStringList listed = reloadableOptionNames();
    known.sort();
    listed.sort();
    QCOMPARE(listed, known);
}

void TestConfigReload::liveOptionsAreTakenOver()
{
    Config running, loaded;
    loaded.fontSize = 14;
    loaded.terminalScrollback = 5000;
    loaded.projects = {{QStringLiteral("/tmp"), QStringLiteral("tmp"), {}}};
    const ConfigChanges changes = takeLiveOptions(running, loaded);
    QCOMPARE(changes.config.fontSize, 14);
    QCOMPARE(changes.config.terminalScrollback, 5000);
    QCOMPARE(changes.config.projects.size(), 1);
    QVERIFY(changes.nextStart.isEmpty());
}

void TestConfigReload::otherOptionsKeepTheRunningValue()
{
    Config running, loaded;
    loaded.extMessages = false;
    loaded.terminalShell = QStringLiteral("/bin/dash");
    const ConfigChanges changes = takeLiveOptions(running, loaded);
    QCOMPARE(changes.config.extMessages, true);
    QVERIFY(changes.config.terminalShell.isEmpty());
    QCOMPARE(changes.nextStart, (QStringList{"[terminal] shell", "[ui] ext_messages"}));
}

void TestConfigReload::aNewThemeBringsItsColors()
{
    write("a.toml", "");
    write("b.toml", "[ui]\ntheme = \"catppuccin-latte\"\n");
    const Config running = Config::load(file("a.toml"));
    const Config loaded = Config::load(file("b.toml"));
    QVERIFY(running.mouseSelectionColor != loaded.mouseSelectionColor);
    const ConfigChanges changes = takeLiveOptions(running, loaded);
    QVERIFY(changes.nextStart.isEmpty());
    QVERIFY(changes.config.theme == loaded.theme);
    QCOMPARE(changes.config.mouseSelectionColor, loaded.mouseSelectionColor);
    QCOMPARE(changes.config.terminalColorScheme, loaded.terminalColorScheme);
}

void TestConfigReload::aBrokenFileIsRefused()
{
    write("c.toml", "[font\nsize = 12\n");
    QList<ConfigIssue> issues;
    QVERIFY(!rereadConfig({file("c.toml")}, &issues));
    QCOMPARE(issues.size(), 1);
    QCOMPARE(issues.first().severity, ConfigIssue::Error);
}

void TestConfigReload::aMissingFileIsRefusedAndNotCreated()
{
    QList<ConfigIssue> issues;
    QVERIFY(!rereadConfig({file("none.toml")}, &issues));
    QVERIFY(issues.isEmpty());
    QVERIFY(!QFile::exists(file("none.toml")));
}

void TestConfigReload::commandLineOptionsWinAgain()
{
    write("c.toml", "[font]\nfamily = \"File\"\nsize = 12\n[ui]\next_tabline = false\n");
    ConfigSource source;
    source.path = file("c.toml");
    source.fontSize = 20;
    source.nativeUi = true;
    const std::optional<Config> cfg = rereadConfig(source, nullptr);
    QVERIFY(cfg);
    QCOMPARE(cfg->fontFamily, QStringLiteral("File"));
    QCOMPARE(cfg->fontSize, 20);
    QCOMPARE(cfg->extTabline, true);
}

void TestConfigReload::noticesAWriteInPlace()
{
    write("c.toml", "a");
    ConfigWatcher watcher(file("c.toml"));
    QSignalSpy changed(&watcher, &ConfigWatcher::changed);
    write("c.toml", "b");
    QTRY_COMPARE(changed.count(), 1);
}

void TestConfigReload::noticesAReplacedFile()
{
    write("c.toml", "a");
    ConfigWatcher watcher(file("c.toml"));
    QSignalSpy changed(&watcher, &ConfigWatcher::changed);
    replace("c.toml", "b");
    QTRY_COMPARE(changed.count(), 1);
    // The rename ended the watch on the old file; both kinds still work.
    write("c.toml", "c");
    QTRY_COMPARE(changed.count(), 2);
    replace("c.toml", "d");
    QTRY_COMPARE(changed.count(), 3);
}

void TestConfigReload::noticesAReplacedSymlinkTarget()
{
    QVERIFY(QDir(m_dir->path()).mkpath("dotfiles"));
    QVERIFY(QDir(m_dir->path()).mkpath("config"));
    write("dotfiles/c.toml", "a");
    QVERIFY(QFile::link(file("dotfiles/c.toml"), file("config/c.toml")));
    ConfigWatcher watcher(file("config/c.toml"));
    QSignalSpy changed(&watcher, &ConfigWatcher::changed);
    replace("dotfiles/c.toml", "b");
    QTRY_COMPARE(changed.count(), 1);
}

void TestConfigReload::ignoresOtherFilesAndSameContent()
{
    write("c.toml", "a");
    ConfigWatcher watcher(file("c.toml"));
    QSignalSpy changed(&watcher, &ConfigWatcher::changed);
    write("session.ini", "x");
    write("c.toml", "a");
    QTest::qWait(kSettled);
    QCOMPARE(changed.count(), 0);
}

void TestConfigReload::aFileMissingForAMomentIsOneChange()
{
    write("c.toml", "a");
    ConfigWatcher watcher(file("c.toml"));
    QSignalSpy changed(&watcher, &ConfigWatcher::changed);
    QVERIFY(QFile::remove(file("c.toml")));
    QTest::qWait(kSettled);
    QCOMPARE(changed.count(), 0);
    write("c.toml", "b");
    QTest::qWait(kSettled);
    QCOMPARE(changed.count(), 1);
}

QTEST_GUILESS_MAIN(TestConfigReload)
#include "tst_configreload.moc"
