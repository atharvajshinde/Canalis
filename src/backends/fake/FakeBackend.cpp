#include "FakeBackend.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

namespace canalis::fake {

namespace {
constexpr int kDefaultLineDelayMs = 30;

QString lineType(const QByteArray &line)
{
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    return doc.isObject() ? doc.object().value(QStringLiteral("type")).toString() : QString();
}

bool isResultLine(const QByteArray &line)
{
    return lineType(line) == QLatin1String("result");
}

bool isCancelLine(const QByteArray &line)
{
    return lineType(line) == QLatin1String("control_cancel_request");
}
} // namespace

bool FakeBackend::modeAllows(const QString &toolName) const
{
    if (m_mode == QLatin1String("bypassPermissions"))
        return true;
    static const QStringList editTools{QStringLiteral("Edit"), QStringLiteral("MultiEdit"), QStringLiteral("Write"),
                                       QStringLiteral("NotebookEdit")};
    return m_mode == QLatin1String("acceptEdits") && editTools.contains(toolName);
}

FakeBackend::FakeBackend(const QStringList &fixtureFiles, QObject *parent)
    : IAgentBackend(parent), m_files(fixtureFiles)
{
    m_timer.setInterval(kDefaultLineDelayMs);
    connect(&m_timer, &QTimer::timeout, this, &FakeBackend::step);
}

bool FakeBackend::load(QString *error)
{
    m_turns.clear();
    m_capabilities.reset();
    for (const QString &path : std::as_const(m_files)) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot read fixture %1: %2").arg(path, file.errorString());
            return false;
        }
        QList<QByteArray> turn;
        while (!file.atEnd()) {
            QByteArray line = file.readLine().trimmed();
            if (line.isEmpty())
                continue;
            if (!m_capabilities && lineType(line) == QLatin1String("control_response")) {
                const QJsonObject body = QJsonDocument::fromJson(line)
                                             .object()
                                             .value(QLatin1String("response"))
                                             .toObject()
                                             .value(QLatin1String("response"))
                                             .toObject();
                m_capabilities = claudecode::StreamJsonParser::parseCapabilities(body);
            }
            const bool last = isResultLine(line);
            turn.append(std::move(line));
            if (last) {
                m_turns.append(std::move(turn));
                turn.clear();
            }
        }
        // A recording cut off before its result still makes a (partial) turn.
        if (!turn.isEmpty())
            m_turns.append(std::move(turn));
    }
    if (m_turns.isEmpty()) {
        *error = QStringLiteral("no turns in fixtures: ") + m_files.join(QStringLiteral(", "));
        return false;
    }
    return true;
}

void FakeBackend::emitLater(const AgentEvent &event)
{
    QMetaObject::invokeMethod(this, [this, event] { emit agentEvent(event); }, Qt::QueuedConnection);
}

void FakeBackend::start(const StartOptions &options)
{
    m_lastOptions = options;
    m_allowBypass = options.allowBypass;
    // Like the CLI: a chosen ID, else the resumed one, else a new one for a fork.
    if (!options.sessionId.isEmpty())
        m_sessionId = options.sessionId;
    else if (!options.resumeSessionId.isEmpty() && !options.forkSession)
        m_sessionId = options.resumeSessionId;
    else if (options.forkSession)
        m_sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    else
        m_sessionId.clear();
    m_mode = options.permissionMode.isEmpty() ? QStringLiteral("default") : options.permissionMode;
    QString error;
    if (!load(&error)) {
        emitLater(Error{error, true});
        QMetaObject::invokeMethod(this, [this] { emit finished(-1); }, Qt::QueuedConnection);
        return;
    }
    m_running = true;
    m_nextTurn = 0;
    m_current.clear();
    m_queuedSends = 0;
    // The real backend reports the starting mode (and what it offers) from the initialize response.
    emitLater(PermissionModeChanged{m_mode});
    if (m_capabilities)
        emitLater(*m_capabilities);
}

