#include "MessageModel.h"

#include "ToolPresentation.h"

#include <QJsonDocument>
#include <QJsonObject>

namespace canalis {

namespace {
constexpr int kFlushIntervalMs = 33; // about one re-parse per frame at 30 fps
constexpr qsizetype kMaxChildText = 2000;

QString kindName(MessageModel::Kind kind)
{
    switch (kind) {
    case MessageModel::Kind::User:
        return QStringLiteral("user");
    case MessageModel::Kind::Assistant:
        return QStringLiteral("assistant");
    case MessageModel::Kind::Thinking:
        return QStringLiteral("thinking");
    case MessageModel::Kind::Tool:
        return QStringLiteral("tool");
    case MessageModel::Kind::Permission:
        return QStringLiteral("permission");
    case MessageModel::Kind::Error:
        return QStringLiteral("error");
    case MessageModel::Kind::TurnInfo:
        return QStringLiteral("turnInfo");
    }
    return {};
}

// Cuts long output to the row limits and says so.
QString capOutput(const QString &content, int *lineCount)
{
    const QString trimmed = content.endsWith(u'\n') ? content.chopped(1) : content;
    *lineCount = trimmed.isEmpty() ? 0 : static_cast<int>(trimmed.count(u'\n')) + 1;
    QString out = trimmed;
    bool cut = false;
    if (*lineCount > MessageModel::kMaxOutputLines) {
        qsizetype pos = -1;
        for (int i = 0; i < MessageModel::kMaxOutputLines; ++i)
            pos = out.indexOf(u'\n', pos + 1);
        out.truncate(pos);
        cut = true;
    }
    if (out.size() > MessageModel::kMaxOutputChars) {
        out.truncate(MessageModel::kMaxOutputChars);
        cut = true;
    }
    if (cut)
        out += QStringLiteral("\n… (cut; %1 lines in total)").arg(*lineCount);
    return out;
}

} // namespace

MessageModel::MessageModel(QObject *parent) : QAbstractListModel(parent)
{
    m_flushTimer.setSingleShot(true);
    m_flushTimer.setInterval(kFlushIntervalMs);
    connect(&m_flushTimer, &QTimer::timeout, this, &MessageModel::flush);
}

MessageModel::~MessageModel() = default;

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return {};
    const Item &it = m_items[static_cast<size_t>(index.row())];
    switch (role) {
    case KindRole:
        return kindName(it.kind);
    case TextRole:
        return it.text;
    case BlocksRole:
        return QVariant::fromValue(static_cast<QObject *>(it.blocks));
    case StreamingRole:
        return it.streaming;
    case ToolNameRole:
        return it.toolName;
    case ToolSummaryRole:
        return it.toolSummary;
    case ToolStatusRole:
        return it.toolStatus;
    case ToolDetailRole:
        return it.toolDetail;
    case RequestIdRole:
        return it.requestId;
    case PermissionStateRole:
        return it.permissionState;
    case DetailRole:
        return it.detail;
    case CardRole:
        return it.card;
    case ToolOutputRole:
        return it.toolOutput;
    case OutputLinesRole:
        return it.outputLines;
    case InputTextRole:
        return it.inputText;
    case DiffRole:
        return it.diff;
    case DiffStatsRole:
        return it.diffStats;
    case TodosRole:
        return it.todos;
    case LongTextRole:
        return it.longText;
    case ChildrenRole:
        return it.children;
    case ExpandedRole:
        return it.expanded;
    case AlwaysLabelRole:
        return it.alwaysLabel;
    case AttachmentsRole:
        return it.attachments;
    default:
        return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {{KindRole, "kind"},
            {TextRole, "text"},
            {BlocksRole, "blocks"},
            {StreamingRole, "streaming"},
            {ToolNameRole, "toolName"},
            {ToolSummaryRole, "toolSummary"},
            {ToolStatusRole, "toolStatus"},
            {ToolDetailRole, "toolDetail"},
            {RequestIdRole, "requestId"},
            {PermissionStateRole, "permissionState"},
            {DetailRole, "detail"},
            {CardRole, "card"},
            {ToolOutputRole, "toolOutput"},
            {OutputLinesRole, "outputLines"},
            {InputTextRole, "inputText"},
            {DiffRole, "diff"},
            {DiffStatsRole, "diffStats"},
            {TodosRole, "todos"},
            {LongTextRole, "longText"},
            {ChildrenRole, "steps"},
            {ExpandedRole, "expanded"},
            {AlwaysLabelRole, "alwaysLabel"},
            {AttachmentsRole, "attachments"}};
}

void MessageModel::append(Item item)
{
    const int row = count();
    beginInsertRows({}, row, row);
    m_items.push_back(std::move(item));
    endInsertRows();
    emit countChanged();
}

void MessageModel::changed(size_t row, const QList<int> &roles)
{
    const QModelIndex idx = index(static_cast<int>(row));
    emit dataChanged(idx, idx, roles);
}

int MessageModel::findToolRow(const QString &toolUseId) const
{
    if (toolUseId.isEmpty())
        return -1;
    for (size_t i = m_items.size(); i-- > 0;) {
        const Item &it = m_items[i];
        if ((it.kind == Kind::Tool || it.kind == Kind::Permission) && it.toolUseId == toolUseId)
            return static_cast<int>(i);
    }
    return -1;
}

int MessageModel::rowOfRequest(const QString &requestId) const
{
    if (requestId.isEmpty())
        return -1;
    for (size_t i = m_items.size(); i-- > 0;) {
        if (m_items[i].requestId == requestId)
            return static_cast<int>(i);
    }
    return -1;
}

void MessageModel::fillToolCard(Item &it, const QString &name, const QVariantMap &input)
{
    it.toolName = name;
    it.card = tools::cardKind(name);
    it.toolSummary = tools::summary(name, input);
    it.toolDetail = tools::detail(name, input);
    const diff::Result d = tools::diffFor(name, input);
    it.diff = diff::toVariantList(d);
    if (!d.lines.empty())
        it.diffStats = QStringLiteral("+%1 −%2").arg(d.added).arg(d.removed);
    it.todos = tools::todosFor(name, input);
    it.longText = tools::longText(name, input);
    if (it.card == QLatin1String("generic") && !input.isEmpty())
        it.inputText = QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(input)).toJson(QJsonDocument::Indented))
                           .trimmed();
}

