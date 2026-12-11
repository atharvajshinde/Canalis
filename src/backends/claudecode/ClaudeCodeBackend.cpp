#include "ClaudeCodeBackend.h"

#include "CliVersion.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

namespace canalis::claudecode {

namespace {
constexpr qsizetype kStderrTailBytes = 4096;
constexpr int kStopGraceMs = 5000;
} // namespace

ClaudeCodeBackend::ClaudeCodeBackend(QObject *parent) : IAgentBackend(parent)
{
    connect(&m_process, &QProcess::readyReadStandardOutput, this, &ClaudeCodeBackend::onStdout);
    connect(&m_process, &QProcess::readyReadStandardError, this, &ClaudeCodeBackend::onStderr);
    connect(&m_process, &QProcess::finished, this, &ClaudeCodeBackend::onFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit agentEvent(Error{QStringLiteral("could not start '%1': %2").arg(m_program, m_process.errorString()), true});
            emit finished(-1);
        }
    });
}

ClaudeCodeBackend::~ClaudeCodeBackend()
{
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_process.closeWriteChannel();
    if (!m_process.waitForFinished(2000)) {
        m_process.terminate();
        if (!m_process.waitForFinished(2000))
            m_process.kill();
    }
}

QStringList ClaudeCodeBackend::buildArguments(const StartOptions &options)
{
    QStringList args{QStringLiteral("-p"),
                     QStringLiteral("--input-format"), QStringLiteral("stream-json"),
                     QStringLiteral("--output-format"), QStringLiteral("stream-json"),
                     QStringLiteral("--verbose"),
                     QStringLiteral("--include-partial-messages"),
                     // Permission prompts come to us as can_use_tool control requests.
                     QStringLiteral("--permission-prompt-tool"), QStringLiteral("stdio")};
    if (!options.resumeSessionId.isEmpty()) {
        args << QStringLiteral("--resume") << options.resumeSessionId;
        if (options.forkSession)
            args << QStringLiteral("--fork-session");
    }
    // The CLI accepts a chosen ID for new sessions and forks (not for a plain resume).
    if (!options.sessionId.isEmpty() && (options.resumeSessionId.isEmpty() || options.forkSession))
        args << QStringLiteral("--session-id") << options.sessionId;
    if (!options.model.isEmpty())
        args << QStringLiteral("--model") << options.model;
    if (!options.permissionMode.isEmpty())
        args << QStringLiteral("--permission-mode") << options.permissionMode;
    if (!options.effort.isEmpty())
        args << QStringLiteral("--effort") << options.effort;
    // Makes bypassPermissions available to set_permission_mode; it does not turn it on.
    if (options.allowBypass)
        args << QStringLiteral("--allow-dangerously-skip-permissions");
    return args;
}

void ClaudeCodeBackend::start(const StartOptions &options)
{
    if (m_process.state() != QProcess::NotRunning) {
        emit agentEvent(Error{QStringLiteral("session already running"), false});
        return;
    }
    if (!m_recordPrefix.isEmpty()) {
        m_recordIn = std::make_unique<QFile>(m_recordPrefix + QStringLiteral(".in.ndjson"));
        m_recordOut = std::make_unique<QFile>(m_recordPrefix + QStringLiteral(".out.ndjson"));
        if (!m_recordIn->open(QIODevice::WriteOnly | QIODevice::Truncate)
            || !m_recordOut->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            emit agentEvent(Error{QStringLiteral("cannot write recording at ") + m_recordPrefix, false});
            m_recordIn.reset();
            m_recordOut.reset();
        }
    }
    m_stopping = false;
    m_versionChecked = false;
    m_stdoutBuffer.clear();
    m_stderrTail.clear();
    if (!options.cwd.isEmpty())
        m_process.setWorkingDirectory(options.cwd);
    m_process.start(m_program, buildArguments(options));
    // stdin is buffered by QProcess until the process is up, so this is safe right away.
    sendControlRequest(QJsonObject{{QStringLiteral("subtype"), QStringLiteral("initialize")},
                                   {QStringLiteral("hooks"), QJsonValue::Null}});
}

QJsonObject ClaudeCodeBackend::buildUserMessage(const UserMessage &message)
{
    QJsonValue content = message.text;
    if (!message.attachments.isEmpty()) {
        // Pictures and documents first, then text files, then what the user typed.
        QJsonArray blocks;
        for (const Attachment &a : message.attachments) {
            if (a.kind == Attachment::Kind::Text)
                continue;
            blocks.append(QJsonObject{
                {QStringLiteral("type"),
                 a.kind == Attachment::Kind::Image ? QStringLiteral("image") : QStringLiteral("document")},
                {QStringLiteral("source"),
                 QJsonObject{{QStringLiteral("type"), QStringLiteral("base64")},
                             {QStringLiteral("media_type"), a.mediaType},
                             {QStringLiteral("data"), QString::fromLatin1(a.data.toBase64())}}},
            });
        }
        for (const Attachment &a : message.attachments) {
            if (a.kind == Attachment::Kind::Text)
                blocks.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                                          {QStringLiteral("text"), attachments::wrapText(a)}});
        }
        if (!message.text.isEmpty())
            blocks.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("text")},
                                      {QStringLiteral("text"), message.text}});
        content = blocks;
    }
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("user")},
        {QStringLiteral("message"),
         QJsonObject{{QStringLiteral("role"), QStringLiteral("user")}, {QStringLiteral("content"), content}}},
        {QStringLiteral("parent_tool_use_id"), QJsonValue::Null},
        {QStringLiteral("session_id"), QStringLiteral("default")},
    };
}

