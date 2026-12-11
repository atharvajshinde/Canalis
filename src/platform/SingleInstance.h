// One Canalis per desktop session. The first one owns the D-Bus name dev.canalis.Canalis; a
// second launch hands its request (show, toggle, new chat) to it and exits. `canalis --toggle`
// is what people bind to a key where the desktop portal has no global shortcuts.
#pragma once

#include <QObject>
#include <QString>

namespace canalis::platform {

class SingleInstance final : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "dev.canalis.Canalis")
public:
    using QObject::QObject;

    static constexpr const char *kService = "dev.canalis.Canalis";
    static constexpr const char *kPath = "/dev/canalis/Canalis";

    // Become the running instance. False if another one already is.
    bool claim();
    // Ask the running instance to `Activate`, `Toggle` or `NewChat`. False if none answered.
    static bool forward(const QString &method);

public slots:
    // `activationToken`: the launcher's XDG activation token (Wayland), may be empty.
    Q_SCRIPTABLE void Activate(const QString &activationToken);
    Q_SCRIPTABLE void Toggle(const QString &activationToken);
    Q_SCRIPTABLE void NewChat(const QString &activationToken);

signals:
    void activateRequested(const QString &activationToken);
    void toggleRequested(const QString &activationToken);
    void newChatRequested(const QString &activationToken);
};

} // namespace canalis::platform
