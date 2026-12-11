#include "Transcript.h"

#include "StreamJsonParser.h"
#include "core/Attachment.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace canalis::claudecode {

namespace {

const QLatin1String kUser("user");
const QLatin1String kAssistant("assistant");
const QLatin1String kSynthetic("<synthetic>");

// Records that are large and never needed. Their "type" is the first key, so a prefix test is
// enough to skip them without parsing (they make up most of a transcript's bytes). Attachments
// can be skipped for summaries only: they are links in the parentUuid chain.
bool skippable(QByteArrayView line, bool keepChainLinks)
{
    static const QByteArrayView prefixes[] = {
        "{\"type\":\"api-request",  "{\"type\":\"data-flow-records\"", "{\"type\":\"file-history",
        "{\"type\":\"queue-operation\"", "{\"type\":\"session-owner\"",   "{\"type\":\"atis-latch\"",
        "{\"type\":\"tools-used\"", "{\"type\":\"cost-state\"",
    };
    for (QByteArrayView p : prefixes) {
        if (line.startsWith(p))
            return true;
    }
    return !keepChainLinks && line.startsWith("{\"type\":\"attachment\"");
}

QDateTime parseTime(const QJsonObject &rec)
{
    const QString ts = rec.value(QLatin1String("timestamp")).toString();
    return ts.isEmpty() ? QDateTime() : QDateTime::fromString(ts, Qt::ISODateWithMs);
}

bool isInterruptNote(const QString &text)
{
    return text.startsWith(QLatin1String("[Request interrupted by user"));
}

QString tagValue(const QString &raw, const QString &tag)
{
    const QString open = u'<' + tag + u'>';
    const QString close = QStringLiteral("</") + tag + u'>';
    const qsizetype a = raw.indexOf(open);
    if (a < 0)
        return {};
    const qsizetype start = a + open.size();
    const qsizetype b = raw.indexOf(close, start);
    return (b < 0 ? raw.mid(start) : raw.mid(start, b - start)).trimmed();
}

// One prompt as written: its texts, and what was attached to it.
struct RawPrompt {
    QStringList texts;
    QVariantList attachments;
};

// The user record's prompt: the string content, or its text blocks plus attachments (pictures,
// documents, files attached by Canalis). `thumbnails`: decode pictures for previews.
RawPrompt rawPrompt(const QJsonObject &message, bool thumbnails)
{
    const QJsonValue content = message.value(QLatin1String("content"));
    if (content.isString())
        return {{content.toString()}, {}};
    RawPrompt out;
    const QJsonArray blocks = content.toArray();
    for (const QJsonValue &v : blocks) {
        const QJsonObject b = v.toObject();
        const QString type = b.value(QLatin1String("type")).toString();
        if (type == QLatin1String("text")) {
            const QString text = b.value(QLatin1String("text")).toString();
            QString name;
            if (attachments::unwrapText(text, &name))
                out.attachments << attachments::pastView(QStringLiteral("text"), name);
            else
                out.texts << text;
        } else if (type == QLatin1String("image") || type == QLatin1String("document")) {
            const QJsonObject source = b.value(QLatin1String("source")).toObject();
            const bool image = type == QLatin1String("image");
            QByteArray data;
            if (image && thumbnails && source.value(QLatin1String("type")).toString() == QLatin1String("base64"))
                data = QByteArray::fromBase64(source.value(QLatin1String("data")).toString().toLatin1());
            const QString name = image ? QStringLiteral("Picture")
                                       : b.value(QLatin1String("title")).toString(QStringLiteral("Document"));
            out.attachments << attachments::pastView(image ? QStringLiteral("image") : QStringLiteral("pdf"), name,
                                                     data);
        }
    }
    // The CLI adds a note of its own after a picture ("[Image: source: /tmp/...]", "[Image:
    // original 2481x1754, displayed at ...]"): not something the user wrote.
    if (!out.attachments.isEmpty()) {
        static const QRegularExpression imageNote(QStringLiteral("^\\[Image: [^\\n]*\\]$"));
        out.texts.removeIf([](const QString &t) { return imageNote.match(t.trimmed()).hasMatch(); });
    }
    return out;
}

// Texts of the user record's prompt; a prompt of attachments only reads "[image]" or "[file]".
QStringList rawPromptTexts(const QJsonObject &message)
{
    RawPrompt p = rawPrompt(message, false);
    if (p.texts.isEmpty() && !p.attachments.isEmpty()) {
        const QString kind = p.attachments.constFirst().toMap().value(QStringLiteral("kind")).toString();
        p.texts << (kind == QLatin1String("image") ? QStringLiteral("[image]") : QStringLiteral("[file]"));
    }
    return p.texts;
}

bool isConversationRecord(const QJsonObject &rec)
{
    return !rec.value(QLatin1String("isSidechain")).toBool();
}

QString shorten(const QString &text, qsizetype max)
{
    QString line = text.section(u'\n', 0, 0, QString::SectionSkipEmpty).simplified();
    if (line.size() > max)
        line = line.left(max - 1).trimmed() + QChar(0x2026);
    return line;
}

void appendCapped(QString *out, const QString &text)
{
    if (!out || out->size() >= kMaxSearchChars || text.isEmpty())
        return;
    out->append(text.left(kMaxSearchChars - out->size()));
    out->append(u'\n');
}

void setParent(AgentEvent &ev, const QString &parent)
{
    std::visit(
        [&parent](auto &e) {
            if constexpr (requires { e.parentToolUseId; })
                e.parentToolUseId = parent;
        },
        ev);
}

// The prompt rows of one user record (normally one), and whether it was an interrupt note.
QStringList promptsOf(const QJsonObject &message, bool *interrupted)
{
    QStringList out;
    for (const QString &raw : rawPromptTexts(message)) {
        if (isInterruptNote(raw)) {
            *interrupted = true;
            continue;
        }
        const QString t = promptText(raw);
        if (!t.isEmpty())
            out << t;
    }
    return out;
}

// The prompt rows of one user record with their attachments (on the last row).
std::vector<HistoryPrompt> loadPrompts(const QJsonObject &message, const QDateTime &time, bool *interrupted)
{
    const RawPrompt raw = rawPrompt(message, true);
    std::vector<HistoryPrompt> out;
    for (const QString &t : raw.texts) {
        if (isInterruptNote(t)) {
            *interrupted = true;
            continue;
        }
        const QString text = promptText(t);
        if (!text.isEmpty())
            out.push_back(HistoryPrompt{text, time});
    }
    if (!raw.attachments.isEmpty()) {
        if (out.empty())
            out.push_back(HistoryPrompt{QString(), time});
        out.back().attachments = raw.attachments;
    }
    return out;
}

// Converts records to history items. Keeps the "text after text" separator state.
class ItemWriter {
public:
    explicit ItemWriter(std::vector<HistoryItem> &items) : m_items(items) {}

