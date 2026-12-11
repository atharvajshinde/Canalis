// Tool cards without a session: the line diff, tool presentation, and the model's tool rows.

#include "core/LineDiff.h"
#include "core/MessageModel.h"
#include "core/ToolPresentation.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QTest>

using namespace canalis;
using namespace Qt::StringLiterals;

namespace {

// " a|-b|+c|~2 unchanged lines": compact form of a diff for comparisons.
QString shape(const diff::Result &r)
{
    QStringList out;
    for (const diff::Line &l : r.lines) {
        switch (l.kind) {
        case diff::Line::Kind::Context:
            out << u' ' + l.text;
            break;
        case diff::Line::Kind::Added:
            out << u'+' + l.text;
            break;
        case diff::Line::Kind::Removed:
            out << u'-' + l.text;
            break;
        case diff::Line::Kind::Gap:
            out << u'~' + l.text;
            break;
        }
    }
    return out.join(u'|');
}

QString numbered(int from, int to)
{
    QStringList lines;
    for (int i = from; i <= to; ++i)
        lines << QString::number(i);
    return lines.join(u'\n');
}

} // namespace

class TestTools : public QObject {
    Q_OBJECT

private slots:
    void diffBasics()
    {
        QCOMPARE(shape(diff::diffLines(u"a\nb\nc"_s, u"a\nb\nc"_s)), u"~3 unchanged lines"_s);
        QCOMPARE(shape(diff::diffLines(u"a\nb\nc"_s, u"a\nX\nc"_s)), u" a|-b|+X| c"_s);
        QCOMPARE(shape(diff::diffLines({}, u"new\nfile"_s)), u"+new|+file"_s);
        QCOMPARE(shape(diff::diffLines(u"gone"_s, {})), u"-gone"_s);
        // A trailing newline is not an extra line.
        QCOMPARE(shape(diff::diffLines(u"a\n"_s, u"a\nb\n"_s)), u" a|+b"_s);
        // Removals before additions within one changed run.
        QCOMPARE(shape(diff::diffLines(u"x\n1\n2\ny"_s, u"x\n3\n4\ny"_s)), u" x|-1|-2|+3|+4| y"_s);

        const diff::Result r = diff::diffLines(u"a\nb"_s, u"a\nc\nd"_s);
        QCOMPARE(r.added, 2);
        QCOMPARE(r.removed, 1);
        QVERIFY(!r.truncated);
        // Line numbers: old and new.
        QCOMPARE(r.lines[0].oldNo, 1);
        QCOMPARE(r.lines[0].newNo, 1);
        QCOMPARE(r.lines[1].oldNo, 2);
        QCOMPARE(r.lines[1].newNo, 0);
        QCOMPARE(r.lines[3].newNo, 3);
    }

    void diffFoldsContext()
    {
        // Change at line 10 of 20: 3 lines of context each side, the rest folded.
        QString changed = numbered(1, 20);
        changed.replace(u"\n10\n"_s, u"\nTEN\n"_s);
        const diff::Result r = diff::diffLines(numbered(1, 20), changed);
        QCOMPARE(shape(r), u"~6 unchanged lines| 7| 8| 9|-10|+TEN| 11| 12| 13|~7 unchanged lines"_s);
        // A single unchanged line between two changes is kept, not folded.
        const diff::Result near = diff::diffLines(u"a\nb\nc"_s, u"A\nb\nC"_s, 0);
        QCOMPARE(shape(near), u"-a|+A| b|-c|+C"_s);
    }

