#include "AgentEvent.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace canalis {

namespace {

QString oneLine(QString s, qsizetype max = 200)
{
    s.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    if (s.size() > max)
        s = s.left(max) + QStringLiteral("…");
    return s;
}

QString compactJson(const QVariantMap &map)
{
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(map)).toJson(QJsonDocument::Compact));
}

struct Describer {
    QString operator()(const SessionStarted &e) const
    {
        return QStringLiteral("[session id=%1 model=%2 mode=%3 version=%4 tools=%5]")
            .arg(e.sessionId, e.model, e.permissionMode, e.backendVersion)
            .arg(e.tools.size());
    }
    QString operator()(const TextDelta &e) const { return QStringLiteral("[text] ") + oneLine(e.text); }
    QString operator()(const ThinkingDelta &e) const { return QStringLiteral("[thinking] ") + oneLine(e.text); }
    QString operator()(const ToolUseStarted &e) const
    {
        return QStringLiteral("[tool_use] %1 id=%2 %3").arg(e.name, e.toolUseId, oneLine(compactJson(e.input)));
    }
    QString operator()(const ToolResult &e) const
    {
        return QStringLiteral("[tool_result] id=%1%2 %3")
            .arg(e.toolUseId, e.isError ? QStringLiteral(" error") : QString(), oneLine(e.content));
    }
    QString operator()(const PermissionRequested &e) const
    {
        return QStringLiteral("[permission] %1 id=%2 %3").arg(e.toolName, e.requestId, oneLine(compactJson(e.input)));
    }
    QString operator()(const PermissionCancelled &e) const
    {
        return QStringLiteral("[permission_cancelled] id=") + e.requestId;
    }
    QString operator()(const PermissionModeChanged &e) const { return QStringLiteral("[mode] ") + e.mode; }
    QString operator()(const TurnFinished &e) const
    {
        return QStringLiteral("[done %1 cost=%2 tokens=in:%3,out:%4,cache_read:%5,cache_write:%6 ms=%7]")
            .arg(e.subtype)
            .arg(e.costUsd, 0, 'f', 6)
            .arg(e.usage.inputTokens)
            .arg(e.usage.outputTokens)
            .arg(e.usage.cacheReadTokens)
            .arg(e.usage.cacheCreationTokens)
            .arg(e.durationMs);
    }
    QString operator()(const Error &e) const
    {
        return QStringLiteral("[error%1] ").arg(e.fatal ? QStringLiteral(" fatal") : QString()) + oneLine(e.message);
    }
    QString operator()(const BackendCapabilities &e) const
    {
        return QStringLiteral("[capabilities models=%1 commands=%2]").arg(e.models.size()).arg(e.commands.size());
    }
    QString operator()(const ModelChanged &e) const { return QStringLiteral("[model] ") + e.model; }
};

} // namespace

QString describe(const AgentEvent &event) { return std::visit(Describer{}, event); }

} // namespace canalis