    void prompt(HistoryPrompt p)
    {
        m_items.emplace_back(std::move(p));
        m_lastText = false;
    }

    void marker(const QString &text, const QString &detail = {})
    {
        m_items.emplace_back(HistoryMarker{text, detail});
        m_lastText = false;
    }

    void event(AgentEvent ev)
    {
        if (auto *t = std::get_if<TextDelta>(&ev)) {
            if (t->text.trimmed().isEmpty())
                return;
            // Two text blocks in a row (separate messages) must not run together.
            if (t->parentToolUseId.isEmpty() && m_lastText)
                t->text.prepend(QStringLiteral("\n\n"));
            m_lastText = t->parentToolUseId.isEmpty();
        } else if (auto *th = std::get_if<ThinkingDelta>(&ev)) {
            if (th->text.trimmed().isEmpty())
                return; // thinking is often stored empty (redacted); nothing to show
            m_lastText = false;
        } else if (!std::holds_alternative<ToolResult>(ev) || std::get<ToolResult>(ev).parentToolUseId.isEmpty()) {
            m_lastText = false;
        }
        m_items.emplace_back(std::move(ev));
    }

private:
    std::vector<HistoryItem> &m_items;
    bool m_lastText = false;
};

struct Lines {
    std::vector<QJsonObject> records;
    int skipped = 0;
    QString error;
};

// Parses the records worth keeping: everything with a uuid (for the chain), plus titles.
Lines readRecords(const QString &path)
{
    Lines out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        out.error = file.errorString();
        return out;
    }
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty() || skippable(line, true))
            continue;
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            ++out.skipped;
            continue;
        }
        out.records.push_back(doc.object());
    }
    return out;
}

