#include "Notifier.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QUrl>

namespace canalis::platform {

namespace {
const QString kService = QStringLiteral("org.freedesktop.Notifications");
const QString kPath = QStringLiteral("/org/freedesktop/Notifications");
const QString kInterface = QStringLiteral("org.freedesktop.Notifications");
} // namespace

Notifier::Notifier(QObject *parent) : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    m_connected = bus.connect(kService, kPath, kInterface, QStringLiteral("ActionInvoked"), this,
                              SLOT(onActionInvoked(uint, QString)));
    bus.connect(kService, kPath, kInterface, QStringLiteral("NotificationClosed"), this, SLOT(onClosed(uint, uint)));
    bus.connect(kService, kPath, kInterface, QStringLiteral("ActivationToken"), this,
                SLOT(onActivationToken(uint, QString)));
}

bool Notifier::available() const
{
    const QDBusConnection bus = QDBusConnection::sessionBus();
    return m_connected && bus.interface() && bus.interface()->isServiceRegistered(kService).value();
}

void Notifier::show(const QString &key, const QString &title, const QString &body)
{
    if (!m_connected)
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("Notify"));
    const QVariantMap hints{{QStringLiteral("desktop-entry"), QStringLiteral("dev.canalis.Canalis")},
                            {QStringLiteral("category"), QStringLiteral("im.received")}};
    const QString icon = m_iconPath.isEmpty() ? QStringLiteral("dev.canalis.Canalis")
                                              : QUrl::fromLocalFile(m_iconPath).toString();
    call << QStringLiteral("Canalis") << m_ids.value(key, 0u) << icon << title << body
         << QStringList{QStringLiteral("default"), QStringLiteral("Open")} << hints << -1;
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key](QDBusPendingCallWatcher *w) {
        const QDBusPendingReply<uint> reply = *w;
        if (reply.isValid())
            m_ids.insert(key, reply.value());
        else
            qWarning("notification failed: %s", qPrintable(reply.error().message()));
        w->deleteLater();
    });
}

void Notifier::close(const QString &key)
{
    const uint id = m_ids.take(key);
    if (id == 0)
        return;
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface,
                                                       QStringLiteral("CloseNotification"));
    call << id;
    QDBusConnection::sessionBus().asyncCall(call);
}

void Notifier::onActionInvoked(uint id, const QString &action)
{
    Q_UNUSED(action)
    const QString key = m_ids.key(id);
    if (key.isEmpty())
        return; // another app's notification
    emit activated(key);
}

void Notifier::onClosed(uint id, uint reason)
{
    Q_UNUSED(reason)
    const QString key = m_ids.key(id);
    if (!key.isEmpty())
        m_ids.remove(key);
}

void Notifier::onActivationToken(uint id, const QString &token)
{
    if (!m_ids.key(id).isEmpty() && !token.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
}

} // namespace canalis::platform
