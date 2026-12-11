// Markdown to blocks (md4c), code highlighting, and the in-place updating block model.
// The streaming tests feed the real text deltas of tests/fixtures/f_markdown.out.ndjson.

#include "backends/claudecode/StreamJsonParser.h"
#include "markdown/CodeHighlighter.h"
#include "markdown/MarkdownBlockModel.h"
#include "markdown/MarkdownParser.h"

#include <QAbstractItemModelTester>
#include <QFile>
#include <QSignalSpy>
#include <QTest>

using namespace canalis;
using namespace canalis::markdown;
using namespace Qt::StringLiterals;

namespace {

// The text deltas of a recorded turn, in order.
QStringList fixtureDeltas(const QString &name)
{
    QFile f(QStringLiteral(CANALIS_FIXTURES_DIR "/") + name + QStringLiteral(".out.ndjson"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("cannot open fixture %s", qPrintable(f.fileName()));
    claudecode::StreamJsonParser parser;
    QStringList deltas;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        for (const AgentEvent &ev : parser.parseLine(line).events) {
            if (const auto *t = std::get_if<TextDelta>(&ev))
                deltas << t->text;
        }
    }
    return deltas;
}

QStringList types(const std::vector<Block> &blocks)
{
    QStringList out;
    for (const Block &b : blocks)
        out << blockTypeName(b.type);
    return out;
}

} // namespace

class TestMarkdown : public QObject {
    Q_OBJECT

private slots:
    void inlineSpans()
    {
        const auto blocks = parse(u"Hello **bold** *it* `code` ~~gone~~ [link](https://example.com)");
        QCOMPARE(blocks.size(), size_t(1));
        const Block &b = blocks[0];
        QCOMPARE(b.type, BlockType::Paragraph);
        QVERIFY(b.html.contains(u"<b>bold</b>"));
        QVERIFY(b.html.contains(u"<i>it</i>"));
        QVERIFY(b.html.contains(u">code</code>"));
        QVERIFY(b.html.contains(u"<s>gone</s>"));
        QVERIFY(b.html.contains(u"<a href=\"https://example.com\""));
        QVERIFY(!b.html.startsWith(u"<p>")); // top-level paragraphs are wrapped by QML, not HTML
    }

    void headingLevel()
    {
        const auto blocks = parse(u"### Three");
        QCOMPARE(blocks.size(), size_t(1));
        QCOMPARE(blocks[0].type, BlockType::Heading);
        QCOMPARE(blocks[0].level, 3);
        QCOMPARE(blocks[0].html, QStringLiteral("Three"));
    }

    void codeBlock()
    {
        const auto blocks = parse(u"```python\nx = 1\nif x < 2:\n    pass\n```\n");
        QCOMPARE(blocks.size(), size_t(1));
        QCOMPARE(blocks[0].type, BlockType::Code);
        QCOMPARE(blocks[0].language, QStringLiteral("python"));
        QCOMPARE(blocks[0].code, QStringLiteral("x = 1\nif x < 2:\n    pass"));
        QVERIFY(blocks[0].html.isEmpty());
    }

    void unclosedFenceWhileStreaming()
    {
        const auto blocks = parse(u"Look:\n\n```sh\necho hi");
        QCOMPARE(types(blocks), QStringList({u"paragraph"_s, u"code"_s}));
        QCOMPARE(blocks[1].code, QStringLiteral("echo hi"));
        QCOMPARE(blocks[1].language, QStringLiteral("sh"));
    }

    void tightListHasNoParagraphs()
    {
        const auto blocks = parse(u"- a\n- b\n  - c\n");
        QCOMPARE(blocks.size(), size_t(1));
        QCOMPARE(blocks[0].type, BlockType::List);
        QCOMPARE(blocks[0].html, QStringLiteral("<ul><li>a</li><li>b<ul><li>c</li></ul></li></ul>"));
    }

    void looseListHasParagraphs()
    {
        const auto blocks = parse(u"- a\n\n- b\n");
        QCOMPARE(blocks.size(), size_t(1));
        QCOMPARE(blocks[0].html, QStringLiteral("<ul><li><p>a</p></li><li><p>b</p></li></ul>"));
    }

    void orderedListStartAndTasks()
    {
        auto blocks = parse(u"3. three\n4. four\n");
        QVERIFY(blocks[0].html.startsWith(u"<ol start=\"3\">"));
        blocks = parse(u"- [ ] open\n- [x] done\n");
        QVERIFY(blocks[0].html.contains(u"\u2610 open"));
        QVERIFY(blocks[0].html.contains(u"\u2611 done"));
    }

    void tableWithAlignment()
    {
        const auto blocks = parse(u"| a | b |\n| :-- | --: |\n| 1 | 2 |\n");
        QCOMPARE(blocks.size(), size_t(1));
        QCOMPARE(blocks[0].type, BlockType::Table);
        const QString &h = blocks[0].html;
        QVERIFY(h.startsWith(u"<table"));
        QVERIFY(h.contains(u"<th align=\"left\">a</th>"));
        QVERIFY(h.contains(u"<td align=\"right\">2</td>"));
    }

