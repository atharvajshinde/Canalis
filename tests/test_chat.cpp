// ChatSession + MessageModel driven by FakeBackend replaying the recorded fixtures.
// No live `claude` calls.

#include "backends/fake/FakeBackend.h"
#include "core/ChatSession.h"

#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QTest>

using namespace canalis;
using namespace Qt::StringLiterals;

namespace {

constexpr int kTurnTimeoutMs = 5000;

QString fixture(const QString &name)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/") + name + QStringLiteral(".out.ndjson");
}

struct Harness {
    explicit Harness(const QStringList &names, int delayMs = 0, const QString &mode = {})
    {
        QStringList files;
        for (const QString &n : names)
            files << fixture(n);
        backend = new fake::FakeBackend(files);
        backend->setLineDelayMs(delayMs);
        session = std::make_unique<ChatSession>(backend, StartOptions{.cwd = u"/work"_s, .permissionMode = mode});
        tester = std::make_unique<QAbstractItemModelTester>(&session->messageModel(),
                                                            QAbstractItemModelTester::FailureReportingMode::QtTest);
        session->start();
    }

    MessageModel &model() { return session->messageModel(); }

    QStringList kinds()
    {
        QStringList out;
        for (int i = 0; i < model().rowCount(); ++i)
            out << model().index(i).data(MessageModel::KindRole).toString();
        return out;
    }

    int rowOf(const QString &kind)
    {
        for (int i = 0; i < model().rowCount(); ++i) {
            if (model().index(i).data(MessageModel::KindRole).toString() == kind)
                return i;
        }
        return -1;
    }

    QVariant at(int row, int role) { return model().index(row).data(role); }

    // The row asking for (or that asked for) permission: a tool card, or a permission row.
    int permissionRow()
    {
        for (int i = 0; i < model().rowCount(); ++i) {
            if (!at(i, MessageModel::PermissionStateRole).toString().isEmpty())
                return i;
        }
        return -1;
    }

    int rowOfTool(const QString &name)
    {
        for (int i = 0; i < model().rowCount(); ++i) {
            if (at(i, MessageModel::KindRole).toString() == u"tool" && at(i, MessageModel::ToolNameRole).toString() == name)
                return i;
        }
        return -1;
    }

    QString requestId() { return at(permissionRow(), MessageModel::RequestIdRole).toString(); }

    fake::FakeBackend *backend = nullptr; // owned by the session
    std::unique_ptr<ChatSession> session;
    std::unique_ptr<QAbstractItemModelTester> tester;
};

// Records permission answers; nothing else.
class StubBackend final : public IAgentBackend {
public:
    void start(const StartOptions &) override {}
    void send(const UserMessage &) override {}
    void interrupt() override {}
    void respondPermission(const QString &requestId, const PermissionReply &reply) override
    {
        replies.append({requestId, reply});
    }
    void setModel(const QString &) override {}
    void setPermissionMode(const QString &) override {}
    void stop() override {}

    QList<std::pair<QString, PermissionReply>> replies;
};

PermissionRequested request(const QString &id, const QString &tool, const QString &label = {})
{
    PermissionRequested r;
    r.requestId = id;
    r.toolName = tool;
    r.alwaysAllowLabel = label;
    if (!label.isEmpty())
        r.suggestions = {QVariantMap{{u"type"_s, u"setMode"_s}, {u"mode"_s, u"acceptEdits"_s}}};
    return r;
}

} // namespace

