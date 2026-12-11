// Milestone 4: session transcripts, the history index, and the session manager (process pool,
// resume, fork). Transcripts are real ones from tests/fixtures/history (sanitized) plus small
// hand-written files for shapes the fixtures lack (rewinds, compaction, junk lines).
// No live `claude` calls.

#include "backends/claudecode/ClaudeCodeBackend.h"
#include "backends/claudecode/Transcript.h"
#include "backends/fake/FakeBackend.h"
#include "core/HistoryIndex.h"
#include "core/SessionManager.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace canalis;
using namespace Qt::StringLiterals;

namespace {

constexpr int kTimeoutMs = 5000;
const QString kProject = u"-home-user-Projects-Canalis--scratch-spike-sandbox"_s;
const QString kCwd = u"/home/user/Projects/Canalis/.scratch/spike-sandbox"_s;
// Fixture sessions (see tests/fixtures/README.md).
const QString kResumed = u"485f05c2-cd4f-45dd-b6a5-78afa51cfc92"_s; // a_text, then resumed twice
const QString kBash = u"cec6372d-e6a1-47df-852d-c62a9ced7514"_s;    // g_bash: two parallel Bash calls
const QString kAgent = u"c0d7ba94-c29a-426a-a0fb-91046606f388"_s;   // h_agent: subagent transcript
const QString kInterrupt = u"9ee43334-a086-4ad8-829d-f9e76930a5d6"_s;
const QString kMarkdown = u"f24574e2-ff63-47c5-8093-822d902fa3ae"_s;
const QString kFork = u"f587a3f6-ff0e-46d6-8c33-6838ca0df26e"_s;    // fork of 797f0f02

QString fixtureTranscript(const QString &id)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/history/") + kProject + u'/' + id + u".jsonl"_s;
}

QString fixtureNdjson(const QString &name)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/") + name + QStringLiteral(".out.ndjson");
}

// Copies a folder tree (fixtures are read-only inputs; tests change their copies).
void copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    const QDir src(from);
    for (const QFileInfo &fi : src.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString target = to + u'/' + fi.fileName();
        if (fi.isDir())
            copyTree(fi.absoluteFilePath(), target);
        else
            QFile::copy(fi.absoluteFilePath(), target);
    }
}

QString line(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QJsonObject userRec(const QString &uuid, const QString &parent, const QJsonValue &content, const QString &ts)
{
    return QJsonObject{{u"type"_s, u"user"_s},
                       {u"uuid"_s, uuid},
                       {u"parentUuid"_s, parent.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(parent)},
                       {u"isSidechain"_s, false},
                       {u"cwd"_s, u"/work/demo"_s},
                       {u"timestamp"_s, ts},
                       {u"message"_s, QJsonObject{{u"role"_s, u"user"_s}, {u"content"_s, content}}}};
}

QJsonObject assistantText(const QString &uuid, const QString &parent, const QString &text, const QString &ts)
{
    return QJsonObject{
        {u"type"_s, u"assistant"_s},
        {u"uuid"_s, uuid},
        {u"parentUuid"_s, parent},
        {u"isSidechain"_s, false},
        {u"timestamp"_s, ts},
        {u"message"_s, QJsonObject{{u"role"_s, u"assistant"_s},
                                   {u"model"_s, u"claude-haiku-5-5"_s},
                                   {u"content"_s, QJsonArray{QJsonObject{{u"type"_s, u"text"_s}, {u"text"_s, text}}}}}}};
}

bool writeLines(const QString &path, const QStringList &lines)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    for (const QString &l : lines)
        f.write(l.toUtf8() + '\n');
    return true;
}

QStringList prompts(const Transcript &t)
{
    QStringList out;
    for (const HistoryItem &item : t.items) {
        if (const auto *p = std::get_if<HistoryPrompt>(&item))
            out << p->text;
    }
    return out;
}

QStringList texts(const Transcript &t)
{
    QStringList out;
    for (const HistoryItem &item : t.items) {
        if (const auto *ev = std::get_if<AgentEvent>(&item)) {
            if (const auto *td = std::get_if<TextDelta>(ev))
                out << td->text;
        }
    }
    return out;
}

QStringList markers(const Transcript &t)
{
    QStringList out;
    for (const HistoryItem &item : t.items) {
        if (const auto *m = std::get_if<HistoryMarker>(&item))
            out << m->text;
    }
    return out;
}

// A temp folder inside the build tree (never /tmp: project rule).
std::unique_ptr<QTemporaryDir> tempDir()
{
    QDir().mkpath(QStringLiteral(CANALIS_TEST_TMP));
    auto dir = std::make_unique<QTemporaryDir>(QStringLiteral(CANALIS_TEST_TMP "/history-XXXXXX"));
    return dir;
}