    void diffLimits()
    {
        const diff::Result cut = diff::addedLines(numbered(1, 50), 10);
        QCOMPARE(int(cut.lines.size()), 10);
        QVERIFY(cut.truncated);
        QCOMPARE(cut.added, 50); // stats count every line

        // Too big for the LCS table: everything removed, then everything added.
        const diff::Result big = diff::diffLines(numbered(1, 2500), numbered(3001, 5500), 3, 0);
        QCOMPARE(big.removed, 2500);
        QCOMPARE(big.added, 2500);
        QCOMPARE(big.lines.front().kind, diff::Line::Kind::Removed);
        QCOMPARE(big.lines.back().kind, diff::Line::Kind::Added);

        diff::Result all = diff::diffLines(u"a"_s, u"b"_s);
        diff::append(all, diff::diffLines(u"c"_s, u"d"_s), u"edit 2"_s);
        QCOMPARE(shape(all), u"-a|+b|~edit 2|-c|+d"_s);

        const QVariantList v = diff::toVariantList(diff::diffLines(u"a"_s, u"b"_s));
        QCOMPARE(v.size(), 2);
        QCOMPARE(v[0].toMap().value(u"kind"_s).toString(), u"-"_s);
        QCOMPARE(v[1].toMap().value(u"text"_s).toString(), u"b"_s);
    }

    void cardKinds()
    {
        QCOMPARE(tools::cardKind(u"Bash"_s), u"bash"_s);
        QCOMPARE(tools::cardKind(u"Read"_s), u"read"_s);
        QCOMPARE(tools::cardKind(u"MultiEdit"_s), u"edit"_s);
        QCOMPARE(tools::cardKind(u"Write"_s), u"write"_s);
        QCOMPARE(tools::cardKind(u"Grep"_s), u"search"_s);
        QCOMPARE(tools::cardKind(u"WebFetch"_s), u"web"_s);
        QCOMPARE(tools::cardKind(u"TodoWrite"_s), u"todo"_s);
        QCOMPARE(tools::cardKind(u"Agent"_s), u"agent"_s);
        QCOMPARE(tools::cardKind(u"Task"_s), u"agent"_s);
        QCOMPARE(tools::cardKind(u"ExitPlanMode"_s), u"plan"_s);
        QCOMPARE(tools::cardKind(u"AskUserQuestion"_s), u"question"_s);
        QCOMPARE(tools::cardKind(u"mcp__github__create_issue"_s), u"generic"_s);
    }

    void summariesAndDetails()
    {
        const QString home = QDir::homePath();
        QCOMPARE(tools::summary(u"Read"_s, {{u"file_path"_s, QString(home + u"/x/y.txt"_s)}}), u"~/x/y.txt"_s);
        QCOMPARE(tools::detail(u"Read"_s, {{u"offset"_s, 10}, {u"limit"_s, 40}}), u"lines 10–49"_s);
        QCOMPARE(tools::detail(u"Read"_s, {{u"limit"_s, 5}}), u"first 5 lines"_s);
        QCOMPARE(tools::detail(u"Bash"_s, {{u"description"_s, u"List files"_s}, {u"run_in_background"_s, true}}),
                 u"List files · in background"_s);
        QCOMPARE(tools::summary(u"Agent"_s, {{u"description"_s, u"Count files"_s}, {u"prompt"_s, u"long..."_s}}),
                 u"Count files"_s);
        QCOMPARE(tools::detail(u"Agent"_s, {{u"subagent_type"_s, u"Explore"_s}}), u"agent: Explore"_s);
        QCOMPARE(tools::summary(u"WebFetch"_s, {{u"url"_s, u"https://example.com/a?b=1"_s}, {u"prompt"_s, u"p"_s}}),
                 u"https://example.com/a?b=1"_s);
        QCOMPARE(tools::detail(u"Grep"_s, {{u"pattern"_s, u"TODO"_s}, {u"path"_s, u"/src"_s}, {u"glob"_s, u"*.cpp"_s}}),
                 u"in /src · files *.cpp"_s);
        QCOMPARE(tools::detail(u"MultiEdit"_s, {{u"edits"_s, QVariantList{QVariantMap{}, QVariantMap{}}}}), u"2 edits"_s);
        QCOMPARE(tools::summary(u"TodoWrite"_s, {{u"todos"_s, QVariantList{QVariantMap{}}}}), u"1 item"_s);
        // Long or multi-line commands are shown whole; short ones only in the summary.
        QCOMPARE(tools::longText(u"Bash"_s, {{u"command"_s, u"ls"_s}}), QString());
        QCOMPARE(tools::longText(u"Bash"_s, {{u"command"_s, u"cd x\nmake"_s}}), u"cd x\nmake"_s);
    }

