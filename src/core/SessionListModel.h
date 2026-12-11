// The sidebar's rows: conversations grouped by project folder. Filled by the SessionManager; the
// QML ListView groups them with `section.property: "cwd"`.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>

namespace canalis {

class SessionListModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Roles {
        SessionIdRole = Qt::UserRole + 1,
        TitleRole,
        CwdRole,       // project folder, the section key
        ProjectRole,   // folder name, for the section header
        WhenRole,      // "now", "5 min", "3 h", "Yesterday", "Mon", "12 Nov"
        UpdatedRole,
        PromptsRole,
        LiveRole,      // a backend process is running for it
        BusyRole,      // a turn is running
        PendingRole,   // waiting for a permission answer
        CurrentRole,
        CollapsedRole, // its project group is collapsed
        FreshRole,     // not on disk yet (a new chat)
    };

    struct Row {
        QString sessionId;
        QString title;
        QString cwd;
        QString project;
        QString when;
        QDateTime updated;
        int prompts = 0;
        bool live = false;
        bool busy = false;
        bool pending = false;
        bool current = false;
        bool collapsed = false;
        bool fresh = false;

        bool operator==(const Row &) const = default;
    };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return static_cast<int>(m_rows.size()); }
    const Row &row(int i) const { return m_rows.at(i); }
    const QList<Row> &rows() const { return m_rows; }
    // Row of a session, or -1.
    Q_INVOKABLE int indexOf(const QString &sessionId) const;

    // Replace the rows. Same sessions in the same order: only changed rows are updated, so the
    // view keeps its place.
    void setRows(QList<Row> rows);

    // "now", "5 min", "3 h", "Yesterday", weekday within a week, "12 Nov", "12 Nov 2025".
    static QString relativeTime(const QDateTime &time, const QDateTime &now);

signals:
    void countChanged();

private:
    QList<Row> m_rows;
};

} // namespace canalis
