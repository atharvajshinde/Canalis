#include "HistoryIndex.h"

#include "backends/claudecode/Transcript.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QTimeZone>

#include <atomic>

Q_LOGGING_CATEGORY(lcHistory, "canalis.history")

namespace canalis {

namespace {

// Bump when the cached columns or their meaning change: the cache is rebuilt, renames are kept.
constexpr int kSchemaVersion = 1;

std::atomic<int> g_connectionCounter{0};

QString newConnectionName()
{
    return QStringLiteral("canalis-history-%1").arg(g_connectionCounter.fetch_add(1));
}

bool exec(QSqlDatabase &db, const QString &sql)
{
    QSqlQuery q(db);
    if (!q.exec(sql)) {
        qCWarning(lcHistory) << "sql failed:" << sql.left(80) << q.lastError().text();
        return false;
    }
    return true;
}

bool hasTable(QSqlDatabase &db, const QString &name)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT 1 FROM sqlite_master WHERE name = ?"));
    q.addBindValue(name);
    return q.exec() && q.next();
}

// Creates the tables. Returns whether full-text search is available.
bool ensureSchema(QSqlDatabase &db)
{
    exec(db, QStringLiteral("PRAGMA journal_mode=WAL"));
    QSqlQuery v(db);
    const int version = v.exec(QStringLiteral("PRAGMA user_version")) && v.next() ? v.value(0).toInt() : 0;
    if (version != kSchemaVersion) {
        exec(db, QStringLiteral("DROP TABLE IF EXISTS sessions"));
        exec(db, QStringLiteral("DROP TABLE IF EXISTS fts"));
        exec(db, QStringLiteral("DROP TABLE IF EXISTS search"));
        exec(db, QStringLiteral("PRAGMA user_version = %1").arg(kSchemaVersion));
    }
    exec(db, QStringLiteral("CREATE TABLE IF NOT EXISTS sessions ("
                            "path TEXT PRIMARY KEY, size INTEGER, mtime INTEGER, session_id TEXT, cwd TEXT, "
                            "backend_title TEXT, first_prompt TEXT, model TEXT, git_branch TEXT, "
                            "created INTEGER, updated INTEGER, prompts INTEGER)"));
    exec(db, QStringLiteral("CREATE TABLE IF NOT EXISTS titles (session_id TEXT PRIMARY KEY, title TEXT)"));
    if (hasTable(db, QStringLiteral("fts")))
        return true;
    if (hasTable(db, QStringLiteral("search")))
        return false;
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("CREATE VIRTUAL TABLE fts USING fts5(session_id UNINDEXED, title, body, "
                              "tokenize = 'unicode61 remove_diacritics 2')")))
        return true;
    qCInfo(lcHistory) << "SQLite has no FTS5, search falls back to LIKE:" << q.lastError().text();
    exec(db, QStringLiteral("CREATE TABLE IF NOT EXISTS search (session_id TEXT, title TEXT, body TEXT)"));
    return false;
}

QSqlDatabase openDatabase(const QString &connection, const QString &path)
{
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=3000"));
    if (!db.open())
        qCWarning(lcHistory) << "cannot open" << path << db.lastError().text();
    return db;
}

qint64 toMs(const QDateTime &t)
{
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}

QDateTime fromMs(qint64 ms)
{
    return ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC) : QDateTime();
}

} // namespace

HistoryIndex::HistoryIndex(const QString &projectsRoot, const QString &databasePath, QObject *parent)
    : QObject(parent), m_root(projectsRoot), m_dbPath(databasePath), m_connection(newConnectionName())
{
    m_pool.setMaxThreadCount(1);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(700);
    connect(&m_debounce, &QTimer::timeout, this, &HistoryIndex::refresh);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    m_trash = [](const QString &path) { return QFile::moveToTrash(path); };
    QDir().mkpath(QFileInfo(databasePath).absolutePath());
}

HistoryIndex::~HistoryIndex()
{
    m_pool.waitForDone();
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        if (db.isValid())
            db.close();
    }
    if (QSqlDatabase::contains(m_connection))
        QSqlDatabase::removeDatabase(m_connection);
}