    void toolDiffs()
    {
        const diff::Result edit = tools::diffFor(u"Edit"_s, {{u"old_string"_s, u"a\nb"_s}, {u"new_string"_s, u"a\nc"_s}});
        QCOMPARE(shape(edit), u" a|-b|+c"_s);
        const diff::Result multi = tools::diffFor(
            u"MultiEdit"_s,
            {{u"edits"_s, QVariantList{QVariantMap{{u"old_string"_s, u"x"_s}, {u"new_string"_s, u"y"_s}},
                                       QVariantMap{{u"old_string"_s, u"p"_s}, {u"new_string"_s, u"q"_s}}}}});
        QCOMPARE(shape(multi), u"-x|+y|~edit 2|-p|+q"_s);
        const diff::Result write = tools::diffFor(u"Write"_s, {{u"content"_s, u"one\ntwo\n"_s}});
        QCOMPARE(shape(write), u"+one|+two"_s);
        QCOMPARE(write.lines[1].newNo, 2);
        QVERIFY(tools::diffFor(u"Bash"_s, {{u"command"_s, u"ls"_s}}).lines.empty());
    }

    void todos()
    {
        const QVariantList todos = tools::todosFor(
            u"TodoWrite"_s,
            {{u"todos"_s, QVariantList{
                              QVariantMap{{u"content"_s, u"Write tests"_s}, {u"status"_s, u"completed"_s}},
                              QVariantMap{{u"content"_s, u"Run tests"_s}, {u"status"_s, u"in_progress"_s},
                                          {u"activeForm"_s, u"Running tests"_s}},
                              QVariantMap{{u"content"_s, u"Ship"_s}, {u"status"_s, u"weird"_s}}}}});
        QCOMPARE(todos.size(), 3);
        QCOMPARE(todos[0].toMap().value(u"status"_s).toString(), u"completed"_s);
        QCOMPARE(todos[1].toMap().value(u"text"_s).toString(), u"Running tests"_s);
        QCOMPARE(todos[2].toMap().value(u"status"_s).toString(), u"pending"_s);
        QVERIFY(tools::todosFor(u"Bash"_s, {}).isEmpty());
    }

    void agentReport()
    {
        const QString raw = u"  <tools-used-before-summary>Bash</tools-used-before-summary>\n  \n[Subagent hand-back] "
                            u"Frame text. The report follows:\n  Line one\n    indented\n\n  Line three\n"
                            u"agentId: abc (use SendMessage)\n<usage>subagent_tokens: 22678\ntool_uses: 2\n"
                            u"duration_ms: 1928</usage>"_s;
        QString note;
        QCOMPARE(tools::cleanOutput(u"Agent"_s, raw, &note), u"Line one\n  indented\n\nLine three"_s);
        QCOMPARE(note, u"2 tool calls · 22.7k tokens · 1.9 s"_s);
        // Unknown shapes and other tools pass through.
        QCOMPARE(tools::cleanOutput(u"Agent"_s, u"plain report"_s), u"plain report"_s);
        QCOMPARE(tools::cleanOutput(u"Bash"_s, raw), raw);
    }

