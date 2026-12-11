#include "DesktopIntegration.h"

#include "GlobalShortcut.h"
#include "Notifier.h"
#include "core/ChatSession.h"
#include "core/SessionManager.h"

#include <QAction>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QMenu>
#include <QQuickWindow>
#include <QSettings>
#include <QSystemTrayIcon>

namespace canalis::platform {

DesktopIntegration::DesktopIntegration(SessionManager *sessions, Notifier *notifier, QSettings *settings,
                                       QObject *parent)
    : QObject(parent), m_sessions(sessions), m_notifier(notifier), m_settings(settings)
{
    for (ChatSession *s : sessions->sessions())
        watch(s);
    connect(sessions, &SessionManager::sessionCreated, this, &DesktopIntegration::watch);
    connect(sessions, &SessionManager::currentChanged, this, [this] {
        // Looking at a chat makes its notification old news.
        if (m_notifier && windowActive() && m_sessions->current())
            m_notifier->close(keyOf(m_sessions->current()));
        updateTray();
    });
    if (m_notifier)
        connect(m_notifier, &Notifier::activated, this, &DesktopIntegration::onNotificationClicked);
}

DesktopIntegration::~DesktopIntegration()
{
    if (m_tray)
        m_tray->hide();
}

bool DesktopIntegration::setting(const QString &key, bool fallback) const
{
    return m_settings ? m_settings->value(key, fallback).toBool() : fallback;
}

void DesktopIntegration::setWindow(QQuickWindow *window)
{
    m_window = window;
    if (!window)
        return;
    connect(window, &QWindow::activeChanged, this, [this] {
        if (m_notifier && windowActive() && m_sessions->current())
            m_notifier->close(keyOf(m_sessions->current()));
        updateTray();
    });
    connect(window, &QWindow::visibleChanged, this, &DesktopIntegration::updateTray);
}

void DesktopIntegration::enableTray(const QString &iconPath)
{
    if (m_tray || !setting(QStringLiteral("desktop/tray"), true) || !QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = new QSystemTrayIcon(QIcon(iconPath), this);
    m_menu = std::make_unique<QMenu>();
    QAction *show = m_menu->addAction(QStringLiteral("Show Canalis"));
    show->setObjectName(QStringLiteral("trayShow"));
    connect(show, &QAction::triggered, this, [this] { toggleWindow(); });
    QAction *chat = m_menu->addAction(QStringLiteral("New chat"));
    connect(chat, &QAction::triggered, this, [this] { newChat(); });
    m_menu->addSeparator();
    QAction *quitAction = m_menu->addAction(QStringLiteral("Quit"));
    connect(quitAction, &QAction::triggered, this, &DesktopIntegration::quit);
    m_tray->setContextMenu(m_menu.get());
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            toggleWindow();
    });
    m_tray->show();
    QGuiApplication::setQuitOnLastWindowClosed(!keepRunning());
    updateTray();
    emit trayChanged();
}

void DesktopIntegration::enableGlobalShortcut()
{
    if (m_shortcut || !setting(QStringLiteral("desktop/globalShortcut"), true))
        return;
    m_shortcut = new GlobalShortcut(QStringLiteral("toggle-window"), QStringLiteral("Show or hide Canalis"),
                                    QStringLiteral("CTRL+ALT+C"), this);
    connect(m_shortcut, &GlobalShortcut::activated, this, [this](const QString &token) { toggleWindow(token); });
    connect(m_shortcut, &GlobalShortcut::bound, this, [this](const QString &trigger) {
        m_hotkey = trigger;
        qInfo("global shortcut: %s", qPrintable(trigger.isEmpty() ? QStringLiteral("(bound, no key set)") : trigger));
        updateTray();
        emit hotkeyChanged();
    });
    connect(m_shortcut, &GlobalShortcut::failed, this, [](const QString &reason) {
        qInfo("no global shortcut (%s). Bind `canalis --toggle` in the desktop settings instead.",
              qPrintable(reason));
    });
    m_shortcut->registerShortcut();
}

bool DesktopIntegration::keepRunning() const
{
    return m_tray && setting(QStringLiteral("desktop/closeToTray"), true);
}

bool DesktopIntegration::windowActive() const
{
    return m_window && m_window->isVisible() && m_window->isActive();
}

bool DesktopIntegration::shouldNotify(const ChatSession *session) const
{
    if (!m_notifier || !setting(QStringLiteral("desktop/notifications"), true))
        return false;
    return !windowActive() || session != m_sessions->current();
}

QString DesktopIntegration::summaryLine(const QString &text, qsizetype max)
{
    const QStringList lines = text.split(u'\n', Qt::SkipEmptyParts);
    for (const QString &raw : lines) {
        QString line = raw.trimmed();
        // Markdown that reads badly as plain text: headings, list bullets, fences.
        while (line.startsWith(u'#') || line.startsWith(QLatin1String("- ")) || line.startsWith(QLatin1String("* ")))
            line = line.mid(line.startsWith(u'#') ? 1 : 2).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("```")))
            continue;
        line.remove(QStringLiteral("**"));
        line.remove(u'`');
        if (line.size() > max)
            line = line.left(max - 1).trimmed() + QStringLiteral("…");
        return line;
    }
    return {};
}

