// canalis: the desktop chat app.
//
//   canalis [--cwd DIR] [--model M] [--permission-mode MODE] [--claude PATH]
//   canalis --fake a_text,f_markdown [--fake-delay MS]     replay fixtures, no live calls
//
// History: the sidebar lists the CLI's transcripts (--history-root, default ~/.claude/projects),
// cached in <data dir>/history.sqlite (default ~/.local/share/canalis). --open ID shows one at
// start. --no-history hides the list.
// Process pool: --max-live N processes (default 4), idle ones close after --idle-minutes (15).
//
// Desktop: one instance per session (a second launch shows the first), tray icon, notifications,
// global shortcut. --toggle shows or hides the running window (bind it to a key), --new-chat opens
// a new chat in it. --new-instance runs a separate copy; --no-desktop turns all of this off (also
// implied by --smoke and --screenshot).
//
// For tests and screenshots:
//   --prompt TEXT (repeatable)  send these one after another once the window is up
//   --screenshot FILE           save the window after the last prompt's turn (or at --screenshot-at MS), then quit
//   --smoke                     exit 1 if QML logged any warning
//   --theme light|dark          fixed palette instead of the desktop scheme (tests only)
//   --size WxH                  window size
//   --auto-permission allow|always|deny   answer permission prompts by itself after 400 ms
//   --attach FILE (repeatable)  attach these to the first --prompt

#include "backends/claudecode/ClaudeCodeBackend.h"
#include "backends/fake/FakeBackend.h"
#include "backends/claudecode/Transcript.h"
#include "core/ChatSession.h"
#include "core/HistoryIndex.h"
#include "core/Lore.h"
#include "core/SessionManager.h"
#include "platform/DesktopIntegration.h"
#include "platform/Notifier.h"
#include "platform/SingleInstance.h"
#include "ui/AppUtil.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QtQml/QQmlExtensionPlugin>

#include <atomic>

Q_IMPORT_QML_PLUGIN(CanalisPlugin)

using namespace canalis;

namespace {

std::atomic<int> g_qmlWarnings{0};
QtMessageHandler g_previousHandler = nullptr;

void countingHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    if (type != QtDebugMsg && type != QtInfoMsg) {
        const bool fromQml = (context.file && QByteArrayView(context.file).endsWith(".qml"))
                             || message.contains(QLatin1String(".qml:"))
                             || (context.category && QByteArrayView(context.category).startsWith("qt.qml"));
        if (fromQml)
            ++g_qmlWarnings;
    }
    g_previousHandler(type, context, message);
}

QStringList resolveFixtures(const QString &list)
{
    QStringList files;
    for (const QString &entry : list.split(u',', Qt::SkipEmptyParts)) {
        const QString name = entry.trimmed();
        if (QFileInfo::exists(name)) {
            files << name;
            continue;
        }
#ifdef CANALIS_FIXTURES_DIR
        files << QStringLiteral(CANALIS_FIXTURES_DIR "/") + name + QStringLiteral(".out.ndjson");
#else
        files << name;
#endif
    }
    return files;
}

