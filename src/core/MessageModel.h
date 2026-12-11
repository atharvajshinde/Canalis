// The rows of one chat, as a list model for the QML chat view.
// Rows: user message, assistant text (markdown), thinking, tool call, permission request,
// error, and a per-turn footer. Streaming text is buffered and re-parsed at most once per frame.
//
// Tool rows are cards: a summary line, plus a diff, checklist, output or nested calls depending on
// the tool. A permission request for a tool that already has a row is shown on that row; only
// requests without one (e.g. from a subagent) get a row of their own. Tool calls made by a
// subagent are listed inside the subagent's card.
#pragma once

#include "AgentEvent.h"
#include "markdown/MarkdownBlockModel.h"

#include <QAbstractListModel>
#include <QHash>
#include <QTimer>
#include <QVariantMap>

#include <vector>

namespace canalis {

class MessageModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum class Kind { User, Assistant, Thinking, Tool, Permission, Error, TurnInfo };

    enum Roles {
        KindRole = Qt::UserRole + 1, // "user", "assistant", "thinking", "tool", "permission", "error", "turnInfo"
        TextRole,                    // user/thinking/error/footer text, or the raw markdown
        BlocksRole,                  // MarkdownBlockModel* for assistant rows and plan cards
        StreamingRole,
        ToolNameRole,
        ToolSummaryRole,     // one line from the tool input (command, path, pattern...)
        ToolStatusRole,      // "running", "done", "error", "stopped"
        ToolDetailRole,      // secondary line from the input (description, line range...)
        RequestIdRole,       // set while/after a permission request belongs to the row
        PermissionStateRole, // "", "pending", "allowed", "denied", "cancelled", "auto"
        DetailRole,          // permission/footer secondary text
        CardRole,            // ToolPresentation::cardKind
        ToolOutputRole,      // the tool result text, capped
        OutputLinesRole,     // number of lines in the full result
        InputTextRole,       // the input as indented JSON, for generic cards
        DiffRole,            // [{kind, oldNo, newNo, text}] for edit tools
        DiffStatsRole,       // "+3 −1", empty without a diff
        TodosRole,           // [{text, status}] for TodoWrite
        LongTextRole,        // plan text, questions
        ChildrenRole,        // subagent activity: [{kind: "tool"|"text", name, summary, status, text}]
        ExpandedRole,
        AlwaysLabelRole,     // words for "Always allow", empty: no such button
        AttachmentsRole,     // user rows: [{name, kind, size, thumbnail}]
    };

    struct Item {
        Kind kind = Kind::User;
        QString text;
        markdown::MarkdownBlockModel *blocks = nullptr; // owned by the model (QObject child)
        bool streaming = false;
        bool dirty = false; // text changed, blocks not re-parsed yet
        QString toolUseId;
        QString toolName;
        QString toolSummary;
        QString toolStatus;
        QString toolDetail;
        QString requestId;
        QString permissionState;
        QString detail;
        QString card;
        QString toolOutput;
        int outputLines = 0;
        QString inputText;
        QVariantList diff;
        QString diffStats;
        QVariantList todos;
        QString longText;
        QVariantList children;
        bool expanded = false;
        QString alwaysLabel;
        QVariantList attachments;
    };

    // Longest tool output kept per row. Longer output is cut, with a note.
    static constexpr qsizetype kMaxOutputChars = 64 * 1024;
    static constexpr int kMaxOutputLines = 2000;

    explicit MessageModel(QObject *parent = nullptr);
    ~MessageModel() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return static_cast<int>(m_items.size()); }
    const Item &item(int row) const { return m_items.at(static_cast<size_t>(row)); }

    void appendUser(const QString &text, const QVariantList &attachments = {});
    void appendAssistantText(const QString &delta);
    void appendThinking(const QString &delta);
    // A tool call. With a known parentToolUseId it is listed inside that (subagent) card.
    void addTool(const ToolUseStarted &tool);
    void finishTool(const ToolResult &result);
    // Text a subagent wrote, shown inside its card.
    void appendSubagentText(const QString &parentToolUseId, const QString &delta);
    // A permission request. Goes onto the tool's row if there is one, else a row of its own.
    void addPermission(const PermissionRequested &request, const QString &alwaysLabel);
    void setPermissionState(const QString &requestId, const QString &state);
    void addError(const QString &message);
    void addTurnInfo(const QString &text, const QString &detail);

    // Close streaming rows; still-pending permissions become `cancelled`, running tools `toolStatus`.
    void endTurn(const QString &runningToolStatus = QStringLiteral("stopped"));
    // Re-parse dirty markdown rows now (normally done by a timer).
    void flush();
    void clear();

    // Open or close a card's body. Kept in the model so it survives delegate recycling.
    Q_INVOKABLE void setExpanded(int row, bool expanded);
    // The first row (from the end) holding this request, or -1.
    Q_INVOKABLE int rowOfRequest(const QString &requestId) const;

    void setDark(bool dark);

    // One line describing a tool input, e.g. the Bash command or the file path.
    static QString summarizeToolInput(const QString &toolName, const QVariantMap &input);

signals:
    void countChanged();

private:
    void append(Item item);
    void closeStreaming();
    void changed(size_t row, const QList<int> &roles = {});
    int findToolRow(const QString &toolUseId) const;
    static void fillToolCard(Item &it, const QString &name, const QVariantMap &input);
    void attachPlanBlocks(Item &it);

    std::vector<Item> m_items;
    QHash<QString, QString> m_childParent; // subagent tool_use_id -> parent tool_use_id
    QTimer m_flushTimer;
    bool m_dark = false;
};

} // namespace canalis
