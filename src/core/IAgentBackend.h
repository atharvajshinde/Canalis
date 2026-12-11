// The one interface between Canalis core/UI and an agent backend (Claude Code, OpenCode, ACP...).
#pragma once

#include "AgentEvent.h"
#include "Attachment.h"

#include <QObject>
#include <QString>
#include <QVariantMap>

namespace canalis {

struct StartOptions {
    QString cwd = {};
    QString resumeSessionId = {}; // empty: new session
    QString model = {};           // empty: backend default
    QString permissionMode = {};  // empty: backend default
    // Allow switching to "bypassPermissions" later. Only set once the user has confirmed it.
    bool allowBypass = false;
    // The ID for a new session (or for the copy, when forking). Empty: the backend picks one.
    QString sessionId = {};
    // With resumeSessionId: continue in a new session with a copy of the history.
    bool forkSession = false;
    // Reasoning effort ("low" ... "max"). Empty: the backend default.
    QString effort = {};
};

class IAgentBackend : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~IAgentBackend() override = default;

    virtual void start(const StartOptions &options) = 0;
    // Send one user message: text and any attachments.
    virtual void send(const UserMessage &message) = 0;
    // Ask the backend to stop the current turn. It still ends with TurnFinished.
    virtual void interrupt() = 0;
    // Answer a PermissionRequested.
    virtual void respondPermission(const QString &requestId, const PermissionReply &reply) = 0;
    // Switch the model mid-session (an alias or ID; empty: the default). Answered with ModelChanged,
    // or a non-fatal Error.
    virtual void setModel(const QString &model) = 0;
    // Answered with PermissionModeChanged, or a non-fatal Error if the backend refuses.
    virtual void setPermissionMode(const QString &mode) = 0;
    // Close the session gracefully. `finished()` follows.
    virtual void stop() = 0;

signals:
    void agentEvent(const canalis::AgentEvent &event);
    // The backend process ended. `exitCode` -1 if it crashed.
    void finished(int exitCode);
};

} // namespace canalis
