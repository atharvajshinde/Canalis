// Drives the official `claude` CLI in headless stream-json mode. One process per session.
#pragma once

#include "StreamJsonParser.h"
#include "core/IAgentBackend.h"

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QProcess>

#include <memory>

namespace canalis::claudecode {

class ClaudeCodeBackend final : public IAgentBackend {
    Q_OBJECT
public:
    explicit ClaudeCodeBackend(QObject *parent = nullptr);
    ~ClaudeCodeBackend() override;

    // Path or name of the CLI. Default: "claude" from PATH.
    void setProgram(const QString &program) { m_program = program; }
    // Write raw NDJSON of both directions to <prefix>.in.ndjson and <prefix>.out.ndjson.
    void setRecordPrefix(const QString &prefix) { m_recordPrefix = prefix; }

    void start(const StartOptions &options) override;
    void send(const QString &text) override;
    void interrupt() override;
    void respondPermission(const QString &requestId, const PermissionReply &reply) override;
    void setModel(const QString &model) override;
    void setPermissionMode(const QString &mode) override;
    void stop() override;

    // The argument list `start()` uses; public for tests and logs.
    static QStringList buildArguments(const StartOptions &options);

private:
    void onStdout();
    void onStderr();
    void onFinished(int exitCode, QProcess::ExitStatus status);
    void handleLine(QByteArrayView line);
    void checkVersion(const QString &version);
    QString sendControlRequest(QJsonObject request);
    void writeMessage(const QJsonObject &message);

    QString m_program = QStringLiteral("claude");
    QString m_recordPrefix;
    QProcess m_process;
    StreamJsonParser m_parser;
    QByteArray m_stdoutBuffer;
    QByteArray m_stderrTail; // last few KB, shown if the process dies
    std::unique_ptr<QFile> m_recordIn;
    std::unique_ptr<QFile> m_recordOut;
    QHash<QString, PermissionRequested> m_pendingPermissions; // requestId -> the request
    QHash<QString, QString> m_pendingControl;              // requestId -> subtype we sent
    int m_requestCounter = 0;
    bool m_versionChecked = false;
    bool m_stopping = false;
};

} // namespace canalis::claudecode
