// Normalized events every backend emits. The UI only sees these, never backend JSON.
#pragma once

#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <variant>

namespace canalis {

// The backend process is up and has told us about itself.
struct SessionStarted {
    QString sessionId;
    QString model;          // real model ID, e.g. "claude-haiku-5-5"
    QString cwd;
    QString permissionMode; // "default", "acceptEdits", "plan", ...
    QString backendVersion; // e.g. "2.1.341"
    QStringList tools;
    QStringList slashCommands;
};

// A piece of streamed assistant text.
struct TextDelta {
    QString text;
    QString parentToolUseId; // non-empty when it comes from a subagent
};

// A piece of streamed thinking.
struct ThinkingDelta {
    QString text;
    QString parentToolUseId;
};

// The model asked to run a tool. `input` is the complete tool input.
struct ToolUseStarted {
    QString toolUseId;
    QString name;
    QVariantMap input;
    QString parentToolUseId;
};

// A tool finished. `content` is flattened to text; images are dropped for now.
struct ToolResult {
    QString toolUseId;
    QString content;
    bool isError = false;
    QString parentToolUseId;
};

// The backend wants the user to allow or deny a tool call.
// Answer with IAgentBackend::respondPermission(requestId, ...).
struct PermissionRequested {
    QString requestId;
    QString toolUseId;
    QString toolName;
    QVariantMap input;
    QString title;          // human wording from the backend, may be empty
    QString description;    // may be empty
    QString decisionReason; // may be empty
    // What "Always allow" would do, in plain words ("Allow all edits this session"). Empty: the
    // backend offered no rule, and the app may keep its own per-session rule instead.
    QString alwaysAllowLabel;
    // Backend-specific rules behind `alwaysAllowLabel`. Opaque to the UI; handed back to the
    // backend on an "always" answer.
    QVariantList suggestions;
};

// The backend withdrew a PermissionRequested; no answer is needed any more.
struct PermissionCancelled {
    QString requestId;
};

// The session's permission mode changed ("default", "acceptEdits", "plan", "auto",
// "dontAsk", "bypassPermissions"), because we asked or the agent switched it.
struct PermissionModeChanged {
    QString mode;
};

struct Usage {
    qint64 inputTokens = 0;
    qint64 outputTokens = 0;
    qint64 cacheReadTokens = 0;
    qint64 cacheCreationTokens = 0;
};

// One user turn ended (success, error or interrupt).
struct TurnFinished {
    QString sessionId;
    QString subtype;    // "success", "error_during_execution", ...
    bool isError = false;
    QString resultText; // final text of the turn, may be empty
    QString stopReason; // "end_turn", "tool_use", ... may be empty
    double costUsd = 0.0;
    Usage usage;
    qint64 durationMs = 0;
    int numTurns = 0;
};

// A model the backend offers (from its startup handshake).
struct ModelInfo {
    QString value;         // what to pass to setModel / --model: an alias ("opus") or a full ID
    QString resolvedModel; // the real model ID it stands for, may be empty
    QString displayName;   // the backend's own name, e.g. "Opus 5.5"
    QString description;
    QStringList effortLevels; // empty: no effort setting
    bool secondary = false;   // older or less common: listed under "More models"
};

// A slash command the backend understands ("compact", "review", a skill...). `name` has no "/".
struct SlashCommand {
    QString name;
    QString description;
    QString argumentHint;
};

// What the backend offers: models and slash commands. Sent once it has started.
struct BackendCapabilities {
    QList<ModelInfo> models;
    QList<SlashCommand> commands;
};

// The model was switched (after IAgentBackend::setModel). `model` is what was asked for.
struct ModelChanged {
    QString model;
};

// Something went wrong that the user should see.
struct Error {
    QString message;
    bool fatal = false; // the session can't continue
};

using AgentEvent = std::variant<SessionStarted, TextDelta, ThinkingDelta, ToolUseStarted, ToolResult,
                                PermissionRequested, PermissionCancelled, PermissionModeChanged, TurnFinished,
                                Error, BackendCapabilities, ModelChanged>;

// The answer to a PermissionRequested.
struct PermissionReply {
    bool allow = false;
    // Allow, and apply the request's `suggestions` so the backend stops asking.
    bool always = false;
    // Deny only: why. It reaches the model as the tool result. Empty: a default message.
    QString denyMessage;
    // Allow only: replaces the tool input. Empty: keep the original input.
    QVariantMap updatedInput;

    static PermissionReply allowOnce() { return {true, false, {}, {}}; }
    static PermissionReply allowAlways() { return {true, true, {}, {}}; }
    static PermissionReply deny(const QString &message = {}) { return {false, false, message, {}}; }
};

// One-line description, used by the spike app, tests and logs.
QString describe(const AgentEvent &event);

} // namespace canalis

Q_DECLARE_METATYPE(canalis::AgentEvent)
