#include "CodeHighlighter.h"

#include "MarkdownParser.h"

#ifdef CANALIS_HAVE_KSYNTAX
#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>
#include <QColor>
#endif

#include <QHash>
#include <QStringList>

namespace canalis::markdown {

namespace {

QString wrapPre(const QString &body)
{
    return QStringLiteral("<pre style=\"margin:0\">") + body + QStringLiteral("</pre>");
}

#ifdef CANALIS_HAVE_KSYNTAX

namespace ksh = KSyntaxHighlighting;

ksh::Repository &repository()
{
    // Loading the definitions takes a while; do it once per process.
    static ksh::Repository repo;
    return repo;
}

ksh::Definition definitionFor(const QString &language)
{
    if (language.isEmpty())
        return {};
    // Fence info can carry more than the name ("python title=x"); use the first word.
    const QString name = language.section(u' ', 0, 0);
    ksh::Repository &repo = repository();
    ksh::Definition def = repo.definitionForName(name);
    if (!def.isValid())
        def = repo.definitionForFileName(QStringLiteral("file.") + name);
    if (!def.isValid()) {
        static const QHash<QString, QString> aliases{
            {QStringLiteral("sh"), QStringLiteral("Bash")},
            {QStringLiteral("shell"), QStringLiteral("Bash")},
            {QStringLiteral("console"), QStringLiteral("Bash")},
            {QStringLiteral("cpp"), QStringLiteral("C++")},
            {QStringLiteral("js"), QStringLiteral("JavaScript")},
            {QStringLiteral("ts"), QStringLiteral("TypeScript")},
            {QStringLiteral("py"), QStringLiteral("Python")},
            {QStringLiteral("rs"), QStringLiteral("Rust")},
            {QStringLiteral("yml"), QStringLiteral("YAML")},
        };
        const auto it = aliases.constFind(name.toLower());
        if (it != aliases.cend())
            def = repo.definitionForName(*it);
    }
    return def;
}

class HtmlLineHighlighter final : public ksh::AbstractHighlighter {
public:
    QString highlight(const QString &code)
    {
        QString out;
        ksh::State state;
        const QStringList lines = code.split(u'\n');
        for (qsizetype i = 0; i < lines.size(); ++i) {
            m_line = lines[i];
            m_out.clear();
            state = highlightLine(m_line, state);
            out += m_out;
            if (i + 1 < lines.size())
                out += u'\n';
        }
        return out;
    }

protected:
    void applyFormat(int offset, int length, const ksh::Format &format) override
    {
        const QString text = escapeHtml(QStringView(m_line).mid(offset, length));
        if (format.isDefaultTextStyle(theme())) {
            m_out += text;
            return;
        }
        QString style;
        if (format.hasTextColor(theme()))
            style += QStringLiteral("color:") + format.textColor(theme()).name() + u';';
        if (format.isBold(theme()))
            style += QStringLiteral("font-weight:bold;");
        if (format.isItalic(theme()))
            style += QStringLiteral("font-style:italic;");
        if (style.isEmpty())
            m_out += text;
        else
            m_out += QStringLiteral("<span style=\"") + style + QStringLiteral("\">") + text + QStringLiteral("</span>");
    }

private:
    QString m_line;
    QString m_out;
};

#endif

} // namespace

QString highlightCode(const QString &code, const QString &language, bool dark)
{
#ifdef CANALIS_HAVE_KSYNTAX
    const ksh::Definition def = definitionFor(language);
    if (def.isValid()) {
        HtmlLineHighlighter h;
        h.setDefinition(def);
        h.setTheme(repository().defaultTheme(dark ? ksh::Repository::DarkTheme : ksh::Repository::LightTheme));
        return wrapPre(h.highlight(code));
    }
#else
    Q_UNUSED(language)
    Q_UNUSED(dark)
#endif
    return wrapPre(escapeHtml(code));
}

bool highlightingAvailable()
{
#ifdef CANALIS_HAVE_KSYNTAX
    return true;
#else
    return false;
#endif
}

} // namespace canalis::markdown
