#include "ChatSession.h"

#include "Lore.h"

#include <QDateTime>
#include <QImage>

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
    // A resumed conversation already exists; a new one (or a fork) gets its ID up front if the
    // caller chose one.
    m_resumable = !options.resumeSessionId.isEmpty() && !options.forkSession;
    m_sessionId = !options.sessionId.isEmpty() ? options.sessionId : m_resumable ? options.resumeSessionId : QString();
    m_lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void ChatSession::setLoading(bool loading)
{
    if (loading == m_loading)
        return;
    m_loading = loading;
    emit loadingChanged();
}

void ChatSession::setTitle(const QString &title)
{
    if (title == m_title)
        return;
    m_title = title;
    emit titleChanged();
}

void ChatSession::touch()
{
    m_lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    emit activity();
}

void ChatSession::loadHistory(const Transcript &transcript)
{
    for (const HistoryItem &item : transcript.items) {
        if (const auto *p = std::get_if<HistoryPrompt>(&item)) {
            m_messages.endTurn(QStringLiteral("stopped"));
            m_messages.appendUser(p->text, p->attachments);
            continue;
        }
        if (const auto *m = std::get_if<HistoryMarker>(&item)) {
            m_messages.endTurn(QStringLiteral("stopped"));
            m_messages.addTurnInfo(m->text, m->detail);
            continue;
        }
        std::visit(
            [this](const auto &ev) {
                using T = std::decay_t<decltype(ev)>;
                if constexpr (std::is_same_v<T, TextDelta>) {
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
                } else if constexpr (std::is_same_v<T, Error>) {
                    m_messages.addError(ev.message);
                }
            },
            std::get<AgentEvent>(item));
    }
    // A call with no result was cut off (stopped, or the app closed mid-turn).
    m_messages.endTurn(QStringLiteral("stopped"));
    m_messages.flush();
    if (!transcript.error.isEmpty())
        m_messages.addError(QStringLiteral("Could not read this conversation: ") + transcript.error);
    if (m_model.isEmpty() && !transcript.model.isEmpty())
        m_model = transcript.model;
    if (m_options.cwd.isEmpty() && !transcript.cwd.isEmpty())
        m_options.cwd = transcript.cwd;
    emit infoChanged();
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
    // Once the conversation exists (resumed, or a message was sent), every start picks it up again:
    // after a crash, an idle shutdown by the process pool, or a restart for bypass.
    if (m_resumable && !m_sessionId.isEmpty()) {
        opts.resumeSessionId = m_sessionId;
        opts.sessionId.clear();
        opts.forkSession = false;
    }
    m_shuttingDown = false;
    setConnected(true);
    m_backend->start(opts);
}

void ChatSession::send(const QString &text)
{
    const QString trimmed = text.trimmed();
    if ((trimmed.isEmpty() && m_attachments.isEmpty()) || m_busy)
        return;
    if (!m_connected)
        start();
    if (!m_connected)
        return;
    UserMessage message{trimmed, m_attachments};
    m_messages.appendUser(trimmed, attachmentViews());
    if (!m_attachments.isEmpty()) {
        m_attachments.clear();
        emit attachmentsChanged();
    }
    m_stopRequested = false;
    setBusy(true);
    m_backend->send(message);
    // The backend now has the conversation on disk (or is writing it).
    m_resumable = true;
    touch();
}

QVariantList ChatSession::attachmentViews() const
{
    QVariantList out;
    for (const Attachment &a : m_attachments)
        out << attachments::toVariant(a);
    return out;
}

QString ChatSession::attach(const QUrl &file)
{
    if (!file.isLocalFile() && !file.scheme().isEmpty())
        return QStringLiteral("Only files on this computer can be attached.");
    return attachPath(file.isLocalFile() ? file.toLocalFile() : file.toString());
}

QString ChatSession::attachPath(const QString &path)
{
    if (m_attachments.size() >= attachments::kMaxCount)
        return QStringLiteral("At most %1 attachments per message.").arg(attachments::kMaxCount);
    QString error;
    auto a = attachments::fromFile(path, &error);
    if (!a)
        return error;
    m_attachments << std::move(*a);
    emit attachmentsChanged();
    return {};
}

QString ChatSession::attachImage(const QImage &image, const QString &name)
{
    if (m_attachments.size() >= attachments::kMaxCount)
        return QStringLiteral("At most %1 attachments per message.").arg(attachments::kMaxCount);
    QString error;
    auto a = attachments::fromImage(image, name, &error);
    if (!a)
        return error;
    m_attachments << std::move(*a);
    emit attachmentsChanged();
    return {};
}

