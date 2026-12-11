// Small helpers QML can't do on its own: clipboard, safe link opening, the system fixed-width font.
#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace canalis::app {

class AppUtil final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QString fixedFont READ fixedFont CONSTANT)
    Q_PROPERTY(QString uiFont READ uiFont CONSTANT)
    // "light", "dark", or empty to follow the system. Set once at startup (--theme).
    Q_PROPERTY(QString themeOverride READ themeOverride CONSTANT)
public:
    using QObject::QObject;

    QString fixedFont() const;
    QString uiFont() const;
    static QString themeOverride();
    static void setThemeOverride(const QString &theme);
    // Home folder shown as "~".
    Q_INVOKABLE QString displayPath(const QString &path) const;

    Q_INVOKABLE void copy(const QString &text) const;
    // Opens http(s) and mailto links in the default handler. Other schemes are refused.
    Q_INVOKABLE bool openLink(const QString &link) const;
    // The clipboard holds a picture (a screenshot, an image copied from a browser).
    Q_INVOKABLE bool clipboardHasImage() const;
    // Attach the clipboard's picture to `chat` (a ChatSession). Returns an error sentence, or empty.
    Q_INVOKABLE QString pasteImage(QObject *chat) const;
};

} // namespace canalis::app