QString DesktopIntegration::keyOf(const ChatSession *session) const
{
    return QString::number(reinterpret_cast<quintptr>(session), 16);
}

QString DesktopIntegration::titleOf(const ChatSession *session) const
{
    // The manager works the title out now; the chat's own copy is updated a moment later.
    QString title = session->sessionId().isEmpty() ? QString() : m_sessions->titleOf(session->sessionId());
    if (title.isEmpty())
        title = session->title();
    return title.isEmpty() ? QStringLiteral("New chat") : title;
}

void DesktopIntegration::watch(ChatSession *session)
{
    m_keys.insert(keyOf(session), session);
    connect(session, &ChatSession::turnEnded, this,
            [this, session](const QString &text, bool stopped, bool isError) {
                onTurnEnded(session, text, stopped, isError);
            });
    connect(session, &ChatSession::permissionAsked, this,
            [this, session](const QString &tool, const QString &summary) {
                onPermissionAsked(session, tool, summary);
            });
    connect(session, &ChatSession::busyChanged, this, &DesktopIntegration::updateTray);
    connect(session, &ChatSession::pendingPermissionsChanged, this, &DesktopIntegration::updateTray);
    connect(session, &QObject::destroyed, this, [this, key = keyOf(session)] {
        m_keys.remove(key);
        if (m_notifier)
            m_notifier->close(key);
    });
}

void DesktopIntegration::onTurnEnded(ChatSession *session, const QString &resultText, bool stopped, bool isError)
{
    if (stopped || !shouldNotify(session))
        return;
    QString body = isError ? QStringLiteral("The turn ended with an error.") : summaryLine(resultText);
    if (body.isEmpty())
        body = QStringLiteral("Done.");
    m_notifier->show(keyOf(session), titleOf(session), body);
}

void DesktopIntegration::onPermissionAsked(ChatSession *session, const QString &toolName, const QString &summary)
{
    if (!shouldNotify(session))
        return;
    QString what = toolName;
    if (!summary.isEmpty())
        what += QStringLiteral(": ") + summaryLine(summary, 100);
    m_notifier->show(keyOf(session), titleOf(session), QStringLiteral("Waiting for your answer. ") + what);
}

void DesktopIntegration::onNotificationClicked(const QString &key)
{
    ChatSession *session = m_keys.value(key);
    if (session)
        m_sessions->select(session);
    showWindow(qEnvironmentVariable("XDG_ACTIVATION_TOKEN"));
}

void DesktopIntegration::showWindow(const QString &activationToken)
{
    if (!m_window)
        return;
    // Wayland: the token lets the compositor bring us to the front instead of just flashing.
    if (!activationToken.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
    m_window->show();
    if (m_window->windowState() & Qt::WindowMinimized)
        m_window->showNormal();
    m_window->raise();
    m_window->requestActivate();
}

void DesktopIntegration::hideWindow()
{
    if (m_window)
        m_window->hide();
}

void DesktopIntegration::toggleWindow(const QString &activationToken)
{
    if (windowActive())
        hideWindow();
    else
        showWindow(activationToken);
}

void DesktopIntegration::newChat(const QString &activationToken)
{
    m_sessions->newChat();
    showWindow(activationToken);
    emit newChatRequested();
}

void DesktopIntegration::closeToTray()
{
    hideWindow();
    if (m_settings && !m_settings->value(QStringLiteral("desktop/toldAboutTray")).toBool()) {
        m_settings->setValue(QStringLiteral("desktop/toldAboutTray"), true);
        if (m_notifier)
            m_notifier->show(QStringLiteral("tray"), QStringLiteral("Canalis is still running"),
                             QStringLiteral("Running chats carry on. Open it from the tray; quit from the tray menu "
                                            "or with Ctrl+Q."));
    }
}

void DesktopIntegration::quit()
{
    QCoreApplication::quit();
}

void DesktopIntegration::updateTray()
{
    if (!m_tray)
        return;
    int busy = 0;
    int waiting = 0;
    for (ChatSession *s : m_sessions->sessions()) {
        busy += s->busy() ? 1 : 0;
        waiting += s->pendingPermissions() > 0 ? 1 : 0;
    }
    QString tip = QStringLiteral("Canalis");
    if (waiting > 0)
        tip += QStringLiteral(" · %1 waiting for you").arg(waiting);
    else if (busy > 0)
        tip += busy == 1 ? QStringLiteral(" · 1 chat working") : QStringLiteral(" · %1 chats working").arg(busy);
    if (!m_hotkey.isEmpty())
        tip += QStringLiteral("\n%1 shows or hides the window").arg(m_hotkey);
    m_tray->setToolTip(tip);
    if (m_menu && !m_menu->actions().isEmpty())
        m_menu->actions().constFirst()->setText(windowActive() ? QStringLiteral("Hide Canalis")
                                                               : QStringLiteral("Show Canalis"));
}

} // namespace canalis::platform