class TestChat : public QObject {
    Q_OBJECT

private slots:
    void textTurn()
    {
        Harness h({u"a_text"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"  Reply with exactly: hello channel  "_s);
        QVERIFY(h.session->busy());
        QVERIFY(done.wait(kTurnTimeoutMs));
        QVERIFY(!h.session->busy());

        QCOMPARE(h.kinds(), QStringList({u"user"_s, u"assistant"_s, u"turnInfo"_s}));
        QCOMPARE(h.at(0, MessageModel::TextRole).toString(), u"Reply with exactly: hello channel"_s); // trimmed
        QCOMPARE(h.at(1, MessageModel::TextRole).toString(), u"hello channel"_s);
        QVERIFY(!h.at(1, MessageModel::StreamingRole).toBool());
        auto *blocks = qobject_cast<markdown::MarkdownBlockModel *>(h.at(1, MessageModel::BlocksRole).value<QObject *>());
        QVERIFY(blocks);
        QCOMPARE(blocks->rowCount(), 1);
        QCOMPARE(blocks->index(0).data(markdown::MarkdownBlockModel::HtmlRole).toString(), u"hello channel"_s);

        QVERIFY(h.session->model().startsWith(u"claude-"));
        QVERIFY(!h.session->sessionId().isEmpty());
        const QString info = h.at(2, MessageModel::DetailRole).toString();
        QVERIFY2(info.contains(u" out") && info.contains(u"$"), qPrintable(info));
    }

    void toolTurn()
    {
        Harness h({u"b_read"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"read notes.txt"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));

        QCOMPARE(h.kinds(), QStringList({u"user"_s, u"tool"_s, u"tool"_s, u"assistant"_s, u"turnInfo"_s}));
        for (int row : {1, 2}) {
            QCOMPARE(h.at(row, MessageModel::ToolNameRole).toString(), u"Read"_s);
            QCOMPARE(h.at(row, MessageModel::ToolStatusRole).toString(), u"done"_s);
            QVERIFY(h.at(row, MessageModel::ToolSummaryRole).toString().endsWith(u"notes.txt"));
            QVERIFY(h.at(row, MessageModel::ToolOutputRole).toString().contains(u"signal-to-noise: 42"));
            QCOMPARE(h.at(row, MessageModel::CardRole).toString(), u"read"_s);
        }
        QCOMPARE(h.at(3, MessageModel::TextRole).toString(), u"42"_s);
    }

    void permissionPausesUntilAnswered()
    {
        Harness h({u"c_write_allow"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"write out.txt"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        const int row = h.permissionRow();
        // The prompt sits on the Write card itself; there is no separate permission row.
        QCOMPARE(h.at(row, MessageModel::KindRole).toString(), u"tool"_s);
        QCOMPARE(h.rowOf(u"permission"_s), -1);
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"pending"_s);
        QCOMPARE(h.at(row, MessageModel::AlwaysLabelRole).toString(), u"Allow all edits this session"_s);
        QCOMPARE(h.session->pendingPermissions(), 1);
        QCOMPARE(h.at(row, MessageModel::ToolNameRole).toString(), u"Write"_s);
        QVERIFY(h.at(row, MessageModel::ToolSummaryRole).toString().endsWith(u"out.txt"));

        // The replay waits for the answer.
        QVERIFY(!done.wait(300));
        QVERIFY(h.session->busy());

        h.session->respondPermission(h.at(row, MessageModel::RequestIdRole).toString(), true);
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"allowed"_s);
        QCOMPARE(h.session->pendingPermissions(), 0);
        QVERIFY(h.backend->replies().size() == 1 && h.backend->replies()[0].allow && !h.backend->replies()[0].always);
        // A second answer to the same request is ignored.
        h.session->respondPermission(h.at(row, MessageModel::RequestIdRole).toString(), false);
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"allowed"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.kinds().last(), u"turnInfo"_s);
        QCOMPARE(h.backend->replies().size(), 1);
    }

    void permissionDeny()
    {
        Harness h({u"c_write_deny"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"write out2.txt"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        const int row = h.permissionRow();
        h.session->respondPermission(h.at(row, MessageModel::RequestIdRole).toString(), false);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"denied"_s);
        // The recorded denial comes back as an errored tool result.
        const int tool = h.rowOf(u"tool"_s);
        QCOMPARE(h.at(tool, MessageModel::ToolStatusRole).toString(), u"error"_s);
    }

    void stopEndsTurnEarly()
    {
        Harness h({u"f_markdown"_s}, 15);
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"markdown please"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.rowOf(u"assistant"_s) >= 0, kTurnTimeoutMs);
        h.session->stop();
        QVERIFY(h.session->stopping());
        QVERIFY(done.wait(kTurnTimeoutMs));
        QVERIFY(!h.session->busy());
        QVERIFY(!h.session->stopping());

        const QString text = h.at(h.rowOf(u"assistant"_s), MessageModel::TextRole).toString();
        QVERIFY2(!text.contains(u"print(mean"), "the replay should have been cut short");
        QCOMPARE(h.kinds().last(), u"turnInfo"_s);
        QCOMPARE(h.at(h.model().rowCount() - 1, MessageModel::TextRole).toString(), u"Stopped"_s);
        QVERIFY(h.kinds().indexOf(u"error"_s) < 0); // a user stop is not an error
    }

