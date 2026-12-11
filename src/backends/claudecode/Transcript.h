// Reads the session transcripts the `claude` CLI keeps in ~/.claude/projects/<folder>/<uuid>.jsonl.
//
// The format is internal to the CLI, so everything about it lives here, read-only and tolerant:
// unknown record types are ignored, malformed lines are counted and skipped. See docs/history.md.
//
// - summarizeTranscript(): one pass for the sidebar (title, folder, times, prompt count) plus text
//   for search. Skips the big records it has no use for without parsing them.
// - loadTranscript(): the conversation as HistoryItems, following the parentUuid chain from the
//   last message back, so rewound branches are left out and compactions are crossed. Subagent
//   calls are read from <uuid>/subagents/ and nested under their Agent card.
#pragma once

#include "core/History.h"

#include <QString>

namespace canalis::claudecode {

// $CLAUDE_CONFIG_DIR/projects, or ~/.claude/projects.
QString defaultProjectsRoot();

// The folder name the CLI uses for a working folder: every character that is not a letter or
// digit becomes '-'. Lossy, so the real folder always comes from the records.
QString encodeProjectDir(const QString &cwd);

// Longest search text kept per session.
inline constexpr qsizetype kMaxSearchChars = 64 * 1024;

// `searchText` (optional) receives the prompts and assistant text, capped at kMaxSearchChars.
// Returns a summary with an empty sessionId if the file has no conversation in it.
SessionSummary summarizeTranscript(const QString &path, QString *searchText = nullptr);

Transcript loadTranscript(const QString &path);

// A user prompt as the CLI stored it, turned into what the user typed. Command wrappers become
// "/name args", shell escapes "! cmd". Empty for records that are not something the user typed
// (command output, caveats, reminders).
QString promptText(const QString &raw);

} // namespace canalis::claudecode
