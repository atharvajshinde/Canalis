#include "ToolPresentation.h"

#include <QDir>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

namespace canalis::tools {

namespace {

bool isOneOf(const QString &name, std::initializer_list<const char *> names)
{
    for (const char *n : names) {
        if (name == QLatin1String(n))
            return true;
    }
    return false;
}

QString str(const QVariantMap &input, const char *key)
{
    return input.value(QLatin1String(key)).toString();
}

} // namespace

QString oneLine(const QString &text, qsizetype max)
{
    QString line = text.trimmed().section(u'\n', 0, 0).trimmed();
    if (line.size() > max)
        line = line.left(max - 1) + QChar(0x2026);
    return line;
}

QString tildePath(QString path)
{
    const QString home = QDir::homePath();
    if (path == home || path.startsWith(home + u'/'))
        path.replace(0, home.size(), QStringLiteral("~"));
    return path;
}

QString cardKind(const QString &name)
{
    if (isOneOf(name, {"Bash", "BashOutput", "KillShell", "KillBash", "Monitor"}))
        return QStringLiteral("bash");
    if (name == QLatin1String("Read"))
        return QStringLiteral("read");
    if (isOneOf(name, {"Edit", "MultiEdit", "NotebookEdit"}))
        return QStringLiteral("edit");
    if (name == QLatin1String("Write"))
        return QStringLiteral("write");
    if (isOneOf(name, {"Glob", "Grep", "LS", "ToolSearch", "LSP"}))
        return QStringLiteral("search");
    if (isOneOf(name, {"WebFetch", "WebSearch"}))
        return QStringLiteral("web");
    if (name == QLatin1String("TodoWrite"))
        return QStringLiteral("todo");
    if (isOneOf(name, {"Task", "Agent"}))
        return QStringLiteral("agent");
    if (name == QLatin1String("ExitPlanMode"))
        return QStringLiteral("plan");
    if (name == QLatin1String("AskUserQuestion"))
        return QStringLiteral("question");
    return QStringLiteral("generic");
}

QString summary(const QString &toolName, const QVariantMap &input)
{
    if (cardKind(toolName) == QLatin1String("agent")) {
        const QString d = str(input, "description");
        if (!d.isEmpty())
            return oneLine(d);
    }
    if (toolName == QLatin1String("WebFetch")) {
        const QUrl url(str(input, "url"));
        if (url.isValid() && !url.host().isEmpty())
            return oneLine(url.toDisplayString());
    }
    // The first key present wins; these cover the built-in tools.
    static const char *const keys[] = {"command", "file_path", "notebook_path", "path",  "pattern",
                                       "url",     "query",     "description",   "prompt", "skill"};
    for (const char *key : keys) {
        const QString value = str(input, key);
        if (value.isEmpty())
            continue;
        QString line = oneLine(value);
        if (qstrcmp(key, "file_path") == 0 || qstrcmp(key, "path") == 0 || qstrcmp(key, "notebook_path") == 0)
            line = tildePath(line);
        return line;
    }
    if (toolName == QLatin1String("TodoWrite")) {
        const int n = static_cast<int>(input.value(QStringLiteral("todos")).toList().size());
        return n == 1 ? QStringLiteral("1 item") : QStringLiteral("%1 items").arg(n);
    }
    return {};
}

QString detail(const QString &toolName, const QVariantMap &input)
{
    const QString kind = cardKind(toolName);
    if (kind == QLatin1String("bash")) {
        QString d = oneLine(str(input, "description"));
        if (input.value(QStringLiteral("run_in_background")).toBool())
            d = d.isEmpty() ? QStringLiteral("in background") : d + QStringLiteral(" · in background");
        return d;
    }
    if (kind == QLatin1String("read")) {
        const int offset = input.value(QStringLiteral("offset")).toInt();
        const int limit = input.value(QStringLiteral("limit")).toInt();
        if (offset > 0 && limit > 0)
            return QStringLiteral("lines %1–%2").arg(offset).arg(offset + limit - 1);
        if (offset > 0)
            return QStringLiteral("from line %1").arg(offset);
        if (limit > 0)
            return QStringLiteral("first %1 lines").arg(limit);
        return {};
    }
    if (toolName == QLatin1String("Edit") && input.value(QStringLiteral("replace_all")).toBool())
        return QStringLiteral("all occurrences");
    if (toolName == QLatin1String("MultiEdit")) {
        const int n = static_cast<int>(input.value(QStringLiteral("edits")).toList().size());
        return n == 1 ? QStringLiteral("1 edit") : QStringLiteral("%1 edits").arg(n);
    }
    if (kind == QLatin1String("search")) {
        QStringList parts;
        const QString path = str(input, "path");
        if (!path.isEmpty() && str(input, "pattern").size() > 0)
            parts << QStringLiteral("in ") + tildePath(path);
        if (!str(input, "glob").isEmpty())
            parts << QStringLiteral("files ") + str(input, "glob");
        if (!str(input, "type").isEmpty())
            parts << QStringLiteral("type ") + str(input, "type");
        return parts.join(QStringLiteral(" · "));
    }
    if (toolName == QLatin1String("WebFetch"))
        return oneLine(str(input, "prompt"));
    if (kind == QLatin1String("agent")) {
        const QString type = str(input, "subagent_type");
        return type.isEmpty() ? QString() : QStringLiteral("agent: ") + type;
    }
    return {};
}

diff::Result diffFor(const QString &toolName, const QVariantMap &input)
{
    if (toolName == QLatin1String("Edit"))
        return diff::diffLines(str(input, "old_string"), str(input, "new_string"));
    if (toolName == QLatin1String("MultiEdit")) {
        diff::Result all;
        const QVariantList edits = input.value(QStringLiteral("edits")).toList();
        for (qsizetype i = 0; i < edits.size(); ++i) {
            const QVariantMap e = edits[i].toMap();
            diff::append(all, diff::diffLines(str(e, "old_string"), str(e, "new_string")),
                         QStringLiteral("edit %1").arg(i + 1));
        }
        return all;
    }
    if (toolName == QLatin1String("Write"))
        return diff::addedLines(str(input, "content"));
    if (toolName == QLatin1String("NotebookEdit")) {
        if (str(input, "edit_mode") == QLatin1String("delete"))
            return {};
        return diff::addedLines(str(input, "new_source"));
    }
    return {};
}

QVariantList todosFor(const QString &toolName, const QVariantMap &input)
{
    QVariantList out;
    if (toolName != QLatin1String("TodoWrite"))
        return out;
    const QVariantList todos = input.value(QStringLiteral("todos")).toList();
    for (const QVariant &t : todos) {
        const QVariantMap m = t.toMap();
        QString status = str(m, "status");
        if (status != QLatin1String("in_progress") && status != QLatin1String("completed"))
            status = QStringLiteral("pending");
        QString text = str(m, "content");
        // While working on an item the agent's own wording ("Running tests") reads better.
        if (status == QLatin1String("in_progress") && !str(m, "activeForm").isEmpty())
            text = str(m, "activeForm");
        out.append(QVariantMap{{QStringLiteral("text"), text}, {QStringLiteral("status"), status}});
    }
    return out;
}

QString longText(const QString &toolName, const QVariantMap &input)
{
    if (cardKind(toolName) == QLatin1String("bash")) {
        // The summary shows one line; long or multi-line commands are shown whole in the card.
        const QString command = str(input, "command").trimmed();
        if (command.contains(u'\n') || command.size() > 160)
            return command;
        return {};
    }
    if (toolName == QLatin1String("ExitPlanMode"))
        return str(input, "plan");
    if (toolName == QLatin1String("AskUserQuestion")) {
        QStringList lines;
        const QVariantList questions = input.value(QStringLiteral("questions")).toList();
        for (const QVariant &q : questions) {
            const QVariantMap m = q.toMap();
            lines << str(m, "question");
            const QVariantList options = m.value(QStringLiteral("options")).toList();
            for (const QVariant &o : options)
                lines << QStringLiteral("  • ") + o.toMap().value(QStringLiteral("label")).toString();
        }
        return lines.join(u'\n');
    }
    return {};
}

QString cleanOutput(const QString &toolName, const QString &content, QString *note)
{
    if (cardKind(toolName) != QLatin1String("agent"))
        return content;

    if (note) {
        static const QRegularExpression usageRe(QStringLiteral("<usage>([\\s\\S]*?)</usage>"));
        const QRegularExpressionMatch m = usageRe.match(content);
        if (m.hasMatch()) {
            QHash<QString, qint64> values;
            const QStringList lines = m.captured(1).split(u'\n', Qt::SkipEmptyParts);
            for (const QString &line : lines)
                values.insert(line.section(u':', 0, 0).trimmed(), line.section(u':', 1).trimmed().toLongLong());
            QStringList parts;
            if (values.contains(QStringLiteral("tool_uses"))) {
                const qint64 n = values.value(QStringLiteral("tool_uses"));
                parts << (n == 1 ? QStringLiteral("1 tool call") : QStringLiteral("%1 tool calls").arg(n));
            }
            if (const qint64 t = values.value(QStringLiteral("subagent_tokens")); t > 0)
                parts << (t < 1000 ? QString::number(t) : QString::number(double(t) / 1000.0, 'f', 1) + u'k')
                             + QStringLiteral(" tokens");
            if (const qint64 ms = values.value(QStringLiteral("duration_ms")); ms > 0)
                parts << QString::number(double(ms) / 1000.0, 'f', 1) + QStringLiteral(" s");
            *note = parts.join(QStringLiteral(" · "));
        }
    }

    static const QLatin1String marker("The report follows:\n");
    const qsizetype start = content.indexOf(marker);
    if (start < 0)
        return content;
    // The report is indented by two spaces; the first line at column zero ends it.
    const QStringList lines = content.mid(start + marker.size()).split(u'\n');
    QStringList report;
    for (const QString &line : lines) {
        if (!line.isEmpty() && !line.startsWith(QLatin1String("  ")) && line.trimmed().size() > 0)
            break;
        report << (line.startsWith(QLatin1String("  ")) ? line.mid(2) : line);
    }
    return report.join(u'\n').trimmed();
}

} // namespace canalis::tools