// toolUseId -> subagent transcript, from <session>/subagents/agent-*.meta.json.
QHash<QString, QString> subagentFiles(const QString &transcriptPath)
{
    QHash<QString, QString> out;
    QString base = transcriptPath;
    base.chop(6); // ".jsonl"
    QDir dir(base + QStringLiteral("/subagents"));
    if (!dir.exists())
        return out;
    const QStringList metas = dir.entryList({QStringLiteral("agent-*.meta.json")}, QDir::Files);
    for (const QString &meta : metas) {
        QFile f(dir.filePath(meta));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString toolUseId =
            QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String("toolUseId")).toString();
        QString jsonl = meta;
        jsonl.replace(QLatin1String(".meta.json"), QLatin1String(".jsonl"));
        if (!toolUseId.isEmpty() && dir.exists(jsonl))
            out.insert(toolUseId, dir.filePath(jsonl));
    }
    return out;
}

// A subagent's calls and text, tagged with the Agent call they belong to. Its first prompt is the
// task, already shown on the card, so prompts are left out.
void appendSubagent(const QString &path, const QString &toolUseId, ItemWriter &writer)
{
    const Lines lines = readRecords(path);
    StreamJsonParser parser(false);
    for (QJsonObject rec : lines.records) {
        const QString type = rec.value(QLatin1String("type")).toString();
        if (type != kUser && type != kAssistant)
            continue;
        rec.insert(QLatin1String("parent_tool_use_id"), toolUseId);
        for (AgentEvent &ev : parser.parseObject(rec).events) {
            if (std::holds_alternative<Error>(ev))
                continue;
            setParent(ev, toolUseId);
            writer.event(std::move(ev));
        }
    }
}

} // namespace

QString defaultProjectsRoot()
{
    const QString config = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
    if (!config.isEmpty())
        return QDir(config).filePath(QStringLiteral("projects"));
    return QDir::home().filePath(QStringLiteral(".claude/projects"));
}

QString encodeProjectDir(const QString &cwd)
{
    QString out = cwd;
    for (QChar &c : out) {
        if (!(c.isLetterOrNumber() && c.unicode() < 128))
            c = u'-';
    }
    return out;
}

QString promptText(const QString &raw)
{
    QString text = raw.trimmed();
    // Context the client put in front of what the user typed (open file in the IDE, reminders).
    static const QRegularExpression leadingContext(
        QStringLiteral("^<(ide_[a-z_]+|system-reminder)>.*?</\\1>\\s*"),
        QRegularExpression::DotMatchesEverythingOption);
    for (;;) {
        const QRegularExpressionMatch m = leadingContext.match(text);
        if (!m.hasMatch())
            break;
        text = text.mid(m.capturedLength());
    }
    if (text.isEmpty())
        return {};
    if (text.startsWith(QLatin1String("<command-name>")) || text.startsWith(QLatin1String("<command-message>"))) {
        QString name = tagValue(text, QStringLiteral("command-name"));
        if (name.isEmpty())
            name = u'/' + tagValue(text, QStringLiteral("command-message"));
        const QString args = tagValue(text, QStringLiteral("command-args"));
        return args.isEmpty() ? name : name + u' ' + args;
    }
    if (text.startsWith(QLatin1String("<bash-input>")))
        return QStringLiteral("! ") + tagValue(text, QStringLiteral("bash-input"));
    static const QStringList hidden{
        QStringLiteral("<local-command-"), QStringLiteral("<bash-stdout>"), QStringLiteral("<bash-stderr>"),
        QStringLiteral("<system-reminder>"), QStringLiteral("<task-notification>"), QStringLiteral("Caveat:"),
    };
    for (const QString &h : hidden) {
        if (text.startsWith(h))
            return {};
    }
    return text;
}

