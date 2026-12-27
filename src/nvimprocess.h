#pragma once

#include <QObject>
#include <QProcess>
#include <QVariant>
#include <QByteArray>
#include <QHash>
#include <functional>

class QLocalSocket;

/// Manages the embedded Neovim process and msgpack-RPC communication.
///
/// The first instance is a child process and talks over its stdin/stdout. When
/// the user runs :restart, nvim starts its own replacement and announces the
/// address in a "restart" UI event; this class then follows it over a local
/// socket. Users of the class only see restarting() and another ready().
class NvimProcess : public QObject
{
    Q_OBJECT

public:
    explicit NvimProcess(QObject *parent = nullptr);
    ~NvimProcess() override;

    void start(const QStringList &nvimArgs = {});
    void stop();

    /// Send an RPC request to Neovim
    void request(const QString &method, const QVariantList &args);

    /// Send an RPC request with a callback for the response
    void request(const QString &method, const QVariantList &args,
                 std::function<void(const QVariant &)> callback);

    /// Send an RPC notification to Neovim
    void notify(const QString &method, const QVariantList &args);

signals:
    /// Emitted when a redraw notification arrives with its event list
    void redraw(const QVariantList &events);

    /// Emitted for any non-"redraw" RPC notification, i.e. custom events
    /// pushed from Lua via vim.rpcnotify (e.g. "nvbeam_git_event").
    void notification(const QString &method, const QVariantList &args);

    /// Emitted when Neovim is ready to receive commands
    void ready();

    /// Emitted when nvim replaced itself (:restart) and the connection to the
    /// new instance is up. ready() follows. State of the old one is void.
    void restarting();

    /// Emitted when Neovim exits without a replacement
    void finished();

private slots:
    void onReadyRead();
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);

private:
    /// Forget everything that belongs to the previous nvim instance.
    void resetRpcState();
    /// Ask for a first response, which is what triggers ready().
    void requestReady();
    /// Remember the replacement server a "restart" UI event announces.
    void noteRestart(const QVariantList &events);
    /// The current instance is gone: follow its replacement, or report the exit.
    void onChannelClosed();
    /// Connect to the server announced by noteRestart(). False on failure.
    bool connectToReplacement();
    void parseMessages(const QByteArray &data);
    QByteArray encodeMsgpack(const QVariant &value);
    QVariant decodeMsgpack(const QByteArray &data, int &offset);

    QProcess *m_process = nullptr;
    QLocalSocket *m_socket = nullptr;   // set while attached to a restarted nvim
    QIODevice *m_channel = nullptr;     // where RPC goes: m_process or m_socket
    QString m_restartAddress;           // replacement server, empty = none announced
    QVariantMap m_restartChannelConfig; // channel properties to carry over to it
    QByteArray m_buffer;
    uint32_t m_msgid = 0;
    bool m_waitingForReady = false;
    // Set by decodeMsgpack() when it runs out of bytes mid-value (the message
    // was only partially received). parseMessages() uses this to keep the
    // partial bytes buffered until the rest arrives, instead of misparsing or
    // discarding them. Necessary because nested containers (arrays/maps) would
    // otherwise swallow a truncated child and return a non-null partial value.
    bool m_decodeIncomplete = false;
    QHash<uint32_t, std::function<void(const QVariant &)>> m_callbacks;
};
