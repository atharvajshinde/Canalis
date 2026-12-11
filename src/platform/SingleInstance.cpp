#include "SingleInstance.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>

namespace canalis::platform {

bool SingleInstance::claim()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return true; // no bus: nothing to share, just run
    const auto reply = bus.interface()->registerService(QString::fromLatin1(kService),
                                                        QDBusConnectionInterface::DontQueueService,
                                                        QDBusConnectionInterface::DontAllowReplacement);
    if (!reply.isValid() || reply.value() != QDBusConnectionInterface::ServiceRegistered)
        return false;
    bus.registerObject(QString::fromLatin1(kPath), this, QDBusConnection::ExportScriptableSlots);
    return true;
}

bool SingleInstance::forward(const QString &method)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    QDBusMessage call = QDBusMessage::createMethodCall(QString::fromLatin1(kService), QString::fromLatin1(kPath),
                                                       QString::fromLatin1(kService), method);
    call << qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
    const QDBusMessage reply = bus.call(call, QDBus::Block, 3000);
    return reply.type() == QDBusMessage::ReplyMessage;
}

void SingleInstance::Activate(const QString &activationToken)
{
    emit activateRequested(activationToken);
}

void SingleInstance::Toggle(const QString &activationToken)
{
    emit toggleRequested(activationToken);
}

void SingleInstance::NewChat(const QString &activationToken)
{
    emit newChatRequested(activationToken);
}

} // namespace canalis::platform
