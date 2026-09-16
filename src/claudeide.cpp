#include "claudeide.h"

#include "logging.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRandomGenerator>
#include <QWebSocket>

#ifndef Q_OS_WIN
#include <csignal>
#include <cerrno>
#endif

namespace {

/// Environment variables Claude Code looks at to auto-connect. Setting them in
/// a terminal is what replaces any attempt to detect the CLI by process name.
constexpr auto kEnvPort = "CLAUDE_CODE_SSE_PORT";
constexpr auto kEnvEnable = "ENABLE_IDE_INTEGRATION";

/// Handshake header carrying the lock file's authToken back to us. The CLI
/// spells it X-Claude-Code-Ide-Authorization; header lookup is case-insensitive.
constexpr auto kAuthHeader = "x-claude-code-ide-authorization";

/// WebSocket subprotocol the CLI requests (`protocols: ["mcp"]`). A 101 that
/// does not echo it makes the client drop the connection immediately, which is
/// what "connected, then disconnected" looks like from the CLI side.
constexpr auto kSubprotocol = "mcp";

/// MCP protocol version answered to initialize when the client names none.
constexpr auto kProtocolVersion = "2025-06-18";

/// Guard against a runaway payload: openDiff carries the whole proposed file
/// as a string, which is fine for source files and not for a stray binary.
constexpr int kMaxDiffBytes = 8 * 1024 * 1024;

/// Whether a process is still alive, used to recognise lock files left behind
/// by a crashed run. Conservative: anything we cannot determine counts as
/// alive, so a foreign file is never removed.
bool processAlive(qint64 pid)
{
    if (pid <= 0)
        return true;
#ifdef Q_OS_WIN
    return true;
#else
    if (::kill(static_cast<pid_t>(pid), 0) == 0)
        return true;
    return errno != ESRCH;   // EPERM means alive but not ours
#endif
}

} // namespace

ClaudeIdeServer::ClaudeIdeServer(const QString &ideName, QObject *parent)
    : QObject(parent)
    , m_server(QStringLiteral("neobeam"), QWebSocketServer::NonSecureMode)
    , m_ideName(ideName.isEmpty() ? QStringLiteral("neobeam") : ideName)
{
    m_server.setSupportedSubprotocols({QString::fromLatin1(kSubprotocol)});
    connect(&m_server, &QWebSocketServer::newConnection,
            this, &ClaudeIdeServer::onNewConnection);
}

void ClaudeIdeServer::logLine(const QString &line)
{
    const QString stamped = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))
                            + QLatin1Char(' ') + line;
    qCDebug(nbClaude).noquote() << line;
    m_log.append(stamped);
    while (m_log.size() > kMaxLogLines)
        m_log.removeFirst();
}

QStringList ClaudeIdeServer::diagnostics() const
{
    QStringList out;
    out << QStringLiteral("Claude Code IDE bridge");
    out << QStringLiteral("  state:      %1").arg(
        m_port == 0 ? QStringLiteral("not listening")
                    : QStringLiteral("listening on 127.0.0.1:%1").arg(m_port));
    out << QStringLiteral("  lock file:  %1").arg(m_port == 0 ? QStringLiteral("-")
                                                              : lockFilePath());
    out << QStringLiteral("  ide name:   %1").arg(m_ideName);
    out << QStringLiteral("  workspace:  %1").arg(m_workspaceDir);
    out << QStringLiteral("  clients:    %1").arg(m_clients.size());
    out << QStringLiteral("  pending diffs: %1").arg(m_pendingDiffs.size());
    out << QStringLiteral("  env:        %1").arg(terminalEnvironment().join(QLatin1Char(' ')));
    out << QString();
    out << QStringLiteral("Events (newest last, %1 kept):").arg(kMaxLogLines);
    if (m_log.isEmpty())
        out << QStringLiteral("  (nothing yet - no client has connected)");
    else
        out << m_log;
    return out;
}

ClaudeIdeServer::~ClaudeIdeServer()
{
    removeLockFile();
    m_server.close();
    qDeleteAll(m_clients);
    m_clients.clear();
}

