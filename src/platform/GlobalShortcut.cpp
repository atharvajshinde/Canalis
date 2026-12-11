#include "GlobalShortcut.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

namespace {

// One entry of the portal's a(sa{sv}) shortcut lists.
struct PortalShortcut {
    QString id;
    QVariantMap properties;
};

QDBusArgument &operator<<(QDBusArgument &arg, const PortalShortcut &s)
{
    arg.beginStructure();
    arg << s.id << s.properties;
    arg.endStructure();
    return arg;
}

const QDBusArgument &operator>>(const QDBusArgument &arg, PortalShortcut &s)
{
    arg.beginStructure();
    arg >> s.id >> s.properties;
    arg.endStructure();
    return arg;
}

const QString kPortal = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPortalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kShortcuts = QStringLiteral("org.freedesktop.portal.GlobalShortcuts");
const QString kRequest = QStringLiteral("org.freedesktop.portal.Request");

} // namespace

Q_DECLARE_METATYPE(PortalShortcut)

namespace canalis::platform {

GlobalShortcut::GlobalShortcut(QString id, QString description, QString preferredTrigger, QObject *parent)
    : QObject(parent), m_id(std::move(id)), m_description(std::move(description)),
      m_preferred(std::move(preferredTrigger))
{
    qDBusRegisterMetaType<PortalShortcut>();
    qDBusRegisterMetaType<QList<PortalShortcut>>();
}

void GlobalShortcut::registerShortcut()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || !bus.interface() || !bus.interface()->isServiceRegistered(kPortal).value()) {
        emit failed(QStringLiteral("the desktop portal is not running"));
        return;
    }
    // Tell the portal who we are (host apps have no app ID of their own). Older portals lack this.
    QDBusMessage reg = QDBusMessage::createMethodCall(kPortal, kPortalPath,
                                                      QStringLiteral("org.freedesktop.host.portal.Registry"),
                                                      QStringLiteral("Register"));
    reg << QStringLiteral("dev.canalis.Canalis") << QVariantMap();
    bus.call(reg, QDBus::Block, 2000);

    bus.connect(kPortal, kPortalPath, kShortcuts, QStringLiteral("Activated"), this,
                SLOT(onActivated(QDBusObjectPath, QString, qulonglong, QVariantMap)));

    const QString token = QStringLiteral("canalis_%1").arg(++m_tokenCounter);
    call(QStringLiteral("CreateSession"),
         {QVariantMap{{QStringLiteral("handle_token"), token},
                      {QStringLiteral("session_handle_token"), QStringLiteral("canalis_session")}}},
         token, Step::CreateSession);
}

QString GlobalShortcut::requestPath(const QString &token) const
{
    QString sender = QDBusConnection::sessionBus().baseService().mid(1);
    sender.replace(u'.', u'_');
    return QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
}

bool GlobalShortcut::expectResponse(const QString &token, Step step)
{
    // Subscribe before calling, so a fast answer is not missed.
    if (!m_pendingPath.isEmpty())
        QDBusConnection::sessionBus().disconnect(kPortal, m_pendingPath, kRequest, QStringLiteral("Response"), this,
                                                 SLOT(onResponse(uint, QVariantMap)));
    m_pendingPath = requestPath(token);
    m_step = step;
    return QDBusConnection::sessionBus().connect(kPortal, m_pendingPath, kRequest, QStringLiteral("Response"), this,
                                                 SLOT(onResponse(uint, QVariantMap)));
}

void GlobalShortcut::call(const QString &method, const QList<QVariant> &args, const QString &token, Step step)
{
    if (!expectResponse(token, step)) {
        emit failed(QStringLiteral("cannot listen for the portal's answer"));
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(kPortal, kPortalPath, kShortcuts, method);
    msg.setArguments(args);
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, method](QDBusPendingCallWatcher *w) {
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            m_step = Step::None;
            emit failed(QStringLiteral("%1: %2").arg(method, reply.error().message()));
        }
        w->deleteLater();
    });
}

void GlobalShortcut::listShortcuts()
{
    const QString token = QStringLiteral("canalis_%1").arg(++m_tokenCounter);
    call(QStringLiteral("ListShortcuts"),
         {QVariant::fromValue(QDBusObjectPath(m_session)), QVariantMap{{QStringLiteral("handle_token"), token}}}, token,
         Step::ListShortcuts);
}

void GlobalShortcut::bindShortcuts()
{
    const QString token = QStringLiteral("canalis_%1").arg(++m_tokenCounter);
    const QList<PortalShortcut> shortcuts{
        {m_id,
         QVariantMap{{QStringLiteral("description"), m_description},
                     {QStringLiteral("preferred_trigger"), m_preferred}}}};
    call(QStringLiteral("BindShortcuts"),
         {QVariant::fromValue(QDBusObjectPath(m_session)), QVariant::fromValue(shortcuts), QString(),
          QVariantMap{{QStringLiteral("handle_token"), token}}},
         token, Step::BindShortcuts);
}

void GlobalShortcut::readShortcuts(const QVariant &value)
{
    QList<PortalShortcut> list;
    if (value.canConvert<QDBusArgument>())
        list = qdbus_cast<QList<PortalShortcut>>(value.value<QDBusArgument>());
    for (const PortalShortcut &s : std::as_const(list)) {
        if (s.id == m_id) {
            m_trigger = s.properties.value(QStringLiteral("trigger_description")).toString();
            emit bound(m_trigger);
            return;
        }
    }
    if (m_step == Step::ListShortcuts) {
        bindShortcuts();
        return;
    }
    emit failed(QStringLiteral("the shortcut was not bound"));
}

void GlobalShortcut::onResponse(uint response, const QVariantMap &results)
{
    const Step step = m_step;
    m_step = Step::None;
    if (response != 0) {
        emit failed(response == 1 ? QStringLiteral("cancelled") : QStringLiteral("refused by the portal"));
        return;
    }
    switch (step) {
    case Step::CreateSession:
        m_session = results.value(QStringLiteral("session_handle")).toString();
        if (m_session.isEmpty()) {
            emit failed(QStringLiteral("no session from the portal"));
            return;
        }
        listShortcuts();
        break;
    case Step::ListShortcuts:
        m_step = Step::ListShortcuts; // readShortcuts needs to know it came from the list
        readShortcuts(results.value(QStringLiteral("shortcuts")));
        if (m_step == Step::ListShortcuts)
            m_step = Step::None;
        break;
    case Step::BindShortcuts:
        m_step = Step::BindShortcuts;
        readShortcuts(results.value(QStringLiteral("shortcuts")));
        m_step = Step::None;
        break;
    case Step::None:
        break;
    }
}

void GlobalShortcut::onActivated(const QDBusObjectPath &session, const QString &shortcutId, qulonglong timestamp,
                                 const QVariantMap &options)
{
    Q_UNUSED(timestamp)
    if (session.path() != m_session || shortcutId != m_id)
        return;
    emit activated(options.value(QStringLiteral("activation_token")).toString());
}

} // namespace canalis::platform
