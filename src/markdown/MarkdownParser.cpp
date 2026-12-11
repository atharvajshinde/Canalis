#include "MarkdownParser.h"

#include <md4c.h>

#include <QByteArray>

namespace canalis::markdown {

namespace {

QString fromUtf8(const MD_CHAR *text, MD_SIZE size)
{
    return QString::fromUtf8(text, static_cast<qsizetype>(size));
}

QString attribute(const MD_ATTRIBUTE &attr)
{
    return attr.text ? fromUtf8(attr.text, attr.size) : QString();
}

QString alignAttr(MD_ALIGN align)
{
    switch (align) {
    case MD_ALIGN_LEFT:
        return QStringLiteral(" align=\"left\"");
    case MD_ALIGN_CENTER:
        return QStringLiteral(" align=\"center\"");
    case MD_ALIGN_RIGHT:
        return QStringLiteral(" align=\"right\"");
    case MD_ALIGN_DEFAULT:
        break;
    }
    return {};
}

class Builder {
public:
    explicit Builder(const Style &style) : m_style(style) {}

    std::vector<Block> takeBlocks() { return std::move(m_blocks); }

    int enterBlock(MD_BLOCKTYPE type, void *detail)
    {
        if (type == MD_BLOCK_DOC)
            return 0;
        const bool topLevel = m_stack.empty();
        m_stack.push_back(type);
        if (topLevel) {
            m_current = Block{};
            m_html.clear();
            m_current.type = topLevelType(type);
            if (type == MD_BLOCK_H)
                m_current.level = static_cast<int>(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level);
            if (type == MD_BLOCK_CODE) {
                m_current.language = attribute(static_cast<MD_BLOCK_CODE_DETAIL *>(detail)->lang).trimmed();
                return 0;
            }
            // Paragraph, heading and quote are wrapped by the QML delegate, not by HTML tags.
            if (type == MD_BLOCK_P || type == MD_BLOCK_H || type == MD_BLOCK_QUOTE || type == MD_BLOCK_HR)
                return 0;
        }
        openTag(type, detail);
        return 0;
    }

    int leaveBlock(MD_BLOCKTYPE type, void *detail)
    {
        if (type == MD_BLOCK_DOC)
            return 0;
        m_stack.pop_back();
        const bool topLevel = m_stack.empty();
        if (!(topLevel && (type == MD_BLOCK_P || type == MD_BLOCK_H || type == MD_BLOCK_QUOTE
                           || type == MD_BLOCK_HR || type == MD_BLOCK_CODE)))
            closeTag(type, detail);
        if (topLevel) {
            if (m_current.type == BlockType::Code) {
                // md4c ends every code line with a newline; drop the last one.
                if (m_current.code.endsWith(u'\n'))
                    m_current.code.chop(1);
            } else {
                m_current.html = m_html.trimmed();
            }
            m_blocks.push_back(std::move(m_current));
            m_current = Block{};
        }
        return 0;
    }

    int enterSpan(MD_SPANTYPE type, void *detail)
    {
        switch (type) {
        case MD_SPAN_EM:
            m_html += QStringLiteral("<i>");
            break;
        case MD_SPAN_STRONG:
            m_html += QStringLiteral("<b>");
            break;
        case MD_SPAN_DEL:
            m_html += QStringLiteral("<s>");
            break;
        case MD_SPAN_U:
            m_html += QStringLiteral("<u>");
            break;
        case MD_SPAN_CODE:
            m_html += QStringLiteral("<code style=\"color:%1\">").arg(m_style.inlineCodeColor);
            break;
        case MD_SPAN_A: {
            const auto *a = static_cast<MD_SPAN_A_DETAIL *>(detail);
            m_html += QStringLiteral("<a href=\"%1\" style=\"color:%2\">")
                          .arg(escapeHtml(attribute(a->href)), m_style.linkColor);
            break;
        }
        case MD_SPAN_IMG: {
            // Images are not loaded; show the alt text as a link to the source.
            const auto *img = static_cast<MD_SPAN_IMG_DETAIL *>(detail);
            m_html += QStringLiteral("<a href=\"%1\" style=\"color:%2\">[image: ")
                          .arg(escapeHtml(attribute(img->src)), m_style.linkColor);
            break;
        }
        default:
            break;
        }
        return 0;
    }