void FakeBackend::send(const UserMessage &message)
{
    m_lastMessage = message;
    ++m_sentCount;
    if (!m_running) {
        emitLater(Error{QStringLiteral("no running session"), false});
        return;
    }
    if (!m_current.isEmpty()) {
        // The real CLI queues messages sent during a turn; so do we.
        ++m_queuedSends;
        return;
    }
    beginTurn();
}

void FakeBackend::beginTurn()
{
    m_current = m_turns.at(m_nextTurn % m_turns.size());
    ++m_nextTurn;
    m_pos = 0;
    m_interrupted = false;
    m_waitingPermission.clear();
    m_timer.start();
}

void FakeBackend::step()
{
    if (m_current.isEmpty() || !m_waitingPermission.isEmpty()) {
        m_timer.stop();
        return;
    }
    // After an interrupt only the CLI's wind-down lines still matter: withdrawn prompts and the result.
    while (m_interrupted && m_pos < m_current.size() - 1 && !isResultLine(m_current.at(m_pos))
           && !isCancelLine(m_current.at(m_pos)))
        ++m_pos;
    const QByteArray line = m_current.at(m_pos++);
    claudecode::ParsedLine parsed = m_parser.parseLine(line);
    const bool turnDone = m_pos >= m_current.size();
    if (turnDone) {
        m_current.clear();
        m_timer.stop();
    }

    for (AgentEvent &ev : parsed.events) {
        if (std::holds_alternative<BackendCapabilities>(ev))
            continue; // already reported at start
        if (auto *ss = std::get_if<SessionStarted>(&ev)) {
            ss->permissionMode = m_mode;
            if (!m_sessionId.isEmpty())
                ss->sessionId = m_sessionId;
            if (!m_lastOptions.cwd.isEmpty()) // the CLI reports the folder it was started in
                ss->cwd = m_lastOptions.cwd;
        }
        if (auto *tf = std::get_if<TurnFinished>(&ev); tf && !m_sessionId.isEmpty())
            tf->sessionId = m_sessionId;
        // Like the CLI, don't ask in modes that would allow the call anyway.
        if (const auto *p = std::get_if<PermissionRequested>(&ev); p && modeAllows(p->toolName))
            continue;
        if (auto *tf = std::get_if<TurnFinished>(&ev); tf && m_interrupted && !tf->isError) {
            tf->subtype = QStringLiteral("error_during_execution");
            tf->resultText.clear();
        }
        if (const auto *p = std::get_if<PermissionRequested>(&ev); p && !turnDone) {
            m_waitingPermission = p->requestId;
            m_timer.stop();
        }
        emit agentEvent(ev);
    }

    if (turnDone && m_queuedSends > 0 && m_running) {
        --m_queuedSends;
        beginTurn();
    }
}

void FakeBackend::interrupt()
{
    if (m_current.isEmpty())
        return;
    m_interrupted = true;
    m_waitingPermission.clear();
    m_timer.start(); // step() skips ahead to the result

}

void FakeBackend::respondPermission(const QString &requestId, const PermissionReply &reply)
{
    if (requestId != m_waitingPermission)
        return;
    m_replies.append(reply);
    m_waitingPermission.clear();
    m_timer.start();
}

void FakeBackend::setModel(const QString &model)
{
    m_lastSetModel = model;
    if (!m_running) {
        emitLater(Error{QStringLiteral("no running session"), false});
        return;
    }
    emitLater(ModelChanged{model});
}

void FakeBackend::setPermissionMode(const QString &mode)
{
    // Same rules as the real CLI: bypass needs the launch flag.
    if (mode == QLatin1String("bypassPermissions") && !m_allowBypass) {
        emitLater(Error{QStringLiteral("set_permission_mode failed: Cannot set permission mode to bypassPermissions "
                                       "because the session was not launched with --dangerously-skip-permissions"),
                        false});
        return;
    }
    m_mode = mode;
    emitLater(PermissionModeChanged{mode});
}

void FakeBackend::stop()
{
    if (!m_running)
        return;
    m_running = false;
    m_timer.stop();
    m_current.clear();
    QMetaObject::invokeMethod(this, [this] { emit finished(0); }, Qt::QueuedConnection);
}

} // namespace canalis::fake