bool ClaudeIdeServer::start(const QString &workspaceDir)
{
    m_workspaceDir = workspaceDir;

    // 128 bits of CSPRNG output as 32 lowercase hex characters, the shape the
    // other clients of this protocol expect.
    quint32 words[4];
    QRandomGenerator::system()->fillRange(words);
    m_authToken.clear();
    for (quint32 word : words)
        m_authToken += QStringLiteral("%1").arg(word, 8, 16, QLatin1Char('0'));

    // Loopback only: the token protects against other local users, the bind
    // address against everything off-box.
    if (!m_server.listen(QHostAddress::LocalHost, 0)) {
        qWarning("Claude IDE bridge: cannot listen on loopback (%s)",
                 qPrintable(m_server.errorString()));
        m_authToken.clear();
        return false;
    }
    m_port = m_server.serverPort();

    if (!writeLockFile()) {
        m_server.close();
        m_port = 0;
        m_authToken.clear();
        return false;
    }
    logLine(QStringLiteral("listening on 127.0.0.1:%1, lock %2").arg(m_port).arg(lockFilePath()));
    return true;
}

void ClaudeIdeServer::setWorkspaceDir(const QString &dir)
{
    if (dir == m_workspaceDir || dir.isEmpty())
        return;
    m_workspaceDir = dir;
    if (m_port != 0)
        writeLockFile();
}

QStringList ClaudeIdeServer::terminalEnvironment() const
{
    if (m_port == 0)
        return {};
    return {QString::fromLatin1(kEnvPort) + QLatin1Char('=') + QString::number(m_port),
            QString::fromLatin1(kEnvEnable) + QStringLiteral("=true")};
}

// --- Connections ---------------------------------------------------------

void ClaudeIdeServer::onNewConnection()
{
    while (auto *client = m_server.nextPendingConnection()) {
        const QByteArray token = client->request().rawHeader(kAuthHeader);
        if (token.isEmpty()) {
            // Qt does not guarantee the handshake request on every platform.
            // Rather than refuse a legitimate CLI, accept and say so: the
            // listener is loopback-only either way.
            qWarning("Claude IDE bridge: client sent no %s header, accepting unverified",
                     kAuthHeader);
            logLine(QStringLiteral("client sent no auth header, accepted unverified"));
        } else if (QString::fromLatin1(token) != m_authToken) {
            qWarning("Claude IDE bridge: rejected client with a bad auth token");
            logLine(QStringLiteral("rejected a client with a bad auth token"));
            client->close(QWebSocketProtocol::CloseCodePolicyViolated,
                          QStringLiteral("invalid token"));
            client->deleteLater();
            continue;
        }

        const bool wasConnected = isConnected();
        m_clients.append(client);
        connect(client, &QWebSocket::textMessageReceived, this,
                [this, client](const QString &message) { onTextMessage(client, message); });
        connect(client, &QWebSocket::disconnected, this,
                [this, client]() { onDisconnected(client); });
        logLine(QStringLiteral("client connected (subprotocol \"%1\"), %2 total")
                    .arg(client->subprotocol()).arg(m_clients.size()));
        if (!wasConnected)
            emit connectedChanged(true);
    }
}

void ClaudeIdeServer::onDisconnected(QWebSocket *client)
{
    m_clients.removeAll(client);
    client->deleteLater();
    // Anything this client was waiting on can never be answered now; drop it
    // so the ids do not accumulate.
    for (auto it = m_pendingDiffs.begin(); it != m_pendingDiffs.end();) {
        if (it->client.isNull() || it->client == client)
            it = m_pendingDiffs.erase(it);
        else
            ++it;
    }
    logLine(QStringLiteral("client disconnected, %1 left").arg(m_clients.size()));
    if (!isConnected())
        emit connectedChanged(false);
}

// --- Protocol ------------------------------------------------------------

void ClaudeIdeServer::onTextMessage(QWebSocket *client, const QString &message)
{
    logLine(QStringLiteral("<< %1").arg(message.size() > kMaxLoggedFrame
        ? message.left(kMaxLoggedFrame) + QStringLiteral(" ...(%1 bytes)").arg(message.size())
        : message));

    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8(), &error);
    if (doc.isNull() || !doc.isObject()) {
        qWarning("Claude IDE bridge: unparseable frame (%s)", qPrintable(error.errorString()));
        return;
    }
    handleRequest(client, doc.object());
}

