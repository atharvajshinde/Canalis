// Replays recorded `claude` stream-json sessions (tests/fixtures/) through the parser and the
// backend, and checks hand-written edge cases. No live CLI calls.

#include "backends/claudecode/ClaudeCodeBackend.h"
#include "backends/claudecode/CliVersion.h"
#include "backends/claudecode/StreamJsonParser.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace canalis;
using namespace canalis::claudecode;

namespace {

QString fixturePath(const QString &name, const char *direction)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/%1.%2.ndjson").arg(name, QLatin1String(direction));
}

QList<QByteArray> readLines(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        qFatal("cannot open fixture %s", qPrintable(path));
    QList<QByteArray> lines;
    for (const QByteArray &line : f.readAll().split('\n'))
        if (!line.trimmed().isEmpty())
            lines << line;
    return lines;
}

QString kindOf(const AgentEvent &ev)
{
    static const char *const names[] = {"session",    "text",        "thinking", "tool_use", "tool_result",
                                        "permission", "perm_cancel", "mode",     "done",     "error",
                                        "capabilities", "model"};
    static_assert(std::size(names) == std::variant_size_v<AgentEvent>);
    return QLatin1String(names[ev.index()]);
}

// "session text done": event kinds in order, repeated kinds collapsed.
QString signature(const std::vector<AgentEvent> &events)
{
    QStringList kinds;
    for (const AgentEvent &ev : events) {
        const QString k = kindOf(ev);
        if (kinds.isEmpty() || kinds.constLast() != k)
            kinds << k;
    }
    return kinds.join(QLatin1Char(' '));
}

QString joinedText(const std::vector<AgentEvent> &events)
{
    QString text;
    for (const AgentEvent &ev : events)
        if (const auto *t = std::get_if<TextDelta>(&ev))
            text += t->text;
    return text;
}

template <typename T>
const T *first(const std::vector<AgentEvent> &events)
{
    for (const AgentEvent &ev : events)
        if (const auto *e = std::get_if<T>(&ev))
            return e;
    return nullptr;
}

struct Replay {
    std::vector<AgentEvent> events;
    std::vector<ControlResponse> controlResponses;
    QStringList unsupported;
    QString cliVersion;
    int skipped = 0;
};

Replay replay(const QString &name)
{
    Replay r;
    StreamJsonParser parser;
    for (const QByteArray &line : readLines(fixturePath(name, "out"))) {
        ParsedLine p = parser.parseLine(line);
        for (AgentEvent &ev : p.events)
            r.events.push_back(std::move(ev));
        if (p.controlResponse)
            r.controlResponses.push_back(*p.controlResponse);
        if (!p.unsupportedRequestId.isEmpty())
            r.unsupported << p.unsupportedSubtype;
        if (r.cliVersion.isEmpty())
            r.cliVersion = p.cliVersion;
    }
    r.skipped = parser.skippedLines();
    return r;
}

QList<QJsonObject> inputMessages(const QString &name)
{
    QList<QJsonObject> out;
    for (const QByteArray &line : readLines(fixturePath(name, "in")))
        out << QJsonDocument::fromJson(line).object();
    return out;
}

} // namespace

class TestParser : public QObject {
    Q_OBJECT

private slots:
    // --- Recorded sessions ---------------------------------------------------------------

    void fixtures_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("expectedSignature");
        QTest::addColumn<QString>("expectedText");
        QTest::addColumn<QString>("expectedSubtype");

