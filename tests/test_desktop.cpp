// Milestone 5, desktop side: when notifications appear, what they say, and what clicking one does.
// The notification service is replaced by a recorder; nothing is shown on the desktop.

#include "backends/fake/FakeBackend.h"
#include "core/ChatSession.h"
#include "core/SessionManager.h"
#include "platform/DesktopIntegration.h"
#include "platform/Notifier.h"

#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace canalis;
using namespace Qt::StringLiterals;

namespace {

constexpr int kTimeoutMs = 5000;

QString fixture(const QString &name)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/") + name + QStringLiteral(".out.ndjson");
}

class RecordingNotifier final : public platform::Notifier {
public:
    struct Shown {
        QString key;
        QString title;
        QString body;
    };
    bool available() const override { return true; }
    void show(const QString &key, const QString &title, const QString &body) override
    {
        shown.append({key, title, body});
    }
    void close(const QString &key) override { closed.append(key); }
    void click(const QString &key) { emit activated(key); }

    QList<Shown> shown;
    QStringList closed;
};

struct Desk {
    explicit Desk(const QStringList &fixtures)
    {
        QDir().mkpath(QStringLiteral(CANALIS_TEST_TMP));
        tmp = std::make_unique<QTemporaryDir>(QStringLiteral(CANALIS_TEST_TMP "/desktop-XXXXXX"));
        settings = std::make_unique<QSettings>(tmp->filePath(u"settings.ini"_s), QSettings::IniFormat);
        QStringList files;
        for (const QString &n : fixtures)
            files << fixture(n);
        manager = std::make_unique<SessionManager>(
            [files]() -> IAgentBackend * {
                auto *b = new fake::FakeBackend(files);
                b->setLineDelayMs(0);
                return b;
            },
            StartOptions{.cwd = u"/work"_s}, nullptr);
        desktop = std::make_unique<platform::DesktopIntegration>(manager.get(), &notifier, settings.get());
        manager->newChat();
    }

    bool turn(ChatSession *chat, const QString &text)
    {
        QSignalSpy done(chat, &ChatSession::turnFinished);
        chat->send(text);
        return done.wait(kTimeoutMs);
    }

    std::unique_ptr<QTemporaryDir> tmp;
    std::unique_ptr<QSettings> settings;
    RecordingNotifier notifier;
    std::unique_ptr<SessionManager> manager;
    std::unique_ptr<platform::DesktopIntegration> desktop;
};

} // namespace

class TestDesktop : public QObject {
    Q_OBJECT

private slots:
    void summaryLine()
    {
        using platform::DesktopIntegration;
        QCOMPARE(DesktopIntegration::summaryLine(u"hello channel"_s), u"hello channel"_s);
        QCOMPARE(DesktopIntegration::summaryLine(u"\n\n## Done\nmore"_s), u"Done"_s);
        QCOMPARE(DesktopIntegration::summaryLine(u"```bash\nls\n```"_s), u"ls"_s);
        QCOMPARE(DesktopIntegration::summaryLine(u"- **Both** ran `ls`"_s), u"Both ran ls"_s);
        QCOMPARE(DesktopIntegration::summaryLine(QString(300, u'a'), 10), QString(9, u'a') + u"…"_s);
        QCOMPARE(DesktopIntegration::summaryLine(QString()), QString());
    }

    // No window on screen counts as "not looking": a finished turn is announced.
    void finishedTurnNotifies()
    {
        Desk d({u"a_text"_s});
        ChatSession *chat = d.manager->current();
        QVERIFY(d.turn(chat, u"Reply with exactly: hello channel"_s));
        QCOMPARE(d.notifier.shown.size(), 1);
        QCOMPARE(d.notifier.shown[0].title, u"Reply with exactly: hello channel"_s); // the chat's title
        QCOMPARE(d.notifier.shown[0].body, u"hello channel"_s);
    }

    void stoppedTurnIsQuiet()
    {
        Desk d({u"a_text"_s});
        ChatSession *chat = d.manager->current();
        QSignalSpy done(chat, &ChatSession::turnFinished);
        chat->send(u"go"_s);
        chat->stop();
        QVERIFY(done.wait(kTimeoutMs));
        QVERIFY(d.notifier.shown.isEmpty());
    }

    void permissionNotifiesAndClickOpensChat()
    {
        Desk d({u"c_write_allow"_s});
        ChatSession *asking = d.manager->current();
        asking->send(u"write out.txt"_s);
        QTRY_VERIFY(asking->pendingPermissions() > 0);
        QCOMPARE(d.notifier.shown.size(), 1);
        QVERIFY2(d.notifier.shown[0].body.startsWith(u"Waiting for your answer. Write"_s),
                 qPrintable(d.notifier.shown[0].body));

        // Meanwhile another chat is on screen; clicking the notification goes back.
        d.manager->newChat(u"/elsewhere"_s);
        QVERIFY(d.manager->current() != asking);
        d.notifier.click(d.notifier.shown[0].key);
        QCOMPARE(d.manager->current(), asking);
        const MessageModel &m = asking->messageModel();
        for (int i = 0; i < m.count(); ++i) {
            if (m.item(i).permissionState == u"pending"_s)
                asking->respondPermission(m.item(i).requestId, true);
        }
        QTRY_VERIFY(!asking->busy());
    }

    void settingTurnsThemOff()
    {
        Desk d({u"a_text"_s});
        d.settings->setValue(u"desktop/notifications"_s, false);
        QVERIFY(d.turn(d.manager->current(), u"hi"_s));
        QVERIFY(d.notifier.shown.isEmpty());
    }

    // Without a tray, closing the window really closes it.
    void keepRunningNeedsTray()
    {
        Desk d({u"a_text"_s});
        QVERIFY(!d.desktop->trayAvailable());
        QVERIFY(!d.desktop->keepRunning());
        QVERIFY(!d.desktop->windowActive());
    }
};

QTEST_MAIN(TestDesktop)
#include "test_desktop.moc"