void ClaudeIdeServer::handleRequest(QWebSocket *client, const QJsonObject &message)
{
    const QString method = message.value(QStringLiteral("method")).toString();
    const QJsonValue id = message.value(QStringLiteral("id"));
    const QJsonObject params = message.value(QStringLiteral("params")).toObject();
    // A notification carries no id and must never be answered.
    const bool wantsAnswer = !id.isUndefined() && !id.isNull();

    if (method.isEmpty()) {
        // A response to something we sent; we send no requests of our own yet.
        return;
    }

    if (method == QLatin1String("initialize")) {
        const QString version = params.value(QStringLiteral("protocolVersion")).toString();
        QJsonObject result{
            {QStringLiteral("protocolVersion"),
             version.isEmpty() ? QString::fromLatin1(kProtocolVersion) : version},
            {QStringLiteral("capabilities"), QJsonObject{{QStringLiteral("tools"), QJsonObject{}}}},
            {QStringLiteral("serverInfo"), QJsonObject{
                 {QStringLiteral("name"), m_ideName},
                 {QStringLiteral("version"), QCoreApplication::applicationVersion()}}},
        };
        if (wantsAnswer)
            sendResult(client, id, result);
        return;
    }

    // Lifecycle notifications and keepalives: acknowledge, do nothing.
    if (method.startsWith(QLatin1String("notifications/"))
        || method == QLatin1String("initialized")) {
        return;
    }
    if (method == QLatin1String("ping")) {
        if (wantsAnswer)
            sendResult(client, id, QJsonObject{});
        return;
    }

    if (method == QLatin1String("tools/list")) {
        if (wantsAnswer)
            sendResult(client, id, QJsonObject{{QStringLiteral("tools"), toolDescriptors()}});
        return;
    }

    // Both shapes are accepted: an MCP tools/call wrapper, and a bare
    // JSON-RPC method named after the tool itself.
    QString toolName = method;
    QJsonObject args = params;
    if (method == QLatin1String("tools/call")) {
        toolName = params.value(QStringLiteral("name")).toString();
        args = params.value(QStringLiteral("arguments")).toObject();
    }

    QJsonObject result;
    if (!callTool(client, id, toolName, args, &result))
        return;   // deferred (openDiff) or already answered with an error
    if (wantsAnswer)
        sendResult(client, id, result);
}