void MessageModel::attachPlanBlocks(Item &it)
{
    // Plans are markdown: render them like assistant text.
    if (it.card != QLatin1String("plan") || it.longText.isEmpty())
        return;
    it.blocks = new markdown::MarkdownBlockModel(this);
    it.blocks->setDark(m_dark);
    it.blocks->setMarkdown(it.longText);
}

void MessageModel::appendUser(const QString &text, const QVariantList &attachments)
{
    closeStreaming();
    Item it;
    it.kind = Kind::User;
    it.text = text;
    it.attachments = attachments;
    append(std::move(it));
}

void MessageModel::appendAssistantText(const QString &delta)
{
    if (delta.isEmpty())
        return;
    if (!m_items.empty() && m_items.back().kind == Kind::Assistant && m_items.back().streaming) {
        m_items.back().text += delta;
        m_items.back().dirty = true;
        if (!m_flushTimer.isActive())
            m_flushTimer.start();
        return;
    }
    closeStreaming();
    Item it;
    it.kind = Kind::Assistant;
    it.text = delta;
    it.streaming = true;
    it.blocks = new markdown::MarkdownBlockModel(this);
    it.blocks->setDark(m_dark);
    it.blocks->setMarkdown(delta);
    append(std::move(it));
}

void MessageModel::appendThinking(const QString &delta)
{
    if (delta.isEmpty())
        return;
    if (!m_items.empty() && m_items.back().kind == Kind::Thinking && m_items.back().streaming) {
        m_items.back().text += delta;
        m_items.back().dirty = true;
        if (!m_flushTimer.isActive())
            m_flushTimer.start();
        return;
    }
    closeStreaming();
    Item it;
    it.kind = Kind::Thinking;
    it.text = delta;
    it.streaming = true;
    append(std::move(it));
}

