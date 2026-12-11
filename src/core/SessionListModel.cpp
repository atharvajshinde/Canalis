#include "SessionListModel.h"

#include <QLocale>

namespace canalis {

int SessionListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant SessionListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= count())
        return {};
    const Row &r = m_rows.at(index.row());
    switch (role) {
    case SessionIdRole: return r.sessionId;
    case TitleRole: return r.title;
    case CwdRole: return r.cwd;
    case ProjectRole: return r.project;
    case WhenRole: return r.when;
    case UpdatedRole: return r.updated;
    case PromptsRole: return r.prompts;
    case LiveRole: return r.live;
    case BusyRole: return r.busy;
    case PendingRole: return r.pending;
    case CurrentRole: return r.current;
    case CollapsedRole: return r.collapsed;
    case FreshRole: return r.fresh;
    default: return {};
    }
}

QHash<int, QByteArray> SessionListModel::roleNames() const
{
    return {
        {SessionIdRole, "sessionId"}, {TitleRole, "title"},         {CwdRole, "cwd"},
        {ProjectRole, "project"},     {WhenRole, "when"},           {UpdatedRole, "updated"},
        {PromptsRole, "prompts"},     {LiveRole, "live"},           {BusyRole, "busy"},
        {PendingRole, "pending"},     {CurrentRole, "current"},     {CollapsedRole, "collapsed"},
        {FreshRole, "fresh"},
    };
}

int SessionListModel::indexOf(const QString &sessionId) const
{
    for (int i = 0; i < count(); ++i) {
        if (m_rows.at(i).sessionId == sessionId)
            return i;
    }
    return -1;
}

namespace {
bool sameKey(const SessionListModel::Row &a, const SessionListModel::Row &b)
{
    return a.sessionId == b.sessionId && a.cwd == b.cwd;
}

// Whether `small` is `big` with some rows left out, order kept.
bool isSubsequence(const QList<SessionListModel::Row> &small, const QList<SessionListModel::Row> &big)
{
    qsizetype j = 0;
    for (qsizetype i = 0; i < big.size() && j < small.size(); ++i) {
        if (sameKey(big.at(i), small.at(j)))
            ++j;
    }
    return j == small.size();
}
} // namespace

void SessionListModel::setRows(QList<Row> rows)
{
    const qsizetype oldCount = m_rows.size();
    // Rows only removed, or only added (the common cases): tell the view exactly, so delegates and
    // the scroll position survive. Anything else (a chat moved up): reset.
    if (rows.size() < m_rows.size() && isSubsequence(rows, m_rows)) {
        for (qsizetype i = 0; i < m_rows.size();) {
            if (i < rows.size() && sameKey(m_rows.at(i), rows.at(i))) {
                ++i;
                continue;
            }
            beginRemoveRows({}, static_cast<int>(i), static_cast<int>(i));
            m_rows.removeAt(i);
            endRemoveRows();
        }
    } else if (rows.size() > m_rows.size() && isSubsequence(m_rows, rows)) {
        for (qsizetype i = 0; i < rows.size(); ++i) {
            if (i < m_rows.size() && sameKey(m_rows.at(i), rows.at(i)))
                continue;
            beginInsertRows({}, static_cast<int>(i), static_cast<int>(i));
            m_rows.insert(i, rows.at(i));
            endInsertRows();
        }
    } else {
        bool same = rows.size() == m_rows.size();
        for (qsizetype i = 0; same && i < rows.size(); ++i)
            same = sameKey(rows.at(i), m_rows.at(i));
        if (!same) {
            beginResetModel();
            m_rows = std::move(rows);
            endResetModel();
            if (m_rows.size() != oldCount)
                emit countChanged();
            return;
        }
    }
    if (m_rows.size() != oldCount)
        emit countChanged();
    for (qsizetype i = 0; i < rows.size(); ++i) {
        if (rows.at(i) == m_rows.at(i))
            continue;
        m_rows[i] = rows.at(i);
        const QModelIndex idx = index(static_cast<int>(i));
        emit dataChanged(idx, idx);
    }
}

QString SessionListModel::relativeTime(const QDateTime &time, const QDateTime &now)
{
    if (!time.isValid())
        return {};
    const qint64 secs = time.secsTo(now);
    if (secs < 60)
        return QStringLiteral("now");
    if (secs < 3600)
        return QStringLiteral("%1 min").arg(secs / 60);
    const QDate day = time.toLocalTime().date();
    const QDate today = now.toLocalTime().date();
    if (day == today)
        return QStringLiteral("%1 h").arg(secs / 3600);
    if (day == today.addDays(-1))
        return QStringLiteral("Yesterday");
    const QLocale c = QLocale::c();
    if (day > today.addDays(-7))
        return c.dayName(day.dayOfWeek(), QLocale::ShortFormat);
    if (day.year() == today.year())
        return c.toString(day, QStringLiteral("d MMM"));
    return c.toString(day, QStringLiteral("d MMM yyyy"));
}

} // namespace canalis
