// The blocks of one markdown message, as a list model for a QML Repeater.
// setMarkdown() re-parses and updates only the rows that changed, so a streaming message
// keeps its existing delegates. Highlighted code is cached per block.
#pragma once

#include "MarkdownParser.h"

#include <QAbstractListModel>

#include <vector>

namespace canalis::markdown {

class MarkdownBlockModel final : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles {
        BlockTypeRole = Qt::UserRole + 1, // "paragraph", "heading", "code", "quote", "list", "table", "rule"
        HtmlRole,
        LevelRole,
        LanguageRole,
        CodeRole, // raw code, for Copy
    };

    explicit MarkdownBlockModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setMarkdown(const QString &markdown);
    QString markdown() const { return m_markdown; }

    void setDark(bool dark);
    bool dark() const { return m_dark; }

    const std::vector<Block> &blocks() const { return m_blocks; }

    static Style styleFor(bool dark);

private:
    void rebuild(bool restyle);

    QString m_markdown;
    bool m_dark = false;
    std::vector<Block> m_blocks;
};

} // namespace canalis::markdown