void MessageModel::addTool(const ToolUseStarted &tool)
{
    if (!tool.parentToolUseId.isEmpty()) {
        const int parentRow = findToolRow(tool.parentToolUseId);
        if (parentRow >= 0) {
            Item &parent = m_items[static_cast<size_t>(parentRow)];
            parent.children.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("tool")},
                                               {QStringLiteral("id"), tool.toolUseId},
                                               {QStringLiteral("name"), tool.name},
                                               {QStringLiteral("summary"), tools::summary(tool.name, tool.input)},
                                               {QStringLiteral("status"), QStringLiteral("running")}});
            m_childParent.insert(tool.toolUseId, tool.parentToolUseId);
            changed(static_cast<size_t>(parentRow), {ChildrenRole});
            return;
        }
        // Parent unknown (e.g. a resumed turn): show it like any other call.
    }
    closeStreaming();
    Item it;
    it.kind = Kind::Tool;
    it.toolUseId = tool.toolUseId;
    it.toolStatus = QStringLiteral("running");
    fillToolCard(it, tool.name, tool.input);
    attachPlanBlocks(it);
    append(std::move(it));
}

void MessageModel::finishTool(const ToolResult &result)
{
    const QString status = result.isError ? QStringLiteral("error") : QStringLiteral("done");

    if (const auto parentId = m_childParent.constFind(result.toolUseId); parentId != m_childParent.cend()) {
        const int parentRow = findToolRow(*parentId);
        if (parentRow < 0)
            return;
        Item &parent = m_items[static_cast<size_t>(parentRow)];
        for (QVariant &child : parent.children) {
            QVariantMap c = child.toMap();
            if (c.value(QStringLiteral("id")).toString() != result.toolUseId)
                continue;
            c.insert(QStringLiteral("status"), status);
            if (result.isError)
                c.insert(QStringLiteral("text"), tools::oneLine(result.content));
            child = c;
            changed(static_cast<size_t>(parentRow), {ChildrenRole});
            break;
        }
        return;
    }

    const int row = findToolRow(result.toolUseId);
    if (row < 0)
        return;
    Item &it = m_items[static_cast<size_t>(row)];
    it.toolStatus = status;
    QString note;
    it.toolOutput = capOutput(tools::cleanOutput(it.toolName, result.content, &note), &it.outputLines);
    QList<int> roles{ToolStatusRole, ToolOutputRole, OutputLinesRole};
    if (!note.isEmpty()) {
        it.toolDetail = it.toolDetail.isEmpty() ? note : it.toolDetail + QStringLiteral(" · ") + note;
        roles << ToolDetailRole;
    }
    changed(static_cast<size_t>(row), roles);
}

void MessageModel::appendSubagentText(const QString &parentToolUseId, const QString &delta)
{
    if (delta.isEmpty())
        return;
    const int parentRow = findToolRow(parentToolUseId);
    if (parentRow < 0)
        return;
    Item &parent = m_items[static_cast<size_t>(parentRow)];
    QVariantMap last = parent.children.isEmpty() ? QVariantMap() : parent.children.last().toMap();
    if (last.value(QStringLiteral("kind")).toString() == QLatin1String("text")) {
        QString text = last.value(QStringLiteral("text")).toString() + delta;
        if (text.size() > kMaxChildText)
            text = QChar(0x2026) + text.right(kMaxChildText);
        last.insert(QStringLiteral("text"), text);
        parent.children.last() = last;
    } else {
        parent.children.append(QVariantMap{{QStringLiteral("kind"), QStringLiteral("text")},
                                           {QStringLiteral("text"), delta}});
    }
    changed(static_cast<size_t>(parentRow), {ChildrenRole});
}