void ChatSession::removeAttachment(int index)
{
    if (index < 0 || index >= m_attachments.size())
        return;
    m_attachments.removeAt(index);
    emit attachmentsChanged();
}

void ChatSession::clearAttachments()
{
    if (m_attachments.isEmpty())
        return;
    m_attachments.clear();
    emit attachmentsChanged();
}

QString ChatSession::resolveModel(const QString &model) const
{
    for (const ModelInfo &m : m_caps.models) {
        if (m.value == model && !m.resolvedModel.isEmpty())
            return m.resolvedModel;
    }
    return model;
}

QString ChatSession::modelName() const
{
    const QString id = resolveModel(m_model);
    if (id.isEmpty())
        return {};
    QString backendName;
    for (const ModelInfo &m : m_caps.models) {
        if (m.resolvedModel == id || m.value == id) {
            backendName = m.displayName;
            if (m.value != QLatin1String("default"))
                break;
        }
    }
    return Lore::instance().display(id, backendName);
}

QVariantList ChatSession::models() const
{
    QVariantList out;
    for (const ModelInfo &m : m_caps.models) {
        const QString id = m.resolvedModel.isEmpty() ? m.value : m.resolvedModel;
        QString name = Lore::instance().display(id, m.displayName);
        if (m.value == QLatin1String("default"))
            name = QStringLiteral("Default (%1)").arg(name);
        out << QVariantMap{{QStringLiteral("value"), m.value},
                           {QStringLiteral("resolved"), id},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("backendName"), m.displayName},
                           {QStringLiteral("description"), m.description},
                           {QStringLiteral("efforts"), m.effortLevels},
                           {QStringLiteral("secondary"), m.secondary}};
    }
    return out;
}

QVariantList ChatSession::commands() const
{
    QVariantList out;
    for (const SlashCommand &c : m_caps.commands) {
        out << QVariantMap{{QStringLiteral("name"), c.name},
                           {QStringLiteral("description"), c.description},
                           {QStringLiteral("hint"), c.argumentHint}};
    }
    return out;
}

void ChatSession::setCapabilities(const BackendCapabilities &caps, bool own)
{
    if (!own && m_ownCaps)
        return;
    m_caps = caps;
    m_ownCaps = m_ownCaps || own;
    emit capabilitiesChanged();
    emit infoChanged(); // modelName
}

void ChatSession::setModel(const QString &model)
{
    if (model == m_options.model)
        return;
    if (m_connected && !m_restarting) {
        m_backend->setModel(model); // confirmed by ModelChanged
        return;
    }
    m_options.model = model;
    m_model = resolveModel(model);
    emit infoChanged();
    emit choiceChanged();
    touch();
}

void ChatSession::setEffort(const QString &effort)
{
    if (effort == m_options.effort || m_restarting)
        return;
    if (m_connected && m_busy) {
        m_messages.addError(QStringLiteral("Stop the running turn before changing the effort."));
        return;
    }
    m_options.effort = effort;
    emit infoChanged();
    emit choiceChanged();
    touch();
    // The CLI takes the effort only at launch: restart, resuming the conversation.
    if (m_connected)
        restartBackend();
}

void ChatSession::restartBackend()
{
    m_restarting = true;
    emit connectedChanged(); // `restarting`
    m_shuttingDown = true;
    m_backend->stop();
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
    if (m_broker.respond(requestId, reply)) {
        m_messages.setPermissionState(requestId, state);
        touch();
    }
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
        restartBackend();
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
                if (!ev.sessionId.isEmpty())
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
                else
                    emit permissionAsked(ev.toolName, MessageModel::summarizeToolInput(ev.toolName, ev.input));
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
                m_resumable = true;
                setBusy(false);
                touch();
                emit turnEnded(ev.resultText, stopped, ev.isError && !stopped);
                emit turnFinished();
            } else if constexpr (std::is_same_v<T, BackendCapabilities>) {
                setCapabilities(ev, true);
                emit capabilitiesReceived(ev);
            } else if constexpr (std::is_same_v<T, ModelChanged>) {
                m_options.model = ev.model; // a restart keeps it
                m_model = resolveModel(ev.model);
                emit infoChanged();
                emit choiceChanged();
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
