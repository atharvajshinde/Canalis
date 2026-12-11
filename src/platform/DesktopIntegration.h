// The app on the desktop: tray icon, notifications, the global shortcut and the window.
//
// - Tray (where the desktop has one): left click shows or hides the window; menu with New chat
//   and Quit. Closing the window then only hides it, so running chats carry on.
// - Notifications: when a turn ends or the agent asks for permission in a chat you are not
//   looking at (window hidden, not focused, or another chat shown). Clicking one opens that chat.
// - Global shortcut (portal) and `canalis --toggle`: show or hide the window.
// Choices live in QSettings under "desktop/"; the settings page (milestone 6) will show them.
#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <memory>

class QQuickWindow;
class QSettings;
class QSystemTrayIcon;
class QMenu;

namespace canalis {
class ChatSession;
class SessionManager;
} // namespace canalis

namespace canalis::platform {

class GlobalShortcut;
class Notifier;

class DesktopIntegration final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool trayAvailable READ trayAvailable NOTIFY trayChanged)
    // Closing the window hides it (the app keeps running in the tray).
    Q_PROPERTY(bool keepRunning READ keepRunning NOTIFY trayChanged)
    // The global shortcut as the desktop shows it ("Ctrl+Alt+C"); empty if none.
    Q_PROPERTY(QString hotkey READ hotkey NOTIFY hotkeyChanged)
public:
    // `notifier` may be null (no notifications). `settings` may be null (defaults, nothing saved).
    DesktopIntegration(SessionManager *sessions, Notifier *notifier, QSettings *settings, QObject *parent = nullptr);
    ~DesktopIntegration() override;

    void setWindow(QQuickWindow *window);
    // Show the tray icon, if the desktop has a tray and the setting allows it.
    void enableTray(const QString &iconPath);
    // Ask the desktop portal for the global shortcut, if the setting allows it.
    void enableGlobalShortcut();

    bool trayAvailable() const { return m_tray != nullptr; }
    bool keepRunning() const;
    QString hotkey() const { return m_hotkey; }

    // The window is on screen and focused.
    bool windowActive() const;
    // Whether an event in `session` should become a notification.
    bool shouldNotify(const ChatSession *session) const;
    // The notification text for a finished turn: the reply's first line, shortened.
    static QString summaryLine(const QString &text, qsizetype max = 140);

    Q_INVOKABLE void showWindow(const QString &activationToken = {});
    Q_INVOKABLE void hideWindow();
    Q_INVOKABLE void toggleWindow(const QString &activationToken = {});
    Q_INVOKABLE void newChat(const QString &activationToken = {});
    // The user closed the window while keepRunning: hide it (and say so, the first time).
    Q_INVOKABLE void closeToTray();
    Q_INVOKABLE void quit();

signals:
    void trayChanged();
    void hotkeyChanged();
    // Asked to start a new chat (tray, --new-chat): QML focuses the composer.
    void newChatRequested();

private:
    void watch(ChatSession *session);
    void onTurnEnded(ChatSession *session, const QString &resultText, bool stopped, bool isError);
    void onPermissionAsked(ChatSession *session, const QString &toolName, const QString &summary);
    void onNotificationClicked(const QString &key);
    void updateTray();
    QString keyOf(const ChatSession *session) const;
    QString titleOf(const ChatSession *session) const;
    bool setting(const QString &key, bool fallback) const;

    SessionManager *m_sessions;
    Notifier *m_notifier;
    QSettings *m_settings;
    QPointer<QQuickWindow> m_window;
    QSystemTrayIcon *m_tray = nullptr;
    std::unique_ptr<QMenu> m_menu;
    GlobalShortcut *m_shortcut = nullptr;
    QHash<QString, QPointer<ChatSession>> m_keys;
    QString m_hotkey;
};

} // namespace canalis::platform