    void stopWhilePermissionPendingCancelsIt()
    {
        Harness h({u"c_write_allow"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"write out.txt"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        h.session->stop();
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.at(h.permissionRow(), MessageModel::PermissionStateRole).toString(), u"cancelled"_s);
        QCOMPARE(h.session->pendingPermissions(), 0);
        QCOMPARE(h.at(h.rowOf(u"tool"_s), MessageModel::ToolStatusRole).toString(), u"stopped"_s);
    }

    // --- Milestone 3 ------------------------------------------------------------------------

    void editCardShowsDiff()
    {
        Harness h({u"g_edit"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"edit the poem"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        const int edit = h.rowOfTool(u"Edit"_s);
        QCOMPARE(h.permissionRow(), edit);
        QCOMPARE(h.at(edit, MessageModel::CardRole).toString(), u"edit"_s);
        QCOMPARE(h.at(edit, MessageModel::DiffStatsRole).toString(), u"+1 \u22121"_s);
        const QVariantList diff = h.at(edit, MessageModel::DiffRole).toList();
        QCOMPARE(diff.size(), 2);
        QCOMPARE(diff[0].toMap().value(u"kind"_s).toString(), u"-"_s);
        QCOMPARE(diff[0].toMap().value(u"text"_s).toString(), u"the noise is loud"_s);
        QCOMPARE(diff[1].toMap().value(u"kind"_s).toString(), u"+"_s);
        QCOMPARE(diff[1].toMap().value(u"text"_s).toString(), u"the signal is clear"_s);

        h.session->respondPermission(h.requestId(), true);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.at(edit, MessageModel::ToolStatusRole).toString(), u"done"_s);
        const int read = h.rowOfTool(u"Read"_s);
        QVERIFY(read >= 0 && read < edit);
        QVERIFY(h.at(read, MessageModel::ToolOutputRole).toString().contains(u"the channel is open"));
        QVERIFY(h.at(read, MessageModel::OutputLinesRole).toInt() >= 3);
    }

    void alwaysAllowUsesBackendRules()
    {
        Harness h({u"g_bash"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"ls and touch"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        const int row = h.permissionRow();
        QVERIFY(h.at(row, MessageModel::AlwaysLabelRole).toString().contains(u"Bash(touch made-by-bash.txt)"));
        QCOMPARE(h.session->permissionMode(), u"default"_s);
        h.session->allowAlways(h.requestId());
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"allowed"_s);
        QCOMPARE(h.backend->replies().size(), 1);
        QVERIFY(h.backend->replies()[0].allow && h.backend->replies()[0].always);
        QVERIFY(done.wait(kTurnTimeoutMs));
        // The recorded CLI applied the setMode suggestion; the session follows it.
        QCOMPARE(h.session->permissionMode(), u"acceptEdits"_s);
        QCOMPARE(h.at(h.rowOfTool(u"Bash"_s), MessageModel::ToolOutputRole).toString(), u"notes.txt\nout.txt\npoem.txt"_s);
    }

    void denyWithReason()
    {
        Harness h({u"i_deny_reason"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"rm out.txt"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        h.session->deny(h.requestId(), u"Keep that file, it is the test record."_s);
        QCOMPARE(h.backend->replies().size(), 1);
        QVERIFY(!h.backend->replies()[0].allow);
        QCOMPARE(h.backend->replies()[0].denyMessage, u"Keep that file, it is the test record."_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        const int row = h.permissionRow();
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"denied"_s);
        QCOMPARE(h.at(row, MessageModel::ToolStatusRole).toString(), u"error"_s);
        QCOMPARE(h.at(row, MessageModel::ToolOutputRole).toString(), u"Keep that file, it is the test record."_s);
        // A shell tool never gets a blanket rule, but the CLI offered a command-specific one.
        QVERIFY(h.at(row, MessageModel::AlwaysLabelRole).toString().contains(u"Bash(rm"));
    }

    void subagentStepsNest()
    {
        Harness h({u"h_agent"_s});
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"count with a subagent"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        // The subagent's Bash call is inside the Agent card, not a row of its own.
        QCOMPARE(h.kinds(), QStringList({u"user"_s, u"tool"_s, u"assistant"_s, u"turnInfo"_s}));
        const int agent = 1;
        QCOMPARE(h.at(agent, MessageModel::ToolNameRole).toString(), u"Agent"_s);
        QCOMPARE(h.at(agent, MessageModel::CardRole).toString(), u"agent"_s);
        QCOMPARE(h.at(agent, MessageModel::ToolSummaryRole).toString(), u"Count .txt files in folder"_s);
        const QVariantList steps = h.at(agent, MessageModel::ChildrenRole).toList();
        QCOMPARE(steps.size(), 1);
        const QVariantMap step = steps[0].toMap();
        QCOMPARE(step.value(u"kind"_s).toString(), u"tool"_s);
        QCOMPARE(step.value(u"name"_s).toString(), u"Bash"_s);
        QCOMPARE(step.value(u"summary"_s).toString(), u"ls *.txt | wc -l"_s);
        QCOMPARE(step.value(u"status"_s).toString(), u"done"_s);
        // The CLI's hand-back frame is stripped to the report; its usage becomes the detail line.
        QCOMPARE(h.at(agent, MessageModel::ToolOutputRole).toString(), u"3"_s);
        QCOMPARE(h.at(agent, MessageModel::ToolDetailRole).toString(),
                 u"agent: general-purpose \u00b7 1 tool call \u00b7 22.7k tokens \u00b7 1.9 s"_s);
    }

    void planApproval()
    {
        Harness h({u"j_plan"_s}, 0, u"plan"_s);
        QTRY_COMPARE(h.session->permissionMode(), u"plan"_s);
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"plan it"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        const int row = h.permissionRow();
        QCOMPARE(h.at(row, MessageModel::ToolNameRole).toString(), u"ExitPlanMode"_s);
        QCOMPARE(h.at(row, MessageModel::CardRole).toString(), u"plan"_s);
        QVERIFY(h.at(row, MessageModel::LongTextRole).toString().contains(u"gain: 3"));
        // Plan approval is never turned into a session rule.
        QVERIFY(!h.at(row, MessageModel::AlwaysLabelRole).toString().contains(u"rest of this session"));
        h.session->deny(h.requestId(), u"Not now, just the plan."_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.at(row, MessageModel::PermissionStateRole).toString(), u"denied"_s);
    }

    void cancelledByBackend()
    {
        Harness h({u"k_cancel"_s});
        bool sawCancel = false;
        connect(h.backend, &IAgentBackend::agentEvent, this, [&](const AgentEvent &ev) {
            sawCancel = sawCancel || std::holds_alternative<PermissionCancelled>(ev);
        });
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"write out3.txt"_s);
        QTRY_VERIFY_WITH_TIMEOUT(h.permissionRow() >= 0, kTurnTimeoutMs);
        QCOMPARE(h.session->pendingPermissions(), 1);
        h.session->stop();
        QVERIFY(done.wait(kTurnTimeoutMs));
        QVERIFY(sawCancel);
        QCOMPARE(h.at(h.permissionRow(), MessageModel::PermissionStateRole).toString(), u"cancelled"_s);
        QCOMPARE(h.session->pendingPermissions(), 0);
        QVERIFY(h.backend->replies().isEmpty()); // a withdrawn request is never answered
    }

    void modeSwitching()
    {
        Harness h({u"a_text"_s});
        QTRY_COMPARE(h.session->permissionMode(), u"default"_s);
        QSignalSpy changed(h.session.get(), &ChatSession::permissionModeChanged);
        h.session->setPermissionMode(u"acceptEdits"_s);
        QCOMPARE(h.session->permissionMode(), u"default"_s); // waits for the backend to confirm
        QTRY_COMPARE(h.session->permissionMode(), u"acceptEdits"_s);
        h.session->setPermissionMode(u"plan"_s);
        QTRY_COMPARE(h.session->permissionMode(), u"plan"_s);
        QCOMPARE(changed.size(), 2);
    }

    void bypassRestartsSession()
    {
        Harness h({u"g_bash"_s});
        // Asked before the backend's start-up mode event arrives: that late event must not win.
        h.session->setPermissionMode(u"bypassPermissions"_s);
        QVERIFY(h.session->restarting());
        QTRY_VERIFY_WITH_TIMEOUT(!h.session->restarting() && h.session->connected(), kTurnTimeoutMs);
        QTRY_COMPARE(h.session->permissionMode(), u"bypassPermissions"_s);
        QVERIFY(h.kinds().indexOf(u"error"_s) < 0); // the restart is not an error

        // In bypass the replay does not stop for the recorded prompt.
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"ls and touch"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.permissionRow(), -1);
        QVERIFY(h.backend->replies().isEmpty());

        // Leaving bypass needs no restart.
        h.session->setPermissionMode(u"default"_s);
        QTRY_COMPARE(h.session->permissionMode(), u"default"_s);
    }

    void bypassRefusedWhileBusy()
    {
        Harness h({u"f_markdown"_s}, 15);
        QTRY_COMPARE(h.session->permissionMode(), u"default"_s);
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"markdown"_s);
        h.session->setPermissionMode(u"bypassPermissions"_s);
        QVERIFY(!h.session->restarting());
        QVERIFY(h.kinds().contains(u"error"_s));
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.session->permissionMode(), u"default"_s);
    }

    void brokerSessionRules()
    {
        StubBackend backend;
        PermissionBroker broker(&backend);

        // No backend rule: the broker remembers the tool for the session.
        const PermissionRequested read1 = request(u"r1"_s, u"Read"_s);
        QCOMPARE(PermissionBroker::alwaysAllowLabel(read1), u"Allow Read for the rest of this session"_s);
        QVERIFY(!broker.offer(read1));
        QCOMPARE(broker.pendingCount(), 1);
        QVERIFY(broker.respond(u"r1"_s, PermissionReply::allowAlways()));
        QCOMPARE(backend.replies.size(), 1);
        QVERIFY(backend.replies[0].second.allow);
        QVERIFY(!backend.replies[0].second.always); // nothing for the backend to apply
        QCOMPARE(broker.sessionRules(), QStringList({u"Read"_s}));
        QVERIFY(broker.offer(request(u"r2"_s, u"Read"_s))); // answered right away
        QCOMPARE(backend.replies.size(), 2);
        QCOMPARE(backend.replies[1].first, u"r2"_s);
        QCOMPARE(broker.pendingCount(), 0);

        // With backend rules: passed through, no app-side rule.
        QVERIFY(!broker.offer(request(u"w1"_s, u"Write"_s, u"Allow all edits this session"_s)));
        QVERIFY(broker.respond(u"w1"_s, PermissionReply::allowAlways()));
        QVERIFY(backend.replies.last().second.always);
        QVERIFY(!broker.sessionRules().contains(u"Write"_s));

        // Shell tools: no blanket rule, so no button without a backend rule.
        const PermissionRequested bash = request(u"b1"_s, u"Bash"_s);
        QCOMPARE(PermissionBroker::alwaysAllowLabel(bash), QString());
        QVERIFY(!broker.offer(bash));
        QVERIFY(broker.respond(u"b1"_s, PermissionReply::allowAlways()));
        QVERIFY(!broker.sessionRules().contains(u"Bash"_s));
        QCOMPARE(PermissionBroker::alwaysAllowLabel(request(u"p"_s, u"ExitPlanMode"_s)), QString());

        // Cancel and drop.
        QVERIFY(!broker.offer(request(u"c1"_s, u"Write"_s)));
        QVERIFY(!broker.cancel(u"nope"_s));
        QVERIFY(broker.cancel(u"c1"_s));
        QVERIFY(!broker.respond(u"c1"_s, PermissionReply::allowOnce()));
        QVERIFY(!broker.offer(request(u"d1"_s, u"Write"_s)));
        QVERIFY(!broker.offer(request(u"d2"_s, u"Edit"_s)));
        QStringList dropped = broker.dropAll();
        dropped.sort();
        QCOMPARE(dropped, QStringList({u"d1"_s, u"d2"_s}));
        QCOMPARE(broker.pendingCount(), 0);
    }

    void sendWhileBusyIsIgnored()
    {
        Harness h({u"a_text"_s}, 10);
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"one"_s);
        h.session->send(u"two"_s);
        h.session->send(u"   "_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.kinds().count(u"user"_s), 1);
    }