    int leaveSpan(MD_SPANTYPE type)
    {
        switch (type) {
        case MD_SPAN_EM:
            m_html += QStringLiteral("</i>");
            break;
        case MD_SPAN_STRONG:
            m_html += QStringLiteral("</b>");
            break;
        case MD_SPAN_DEL:
            m_html += QStringLiteral("</s>");
            break;
        case MD_SPAN_U:
            m_html += QStringLiteral("</u>");
            break;
        case MD_SPAN_CODE:
            m_html += QStringLiteral("</code>");
            break;
        case MD_SPAN_A:
            m_html += QStringLiteral("</a>");
            break;
        case MD_SPAN_IMG:
            m_html += QStringLiteral("]</a>");
            break;
        default:
            break;
        }
        return 0;
    }

    int text(MD_TEXTTYPE type, const MD_CHAR *text, MD_SIZE size)
    {
        const QString s = fromUtf8(text, size);
        if (m_current.type == BlockType::Code && m_stack.size() == 1) {
            m_current.code += type == MD_TEXT_NULLCHAR ? QString(QChar(0xFFFD)) : s;
            return 0;
        }
        switch (type) {
        case MD_TEXT_BR:
            m_html += QStringLiteral("<br/>");
            break;
        case MD_TEXT_SOFTBR:
            m_html += u' ';
            break;
        case MD_TEXT_NULLCHAR:
            m_html += QChar(0xFFFD);
            break;
        case MD_TEXT_ENTITY:
            // md4c only reports well-formed entities (&name; &#123; &#x1F;), which Qt understands.
            m_html += s;
            break;
        default:
            m_html += escapeHtml(s);
            break;
        }
        return 0;
    }

private:
    static BlockType topLevelType(MD_BLOCKTYPE type)
    {
        switch (type) {
        case MD_BLOCK_H:
            return BlockType::Heading;
        case MD_BLOCK_CODE:
            return BlockType::Code;
        case MD_BLOCK_QUOTE:
            return BlockType::Quote;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            return BlockType::List;
        case MD_BLOCK_TABLE:
            return BlockType::Table;
        case MD_BLOCK_HR:
            return BlockType::Rule;
        default:
            return BlockType::Paragraph;
        }
    }

    // A paragraph directly inside an item of a tight list gets no <p>, like md4c's own HTML output.
    bool inTightItem() const
    {
        // m_stack.back() is the P itself.
        if (m_stack.size() < 3 || m_stack[m_stack.size() - 2] != MD_BLOCK_LI)
            return false;
        return !m_tight.empty() && m_tight.back();
    }

    void openTag(MD_BLOCKTYPE type, void *detail)
    {
        switch (type) {
        case MD_BLOCK_P:
            if (!inTightItem())
                m_html += QStringLiteral("<p>");
            break;
        case MD_BLOCK_H: {
            const unsigned level = static_cast<MD_BLOCK_H_DETAIL *>(detail)->level;
            m_html += QStringLiteral("<h%1>").arg(level);
            break;
        }
        case MD_BLOCK_QUOTE:
            m_html += QStringLiteral("<blockquote>");
            break;
        case MD_BLOCK_UL:
            m_tight.push_back(static_cast<MD_BLOCK_UL_DETAIL *>(detail)->is_tight != 0);
            m_html += QStringLiteral("<ul>");
            break;
        case MD_BLOCK_OL: {
            const auto *ol = static_cast<MD_BLOCK_OL_DETAIL *>(detail);
            m_tight.push_back(ol->is_tight != 0);
            m_html += ol->start == 1 ? QStringLiteral("<ol>") : QStringLiteral("<ol start=\"%1\">").arg(ol->start);
            break;
        }
        case MD_BLOCK_LI: {
            const auto *li = static_cast<MD_BLOCK_LI_DETAIL *>(detail);
            m_html += QStringLiteral("<li>");
            if (li->is_task)
                m_html += (li->task_mark == ' ') ? QStringLiteral("☐ ") : QStringLiteral("☑ ");
            break;
        }
        case MD_BLOCK_HR:
            m_html += QStringLiteral("<hr/>");
            break;
        case MD_BLOCK_CODE:
            m_html += QStringLiteral("<pre>");
            break;
        case MD_BLOCK_HTML:
            m_html += QStringLiteral("<p>");
            break;
        case MD_BLOCK_TABLE:
            m_html += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"6\" "
                                     "style=\"border-collapse:collapse; border-style:solid; border-color:%1\">")
                          .arg(m_style.tableBorderColor);
            break;
        case MD_BLOCK_THEAD:
        case MD_BLOCK_TBODY:
            break;
        case MD_BLOCK_TR:
            m_html += QStringLiteral("<tr>");
            break;
        case MD_BLOCK_TH:
            m_html += QStringLiteral("<th%1>").arg(alignAttr(static_cast<MD_BLOCK_TD_DETAIL *>(detail)->align));
            break;
        case MD_BLOCK_TD:
            m_html += QStringLiteral("<td%1>").arg(alignAttr(static_cast<MD_BLOCK_TD_DETAIL *>(detail)->align));
            break;
        default:
            // DOC, and footnote/admonition blocks (their md4c flags are off).
            break;
        }
    }

