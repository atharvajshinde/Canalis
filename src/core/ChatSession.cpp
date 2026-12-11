#include "ChatSession.h"


namespace canalis {

ChatSession::ChatSession(IAgentBackend *backend, const StartOptions &options, QObject *parent)
    : QObject(parent), m_backend(backend), m_options(options), m_broker(backend)
{
    m_backend->setParent(this);
    connect(&m_broker, &PermissionBroker::pendingCountChanged, this, &ChatSession::pendingPermissionsChanged);
    if (!options.permissionMode.isEmpty())
        m_permissionMode = options.permissionMode;
    // Asked for bypass at launch (e.g. --permission-mode on the command line): that is the consent.
    if (options.permissionMode == QLatin1String("bypassPermissions"))
        m_options.allowBypass = true;
    connect(m_backend, &IAgentBackend::agentEvent, this, &ChatSession::onEvent);
    connect(m_backend, &IAgentBackend::finished, this, &ChatSession::onBackendFinished);
    m_model = options.model;
}

ChatSession::~ChatSession() = default;

void ChatSession::setDark(bool dark)
{
    if (dark == m_dark)
        return;
    m_dark = dark;
    m_messages.setDark(dark);
    emit darkChanged();
}

void ChatSession::start()
{
    if (m_connected)
        return;
    StartOptions opts = m_options;
    // After a crash or exit, pick the same conversation up again.
    if (!m_sessionId.isEmpty())
        opts.resumeSessionId = m_sessionId;
    m_shuttingDown = false;
    setConnected(true);
    m_backend->start(opts);
}

void ChatSession::send(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || m_busy)
        return;
    if (!m_connected)
        start();
    if (!m_connected)
        return;
    m_messages.appendUser(trimmed);
    m_stopRequested = false;
    setBusy(true);
    m_backend->send(trimmed);
}

void ChatSession::stop()
{
    if (!m_busy || m_stopRequested)
        return;
    m_stopRequested = true;
    emit busyChanged(); // `stopping` changed
    m_backend->interrupt();
}

void ChatSession::respondPermission(const QString &requestId, bool allow)
{
    if (allow)
        answer(requestId, PermissionReply::allowOnce(), QStringLiteral("allowed"));
    else
        answer(requestId, PermissionReply::deny(), QStringLiteral("denied"));
}

void ChatSession::allowAlways(const QString &requestId)
{
    answer(requestId, PermissionReply::allowAlways(), QStringLiteral("allowed"));
}

void ChatSession::deny(const QString &requestId, const QString &reason)
{
    answer(requestId, PermissionReply::deny(reason), QStringLiteral("denied"));
}

void ChatSession::answer(const QString &requestId, const PermissionReply &reply, const QString &state)
{
    // Ignore double clicks and answers to requests that were cancelled meanwhile.
    if (m_broker.respond(requestId, reply))
        m_messages.setPermissionState(requestId, state);
}

void ChatSession::setPermissionMode(const QString &mode)
{
    if (mode.isEmpty() || mode == m_permissionMode || m_restarting)
        return;
    if (mode == QLatin1String("bypassPermissions") && !m_options.allowBypass) {
        // The CLI only accepts bypass if it was launched allowing it: restart, resuming the chat.
        if (m_busy) {
            m_messages.addError(QStringLiteral("Stop the running turn before turning on bypass mode."));
            return;
        }
        m_options.allowBypass = true;
        m_options.permissionMode = mode;
        if (!m_connected) {
            applyMode(mode);
            return;
        }
        m_restarting = true;
        emit connectedChanged(); // `restarting`
        m_shuttingDown = true;
        m_backend->stop();
        return;
    }
    if (m_connected) {
        m_backend->setPermissionMode(mode); // confirmed by PermissionModeChanged
    } else {
        m_options.permissionMode = mode; // used by the next start
        applyMode(mode);
    }
}

void ChatSession::applyMode(const QString &mode)
{
    m_options.permissionMode = mode; // a restart after a crash keeps it
    if (mode == m_permissionMode)
        return;
    m_permissionMode = mode;
    emit permissionModeChanged();
}

void ChatSession::shutdown()
{
    if (!m_connected)
        return;
    m_shuttingDown = true;
    m_backend->stop();
}

