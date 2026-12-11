#include "SessionManager.h"

#include "backends/claudecode/Transcript.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <QTimeZone>

#include <climits>

#include <algorithm>
#include <memory>

namespace canalis {

namespace {

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString projectName(const QString &cwd)
{
    const QString name = QFileInfo(cwd).fileName();
    return name.isEmpty() ? cwd : name;
}

QString firstLine(const QString &text, qsizetype max = 100)
{
    QString line = text.section(u'\n', 0, 0, QString::SectionSkipEmpty).simplified();
    if (line.size() > max)
        line = line.left(max - 1).trimmed() + QChar(0x2026);
    return line;
}

} // namespace

SessionManager::SessionManager(BackendFactory factory, const StartOptions &defaults, HistoryIndex *index,
                               QObject *parent)
    : QObject(parent), m_factory(std::move(factory)), m_defaults(defaults), m_index(index)
{
    m_defaults.resumeSessionId.clear();
    m_defaults.sessionId.clear();
    m_defaults.forkSession = false;

    m_rebuildTimer.setSingleShot(true);
    m_rebuildTimer.setInterval(0);
    connect(&m_rebuildTimer, &QTimer::timeout, this, &SessionManager::rebuild);

    m_idleTimer.setInterval(60 * 1000);
    connect(&m_idleTimer, &QTimer::timeout, this, &SessionManager::reapIdle);
    m_idleTimer.start();

    // Relative times ("5 min") go stale.
    m_clockTimer.setInterval(60 * 1000);
    connect(&m_clockTimer, &QTimer::timeout, this, &SessionManager::scheduleRebuild);
    m_clockTimer.start();

    // The CLI appends to transcripts in place, which the folder watcher does not see; re-scan after
    // turns, a little later so the CLI has flushed.
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(400);
    connect(&m_refreshTimer, &QTimer::timeout, this, &SessionManager::refresh);

    if (m_index) {
        connect(m_index, &HistoryIndex::updated, this, [this] {
            runSearch();
            // Chats opened before their file existed now have a summary title.
            for (ChatSession *s : m_sessions) {
                if (const SessionSummary *sum = m_index->find(s->sessionId()))
                    s->setTitle(sum->title);
            }
            scheduleRebuild();
        });
    }
}

SessionManager::~SessionManager()
{
    shutdownAll();
}

ChatSession *SessionManager::session(const QString &sessionId) const
{
    if (sessionId.isEmpty())
        return nullptr;
    for (ChatSession *s : m_sessions) {
        if (s->sessionId() == sessionId)
            return s;
    }
    return nullptr;
}

int SessionManager::liveCount() const
{
    return static_cast<int>(std::count_if(m_sessions.cbegin(), m_sessions.cend(),
                                          [](const ChatSession *s) { return s->connected(); }));
}

void SessionManager::setDark(bool dark)
{
    if (dark == m_dark)
        return;
    m_dark = dark;
    for (ChatSession *s : m_sessions)
        s->setDark(dark);
    emit darkChanged();
}

void SessionManager::setMaxLive(int max)
{
    m_maxLive = std::max(1, max);
    enforcePool();
}

void SessionManager::setIdleTimeoutMs(qint64 ms)
{
    m_idleTimeoutMs = ms;
    m_idleTimer.setInterval(static_cast<int>(std::clamp<qint64>(ms / 4, 20, 60 * 1000)));
}

ChatSession *SessionManager::create(const StartOptions &options)
{
    auto *session = new ChatSession(m_factory(), options, this);
    session->setDark(m_dark);
    m_sessions.push_back(session);

    connect(session, &ChatSession::connectedChanged, this, [this] {
        enforcePool();
        emit liveCountChanged();
        scheduleRebuild();
    });
    connect(session, &ChatSession::busyChanged, this, [this] {
        enforcePool(); // a chat that just went idle may be over the limit
        scheduleRebuild();
    });
    connect(session, &ChatSession::pendingPermissionsChanged, this, &SessionManager::scheduleRebuild);
    connect(session, &ChatSession::titleChanged, this, &SessionManager::scheduleRebuild);
    connect(session, &ChatSession::infoChanged, this, &SessionManager::scheduleRebuild); // session ID
    connect(session, &ChatSession::activity, this, &SessionManager::scheduleRebuild);
    connect(session, &ChatSession::draftChanged, this, &SessionManager::scheduleRebuild);
    connect(session, &ChatSession::turnFinished, this, [this] {
        if (m_index)
            m_refreshTimer.start();
    });
    if (m_hasCaps)
        session->setCapabilities(m_caps, false);
    connect(session, &ChatSession::capabilitiesReceived, this, &SessionManager::storeCapabilities);
    connect(session, &ChatSession::choiceChanged, this, [this, session] {
        m_defaults.model = session->modelChoice();
        m_defaults.effort = session->effort();
        emit defaultsChanged();
    });
    emit sessionCreated(session);
    return session;
}

void SessionManager::select(ChatSession *session)
{
    if (std::find(m_sessions.begin(), m_sessions.end(), session) != m_sessions.end())
        setCurrent(session);
}

void SessionManager::setCurrent(ChatSession *session)
{
    if (session == m_current)
        return;
    ChatSession *previous = m_current;
    m_current = session;
    if (session)
        session->touch();
    emit currentChanged();
    dropIfEmpty(previous);
    scheduleRebuild();
}

void SessionManager::dropIfEmpty(ChatSession *session)
{
    // A new chat that was never used leaves no trace when the user moves on.
    if (!session || session == m_current || session->resumable() || session->messageModel().count() > 0
        || session->loading() || !session->draft().trimmed().isEmpty())
        return;
    std::erase(m_sessions, session);
    session->shutdown();
    session->deleteLater();
}

void SessionManager::newChat(const QString &cwd)
{
    const QString folder = cwd.isEmpty() ? m_defaults.cwd : QDir(cwd).absolutePath();
    if (m_current && !m_current->resumable() && m_current->messageModel().count() == 0 && !m_current->loading()
        && m_current->draft().trimmed().isEmpty() && m_current->cwd() == folder)
        return;
    StartOptions options = m_defaults;
    options.cwd = folder;
    options.sessionId = newId();
    setCurrent(create(options));
}

void SessionManager::newChatInFolder(const QUrl &folder)
{
    if (folder.isLocalFile())
        newChat(folder.toLocalFile());
}

void SessionManager::open(const QString &sessionId)
{
    if (ChatSession *existing = session(sessionId)) {
        setCurrent(existing);
        return;
    }
    if (!m_index)
        return;
    const SessionSummary *found = m_index->find(sessionId);
    if (!found)
        return;
    const SessionSummary summary = *found;
    StartOptions options = m_defaults;
    options.cwd = summary.cwd;
    options.resumeSessionId = sessionId;
    ChatSession *s = create(options);
    s->setTitle(summary.title);
    loadInto(s, summary.path);
    setCurrent(s);
}

void SessionManager::fork(const QString &sessionId)
{
    if (!m_index)
        return;
    const SessionSummary *found = m_index->find(sessionId);
    if (!found) {
        emit notice(QStringLiteral("Send a message first: this chat is not saved yet, so it cannot be forked."));
        return;
    }
    const SessionSummary summary = *found; // the index's list can change under a pointer
    StartOptions options = m_defaults;
    options.cwd = summary.cwd;
    options.resumeSessionId = sessionId;
    options.forkSession = true;
    options.sessionId = newId();
    ChatSession *s = create(options);
    const QString title = QStringLiteral("Fork of ") + summary.title;
    m_index->setTitle(options.sessionId, title);
    s->setTitle(title);
    loadInto(s, summary.path);
    setCurrent(s);
}

void SessionManager::loadInto(ChatSession *session, const QString &transcriptPath)
{
    session->setLoading(true);
    const auto finish = [this, session](const Transcript &t) {
        session->loadHistory(t);
        session->setLoading(false);
        emit historyLoaded(session);
    };
    if (m_syncLoad) {
        finish(claudecode::loadTranscript(transcriptPath));
        return;
    }
    QPointer<ChatSession> guard(session);
    QThreadPool::globalInstance()->start([this, guard, transcriptPath, finish] {
        Transcript t = claudecode::loadTranscript(transcriptPath);
        QMetaObject::invokeMethod(
            this,
            [guard, finish, t = std::move(t)] {
                if (guard)
                    finish(t);
            },
            Qt::QueuedConnection);
    });
}

void SessionManager::rename(const QString &sessionId, const QString &title)
{
    const QString clean = title.simplified();
    if (m_index)
        m_index->setTitle(sessionId, clean);
    if (ChatSession *s = session(sessionId)) {
        const SessionSummary *summary = m_index ? m_index->find(sessionId) : nullptr;
        s->setTitle(!clean.isEmpty() ? clean : summary ? summary->title : QString());
    }
    scheduleRebuild();
}

bool SessionManager::remove(const QString &sessionId)
{
    ChatSession *s = session(sessionId);
    if (s && s->busy()) {
        emit notice(QStringLiteral("Stop the running turn before deleting this chat."));
        return false;
    }
    if (m_index && m_index->find(sessionId)) {
        QString error;
        if (!m_index->moveToTrash(sessionId, &error)) {
            emit notice(error);
            return false;
        }
    }
    if (s) {
        std::erase(m_sessions, s);
        if (s == m_current) {
            m_current = nullptr;
            StartOptions options = m_defaults;
            options.cwd = s->cwd().isEmpty() ? m_defaults.cwd : s->cwd();
            options.sessionId = newId();
            setCurrent(create(options));
        }
        s->shutdown();
        s->deleteLater();
        emit liveCountChanged();
    }
    scheduleRebuild();
    return true;
}

void SessionManager::toggleProject(const QString &cwd)
{
    if (!m_collapsed.removeOne(cwd))
        m_collapsed << cwd;
    emit collapsedChanged();
    scheduleRebuild();
}

void SessionManager::refresh()
{
    if (m_index)
        m_index->refresh();
}

QString SessionManager::titleOf(const QString &sessionId) const
{
    if (const ChatSession *s = session(sessionId))
        return displayTitle(s);
    if (m_index) {
        if (const SessionSummary *sum = m_index->find(sessionId))
            return sum->title;
    }
    return {};
}

void SessionManager::setQuery(const QString &query)
{
    if (query == m_query)
        return;
    m_query = query;
    runSearch();
    emit queryChanged();
    rebuild(); // right away, so typing feels immediate
}

void SessionManager::runSearch()
{
    m_searchIds = (m_index && !m_query.trimmed().isEmpty()) ? m_index->search(m_query) : QStringList();
}

void SessionManager::setCapabilitiesCache(const QString &path)
{
    m_capsPath = path;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    BackendCapabilities caps;
    for (const QJsonValue &v : root.value(QLatin1String("models")).toArray()) {
        const QJsonObject o = v.toObject();
        ModelInfo m;
        m.value = o.value(QLatin1String("value")).toString();
        m.resolvedModel = o.value(QLatin1String("resolved")).toString();
        m.displayName = o.value(QLatin1String("name")).toString();
        m.description = o.value(QLatin1String("description")).toString();
        for (const QJsonValue &e : o.value(QLatin1String("efforts")).toArray())
            m.effortLevels << e.toString();
        m.secondary = o.value(QLatin1String("secondary")).toBool();
        if (!m.value.isEmpty())
            caps.models << m;
    }
    for (const QJsonValue &v : root.value(QLatin1String("commands")).toArray()) {
        const QJsonObject o = v.toObject();
        SlashCommand c{o.value(QLatin1String("name")).toString(), o.value(QLatin1String("description")).toString(),
                       o.value(QLatin1String("hint")).toString()};
        if (!c.name.isEmpty())
            caps.commands << c;
    }
    if (caps.models.isEmpty() && caps.commands.isEmpty())
        return;
    m_caps = caps;
    m_hasCaps = true;
    for (ChatSession *s : m_sessions)
        s->setCapabilities(m_caps, false);
    emit capabilitiesChanged();
}

void SessionManager::storeCapabilities(const BackendCapabilities &caps)
{
    m_caps = caps;
    m_hasCaps = true;
    for (ChatSession *s : m_sessions)
        s->setCapabilities(caps, false); // ignored by chats with their own list
    emit capabilitiesChanged();
    if (m_capsPath.isEmpty())
        return;
    QJsonArray models;
    for (const ModelInfo &m : caps.models) {
        models.append(QJsonObject{{QStringLiteral("value"), m.value},
                                  {QStringLiteral("resolved"), m.resolvedModel},
                                  {QStringLiteral("name"), m.displayName},
                                  {QStringLiteral("description"), m.description},
                                  {QStringLiteral("efforts"), QJsonArray::fromStringList(m.effortLevels)},
                                  {QStringLiteral("secondary"), m.secondary}});
    }
    QJsonArray commands;
    for (const SlashCommand &c : caps.commands) {
        commands.append(QJsonObject{{QStringLiteral("name"), c.name},
                                    {QStringLiteral("description"), c.description},
                                    {QStringLiteral("hint"), c.argumentHint}});
    }
    QDir().mkpath(QFileInfo(m_capsPath).absolutePath());
    QSaveFile file(m_capsPath);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(QJsonObject{{QStringLiteral("models"), models},
                                             {QStringLiteral("commands"), commands}})
                       .toJson(QJsonDocument::Indented));
        file.commit();
    }
}

