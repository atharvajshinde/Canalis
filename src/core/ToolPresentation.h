// How a tool call is shown: which card, a one-line summary, a secondary line, a diff, a checklist.
// Pure functions over the tool name and its input. Knows the built-in Claude Code tools; anything
// else (MCP tools, future tools) gets the generic card.
#pragma once

#include "LineDiff.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace canalis::tools {

// "bash", "read", "edit", "write", "search", "web", "todo", "agent", "plan", "question", "generic".
QString cardKind(const QString &toolName);

// One line from the input: the Bash command, the file path (home as "~"), the pattern, URL...
QString summary(const QString &toolName, const QVariantMap &input);

// A secondary line: the Bash description, "lines 10–49" for Read, the agent type, the search path...
QString detail(const QString &toolName, const QVariantMap &input);

// The change an edit tool makes, from its input alone (Edit, MultiEdit, Write, NotebookEdit).
// Empty for other tools. Write shows every line as added: the old file is not known.
diff::Result diffFor(const QString &toolName, const QVariantMap &input);

// TodoWrite's list as [{text, status: "pending"|"in_progress"|"completed"}].
QVariantList todosFor(const QString &toolName, const QVariantMap &input);

// ExitPlanMode's plan (markdown), AskUserQuestion's questions as text, a long or multi-line
// Bash command. Empty otherwise.
QString longText(const QString &toolName, const QVariantMap &input);

// The result text as worth showing. For subagent calls this strips the CLI's hand-back frame
// around the report and returns its usage ("1 tool call · 22.7k tokens · 1.9 s") in `*note`.
// Anything it does not recognise is returned unchanged.
QString cleanOutput(const QString &toolName, const QString &content, QString *note = nullptr);

// A path with the home folder as "~".
QString tildePath(QString path);

// First line of `text`, trimmed, cut to `max` characters with an ellipsis.
QString oneLine(const QString &text, qsizetype max = 160);

} // namespace canalis::tools