void MessageModel::addPermission(const PermissionRequested &request, const QString &alwaysLabel)
{
    const int toolRow = findToolRow(request.toolUseId);
    if (toolRow >= 0 && m_items[static_cast<size_t>(toolRow)].kind == Kind::Tool) {
        Item &it = m_items[static_cast<size_t>(toolRow)];
        it.requestId = request.requestId;
        it.permissionState = QStringLiteral("pending");
        it.alwaysLabel = alwaysLabel;
        it.detail = request.decisionReason;
        changed(static_cast<size_t>(toolRow), {RequestIdRole, PermissionStateRole, AlwaysLabelRole, DetailRole});
        return;
    }
    closeStreaming();
    Item it;
    it.kind = Kind::Permission;
    it.requestId = request.requestId;
    it.toolUseId = request.toolUseId;
    it.permissionState = QStringLiteral("pending");
    it.alwaysLabel = alwaysLabel;
    it.detail = request.decisionReason;
    fillToolCard(it, request.toolName, request.input);
    attachPlanBlocks(it);
    // A subagent's call: say whose.
    if (const auto parent = m_childParent.constFind(request.toolUseId); parent != m_childParent.cend()) {
        const int parentRow = findToolRow(*parent);
        if (parentRow >= 0)
            it.detail = QStringLiteral("Asked by the subagent “%1”").arg(m_items[static_cast<size_t>(parentRow)].toolSummary);
    }
    append(std::move(it));
}

void MessageModel::setPermissionState(const QString &requestId, const QString &state)
{
    const int row = rowOfRequest(requestId);
    if (row < 0)
        return;
    m_items[static_cast<size_t>(row)].permissionState = state;
    changed(static_cast<size_t>(row), {PermissionStateRole});
}

void MessageModel::addError(const QString &message)
{
    closeStreaming();
    Item it;
    it.kind = Kind::Error;
    it.text = message;
    append(std::move(it));
}

void MessageModel::addTurnInfo(const QString &text, const QString &detail)
{
    closeStreaming();
    Item it;
    it.kind = Kind::TurnInfo;
    it.text = text;
    it.detail = detail;
    append(std::move(it));
}

void MessageModel::endTurn(const QString &runningToolStatus)
{
    closeStreaming();
    for (size_t i = 0; i < m_items.size(); ++i) {
        Item &it = m_items[i];
        QList<int> roles;
        if (it.permissionState == QLatin1String("pending")) {
            it.permissionState = QStringLiteral("cancelled");
            roles << PermissionStateRole;
        }
        if (it.kind == Kind::Tool && it.toolStatus == QLatin1String("running")) {
            it.toolStatus = runningToolStatus;
            roles << ToolStatusRole;
        }
        bool childChanged = false;
        for (QVariant &child : it.children) {
            QVariantMap c = child.toMap();
            if (c.value(QStringLiteral("status")).toString() == QLatin1String("running")) {
                c.insert(QStringLiteral("status"), runningToolStatus);
                child = c;
                childChanged = true;
            }
        }
        if (childChanged)
            roles << ChildrenRole;
        if (!roles.isEmpty())
            changed(i, roles);
    }
}

void MessageModel::closeStreaming()
{
    flush();
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].streaming) {
            m_items[i].streaming = false;
            changed(i, {StreamingRole});
        }
    }
}

void MessageModel::flush()
{
    m_flushTimer.stop();
    for (size_t i = 0; i < m_items.size(); ++i) {
        Item &it = m_items[i];
        if (!it.dirty)
            continue;
        it.dirty = false;
        if (it.blocks)
            it.blocks->setMarkdown(it.text);
        changed(i, {TextRole});
    }
}

void MessageModel::clear()
{
    m_flushTimer.stop();
    beginResetModel();
    for (Item &it : m_items)
        delete it.blocks;
    m_items.clear();
    m_childParent.clear();
    endResetModel();
    emit countChanged();
}

void MessageModel::setExpanded(int row, bool expanded)
{
    if (row < 0 || row >= count())
        return;
    Item &it = m_items[static_cast<size_t>(row)];
    if (it.expanded == expanded)
        return;
    it.expanded = expanded;
    changed(static_cast<size_t>(row), {ExpandedRole});
}

void MessageModel::setDark(bool dark)
{
    if (dark == m_dark)
        return;
    m_dark = dark;
    for (Item &it : m_items) {
        if (it.blocks)
            it.blocks->setDark(dark);
    }
}

QString MessageModel::summarizeToolInput(const QString &toolName, const QVariantMap &input)
{
    return tools::summary(toolName, input);
}

} // namespace canalis