void SessionManager::probeCapabilities()
{
    if (m_hasCaps || m_probing)
        return;
    m_probing = true;
    IAgentBackend *backend = m_factory();
    backend->setParent(this);
    auto done = std::make_shared<bool>(false);
    connect(backend, &IAgentBackend::agentEvent, this, [this, backend, done](const AgentEvent &ev) {
        if (const auto *caps = std::get_if<BackendCapabilities>(&ev); caps && !*done) {
            *done = true;
            storeCapabilities(*caps);
            backend->stop();
        } else if (const auto *err = std::get_if<Error>(&ev); err && err->fatal) {
            qWarning("model list probe failed: %s", qPrintable(err->message));
        }
    });
    connect(backend, &IAgentBackend::finished, this, [this, backend] {
        m_probing = false;
        backend->deleteLater();
    });
    // Never keep a process around for this.
    QTimer::singleShot(30 * 1000, backend, [backend] { backend->stop(); });
    StartOptions options = m_defaults;
    backend->start(options);
}

void SessionManager::shutdownAll()
{
    for (ChatSession *s : m_sessions)
        s->shutdown();
}

void SessionManager::enforcePool()
{
    std::vector<ChatSession *> live;
    for (ChatSession *s : m_sessions) {
        if (s->connected())
            live.push_back(s);
    }
    if (static_cast<int>(live.size()) <= m_maxLive)
        return;
    std::vector<ChatSession *> idle;
    for (ChatSession *s : live) {
        if (s != m_current && !s->busy() && s->pendingPermissions() == 0 && !s->restarting())
            idle.push_back(s);
    }
    std::sort(idle.begin(), idle.end(),
              [](const ChatSession *a, const ChatSession *b) { return a->lastActivityMs() < b->lastActivityMs(); });
    // Busy chats are never stopped: the pool can run over until they finish.
    const size_t excess = live.size() - static_cast<size_t>(m_maxLive);
    for (size_t i = 0; i < std::min(excess, idle.size()); ++i)
        idle[i]->shutdown();
}

