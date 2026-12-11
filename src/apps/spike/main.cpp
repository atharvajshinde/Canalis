// canalis-spike: headless check that Canalis can drive the `claude` CLI.
// Usage: canalis-spike [--cwd DIR] [--model M] [--resume ID] [--permission-mode MODE]
//                      [--record PREFIX] [--program PATH] "<prompt>"
// Prints one normalized event per line. Asks y/n for permission prompts. Ctrl+C interrupts the
// turn (second Ctrl+C quits).

#include "backends/claudecode/ClaudeCodeBackend.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QSocketNotifier>
#include <QTimer>
#include <QTextStream>

#include <csignal>
#include <deque>
#include <functional>
#include <sys/socket.h>
#include <unistd.h>

using namespace canalis;

namespace {

int g_signalFd[2] = {-1, -1};

void onSigint(int)
{
    const char c = 1;
    [[maybe_unused]] const auto n = ::write(g_signalFd[0], &c, 1);
}

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

void printLine(const QString &line)
{
    out() << line << Qt::endl; // endl flushes, so piped output is live
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("canalis-spike"));

    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Drive the claude CLI and print normalized events."));
    cli.addHelpOption();
    const QCommandLineOption cwdOpt(QStringLiteral("cwd"), QStringLiteral("Working folder."), QStringLiteral("dir"));
    const QCommandLineOption modelOpt(QStringLiteral("model"), QStringLiteral("Model alias or ID."),
                                      QStringLiteral("model"));
    const QCommandLineOption resumeOpt(QStringLiteral("resume"), QStringLiteral("Session ID to resume."),
                                       QStringLiteral("id"));
    const QCommandLineOption modeOpt(QStringLiteral("permission-mode"), QStringLiteral("Permission mode."),
                                     QStringLiteral("mode"));
    const QCommandLineOption recordOpt(QStringLiteral("record"),
                                       QStringLiteral("Write raw NDJSON to PREFIX.in.ndjson / PREFIX.out.ndjson."),
                                       QStringLiteral("prefix"));
    const QCommandLineOption programOpt(QStringLiteral("program"), QStringLiteral("Path to the claude CLI."),
                                        QStringLiteral("path"));
    cli.addOptions({cwdOpt, modelOpt, resumeOpt, modeOpt, recordOpt, programOpt});
    cli.addPositionalArgument(QStringLiteral("prompt"), QStringLiteral("The message to send."));
    cli.process(app);
    if (cli.positionalArguments().size() != 1)
        cli.showHelp(2);

    claudecode::ClaudeCodeBackend backend;
    if (cli.isSet(programOpt))
        backend.setProgram(cli.value(programOpt));
    if (cli.isSet(recordOpt))
        backend.setRecordPrefix(cli.value(recordOpt));

