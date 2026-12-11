// A backend that replays recorded `claude` stream-json output (tests/fixtures/*.out.ndjson)
// through the real StreamJsonParser. For UI work and tests without live `claude` calls.
//
// - The fixtures are split into turns at each `result` line. Each send() plays the next turn;
//   after the last turn it starts again from the first.
// - Lines are emitted one per `lineDelayMs` so streaming looks real.
// - A permission request pauses the replay until respondPermission(). The recorded outcome
//   plays either way (a fixture recorded with "allow" still shows the allowed run).
// - In bypassPermissions mode (and acceptEdits, for edit tools) recorded permission requests
//   are skipped, as the CLI would not ask. Mode changes follow the CLI's rules.
// - interrupt() skips to the turn's `result` line, keeping any control_cancel_request on the
//   way, and reports it as error_during_execution, like the real CLI does.
#pragma once

#include "backends/claudecode/StreamJsonParser.h"
#include "core/IAgentBackend.h"

#include <QByteArray>
#include <QList>
#include <QStringList>
#include <QTimer>

namespace canalis::fake {

class FakeBackend final : public IAgentBackend {
    Q_OBJECT
public:
    explicit FakeBackend(const QStringList &fixtureFiles, QObject *parent = nullptr);

    void setLineDelayMs(int ms) { m_timer.setInterval(ms); }
    int turnCount() const { return static_cast<int>(m_turns.size()); }

    void start(const StartOptions &options) override;
    void send(const QString &text) override;
    void interrupt() override;
    void respondPermission(const QString &requestId, const PermissionReply &reply) override;
    // The answers given so far, in order (for tests).
    const QList<PermissionReply> &replies() const { return m_replies; }
    void setModel(const QString &model) override;
    void setPermissionMode(const QString &mode) override;
    void stop() override;

private:
    bool load(QString *error);
    void beginTurn();
    void step();
    void emitLater(const AgentEvent &event);
    bool modeAllows(const QString &toolName) const;

    QStringList m_files;
    QList<QList<QByteArray>> m_turns;
    qsizetype m_nextTurn = 0;
    QList<QByteArray> m_current; // lines of the turn being played; empty when idle
    qsizetype m_pos = 0;
    int m_queuedSends = 0;
    QString m_waitingPermission;
    QList<PermissionReply> m_replies;
    QString m_mode = QStringLiteral("default");
    bool m_allowBypass = false;
    bool m_interrupted = false;
    bool m_running = false;
    QTimer m_timer;
    claudecode::StreamJsonParser m_parser;
};

} // namespace canalis::fake
