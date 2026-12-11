// canalis-history: a dev tool for the transcript reader.
//
//   canalis-history [--root DIR] list          one line per session (what the sidebar would show)
//   canalis-history show FILE                  the conversation as history items
//   canalis-history [--root DIR] check         read every transcript; report timing, skipped lines
//                                              and sessions whose shown branch leaves records out

#include "backends/claudecode/Transcript.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QTextStream>

using namespace canalis;

namespace {

QStringList transcripts(const QString &root)
{
    QStringList out;
    QDirIterator projects(root, QDir::Dirs | QDir::NoDotAndDotDot);
    while (projects.hasNext()) {
        const QDir dir(projects.next());
        for (const QString &f : dir.entryList({QStringLiteral("*.jsonl")}, QDir::Files))
            out << dir.filePath(f);
    }
    out.sort();
    return out;
}

QString describeItem(const HistoryItem &item)
{
    if (const auto *p = std::get_if<HistoryPrompt>(&item))
    {
        QStringList files;
        for (const QVariant &a : p->attachments)
            files << a.toMap().value(QStringLiteral("kind")).toString() + u':' + a.toMap().value(QStringLiteral("name")).toString();
        return QStringLiteral("[prompt %1] %2%3")
            .arg(p->time.toString(Qt::ISODate), p->text.left(200),
                 files.isEmpty() ? QString() : QStringLiteral(" [attached ") + files.join(QStringLiteral(", ")) + u']');
    }
    if (const auto *m = std::get_if<HistoryMarker>(&item))
        return QStringLiteral("[marker] ") + m->text;
    return describe(std::get<AgentEvent>(item));
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Read claude session transcripts the way Canalis does."));
    cli.addHelpOption();
    const QCommandLineOption rootOpt(QStringLiteral("root"), QStringLiteral("Projects folder."), QStringLiteral("dir"),
                                     claudecode::defaultProjectsRoot());
    cli.addOption(rootOpt);
    cli.addPositionalArgument(QStringLiteral("command"), QStringLiteral("list, show FILE or check."));
    cli.process(app);
    const QStringList args = cli.positionalArguments();
    QTextStream out(stdout);
    if (args.isEmpty())
        cli.showHelp(2);

    const QString cmd = args.first();
    if (cmd == QLatin1String("show") && args.size() == 2) {
        const Transcript t = claudecode::loadTranscript(args.at(1));
        out << "session " << t.sessionId << " cwd " << t.cwd << " model " << t.model << " records "
            << t.branchRecords << "/" << t.fileRecords << " skipped " << t.skippedLines << "\n";
        for (const HistoryItem &item : t.items)
            out << describeItem(item) << "\n";
        return t.error.isEmpty() ? 0 : 1;
    }
    if (cmd == QLatin1String("list")) {
        for (const QString &path : transcripts(cli.value(rootOpt))) {
            const SessionSummary s = claudecode::summarizeTranscript(path);
            if (s.sessionId.isEmpty())
                continue;
            out << s.updated.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm")) << "  " << s.sessionId.left(8)
                << "  " << qSetFieldWidth(4) << s.prompts << qSetFieldWidth(0) << "  " << s.cwd << "  |  " << s.title
                << "\n";
        }
        return 0;
    }
    if (cmd == QLatin1String("check")) {
        const QStringList files = transcripts(cli.value(rootOpt));
        QElapsedTimer timer;
        timer.start();
        qint64 bytes = 0;
        int listed = 0;
        QString search;
        for (const QString &path : files) {
            search.clear();
            const SessionSummary s = claudecode::summarizeTranscript(path, &search);
            bytes += s.size;
            listed += s.sessionId.isEmpty() ? 0 : 1;
        }
        const qint64 summarizeMs = timer.restart();
        int items = 0;
        for (const QString &path : files) {
            const Transcript t = claudecode::loadTranscript(path);
            items += static_cast<int>(t.items.size());
            if (t.skippedLines > 0 || t.branchRecords < t.fileRecords || !t.error.isEmpty()) {
                out << QFileInfo(path).fileName().left(8) << ": branch " << t.branchRecords << "/" << t.fileRecords
                    << " skipped " << t.skippedLines << (t.error.isEmpty() ? QString() : u' ' + t.error) << "\n";
            }
        }
        const qint64 loadMs = timer.elapsed();
        out << files.size() << " files, " << bytes / (1024 * 1024) << " MB, " << listed << " listed. summarize "
            << summarizeMs << " ms, load " << loadMs << " ms, " << items << " items\n";
        return 0;
    }
    cli.showHelp(2);
}