void ChatSession::onEvent(const AgentEvent &event)
{
    std::visit(
        [this](const auto &ev) {
            using T = std::decay_t<decltype(ev)>;
            if constexpr (std::is_same_v<T, SessionStarted>) {
                m_sessionId = ev.sessionId;
                if (!ev.model.isEmpty())
                    m_model = ev.model;
                if (!ev.cwd.isEmpty())
                    m_options.cwd = ev.cwd;
                m_backendVersion = ev.backendVersion;
                emit infoChanged();
                if (!ev.permissionMode.isEmpty() && !m_restarting)
                    applyMode(ev.permissionMode);
            } else if constexpr (std::is_same_v<T, TextDelta>) {
                if (ev.parentToolUseId.isEmpty())
                    m_messages.appendAssistantText(ev.text);
                else
                    m_messages.appendSubagentText(ev.parentToolUseId, ev.text);
            } else if constexpr (std::is_same_v<T, ThinkingDelta>) {
                if (ev.parentToolUseId.isEmpty())
                    m_messages.appendThinking(ev.text);
            } else if constexpr (std::is_same_v<T, ToolUseStarted>) {
                m_messages.addTool(ev);
            } else if constexpr (std::is_same_v<T, ToolResult>) {
                m_messages.finishTool(ev);
            } else if constexpr (std::is_same_v<T, PermissionRequested>) {
                m_messages.addPermission(ev, PermissionBroker::alwaysAllowLabel(ev));
                if (m_broker.offer(ev))
                    m_messages.setPermissionState(ev.requestId, QStringLiteral("auto"));
            } else if constexpr (std::is_same_v<T, PermissionCancelled>) {
                if (m_broker.cancel(ev.requestId))
                    m_messages.setPermissionState(ev.requestId, QStringLiteral("cancelled"));
            } else if constexpr (std::is_same_v<T, PermissionModeChanged>) {
                // While restarting for bypass, late events from the old process must not undo the
                // mode the new one is about to start with.
                if (!m_restarting)
                    applyMode(ev.mode);
            } else if constexpr (std::is_same_v<T, TurnFinished>) {
                m_broker.dropAll();
                const bool stopped = m_stopRequested;
                m_messages.endTurn(stopped ? QStringLiteral("stopped") : QStringLiteral("done"));
                if (ev.isError && !stopped) {
                    m_messages.addError(ev.resultText.isEmpty()
                                            ? QStringLiteral("The turn ended with an error (%1).").arg(ev.subtype)
                                            : ev.resultText);
                }
                const QString info = formatTurnInfo(ev);
                m_messages.addTurnInfo(stopped ? QStringLiteral("Stopped") : QString(), info);
                if (!ev.sessionId.isEmpty() && ev.sessionId != m_sessionId) {
                    m_sessionId = ev.sessionId;
                    emit infoChanged();
                }
                m_stopRequested = false;
                setBusy(false);
                emit turnFinished();
            } else if constexpr (std::is_same_v<T, Error>) {
                m_messages.addError(ev.message);
                if (ev.fatal) {
                    m_messages.endTurn();
                    setBusy(false);
                }
            }
        },
        event);
}

void ChatSession::onBackendFinished(int exitCode)
{
    m_broker.dropAll();
    if (m_restarting) {
        // Stopped to turn on bypass: come straight back, resuming the conversation.
        m_restarting = false;
        m_shuttingDown = false;
        setConnected(false);
        start();
        return;
    }
    const bool expected = m_shuttingDown;
    const bool wasBusy = m_busy;
    setConnected(false);
    m_messages.endTurn();
    if (!expected && (wasBusy || exitCode != 0)) {
        m_messages.addError(exitCode < 0 ? QStringLiteral("The agent process crashed. Send a message to reconnect.")
                                         : QStringLiteral("The agent process exited (code %1). Send a message to "
                                                          "reconnect.")
                                               .arg(exitCode));
    }
    m_stopRequested = false;
    setBusy(false);
}

void ChatSession::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void ChatSession::setConnected(bool connected)
{
    if (connected == m_connected)
        return;
    m_connected = connected;
    emit connectedChanged();
}

QString ChatSession::formatTokens(qint64 tokens)
{
    if (tokens < 1000)
        return QString::number(tokens);
    if (tokens < 1000000)
        return QString::number(static_cast<double>(tokens) / 1000.0, 'f', tokens < 10000 ? 1 : 0) + u'k';
    return QString::number(static_cast<double>(tokens) / 1000000.0, 'f', 1) + u'M';
}

QString ChatSession::formatTurnInfo(const TurnFinished &tf)
{
    QStringList parts;
    if (tf.durationMs > 0)
        parts << QString::number(static_cast<double>(tf.durationMs) / 1000.0, 'f', 1) + QStringLiteral(" s");
    parts << formatTokens(tf.usage.outputTokens) + QStringLiteral(" out");
    const qint64 in = tf.usage.inputTokens + tf.usage.cacheCreationTokens;
    if (in > 0)
        parts << formatTokens(in) + QStringLiteral(" in");
    if (tf.usage.cacheReadTokens > 0)
        parts << formatTokens(tf.usage.cacheReadTokens) + QStringLiteral(" cached");
    if (tf.costUsd > 0)
        parts << u'$' + QString::number(tf.costUsd, 'f', tf.costUsd < 0.01 ? 4 : 2);
    return parts.join(QStringLiteral(" · "));
}

} // namespace canalis