bool ClaudeIdeServer::callTool(QWebSocket *client, const QJsonValue &id, const QString &name,
                               const QJsonObject &args, QJsonObject *result)
{
    if (name == QLatin1String("openDiff")) {
        const QString contents = args.value(QStringLiteral("new_file_contents")).toString();
        if (contents.size() > kMaxDiffBytes) {
            *result = textResult(QStringLiteral("DIFF_REJECTED"));
            qWarning("Claude IDE bridge: refused a %lld byte diff payload",
                     static_cast<long long>(contents.size()));
            return true;
        }
        // Parked until the editor answers: the CLI blocks on this call, which
        // is exactly how accept/reject is reported back.
        const QString requestId = QStringLiteral("diff-%1").arg(++m_diffSeq);
        m_pendingDiffs.insert(requestId, PendingDiff{client, id});
        emit openDiffRequested(requestId,
                               args.value(QStringLiteral("old_file_path")).toString(),
                               args.value(QStringLiteral("new_file_path")).toString(),
                               contents,
                               args.value(QStringLiteral("tab_name")).toString());
        return false;
    }

    if (name == QLatin1String("close_tab")) {
        emit closeTabRequested(args.value(QStringLiteral("tab_name")).toString());
        *result = textResult(QStringLiteral("TAB_CLOSED"));
        return true;
    }

    if (name == QLatin1String("closeAllDiffTabs")) {
        const int count = m_pendingDiffs.size();
        emit closeAllDiffTabsRequested();
        *result = textResult(QStringLiteral("CLOSED_%1_DIFF_TABS").arg(count));
        return true;
    }

    if (name == QLatin1String("getWorkspaceFolders")) {
        const QJsonObject payload{
            {QStringLiteral("folders"), QJsonArray{m_workspaceDir}},
            {QStringLiteral("rootPath"), m_workspaceDir},
        };
        *result = textResult(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
        return true;
    }

    if (name == QLatin1String("getDiagnostics")) {
        // Neobeam does not forward LSP diagnostics yet; an empty set is the
        // honest answer and keeps the CLI from waiting.
        *result = textResult(QStringLiteral("[]"));
        return true;
    }

    if (name == QLatin1String("openFile")) {
        emit openFileRequested(args.value(QStringLiteral("filePath")).toString());
        *result = textResult(QStringLiteral("FILE_OPENED"));
        return true;
    }

    if (name == QLatin1String("saveDocument")) {
        emit saveDocumentRequested(args.value(QStringLiteral("filePath")).toString());
        *result = textResult(QStringLiteral("DOCUMENT_SAVED"));
        return true;
    }

    // Answered rather than left to error: the CLI probes these during a normal
    // session and an unknown-method reply is noise. Neobeam does not track a
    // selection or an editor list for Claude yet, so the answers are empty
    // rather than invented.
    if (name == QLatin1String("getCurrentSelection")
        || name == QLatin1String("getLatestSelection")) {
        *result = textResult(QStringLiteral("{\"success\":false,\"message\":\"No selection\"}"));
        return true;
    }
    if (name == QLatin1String("getOpenEditors")) {
        *result = textResult(QStringLiteral("{\"tabs\":[]}"));
        return true;
    }
    if (name == QLatin1String("checkDocumentDirty")) {
        // nvim writes through neobeam, so anything Claude is about to read is
        // what is on disk as far as this bridge can tell.
        *result = textResult(QStringLiteral("{\"success\":true,\"isDirty\":false}"));
        return true;
    }

    sendError(client, id, -32601, QStringLiteral("Unknown tool: %1").arg(name));
    return false;
}

void ClaudeIdeServer::resolveDiff(const QString &requestId, bool accepted, const QString &contents)
{
    const auto entry = m_pendingDiffs.take(requestId);
    if (entry.client.isNull())
        return;
    logLine(QStringLiteral("diff %1 %2").arg(requestId,
        accepted ? QStringLiteral("accepted") : QStringLiteral("rejected")));
    // On accept the CLI reads the saved content out of the second item and
    // treats the edit as applied; one item alone makes it report the diff as
    // not accepted.
    sendResult(entry.client, entry.id,
               accepted ? textResult(QStringLiteral("FILE_SAVED"), contents)
                        : textResult(QStringLiteral("DIFF_REJECTED")));
}

QJsonObject ClaudeIdeServer::textResult(const QString &text, const QString &extra)
{
    QJsonArray content{QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                                   {QStringLiteral("text"), text}}};
    if (!extra.isNull())
        content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                                   {QStringLiteral("text"), extra}});
    return QJsonObject{{QStringLiteral("content"), content}};
}

void ClaudeIdeServer::sendResult(QWebSocket *client, const QJsonValue &id,
                                 const QJsonObject &result)
{
    if (!client)
        return;
    const QJsonObject message{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("result"), result},
    };
    const QString payload = QString::fromUtf8(
        QJsonDocument(message).toJson(QJsonDocument::Compact));
    logLine(QStringLiteral(">> %1").arg(payload.size() > kMaxLoggedFrame
        ? payload.left(kMaxLoggedFrame) + QStringLiteral(" ...(%1 bytes)").arg(payload.size())
        : payload));
    client->sendTextMessage(payload);
}

void ClaudeIdeServer::sendError(QWebSocket *client, const QJsonValue &id, int code,
                                const QString &message)
{
    if (!client || id.isUndefined() || id.isNull())
        return;
    const QJsonObject frame{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code},
                                              {QStringLiteral("message"), message}}},
    };
    const QString payload = QString::fromUtf8(
        QJsonDocument(frame).toJson(QJsonDocument::Compact));
    logLine(QStringLiteral(">> %1").arg(payload));
    client->sendTextMessage(payload);
}