    void quoteAndRule()
    {
        const auto blocks = parse(u"> quoted *text*\n\n---\n\nafter");
        QCOMPARE(types(blocks), QStringList({u"quote"_s, u"rule"_s, u"paragraph"_s}));
        QCOMPARE(blocks[0].html, QStringLiteral("<p>quoted <i>text</i></p>"));
    }

    void rawHtmlIsEscaped()
    {
        const auto blocks = parse(u"<script>alert(1)</script>\n\nhi <b>x</b> & <img src=y>");
        for (const Block &b : blocks) {
            QVERIFY2(!b.html.contains(u"<script"), qPrintable(b.html));
            QVERIFY2(!b.html.contains(u"<img"), qPrintable(b.html));
        }
        QVERIFY(blocks.back().html.contains(u"&lt;b&gt;x&lt;/b&gt; &amp;"));
    }

    void linkHrefIsEscaped()
    {
        const auto blocks = parse(u"[x](https://e.com/\"onclick=bad)");
        QVERIFY2(!blocks[0].html.contains(u"\"onclick"), qPrintable(blocks[0].html));
    }

    void fixtureMarkdownBlocks()
    {
        const QString text = fixtureDeltas(u"f_markdown"_s).join(QString());
        const auto blocks = parse(text);
        QCOMPARE(types(blocks), QStringList({u"heading"_s, u"paragraph"_s, u"list"_s, u"list"_s, u"table"_s,
                                             u"quote"_s, u"code"_s}));
        QCOMPARE(blocks[0].level, 2);
        QCOMPARE(blocks[6].language, QStringLiteral("python"));
        QVERIFY(blocks[6].code.startsWith(u"def mean(values):"));
        QVERIFY(blocks[3].html.startsWith(u"<ol>"));
    }

    void everyPrefixParses()
    {
        // Streaming re-parses partial text; no prefix may crash or produce raw tags.
        const QString text = fixtureDeltas(u"f_markdown"_s).join(QString());
        for (qsizetype n = 0; n <= text.size(); ++n) {
            const auto blocks = parse(QStringView(text).left(n));
            for (const Block &b : blocks)
                QVERIFY(!b.html.contains(u"<script"));
        }
    }

    void highlighting()
    {
        const QString html = highlightCode(u"if a < b:\n    pass"_s, u"python"_s, false);
        QVERIFY(html.startsWith(u"<pre"));
        QVERIFY(html.contains(u"&lt;"));
        QVERIFY(!html.contains(u"a < b"));
        if (highlightingAvailable())
            QVERIFY2(html.contains(u"<span style=\"color:"), qPrintable(html));

        // Unknown language: escaped plain text.
        const QString plain = highlightCode(u"<x> & y"_s, u"no-such-language"_s, false);
        QCOMPARE(plain, QStringLiteral("<pre style=\"margin:0\">&lt;x&gt; &amp; y</pre>"));
    }

    void modelUpdatesInPlace()
    {
        MarkdownBlockModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);

        model.setMarkdown(u"first"_s);
        QCOMPARE(model.rowCount(), 1);
        model.setMarkdown(u"first\n\nsec"_s);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(inserted.size(), 2);
        QCOMPARE(changed.size(), 0);

        model.setMarkdown(u"first\n\nsecond"_s);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(changed.at(0).at(0).value<QModelIndex>().row(), 1); // only the changed block
        QCOMPARE(reset.size(), 0);

        // Shrinking removes rows.
        model.setMarkdown(u"first"_s);
        QCOMPARE(model.rowCount(), 1);
    }

    void modelStreamsFixture()
    {
        MarkdownBlockModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QString text;
        for (const QString &delta : fixtureDeltas(u"f_markdown"_s)) {
            text += delta;
            model.setMarkdown(text);
        }
        QCOMPARE(reset.size(), 0);
        QCOMPARE(model.rowCount(), 7);
        const QModelIndex code = model.index(6);
        QCOMPARE(code.data(MarkdownBlockModel::BlockTypeRole).toString(), QStringLiteral("code"));
        QVERIFY(code.data(MarkdownBlockModel::HtmlRole).toString().startsWith(u"<pre"));
        QVERIFY(code.data(MarkdownBlockModel::CodeRole).toString().endsWith(u"print(mean([1, 2, 3, 4]))"));

        // Theme switch re-highlights.
        const QString lightHtml = code.data(MarkdownBlockModel::HtmlRole).toString();
        model.setDark(true);
        if (highlightingAvailable())
            QVERIFY(model.index(6).data(MarkdownBlockModel::HtmlRole).toString() != lightHtml);
    }
};

QTEST_GUILESS_MAIN(TestMarkdown)
#include "test_markdown.moc"
