// The list of past conversations, for the sidebar and search.
//
// Reads the CLI's transcripts (read-only) and caches one summary per file in SQLite, keyed by path,
// size and mtime, so only new or changed files are parsed again. Search uses an FTS5 table over
// titles, prompts and assistant text (a LIKE scan if SQLite lacks FTS5). The same database keeps
// app-side renames, which are the only thing in it that is not a cache.
//
// Scans run on a worker thread; `updated` fires on the owner's thread when one finishes.
#pragma once

#include "History.h"

#include <QFileSystemWatcher>
#include <QHash>
#include <QObject>
#include <QThreadPool>
#include <QTimer>

#include <functional>

namespace canalis {

class HistoryIndex final : public QObject {
    Q_OBJECT
public:
    // `projectsRoot`: the CLI's projects folder. `databasePath`: the SQLite file (created if missing).
    HistoryIndex(const QString &projectsRoot, const QString &databasePath, QObject *parent = nullptr);
    ~HistoryIndex() override;

    QString projectsRoot() const { return m_root; }

    // Start a background scan. A call during a scan queues one more.
    void refresh();
    // Scan now, on this thread.
    void refreshNow();
    bool scanning() const { return m_scanning; }

    // Listed sessions (with at least one prompt), newest first. Titles include app renames.
    const QList<SessionSummary> &sessions() const { return m_sessions; }
    // nullptr if unknown.
    const SessionSummary *find(const QString &sessionId) const;

    // Sessions matching every word of `query` (prefix match on titles, prompts and replies), best
    // first. Empty query: empty list.
    QStringList search(const QString &query) const;

    // App-side title; empty restores the backend's title.
    void setTitle(const QString &sessionId, const QString &title);
    // Move the transcript and its folder (subagents, tool output) to the desktop trash.
    bool moveToTrash(const QString &sessionId, QString *error = nullptr);
    // Tests: replace the desktop trash.
    void setTrashFunction(std::function<bool(const QString &path)> trash) { m_trash = std::move(trash); }

    bool hasFullTextSearch() const { return m_fts; }
    // Files parsed by the last scan (new or changed), and its duration.
    int lastParsed() const { return m_lastParsed; }
    qint64 lastScanMs() const { return m_lastScanMs; }

    struct ScanResult {
        QList<SessionSummary> sessions;
        int parsed = 0;
        qint64 ms = 0;
        bool fts = false;
        QString error;
        QStringList projectDirs;
    };
    // The scan itself. Thread-safe: opens its own connection.
    static ScanResult scan(const QString &projectsRoot, const QString &databasePath);

signals:
    void updated();
    void scanError(const QString &message);

private:
    void apply(ScanResult result);
    void applyTitles();
    void watch(const QStringList &projectDirs);
    bool openMain() const;

    QString m_root;
    QString m_dbPath;
    QString m_connection;
    QList<SessionSummary> m_sessions;
    QHash<QString, qsizetype> m_byId;
    QHash<QString, QString> m_titles; // app renames
    bool m_scanning = false;
    bool m_rescan = false;
    bool m_fts = false;
    int m_lastParsed = 0;
    qint64 m_lastScanMs = 0;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QThreadPool m_pool;
    std::function<bool(const QString &)> m_trash;
};

} // namespace canalis
