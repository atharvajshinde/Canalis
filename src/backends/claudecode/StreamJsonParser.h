// Turns one line of `claude` stream-json output into normalized events.
// Pure: no process, no I/O. Unknown or malformed lines are logged and skipped.
#pragma once

#include "core/AgentEvent.h"

#include <QByteArrayView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QString>

#include <optional>
#include <vector>

Q_DECLARE_LOGGING_CATEGORY(lcStreamJson)

namespace canalis::claudecode {

// The CLI's answer to a control_request we sent (initialize, interrupt, set_model...).
struct ControlResponse {
    QString requestId;
    bool ok = false;
    QString error;    // set when !ok
    QJsonObject body; // the "response" object when ok
};

struct ParsedLine {
    std::vector<AgentEvent> events;
    std::optional<ControlResponse> controlResponse;
    // A control_request from the CLI that we don't handle (hook_callback, mcp_message...).
    // The backend must answer it with an error so the CLI does not wait forever.
    QString unsupportedRequestId;
    QString unsupportedSubtype;
    // The CLI withdrew one of its control requests (e.g. a permission prompt).
    QString cancelledRequestId;
    // The CLI's own version, when this line reports it.
    QString cliVersion;
};

class StreamJsonParser {
public:
    // `partialMessages`: the CLI runs with --include-partial-messages, so text and thinking
    // arrive as stream_event deltas and are ignored in the full assistant messages.
    explicit StreamJsonParser(bool partialMessages = true) : m_partial(partialMessages) {}

    ParsedLine parseLine(QByteArrayView line);
    // The same, for a message that is already parsed (session transcripts use the same shapes).
    ParsedLine parseObject(const QJsonObject &msg);

    // Plain words for a can_use_tool `permission_suggestions` list, e.g. "Allow all edits this session".
    // Empty if the list is empty or has nothing we can describe.
    static QString describeSuggestions(const QJsonArray &suggestions);

    // Models and slash commands from an initialize response body; nullopt if it has neither.
    static std::optional<BackendCapabilities> parseCapabilities(const QJsonObject &body);

    // Number of lines skipped because their type was unknown or they were malformed.
    int skippedLines() const { return m_skipped; }

private:
    void parseSystem(const QJsonObject &msg, ParsedLine &out);
    void parseStreamEvent(const QJsonObject &msg, ParsedLine &out);
    void parseAssistant(const QJsonObject &msg, ParsedLine &out);
    void parseUser(const QJsonObject &msg, ParsedLine &out);
    void parseResult(const QJsonObject &msg, ParsedLine &out);
    void parseControlRequest(const QJsonObject &msg, ParsedLine &out);
    void parseControlResponse(const QJsonObject &msg, ParsedLine &out);

    bool m_partial;
    int m_skipped = 0;
};

} // namespace canalis::claudecode
