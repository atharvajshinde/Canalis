// All chats of the window: the one shown, past ones opened from the sidebar, new ones.
//
// Process pool: a chat only starts its backend process when a message is sent. At most `maxLive`
// processes run; past that, the least recently used idle chat (not busy, no pending permission,
// not shown) is shut down. A chat idle for `idleTimeout` is shut down too. Either way the next
// message resumes the same conversation (`--resume`), so the user never notices.
#pragma once

#include "ChatSession.h"
#include "HistoryIndex.h"
#include "SessionListModel.h"

#include <QObject>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <vector>

namespace canalis {

class SessionManager final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *current READ currentObject NOTIFY currentChanged)
    Q_PROPERTY(QObject *list READ list CONSTANT)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(int liveCount READ liveCount NOTIFY liveCountChanged)
    Q_PROPERTY(int maxLive READ maxLive CONSTANT)
    Q_PROPERTY(bool dark READ dark WRITE setDark NOTIFY darkChanged)
    Q_PROPERTY(QStringList collapsedProjects READ collapsedProjects NOTIFY collapsedChanged)
    Q_PROPERTY(QString defaultCwd READ defaultCwd CONSTANT)
    Q_PROPERTY(bool hasHistory READ hasHistory CONSTANT)
    // Whether any model list is known yet (from a chat, the cache or the probe).
    Q_PROPERTY(bool hasCapabilities READ hasCapabilities NOTIFY capabilitiesChanged)
public:
    using BackendFactory = std::function<IAgentBackend *()>;

    // `defaults`: cwd, model and mode for new chats. `index` may be null (no history).
    SessionManager(BackendFactory factory, const StartOptions &defaults, HistoryIndex *index,
                   QObject *parent = nullptr);
    ~SessionManager() override;

    ChatSession *current() const { return m_current; }
    QObject *currentObject() const { return m_current; }
    QObject *list() { return &m_list; }
    SessionListModel &listModel() { return m_list; }
    HistoryIndex *index() const { return m_index; }
    const std::vector<ChatSession *> &sessions() const { return m_sessions; }
    ChatSession *session(const QString &sessionId) const;
    QString query() const { return m_query; }
    void setQuery(const QString &query);
    int liveCount() const;
    int maxLive() const { return m_maxLive; }
    bool dark() const { return m_dark; }
    void setDark(bool dark);
    QStringList collapsedProjects() const { return m_collapsed; }
    QString defaultCwd() const { return m_defaults.cwd; }
    bool hasHistory() const { return m_index != nullptr; }

    bool hasCapabilities() const { return m_hasCaps; }
    const BackendCapabilities &capabilities() const { return m_caps; }
    // Model and effort for new chats. They follow the user's last choice in any chat.
    const StartOptions &defaults() const { return m_defaults; }
    // Keep the last known models and commands in this JSON file, and read it now.
    void setCapabilitiesCache(const QString &path);
    // Start a backend once just to learn its models and commands (no message is sent), if
    // nothing is known yet. Done in the background; chats get the list when it arrives.
    void probeCapabilities();

    void setMaxLive(int max);
    void setIdleTimeoutMs(qint64 ms);
    // Tests: read transcripts on the calling thread.
    void setSynchronousLoading(bool sync) { m_syncLoad = sync; }

    // A new chat in `cwd` (default: the launch folder). Reuses the shown chat if it is still empty
    // and in the same folder.
    Q_INVOKABLE void newChat(const QString &cwd = {});
    Q_INVOKABLE void newChatInFolder(const QUrl &folder);
    // Show a conversation: a chat already open, or a past one (read from disk, not started).
    Q_INVOKABLE void open(const QString &sessionId);
    // Show a chat that is already open (e.g. from a notification).
    void select(ChatSession *session);
    // A new conversation that starts as a copy of this one.
    Q_INVOKABLE void fork(const QString &sessionId);
    Q_INVOKABLE void rename(const QString &sessionId, const QString &title);
    // Move a conversation to the desktop trash. Refused while it runs a turn. Returns success.
    Q_INVOKABLE bool remove(const QString &sessionId);
    Q_INVOKABLE void toggleProject(const QString &cwd);
    // Re-read the history folder (also happens on its own when files appear or a turn ends).
    Q_INVOKABLE void refresh();
    // The title shown for a session (for dialogs).
    Q_INVOKABLE QString titleOf(const QString &sessionId) const;

    // Close every backend (app quit).
    void shutdownAll();

signals:
    void currentChanged();
    void queryChanged();
    void liveCountChanged();
    void darkChanged();
    void collapsedChanged();
    // A chat was created (new, opened or forked). For hooks like --auto-permission.
    void sessionCreated(canalis::ChatSession *session);
    // A past conversation finished loading into `session`.
    void historyLoaded(canalis::ChatSession *session);
    // Something the user should see that has no chat to go in.
    void notice(const QString &message);
    void capabilitiesChanged();
    // The user picked another model or effort; the new defaults are in defaults().
    void defaultsChanged();

private:
    ChatSession *create(const StartOptions &options);
    void setCurrent(ChatSession *session);
    void dropIfEmpty(ChatSession *session);
    void loadInto(ChatSession *session, const QString &transcriptPath);
    void enforcePool();
    void reapIdle();
    void scheduleRebuild();
    void rebuild();
    void runSearch();
    QString displayTitle(const ChatSession *session) const;
    void storeCapabilities(const BackendCapabilities &caps);

    BackendFactory m_factory;
    StartOptions m_defaults;
    HistoryIndex *m_index;
    std::vector<ChatSession *> m_sessions;
    ChatSession *m_current = nullptr;
    SessionListModel m_list;
    QString m_query;
    QStringList m_searchIds;
    QStringList m_collapsed;
    int m_maxLive = 4;
    qint64 m_idleTimeoutMs = 15 * 60 * 1000;
    bool m_dark = false;
    bool m_syncLoad = false;
    QTimer m_rebuildTimer;
    QTimer m_idleTimer;
    QTimer m_clockTimer;
    QTimer m_refreshTimer;
    BackendCapabilities m_caps;
    bool m_hasCaps = false;
    QString m_capsPath;
    bool m_probing = false;
};

} // namespace canalis