bool HistoryIndex::openMain() const
{
    if (QSqlDatabase::contains(m_connection))
        return QSqlDatabase::database(m_connection).isOpen();
    QSqlDatabase db = openDatabase(m_connection, m_dbPath);
    if (!db.isOpen())
        return false;
    ensureSchema(db);
    return true;
}

HistoryIndex::ScanResult HistoryIndex::scan(const QString &projectsRoot, const QString &databasePath)
{
    ScanResult result;
    QElapsedTimer timer;
    timer.start();
    const QString connection = newConnectionName();
    {
        QSqlDatabase db = openDatabase(connection, databasePath);
        if (!db.isOpen()) {
            result.error = QStringLiteral("cannot open the history database: ") + db.lastError().text();
        } else {
            result.fts = ensureSchema(db);

            // What the cache knows, by path.
            QHash<QString, SessionSummary> cached;
            QSqlQuery q(db);
            q.exec(QStringLiteral("SELECT path, size, mtime, session_id, cwd, backend_title, first_prompt, model, "
                                  "git_branch, created, updated, prompts FROM sessions"));
            while (q.next()) {
                SessionSummary s;
                s.path = q.value(0).toString();
                s.size = q.value(1).toLongLong();
                s.mtimeMs = q.value(2).toLongLong();
                s.sessionId = q.value(3).toString();
                s.cwd = q.value(4).toString();
                s.backendTitle = q.value(5).toString();
                s.firstPrompt = q.value(6).toString();
                s.model = q.value(7).toString();
                s.gitBranch = q.value(8).toString();
                s.created = fromMs(q.value(9).toLongLong());
                s.updated = fromMs(q.value(10).toLongLong());
                s.prompts = q.value(11).toInt();
                s.title = s.backendTitle.isEmpty() ? s.firstPrompt : s.backendTitle;
                cached.insert(s.path, s);
            }

            db.transaction();
            QSqlQuery upsert(db);
            upsert.prepare(QStringLiteral(
                "INSERT OR REPLACE INTO sessions (path, size, mtime, session_id, cwd, backend_title, first_prompt, "
                "model, git_branch, created, updated, prompts) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
            const QString searchTable = result.fts ? QStringLiteral("fts") : QStringLiteral("search");
            QSqlQuery delSearch(db);
            delSearch.prepare(QStringLiteral("DELETE FROM %1 WHERE session_id = ?").arg(searchTable));
            QSqlQuery addSearch(db);
            addSearch.prepare(QStringLiteral("INSERT INTO %1 (session_id, title, body) VALUES (?, ?, ?)").arg(searchTable));

            QDirIterator projects(projectsRoot, QDir::Dirs | QDir::NoDotAndDotDot);
            while (projects.hasNext()) {
                const QString dirPath = projects.next();
                result.projectDirs << dirPath;
                const QFileInfoList files = QDir(dirPath).entryInfoList({QStringLiteral("*.jsonl")}, QDir::Files);
                for (const QFileInfo &info : files) {
                    const QString path = info.absoluteFilePath();
                    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
                    auto it = cached.find(path);
                    if (it != cached.end() && it->size == info.size() && it->mtimeMs == mtime) {
                        if (!it->sessionId.isEmpty())
                            result.sessions << *it;
                        cached.erase(it);
                        continue;
                    }
                    const QString oldId = it != cached.end() ? it->sessionId : QString();
                    if (it != cached.end())
                        cached.erase(it);

                    QString body;
                    const SessionSummary s = claudecode::summarizeTranscript(path, &body);
                    ++result.parsed;
                    upsert.addBindValue(path);
                    upsert.addBindValue(s.size);
                    upsert.addBindValue(s.mtimeMs);
                    upsert.addBindValue(s.sessionId);
                    upsert.addBindValue(s.cwd);
                    upsert.addBindValue(s.backendTitle);
                    upsert.addBindValue(s.firstPrompt);
                    upsert.addBindValue(s.model);
                    upsert.addBindValue(s.gitBranch);
                    upsert.addBindValue(toMs(s.created));
                    upsert.addBindValue(toMs(s.updated));
                    upsert.addBindValue(s.prompts);
                    if (!upsert.exec())
                        qCWarning(lcHistory) << "cache write failed:" << upsert.lastError().text();
                    for (const QString &id : {oldId, s.sessionId}) {
                        if (id.isEmpty())
                            continue;
                        delSearch.addBindValue(id);
                        delSearch.exec();
                    }
                    if (!s.sessionId.isEmpty()) {
                        addSearch.addBindValue(s.sessionId);
                        addSearch.addBindValue(s.backendTitle);
                        addSearch.addBindValue(body);
                        addSearch.exec();
                        result.sessions << s;
                    }
                }
            }

            // Files that are gone.
            QSqlQuery del(db);
            del.prepare(QStringLiteral("DELETE FROM sessions WHERE path = ?"));
            for (const SessionSummary &gone : std::as_const(cached)) {
                del.addBindValue(gone.path);
                del.exec();
                if (!gone.sessionId.isEmpty()) {
                    delSearch.addBindValue(gone.sessionId);
                    delSearch.exec();
                }
            }
            db.commit();
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connection);
    std::sort(result.sessions.begin(), result.sessions.end(),
              [](const SessionSummary &a, const SessionSummary &b) { return a.updated > b.updated; });
    result.ms = timer.elapsed();
    return result;
}

void HistoryIndex::refresh()
{
    if (m_scanning) {
        m_rescan = true;
        return;
    }
    m_scanning = true;
    m_pool.start([this, root = m_root, db = m_dbPath] {
        ScanResult result = scan(root, db);
        // `this` outlives the task (the destructor waits for the pool); if it is deleted before the
        // queued call runs, Qt drops the call.
        QMetaObject::invokeMethod(this, [this, result = std::move(result)]() mutable { apply(std::move(result)); },
                                  Qt::QueuedConnection);
    });
}

void HistoryIndex::refreshNow()
{
    m_pool.waitForDone();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
    m_scanning = true;
    apply(scan(m_root, m_dbPath));
}

void HistoryIndex::apply(ScanResult result)
{
    m_scanning = false;
    if (!result.error.isEmpty()) {
        qCWarning(lcHistory) << result.error;
        emit scanError(result.error);
    }
    m_fts = result.fts;
    m_lastParsed = result.parsed;
    m_lastScanMs = result.ms;
    qCDebug(lcHistory) << "scan:" << result.sessions.size() << "sessions," << result.parsed << "parsed," << result.ms
                       << "ms";
    m_sessions = std::move(result.sessions);
    applyTitles();
    watch(result.projectDirs);
    emit updated();
    if (m_rescan) {
        m_rescan = false;
        refresh();
    }
}

void HistoryIndex::applyTitles()
{
    if (openMain()) {
        QSqlDatabase db = QSqlDatabase::database(m_connection);
        QSqlQuery q(db);
        m_titles.clear();
        if (q.exec(QStringLiteral("SELECT session_id, title FROM titles"))) {
            while (q.next())
                m_titles.insert(q.value(0).toString(), q.value(1).toString());
        }
    }
    m_byId.clear();
    for (qsizetype i = 0; i < m_sessions.size(); ++i) {
        SessionSummary &s = m_sessions[i];
        const QString renamed = m_titles.value(s.sessionId);
        s.title = !renamed.isEmpty()            ? renamed
                  : !s.backendTitle.isEmpty() ? s.backendTitle
                                                : s.firstPrompt;
        m_byId.insert(s.sessionId, i);
    }
}

void HistoryIndex::watch(const QStringList &projectDirs)
{
    QStringList wanted = projectDirs;
    if (QFileInfo::exists(m_root))
        wanted << m_root;
    const QStringList watched = m_watcher.directories();
    QStringList add;
    for (const QString &d : wanted) {
        if (!watched.contains(d))
            add << d;
    }
    if (!add.isEmpty())
        m_watcher.addPaths(add);
}

const SessionSummary *HistoryIndex::find(const QString &sessionId) const
{
    const auto it = m_byId.constFind(sessionId);
    return it == m_byId.constEnd() ? nullptr : &m_sessions.at(*it);
}

QStringList HistoryIndex::search(const QString &query) const
{
    QStringList words;
    for (const QString &w : query.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
        QString clean = w;
        clean.remove(u'"');
        if (!clean.isEmpty())
            words << clean;
    }
    if (words.isEmpty())
        return {};

    QStringList out;
    QSet<QString> seen;
    // App renames are not in the search table; match them here, first.
    for (const SessionSummary &s : m_sessions) {
        if (!m_titles.contains(s.sessionId))
            continue;
        const bool all = std::all_of(words.cbegin(), words.cend(),
                                     [&s](const QString &w) { return s.title.contains(w, Qt::CaseInsensitive); });
        if (all) {
            out << s.sessionId;
            seen.insert(s.sessionId);
        }
    }

    if (!openMain())
        return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery q(db);
    if (m_fts || hasTable(db, QStringLiteral("fts"))) {
        QStringList terms;
        for (const QString &w : std::as_const(words))
            terms << u'"' + w + QStringLiteral("\"*");
        q.prepare(QStringLiteral("SELECT session_id FROM fts WHERE fts MATCH ? ORDER BY bm25(fts, 0.0, 5.0, 1.0) "
                                 "LIMIT 500"));
        q.addBindValue(terms.join(u' '));
    } else {
        QStringList where;
        for (qsizetype i = 0; i < words.size(); ++i)
            where << QStringLiteral("(title LIKE ? OR body LIKE ?)");
        q.prepare(QStringLiteral("SELECT session_id FROM search WHERE ") + where.join(QStringLiteral(" AND "))
                  + QStringLiteral(" LIMIT 500"));
        for (const QString &w : std::as_const(words)) {
            const QString like = u'%' + w + u'%';
            q.addBindValue(like);
            q.addBindValue(like);
        }
    }
    if (!q.exec()) {
        qCWarning(lcHistory) << "search failed:" << q.lastError().text();
        return out;
    }
    while (q.next()) {
        const QString id = q.value(0).toString();
        if (!seen.contains(id) && m_byId.contains(id)) {
            out << id;
            seen.insert(id);
        }
    }
    return out;
}

void HistoryIndex::setTitle(const QString &sessionId, const QString &title)
{
    const QString clean = title.simplified();
    if (!openMain())
        return;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery q(db);
    if (clean.isEmpty()) {
        q.prepare(QStringLiteral("DELETE FROM titles WHERE session_id = ?"));
        q.addBindValue(sessionId);
    } else {
        q.prepare(QStringLiteral("INSERT OR REPLACE INTO titles (session_id, title) VALUES (?, ?)"));
        q.addBindValue(sessionId);
        q.addBindValue(clean);
    }
    if (!q.exec()) {
        qCWarning(lcHistory) << "rename failed:" << q.lastError().text();
        return;
    }
    applyTitles();
    emit updated();
}

bool HistoryIndex::moveToTrash(const QString &sessionId, QString *error)
{
    const SessionSummary *s = find(sessionId);
    if (!s) {
        if (error)
            *error = QStringLiteral("unknown conversation");
        return false;
    }
    const QString path = s->path;
    if (!m_trash(path)) {
        if (error)
            *error = QStringLiteral("could not move %1 to the trash").arg(path);
        return false;
    }
    QString folder = path;
    folder.chop(6); // ".jsonl": subagent transcripts and tool output live here
    if (QFileInfo(folder).isDir() && !m_trash(folder))
        qCWarning(lcHistory) << "could not move" << folder << "to the trash";

    if (openMain()) {
        QSqlDatabase db = QSqlDatabase::database(m_connection);
        QSqlQuery q(db);
        q.prepare(QStringLiteral("DELETE FROM sessions WHERE path = ?"));
        q.addBindValue(path);
        q.exec();
        q.prepare(QStringLiteral("DELETE FROM %1 WHERE session_id = ?")
                      .arg(m_fts ? QStringLiteral("fts") : QStringLiteral("search")));
        q.addBindValue(sessionId);
        q.exec();
        q.prepare(QStringLiteral("DELETE FROM titles WHERE session_id = ?"));
        q.addBindValue(sessionId);
        q.exec();
    }
    m_sessions.removeAt(m_byId.value(sessionId));
    applyTitles();
    emit updated();
    return true;
}

} // namespace canalis
