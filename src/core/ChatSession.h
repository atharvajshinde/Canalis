// One chat: owns a backend and the message model, and turns backend events into rows.
// This is what QML talks to. It never sees backend JSON, only AgentEvents.
#pragma once

#include "IAgentBackend.h"
#include "MessageModel.h"
#include "PermissionBroker.h"

#include <QObject>

namespace canalis {

class ChatSession final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *messages READ messages CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool stopping READ stopping NOTIFY busyChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(QString model READ model NOTIFY infoChanged)
    Q_PROPERTY(QString sessionId READ sessionId NOTIFY infoChanged)
    Q_PROPERTY(QString cwd READ cwd NOTIFY infoChanged)
    Q_PROPERTY(QString backendVersion READ backendVersion NOTIFY infoChanged)
    Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY darkChanged)
    // "default", "acceptEdits", "plan", "auto", "dontAsk", "bypassPermissions". Changes when the
    // backend confirms, so a refused change leaves it as it was.
    Q_PROPERTY(QString permissionMode READ permissionMode NOTIFY permissionModeChanged)
    Q_PROPERTY(int pendingPermissions READ pendingPermissions NOTIFY pendingPermissionsChanged)
    // A mode change that needs a restart (turning on bypass) is under way.
    Q_PROPERTY(bool restarting READ restarting NOTIFY connectedChanged)
public:
    // Takes ownership of `backend`.
    ChatSession(IAgentBackend *backend, const StartOptions &options, QObject *parent = nullptr);
    ~ChatSession() override;

    QObject *messages() { return &m_messages; }
    MessageModel &messageModel() { return m_messages; }
    bool busy() const { return m_busy; }
    bool stopping() const { return m_stopRequested && m_busy; }
    bool connected() const { return m_connected; }
    QString model() const { return m_model; }
    QString sessionId() const { return m_sessionId; }
    QString cwd() const { return m_options.cwd; }
    QString backendVersion() const { return m_backendVersion; }
    bool dark() const { return m_dark; }
    void setDark(bool dark);
    QString permissionMode() const { return m_permissionMode; }
    int pendingPermissions() const { return m_broker.pendingCount(); }
    bool restarting() const { return m_restarting; }
    PermissionBroker &broker() { return m_broker; }

    Q_INVOKABLE void start();
    // Send a user message. Ignored if empty or a turn is running.
    Q_INVOKABLE void send(const QString &text);
    // Stop the running turn.
    Q_INVOKABLE void stop();
    // Answer a permission request: allow once, or deny with the default message.
    Q_INVOKABLE void respondPermission(const QString &requestId, bool allow);
    // Allow, and stop asking (the backend's rule, or a per-session rule for this tool).
    Q_INVOKABLE void allowAlways(const QString &requestId);
    // Deny, telling the model why. Empty reason: a default message.
    Q_INVOKABLE void deny(const QString &requestId, const QString &reason);
    // Switch the permission mode. Turning on bypass for the first time restarts the backend
    // (resuming the conversation) when idle; while a turn runs it is refused with an error row.
    Q_INVOKABLE void setPermissionMode(const QString &mode);
    // Close the backend (app quit).
    Q_INVOKABLE void shutdown();

    // "1.5 s · 210 out · 13.9k cached · $0.0025"
    static QString formatTurnInfo(const TurnFinished &tf);
    static QString formatTokens(qint64 tokens);

signals:
    void busyChanged();
    void connectedChanged();
    void infoChanged();
    void darkChanged();
    void turnFinished();
    void permissionModeChanged();
    void pendingPermissionsChanged();

private:
    void onEvent(const AgentEvent &event);
    void onBackendFinished(int exitCode);
    void setBusy(bool busy);
    void setConnected(bool connected);
    void answer(const QString &requestId, const PermissionReply &reply, const QString &state);
    void applyMode(const QString &mode);

    IAgentBackend *m_backend;
    StartOptions m_options;
    MessageModel m_messages;
    PermissionBroker m_broker;
    QString m_permissionMode = QStringLiteral("default");
    QString m_model;
    QString m_sessionId;
    QString m_backendVersion;
    bool m_busy = false;
    bool m_connected = false;
    bool m_stopRequested = false;
    bool m_shuttingDown = false;
    bool m_dark = false;
    bool m_restarting = false;
};

} // namespace canalis
