// A system-wide shortcut through the XDG desktop portal (org.freedesktop.portal.GlobalShortcuts).
// Works on KDE Plasma, GNOME 48+ and Hyprland, also on Wayland. The desktop asks the user once to
// confirm (or change) the key; after that the binding is remembered.
//
// Where the portal is missing, people can bind `canalis --toggle` in their desktop's own settings.
#pragma once

#include <QDBusObjectPath>
#include <QObject>
#include <QString>
#include <QVariantMap>

namespace canalis::platform {

class GlobalShortcut final : public QObject {
    Q_OBJECT
public:
    // `id`: stable name ("toggle-window"); `preferredTrigger`: e.g. "CTRL+ALT+C".
    GlobalShortcut(QString id, QString description, QString preferredTrigger, QObject *parent = nullptr);

    // Ask the portal. bound() or failed() follows.
    void registerShortcut();
    // The key as the desktop describes it ("Ctrl+Alt+C"); empty until bound.
    QString trigger() const { return m_trigger; }

signals:
    // Pressed. `activationToken` (Wayland) lets the window come to the front.
    void activated(const QString &activationToken);
    void bound(const QString &trigger);
    void failed(const QString &reason);

private slots:
    void onResponse(uint response, const QVariantMap &results);
    void onActivated(const QDBusObjectPath &session, const QString &shortcutId, qulonglong timestamp,
                     const QVariantMap &options);

private:
    enum class Step { None, CreateSession, ListShortcuts, BindShortcuts };
    QString requestPath(const QString &token) const;
    bool expectResponse(const QString &token, Step step);
    void call(const QString &method, const QList<QVariant> &args, const QString &token, Step step);
    void listShortcuts();
    void bindShortcuts();
    void readShortcuts(const QVariant &value);

    QString m_id;
    QString m_description;
    QString m_preferred;
    QString m_trigger;
    QString m_session;
    QString m_pendingPath;
    Step m_step = Step::None;
    int m_tokenCounter = 0;
};

} // namespace canalis::platform
