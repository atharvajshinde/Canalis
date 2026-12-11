// Keeps track of the permission requests a session is waiting on and answers them.
//
// - "Always allow" uses the backend's own rule suggestions when there are any (the CLI then
//   stores and applies them). When there are none, the broker keeps a rule for the rest of this
//   session: later requests for that tool are allowed without asking. Shell tools never get such
//   a blanket rule; for them only the backend's (command-specific) suggestions count.
// - Requests the backend withdraws, or that a turn end leaves behind, are dropped unanswered.
#pragma once

#include "IAgentBackend.h"

#include <QHash>
#include <QObject>
#include <QSet>

namespace canalis {

class PermissionBroker final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingCountChanged)
public:
    explicit PermissionBroker(IAgentBackend *backend, QObject *parent = nullptr);

    // A new request. Returns true if a session rule allowed it right away (the backend has been
    // answered); false if it is now pending and needs the user.
    bool offer(const PermissionRequested &request);

    // Answer a pending request. Returns false if it is not pending (already answered, cancelled).
    bool respond(const QString &requestId, const PermissionReply &reply);

    // The backend withdrew the request. Returns false if it was not pending.
    bool cancel(const QString &requestId);

    // Forget every pending request (turn ended, process gone). Returns their IDs.
    QStringList dropAll();

    bool isPending(const QString &requestId) const { return m_pending.contains(requestId); }
    int pendingCount() const { return static_cast<int>(m_pending.size()); }
    // Tools allowed for the rest of the session by an app-side rule.
    QStringList sessionRules() const;

    // The words for an "Always allow" button, or empty when there should be none.
    static QString alwaysAllowLabel(const PermissionRequested &request);

signals:
    void pendingCountChanged();
    // A request is now waiting for the user.
    void requestPending(const QString &requestId);

private:
    static bool blanketRuleAllowed(const QString &toolName);

    IAgentBackend *m_backend;
    QHash<QString, PermissionRequested> m_pending;
    QSet<QString> m_sessionTools;
};

} // namespace canalis
