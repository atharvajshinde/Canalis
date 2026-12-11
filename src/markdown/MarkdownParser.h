// Markdown (GitHub dialect) to a flat list of top-level blocks, using md4c.
// Each non-code block carries a Qt rich-text HTML fragment that a QML TextEdit can show.
// Code blocks carry raw code and language; highlighting happens later (CodeHighlighter).
// Pure: no QObject, no I/O. Raw HTML in the input is escaped, never rendered.
#pragma once

#include <QString>
#include <QStringView>

#include <vector>

namespace canalis::markdown {

enum class BlockType {
    Paragraph,
    Heading, // `level` 1-6
    Code,    // `code`, `language`; `html` empty until highlighted
    Quote,
    List,
    Table,
    Rule,
};

struct Block {
    BlockType type = BlockType::Paragraph;
    int level = 0;
    QString html;
    QString code;
    QString language;

    bool operator==(const Block &) const = default;
};

// Colours the HTML needs inline (Qt rich text has no stylesheet in QML TextEdit).
struct Style {
    QString linkColor = QStringLiteral("#2f6f86");
    QString inlineCodeColor = QStringLiteral("#7a3e48");
    QString tableBorderColor = QStringLiteral("#b8bcc2");
    QString mutedColor = QStringLiteral("#6b7076");

    bool operator==(const Style &) const = default;
};

std::vector<Block> parse(QStringView markdown, const Style &style = {});

// Escape text for Qt rich text (& < > ").
QString escapeHtml(QStringView text);

QString blockTypeName(BlockType type);

} // namespace canalis::markdown