void ClaudeCodeBackend::send(const UserMessage &message)
{
    writeMessage(buildUserMessage(message));
}

void ClaudeCodeBackend::interrupt()
{
    sendControlRequest(QJsonObject{{QStringLiteral("subtype"), QStringLiteral("interrupt")}});
}

void ClaudeCodeBackend::respondPermission(const QString &requestId, const PermissionReply &reply)
{
    const PermissionRequested request = m_pendingPermissions.take(requestId);
    QJsonObject decision;
    if (reply.allow) {
        // The CLI expects the (possibly edited) input back on allow.
        decision = QJsonObject{
            {QStringLiteral("behavior"), QStringLiteral("allow")},
            {QStringLiteral("updatedInput"),
             QJsonObject::fromVariantMap(reply.updatedInput.isEmpty() ? request.input : reply.updatedInput)},
        };
        // "Always allow": hand the CLI's own suggestions back; it applies and stores them.
        if (reply.always && !request.suggestions.isEmpty())
            decision.insert(QStringLiteral("updatedPermissions"), QJsonArray::fromVariantList(request.suggestions));
    } else {
        // The message ends up in the tool result, and the API refuses empty content.
        const QString message = reply.denyMessage.trimmed().isEmpty() ? QStringLiteral("The user denied this tool call.")
                                                                      : reply.denyMessage.trimmed();
        decision = QJsonObject{{QStringLiteral("behavior"), QStringLiteral("deny")},
                               {QStringLiteral("message"), message}};
    }
    writeMessage(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("control_response")},
        {QStringLiteral("response"),
         QJsonObject{{QStringLiteral("subtype"), QStringLiteral("success")},
                     {QStringLiteral("request_id"), requestId},
                     {QStringLiteral("response"), decision}}},
    });
}

void ClaudeCodeBackend::setModel(const QString &model)
{
    const QString id = sendControlRequest(QJsonObject{{QStringLiteral("subtype"), QStringLiteral("set_model")},
                                   {QStringLiteral("model"), model.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                                              : QJsonValue(model)}});
    m_pendingModels.insert(id, model);
}

void ClaudeCodeBackend::setPermissionMode(const QString &mode)
{
    sendControlRequest(QJsonObject{{QStringLiteral("subtype"), QStringLiteral("set_permission_mode")},
                                   {QStringLiteral("mode"), mode}});
}

void ClaudeCodeBackend::stop()
{
    if (m_process.state() == QProcess::NotRunning)
        return;
    m_stopping = true;
    // Closing stdin lets the CLI finish the current turn and exit on its own.
    m_process.closeWriteChannel();
    QTimer::singleShot(kStopGraceMs, this, [this] {
        if (m_process.state() != QProcess::NotRunning)
            m_process.terminate();
    });
}

QString ClaudeCodeBackend::sendControlRequest(QJsonObject request)
{
    const QString requestId = QStringLiteral("canalis_%1").arg(++m_requestCounter);
    m_pendingControl.insert(requestId, request.value(QStringLiteral("subtype")).toString());
    writeMessage(QJsonObject{{QStringLiteral("type"), QStringLiteral("control_request")},
                             {QStringLiteral("request_id"), requestId},
                             {QStringLiteral("request"), request}});
    return requestId;
}

void ClaudeCodeBackend::writeMessage(const QJsonObject &message)
{
    if (m_process.state() == QProcess::NotRunning) {
        emit agentEvent(Error{QStringLiteral("no running session"), false});
        return;
    }
    QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_process.write(line);
    if (m_recordIn)
        m_recordIn->write(line);
}

void ClaudeCodeBackend::onStdout()
{
    m_stdoutBuffer.append(m_process.readAllStandardOutput());
    qsizetype start = 0;
    for (qsizetype nl = m_stdoutBuffer.indexOf('\n'); nl >= 0; nl = m_stdoutBuffer.indexOf('\n', start)) {
        const QByteArrayView line(m_stdoutBuffer.constData() + start, nl - start);
        if (m_recordOut) {
            m_recordOut->write(line.data(), line.size());
            m_recordOut->write("\n", 1);
        }
        handleLine(line);
        start = nl + 1;
    }
    m_stdoutBuffer.remove(0, start);
}