    void closeTag(MD_BLOCKTYPE type, void *detail)
    {
        switch (type) {
        case MD_BLOCK_P:
            // m_stack no longer holds the P, so check the parent directly.
            if (!(!m_stack.empty() && m_stack.back() == MD_BLOCK_LI && !m_tight.empty() && m_tight.back()))
                m_html += QStringLiteral("</p>");
            break;
        case MD_BLOCK_H:
            m_html += QStringLiteral("</h%1>").arg(static_cast<MD_BLOCK_H_DETAIL *>(detail)->level);
            break;
        case MD_BLOCK_QUOTE:
            m_html += QStringLiteral("</blockquote>");
            break;
        case MD_BLOCK_UL:
            m_tight.pop_back();
            m_html += QStringLiteral("</ul>");
            break;
        case MD_BLOCK_OL:
            m_tight.pop_back();
            m_html += QStringLiteral("</ol>");
            break;
        case MD_BLOCK_LI:
            m_html += QStringLiteral("</li>");
            break;
        case MD_BLOCK_CODE:
            m_html += QStringLiteral("</pre>");
            break;
        case MD_BLOCK_HTML:
            m_html += QStringLiteral("</p>");
            break;
        case MD_BLOCK_TABLE:
            m_html += QStringLiteral("</table>");
            break;
        case MD_BLOCK_TR:
            m_html += QStringLiteral("</tr>");
            break;
        case MD_BLOCK_TH:
            m_html += QStringLiteral("</th>");
            break;
        case MD_BLOCK_TD:
            m_html += QStringLiteral("</td>");
            break;
        default:
            break;
        }
    }

    const Style &m_style;
    std::vector<Block> m_blocks;
    std::vector<MD_BLOCKTYPE> m_stack; // open blocks below DOC
    std::vector<bool> m_tight;         // one per open list
    Block m_current;
    QString m_html;
};

} // namespace

std::vector<Block> parse(QStringView markdown, const Style &style)
{
    const QByteArray utf8 = markdown.toUtf8();
    Builder builder(style);

    MD_PARSER parser{};
    parser.abi_version = 0;
    parser.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML;
    parser.enter_block = [](MD_BLOCKTYPE t, void *d, void *u) { return static_cast<Builder *>(u)->enterBlock(t, d); };
    parser.leave_block = [](MD_BLOCKTYPE t, void *d, void *u) { return static_cast<Builder *>(u)->leaveBlock(t, d); };
    parser.enter_span = [](MD_SPANTYPE t, void *d, void *u) { return static_cast<Builder *>(u)->enterSpan(t, d); };
    parser.leave_span = [](MD_SPANTYPE t, void *, void *u) { return static_cast<Builder *>(u)->leaveSpan(t); };
    parser.text = [](MD_TEXTTYPE t, const MD_CHAR *s, MD_SIZE n, void *u) {
        return static_cast<Builder *>(u)->text(t, s, n);
    };

    if (md_parse(utf8.constData(), static_cast<MD_SIZE>(utf8.size()), &parser, &builder) != 0)
        return {Block{BlockType::Paragraph, 0, escapeHtml(markdown), {}, {}}};
    return builder.takeBlocks();
}

QString escapeHtml(QStringView text)
{
    QString out;
    out.reserve(text.size() + text.size() / 8);
    for (QChar c : text) {
        switch (c.unicode()) {
        case '&':
            out += QStringLiteral("&amp;");
            break;
        case '<':
            out += QStringLiteral("&lt;");
            break;
        case '>':
            out += QStringLiteral("&gt;");
            break;
        case '"':
            out += QStringLiteral("&quot;");
            break;
        default:
            out += c;
        }
    }
    return out;
}

QString blockTypeName(BlockType type)
{
    switch (type) {
    case BlockType::Paragraph:
        return QStringLiteral("paragraph");
    case BlockType::Heading:
        return QStringLiteral("heading");
    case BlockType::Code:
        return QStringLiteral("code");
    case BlockType::Quote:
        return QStringLiteral("quote");
    case BlockType::List:
        return QStringLiteral("list");
    case BlockType::Table:
        return QStringLiteral("table");
    case BlockType::Rule:
        return QStringLiteral("rule");
    }
    return {};
}

} // namespace canalis::markdown
