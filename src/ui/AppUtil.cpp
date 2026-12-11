#include "AppUtil.h"

#include "core/ChatSession.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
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

bool AppUtil::clipboardHasImage() const
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    return mime && mime->hasImage();
}

QString AppUtil::pasteImage(QObject *chat) const
{
    auto *session = qobject_cast<ChatSession *>(chat);
    if (!session)
        return QStringLiteral("No chat to attach to.");
    const QImage image = QGuiApplication::clipboard()->image();
    if (image.isNull())
        return QStringLiteral("The clipboard has no picture.");
    const int n = static_cast<int>(session->pendingAttachments().size()) + 1;
    return session->attachImage(image, QStringLiteral("Pasted picture %1").arg(n));
}

} // namespace canalis::app
