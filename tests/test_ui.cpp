// Loads the real Main.qml over a FakeBackend and drives it with key and mouse events.
// Runs offscreen (see tests/CMakeLists.txt). No live `claude` calls.

#include "backends/fake/FakeBackend.h"
#include "core/ChatSession.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTest>
#include <QtQml/QQmlExtensionPlugin>

Q_IMPORT_QML_PLUGIN(CanalisPlugin)

using namespace canalis;
using namespace Qt::StringLiterals;

namespace {

constexpr int kTimeoutMs = 5000;

// QTest::keyClicks only exists for widgets.
void typeText(QWindow *window, const QString &text)
{
    for (QChar c : text)
        QTest::keyClick(window, c.toLatin1());
}

QQuickItem *findItem(QQuickItem *root, const QString &name)
{
    if (!root)
        return nullptr;
    if (root->objectName() == name && root->isVisible())
        return root;
    const auto children = root->childItems();
    for (QQuickItem *child : children) {
        if (QQuickItem *found = findItem(child, name))
            return found;
    }
    return nullptr;
}

struct Ui {
    Ui(const QStringList &fixtures, int delayMs, QSize size = {900, 1100})
    {
        QStringList files;
        for (const QString &n : fixtures)
            files << QStringLiteral(CANALIS_FIXTURES_DIR "/") + n + QStringLiteral(".out.ndjson");
        backend = new fake::FakeBackend(files);
        backend->setLineDelayMs(delayMs);
        session = std::make_unique<ChatSession>(backend, StartOptions{u"/work"_s, {}, {}, {}});
        engine = std::make_unique<QQmlApplicationEngine>();
        engine->setInitialProperties({{u"chat"_s, QVariant::fromValue<QObject *>(session.get())}});
        engine->loadFromModule("Canalis", "Main");
        if (!engine->rootObjects().isEmpty())
            window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst());
        if (window) {
            window->resize(size);
            window->requestActivate();
        }
        session->start();
    }

    QQuickItem *item(const QString &name)
    {
        QQuickItem *root = window->contentItem();
        while (root->parentItem())
            root = root->parentItem();
        return findItem(root, name);
    }

    void click(QQuickItem *target)
    {
        const QPointF p = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, {}, p.toPoint());
    }

    MessageModel &model() { return session->messageModel(); }
    QString kindAt(int row) { return model().index(row).data(MessageModel::KindRole).toString(); }
    int rowOf(const QString &kind)
    {
        for (int i = 0; i < model().rowCount(); ++i) {
            if (kindAt(i) == kind)
                return i;
        }
        return -1;
    }

    int permissionRow()
    {
        for (int i = 0; i < model().rowCount(); ++i) {
            if (!model().index(i).data(MessageModel::PermissionStateRole).toString().isEmpty())
                return i;
        }
        return -1;
    }

    QString permissionState() { return model().index(permissionRow()).data(MessageModel::PermissionStateRole).toString(); }

    // Saves the window to $CANALIS_SHOT_DIR/<name>.png when that is set (for reviewing the UI).
    void shot(const QString &name)
    {
        const QString dir = qEnvironmentVariable("CANALIS_SHOT_DIR");
        if (dir.isEmpty())
            return;
        QTest::qWait(150); // let the last frame settle
        window->grabWindow().save(dir + u'/' + name + u".png"_s);
    }

    fake::FakeBackend *backend = nullptr; // owned by the session
    std::unique_ptr<ChatSession> session;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
};

} // namespace

class TestUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle(u"Basic"_s); }

    void enterSendsShiftEnterAddsLine()
    {
        Ui ui({u"a_text"_s}, 0);
        QVERIFY(ui.window);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QQuickItem *input = ui.item(u"composerInput"_s);
        QVERIFY(input);
        QTRY_VERIFY(input->hasActiveFocus());

        typeText(ui.window, u"hello"_s);
        QTest::keyClick(ui.window, Qt::Key_Return, Qt::ShiftModifier);
        typeText(ui.window, u"world"_s);
        QCOMPARE(input->property("text").toString(), u"hello\nworld"_s);
        QCOMPARE(ui.model().rowCount(), 0);

        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QCOMPARE(ui.model().rowCount(), 1);
        QCOMPARE(ui.model().index(0).data(MessageModel::TextRole).toString(), u"hello\nworld"_s);
        QCOMPARE(input->property("text").toString(), QString());
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.kindAt(1), u"assistant"_s);
    }

    void escapeAndStopButton()
    {
        Ui ui({u"f_markdown"_s, u"f_markdown"_s}, 15);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QQuickItem *button = ui.item(u"sendButton"_s);
        QVERIFY(button);
        QCOMPARE(button->property("enabled").toBool(), false); // empty input

        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        typeText(ui.window, u"markdown"_s);
        QCOMPARE(button->property("text").toString(), u"Send"_s);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(ui.rowOf(u"assistant"_s) >= 0, kTimeoutMs);
        QCOMPARE(button->property("text").toString(), u"Stop"_s);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.model().index(ui.model().rowCount() - 1).data(MessageModel::TextRole).toString(), u"Stopped"_s);

        // Second turn: stop with the button instead.
        typeText(ui.window, u"again"_s);
        ui.click(button);
        QCOMPARE(ui.session->busy(), true);
        QTRY_VERIFY_WITH_TIMEOUT(ui.model().index(ui.model().rowCount() - 1).data(MessageModel::KindRole).toString()
                                     == u"assistant"_s,
                                 kTimeoutMs);
        ui.click(button);
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.model().index(ui.model().rowCount() - 1).data(MessageModel::TextRole).toString(), u"Stopped"_s);
    }

    void copyButtonCopiesCode()
    {
        Ui ui({u"f_markdown"_s}, 0);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"markdown"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QGuiApplication::clipboard()->clear();
        QQuickItem *copy = nullptr;
        QTRY_VERIFY((copy = ui.item(u"copyButton"_s)) != nullptr);
        ui.click(copy);
        const QString copied = QGuiApplication::clipboard()->text();
        QVERIFY2(copied.startsWith(u"def mean(values):"), qPrintable(copied));
        QVERIFY(copied.endsWith(u"print(mean([1, 2, 3, 4]))"));
        QTRY_COMPARE(copy->property("text").toString(), u"Copied"_s);
    }

    void allowButtonAnswersPermission()
    {
        Ui ui({u"c_write_allow"_s}, 0);
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"write"_s);
        QQuickItem *allow = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((allow = ui.item(u"allowButton"_s)) != nullptr, kTimeoutMs);
        QVERIFY(ui.item(u"denyButton"_s));
        ui.click(allow);
        QCOMPARE(ui.permissionState(), u"allowed"_s);
        QCOMPARE(ui.backend->replies().size(), 1);
        QVERIFY(!ui.backend->replies()[0].always);
        QVERIFY(done.wait(kTimeoutMs));
        QTRY_VERIFY(ui.item(u"allowButton"_s) == nullptr); // buttons hide once answered
    }

    // --- Milestone 3 ------------------------------------------------------------------------

    void alwaysAllowButton()
    {
        Ui ui({u"g_bash"_s}, 0, {900, 700});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"ls and touch"_s);
        QQuickItem *always = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((always = ui.item(u"alwaysButton"_s)) != nullptr, kTimeoutMs);
        ui.shot(u"m3-pending-always"_s);
        ui.click(always);
        QCOMPARE(ui.permissionState(), u"allowed"_s);
        QCOMPARE(ui.backend->replies().size(), 1);
        QVERIFY(ui.backend->replies()[0].always);
        QVERIFY(done.wait(kTimeoutMs));
        // The recorded CLI switched to accept-edits; the mode button says so.
        QTRY_VERIFY(ui.item(u"modeButton"_s)->property("text").toString().contains(u"Accept edits"));
    }

    void denyWithReasonField()
    {
        Ui ui({u"i_deny_reason"_s}, 0, {900, 700});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"rm out.txt"_s);
        QQuickItem *deny = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((deny = ui.item(u"denyButton"_s)) != nullptr, kTimeoutMs);
        QVERIFY(!ui.item(u"denyReason"_s));
        ui.click(deny);
        QQuickItem *reason = nullptr;
        QTRY_VERIFY((reason = ui.item(u"denyReason"_s)) != nullptr);
        QTRY_VERIFY(reason->hasActiveFocus());
        typeText(ui.window, u"keep it"_s);
        ui.shot(u"m3-deny-reason"_s);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QCOMPARE(ui.permissionState(), u"denied"_s);
        QCOMPARE(ui.backend->replies().size(), 1);
        QVERIFY(!ui.backend->replies()[0].allow);
        QCOMPARE(ui.backend->replies()[0].denyMessage, u"keep it"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QTRY_VERIFY(ui.item(u"denyReason"_s) == nullptr);
    }

    void cardsExpandAndShowDiffs()
    {
        Ui ui({u"g_edit"_s}, 0, {900, 900});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"edit"_s);
        QQuickItem *allow = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((allow = ui.item(u"allowButton"_s)) != nullptr, kTimeoutMs);
        QVERIFY(ui.item(u"diffView"_s)); // the change is visible while deciding
        ui.click(allow);
        QVERIFY(done.wait(kTimeoutMs));

        // The Read card's output is behind its toggle.
        int read = -1;
        for (int i = 0; i < ui.model().rowCount(); ++i)
            if (ui.model().index(i).data(MessageModel::ToolNameRole).toString() == u"Read")
                read = i;
        QVERIFY(read >= 0);
        QVERIFY(!ui.item(u"toolOutput"_s));
        QQuickItem *toggle = ui.item(u"expandToggle"_s);
        QVERIFY(toggle);
        ui.click(toggle);
        QTRY_VERIFY(ui.model().index(read).data(MessageModel::ExpandedRole).toBool());
        QQuickItem *output = nullptr;
        QTRY_VERIFY((output = ui.item(u"toolOutput"_s)) != nullptr);
        QVERIFY(output->property("text").toString().contains(u"the channel is open"));
        ui.shot(u"m3-edit-expanded"_s);
        ui.click(toggle);
        QTRY_VERIFY(!ui.model().index(read).data(MessageModel::ExpandedRole).toBool());
    }

    void modeMenuAndShortcut()
    {
        Ui ui({u"a_text"_s}, 0, {900, 700});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QQuickItem *button = ui.item(u"modeButton"_s);
        QVERIFY(button);
        QTRY_VERIFY(button->property("text").toString().contains(u"Ask first"));
        ui.click(button);
        QQuickItem *accept = nullptr;
        QTRY_VERIFY((accept = ui.item(u"mode_acceptEdits"_s)) != nullptr);
        ui.shot(u"m3-mode-menu"_s);
        ui.click(accept);
        QTRY_COMPARE(ui.session->permissionMode(), u"acceptEdits"_s);
        QTRY_VERIFY(ui.item(u"mode_acceptEdits"_s) == nullptr); // menu closed

        // Shift+Tab in the composer: accept-edits -> plan -> default.
        QQuickItem *input = ui.item(u"composerInput"_s);
        input->forceActiveFocus();
        QTest::keyClick(ui.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(ui.session->permissionMode(), u"plan"_s);
        QTest::keyClick(ui.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_COMPARE(ui.session->permissionMode(), u"default"_s);
    }

    void bypassNeedsConfirmation()
    {
        Ui ui({u"g_bash"_s}, 0, {900, 700});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(ui.session->connected());
        auto openBypass = [&ui] {
            ui.click(ui.item(u"modeButton"_s));
            QQuickItem *bypass = nullptr;
            QTRY_VERIFY((bypass = ui.item(u"mode_bypassPermissions"_s)) != nullptr);
            ui.click(bypass);
        };

        openBypass();
        QQuickItem *cancel = nullptr;
        QTRY_VERIFY((cancel = ui.item(u"bypassCancel"_s)) != nullptr);
        ui.shot(u"m3-bypass-confirm"_s);
        ui.click(cancel);
        QTRY_VERIFY(ui.item(u"bypassCancel"_s) == nullptr);
        QCOMPARE(ui.session->permissionMode(), u"default"_s);
        QVERIFY(!ui.session->restarting());

        openBypass();
        QQuickItem *confirm = nullptr;
        QTRY_VERIFY((confirm = ui.item(u"bypassConfirmButton"_s)) != nullptr);
        ui.click(confirm);
        QTRY_COMPARE(ui.session->permissionMode(), u"bypassPermissions"_s);
        QTRY_VERIFY(ui.session->connected() && !ui.session->restarting());
        QTRY_VERIFY(ui.item(u"modeButton"_s)->property("text").toString().contains(u"Bypass"));

        // No prompt in bypass: the turn runs straight through.
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"ls and touch"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.permissionRow(), -1);
        ui.shot(u"m3-bypass-on"_s);
    }

    void viewFollowsNewOutput()
    {
        Ui ui({u"b_read"_s, u"f_markdown"_s}, 0, {900, 400});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session.get(), &ChatSession::turnFinished);
        ui.session->send(u"one"_s);
        QVERIFY(done.wait(kTimeoutMs));
        ui.session->send(u"two"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QQuickItem *view = ui.item(u"chatView"_s);
        QVERIFY(view);
        QTRY_VERIFY(view->property("contentHeight").toReal() > view->height());
        QTRY_VERIFY(view->property("atYEnd").toBool());
        QVERIFY(view->property("follow").toBool());

        // Scrolled up by the user: new output must not pull the view down.
        view->setProperty("follow", false);
        view->setProperty("contentY", view->property("originY").toReal());
        QTest::qWait(50);
        auto topRow = [view] {
            int row = -1;
            QMetaObject::invokeMethod(view, "indexAt", Q_RETURN_ARG(int, row), Q_ARG(qreal, 10.0),
                                      Q_ARG(qreal, view->property("contentY").toReal() + 30.0));
            return row;
        };
        const int parkedRow = topRow();
        QCOMPARE(parkedRow, 0);
        ui.model().appendAssistantText(u"more output\n\n"_s.repeated(40));
        ui.model().addTurnInfo(QString(), u"x"_s);
        QTest::qWait(100);
        QCOMPARE(topRow(), parkedRow);
        QVERIFY(!view->property("atYEnd").toBool());

        // Sending a new message jumps back to the bottom.
        ui.session->send(u"three"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QTRY_VERIFY(view->property("atYEnd").toBool());
    }
};

QTEST_MAIN(TestUi)
#include "test_ui.moc"
