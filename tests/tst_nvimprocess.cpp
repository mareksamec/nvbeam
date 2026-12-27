#include "nvimprocess.h"

#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

/// Following nvim through :restart. A shell script named "nvim" stands in for
/// the old instance (it announces a new server and exits), the test itself
/// plays the new server.
class TestNvimProcess : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void exitWithoutRestartFinishes();
    void restartFollowsTheNewServer();
    void restartOfARestartedServer();
    void unreachableServerFinishes();
    void stopQuitsARestartedServer();

private:
    /// What nvim sends for :restart. chan_config is the 0.13+ argument.
    static QByteArray restartEvent(const QString &address, bool withChannelConfig);
    /// Make the stand-in nvim print these bytes and exit.
    void nvimPrints(const QByteArray &bytes);
    QString address(const QString &name) const { return m_dir.filePath(name); }

    QTemporaryDir m_dir;
};

/// Response [1, 0, nil, nil]: any response makes NvimProcess emit ready().
static const QByteArray kResponse = QByteArray::fromHex("940100c0c0");

QByteArray TestNvimProcess::restartEvent(const QString &address, bool withChannelConfig)
{
    // [2, "redraw", [["restart", [address, {"detach": false}]]]]
    const QByteArray path = address.toUtf8();
    QByteArray msg = QByteArray::fromHex("9302") + "\xa6redraw" + QByteArray::fromHex("9192")
                     + "\xa7restart";
    msg += withChannelConfig ? '\x92' : '\x91';
    msg += '\xd9';
    msg += char(path.size());
    msg += path;
    if (withChannelConfig)
        msg += QByteArray::fromHex("81") + "\xa6" "detach" + QByteArray::fromHex("c2");
    return msg;
}

void TestNvimProcess::nvimPrints(const QByteArray &bytes)
{
    QFile out(m_dir.filePath("output"));
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write(bytes);
}

void TestNvimProcess::initTestCase()
{
    QVERIFY(m_dir.isValid());
    QFile script(m_dir.filePath("nvim"));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\ncat \"$(dirname \"$0\")/output\"\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("PATH", m_dir.path().toLocal8Bit() + ':' + qgetenv("PATH"));
}

void TestNvimProcess::init()
{
    nvimPrints({});
}

void TestNvimProcess::exitWithoutRestartFinishes()
{
    NvimProcess nvim;
    QSignalSpy finished(&nvim, &NvimProcess::finished);
    QSignalSpy restarting(&nvim, &NvimProcess::restarting);
    nvim.start();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(restarting.count(), 0);
}

void TestNvimProcess::restartFollowsTheNewServer()
{
    QLocalServer server;
    QVERIFY(server.listen(address("new")));
    nvimPrints(restartEvent(address("new"), true));

    NvimProcess nvim;
    QSignalSpy finished(&nvim, &NvimProcess::finished);
    QSignalSpy restarting(&nvim, &NvimProcess::restarting);
    QSignalSpy ready(&nvim, &NvimProcess::ready);
    nvim.start();
    QTRY_COMPARE(restarting.count(), 1);
    QTRY_VERIFY(server.hasPendingConnections());
    QLocalSocket *peer = server.nextPendingConnection();

    // The channel properties are handed over before anything else.
    QByteArray received;
    QTRY_VERIFY((received += peer->readAll()).contains("nvim_get_api_info"));
    QVERIFY(received.contains("nvim_chan_set"));
    QVERIFY(received.indexOf("nvim_chan_set") < received.indexOf("nvim_get_api_info"));
    QVERIFY(received.contains("\xa6" "detach\xc2"));

    QCOMPARE(ready.count(), 0);
    peer->write(kResponse);
    QTRY_COMPARE(ready.count(), 1);
    QCOMPARE(finished.count(), 0);

    // A plain exit of the new instance is reported like any other.
    peer->disconnectFromServer();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(restarting.count(), 1);
}

void TestNvimProcess::restartOfARestartedServer()
{
    QLocalServer first, second;
    QVERIFY(first.listen(address("first")));
    QVERIFY(second.listen(address("second")));
    nvimPrints(restartEvent(address("first"), false)); // as Neovim 0.12 sends it

    NvimProcess nvim;
    QSignalSpy finished(&nvim, &NvimProcess::finished);
    QSignalSpy restarting(&nvim, &NvimProcess::restarting);
    nvim.start();
    QTRY_VERIFY(first.hasPendingConnections());
    QLocalSocket *peer = first.nextPendingConnection();
    QByteArray received;
    QTRY_VERIFY((received += peer->readAll()).contains("nvim_get_api_info"));
    QVERIFY(!received.contains("nvim_chan_set"));

    // Event and disconnect arrive together, as they do when nvim exits.
    peer->write(restartEvent(address("second"), false));
    peer->disconnectFromServer();
    QTRY_VERIFY(second.hasPendingConnections());
    QTRY_COMPARE(restarting.count(), 2);
    QCOMPARE(finished.count(), 0);
}

void TestNvimProcess::unreachableServerFinishes()
{
    nvimPrints(restartEvent(address("nobody-listens"), true));
    NvimProcess nvim;
    QSignalSpy finished(&nvim, &NvimProcess::finished);
    QSignalSpy restarting(&nvim, &NvimProcess::restarting);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot connect to the restarted nvim"));
    nvim.start();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(restarting.count(), 0);
}

void TestNvimProcess::stopQuitsARestartedServer()
{
    QLocalServer server;
    QVERIFY(server.listen(address("quit")));
    nvimPrints(restartEvent(address("quit"), true));

    NvimProcess nvim;
    nvim.start();
    QTRY_VERIFY(server.hasPendingConnections());
    QLocalSocket *peer = server.nextPendingConnection();
    nvim.stop(); // the peer never hangs up: must return anyway
    QByteArray received;
    QTRY_VERIFY((received += peer->readAll()).contains("qa!"));
    QTRY_COMPARE(peer->state(), QLocalSocket::UnconnectedState);
}

QTEST_GUILESS_MAIN(TestNvimProcess)
#include "tst_nvimprocess.moc"
