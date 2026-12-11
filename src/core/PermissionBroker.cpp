#include "PermissionBroker.h"

#include "ToolPresentation.h"

#include <algorithm>

namespace canalis {

PermissionBroker::PermissionBroker(IAgentBackend *backend, QObject *parent) : QObject(parent), m_backend(backend) {}

bool PermissionBroker::blanketRuleAllowed(const QString &toolName)
{
    // A rule for all of Bash would allow any command. Questions and plan approval are not
    // permissions in the usual sense, so they are always asked.
    const QString kind = tools::cardKind(toolName);
    return kind != QLatin1String("bash") && kind != QLatin1String("question") && kind != QLatin1String("plan");
}

QString PermissionBroker::alwaysAllowLabel(const PermissionRequested &request)
{
    if (!request.alwaysAllowLabel.isEmpty())
        return request.alwaysAllowLabel;
    if (blanketRuleAllowed(request.toolName))
        return QStringLiteral("Allow %1 for the rest of this session").arg(request.toolName);
    return {};
}

bool PermissionBroker::offer(const PermissionRequested &request)
{
    if (m_sessionTools.contains(request.toolName)) {
        m_backend->respondPermission(request.requestId, PermissionReply::allowOnce());
        return true;
    }
    m_pending.insert(request.requestId, request);
    emit pendingCountChanged();
    emit requestPending(request.requestId);
    return false;
}

bool PermissionBroker::respond(const QString &requestId, const PermissionReply &reply)
{
    const auto it = m_pending.constFind(requestId);
    if (it == m_pending.cend())
        return false;
    const PermissionRequested request = *it;
    m_pending.erase(it);

    PermissionReply out = reply;
    if (reply.allow && reply.always && request.suggestions.isEmpty()) {
        // No backend rule to apply: remember it here instead.
        out.always = false;
        if (blanketRuleAllowed(request.toolName))
            m_sessionTools.insert(request.toolName);
    }
    m_backend->respondPermission(requestId, out);
    emit pendingCountChanged();
    return true;
}

bool PermissionBroker::cancel(const QString &requestId)
{
    if (!m_pending.remove(requestId))
        return false;
    emit pendingCountChanged();
    return true;
}

QStringList PermissionBroker::dropAll()
{
    QStringList ids = m_pending.keys();
    if (ids.isEmpty())
        return ids;
    m_pending.clear();
    emit pendingCountChanged();
    return ids;
}

QStringList PermissionBroker::sessionRules() const
{
    QStringList tools(m_sessionTools.cbegin(), m_sessionTools.cend());
    std::sort(tools.begin(), tools.end());
    return tools;
}

} // namespace canalis