    void modelToolRows()
    {
        MessageModel m;
        QAbstractItemModelTester tester(&m, QAbstractItemModelTester::FailureReportingMode::QtTest);

        m.addTool(ToolUseStarted{u"t1"_s, u"TodoWrite"_s,
                                 {{u"todos"_s, QVariantList{QVariantMap{{u"content"_s, u"A"_s}, {u"status"_s, u"pending"_s}}}}},
                                 {}});
        QCOMPARE(m.index(0).data(MessageModel::CardRole).toString(), u"todo"_s);
        QCOMPARE(m.index(0).data(MessageModel::TodosRole).toList().size(), 1);

        // A generic tool keeps its input for the card.
        m.addTool(ToolUseStarted{u"t2"_s, u"mcp__x__y"_s, {{u"a"_s, 1}}, {}});
        QVERIFY(m.index(1).data(MessageModel::InputTextRole).toString().contains(u"\"a\": 1"));

        // Subagent: text and calls go into the parent's steps; results update them.
        m.addTool(ToolUseStarted{u"ag"_s, u"Agent"_s, {{u"description"_s, u"Look"_s}}, {}});
        m.appendSubagentText(u"ag"_s, u"Looking "_s);
        m.appendSubagentText(u"ag"_s, u"around."_s);
        m.addTool(ToolUseStarted{u"c1"_s, u"Read"_s, {{u"file_path"_s, u"/a"_s}}, u"ag"_s});
        m.addTool(ToolUseStarted{u"c2"_s, u"Bash"_s, {{u"command"_s, u"ls"_s}}, u"ag"_s});
        QCOMPARE(m.rowCount(), 3);
        m.finishTool(ToolResult{u"c1"_s, u"nope"_s, true, u"ag"_s});
        QVariantList steps = m.index(2).data(MessageModel::ChildrenRole).toList();
        QCOMPARE(steps.size(), 3);
        QCOMPARE(steps[0].toMap().value(u"text"_s).toString(), u"Looking around."_s);
        QCOMPARE(steps[1].toMap().value(u"status"_s).toString(), u"error"_s);
        QCOMPARE(steps[1].toMap().value(u"text"_s).toString(), u"nope"_s);
        QCOMPARE(steps[2].toMap().value(u"status"_s).toString(), u"running"_s);

        // A subagent's permission request gets its own row, saying whose it is.
        PermissionRequested p;
        p.requestId = u"req"_s;
        p.toolUseId = u"c2"_s;
        p.toolName = u"Bash"_s;
        p.input = {{u"command"_s, u"ls"_s}};
        m.addPermission(p, {});
        QCOMPARE(m.rowCount(), 4);
        QCOMPARE(m.index(3).data(MessageModel::KindRole).toString(), u"permission"_s);
        QCOMPARE(m.index(3).data(MessageModel::DetailRole).toString(), u"Asked by the subagent “Look”"_s);
        QCOMPARE(m.rowOfRequest(u"req"_s), 3);

        // Turn end: running steps stop, pending prompts are cancelled.
        m.endTurn(u"stopped"_s);
        steps = m.index(2).data(MessageModel::ChildrenRole).toList();
        QCOMPARE(steps[2].toMap().value(u"status"_s).toString(), u"stopped"_s);
        QCOMPARE(m.index(3).data(MessageModel::PermissionStateRole).toString(), u"cancelled"_s);
        QCOMPARE(m.index(0).data(MessageModel::ToolStatusRole).toString(), u"stopped"_s);

        // Expanded state lives in the model.
        QVERIFY(!m.index(1).data(MessageModel::ExpandedRole).toBool());
        m.setExpanded(1, true);
        QVERIFY(m.index(1).data(MessageModel::ExpandedRole).toBool());
        m.setExpanded(99, true); // ignored
    }

    void outputIsCapped()
    {
        MessageModel m;
        m.addTool(ToolUseStarted{u"b"_s, u"Bash"_s, {{u"command"_s, u"seq 5000"_s}}, {}});
        m.finishTool(ToolResult{u"b"_s, numbered(1, 5000) + u'\n', false, {}});
        const QString out = m.index(0).data(MessageModel::ToolOutputRole).toString();
        QCOMPARE(m.index(0).data(MessageModel::OutputLinesRole).toInt(), 5000);
        QVERIFY(out.endsWith(u"… (cut; 5000 lines in total)"));
        QCOMPARE(out.count(u'\n'), MessageModel::kMaxOutputLines);
        QVERIFY(out.size() <= MessageModel::kMaxOutputChars + 40);

        m.addTool(ToolUseStarted{u"s"_s, u"Bash"_s, {{u"command"_s, u"echo hi"_s}}, {}});
        m.finishTool(ToolResult{u"s"_s, u"hi\n"_s, false, {}});
        QCOMPARE(m.index(1).data(MessageModel::ToolOutputRole).toString(), u"hi"_s);
        QCOMPARE(m.index(1).data(MessageModel::OutputLinesRole).toInt(), 1);
    }
};

QTEST_GUILESS_MAIN(TestTools)
#include "test_tools.moc"