// A history root with the fixture project, and an index over it with a fake trash.
struct IndexHarness {
    IndexHarness()
    {
        tmp = tempDir();
        root = tmp->filePath(u"projects"_s);
        copyTree(QStringLiteral(CANALIS_FIXTURES_DIR "/history"), root);
        trash = tmp->filePath(u"trash"_s);
        QDir().mkpath(trash);
        index = std::make_unique<HistoryIndex>(root, tmp->filePath(u"data/history.sqlite"_s));
        index->setTrashFunction([this](const QString &path) {
            return QFile::rename(path, trash + u'/' + QFileInfo(path).fileName());
        });
        index->refreshNow();
    }
    QString path(const QString &id) const { return root + u'/' + kProject + u'/' + id + u".jsonl"_s; }

    std::unique_ptr<QTemporaryDir> tmp;
    QString root;
    QString trash;
    std::unique_ptr<HistoryIndex> index;
};

// A SessionManager over FakeBackends that replay `fixtures`.
struct ManagerHarness {
    explicit ManagerHarness(const QStringList &fixtures, HistoryIndex *index = nullptr, int delayMs = 0)
    {
        QStringList files;
        for (const QString &n : fixtures)
            files << fixtureNdjson(n);
        manager = std::make_unique<SessionManager>(
            [this, files, delayMs]() -> IAgentBackend * {
                auto *b = new fake::FakeBackend(files);
                b->setLineDelayMs(delayMs);
                backends << b;
                return b;
            },
            StartOptions{.cwd = u"/work"_s}, index);
        manager->setSynchronousLoading(true);
        tester = std::make_unique<QAbstractItemModelTester>(&manager->listModel(),
                                                            QAbstractItemModelTester::FailureReportingMode::QtTest);
    }

    // The FakeBackend of a session (backends are created in session order).
    fake::FakeBackend *backendOf(ChatSession *s) const
    {
        for (fake::FakeBackend *b : backends) {
            if (b->parent() == s)
                return b;
        }
        return nullptr;
    }

    bool sendAndWait(ChatSession *s, const QString &text)
    {
        QSignalSpy done(s, &ChatSession::turnFinished);
        s->send(text);
        return done.wait(kTimeoutMs) || done.count() > 0;
    }

    void settle() { QTest::qWait(20); } // queued list rebuilds

    QList<fake::FakeBackend *> backends;
    std::unique_ptr<SessionManager> manager;
    std::unique_ptr<QAbstractItemModelTester> tester;
};

} // namespace

class TestHistory : public QObject {
    Q_OBJECT

private slots:
    // --- Transcript ---------------------------------------------------------------------------

    void promptTextCleansClientWrappers()
    {
        using claudecode::promptText;
        QCOMPARE(promptText(u"  hello  "_s), u"hello"_s);
        QCOMPARE(promptText(u"<command-name>/color</command-name>\n<command-message>color</command-message>\n"
                            "<command-args>green</command-args>"_s),
                 u"/color green"_s);
        QCOMPARE(promptText(u"<command-name>/clear</command-name><command-args></command-args>"_s), u"/clear"_s);
        QCOMPARE(promptText(u"<bash-input>ls -la</bash-input>"_s), u"! ls -la"_s);
        QVERIFY(promptText(u"<local-command-stdout>done</local-command-stdout>"_s).isEmpty());
        QVERIFY(promptText(u"<bash-stdout>x</bash-stdout><bash-stderr></bash-stderr>"_s).isEmpty());
        QVERIFY(promptText(u"<task-notification><task-id>1</task-id></task-notification>"_s).isEmpty());
        QVERIFY(promptText(u"Caveat: The messages below were generated by the user while running local commands."_s)
                    .isEmpty());
        QCOMPARE(promptText(u"<ide_opened_file>The user opened a.txt</ide_opened_file>Fix the bug"_s), u"Fix the bug"_s);
        QCOMPARE(promptText(u"<system-reminder>x</system-reminder>\n<ide_selection>y</ide_selection> Go"_s), u"Go"_s);
    }

    void encodeProjectDirMatchesCli()
    {
        QCOMPARE(claudecode::encodeProjectDir(u"/home/user/Projects/Canalis/.scratch/spike-sandbox"_s), kProject);
        QCOMPARE(claudecode::encodeProjectDir(u"/home/a/A.R.C"_s), u"-home-a-A-R-C"_s);
    }