    // Ctrl+C -> interrupt (self-pipe, so the handler stays async-signal-safe).
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) != 0)
        qFatal("socketpair failed");
    QSocketNotifier sigNotifier(g_signalFd[1], QSocketNotifier::Read);
    int interrupts = 0;
    QObject::connect(&sigNotifier, &QSocketNotifier::activated, &app, [&] {
        char c = 0;
        [[maybe_unused]] const auto n = ::read(g_signalFd[1], &c, 1);
        if (++interrupts == 1) {
            printLine(QStringLiteral("[interrupt sent]"));
            backend.interrupt();
        } else {
            printLine(QStringLiteral("[quit]"));
            backend.stop();
            QCoreApplication::exit(130);
        }
    });
    struct sigaction sa {};
    sa.sa_handler = onSigint;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    ::sigaction(SIGINT, &sa, nullptr);

    // Permission prompts: answered one at a time from stdin, one line each:
    //   y = allow once, a = always allow (apply the CLI's suggestions), n [reason] = deny.
    std::deque<PermissionRequested> pending;
    QByteArray stdinBuffer;
    bool stdinEof = false;
    QSocketNotifier stdinNotifier(STDIN_FILENO, QSocketNotifier::Read);
    stdinNotifier.setEnabled(false);
    std::function<void()> answerBuffered;
    auto askNext = [&] {
        if (pending.empty()) {
            stdinNotifier.setEnabled(false);
            return;
        }
        const PermissionRequested &p = pending.front();
        out() << "allow " << p.toolName << "? [y/a/n reason] " << Qt::flush;
        // Answers piped in together are already buffered: use them before reading more.
        if (stdinBuffer.contains('\n') || stdinEof)
            QTimer::singleShot(0, &app, [&] { answerBuffered(); });
        else
            stdinNotifier.setEnabled(true);
    };
    answerBuffered = [&] {
        if (pending.empty())
            return;
        const qsizetype nl = stdinBuffer.indexOf('\n');
        if (nl < 0 && !stdinEof)
            return;
        const QString line = QString::fromUtf8(nl >= 0 ? stdinBuffer.left(nl) : stdinBuffer).trimmed();
        stdinBuffer.remove(0, nl >= 0 ? nl + 1 : stdinBuffer.size());
        const QString word = line.section(u' ', 0, 0).toLower();
        const PermissionRequested p = pending.front();
        pending.pop_front();
        PermissionReply reply;
        if (word == QLatin1String("y") || word == QLatin1String("yes"))
            reply = PermissionReply::allowOnce();
        else if (word == QLatin1String("a") || word == QLatin1String("always"))
            reply = PermissionReply::allowAlways();
        else
            reply = PermissionReply::deny(line.isEmpty() && stdinEof ? QStringLiteral("No answer (stdin closed).")
                                                                     : line.section(u' ', 1).trimmed());
        out() << '\n';
        printLine(QStringLiteral("[permission %1] %2")
                      .arg(!reply.allow ? QStringLiteral("denied")
                           : reply.always ? QStringLiteral("always allowed")
                                          : QStringLiteral("allowed"),
                           p.requestId));
        backend.respondPermission(p.requestId, reply);
        if (stdinEof && stdinBuffer.isEmpty())
            stdinNotifier.setEnabled(false); // further prompts will wait for Ctrl+C
        else
            askNext();
    };
    QObject::connect(&stdinNotifier, &QSocketNotifier::activated, &app, [&] {
        char buf[256];
        const auto n = ::read(STDIN_FILENO, buf, sizeof buf);
        if (n <= 0) {
            stdinEof = true;
            stdinNotifier.setEnabled(false);
        } else {
            stdinBuffer.append(buf, n);
        }
        answerBuffered();
    });

    int exitCode = 0;
    QObject::connect(&backend, &IAgentBackend::agentEvent, &app, [&](const AgentEvent &ev) {
        printLine(describe(ev));
        if (const auto *p = std::get_if<PermissionRequested>(&ev)) {
            pending.push_back(*p);
            if (pending.size() == 1)
                askNext();
        } else if (const auto *t = std::get_if<TurnFinished>(&ev)) {
            if (t->isError)
                exitCode = 1;
            backend.stop(); // one turn per run
        } else if (const auto *e = std::get_if<Error>(&ev)) {
            if (e->fatal)
                exitCode = 1;
        }
    });
    QObject::connect(&backend, &IAgentBackend::finished, &app, [&](int code) {
        printLine(QStringLiteral("[exit %1]").arg(code));
        QCoreApplication::exit(exitCode);
    });

    StartOptions options;
    options.cwd = cli.isSet(cwdOpt) ? QDir(cli.value(cwdOpt)).absolutePath() : QDir::currentPath();
    options.model = cli.value(modelOpt);
    options.resumeSessionId = cli.value(resumeOpt);
    options.permissionMode = cli.value(modeOpt);
    backend.start(options);
    backend.send(cli.positionalArguments().constFirst());
    return QCoreApplication::exec();
}
