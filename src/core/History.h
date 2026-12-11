// Past conversations, as the app sees them. Backend-neutral: a backend's transcript reader turns its
// own files into these.
#pragma once

#include "AgentEvent.h"

#include <QDateTime>
#include <QString>
#include <QVariantList>

#include <variant>
#include <vector>

namespace canalis {

// One conversation in the sidebar.
struct SessionSummary {
    QString sessionId;
    QString path;        // the transcript file
    QString cwd;         // the folder it ran in ("project")
    QString title;       // best title: app rename, else the backend's title, else the first prompt
    QString backendTitle; // the title the backend stored (custom, then generated), may be empty
    QString firstPrompt; // first line of the first prompt, shortened
    QString model;       // last model used, real ID
    QString gitBranch;
    QDateTime created;
    QDateTime updated;   // last message
    int prompts = 0;     // user prompts (not tool results)
    qint64 size = 0;     // file size, for the cache
    qint64 mtimeMs = 0;  // file mtime, for the cache
};

// A user prompt from a past turn.
struct HistoryPrompt {
    QString text;
    QDateTime time;
    QVariantList attachments = {}; // [{name, kind, size, thumbnail}], as attachments::pastView
};

// A line between turns: "Conversation compacted", "Stopped".
struct HistoryMarker {
    QString text;
    QString detail;
};

// A past conversation is replayed into a MessageModel as prompts, markers and the same events a
// live backend emits (TextDelta, ThinkingDelta, ToolUseStarted, ToolResult, Error).
using HistoryItem = std::variant<HistoryPrompt, HistoryMarker, AgentEvent>;

struct Transcript {
    QString sessionId;
    QString cwd;
    QString model;
    std::vector<HistoryItem> items;
    int skippedLines = 0; // malformed lines
    int fileRecords = 0;  // user/assistant records in the file
    int branchRecords = 0; // of those, on the branch shown (fewer when the chat was rewound)
    QString error;        // set when the file could not be read at all
};

} // namespace canalis
