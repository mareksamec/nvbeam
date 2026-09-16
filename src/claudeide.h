#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWebSocketServer>

class QWebSocket;

/// Hosts the Claude Code "IDE integration" contract, the same one the VS Code
/// and JetBrains extensions host, so a `claude` started in one of neobeam's
/// terminals talks to the editor instead of running blind.
///
/// How the handshake works, and why no process detection is needed: the server
/// listens on a random loopback port, publishes ~/.claude/ide/<port>.lock with
/// an auth token, and neobeam injects CLAUDE_CODE_SSE_PORT and
/// ENABLE_IDE_INTEGRATION into the environment of every terminal it spawns.
/// The CLI connects on its own from those variables, whatever the binary is
/// called and however it is aliased, and "a client is connected here" is then
/// the authoritative signal that Claude is running.
///
/// This class is transport and protocol only: it knows nothing about Neovim or
/// widgets. Editor work arrives as signals and the owner answers it later
/// (openDiff blocks the CLI until resolveDiff() is called).
///
/// The protocol is not published by Anthropic; the shapes here follow the
/// public reverse-engineered clients (coder/claudecode.nvim and friends). Run
/// with QT_LOGGING_RULES="neobeam.claude.debug=true" to see every frame.
class ClaudeIdeServer : public QObject
{
    Q_OBJECT

public:
    explicit ClaudeIdeServer(const QString &ideName, QObject *parent = nullptr);
    ~ClaudeIdeServer() override;

    /// Bind a free loopback port and publish the lock file. Returns false when
    /// the port cannot be bound, in which case the bridge stays inert and
    /// terminalEnvironment() is empty, so nothing else in the app changes.
    bool start(const QString &workspaceDir);

    /// Rewrite the lock file's workspaceFolders after a project switch. Only
    /// affects which workspace a later connection matches; connected clients
    /// are untouched.
    void setWorkspaceDir(const QString &dir);

    /// "NAME=value" entries to merge into the environment of terminals that
    /// may run Claude. Empty while not listening.
    QStringList terminalEnvironment() const;

    /// Whether at least one Claude client is connected.
    bool isConnected() const { return !m_clients.isEmpty(); }

    /// Answer a pending openDiff. On accept the CLI wants the content that was
    /// actually saved back alongside FILE_SAVED (it reads the second content
    /// item), so `contents` carries the buffer as the user wrote it. Unknown
    /// ids are ignored (the client already left).
    void resolveDiff(const QString &requestId, bool accepted, const QString &contents = QString());

    /// Current state plus the recent protocol events, for the log view: port,
    /// lock file, workspace, connected clients, then one line per event.
    QStringList diagnostics() const;

signals:
    void connectedChanged(bool connected);

    /// A file change proposed by Claude. The CLI blocks until resolveDiff() is
    /// called with this requestId.
    void openDiffRequested(const QString &requestId, const QString &oldPath,
                           const QString &newPath, const QString &newContents,
                           const QString &tabName);
    void closeTabRequested(const QString &tabName);
    void closeAllDiffTabsRequested();
    /// Claude asked the editor to open a file (a reference it wants shown).
    void openFileRequested(const QString &path);
    /// Claude asked the editor to write out a file it is about to read.
    void saveDocumentRequested(const QString &path);

private:
    /// Validate the handshake token and start reading frames.
    void onNewConnection();
    void onTextMessage(QWebSocket *client, const QString &message);
    void onDisconnected(QWebSocket *client);

    /// Dispatch one decoded request. Handles both shapes seen in the wild: an
    /// MCP exchange (initialize / tools/list / tools/call) and a bare
    /// JSON-RPC method named after the tool.
    void handleRequest(QWebSocket *client, const QJsonObject &message);
    /// Run one editor tool. Returns false when the answer is deferred (the
    /// request was parked in m_pendingDiffs and a signal was emitted).
    bool callTool(QWebSocket *client, const QJsonValue &id, const QString &name,
                  const QJsonObject &args, QJsonObject *result);

    /// MCP tool result envelope: {"content":[{"type":"text","text":...}]}.
    /// A second string adds a second content item, which is what openDiff's
    /// accept answer needs (the CLI reads the saved file content from it).
    static QJsonObject textResult(const QString &text, const QString &extra = QString());

    /// Append one line to the diagnostics ring buffer and to the
    /// neobeam.claude logging category.
    void logLine(const QString &line);
    void sendResult(QWebSocket *client, const QJsonValue &id, const QJsonObject &result);
    void sendError(QWebSocket *client, const QJsonValue &id, int code, const QString &message);

    /// Declared tool list, answered to tools/list.
    static QJsonArray toolDescriptors();

    /// Write ~/.claude/ide/<port>.lock with owner-only permissions (it carries
    /// the auth token) and remove it again on shutdown.
    bool writeLockFile();
    void removeLockFile();
    QString lockFilePath() const;

    QWebSocketServer m_server;
    QList<QWebSocket *> m_clients;
    QString m_ideName;
    QString m_workspaceDir;
    QString m_authToken;   // 32 hex chars, echoed back in the handshake header
    quint16 m_port = 0;

    /// Blocking openDiff calls waiting for the editor: request id to the
    /// socket that asked, so a client that disappears cannot be answered.
    struct PendingDiff {
        QPointer<QWebSocket> client;
        QJsonValue id;
    };
    QHash<QString, PendingDiff> m_pendingDiffs;
    quint64 m_diffSeq = 0; // makes our own request ids unique

    QStringList m_log;                        // ring buffer behind diagnostics()
    static constexpr int kMaxLogLines = 300;  // kept in memory, oldest dropped
    static constexpr int kMaxLoggedFrame = 600; // a frame is elided past this
};
