// Desktop notifications through org.freedesktop.Notifications (D-Bus). One notification per key
// (a chat): a newer one replaces the older. Clicking it emits activated(key).
#pragma once

#include <QHash>
#include <QObject>
#include <QString>

namespace canalis::platform {

class Notifier : public QObject {
    Q_OBJECT
public:
    explicit Notifier(QObject *parent = nullptr);

    // The notification service is on the session bus.
    virtual bool available() const;
    // `iconPath`: a file to use as the icon (the app is not always installed).
    void setIconPath(const QString &path) { m_iconPath = path; }
    virtual void show(const QString &key, const QString &title, const QString &body);
    virtual void close(const QString &key);

signals:
    void activated(const QString &key);

private slots:
    void onActionInvoked(uint id, const QString &action);
    void onClosed(uint id, uint reason);
    // Wayland: the token to raise our window with, sent before ActionInvoked.
    void onActivationToken(uint id, const QString &token);

private:

    QHash<QString, uint> m_ids; // key -> notification id
    QString m_iconPath;
    bool m_connected = false;
};

} // namespace canalis::platform
