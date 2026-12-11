#include "DesktopTheme.h"

#include "AppUtil.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QStyleHints>

namespace canalis::app {

namespace {

QString g_kdeGlobalsPath;

// a + (b - a) * t, per channel.
QColor mix(const QColor &a, const QColor &b, qreal t)
{
    return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t),
                            float(a.greenF() + (b.greenF() - a.greenF()) * t),
                            float(a.blueF() + (b.blueF() - a.blueF()) * t), 1.0f);
}

bool isDark(const QColor &c)
{
    // Relative luminance, rough: good enough to tell a dark scheme from a light one.
    return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF() < 0.5;
}

QColor parseRgb(QStringView value)
{
    const auto parts = value.split(u',');
    if (parts.size() < 3)
        return {};
    bool ok[3] = {};
    const int r = parts[0].trimmed().toInt(&ok[0]);
    const int g = parts[1].trimmed().toInt(&ok[1]);
    const int b = parts[2].trimmed().toInt(&ok[2]);
    if (!ok[0] || !ok[1] || !ok[2])
        return {};
    return QColor(r, g, b);
}

} // namespace

DesktopTheme::DesktopTheme(QObject *parent)
    : QObject(parent)
{
    if (QCoreApplication *app = QCoreApplication::instance())
        app->installEventFilter(this);
    if (auto *gui = qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
        connect(gui->styleHints(), &QStyleHints::colorSchemeChanged, this, &DesktopTheme::reload);
    reload();
}

void DesktopTheme::setKdeGlobalsPath(const QString &path)
{
    g_kdeGlobalsPath = path;
}

DesktopTheme::StatusColors DesktopTheme::readKdeGlobals(const QString &path)
{
    StatusColors out;
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    bool inView = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith(u'[')) {
            inView = line == u"[Colors:View]";
            continue;
        }
        if (!inView)
            continue;
        const qsizetype eq = line.indexOf(u'=');
        if (eq < 0)
            continue;
        const QStringView key = QStringView(line).left(eq).trimmed();
        const QStringView value = QStringView(line).mid(eq + 1);
        if (key == u"ForegroundNegative")
            out.negative = parseRgb(value);
        else if (key == u"ForegroundPositive")
            out.positive = parseRgb(value);
        else if (key == u"ForegroundNeutral")
            out.neutral = parseRgb(value);
        else if (key == u"DecorationFocus")
            out.focus = parseRgb(value);
    }
    return out;
}

void DesktopTheme::reload()
{
    const QString override = AppUtil::themeOverride();
    if (!override.isEmpty()) {
        fixed(override == u"dark");
    } else {
        const QString path = !g_kdeGlobalsPath.isEmpty()
            ? g_kdeGlobalsPath
            : QStandardPaths::locate(QStandardPaths::GenericConfigLocation, QStringLiteral("kdeglobals"));
        fromPalette(QGuiApplication::palette(), readKdeGlobals(path));
    }
    emit changed();
}

bool DesktopTheme::eventFilter(QObject *watched, QEvent *event)
{
    // Plasma's platform theme re-reads the scheme and sets a new application palette.
    if (event->type() == QEvent::ApplicationPaletteChange && watched == QCoreApplication::instance())
        reload();
    return QObject::eventFilter(watched, event);
}

void DesktopTheme::fromPalette(const QPalette &p, const StatusColors &status)
{
    m_source = QStringLiteral("desktop");
    const QColor base = p.color(QPalette::Active, QPalette::Base);
    const QColor window = p.color(QPalette::Active, QPalette::Window);
    m_dark = isDark(base);

    // Same roles a KDE app uses: views on Base, panels on Window, frames as a step towards the text.
    m_bg = base;
    m_sidebar = window;
    m_text = p.color(QPalette::Active, QPalette::Text);
    m_muted = p.color(QPalette::Active, QPalette::PlaceholderText);
    m_surface = p.color(QPalette::Active, QPalette::AlternateBase);
    if (m_surface == base) // Some schemes leave it equal; a card still needs to stand off the view.
        m_surface = mix(base, m_text, 0.04);
    m_button = p.color(QPalette::Active, QPalette::Button);
    // Your messages sit on the panel colour, as KDE apps set off a block from a view.
    m_userBubble = window == base ? mix(base, m_text, 0.08) : window;
    m_codeBg = window == base ? mix(base, m_text, 0.06) : window;
    m_border = mix(window, m_text, 0.2);
    m_accent = p.color(QPalette::Active, QPalette::Accent);
    m_accentText = p.color(QPalette::Active, QPalette::HighlightedText);
    m_selection = p.color(QPalette::Active, QPalette::Highlight);
    m_selectedText = m_accentText;
    m_link = p.color(QPalette::Active, QPalette::Link);
    m_focus = status.focus.isValid() ? status.focus : m_accent;

    // Status colours: the scheme's own if it has them (KDE), else Breeze's defaults.
    m_danger = status.negative.isValid() ? status.negative : QColor(0xda, 0x44, 0x53);
    m_success = status.positive.isValid() ? status.positive : QColor(0x27, 0xae, 0x60);
    m_warning = status.neutral.isValid() ? status.neutral : QColor(0xf6, 0x74, 0x00);
    m_diffAddBg = mix(base, m_success, m_dark ? 0.16 : 0.12);
    m_diffDelBg = mix(base, m_danger, m_dark ? 0.16 : 0.12);

    m_rowHover = mix(window, m_text, 0.06);
    m_rowCurrent = mix(window, m_selection, 0.45);
}

void DesktopTheme::fixed(bool dark)
{
    // The original Canalis palettes: only for --theme (tests, screenshots that must not vary by machine).
    m_source = dark ? QStringLiteral("fixed-dark") : QStringLiteral("fixed-light");
    m_dark = dark;
    m_bg = QColor(dark ? "#16191c" : "#f5f6f7");
    m_surface = QColor(dark ? "#1d2125" : "#ffffff");
    m_button = m_surface;
    m_userBubble = QColor(dark ? "#252b30" : "#e7ecef");
    m_text = QColor(dark ? "#e3e6e8" : "#1d2125");
    m_muted = QColor(dark ? "#9aa0a7" : "#5f656c");
    m_border = QColor(dark ? "#30363c" : "#d6dadf");
    m_accent = QColor(dark ? "#5fa8c2" : "#1f6f8b");
    m_accentText = QColor(dark ? "#0f1316" : "#ffffff");
    m_focus = m_accent;
    m_danger = QColor(dark ? "#ef8a80" : "#b3261e");
    m_success = QColor(dark ? "#7fbf8e" : "#2e7d46");
    m_warning = QColor(dark ? "#e0b46a" : "#8a5a00");
    m_codeBg = QColor(dark ? "#1f2428" : "#eef1f3");
    m_selection = QColor(dark ? "#2f5566" : "#b9dbe8");
    m_selectedText = m_text;
    m_link = m_accent;
    m_diffAddBg = QColor(dark ? "#1d3124" : "#e4f1e7");
    m_diffDelBg = QColor(dark ? "#3a2422" : "#f7e3e1");
    m_sidebar = QColor(dark ? "#111416" : "#eceef0");
    m_rowHover = QColor(dark ? "#1b1f23" : "#e2e5e8");
    m_rowCurrent = QColor(dark ? "#232a30" : "#d9e2e7");
}

} // namespace canalis::app