SessionSummary summarizeTranscript(const QString &path, QString *searchText)
{
    SessionSummary s;
    const QFileInfo info(path);
    s.path = info.absoluteFilePath();
    s.size = info.size();
    s.mtimeMs = info.lastModified().toMSecsSinceEpoch();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return s;

    QString customTitle;
    QString aiTitle;
    QString agentName;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty() || skippable(line, false))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject())
            continue;
        const QJsonObject rec = doc.object();
        const QString type = rec.value(QLatin1String("type")).toString();
        if (type == QLatin1String("custom-title")) {
            customTitle = rec.value(QLatin1String("customTitle")).toString();
            continue;
        }
        if (type == QLatin1String("ai-title")) {
            aiTitle = rec.value(QLatin1String("aiTitle")).toString();
            continue;
        }
        if (type == QLatin1String("agent-name")) {
            agentName = rec.value(QLatin1String("agentName")).toString();
            continue;
        }
        if ((type != kUser && type != kAssistant) || !isConversationRecord(rec))
            continue;

        if (s.cwd.isEmpty())
            s.cwd = rec.value(QLatin1String("cwd")).toString();
        const QString branch = rec.value(QLatin1String("gitBranch")).toString();
        if (!branch.isEmpty())
            s.gitBranch = branch;
        const QDateTime time = parseTime(rec);
        const QJsonObject message = rec.value(QLatin1String("message")).toObject();

        if (type == kUser) {
            if (rec.value(QLatin1String("isMeta")).toBool() || rec.value(QLatin1String("isCompactSummary")).toBool())
                continue;
            bool interrupted = false;
            const QStringList prompts = promptsOf(message, &interrupted);
            if (prompts.isEmpty())
                continue; // tool results, command output
            for (const QString &p : prompts) {
                if (s.firstPrompt.isEmpty())
                    s.firstPrompt = shorten(p, 100);
                appendCapped(searchText, p);
                ++s.prompts;
            }
        } else {
            const QString model = message.value(QLatin1String("model")).toString();
            if (!model.isEmpty() && model != kSynthetic)
                s.model = model;
            const QJsonArray blocks = message.value(QLatin1String("content")).toArray();
            for (const QJsonValue &v : blocks) {
                const QJsonObject b = v.toObject();
                if (b.value(QLatin1String("type")).toString() == QLatin1String("text"))
                    appendCapped(searchText, b.value(QLatin1String("text")).toString());
            }
        }
        if (time.isValid()) {
            if (!s.created.isValid())
                s.created = time;
            s.updated = time;
        }
    }

    if (s.prompts == 0)
        return s; // no conversation: leave sessionId empty
    s.sessionId = info.completeBaseName();
    s.backendTitle = !customTitle.isEmpty() ? customTitle : !aiTitle.isEmpty() ? aiTitle : agentName;
    s.title = s.backendTitle.isEmpty() ? s.firstPrompt : s.backendTitle;
    if (!s.updated.isValid())
        s.updated = info.lastModified();
    if (!s.created.isValid())
        s.created = s.updated;
    return s;
}