void SessionManager::reapIdle()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (ChatSession *s : m_sessions) {
        if (s->connected() && !s->busy() && s->pendingPermissions() == 0 && !s->restarting()
            && now - s->lastActivityMs() >= m_idleTimeoutMs)
            s->shutdown();
    }
}

void SessionManager::scheduleRebuild()
{
    if (!m_rebuildTimer.isActive())
        m_rebuildTimer.start();
}

QString SessionManager::displayTitle(const ChatSession *session) const
{
    if (!session->title().isEmpty())
        return session->title();
    const MessageModel &m = session->messageModel();
    for (int i = 0; i < m.count(); ++i) {
        if (m.item(i).kind == MessageModel::Kind::User)
            return firstLine(m.item(i).text);
    }
    return QStringLiteral("New chat");
}

void SessionManager::rebuild()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool filtering = !m_query.trimmed().isEmpty();
    QList<SessionListModel::Row> rows;
    QHash<QString, int> rank; // search order
    for (qsizetype i = 0; i < m_searchIds.size(); ++i)
        rank.insert(m_searchIds.at(i), static_cast<int>(i));

    const auto fill = [this, &now](SessionListModel::Row &r, const ChatSession *s) {
        r.live = s->connected();
        r.busy = s->busy();
        r.pending = s->pendingPermissions() > 0;
        r.current = s == m_current;
        // Only a running turn moves a chat up; viewing it does not. The file's time takes over once
        // the index re-reads it after the turn.
        if (s->busy())
            r.updated = now;
        r.when = s->busy() ? QStringLiteral("now") : SessionListModel::relativeTime(r.updated, now);
    };

    QSet<QString> listed;
    if (m_index) {
        for (const SessionSummary &sum : m_index->sessions()) {
            if (filtering && !rank.contains(sum.sessionId))
                continue;
            SessionListModel::Row r;
            r.sessionId = sum.sessionId;
            r.title = sum.title;
            r.cwd = sum.cwd;
            r.updated = sum.updated;
            r.prompts = sum.prompts;
            r.when = SessionListModel::relativeTime(r.updated, now);
            if (const ChatSession *s = session(sum.sessionId)) {
                fill(r, s);
                if (!s->title().isEmpty())
                    r.title = s->title();
            }
            listed.insert(sum.sessionId);
            rows << r;
        }
    }
    // Chats not on disk yet: new ones (once they have a message, or while shown) and fresh forks.
    for (const ChatSession *s : m_sessions) {
        if (listed.contains(s->sessionId()))
            continue;
        if (s != m_current && s->messageModel().count() == 0 && s->draft().trimmed().isEmpty())
            continue;
        SessionListModel::Row r;
        r.sessionId = s->sessionId();
        r.title = displayTitle(s);
        r.cwd = s->cwd();
        r.fresh = true;
        r.updated = QDateTime::fromMSecsSinceEpoch(s->lastActivityMs(), QTimeZone::UTC);
        fill(r, s);
        if (filtering && !r.title.contains(m_query.trimmed(), Qt::CaseInsensitive))
            continue;
        rows << r;
    }

    // Group by project; groups by their newest chat, chats newest first (search: best match first).
    QHash<QString, QDateTime> groupTime;
    QHash<QString, int> groupRank;
    for (SessionListModel::Row &r : rows) {
        r.project = projectName(r.cwd);
        r.collapsed = m_collapsed.contains(r.cwd) && !filtering;
        if (!groupTime.contains(r.cwd) || r.updated > groupTime.value(r.cwd))
            groupTime.insert(r.cwd, r.updated);
        const int rk = rank.value(r.sessionId, INT_MAX);
        if (!groupRank.contains(r.cwd) || rk < groupRank.value(r.cwd))
            groupRank.insert(r.cwd, rk);
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const SessionListModel::Row &a, const SessionListModel::Row &b) {
        if (a.cwd != b.cwd) {
            if (filtering && groupRank.value(a.cwd) != groupRank.value(b.cwd))
                return groupRank.value(a.cwd) < groupRank.value(b.cwd);
            const QDateTime ta = groupTime.value(a.cwd), tb = groupTime.value(b.cwd);
            return ta != tb ? ta > tb : a.cwd < b.cwd;
        }
        if (filtering)
            return rank.value(a.sessionId, INT_MAX) < rank.value(b.sessionId, INT_MAX);
        return a.updated > b.updated;
    });
    m_list.setRows(std::move(rows));
}

} // namespace canalis