// The notification daemon needs the icon as a file (the app may not be installed).
QString iconFile()
{
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation))
                            .filePath(QStringLiteral("canalis"));
    const QString path = QDir(dir).filePath(QStringLiteral("dev.canalis.Canalis.svg"));
    QFile resource(QStringLiteral(":/canalis/data/icons/dev.canalis.Canalis.svg"));
    if (!resource.open(QIODevice::ReadOnly))
        return {};
    const QByteArray data = resource.readAll();
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == data)
        return path;
    existing.close();
    QDir().mkpath(dir);
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return {};
    out.write(data);
    return path;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("Canalis"));
    QGuiApplication::setOrganizationName(QStringLiteral("Canalis"));
    QGuiApplication::setApplicationVersion(QStringLiteral(CANALIS_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("dev.canalis.Canalis"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Canalis: a desktop channel to Claude Code."));
    cli.addHelpOption();
    cli.addVersionOption();
    const QCommandLineOption cwdOpt(QStringLiteral("cwd"), QStringLiteral("Working folder (default: current)."),
                                    QStringLiteral("dir"));
    const QCommandLineOption modelOpt(QStringLiteral("model"), QStringLiteral("Model alias or ID."),
                                      QStringLiteral("model"));
    const QCommandLineOption modeOpt(QStringLiteral("permission-mode"), QStringLiteral("Permission mode."),
                                     QStringLiteral("mode"));
    const QCommandLineOption claudeOpt(QStringLiteral("claude"), QStringLiteral("Path to the claude CLI."),
                                       QStringLiteral("path"));
    const QCommandLineOption fakeOpt(QStringLiteral("fake"),
                                     QStringLiteral("Replay fixtures instead of running claude. Comma-separated "
                                                    "fixture names or .out.ndjson paths."),
                                     QStringLiteral("fixtures"));
    const QCommandLineOption fakeDelayOpt(QStringLiteral("fake-delay"),
                                          QStringLiteral("Milliseconds between replayed lines (default 30)."),
                                          QStringLiteral("ms"), QStringLiteral("30"));
    const QCommandLineOption promptOpt(QStringLiteral("prompt"), QStringLiteral("Send this once ready (repeatable)."),
                                       QStringLiteral("text"));
    const QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Save a window screenshot, then quit."),
                                     QStringLiteral("file"));
    const QCommandLineOption shotAtOpt(QStringLiteral("screenshot-at"),
                                       QStringLiteral("Take the screenshot at this time instead of after the last turn."),
                                       QStringLiteral("ms"));
    const QCommandLineOption smokeOpt(QStringLiteral("smoke"), QStringLiteral("Exit 1 if QML logged a warning."));
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("light or dark: a fixed palette instead of the desktop scheme (for tests)."), QStringLiteral("theme"));
    const QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Window size, e.g. 960x760."),
                                     QStringLiteral("WxH"));
    const QCommandLineOption autoPermOpt(QStringLiteral("auto-permission"),
                                         QStringLiteral("Answer permission prompts by itself (tests): allow, always "
                                                        "or deny."),
                                         QStringLiteral("answer"));
    const QCommandLineOption historyRootOpt(QStringLiteral("history-root"),
                                            QStringLiteral("Folder of the CLI's session transcripts (default: "
                                                           "~/.claude/projects)."),
                                            QStringLiteral("dir"));
    const QCommandLineOption dataDirOpt(QStringLiteral("data-dir"),
                                        QStringLiteral("Where Canalis keeps its history cache and renames."),
                                        QStringLiteral("dir"));
    const QCommandLineOption noHistoryOpt(QStringLiteral("no-history"), QStringLiteral("No sidebar history."));
    const QCommandLineOption openOpt(QStringLiteral("open"), QStringLiteral("Show this past conversation at start."),
                                     QStringLiteral("session-id"));
    const QCommandLineOption maxLiveOpt(QStringLiteral("max-live"),
                                        QStringLiteral("Most agent processes running at once (default 4)."),
                                        QStringLiteral("n"), QStringLiteral("4"));
    const QCommandLineOption idleOpt(QStringLiteral("idle-minutes"),
                                     QStringLiteral("Close an idle agent process after this long (default 15)."),
                                     QStringLiteral("minutes"), QStringLiteral("15"));
    const QCommandLineOption toggleOpt(QStringLiteral("toggle"),
                                       QStringLiteral("Show or hide the running Canalis window (bind this to a key)."));
    const QCommandLineOption newChatOpt(QStringLiteral("new-chat"), QStringLiteral("Open a new chat in the running "
                                                                                   "Canalis."));
    const QCommandLineOption newInstanceOpt(QStringLiteral("new-instance"),
                                            QStringLiteral("Run a separate copy even if Canalis is running."));
    const QCommandLineOption noDesktopOpt(QStringLiteral("no-desktop"),
                                          QStringLiteral("No tray icon, notifications, global shortcut or single "
                                                         "instance."));
    const QCommandLineOption attachOpt(QStringLiteral("attach"),
                                       QStringLiteral("Attach this file to the first --prompt (repeatable)."),
                                       QStringLiteral("file"));
    cli.addOptions({cwdOpt, modelOpt, modeOpt, claudeOpt, fakeOpt, fakeDelayOpt, promptOpt, shotOpt, shotAtOpt,
                    smokeOpt, themeOpt, sizeOpt, autoPermOpt, historyRootOpt, dataDirOpt, noHistoryOpt, openOpt,
                    maxLiveOpt, idleOpt, toggleOpt, newChatOpt, newInstanceOpt, noDesktopOpt, attachOpt});
    cli.process(app);

    const bool desktop = !cli.isSet(noDesktopOpt) && !cli.isSet(smokeOpt) && !cli.isSet(shotOpt);
    platform::SingleInstance instance;
    if (desktop && !cli.isSet(newInstanceOpt) && !instance.claim()) {
        const QString method = cli.isSet(toggleOpt)    ? QStringLiteral("Toggle")
                               : cli.isSet(newChatOpt) ? QStringLiteral("NewChat")
                                                       : QStringLiteral("Activate");
        if (platform::SingleInstance::forward(method))
            return 0;
        qWarning("Canalis seems to be running but did not answer; starting another copy.");
    }

    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/canalis/data/icons/dev.canalis.Canalis.svg")));
    {
        QString loreError;
        if (!Lore::instance().load(QStringLiteral(":/canalis/lore/models.json"), &loreError))
            qWarning("%s", qPrintable(loreError));
    }
    // Saved choices (model, effort, desktop options). Tests and screenshots never read or write them.
    std::unique_ptr<QSettings> settings;
    if (desktop)
        settings = std::make_unique<QSettings>();

    if (cli.isSet(smokeOpt))
        g_previousHandler = qInstallMessageHandler(countingHandler);

    if (cli.isSet(themeOpt)) {
        // Applied in QML (Theme.qml); setColorScheme() is ignored by some platforms, e.g. offscreen.
        app::AppUtil::setThemeOverride(cli.value(themeOpt) == QLatin1String("dark") ? QStringLiteral("dark")
                                                                                     : QStringLiteral("light"));
    }

    StartOptions options;
    options.cwd = QDir(cli.isSet(cwdOpt) ? cli.value(cwdOpt) : QDir::currentPath()).absolutePath();
    options.model = cli.isSet(modelOpt) ? cli.value(modelOpt)
                    : settings ? settings->value(QStringLiteral("chat/model")).toString()
                               : QString();
    if (settings)
        options.effort = settings->value(QStringLiteral("chat/effort")).toString();
    options.permissionMode = cli.value(modeOpt);

    const bool fakeMode = cli.isSet(fakeOpt);
    const QStringList fixtures = fakeMode ? resolveFixtures(cli.value(fakeOpt)) : QStringList();
    const int fakeDelay = cli.value(fakeDelayOpt).toInt();
    const QString claudeProgram = cli.value(claudeOpt);
    auto factory = [=]() -> IAgentBackend * {
        if (fakeMode) {
            auto *fake = new fake::FakeBackend(fixtures);
            fake->setLineDelayMs(fakeDelay);
            return fake;
        }
        auto *real = new claudecode::ClaudeCodeBackend;
        if (!claudeProgram.isEmpty())
            real->setProgram(claudeProgram);
        return real;
    };

    const QString dataDir = cli.isSet(dataDirOpt)
        ? cli.value(dataDirOpt)
        : QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath(QStringLiteral("canalis"));
    std::unique_ptr<HistoryIndex> index;
    if (!cli.isSet(noHistoryOpt)) {
        const QString root = cli.isSet(historyRootOpt) ? QDir(cli.value(historyRootOpt)).absolutePath()
                                                       : claudecode::defaultProjectsRoot();
        index = std::make_unique<HistoryIndex>(root, QDir(dataDir).filePath(QStringLiteral("history.sqlite")));
    }

    SessionManager sessions(factory, options, index.get());
    sessions.setMaxLive(cli.value(maxLiveOpt).toInt());
    sessions.setIdleTimeoutMs(static_cast<qint64>(cli.value(idleOpt).toDouble() * 60 * 1000));
    QObject::connect(&app, &QGuiApplication::aboutToQuit, &sessions, &SessionManager::shutdownAll);
    // Models and slash commands, known before a chat's own process starts. Learned once if unknown.
    sessions.setCapabilitiesCache(QDir(dataDir).filePath(QStringLiteral("capabilities.json")));
    sessions.probeCapabilities();
    if (settings) {
        QObject::connect(&sessions, &SessionManager::defaultsChanged, &app, [&sessions, &settings] {
            settings->setValue(QStringLiteral("chat/model"), sessions.defaults().model);
            settings->setValue(QStringLiteral("chat/effort"), sessions.defaults().effort);
        });
    }

    if (cli.isSet(autoPermOpt)) {
        const QString answer = cli.value(autoPermOpt);
        QObject::connect(&sessions, &SessionManager::sessionCreated, &app, [answer](ChatSession *session) {
            QObject::connect(&session->broker(), &PermissionBroker::requestPending, session,
                             [session, answer](const QString &requestId) {
                                 QTimer::singleShot(400, session, [session, answer, requestId] {
                                     if (answer == QLatin1String("always"))
                                         session->allowAlways(requestId);
                                     else if (answer == QLatin1String("deny"))
                                         session->deny(requestId, QStringLiteral("Denied by --auto-permission."));
                                     else
                                         session->respondPermission(requestId, true);
                                 });
                             });
        });
    }

    // Scripted prompts go to the chat on screen, one after each turn. --attach files go with the first.
    auto prompts = std::make_shared<QStringList>(cli.values(promptOpt));
    auto attachments = std::make_shared<QStringList>(cli.values(attachOpt));
    auto sendNext = [&sessions, prompts, attachments] {
        if (prompts->isEmpty())
            return false;
        for (const QString &file : std::as_const(*attachments)) {
            const QString error = sessions.current()->attachPath(QFileInfo(file).absoluteFilePath());
            if (!error.isEmpty())
                qWarning("--attach: %s", qPrintable(error));
        }
        attachments->clear();
        sessions.current()->send(prompts->takeFirst());
        return true;
    };

    const QString shotFile = cli.value(shotOpt);
    QQuickWindow *window = nullptr;
    auto takeShot = [&window, shotFile] {
        const QImage image = window ? window->grabWindow() : QImage();
        if (image.isNull() || !image.save(shotFile)) {
            qCritical("screenshot failed: %s", qPrintable(shotFile));
            QCoreApplication::exit(3);
            return;
        }
        qInfo("screenshot saved: %s", qPrintable(shotFile));
        QCoreApplication::quit();
    };
    const bool shotAfterTurns = !shotFile.isEmpty() && !cli.isSet(shotAtOpt);
    QObject::connect(&sessions, &SessionManager::sessionCreated, &app,
                     [&sessions, sendNext, takeShot, shotAfterTurns, &app](ChatSession *session) {
                         QObject::connect(session, &ChatSession::turnFinished, &app,
                                          [&sessions, session, sendNext, takeShot, shotAfterTurns, &app] {
                                              if (session != sessions.current())
                                                  return;
                                              if (!sendNext() && shotAfterTurns)
                                                  QTimer::singleShot(600, &app, takeShot); // let the last frame settle
                                          });
                     });

    // Start: a past conversation (--open, once the index has it), else a new chat.
    sessions.newChat();
    const QString openId = cli.value(openOpt);
    auto startPrompts = [prompts, sendNext, shotAfterTurns, takeShot, &app] {
        if (!prompts->isEmpty())
            QTimer::singleShot(200, &app, sendNext);
        else if (shotAfterTurns)
            QTimer::singleShot(800, &app, takeShot);
    };
    if (!openId.isEmpty() && index) {
        auto opened = std::make_shared<bool>(false);
        QObject::connect(&sessions, &SessionManager::historyLoaded, &app, [startPrompts](ChatSession *) {
            startPrompts();
        });
        QObject::connect(index.get(), &HistoryIndex::updated, &app, [&sessions, openId, opened] {
            if (*opened)
                return;
            *opened = true;
            sessions.open(openId);
            if (!sessions.current() || sessions.current()->sessionId() != openId) {
                qCritical("--open: no conversation %s", qPrintable(openId));
                QCoreApplication::exit(5);
            }
        });
    } else {
        startPrompts();
    }
    if (index)
        index->refresh();

    std::unique_ptr<platform::Notifier> notifier;
    std::unique_ptr<platform::DesktopIntegration> integration;
    if (desktop) {
        notifier = std::make_unique<platform::Notifier>();
        notifier->setIconPath(iconFile());
        integration = std::make_unique<platform::DesktopIntegration>(&sessions, notifier.get(), settings.get());
        QObject::connect(&instance, &platform::SingleInstance::activateRequested, integration.get(),
                         &platform::DesktopIntegration::showWindow);
        QObject::connect(&instance, &platform::SingleInstance::toggleRequested, integration.get(),
                         &platform::DesktopIntegration::toggleWindow);
        QObject::connect(&instance, &platform::SingleInstance::newChatRequested, integration.get(),
                         &platform::DesktopIntegration::newChat);
    }

    QQmlApplicationEngine engine;
    engine.setInitialProperties({{QStringLiteral("sessions"), QVariant::fromValue<QObject *>(&sessions)},
                                 {QStringLiteral("desktop"), QVariant::fromValue<QObject *>(integration.get())}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Canalis", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (integration) {
        integration->setWindow(window);
        integration->enableTray(QStringLiteral(":/canalis/data/icons/dev.canalis.Canalis.svg"));
        integration->enableGlobalShortcut();
    }

    if (cli.isSet(sizeOpt) && window) {
        const QStringList wh = cli.value(sizeOpt).split(u'x');
        if (wh.size() == 2)
            window->resize(wh[0].toInt(), wh[1].toInt());
    }

    if (!shotFile.isEmpty()) {
        if (cli.isSet(shotAtOpt)) {
            QTimer::singleShot(cli.value(shotAtOpt).toInt(), &app, takeShot);
        } else {
            // Never hang a test run.
            QTimer::singleShot(60000, &app, [] {
                qCritical("screenshot timed out");
                QCoreApplication::exit(4);
            });
        }
    }

    const int rc = QApplication::exec();
    if (cli.isSet(smokeOpt) && g_qmlWarnings > 0) {
        qCritical("smoke: %d QML warning(s)", g_qmlWarnings.load());
        return rc == 0 ? 1 : rc;
    }
    return rc;
}