        QTest::newRow("a_text") << "a_text" << "capabilities session text done" << "hello channel" << "success";
        // The model called Read twice; its thinking was hidden (empty deltas, dropped).
        QTest::newRow("b_read") << "b_read" << "capabilities session tool_use tool_result tool_use tool_result text done" << "42"
                                << "success";
        QTest::newRow("c_write_allow") << "c_write_allow" << "capabilities session tool_use permission tool_result text done"
                                       << QString() << "success";
        QTest::newRow("c_write_deny") << "c_write_deny" << "capabilities session tool_use permission tool_result text done"
                                      << "denied." << "success";
        QTest::newRow("d_interrupt") << "d_interrupt" << "capabilities session text done" << QString()
                                     << "error_during_execution";
        QTest::newRow("e_resume") << "e_resume" << "capabilities session text done" << "hello channel" << "success";
        // Milestone 3. g_bash: "always allow" applied the CLI's suggestions, which switched the mode.
        QTest::newRow("g_bash") << "g_bash"
                                << "capabilities session tool_use tool_result permission mode tool_result text done" << QString()
                                << "success";
        QTest::newRow("g_edit") << "g_edit"
                                << "capabilities session tool_use tool_result tool_use permission tool_result text done"
                                << QString() << "success";
        // The subagent's Bash call comes between the Agent call and its result.
        QTest::newRow("h_agent") << "h_agent" << "capabilities session tool_use tool_result text done" << "3" << "success";
        QTest::newRow("i_deny_reason") << "i_deny_reason" << "capabilities session tool_use permission tool_result text done"
                                       << QString() << "success";
        // An interrupt while the prompt was open: the CLI withdrew it.
        QTest::newRow("k_cancel") << "k_cancel" << "capabilities session tool_use permission perm_cancel tool_result done"
                                  << QString() << "error_during_execution";
    }

    void fixtures()
    {
        QFETCH(QString, name);
        QFETCH(QString, expectedSignature);
        QFETCH(QString, expectedText);
        QFETCH(QString, expectedSubtype);

        const Replay r = replay(name);
        QCOMPARE(signature(r.events), expectedSignature);
        if (!expectedText.isEmpty())
            QCOMPARE(joinedText(r.events), expectedText);
        QCOMPARE(r.skipped, 0); // a new message type in a re-recording should be looked at
        QVERIFY(r.unsupported.isEmpty());
        QCOMPARE(r.cliVersion, QStringLiteral("2.1.341"));

        const auto *session = first<SessionStarted>(r.events);
        QVERIFY(session);
        QVERIFY(!session->sessionId.isEmpty());
        QCOMPARE(session->model, QStringLiteral("claude-haiku-5-5"));
        QCOMPARE(session->permissionMode, QStringLiteral("default"));
        QVERIFY(session->tools.contains(QStringLiteral("Write")));
        QVERIFY(!session->slashCommands.isEmpty());

        const auto *done = first<TurnFinished>(r.events);
        QVERIFY(done);
        QCOMPARE(done->subtype, expectedSubtype);
        QCOMPARE(done->sessionId, session->sessionId);
        QVERIFY(done->costUsd > 0.0);

        // Our initialize request got a successful answer.
        QVERIFY(!r.controlResponses.empty());
        QCOMPARE(r.controlResponses.front().requestId, QStringLiteral("canalis_1"));
        QVERIFY(r.controlResponses.front().ok);

        // What we sent: initialize first, then the user message.
        const QList<QJsonObject> in = inputMessages(name);
        QVERIFY(in.size() >= 2);
        QCOMPARE(in[0].value(QLatin1String("type")).toString(), QStringLiteral("control_request"));
        QCOMPARE(in[0].value(QLatin1String("request")).toObject().value(QLatin1String("subtype")).toString(),
                 QStringLiteral("initialize"));
        QCOMPARE(in[1].value(QLatin1String("type")).toString(), QStringLiteral("user"));
    }

    void readToolCall()
    {
        const Replay r = replay(QStringLiteral("b_read"));
        const auto *use = first<ToolUseStarted>(r.events);
        QVERIFY(use);
        QCOMPARE(use->name, QStringLiteral("Read"));
        QVERIFY(use->input.value(QStringLiteral("file_path")).toString().endsWith(QLatin1String("notes.txt")));
        const auto *result = first<ToolResult>(r.events);
        QVERIFY(result);
        QCOMPARE(result->toolUseId, use->toolUseId);
        QVERIFY(!result->isError);
        QVERIFY(result->content.contains(QLatin1String("signal-to-noise: 42")));
    }

    void permission_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("allowed");
        QTest::newRow("allow") << "c_write_allow" << true;
        QTest::newRow("deny") << "c_write_deny" << false;
    }

    void permission()
    {
        QFETCH(QString, name);
        QFETCH(bool, allowed);
        const Replay r = replay(name);
        const auto *use = first<ToolUseStarted>(r.events);
        const auto *perm = first<PermissionRequested>(r.events);
        const auto *result = first<ToolResult>(r.events);
        QVERIFY(use && perm && result);
        QCOMPARE(perm->toolName, QStringLiteral("Write"));
        QCOMPARE(perm->toolUseId, use->toolUseId);
        QCOMPARE(perm->input.value(QStringLiteral("content")).toString(), QStringLiteral("ok"));
        QVERIFY(!perm->requestId.isEmpty());
        QCOMPARE(result->toolUseId, use->toolUseId);
        QCOMPARE(result->isError, !allowed);

        // Our answer went back with the CLI's request id.
        QJsonObject answer;
        for (const QJsonObject &m : inputMessages(name))
            if (m.value(QLatin1String("type")).toString() == QLatin1String("control_response"))
                answer = m.value(QLatin1String("response")).toObject();
        QCOMPARE(answer.value(QLatin1String("request_id")).toString(), perm->requestId);
        const QJsonObject decision = answer.value(QLatin1String("response")).toObject();
        QCOMPARE(decision.value(QLatin1String("behavior")).toString(),
                 allowed ? QStringLiteral("allow") : QStringLiteral("deny"));
        if (allowed)
            QCOMPARE(decision.value(QLatin1String("updatedInput")).toObject().toVariantMap(), perm->input);
        else
            QCOMPARE(result->content, decision.value(QLatin1String("message")).toString());
    }

    void interruptedTurn()
    {
        const Replay r = replay(QStringLiteral("d_interrupt"));
        const QList<QJsonObject> in = inputMessages(QStringLiteral("d_interrupt"));
        QCOMPARE(in.last().value(QLatin1String("request")).toObject().value(QLatin1String("subtype")).toString(),
                 QStringLiteral("interrupt"));
        // Recorded with CLI 2.1.341: no control_response for the interrupt arrived before the
        // result (the spike then closed stdin). Only the initialize answer is in the fixture.
        // Callers must rely on TurnFinished, not on an interrupt ack. See docs/protocol.md.
        QCOMPARE(r.controlResponses.size(), size_t(1));
        QCOMPARE(r.controlResponses.front().requestId, QStringLiteral("canalis_1"));
        // Partial text arrived, but the count never reached the end.
        const QString text = joinedText(r.events);
        QVERIFY(text.startsWith(QLatin1String("1\n2\n3")));
        QVERIFY(!text.contains(QLatin1String("\n5000")));
        // "[Request interrupted by user]" is a user message, not assistant text.
        QVERIFY(!text.contains(QLatin1String("interrupted")));
    }

    void resumedSession()
    {
        const Replay a = replay(QStringLiteral("a_text"));
        const Replay e = replay(QStringLiteral("e_resume"));
        QCOMPARE(first<SessionStarted>(e.events)->sessionId, first<SessionStarted>(a.events)->sessionId);
    }

    // --- Hand-written edge cases ---------------------------------------------------------

    void malformedAndUnknownLinesAreSkipped()
    {
        StreamJsonParser parser;
        QVERIFY(parser.parseLine("not json").events.empty());
        QVERIFY(parser.parseLine("[1,2]").events.empty());
        QVERIFY(parser.parseLine(R"({"type":"from_the_future","x":1})").events.empty());
        QVERIFY(parser.parseLine("   ").events.empty());
        QCOMPARE(parser.skippedLines(), 3);
        // Known but unused types are not counted as skipped.
        parser.parseLine(R"({"type":"system","subtype":"status","status":"requesting"})");
        parser.parseLine(R"({"type":"rate_limit_event","rate_limit_info":{"status":"allowed"}})");
        QCOMPARE(parser.skippedLines(), 3);
    }

    void withoutPartialMessagesTextComesFromAssistant()
    {
        const QByteArray assistant =
            R"({"type":"assistant","message":{"content":[{"type":"thinking","thinking":"hm"},{"type":"text","text":"hi"}]}})";
        const QByteArray delta =
            R"({"type":"stream_event","event":{"type":"content_block_delta","delta":{"type":"text_delta","text":"x"}}})";

        StreamJsonParser full(false);
        QCOMPARE(signature(full.parseLine(assistant).events), QStringLiteral("thinking text"));
        QVERIFY(full.parseLine(delta).events.empty());

        StreamJsonParser partial(true);
        QVERIFY(partial.parseLine(assistant).events.empty());
        QCOMPARE(signature(partial.parseLine(delta).events), QStringLiteral("text"));
    }

    void emptyDeltasAreDropped()
    {
        StreamJsonParser parser;
        QVERIFY(parser
                    .parseLine(R"({"type":"stream_event","event":{"type":"content_block_delta","delta":{"type":"thinking_delta","thinking":"","estimated_tokens":50}}})")
                    .events.empty());
        QVERIFY(parser
                    .parseLine(R"({"type":"stream_event","event":{"type":"content_block_delta","delta":{"type":"text_delta","text":""}}})")
                    .events.empty());
    }

    void toolResultWithBlockContent()
    {
        StreamJsonParser parser;
        const auto events =
            parser
                .parseLine(R"({"type":"user","parent_tool_use_id":"toolu_parent","message":{"content":[{"type":"tool_result","tool_use_id":"t1","is_error":true,"content":[{"type":"text","text":"a"},{"type":"image","source":{}},{"type":"text","text":"b"}]}]}})")
                .events;
        QCOMPARE(events.size(), size_t(1));
        const auto &r = std::get<ToolResult>(events[0]);
        QCOMPARE(r.toolUseId, QStringLiteral("t1"));
        QVERIFY(r.isError);
        QCOMPARE(r.content, QStringLiteral("a\n[image]\nb"));
        QCOMPARE(r.parentToolUseId, QStringLiteral("toolu_parent"));
    }

    void unsupportedControlRequest()
    {
        StreamJsonParser parser;
        const ParsedLine p = parser.parseLine(
            R"({"type":"control_request","request_id":"r9","request":{"subtype":"hook_callback","callback_id":"x"}})");
        QVERIFY(p.events.empty());
        QCOMPARE(p.unsupportedRequestId, QStringLiteral("r9"));
        QCOMPARE(p.unsupportedSubtype, QStringLiteral("hook_callback"));
    }

    void controlResponseErrorAndCancel()
    {
        StreamJsonParser parser;
        const ParsedLine p = parser.parseLine(
            R"({"type":"control_response","response":{"subtype":"error","request_id":"canalis_4","error":"nope"}})");
        QVERIFY(p.controlResponse);
        QVERIFY(!p.controlResponse->ok);
        QCOMPARE(p.controlResponse->error, QStringLiteral("nope"));
        const ParsedLine c = parser.parseLine(R"({"type":"control_cancel_request","request_id":"perm-1"})");
        QCOMPARE(c.cancelledRequestId, QStringLiteral("perm-1"));
    }

    void resultWithErrorsList()
    {
        StreamJsonParser parser;
        const auto events =
            parser
                .parseLine(R"({"type":"result","subtype":"error_max_turns","is_error":true,"errors":["too many turns"],"usage":{"input_tokens":3,"output_tokens":4,"cache_read_input_tokens":5,"cache_creation_input_tokens":6},"total_cost_usd":0.5,"duration_ms":7,"num_turns":2})")
                .events;
        const auto &t = std::get<TurnFinished>(events.at(0));
        QVERIFY(t.isError);
        QCOMPARE(t.resultText, QStringLiteral("too many turns"));
        QCOMPARE(t.usage.inputTokens, 3);
        QCOMPARE(t.usage.outputTokens, 4);
        QCOMPARE(t.usage.cacheReadTokens, 5);
        QCOMPARE(t.usage.cacheCreationTokens, 6);
        QCOMPARE(t.durationMs, 7);
        QCOMPARE(t.numTurns, 2);
    }

    void cliVersion()
    {
        QCOMPARE(CliVersion::parse(QStringLiteral("2.1.341 (Claude Code)")), (CliVersion{2, 1, 341}));
        QCOMPARE(CliVersion::parse(QStringLiteral("v10.0.2-beta")), (CliVersion{10, 0, 2}));
        QVERIFY(!CliVersion::parse(QStringLiteral("unknown")));
        QVERIFY((CliVersion{2, 0, 99}) < kMinimumCliVersion);
        QVERIFY(!((CliVersion{2, 1, 341}) < kMinimumCliVersion));
    }

    void arguments()
    {
        StartOptions o;
        o.resumeSessionId = QStringLiteral("abc");
        o.model = QStringLiteral("haiku");
        o.permissionMode = QStringLiteral("plan");
        const QStringList args = ClaudeCodeBackend::buildArguments(o);
        for (const char *flag : {"-p", "--verbose", "--include-partial-messages"})
            QVERIFY2(args.contains(QLatin1String(flag)), flag);
        auto valueOf = [&](const char *flag) { return args.value(args.indexOf(QLatin1String(flag)) + 1); };
        QCOMPARE(valueOf("--input-format"), QStringLiteral("stream-json"));
        QCOMPARE(valueOf("--output-format"), QStringLiteral("stream-json"));
        QCOMPARE(valueOf("--permission-prompt-tool"), QStringLiteral("stdio"));
        QCOMPARE(valueOf("--resume"), QStringLiteral("abc"));
        QCOMPARE(valueOf("--model"), QStringLiteral("haiku"));
        QCOMPARE(valueOf("--permission-mode"), QStringLiteral("plan"));
        QVERIFY(!ClaudeCodeBackend::buildArguments({}).contains(QLatin1String("--resume")));
        // Bypass is only made available once the user asked for it.
        QVERIFY(!args.contains(QLatin1String("--allow-dangerously-skip-permissions")));
        o.allowBypass = true;
        QVERIFY(ClaudeCodeBackend::buildArguments(o).contains(QLatin1String("--allow-dangerously-skip-permissions")));
        QVERIFY(!ClaudeCodeBackend::buildArguments(o).contains(QLatin1String("--dangerously-skip-permissions")));
    }

    // --- Milestone 3: permissions ----------------------------------------------------------

    void permissionSuggestions()
    {
        // Bash: a rule for the exact command, folder access and accept-edits, as the CLI offered.
        const Replay bash = replay(QStringLiteral("g_bash"));
        const auto *perm = first<PermissionRequested>(bash.events);
        QVERIFY(perm);
        QCOMPARE(perm->toolName, QStringLiteral("Bash"));
        QCOMPARE(perm->suggestions.size(), 3);
        const QStringList label = perm->alwaysAllowLabel.split(u'\n');
        QCOMPARE(label.size(), 3);
        QCOMPARE(label[0], QStringLiteral("Allow Bash(touch made-by-bash.txt) in this project (local settings)"));
        QVERIFY2(label[1].startsWith(QLatin1String("Allow access to /home/user/")) && label[1].endsWith(QLatin1String(" this session")),
                 qPrintable(label[1]));
        QCOMPARE(label[2], QStringLiteral("Allow all edits this session"));

        // Write: just accept-edits.
        const Replay writeReplay = replay(QStringLiteral("c_write_allow"));
        const auto *write = first<PermissionRequested>(writeReplay.events);
        QCOMPARE(write->alwaysAllowLabel, QStringLiteral("Allow all edits this session"));
        QCOMPARE(write->suggestions.size(), 1);
    }

    void describeSuggestions()
    {
        auto describe = [](const char *json) {
            return StreamJsonParser::describeSuggestions(QJsonDocument::fromJson(json).array());
        };
        QCOMPARE(describe("[]"), QString());
        // Deny rules and unknown types are not something "Always allow" should claim to do.
        QCOMPARE(describe(R"([{"type":"addRules","behavior":"deny","rules":[{"toolName":"Bash"}]},{"type":"teleport"}])"),
                 QString());
        QCOMPARE(describe(R"([{"type":"addRules","behavior":"allow","destination":"userSettings","rules":[{"toolName":"WebFetch","ruleContent":"domain:example.com"},{"toolName":"Read"}]}])"),
                 QStringLiteral("Allow WebFetch(domain:example.com), Read in all projects"));
        QCOMPARE(describe(R"([{"type":"setMode","mode":"bypassPermissions","destination":"session"}])"),
                 QStringLiteral("Switch to bypass mode this session"));
    }

    void permissionCancelled()
    {
        const Replay r = replay(QStringLiteral("k_cancel"));
        const auto *perm = first<PermissionRequested>(r.events);
        const auto *cancel = first<PermissionCancelled>(r.events);
        QVERIFY(perm && cancel);
        QCOMPARE(cancel->requestId, perm->requestId);
    }

    void modeEvents()
    {
        StreamJsonParser p;
        auto events = p.parseLine(R"({"type":"system","subtype":"status","permissionMode":"plan","session_id":"s"})").events;
        QCOMPARE(events.size(), size_t(1));
        QCOMPARE(std::get<PermissionModeChanged>(events[0]).mode, QStringLiteral("plan"));
        // The per-request status line has no mode and means nothing to the UI.
        QVERIFY(p.parseLine(R"({"type":"system","subtype":"status","status":"requesting"})").events.empty());
        // g_bash: "always allow" applied setMode acceptEdits.
        const Replay bash = replay(QStringLiteral("g_bash"));
        const auto *mode = first<PermissionModeChanged>(bash.events);
        QVERIFY(mode);
        QCOMPARE(mode->mode, QStringLiteral("acceptEdits"));
    }

    void subagentText()
    {
        // Subagent messages are not streamed, so their whole text blocks count even in partial mode.
        StreamJsonParser p;
        const auto sub = p.parseLine(R"({"type":"assistant","parent_tool_use_id":"toolu_P","message":{"content":[{"type":"text","text":"checking"}]}})").events;
        QCOMPARE(sub.size(), size_t(1));
        QCOMPARE(std::get<TextDelta>(sub[0]).text, QStringLiteral("checking"));
        QCOMPARE(std::get<TextDelta>(sub[0]).parentToolUseId, QStringLiteral("toolu_P"));
        // Top-level text came as stream_event deltas already.
        QVERIFY(p.parseLine(R"({"type":"assistant","parent_tool_use_id":null,"message":{"content":[{"type":"text","text":"x"}]}})").events.empty());

        // h_agent: the subagent's Bash call carries the Agent call as parent.
        const Replay r = replay(QStringLiteral("h_agent"));
        std::vector<const ToolUseStarted *> uses;
        for (const AgentEvent &ev : r.events)
            if (const auto *u = std::get_if<ToolUseStarted>(&ev))
                uses.push_back(u);
        QCOMPARE(uses.size(), size_t(2));
        QCOMPARE(uses[0]->name, QStringLiteral("Agent"));
        QVERIFY(uses[0]->parentToolUseId.isEmpty());
        QCOMPARE(uses[1]->name, QStringLiteral("Bash"));
        QCOMPARE(uses[1]->parentToolUseId, uses[0]->toolUseId);
    }

    void recordedReplies()
    {
        // What the spike wrote back while recording: always-allow and deny-with-reason.
        auto answerOf = [](const QString &name) {
            for (const QJsonObject &m : inputMessages(name))
                if (m.value(QLatin1String("type")).toString() == QLatin1String("control_response"))
                    return m.value(QLatin1String("response")).toObject().value(QLatin1String("response")).toObject();
            return QJsonObject();
        };
        const QJsonObject always = answerOf(QStringLiteral("g_bash"));
        QCOMPARE(always.value(QLatin1String("behavior")).toString(), QStringLiteral("allow"));
        const Replay bash = replay(QStringLiteral("g_bash"));
        const auto *perm = first<PermissionRequested>(bash.events);
        QCOMPARE(always.value(QLatin1String("updatedPermissions")).toArray().toVariantList(), perm->suggestions);

        const QJsonObject denied = answerOf(QStringLiteral("i_deny_reason"));
        QCOMPARE(denied.value(QLatin1String("behavior")).toString(), QStringLiteral("deny"));
        QCOMPARE(denied.value(QLatin1String("message")).toString(), QStringLiteral("Keep that file, it is the test record."));
        // ... and the model got it back word for word as the tool result.
        const Replay deny = replay(QStringLiteral("i_deny_reason"));
        const auto *result = first<ToolResult>(deny.events);
        QVERIFY(result->isError);
        QCOMPARE(result->content, QStringLiteral("Keep that file, it is the test record."));
    }

    void backendAlwaysAllow()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("CANALIS_REPLAY_FIXTURE", fixturePath(QStringLiteral("g_bash"), "out").toLocal8Bit());
        ClaudeCodeBackend backend;
        backend.setProgram(QStringLiteral(CANALIS_REPLAY_CLI));
        backend.setRecordPrefix(dir.filePath(QStringLiteral("rec")));
        QVariantList suggestions;
        QStringList modes;
        connect(&backend, &IAgentBackend::agentEvent, this, [&](const AgentEvent &ev) {
            if (const auto *p = std::get_if<PermissionRequested>(&ev)) {
                suggestions = p->suggestions;
                backend.respondPermission(p->requestId, PermissionReply::allowAlways());
            }
            if (const auto *m = std::get_if<PermissionModeChanged>(&ev))
                modes << m->mode;
            if (std::holds_alternative<TurnFinished>(ev))
                backend.stop();
        });
        QSignalSpy finished(&backend, &IAgentBackend::finished);
        backend.start(StartOptions{});
        backend.send(QStringLiteral("hi"));
        QVERIFY(finished.wait(10000));
        QCOMPARE(modes, QStringList({QStringLiteral("default"), QStringLiteral("acceptEdits")}));

        const QList<QByteArray> written = readLines(dir.filePath(QStringLiteral("rec.in.ndjson")));
        const QJsonObject decision = QJsonDocument::fromJson(written.last())
                                         .object()
                                         .value(QLatin1String("response")).toObject()
                                         .value(QLatin1String("response")).toObject();
        QCOMPARE(decision.value(QLatin1String("behavior")).toString(), QStringLiteral("allow"));
        QCOMPARE(decision.value(QLatin1String("updatedPermissions")).toArray().toVariantList(), suggestions);
        QCOMPARE(decision.value(QLatin1String("updatedInput")).toObject().value(QLatin1String("command")).toString(),
                 QStringLiteral("touch made-by-bash.txt"));
    }

    void backendDenyMessage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("CANALIS_REPLAY_FIXTURE", fixturePath(QStringLiteral("i_deny_reason"), "out").toLocal8Bit());
        ClaudeCodeBackend backend;
        backend.setProgram(QStringLiteral(CANALIS_REPLAY_CLI));
        backend.setRecordPrefix(dir.filePath(QStringLiteral("rec")));
        int answered = 0;
        connect(&backend, &IAgentBackend::agentEvent, this, [&](const AgentEvent &ev) {
            if (const auto *p = std::get_if<PermissionRequested>(&ev)) {
                // Whitespace only counts as no reason; the API refuses empty tool results.
                backend.respondPermission(p->requestId, PermissionReply::deny(answered++ == 0 ? QStringLiteral("  ") : QString()));
            }
            if (std::holds_alternative<TurnFinished>(ev))
                backend.stop();
        });
        QSignalSpy finished(&backend, &IAgentBackend::finished);
        backend.start(StartOptions{});
        backend.send(QStringLiteral("hi"));
        QVERIFY(finished.wait(10000));
        QCOMPARE(answered, 1);
        const QJsonObject decision = QJsonDocument::fromJson(readLines(dir.filePath(QStringLiteral("rec.in.ndjson"))).last())
                                         .object()
                                         .value(QLatin1String("response")).toObject()
                                         .value(QLatin1String("response")).toObject();
        QCOMPARE(decision.value(QLatin1String("behavior")).toString(), QStringLiteral("deny"));
        QCOMPARE(decision.value(QLatin1String("message")).toString(), QStringLiteral("The user denied this tool call."));
        QVERIFY(!decision.contains(QLatin1String("updatedPermissions")));
    }

    // --- Backend end to end, with a fake CLI that replays a fixture -----------------------

    void backendReplay()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qputenv("CANALIS_REPLAY_FIXTURE", fixturePath(QStringLiteral("c_write_allow"), "out").toLocal8Bit());

        ClaudeCodeBackend backend;
        backend.setProgram(QStringLiteral(CANALIS_REPLAY_CLI));
        backend.setRecordPrefix(dir.filePath(QStringLiteral("rec")));
        std::vector<AgentEvent> events;
        connect(&backend, &IAgentBackend::agentEvent, this, [&](const AgentEvent &ev) {
            events.push_back(ev);
            if (const auto *p = std::get_if<PermissionRequested>(&ev))
                backend.respondPermission(p->requestId, PermissionReply::allowOnce());
            if (std::holds_alternative<TurnFinished>(ev))
                backend.stop();
        });
        QSignalSpy finished(&backend, &IAgentBackend::finished);
        backend.start(StartOptions{});
        backend.send(QStringLiteral("hi"));
        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.first().first().toInt(), 0);

        // Same events as the pure parser gives for this fixture.
        // Plus the starting mode, which the backend reads from the initialize response.
        QCOMPARE(signature(events), QStringLiteral("mode capabilities session tool_use permission tool_result text done"));
        QCOMPARE(events.size(), replay(QStringLiteral("c_write_allow")).events.size() + 1);
        QCOMPARE(std::get<PermissionModeChanged>(events.front()).mode, QStringLiteral("default"));

        // What the backend wrote: initialize, user message, permission answer with the input.
        const QList<QByteArray> written = readLines(dir.filePath(QStringLiteral("rec.in.ndjson")));
        QCOMPARE(written.size(), 3);
        const QJsonObject answer = QJsonDocument::fromJson(written[2]).object();
        QCOMPARE(answer.value(QLatin1String("type")).toString(), QStringLiteral("control_response"));
        const QJsonObject decision =
            answer.value(QLatin1String("response")).toObject().value(QLatin1String("response")).toObject();
        QCOMPARE(decision.value(QLatin1String("behavior")).toString(), QStringLiteral("allow"));
        QCOMPARE(decision.value(QLatin1String("updatedInput")).toObject().value(QLatin1String("content")).toString(),
                 QStringLiteral("ok"));
        // The stdout recording is byte-identical to the fixture it replayed.
        QCOMPARE(readLines(dir.filePath(QStringLiteral("rec.out.ndjson"))),
                 readLines(fixturePath(QStringLiteral("c_write_allow"), "out")));
    }

    void backendMissingProgram()
    {
        ClaudeCodeBackend backend;
        backend.setProgram(QStringLiteral("/nonexistent/canalis-no-such-cli"));
        std::vector<AgentEvent> events;
        connect(&backend, &IAgentBackend::agentEvent, this, [&](const AgentEvent &ev) { events.push_back(ev); });
        QSignalSpy finished(&backend, &IAgentBackend::finished);
        backend.start(StartOptions{});
        QVERIFY(finished.count() > 0 || finished.wait(5000));
        QCOMPARE(finished.first().first().toInt(), -1);
        const auto *err = first<Error>(events);
        QVERIFY(err);
        QVERIFY(err->fatal);
        QVERIFY(err->message.contains(QLatin1String("could not start")));
    }
};

QTEST_GUILESS_MAIN(TestParser)
#include "test_parser.moc"