    void turnsCycleThroughFixtures()
    {
        Harness h({u"a_text"_s, u"e_resume"_s});
        QCOMPARE(h.backend->turnCount(), 2);
        QSignalSpy done(h.session.get(), &ChatSession::turnFinished);
        h.session->send(u"first"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        h.session->send(u"second"_s);
        QVERIFY(done.wait(kTurnTimeoutMs));
        QCOMPARE(h.kinds(), QStringList({u"user"_s, u"assistant"_s, u"turnInfo"_s, u"user"_s, u"assistant"_s,
                                         u"turnInfo"_s}));
        QCOMPARE(h.at(4, MessageModel::TextRole).toString(), u"hello channel"_s);
    }

    void backendFailureShowsError()
    {
        auto *backend = new fake::FakeBackend({fixture(u"does_not_exist"_s)});
        ChatSession session(backend, StartOptions{});
        QSignalSpy connected(&session, &ChatSession::connectedChanged);
        session.start();
        QTRY_VERIFY_WITH_TIMEOUT(!session.connected(), kTurnTimeoutMs);
        MessageModel &m = session.messageModel();
        QVERIFY(m.rowCount() >= 1);
        QCOMPARE(m.index(0).data(MessageModel::KindRole).toString(), u"error"_s);
        QVERIFY(m.index(0).data(MessageModel::TextRole).toString().contains(u"cannot read fixture"));
    }

    void streamingIsCoalesced()
    {
        MessageModel m;
        QSignalSpy changed(&m, &QAbstractItemModel::dataChanged);
        m.appendAssistantText(u"Hel"_s);
        for (int i = 0; i < 50; ++i)
            m.appendAssistantText(u"l"_s);
        QCOMPARE(changed.size(), 0); // nothing re-parsed yet
        QTRY_COMPARE(changed.size(), 1);
        auto *blocks = qobject_cast<markdown::MarkdownBlockModel *>(m.index(0).data(MessageModel::BlocksRole).value<QObject *>());
        QCOMPARE(blocks->markdown().size(), 53);
    }

    void formatting()
    {
        QCOMPARE(ChatSession::formatTokens(999), u"999"_s);
        QCOMPARE(ChatSession::formatTokens(1500), u"1.5k"_s);
        QCOMPARE(ChatSession::formatTokens(13907), u"14k"_s);
        QCOMPARE(ChatSession::formatTokens(2500000), u"2.5M"_s);

        TurnFinished tf;
        tf.durationMs = 1471;
        tf.usage.outputTokens = 210;
        tf.usage.inputTokens = 2;
        tf.usage.cacheCreationTokens = 11348;
        tf.usage.cacheReadTokens = 13907;
        tf.costUsd = 0.002514;
        QCOMPARE(ChatSession::formatTurnInfo(tf), u"1.5 s · 210 out · 11k in · 14k cached · $0.0025"_s);
    }

    void toolSummaries()
    {
        QCOMPARE(MessageModel::summarizeToolInput(u"Bash"_s, {{u"command"_s, u"ls -la\nsecond line"_s}}), u"ls -la"_s);
        QCOMPARE(MessageModel::summarizeToolInput(u"Grep"_s, {{u"pattern"_s, u"TODO"_s}}), u"TODO"_s);
        QCOMPARE(MessageModel::summarizeToolInput(u"X"_s, {}), QString());
        const QString longCmd(400, u'x');
        QCOMPARE(MessageModel::summarizeToolInput(u"Bash"_s, {{u"command"_s, longCmd}}).size(), 160);
    }
};

QTEST_GUILESS_MAIN(TestChat)
#include "test_chat.moc"