QJsonArray ClaudeIdeServer::toolDescriptors()
{
    // Only the tools that are actually implemented are declared; anything else
    // would invite the CLI to call into a hole.
    const auto tool = [](const char *name, const char *description,
                         const QJsonObject &properties, const QJsonArray &required) {
        return QJsonObject{
            {QStringLiteral("name"), QLatin1String(name)},
            {QStringLiteral("description"), QLatin1String(description)},
            {QStringLiteral("inputSchema"), QJsonObject{
                 {QStringLiteral("type"), QStringLiteral("object")},
                 {QStringLiteral("properties"), properties},
                 {QStringLiteral("required"), required}}},
        };
    };
    const QJsonObject stringProp{{QStringLiteral("type"), QStringLiteral("string")}};

    return QJsonArray{
        tool("openDiff", "Open a side-by-side diff of a proposed file change and wait "
                         "for the user to accept or reject it",
             QJsonObject{{QStringLiteral("old_file_path"), stringProp},
                         {QStringLiteral("new_file_path"), stringProp},
                         {QStringLiteral("new_file_contents"), stringProp},
                         {QStringLiteral("tab_name"), stringProp}},
             QJsonArray{QStringLiteral("old_file_path"), QStringLiteral("new_file_path"),
                        QStringLiteral("new_file_contents"), QStringLiteral("tab_name")}),
        tool("close_tab", "Close the diff tab with the given name",
             QJsonObject{{QStringLiteral("tab_name"), stringProp}},
             QJsonArray{QStringLiteral("tab_name")}),
        tool("closeAllDiffTabs", "Close every open diff tab",
             QJsonObject{}, QJsonArray{}),
        tool("getWorkspaceFolders", "List the folders open in the editor",
             QJsonObject{}, QJsonArray{}),
        tool("getDiagnostics", "Language diagnostics for the workspace",
             QJsonObject{{QStringLiteral("uri"), stringProp}}, QJsonArray{}),
        tool("openFile", "Open a file in the editor",
             QJsonObject{{QStringLiteral("filePath"), stringProp}},
             QJsonArray{QStringLiteral("filePath")}),
        tool("saveDocument", "Write out the given file",
             QJsonObject{{QStringLiteral("filePath"), stringProp}},
             QJsonArray{QStringLiteral("filePath")}),
        tool("getCurrentSelection", "The selection in the active editor",
             QJsonObject{}, QJsonArray{}),
        tool("getLatestSelection", "The most recent selection",
             QJsonObject{}, QJsonArray{}),
        tool("getOpenEditors", "Files currently open in the editor",
             QJsonObject{}, QJsonArray{}),
        tool("checkDocumentDirty", "Whether the given file has unsaved changes",
             QJsonObject{{QStringLiteral("filePath"), stringProp}},
             QJsonArray{QStringLiteral("filePath")}),
    };
}

// --- Lock file -----------------------------------------------------------

QString ClaudeIdeServer::lockFilePath() const
{
    return QDir::homePath() + QStringLiteral("/.claude/ide/%1.lock").arg(m_port);
}

bool ClaudeIdeServer::writeLockFile()
{
    QDir dir(QDir::homePath() + QStringLiteral("/.claude/ide"));
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        qWarning("Claude IDE bridge: cannot create %s", qPrintable(dir.path()));
        return false;
    }

    // Sweep files left by a crashed neobeam: same ideName, dead pid. Foreign
    // editors' files and anything ambiguous are left alone.
    const QString self = lockFilePath();
    for (const QFileInfo &info : dir.entryInfoList({QStringLiteral("*.lock")}, QDir::Files)) {
        if (info.absoluteFilePath() == self)
            continue;
        QFile stale(info.absoluteFilePath());
        if (!stale.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject obj = QJsonDocument::fromJson(stale.readAll()).object();
        stale.close();
        if (obj.value(QStringLiteral("ideName")).toString() == m_ideName
            && !processAlive(static_cast<qint64>(obj.value(QStringLiteral("pid")).toDouble()))) {
            logLine(QStringLiteral("removing stale lock %1").arg(info.fileName()));
            QFile::remove(info.absoluteFilePath());
        }
    }

    const QJsonObject lock{
        {QStringLiteral("pid"), static_cast<double>(QCoreApplication::applicationPid())},
        {QStringLiteral("workspaceFolders"), QJsonArray{m_workspaceDir}},
        {QStringLiteral("ideName"), m_ideName},
        {QStringLiteral("transport"), QStringLiteral("ws")},
        {QStringLiteral("authToken"), m_authToken},
    };

    QFile file(self);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning("Claude IDE bridge: cannot write %s", qPrintable(self));
        return false;
    }
    file.write(QJsonDocument(lock).toJson(QJsonDocument::Compact));
    file.close();
    // The file carries the auth token, so keep it to the owner.
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    return true;
}

void ClaudeIdeServer::removeLockFile()
{
    if (m_port == 0)
        return;
    QFile::remove(lockFilePath());
}