Transcript loadTranscript(const QString &path)
{
    Transcript t;
    t.sessionId = QFileInfo(path).completeBaseName();
    const Lines lines = readRecords(path);
    t.skippedLines = lines.skipped;
    if (!lines.error.isEmpty()) {
        t.error = lines.error;
        return t;
    }

    // uuid -> record index; the last conversation record is the leaf of the active branch.
    struct Node {
        QString parent;
        qsizetype index;
    };
    QHash<QString, Node> nodes;
    QString leaf;
    for (qsizetype i = 0; i < static_cast<qsizetype>(lines.records.size()); ++i) {
        const QJsonObject &rec = lines.records[static_cast<size_t>(i)];
        const QString uuid = rec.value(QLatin1String("uuid")).toString();
        if (uuid.isEmpty())
            continue;
        QString parent = rec.value(QLatin1String("parentUuid")).toString();
        if (parent.isEmpty()) // compact boundaries keep the link here
            parent = rec.value(QLatin1String("logicalParentUuid")).toString();
        nodes.insert(uuid, Node{parent, i});
        const QString type = rec.value(QLatin1String("type")).toString();
        if ((type == kUser || type == kAssistant) && isConversationRecord(rec)) {
            leaf = uuid;
            ++t.fileRecords;
        }
    }

    std::vector<qsizetype> chain;
    QSet<QString> seen;
    for (QString cur = leaf; !cur.isEmpty() && !seen.contains(cur);) {
        seen.insert(cur);
        const auto it = nodes.constFind(cur);
        if (it == nodes.constEnd())
            break;
        chain.push_back(it->index);
        cur = it->parent;
    }
    std::reverse(chain.begin(), chain.end());

    // Parallel tool calls branch: the calls and their results can hang off the chain as side
    // branches, and only one path is on it. Side branches made only of tool calls and results are
    // part of the turn, so they are pulled back in. A side branch with a prompt in it is a rewound
    // (abandoned) path and stays out.
    QHash<QString, QList<qsizetype>> children;
    for (qsizetype i = 0; i < static_cast<qsizetype>(lines.records.size()); ++i) {
        const QJsonObject &rec = lines.records[static_cast<size_t>(i)];
        if (rec.value(QLatin1String("uuid")).toString().isEmpty())
            continue;
        children[rec.value(QLatin1String("parentUuid")).toString()].append(i);
    }
    const auto toolOnly = [](const QJsonObject &rec) {
        const QString type = rec.value(QLatin1String("type")).toString();
        if (type != kUser && type != kAssistant)
            return true; // attachments etc. don't decide
        if (!isConversationRecord(rec))
            return false;
        const QJsonValue content = rec.value(QLatin1String("message")).toObject().value(QLatin1String("content"));
        if (!content.isArray())
            return false; // a typed prompt
        const QJsonArray blocks = content.toArray();
        for (const QJsonValue &v : blocks) {
            const QString bt = v.toObject().value(QLatin1String("type")).toString();
            if (bt != QLatin1String("tool_use") && bt != QLatin1String("tool_result") && bt != QLatin1String("thinking"))
                return false;
        }
        return !blocks.isEmpty();
    };
    QSet<qsizetype> keep(chain.cbegin(), chain.cend());
    for (qsizetype index : chain) {
        const QString uuid = lines.records[static_cast<size_t>(index)].value(QLatin1String("uuid")).toString();
        for (qsizetype child : children.value(uuid)) {
            if (keep.contains(child))
                continue;
            // Collect the side branch; keep it only if it is all tool traffic.
            QList<qsizetype> branch{child};
            bool ok = true;
            for (qsizetype k = 0; k < branch.size() && ok && branch.size() < 10000; ++k) {
                const QJsonObject &rec = lines.records[static_cast<size_t>(branch[k])];
                ok = toolOnly(rec);
                for (qsizetype grandchild : children.value(rec.value(QLatin1String("uuid")).toString())) {
                    if (!keep.contains(grandchild))
                        branch.append(grandchild);
                }
            }
            if (ok) {
                for (qsizetype b : branch)
                    keep.insert(b);
            }
        }
    }
    chain.assign(keep.cbegin(), keep.cend());
    std::sort(chain.begin(), chain.end()); // file order is time order

    // A result written twice (e.g. on a kept side branch and the chain) shows once.
    QSet<QString> seenResults;
    std::erase_if(chain, [&](qsizetype index) {
        const QJsonObject &rec = lines.records[static_cast<size_t>(index)];
        if (rec.value(QLatin1String("type")).toString() != kUser)
            return false;
        const QJsonArray blocks = rec.value(QLatin1String("message")).toObject().value(QLatin1String("content")).toArray();
        bool any = false;
        bool allSeen = true;
        for (const QJsonValue &v : blocks) {
            const QJsonObject b = v.toObject();
            if (b.value(QLatin1String("type")).toString() != QLatin1String("tool_result"))
                continue;
            any = true;
            const QString id = b.value(QLatin1String("tool_use_id")).toString();
            allSeen = allSeen && seenResults.contains(id);
            seenResults.insert(id);
        }
        return any && allSeen;
    });

    const QHash<QString, QString> subagents = subagentFiles(path);
    StreamJsonParser parser(false);
    ItemWriter writer(t.items);
    for (qsizetype index : chain) {
        const QJsonObject &rec = lines.records[static_cast<size_t>(index)];
        const QString type = rec.value(QLatin1String("type")).toString();
        if (t.cwd.isEmpty())
            t.cwd = rec.value(QLatin1String("cwd")).toString();

        if (type == QLatin1String("system")) {
            if (rec.value(QLatin1String("subtype")).toString() == QLatin1String("compact_boundary"))
                writer.marker(QStringLiteral("Conversation compacted"));
            continue;
        }
        if (!isConversationRecord(rec) || (type != kUser && type != kAssistant))
            continue;
        ++t.branchRecords;
        const QJsonObject message = rec.value(QLatin1String("message")).toObject();

        if (type == kUser) {
            if (rec.value(QLatin1String("isMeta")).toBool() || rec.value(QLatin1String("isCompactSummary")).toBool())
                continue;
            bool interrupted = false;
            for (HistoryPrompt &p : loadPrompts(message, parseTime(rec), &interrupted))
                writer.prompt(std::move(p));
            for (AgentEvent &ev : parser.parseObject(rec).events)
                writer.event(std::move(ev));
            if (interrupted)
                writer.marker(QStringLiteral("Stopped"));
        } else if (type == kAssistant) {
            const QString model = message.value(QLatin1String("model")).toString();
            if (!model.isEmpty() && model != kSynthetic)
                t.model = model;
            for (AgentEvent &ev : parser.parseObject(rec).events) {
                const auto *tool = std::get_if<ToolUseStarted>(&ev);
                const QString sub = tool ? subagents.value(tool->toolUseId) : QString();
                const QString toolUseId = tool ? tool->toolUseId : QString();
                writer.event(std::move(ev));
                if (!sub.isEmpty())
                    appendSubagent(sub, toolUseId, writer);
            }
        }
    }
    return t;
}

} // namespace canalis::claudecode