    void summarizeResumedSession()
    {
        QString search;
        const SessionSummary s = claudecode::summarizeTranscript(fixtureTranscript(kResumed), &search);
        QCOMPARE(s.sessionId, kResumed);
        QCOMPARE(s.cwd, kCwd);
        QCOMPARE(s.prompts, 3); // the first turn plus two resumes, all in the same file
        QCOMPARE(s.title, u"Reply with exactly: hello channel"_s);
        QCOMPARE(s.firstPrompt, s.title);
        QVERIFY(s.backendTitle.isEmpty());
        QCOMPARE(s.model, u"claude-haiku-5-5"_s);
        QCOMPARE(s.gitBranch, u"main"_s);
        QVERIFY(s.created.isValid() && s.updated > s.created);
        QVERIFY(search.contains(u"resumed"_s) && search.contains(u"again"_s));
        QVERIFY(s.size > 0 && s.mtimeMs > 0);
    }

    void loadResumedSession()
    {
        const Transcript t = claudecode::loadTranscript(fixtureTranscript(kResumed));
        QVERIFY(t.error.isEmpty());
        QCOMPARE(t.sessionId, kResumed);
        QCOMPARE(t.cwd, kCwd);
        QCOMPARE(prompts(t), (QStringList{u"Reply with exactly: hello channel"_s, u"Reply with exactly: resumed"_s,
                                          u"Reply with exactly: again"_s}));
        QCOMPARE(texts(t), (QStringList{u"hello channel"_s, u"resumed"_s, u"again"_s}));
        QCOMPARE(t.branchRecords, t.fileRecords);
        QCOMPARE(t.skippedLines, 0);
    }

    void parallelToolCallsKeepEveryResult()
    {
        // g_bash: two Bash calls in parallel. The CLI chains only one of them; the other call's
        // result hangs off a side branch and must still be shown.
        const Transcript t = claudecode::loadTranscript(fixtureTranscript(kBash));
        QStringList tools;
        QStringList results;
        for (const HistoryItem &item : t.items) {
            if (const auto *ev = std::get_if<AgentEvent>(&item)) {
                if (const auto *u = std::get_if<ToolUseStarted>(ev))
                    tools << u->toolUseId;
                if (const auto *r = std::get_if<ToolResult>(ev))
                    results << r->toolUseId;
            }
        }
        QCOMPARE(tools.size(), 2);
        QCOMPARE(results, tools);
        QCOMPARE(t.branchRecords, t.fileRecords);
    }

    void subagentCallsAreNested()
    {
        const Transcript t = claudecode::loadTranscript(fixtureTranscript(kAgent));
        QString agentId;
        bool nestedBash = false;
        bool nestedText = false;
        for (const HistoryItem &item : t.items) {
            const auto *ev = std::get_if<AgentEvent>(&item);
            if (!ev)
                continue;
            if (const auto *u = std::get_if<ToolUseStarted>(ev)) {
                if (u->name == u"Agent"_s || u->name == u"Task"_s)
                    agentId = u->toolUseId;
                else if (u->name == u"Bash"_s)
                    nestedBash = !agentId.isEmpty() && u->parentToolUseId == agentId;
            }
            if (const auto *td = std::get_if<TextDelta>(ev); td && !td->parentToolUseId.isEmpty())
                nestedText = td->parentToolUseId == agentId;
        }
        QVERIFY(!agentId.isEmpty());
        QVERIFY(nestedBash);
        QVERIFY(nestedText);
    }

    void interruptBecomesMarker()
    {
        const Transcript t = claudecode::loadTranscript(fixtureTranscript(kInterrupt));
        QCOMPARE(prompts(t).size(), 1);
        QCOMPARE(markers(t), QStringList{u"Stopped"_s});
    }

    void forkCopiesHistory()
    {
        const Transcript t = claudecode::loadTranscript(fixtureTranscript(kFork));
        QCOMPARE(prompts(t), (QStringList{u"Reply with exactly: fresh"_s, u"Reply with exactly: forked"_s}));
    }

