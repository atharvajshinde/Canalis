#include "StreamJsonParser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>

Q_LOGGING_CATEGORY(lcStreamJson, "canalis.streamjson")

namespace canalis::claudecode {

namespace {

QStringList stringList(const QJsonValue &value)
{
    QStringList out;
    const QJsonArray array = value.toArray();
    for (const QJsonValue &v : array) {
        if (v.isString())
            out << v.toString();
        else if (v.isObject()) // newer CLIs may send objects with a name
            out << v.toObject().value(QLatin1String("name")).toString();
    }
    return out;
}

// tool_result content is either a string or a list of content blocks.
QString flattenContent(const QJsonValue &content)
{
    if (content.isString())
        return content.toString();
    QStringList parts;
    const QJsonArray blocks = content.toArray();
    for (const QJsonValue &b : blocks) {
        const QJsonObject block = b.toObject();
        const QString type = block.value(QLatin1String("type")).toString();
        if (type == QLatin1String("text"))
            parts << block.value(QLatin1String("text")).toString();
        else
            parts << QStringLiteral("[%1]").arg(type);
    }
    return parts.join(QLatin1Char('\n'));
}

Usage parseUsage(const QJsonObject &u)
{
    Usage usage;
    usage.inputTokens = u.value(QLatin1String("input_tokens")).toInteger();
    usage.outputTokens = u.value(QLatin1String("output_tokens")).toInteger();
    usage.cacheReadTokens = u.value(QLatin1String("cache_read_input_tokens")).toInteger();
    usage.cacheCreationTokens = u.value(QLatin1String("cache_creation_input_tokens")).toInteger();
    return usage;
}

} // namespace

ParsedLine StreamJsonParser::parseLine(QByteArrayView line)
{
    ParsedLine out;
    line = line.trimmed();
    if (line.isEmpty())
        return out;

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line.toByteArray(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        ++m_skipped;
        qCWarning(lcStreamJson) << "malformed line skipped:" << err.errorString()
                                << line.left(200).toByteArray();
        return out;
    }

    return parseObject(doc.object());
}

ParsedLine StreamJsonParser::parseObject(const QJsonObject &msg)
{
    ParsedLine out;
    const QString type = msg.value(QLatin1String("type")).toString();

    if (type == QLatin1String("system"))
        parseSystem(msg, out);
    else if (type == QLatin1String("stream_event"))
        parseStreamEvent(msg, out);
    else if (type == QLatin1String("assistant"))
        parseAssistant(msg, out);
    else if (type == QLatin1String("user"))
        parseUser(msg, out);
    else if (type == QLatin1String("result"))
        parseResult(msg, out);
    else if (type == QLatin1String("control_request"))
        parseControlRequest(msg, out);
    else if (type == QLatin1String("control_response"))
        parseControlResponse(msg, out);
    else if (type == QLatin1String("control_cancel_request")) {
        out.cancelledRequestId = msg.value(QLatin1String("request_id")).toString();
        out.events.emplace_back(PermissionCancelled{out.cancelledRequestId});
    }
    else if (type == QLatin1String("rate_limit_event") || type == QLatin1String("keep_alive"))
        ; // known, nothing to show yet
    else {
        ++m_skipped;
        qCDebug(lcStreamJson) << "unknown message type skipped:" << type;
    }
    return out;
}

void StreamJsonParser::parseSystem(const QJsonObject &msg, ParsedLine &out)
{
    const QString subtype = msg.value(QLatin1String("subtype")).toString();
    if (subtype == QLatin1String("status")) {
        // Sent when the permission mode changes (and before API calls, without a mode).
        const QString mode = msg.value(QLatin1String("permissionMode")).toString();
        if (!mode.isEmpty())
            out.events.emplace_back(PermissionModeChanged{mode});
        return;
    }
    if (subtype != QLatin1String("init")) {
        // status, hook events, task_*, compact_boundary...: not needed by the UI yet.
        qCDebug(lcStreamJson) << "system message skipped:" << subtype;
        return;
    }
    SessionStarted s;
    s.sessionId = msg.value(QLatin1String("session_id")).toString();
    s.model = msg.value(QLatin1String("model")).toString();
    s.cwd = msg.value(QLatin1String("cwd")).toString();
    s.permissionMode = msg.value(QLatin1String("permissionMode")).toString();
    s.backendVersion = msg.value(QLatin1String("claude_code_version")).toString();
    s.tools = stringList(msg.value(QLatin1String("tools")));
    s.slashCommands = stringList(msg.value(QLatin1String("slash_commands")));
    out.cliVersion = s.backendVersion;
    out.events.emplace_back(std::move(s));
}

void StreamJsonParser::parseStreamEvent(const QJsonObject &msg, ParsedLine &out)
{
    if (!m_partial)
        return;
    const QJsonObject ev = msg.value(QLatin1String("event")).toObject();
    if (ev.value(QLatin1String("type")).toString() != QLatin1String("content_block_delta"))
        return; // message_start/stop, content_block_start/stop, message_delta
    const QString parent = msg.value(QLatin1String("parent_tool_use_id")).toString();
    const QJsonObject delta = ev.value(QLatin1String("delta")).toObject();
    const QString deltaType = delta.value(QLatin1String("type")).toString();
    // Empty deltas happen: with hidden thinking the CLI sends thinking_delta with "" and only
    // an "estimated_tokens" count. They carry nothing to show, so they are dropped.
    if (deltaType == QLatin1String("text_delta")) {
        const QString text = delta.value(QLatin1String("text")).toString();
        if (!text.isEmpty())
            out.events.emplace_back(TextDelta{text, parent});
    } else if (deltaType == QLatin1String("thinking_delta")) {
        const QString text = delta.value(QLatin1String("thinking")).toString();
        if (!text.isEmpty())
            out.events.emplace_back(ThinkingDelta{text, parent});
    }
    // input_json_delta: tool input streams in pieces; we use the complete input from
    // the assistant message instead. signature_delta: not shown.
}

void StreamJsonParser::parseAssistant(const QJsonObject &msg, ParsedLine &out)
{
    const QString parent = msg.value(QLatin1String("parent_tool_use_id")).toString();
    const QJsonObject message = msg.value(QLatin1String("message")).toObject();
    const QJsonArray content = message.value(QLatin1String("content")).toArray();
    for (const QJsonValue &v : content) {
        const QJsonObject block = v.toObject();
        const QString type = block.value(QLatin1String("type")).toString();
        // Subagent messages are not streamed as stream_events, so their text only comes here.
        const bool wholeText = !m_partial || !parent.isEmpty();
        if (type == QLatin1String("text")) {
            if (wholeText)
                out.events.emplace_back(TextDelta{block.value(QLatin1String("text")).toString(), parent});
        } else if (type == QLatin1String("thinking")) {
            if (wholeText)
                out.events.emplace_back(ThinkingDelta{block.value(QLatin1String("thinking")).toString(), parent});
        } else if (type == QLatin1String("tool_use") || type == QLatin1String("server_tool_use")) {
            out.events.emplace_back(ToolUseStarted{block.value(QLatin1String("id")).toString(),
                                                   block.value(QLatin1String("name")).toString(),
                                                   block.value(QLatin1String("input")).toObject().toVariantMap(),
                                                   parent});
        }
    }
    // The CLI marks failed API calls (auth, rate limit...) with an "error" field.
    const QJsonValue error = msg.value(QLatin1String("error"));
    if (!error.isUndefined() && !error.isNull()) {
        const QString text = error.isString()
            ? error.toString()
            : QString::fromUtf8(QJsonDocument(error.toObject()).toJson(QJsonDocument::Compact));
        out.events.emplace_back(Error{QStringLiteral("assistant error: ") + text, false});
    }
}

void StreamJsonParser::parseUser(const QJsonObject &msg, ParsedLine &out)
{
    const QString parent = msg.value(QLatin1String("parent_tool_use_id")).toString();
    const QJsonValue content = msg.value(QLatin1String("message")).toObject().value(QLatin1String("content"));
    if (!content.isArray())
        return; // a plain user prompt echoed back (or a replay): nothing to show
    const QJsonArray blocks = content.toArray();
    for (const QJsonValue &v : blocks) {
        const QJsonObject block = v.toObject();
        if (block.value(QLatin1String("type")).toString() != QLatin1String("tool_result"))
            continue;
        out.events.emplace_back(ToolResult{block.value(QLatin1String("tool_use_id")).toString(),
                                           flattenContent(block.value(QLatin1String("content"))),
                                           block.value(QLatin1String("is_error")).toBool(), parent});
    }
}

void StreamJsonParser::parseResult(const QJsonObject &msg, ParsedLine &out)
{
    TurnFinished t;
    t.sessionId = msg.value(QLatin1String("session_id")).toString();
    t.subtype = msg.value(QLatin1String("subtype")).toString();
    t.isError = msg.value(QLatin1String("is_error")).toBool();
    t.resultText = msg.value(QLatin1String("result")).toString();
    t.stopReason = msg.value(QLatin1String("stop_reason")).toString();
    t.costUsd = msg.value(QLatin1String("total_cost_usd")).toDouble();
    t.usage = parseUsage(msg.value(QLatin1String("usage")).toObject());
    t.durationMs = msg.value(QLatin1String("duration_ms")).toInteger();
    t.numTurns = msg.value(QLatin1String("num_turns")).toInt();
    const QStringList errors = stringList(msg.value(QLatin1String("errors")));
    if (t.resultText.isEmpty() && !errors.isEmpty())
        t.resultText = errors.join(QLatin1Char('\n'));
    out.events.emplace_back(std::move(t));
}

void StreamJsonParser::parseControlRequest(const QJsonObject &msg, ParsedLine &out)
{
    const QString requestId = msg.value(QLatin1String("request_id")).toString();
    const QJsonObject req = msg.value(QLatin1String("request")).toObject();
    const QString subtype = req.value(QLatin1String("subtype")).toString();
    if (subtype != QLatin1String("can_use_tool")) {
        out.unsupportedRequestId = requestId;
        out.unsupportedSubtype = subtype;
        return;
    }
    PermissionRequested p;
    p.requestId = requestId;
    p.toolUseId = req.value(QLatin1String("tool_use_id")).toString();
    p.toolName = req.value(QLatin1String("tool_name")).toString();
    p.input = req.value(QLatin1String("input")).toObject().toVariantMap();
    p.title = req.value(QLatin1String("title")).toString();
    p.description = req.value(QLatin1String("description")).toString();
    p.decisionReason = req.value(QLatin1String("decision_reason")).toString();
    const QJsonArray suggestions = req.value(QLatin1String("permission_suggestions")).toArray();
    p.alwaysAllowLabel = describeSuggestions(suggestions);
    if (!p.alwaysAllowLabel.isEmpty())
        p.suggestions = suggestions.toVariantList();
    out.events.emplace_back(std::move(p));
}

namespace {

QString modeName(const QString &mode)
{
    if (mode == QLatin1String("acceptEdits"))
        return QStringLiteral("accept-edits");
    if (mode == QLatin1String("bypassPermissions"))
        return QStringLiteral("bypass");
    if (mode == QLatin1String("dontAsk"))
        return QStringLiteral("don't-ask");
    return mode;
}

QString destinationSuffix(const QString &destination)
{
    if (destination == QLatin1String("session") || destination.isEmpty())
        return QStringLiteral(" this session");
    if (destination == QLatin1String("localSettings"))
        return QStringLiteral(" in this project (local settings)");
    if (destination == QLatin1String("projectSettings"))
        return QStringLiteral(" in this project (shared settings)");
    if (destination == QLatin1String("userSettings"))
        return QStringLiteral(" in all projects");
    return QStringLiteral(" (%1)").arg(destination);
}

} // namespace

QString StreamJsonParser::describeSuggestions(const QJsonArray &suggestions)
{
    QStringList parts;
    for (const QJsonValue &v : suggestions) {
        const QJsonObject s = v.toObject();
        const QString type = s.value(QLatin1String("type")).toString();
        const QString where = destinationSuffix(s.value(QLatin1String("destination")).toString());
        if (type == QLatin1String("setMode")) {
            const QString mode = s.value(QLatin1String("mode")).toString();
            if (mode == QLatin1String("acceptEdits"))
                parts << QStringLiteral("Allow all edits") + where;
            else if (!mode.isEmpty())
                parts << QStringLiteral("Switch to %1 mode").arg(modeName(mode)) + where;
        } else if (type == QLatin1String("addRules") || type == QLatin1String("replaceRules")) {
            if (s.value(QLatin1String("behavior")).toString() != QLatin1String("allow"))
                continue; // only "allow" rules make sense behind an "Always allow" button
            QStringList rules;
            const QJsonArray ruleList = s.value(QLatin1String("rules")).toArray();
            for (const QJsonValue &r : ruleList) {
                const QJsonObject rule = r.toObject();
                const QString tool = rule.value(QLatin1String("toolName")).toString();
                const QString content = rule.value(QLatin1String("ruleContent")).toString();
                rules << (content.isEmpty() ? tool : QStringLiteral("%1(%2)").arg(tool, content));
            }
            if (!rules.isEmpty())
                parts << QStringLiteral("Allow ") + rules.join(QStringLiteral(", ")) + where;
        } else if (type == QLatin1String("addDirectories")) {
            const QStringList dirs = stringList(s.value(QLatin1String("directories")));
            if (!dirs.isEmpty())
                parts << QStringLiteral("Allow access to ") + dirs.join(QStringLiteral(", ")) + where;
        }
    }
    return parts.join(u'\n');
}

void StreamJsonParser::parseControlResponse(const QJsonObject &msg, ParsedLine &out)
{
    const QJsonObject resp = msg.value(QLatin1String("response")).toObject();
    ControlResponse r;
    r.requestId = resp.value(QLatin1String("request_id")).toString();
    r.ok = resp.value(QLatin1String("subtype")).toString() == QLatin1String("success");
    r.error = resp.value(QLatin1String("error")).toString();
    r.body = resp.value(QLatin1String("response")).toObject();
    const QString version = r.body.value(QLatin1String("claude_code_version")).toString();
    if (!version.isEmpty())
        out.cliVersion = version;
    if (r.ok) {
        if (auto caps = parseCapabilities(r.body))
            out.events.emplace_back(std::move(*caps));
    }
    out.controlResponse = std::move(r);
}

std::optional<BackendCapabilities> StreamJsonParser::parseCapabilities(const QJsonObject &body)
{
    const QJsonValue models = body.value(QLatin1String("models"));
    const QJsonValue commands = body.value(QLatin1String("commands"));
    if (!models.isArray() && !commands.isArray())
        return std::nullopt;
    BackendCapabilities caps;
    for (const QJsonValue &v : models.toArray()) {
        const QJsonObject o = v.toObject();
        ModelInfo m;
        m.value = o.value(QLatin1String("value")).toString();
        if (m.value.isEmpty())
            continue;
        m.resolvedModel = o.value(QLatin1String("resolvedModel")).toString();
        m.displayName = o.value(QLatin1String("displayName")).toString();
        if (m.displayName.isEmpty())
            m.displayName = m.value;
        m.description = o.value(QLatin1String("description")).toString();
        if (o.value(QLatin1String("supportsEffort")).toBool()) {
            for (const QJsonValue &e : o.value(QLatin1String("supportedEffortLevels")).toArray())
                m.effortLevels << e.toString();
        }
        m.secondary = o.value(QLatin1String("overflow")).toBool();
        caps.models << m;
    }
    for (const QJsonValue &v : commands.toArray()) {
        const QJsonObject o = v.toObject();
        SlashCommand c;
        c.name = o.value(QLatin1String("name")).toString();
        // Internal entries the CLI lists but does not mean for people.
        if (c.name.isEmpty() || c.name.startsWith(QLatin1String("__")))
            continue;
        c.description = o.value(QLatin1String("description")).toString();
        // "(project)", "(user)": where it comes from; keep it, it helps tell commands apart.
        c.argumentHint = o.value(QLatin1String("argumentHint")).toString();
        caps.commands << c;
    }
    return caps;
}

} // namespace canalis::claudecode