void ClaudeCodeBackend::onStderr()
{
    const QByteArray data = m_process.readAllStandardError();
    for (const QByteArray &line : data.split('\n')) {
        if (!line.trimmed().isEmpty())
            qCInfo(lcStreamJson) << "claude stderr:" << line;
    }
    m_stderrTail.append(data);
    if (m_stderrTail.size() > kStderrTailBytes)
        m_stderrTail = m_stderrTail.right(kStderrTailBytes);
}

void ClaudeCodeBackend::handleLine(QByteArrayView line)
{
    ParsedLine parsed = m_parser.parseLine(line);

    if (!parsed.cliVersion.isEmpty())
        checkVersion(parsed.cliVersion);

    if (parsed.controlResponse) {
        const ControlResponse &r = *parsed.controlResponse;
        const QString subtype = m_pendingControl.take(r.requestId);
        const QString askedModel = m_pendingModels.take(r.requestId);
        if (r.ok && subtype == QLatin1String("set_model"))
            emit agentEvent(ModelChanged{askedModel});
        if (!r.ok) {
            emit agentEvent(Error{QStringLiteral("%1 failed: %2").arg(subtype.isEmpty() ? r.requestId : subtype, r.error),
                             subtype == QLatin1String("initialize")});
        } else if (subtype == QLatin1String("initialize")) {
            // The starting mode, before any message is sent (system/init only comes with the first turn).
            const QString mode = r.body.value(QLatin1String("current_permission_mode")).toString();
            if (!mode.isEmpty())
                emit agentEvent(PermissionModeChanged{mode});
        } else if (subtype == QLatin1String("set_permission_mode")) {
            // Not every change is followed by a system/status message (e.g. back to "default").
            const QString mode = r.body.value(QLatin1String("mode")).toString();
            if (!mode.isEmpty())
                emit agentEvent(PermissionModeChanged{mode});
        }
    }

    if (!parsed.unsupportedRequestId.isEmpty()) {
        qCWarning(lcStreamJson) << "unsupported control request:" << parsed.unsupportedSubtype;
        writeMessage(QJsonObject{
            {QStringLiteral("type"), QStringLiteral("control_response")},
            {QStringLiteral("response"),
             QJsonObject{{QStringLiteral("subtype"), QStringLiteral("error")},
                         {QStringLiteral("request_id"), parsed.unsupportedRequestId},
                         {QStringLiteral("error"),
                          QStringLiteral("Canalis does not support %1").arg(parsed.unsupportedSubtype)}}},
        });
    }

    if (!parsed.cancelledRequestId.isEmpty()) {
        // The parser also emits PermissionCancelled for the UI.
        m_pendingPermissions.remove(parsed.cancelledRequestId);
        qCInfo(lcStreamJson) << "control request cancelled by CLI:" << parsed.cancelledRequestId;
    }

    for (AgentEvent &ev : parsed.events) {
        if (const auto *p = std::get_if<PermissionRequested>(&ev))
            m_pendingPermissions.insert(p->requestId, *p);
        emit agentEvent(ev);
    }
}

void ClaudeCodeBackend::checkVersion(const QString &version)
{
    if (m_versionChecked)
        return;
    m_versionChecked = true;
    const auto parsed = CliVersion::parse(version);
    if (!parsed) {
        emit agentEvent(Error{QStringLiteral("could not read the claude CLI version ('%1')").arg(version), false});
    } else if (*parsed < kMinimumCliVersion) {
        emit agentEvent(Error{QStringLiteral("claude CLI %1 is older than the minimum supported %2; please update it")
                             .arg(parsed->toString(), kMinimumCliVersion.toString()),
                         false});
    }
}

void ClaudeCodeBackend::onFinished(int exitCode, QProcess::ExitStatus status)
{
    onStdout(); // drain
    if (!m_stdoutBuffer.trimmed().isEmpty())
        handleLine(m_stdoutBuffer); // last line without a newline
    m_stdoutBuffer.clear();
    if (m_recordIn)
        m_recordIn->close();
    if (m_recordOut)
        m_recordOut->close();
    m_pendingControl.clear();
    m_pendingModels.clear();
    m_pendingPermissions.clear();

    const bool crashed = status == QProcess::CrashExit;
    if ((crashed || exitCode != 0) && !m_stopping) {
        QString msg = QStringLiteral("claude exited with %1").arg(crashed ? QStringLiteral("a crash")
                                                                         : QStringLiteral("code %1").arg(exitCode));
        const QString tail = QString::fromUtf8(m_stderrTail).trimmed();
        if (!tail.isEmpty())
            msg += QStringLiteral(": ") + tail;
        emit agentEvent(Error{msg, true});
    }
    emit finished(crashed ? -1 : exitCode);
}

} // namespace canalis::claudecode
