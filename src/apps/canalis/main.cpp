// canalis: the desktop chat app.
//
//   canalis [--cwd DIR] [--model M] [--permission-mode MODE] [--claude PATH]
//   canalis --fake a_text,f_markdown [--fake-delay MS]     replay fixtures, no live calls
//
// For tests and screenshots:
//   --prompt TEXT (repeatable)  send these one after another once the window is up
//   --screenshot FILE           save the window after the last prompt's turn (or at --screenshot-at MS), then quit
//   --smoke                     exit 1 if QML logged any warning
//   --theme light|dark          override the system colour scheme
//   --size WxH                  window size
//   --auto-permission allow|always|deny   answer permission prompts by itself after 400 ms

#include "backends/claudecode/ClaudeCodeBackend.h"
#include "backends/fake/FakeBackend.h"
#include "core/ChatSession.h"
#include "ui/AppUtil.h"

#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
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

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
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
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("light or dark."), QStringLiteral("theme"));
    const QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("Window size, e.g. 960x760."),
                                     QStringLiteral("WxH"));
    const QCommandLineOption autoPermOpt(QStringLiteral("auto-permission"),
                                         QStringLiteral("Answer permission prompts by itself (tests): allow, always "
                                                        "or deny."),
                                         QStringLiteral("answer"));
    cli.addOptions({cwdOpt, modelOpt, modeOpt, claudeOpt, fakeOpt, fakeDelayOpt, promptOpt, shotOpt, shotAtOpt,
                    smokeOpt, themeOpt, sizeOpt, autoPermOpt});
    cli.process(app);

    if (cli.isSet(smokeOpt))
        g_previousHandler = qInstallMessageHandler(countingHandler);

    if (cli.isSet(themeOpt)) {
        // Applied in QML (Theme.qml); setColorScheme() is ignored by some platforms, e.g. offscreen.
        app::AppUtil::setThemeOverride(cli.value(themeOpt) == QLatin1String("dark") ? QStringLiteral("dark")
                                                                                     : QStringLiteral("light"));
    }

    StartOptions options;
    options.cwd = QDir(cli.isSet(cwdOpt) ? cli.value(cwdOpt) : QDir::currentPath()).absolutePath();
    options.model = cli.value(modelOpt);
    options.permissionMode = cli.value(modeOpt);

    IAgentBackend *backend = nullptr;
    if (cli.isSet(fakeOpt)) {
        auto *fake = new fake::FakeBackend(resolveFixtures(cli.value(fakeOpt)));
        fake->setLineDelayMs(cli.value(fakeDelayOpt).toInt());
        backend = fake;
    } else {
        auto *real = new claudecode::ClaudeCodeBackend;
        if (cli.isSet(claudeOpt))
            real->setProgram(cli.value(claudeOpt));
        backend = real;
    }
    ChatSession session(backend, options);
    QObject::connect(&app, &QGuiApplication::aboutToQuit, &session, &ChatSession::shutdown);

    QQmlApplicationEngine engine;
    engine.setInitialProperties({{QStringLiteral("chat"), QVariant::fromValue<QObject *>(&session)}});
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("Canalis", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    if (cli.isSet(sizeOpt) && window) {
        const QStringList wh = cli.value(sizeOpt).split(u'x');
        if (wh.size() == 2)
            window->resize(wh[0].toInt(), wh[1].toInt());
    }

    if (cli.isSet(autoPermOpt)) {
        const QString answer = cli.value(autoPermOpt);
        QObject::connect(&session.broker(), &PermissionBroker::requestPending, &session,
                         [&session, answer](const QString &requestId) {
                             QTimer::singleShot(400, &session, [&session, answer, requestId] {
                                 if (answer == QLatin1String("always"))
                                     session.allowAlways(requestId);
                                 else if (answer == QLatin1String("deny"))
                                     session.deny(requestId, QStringLiteral("Denied by --auto-permission."));
                                 else
                                     session.respondPermission(requestId, true);
                             });
                         });
    }

    session.start();

    // Scripted prompts: send the next one after each turn.
    auto prompts = std::make_shared<QStringList>(cli.values(promptOpt));
    auto sendNext = [&session, prompts] {
        if (prompts->isEmpty())
            return false;
        session.send(prompts->takeFirst());
        return true;
    };
    if (!prompts->isEmpty())
        QTimer::singleShot(200, &session, sendNext);

    const QString shotFile = cli.value(shotOpt);
    auto takeShot = [window, shotFile] {
        const QImage image = window ? window->grabWindow() : QImage();
        if (image.isNull() || !image.save(shotFile)) {
            qCritical("screenshot failed: %s", qPrintable(shotFile));
            QCoreApplication::exit(3);
            return;
        }
        qInfo("screenshot saved: %s", qPrintable(shotFile));
        QCoreApplication::quit();
    };
    if (!shotFile.isEmpty()) {
        if (cli.isSet(shotAtOpt)) {
            QTimer::singleShot(cli.value(shotAtOpt).toInt(), &app, takeShot);
        } else {
            QObject::connect(&session, &ChatSession::turnFinished, &app, [sendNext, takeShot, &app] {
                if (!sendNext())
                    QTimer::singleShot(600, &app, takeShot); // let the last frame settle
            });
            // Never hang a test run.
            QTimer::singleShot(60000, &app, [] {
                qCritical("screenshot timed out");
                QCoreApplication::exit(4);
            });
        }
    } else {
        QObject::connect(&session, &ChatSession::turnFinished, &app, [sendNext] { sendNext(); });
    }

    const int rc = QGuiApplication::exec();
    if (cli.isSet(smokeOpt) && g_qmlWarnings > 0) {
        qCritical("smoke: %d QML warning(s)", g_qmlWarnings.load());
        return rc == 0 ? 1 : rc;
    }
    return rc;
}