    void rewindCompactionAndJunk()
    {
        // A conversation that was compacted, then rewound: the user edited their second prompt.
        auto tmp = tempDir();
        const QString path = tmp->filePath(u"p/11111111-2222-3333-4444-555555555555.jsonl"_s);
        QStringList lines{
            line(QJsonObject{{u"type"_s, u"ai-title"_s}, {u"aiTitle"_s, u"Generated title"_s}}),
            line(userRec(u"u1"_s, {}, u"first question"_s, u"2026-12-01T10:00:00.000Z"_s)),
            line(assistantText(u"a1"_s, u"u1"_s, u"first answer"_s, u"2026-12-01T10:00:05.000Z"_s)),
            u"{not json at all"_s,
            line(QJsonObject{{u"type"_s, u"system"_s},
                             {u"subtype"_s, u"compact_boundary"_s},
                             {u"uuid"_s, u"c1"_s},
                             {u"parentUuid"_s, QJsonValue::Null},
                             {u"logicalParentUuid"_s, u"a1"_s}}),
            line([] {
                QJsonObject o = userRec(u"s1"_s, u"c1"_s, u"This session is being continued..."_s,
                                        u"2026-12-01T10:01:00.000Z"_s);
                o.insert(u"isCompactSummary"_s, true);
                return o;
            }()),
            line([] {
                QJsonObject o = userRec(u"m1"_s, u"s1"_s, u"<local-command-caveat>x</local-command-caveat>"_s,
                                        u"2026-12-01T10:01:01.000Z"_s);
                o.insert(u"isMeta"_s, true);
                return o;
            }()),
            line(userRec(u"u2"_s, u"m1"_s, u"second question (old)"_s, u"2026-12-01T10:02:00.000Z"_s)),
            line(assistantText(u"a2"_s, u"u2"_s, u"old answer"_s, u"2026-12-01T10:02:05.000Z"_s)),
            // Rewound: a new second prompt branches from the same parent.
            line(userRec(u"u3"_s, u"m1"_s, u"second question (edited)"_s, u"2026-12-01T10:03:00.000Z"_s)),
            line(assistantText(u"a3"_s, u"u3"_s, u"part one"_s, u"2026-12-01T10:03:05.000Z"_s)),
            line(assistantText(u"a4"_s, u"a3"_s, u"part two"_s, u"2026-12-01T10:03:06.000Z"_s)),
            line(QJsonObject{{u"type"_s, u"custom-title"_s}, {u"customTitle"_s, u"My title"_s}}),
        };
        QVERIFY(writeLines(path, lines));

        const Transcript t = claudecode::loadTranscript(path);
        QCOMPARE(t.skippedLines, 1);
        QCOMPARE(prompts(t), (QStringList{u"first question"_s, u"second question (edited)"_s}));
        QCOMPARE(markers(t), QStringList{u"Conversation compacted"_s});
        // Two text messages in a row get a paragraph break, not run together.
        QCOMPARE(texts(t), (QStringList{u"first answer"_s, u"part one"_s, u"\n\npart two"_s}));
        QCOMPARE(t.fileRecords, 9);
        QCOMPARE(t.branchRecords, 7); // all but u2/a2, the rewound path (s1 and m1 show nothing)

        const SessionSummary s = claudecode::summarizeTranscript(path);
        QCOMPARE(s.title, u"My title"_s); // custom title beats the generated one
        QCOMPARE(s.backendTitle, u"My title"_s);
        QCOMPARE(s.cwd, u"/work/demo"_s);
        QCOMPARE(s.prompts, 3); // every prompt typed, including the rewound one
        QCOMPARE(s.created, QDateTime::fromString(u"2026-12-01T10:00:00.000Z"_s, Qt::ISODateWithMs));
    }

    void emptyTranscriptIsNotListed()
    {
        auto tmp = tempDir();
        const QString path = tmp->filePath(u"p/aaaaaaaa-2222-3333-4444-555555555555.jsonl"_s);
        QJsonObject meta = userRec(u"m1"_s, {}, u"<local-command-caveat>x</local-command-caveat>"_s,
                                   u"2026-12-01T10:00:00.000Z"_s);
        meta.insert(u"isMeta"_s, true);
        QVERIFY(writeLines(path, {line(meta), u""_s}));
        QVERIFY(claudecode::summarizeTranscript(path).sessionId.isEmpty());
        QVERIFY(claudecode::summarizeTranscript(tmp->filePath(u"missing.jsonl"_s)).sessionId.isEmpty());
        const Transcript missing = claudecode::loadTranscript(tmp->filePath(u"missing.jsonl"_s));
        QVERIFY(!missing.error.isEmpty());
        QVERIFY(missing.items.empty());
    }

    // --- HistoryIndex -------------------------------------------------------------------------

