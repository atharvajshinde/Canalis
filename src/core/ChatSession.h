// One chat: owns a backend and the message model, and turns backend events into rows.
// This is what QML talks to. It never sees backend JSON, only AgentEvents.
#pragma once

#include "History.h"
#include "IAgentBackend.h"
#include "MessageModel.h"
#include "PermissionBroker.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>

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
    // A past conversation is being read from disk.
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // Sidebar title (set by the SessionManager).
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    // Unsent composer text, kept per chat while switching.
    Q_PROPERTY(QString draft READ draft WRITE setDraft NOTIFY draftChanged)
    // Files and pictures waiting to go with the next message: [{name, kind, size, thumbnail}].
    Q_PROPERTY(QVariantList attachments READ attachmentViews NOTIFY attachmentsChanged)
    // What to show for the model: its lore name, else the backend's name, else the ID.
    Q_PROPERTY(QString modelName READ modelName NOTIFY infoChanged)
    // The model asked for (alias or ID); empty: the backend default.
    Q_PROPERTY(QString modelChoice READ modelChoice NOTIFY infoChanged)
    // Reasoning effort ("low" ... "max"); empty: the backend default.
    Q_PROPERTY(QString effort READ effort NOTIFY infoChanged)
    // Models the backend offers: [{value, resolved, name, backendName, description, efforts, secondary}].
    Q_PROPERTY(QVariantList models READ models NOTIFY capabilitiesChanged)
    // Slash commands: [{name, description, hint}].
    Q_PROPERTY(QVariantList commands READ commands NOTIFY capabilitiesChanged)
public:
    // Takes ownership of `backend`.
    ChatSession(IAgentBackend *backend, const StartOptions &options, QObject *parent = nullptr);
    ~ChatSession() override;

    QObject *messages() { return &m_messages; }
    MessageModel &messageModel() { return m_messages; }
    const MessageModel &messageModel() const { return m_messages; }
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
    bool loading() const { return m_loading; }
    void setLoading(bool loading);
    QString title() const { return m_title; }
    void setTitle(const QString &title);
    QString draft() const { return m_draft; }
    void setDraft(const QString &draft)
    {
        if (draft == m_draft)
            return;
        m_draft = draft;
        emit draftChanged();
    }
    QVariantList attachmentViews() const;
    const QList<Attachment> &pendingAttachments() const { return m_attachments; }
    QString modelName() const;
    QString modelChoice() const { return m_options.model; }
    QString effort() const { return m_options.effort; }
    QVariantList models() const;
    QVariantList commands() const;
    // What the backend offers. `own`: from this chat's backend; otherwise a fallback (from
    // another chat or the cache) that this chat's own list replaces once it has one.
    void setCapabilities(const BackendCapabilities &caps, bool own);
    const BackendCapabilities &capabilities() const { return m_caps; }
    bool hasOwnCapabilities() const { return m_ownCaps; }
    // Wall-clock ms of the last thing the user or agent did here (for the process pool).
    qint64 lastActivityMs() const { return m_lastActivityMs; }
    void touch();
    // The conversation exists in the backend's history, so a (re)start resumes it.
    bool resumable() const { return m_resumable; }
    const StartOptions &options() const { return m_options; }

    // Show a past conversation (before any new turn). Leaves the backend alone: the next send()
    // starts it, resuming this conversation.
    void loadHistory(const Transcript &transcript);
    PermissionBroker &broker() { return m_broker; }

    Q_INVOKABLE void start();
    // Send a user message with the pending attachments. Ignored if there is neither text nor an
    // attachment, or a turn is running.
    Q_INVOKABLE void send(const QString &text);
    // Add a file (a local file URL or path) to the next message. Returns an error sentence, or
    // empty on success.
    Q_INVOKABLE QString attach(const QUrl &file);
    QString attachPath(const QString &path);
    // Add a picture (pasted). Returns an error sentence, or empty on success.
    QString attachImage(const QImage &image, const QString &name);
    Q_INVOKABLE void removeAttachment(int index);
    Q_INVOKABLE void clearAttachments();
    // Switch the model (an alias like "opus" or a full ID; empty: the default). Takes effect for
    // the next turn.
    Q_INVOKABLE void setModel(const QString &model);
    // Switch the reasoning effort ("" for the default). A running agent process restarts,
    // resuming the conversation; refused with an error row while a turn runs.
    Q_INVOKABLE void setEffort(const QString &effort);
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
    void loadingChanged();
    void titleChanged();
    void draftChanged();
    void attachmentsChanged();
    // The user picked another model or effort (for the defaults of new chats).
    void choiceChanged();
    void capabilitiesChanged();
    // This chat's backend reported what it offers.
    void capabilitiesReceived(const canalis::BackendCapabilities &caps);
    // A turn ended: its final text, whether the user stopped it, whether it failed.
    void turnEnded(const QString &resultText, bool stopped, bool isError);
    // The agent asks to use a tool (not answered by a rule): for desktop notifications.
    void permissionAsked(const QString &toolName, const QString &summary);
    // Something happened (sent, answered, finished): the pool's idea of "recently used".
    void activity();

private:
    void onEvent(const AgentEvent &event);
    void onBackendFinished(int exitCode);
    void setBusy(bool busy);
    void setConnected(bool connected);
    void answer(const QString &requestId, const PermissionReply &reply, const QString &state);
    void applyMode(const QString &mode);
    void restartBackend();
    // The real model ID behind an alias, from the capabilities; else `model` itself.
    QString resolveModel(const QString &model) const;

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
    bool m_loading = false;
    bool m_resumable = false;
    QString m_title;
    QString m_draft;
    QList<Attachment> m_attachments;
    BackendCapabilities m_caps;
    bool m_ownCaps = false;
    qint64 m_lastActivityMs = 0;
};

} // namespace canalis
