#include "MarkdownBlockModel.h"

#include "CodeHighlighter.h"

namespace canalis::markdown {

MarkdownBlockModel::MarkdownBlockModel(QObject *parent) : QAbstractListModel(parent) {}

int MarkdownBlockModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_blocks.size());
}

QVariant MarkdownBlockModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return {};
    const Block &b = m_blocks[static_cast<size_t>(index.row())];
    switch (role) {
    case BlockTypeRole:
        return blockTypeName(b.type);
    case HtmlRole:
        return b.html;
    case LevelRole:
        return b.level;
    case LanguageRole:
        return b.language;
    case CodeRole:
        return b.code;
    default:
        return {};
    }
}

QHash<int, QByteArray> MarkdownBlockModel::roleNames() const
{
    return {{BlockTypeRole, "blockType"},
            {HtmlRole, "html"},
            {LevelRole, "level"},
            {LanguageRole, "language"},
            {CodeRole, "code"}};
}

void MarkdownBlockModel::setMarkdown(const QString &markdown)
{
    if (markdown == m_markdown)
        return;
    m_markdown = markdown;
    rebuild(false);
}

void MarkdownBlockModel::setDark(bool dark)
{
    if (dark == m_dark)
        return;
    m_dark = dark;
    rebuild(true);
}

Style MarkdownBlockModel::styleFor(bool dark)
{
    // Ink-and-signal palette; see qml/Theme.qml for the matching UI colours.
    if (dark)
        return Style{QStringLiteral("#7cc0d6"), QStringLiteral("#e0a3b0"), QStringLiteral("#454b53"),
                     QStringLiteral("#9aa0a7")};
    return Style{QStringLiteral("#1f6f8b"), QStringLiteral("#8a3b52"), QStringLiteral("#c9ccd1"),
                 QStringLiteral("#6b7076")};
}

void MarkdownBlockModel::rebuild(bool restyle)
{
    std::vector<Block> next = parse(m_markdown, styleFor(m_dark));

    // Highlight code, reusing the old HTML when the block at the same index has the same code.
    for (size_t i = 0; i < next.size(); ++i) {
        Block &b = next[i];
        if (b.type != BlockType::Code)
            continue;
        if (!restyle && i < m_blocks.size()) {
            const Block &old = m_blocks[i];
            if (old.type == BlockType::Code && old.code == b.code && old.language == b.language) {
                b.html = old.html;
                continue;
            }
        }
        b.html = highlightCode(b.code, b.language, m_dark);
    }

    const size_t common = std::min(next.size(), m_blocks.size());
    for (size_t i = 0; i < common; ++i) {
        if (next[i] == m_blocks[i])
            continue;
        m_blocks[i] = std::move(next[i]);
        const QModelIndex idx = index(static_cast<int>(i));
        emit dataChanged(idx, idx);
    }
    if (next.size() > m_blocks.size()) {
        beginInsertRows({}, static_cast<int>(m_blocks.size()), static_cast<int>(next.size()) - 1);
        for (size_t i = m_blocks.size(); i < next.size(); ++i)
            m_blocks.push_back(std::move(next[i]));
        endInsertRows();
    } else if (next.size() < m_blocks.size()) {
        beginRemoveRows({}, static_cast<int>(next.size()), static_cast<int>(m_blocks.size()) - 1);
        m_blocks.resize(next.size());
        endRemoveRows();
    }
}

} // namespace canalis::markdown