    void indexListsAndCaches()
    {
        IndexHarness h;
        QCOMPARE(h.index->sessions().size(), 11);
        QCOMPARE(h.index->lastParsed(), 11);
        for (qsizetype i = 1; i < h.index->sessions().size(); ++i)
            QVERIFY(h.index->sessions().at(i - 1).updated >= h.index->sessions().at(i).updated);
        QVERIFY(h.index->find(kResumed));
        const SessionSummary s = *h.index->find(kResumed); // a copy: scans replace the list
        QCOMPARE(s.prompts, 3);
        QCOMPARE(s.cwd, kCwd);

        // Nothing changed: nothing parsed again.
        h.index->refreshNow();
        QCOMPARE(h.index->lastParsed(), 0);
        QCOMPARE(h.index->sessions().size(), 11);

        // A fresh index over the same database uses the cache too.
        HistoryIndex again(h.root, h.tmp->filePath(u"data/history.sqlite"_s));
        again.refreshNow();
        QCOMPARE(again.lastParsed(), 0);
        QCOMPARE(again.sessions().size(), 11);
        QCOMPARE(again.find(kResumed)->title, s.title);

        // A turn appended in place: only that file is read again.
        const QString path = h.path(kMarkdown);
        QFile f(path);
        QVERIFY(f.open(QIODevice::Append));
        f.write(line(userRec(u"x1"_s, u"zz"_s, u"one more question"_s, u"2030-01-01T00:00:00.000Z"_s)).toUtf8() + '\n');
        f.close();
        h.index->refreshNow();
        QCOMPARE(h.index->lastParsed(), 1);
        QCOMPARE(h.index->find(kMarkdown)->prompts, 2);
        QCOMPARE(h.index->sessions().first().sessionId, kMarkdown); // newest now

        // A file removed: gone from the list and from search.
        QVERIFY(QFile::remove(h.path(kBash)));
        h.index->refreshNow();
        QCOMPARE(h.index->sessions().size(), 10);
        QVERIFY(!h.index->find(kBash));
        QVERIFY(!h.index->search(u"touch"_s).contains(kBash));
    }

