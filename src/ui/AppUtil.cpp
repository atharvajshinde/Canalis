#include "AppUtil.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QUrl>

namespace canalis::app {

namespace {
QString g_themeOverride;
}

QString AppUtil::themeOverride()
{
    return g_themeOverride;
}

void AppUtil::setThemeOverride(const QString &theme)
{
    g_themeOverride = theme;
}

QString AppUtil::displayPath(const QString &path) const
{
    const QString home = QDir::homePath();
    if (path == home || path.startsWith(home + u'/'))
        return u'~' + path.mid(home.size());
    return path;
}

QString AppUtil::fixedFont() const
{
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

QString AppUtil::uiFont() const
{
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
}

void AppUtil::copy(const QString &text) const
{
    QGuiApplication::clipboard()->setText(text);
}

bool AppUtil::openLink(const QString &link) const
{
    const QUrl url(link, QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || (scheme != QLatin1String("http") && scheme != QLatin1String("https")
                           && scheme != QLatin1String("mailto"))) {
        qWarning("refused to open link with scheme '%s'", qPrintable(scheme));
        return false;
    }
    return QDesktopServices::openUrl(url);
}

} // namespace canalis::app