    void indexAsyncRefresh()
    {
        IndexHarness h;
        QSignalSpy updated(h.index.get(), &HistoryIndex::updated);
        h.index->refresh();
        h.index->refresh(); // queued behind the first
        QVERIFY(h.index->scanning());
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 2, kTimeoutMs);
        QVERIFY(!h.index->scanning());
        QCOMPARE(h.index->sessions().size(), 11);
    }

    void indexSearch()
    {
        IndexHarness h;
        QVERIFY2(h.index->hasFullTextSearch(), "system SQLite should have FTS5");
        QVERIFY(h.index->search(u""_s).isEmpty());
        QCOMPARE(h.index->search(u"markdown sample"_s).value(0), kMarkdown);
        // Prefix match, and replies are searchable too (the fork's answer is "forked").
        QVERIFY(h.index->search(u"forke"_s).contains(kFork));
        // Every word must match.
        QVERIFY(h.index->search(u"forked hello"_s).isEmpty());
        // Quotes in the query don't break the FTS syntax.
        QVERIFY(h.index->search(u"\"poem"_s).size() >= 1);
    }

    void indexRename()
    {
        IndexHarness h;
        QSignalSpy updated(h.index.get(), &HistoryIndex::updated);
        h.index->setTitle(kResumed, u"  Channel   test  "_s);
        QCOMPARE(updated.count(), 1);
        QCOMPARE(h.index->find(kResumed)->title, u"Channel test"_s);
        QCOMPARE(h.index->search(u"channel test"_s).value(0), kResumed);

        // Kept across restarts (it is the one non-cache table).
        HistoryIndex again(h.root, h.tmp->filePath(u"data/history.sqlite"_s));
        again.refreshNow();
        QCOMPARE(again.find(kResumed)->title, u"Channel test"_s);

        // Empty: back to the backend's title (here the first prompt).
        h.index->setTitle(kResumed, {});
        QCOMPARE(h.index->find(kResumed)->title, u"Reply with exactly: hello channel"_s);
    }

    void indexMoveToTrash()
    {
        IndexHarness h;
        QVERIFY(QFileInfo(h.root + u'/' + kProject + u'/' + kAgent).isDir()); // subagents folder
        QString error;
        QVERIFY(h.index->moveToTrash(kAgent, &error));
        QVERIFY(error.isEmpty());
        QVERIFY(!QFile::exists(h.path(kAgent)));
        QVERIFY(QFile::exists(h.trash + u'/' + kAgent + u".jsonl"_s));
        QVERIFY(QFileInfo(h.trash + u'/' + kAgent).isDir());
        QVERIFY(!h.index->find(kAgent));
        QCOMPARE(h.index->sessions().size(), 10);
        QVERIFY(!h.index->moveToTrash(u"no-such-id"_s, &error));
        QVERIFY(!error.isEmpty());
        // Stays gone after a scan.
        h.index->refreshNow();
        QVERIFY(!h.index->find(kAgent));
    }

    // --- SessionManager -----------------------------------------------------------------------

    void newChatStartsOnFirstMessage()
    {
        ManagerHarness m({u"a_text"_s});
        m.manager->newChat();
        ChatSession *s = m.manager->current();
        QVERIFY(s);
        QCOMPARE(s->cwd(), u"/work"_s);
        QVERIFY(!s->sessionId().isEmpty()); // chosen up front
        QVERIFY(!s->connected());           // no process yet
        QCOMPARE(m.manager->liveCount(), 0);

        // An empty chat is reused, not stacked.
        m.manager->newChat();
        QCOMPARE(m.manager->current(), s);

        QVERIFY(m.sendAndWait(s, u"hi"_s));
        fake::FakeBackend *b = m.backendOf(s);
        QCOMPARE(b->lastOptions().sessionId, s->sessionId()); // --session-id
        QVERIFY(b->lastOptions().resumeSessionId.isEmpty());
        QCOMPARE(m.manager->liveCount(), 1);
        QVERIFY(s->resumable());

        // The new chat shows in the list as "fresh" (not on disk in this test), titled by its prompt.
        m.settle();
        const int row = m.manager->listModel().indexOf(s->sessionId());
        QVERIFY(row >= 0);
        const auto &r = m.manager->listModel().row(row);
        QVERIFY(r.fresh && r.current && r.live);
        QCOMPARE(r.title, u"hi"_s);
        QCOMPARE(r.project, u"work"_s);
    }

    void unusedChatIsDropped()
    {
        ManagerHarness m({u"a_text"_s});
        m.manager->newChat();
        ChatSession *empty = m.manager->current();
        QPointer<ChatSession> guard(empty);
        m.manager->newChat(u"/elsewhere"_s);
        QVERIFY(m.manager->current() != empty);
        QCOMPARE(m.manager->sessions().size(), size_t(1));
        QTRY_VERIFY(guard.isNull());
    }

    void openLoadsHistoryAndResumes()
    {
        IndexHarness h;
        ManagerHarness m({u"a_text"_s}, h.index.get());
        QSignalSpy loaded(m.manager.get(), &SessionManager::historyLoaded);
        m.manager->open(kResumed);
        ChatSession *s = m.manager->current();
        QVERIFY(s);
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(s->sessionId(), kResumed);
        QCOMPARE(s->cwd(), kCwd);
        QCOMPARE(s->title(), u"Reply with exactly: hello channel"_s);
        QCOMPARE(s->model(), u"claude-haiku-5-5"_s);
        QVERIFY(!s->loading());
        QVERIFY(!s->connected());
        const MessageModel &mm = s->messageModel();
        int users = 0;
        for (int i = 0; i < mm.count(); ++i)
            users += mm.item(i).kind == MessageModel::Kind::User ? 1 : 0;
        QCOMPARE(users, 3);
        QCOMPARE(mm.item(mm.count() - 1).text, u"again"_s);

        // Opening it again shows the same chat.
        m.manager->open(kResumed);
        QCOMPARE(m.manager->current(), s);
        QCOMPARE(loaded.count(), 1);

        // The first message resumes it (same ID, no --session-id).
        QVERIFY(m.sendAndWait(s, u"what did you say?"_s));
        fake::FakeBackend *b = m.backendOf(s);
        QCOMPARE(b->lastOptions().resumeSessionId, kResumed);
        QVERIFY(b->lastOptions().sessionId.isEmpty());
        QVERIFY(!b->lastOptions().forkSession);
        QCOMPARE(s->sessionId(), kResumed);
    }

    void openSubagentHistory()
    {
        IndexHarness h;
        ManagerHarness m({u"a_text"_s}, h.index.get());
        m.manager->open(kAgent);
        const MessageModel &mm = m.manager->current()->messageModel();
        int agentRow = -1;
        for (int i = 0; i < mm.count(); ++i) {
            if (mm.item(i).kind == MessageModel::Kind::Tool && mm.item(i).card == u"agent"_s)
                agentRow = i;
        }
        QVERIFY(agentRow >= 0);
        QCOMPARE(mm.item(agentRow).toolStatus, u"done"_s);
        bool bash = false;
        for (const QVariant &c : mm.item(agentRow).children)
            bash = bash || c.toMap().value(u"name"_s).toString() == u"Bash"_s;
        QVERIFY(bash);
    }

    void forkStartsFromCopy()
    {
        IndexHarness h;
        ManagerHarness m({u"a_text"_s}, h.index.get());
        m.manager->fork(kResumed);
        ChatSession *s = m.manager->current();
        QVERIFY(s->sessionId() != kResumed);
        QVERIFY(!s->resumable());
        QVERIFY(s->title().startsWith(u"Fork of "_s));
        QVERIFY(s->messageModel().count() >= 6);

        QVERIFY(m.sendAndWait(s, u"continue"_s));
        fake::FakeBackend *b = m.backendOf(s);
        QCOMPARE(b->lastOptions().resumeSessionId, kResumed);
        QVERIFY(b->lastOptions().forkSession);
        QCOMPARE(b->lastOptions().sessionId, s->sessionId());

        // Later starts resume the fork itself.
        s->shutdown();
        QTRY_VERIFY(!s->connected());
        QVERIFY(m.sendAndWait(s, u"again"_s));
        QCOMPARE(b->lastOptions().resumeSessionId, s->sessionId());
        QVERIFY(!b->lastOptions().forkSession);

        // Forking a chat that is not saved yet is refused with a notice.
        QSignalSpy notice(m.manager.get(), &SessionManager::notice);
        m.manager->fork(u"not-on-disk"_s);
        QCOMPARE(notice.count(), 1);
    }

    void poolStopsLeastRecentlyUsedIdleChat()
    {
        ManagerHarness m({u"a_text"_s});
        m.manager->setMaxLive(2);
        std::vector<ChatSession *> chats;
        for (int i = 0; i < 3; ++i) {
            m.manager->newChat(u"/work/p"_s + QString::number(i));
            chats.push_back(m.manager->current());
            QVERIFY(m.sendAndWait(chats.back(), u"hi"_s));
            QTest::qWait(5); // distinct activity times
        }
        // Third one started: the oldest idle chat was stopped.
        QTRY_VERIFY(!chats[0]->connected());
        QVERIFY(chats[1]->connected());
        QVERIFY(chats[2]->connected());
        QCOMPARE(m.manager->liveCount(), 2);
        // No error row for a pool shutdown.
        for (int i = 0; i < chats[0]->messageModel().count(); ++i)
            QVERIFY(chats[0]->messageModel().item(i).kind != MessageModel::Kind::Error);

        // Writing to it again resumes it transparently, and another idle one makes room.
        QVERIFY(m.sendAndWait(chats[0], u"back"_s));
        QCOMPARE(m.backendOf(chats[0])->lastOptions().resumeSessionId, chats[0]->sessionId());
        QTRY_COMPARE(m.manager->liveCount(), 2);
        QVERIFY(chats[0]->connected());
        QVERIFY(!chats[1]->connected()); // least recently used now
    }

    void poolNeverStopsBusyChats()
    {
        ManagerHarness m({u"f_markdown"_s}, nullptr, 20); // slow replay: turns stay busy
        m.manager->setMaxLive(1);
        m.manager->newChat(u"/work/a"_s);
        ChatSession *a = m.manager->current();
        a->send(u"one"_s);
        QVERIFY(a->busy());
        m.manager->newChat(u"/work/b"_s);
        ChatSession *b = m.manager->current();
        b->send(u"two"_s);
        QTest::qWait(50);
        QVERIFY(a->connected() && a->busy()); // over the limit, but busy chats keep running
        QCOMPARE(m.manager->liveCount(), 2);
        QSignalSpy done(a, &ChatSession::turnFinished);
        QVERIFY(done.wait(kTimeoutMs));
        // Once idle, it is the one to go (b is shown and busy).
        QTRY_VERIFY(!a->connected());
    }

    void idleChatsAreStopped()
    {
        ManagerHarness m({u"a_text"_s});
        m.manager->setIdleTimeoutMs(150);
        m.manager->newChat();
        ChatSession *s = m.manager->current();
        QVERIFY(m.sendAndWait(s, u"hi"_s));
        QVERIFY(s->connected());
        QTRY_VERIFY_WITH_TIMEOUT(!s->connected(), 3000);
        const int rows = s->messageModel().count();
        QVERIFY(m.sendAndWait(s, u"again"_s));
        QCOMPARE(m.backendOf(s)->lastOptions().resumeSessionId, s->sessionId());
        // user + reply + footer, no error row in between
        QCOMPARE(s->messageModel().item(rows).kind, MessageModel::Kind::User);
        QVERIFY(s->messageModel().item(rows + 1).kind != MessageModel::Kind::Error);
    }

    void listGroupsSearchAndCollapse()
    {
        IndexHarness h;
        ManagerHarness m({u"a_text"_s}, h.index.get());
        m.manager->newChat();
        m.settle();
        SessionListModel &list = m.manager->listModel();
        // 11 on disk + the shown new chat.
        QCOMPARE(list.count(), 12);
        // Grouped: rows of one folder are contiguous.
        QStringList seen;
        for (int i = 0; i < list.count(); ++i) {
            const QString cwd = list.row(i).cwd;
            if (seen.isEmpty() || seen.last() != cwd) {
                QVERIFY2(!seen.contains(cwd), "project rows must be contiguous");
                seen << cwd;
            }
        }
        QCOMPARE(seen.size(), 2);
        QCOMPARE(list.row(0).cwd, u"/work"_s); // the new chat is the newest group
        QCOMPARE(list.row(0).title, u"New chat"_s);

        // Search narrows the list and ranks.
        m.manager->setQuery(u"markdown"_s);
        QCOMPARE(list.count(), 1);
        QCOMPARE(list.row(0).sessionId, kMarkdown);
        m.manager->setQuery(u"zzzz-nothing"_s);
        QCOMPARE(list.count(), 0);
        m.manager->setQuery({});
        QCOMPARE(list.count(), 12);

        // Collapsing a project marks its rows.
        m.manager->toggleProject(kCwd);
        m.settle();
        for (int i = 0; i < list.count(); ++i)
            QCOMPARE(list.row(i).collapsed, list.row(i).cwd == kCwd);
        m.manager->toggleProject(kCwd);
        m.settle();
        QVERIFY(!list.row(list.count() - 1).collapsed);

        // Rename shows in the list and on the open chat.
        m.manager->open(kResumed);
        m.manager->rename(kResumed, u"Renamed"_s);
        m.settle();
        QCOMPARE(list.row(list.indexOf(kResumed)).title, u"Renamed"_s);
        QCOMPARE(m.manager->current()->title(), u"Renamed"_s);
        QVERIFY(list.row(list.indexOf(kResumed)).current);
        QCOMPARE(m.manager->titleOf(kResumed), u"Renamed"_s);
    }

    void removeMovesToTrashAndReplacesCurrent()
    {
        IndexHarness h;
        ManagerHarness m({u"a_text"_s}, h.index.get());
        m.manager->open(kInterrupt);
        ChatSession *s = m.manager->current();
        QPointer<ChatSession> guard(s);
        QVERIFY(m.manager->remove(kInterrupt));
        QVERIFY(m.manager->current() != s);
        QCOMPARE(m.manager->current()->cwd(), kCwd); // a new chat in the same folder
        QVERIFY(!h.index->find(kInterrupt));
        QVERIFY(QFile::exists(h.trash + u'/' + kInterrupt + u".jsonl"_s));
        QTRY_VERIFY(guard.isNull());
    }

    void removeRefusedWhileBusy()
    {
        ManagerHarness m({u"f_markdown"_s}, nullptr, 20);
        m.manager->newChat();
        ChatSession *s = m.manager->current();
        s->send(u"go"_s);
        QSignalSpy notice(m.manager.get(), &SessionManager::notice);
        QVERIFY(!m.manager->remove(s->sessionId()));
        QCOMPARE(notice.count(), 1);
        QCOMPARE(m.manager->current(), s);
    }

    void backendArgumentsForSessions()
    {
        using claudecode::ClaudeCodeBackend;
        const auto has = [](const QStringList &args, const QString &flag, const QString &value = {}) {
            const qsizetype i = args.indexOf(flag);
            return i >= 0 && (value.isEmpty() || args.value(i + 1) == value);
        };
        // New chat with a chosen ID.
        QStringList a = ClaudeCodeBackend::buildArguments(StartOptions{.sessionId = u"new-id"_s});
        QVERIFY(has(a, u"--session-id"_s, u"new-id"_s));
        QVERIFY(!has(a, u"--resume"_s));
        // Plain resume: the CLI keeps the ID; --session-id would be refused.
        a = ClaudeCodeBackend::buildArguments(StartOptions{.resumeSessionId = u"old"_s, .sessionId = u"x"_s});
        QVERIFY(has(a, u"--resume"_s, u"old"_s));
        QVERIFY(!has(a, u"--session-id"_s));
        QVERIFY(!has(a, u"--fork-session"_s));
        // Fork into a chosen ID.
        a = ClaudeCodeBackend::buildArguments(
            StartOptions{.resumeSessionId = u"old"_s, .sessionId = u"copy"_s, .forkSession = true});
        QVERIFY(has(a, u"--resume"_s, u"old"_s));
        QVERIFY(has(a, u"--fork-session"_s));
        QVERIFY(has(a, u"--session-id"_s, u"copy"_s));
    }

    void relativeTimes()
    {
        const QDateTime now = QDateTime::fromString(u"2026-12-11T12:00:00Z"_s, Qt::ISODate);
        using L = SessionListModel;
        QCOMPARE(L::relativeTime(now.addSecs(-20), now), u"now"_s);
        QCOMPARE(L::relativeTime(now.addSecs(-5 * 60), now), u"5 min"_s);
        QCOMPARE(L::relativeTime(now.addDays(-400), now), u"6 Nov 2025"_s);
        QVERIFY(L::relativeTime(QDateTime(), now).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestHistory)
#include "test_history.moc"
