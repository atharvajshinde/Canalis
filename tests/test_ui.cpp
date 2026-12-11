// Loads the real Main.qml over a FakeBackend and drives it with key and mouse events.
// Runs offscreen (see tests/CMakeLists.txt). No live `claude` calls.

#include "backends/fake/FakeBackend.h"
#include "core/ChatSession.h"
#include "core/HistoryIndex.h"
#include "core/Lore.h"
#include "core/SessionManager.h"
#include "ui/AppUtil.h"
#include "ui/DesktopTheme.h"

#include <QClipboard>
#include <QDir>
#include <QTemporaryDir>
#include <QGuiApplication>
#include <QImage>
#include <QPalette>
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
const QString kResumed = u"485f05c2-cd4f-45dd-b6a5-78afa51cfc92"_s;
const QString kMarkdown = u"f24574e2-ff63-47c5-8093-822d902fa3ae"_s;

// Copies a folder tree: tests work on copies of the fixture transcripts.
void copyTree(const QString &from, const QString &to)
{
    QDir().mkpath(to);
    for (const QFileInfo &fi : QDir(from).entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (fi.isDir())
            copyTree(fi.absoluteFilePath(), to + u'/' + fi.fileName());
        else
            QFile::copy(fi.absoluteFilePath(), to + u'/' + fi.fileName());
    }
}

// The fixture transcripts in a temp folder under build/, indexed.
struct History {
    History()
    {
        QDir().mkpath(QStringLiteral(CANALIS_TEST_TMP));
        tmp = std::make_unique<QTemporaryDir>(QStringLiteral(CANALIS_TEST_TMP "/ui-XXXXXX"));
        copyTree(QStringLiteral(CANALIS_FIXTURES_DIR "/history"), tmp->filePath(u"projects"_s));
        index = std::make_unique<HistoryIndex>(tmp->filePath(u"projects"_s), tmp->filePath(u"history.sqlite"_s));
        index->setTrashFunction([](const QString &) { return false; });
        index->refreshNow();
    }
    std::unique_ptr<QTemporaryDir> tmp;
    std::unique_ptr<HistoryIndex> index;
};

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

// The main roles of Breeze Dark / Breeze Light (values from Plasma 6).
QPalette breezePalette(bool dark)
{
    QPalette p;
    auto set = [&p](QPalette::ColorRole role, const char *colour) { p.setColor(role, QColor(colour)); };
    set(QPalette::Base, dark ? "#141618" : "#ffffff");
    set(QPalette::AlternateBase, dark ? "#1d1f22" : "#f7f7f7");
    set(QPalette::Window, dark ? "#202326" : "#eff0f1");
    set(QPalette::Button, dark ? "#292c30" : "#fcfcfc");
    set(QPalette::Text, dark ? "#fcfcfc" : "#232629");
    set(QPalette::WindowText, dark ? "#fcfcfc" : "#232629");
    set(QPalette::ButtonText, dark ? "#fcfcfc" : "#232629");
    set(QPalette::PlaceholderText, dark ? "#a1a9b1" : "#707d8a");
    set(QPalette::Highlight, dark ? "#4e5154" : "#3daee9");
    set(QPalette::Accent, dark ? "#4e5154" : "#3daee9");
    set(QPalette::HighlightedText, dark ? "#ffffff" : "#ffffff");
    set(QPalette::Link, dark ? "#c4c6ca" : "#2980b9");
    return p;
}

struct Ui {
    Ui(const QStringList &fixtures, int delayMs, QSize size = {900, 1100}, HistoryIndex *index = nullptr)
    {
        QStringList files;
        for (const QString &n : fixtures)
            files << QStringLiteral(CANALIS_FIXTURES_DIR "/") + n + QStringLiteral(".out.ndjson");
        manager = std::make_unique<SessionManager>(
            [this, files, delayMs]() -> IAgentBackend * {
                auto *b = new fake::FakeBackend(files);
                b->setLineDelayMs(delayMs);
                backends << b;
                return b;
            },
            StartOptions{.cwd = u"/work"_s}, index);
        manager->setSynchronousLoading(true);
        manager->newChat();
        session = manager->current();
        backend = backends.last();
        engine = std::make_unique<QQmlApplicationEngine>();
        engine->setInitialProperties({{u"sessions"_s, QVariant::fromValue<QObject *>(manager.get())}});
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

    QList<fake::FakeBackend *> backends;  // owned by their sessions
    fake::FakeBackend *backend = nullptr; // the first chat's
    std::unique_ptr<SessionManager> manager;
    ChatSession *session = nullptr; // the first chat, owned by the manager
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
};

} // namespace

class TestUi : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(u"Basic"_s);
        QVERIFY(Lore::instance().load(u":/canalis/lore/models.json"_s)); // built into canalis_ui, as in the app
    }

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

        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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

        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
        ui.session->send(u"ls and touch"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.permissionRow(), -1);
        ui.shot(u"m3-bypass-on"_s);
    }

    void viewFollowsNewOutput()
    {
        Ui ui({u"b_read"_s, u"f_markdown"_s}, 0, {900, 400});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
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

    // Real wheel input scrolls up, and stays up while output keeps streaming in.
    void wheelScrollsUpWhileStreaming()
    {
        Ui ui({u"b_read"_s, u"f_markdown"_s, u"f_markdown"_s}, 0, {900, 400});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
        ui.session->send(u"one"_s);
        QVERIFY(done.wait(kTimeoutMs));
        ui.session->send(u"two"_s);
        QVERIFY(done.wait(kTimeoutMs));
        QQuickItem *view = ui.item(u"chatView"_s);
        QTRY_VERIFY(view->property("atYEnd").toBool());

        const QPointF centre = view->mapToScene(QPointF(view->width() / 2, view->height() / 2));
        // pixel = true is a touchpad (pixel delta); false is a mouse wheel (angle delta only).
        auto wheel = [&](int steps, int dy, bool pixel) {
            for (int i = 0; i < steps; ++i) {
                QWheelEvent ev(centre, ui.window->mapToGlobal(centre), pixel ? QPoint(0, dy) : QPoint(),
                               QPoint(0, dy),
                               Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QGuiApplication::sendEvent(ui.window, &ev);
                QTest::qWait(16);
            }
        };

        // Mouse wheel (angle delta only), one notch at a time.
        QTest::qWait(300);
        const qreal bottom = view->property("contentY").toReal();
        wheel(6, 120, false);
        QTest::qWait(400);
        const qreal up = view->property("contentY").toReal();
        QVERIFY2(up < bottom - 100, qPrintable(u"contentY %1 -> %2"_s.arg(bottom).arg(up)));
        QVERIFY(!view->property("follow").toBool());

        // Output keeps streaming: the view must not jump back down.
        for (int i = 0; i < 10; ++i) {
            ui.model().appendAssistantText(u"more output\n\n"_s);
            QTest::qWait(20);
        }
        QTest::qWait(200);
        QVERIFY(!view->property("atYEnd").toBool());

        // Scrolling back to the bottom turns following on again.
        wheel(3, -40, true);
        QVERIFY(!view->property("follow").toBool());
        wheel(60, -120, false);
        QTRY_VERIFY(view->property("atYEnd").toBool());
        QTRY_VERIFY(view->property("follow").toBool());
    }

    // --- Desktop colour scheme -------------------------------------------------------------

    void kdeGlobalsStatusColours()
    {
        using canalis::app::DesktopTheme;
        const auto c = DesktopTheme::readKdeGlobals(QStringLiteral(CANALIS_FIXTURES_DIR "/theme/kdeglobals"));
        QCOMPARE(c.negative, QColor(218, 68, 83));  // [Colors:View], not [Colors:Button]
        QCOMPARE(c.positive, QColor(39, 174, 96));  // not [Colors:Window]
        QCOMPARE(c.neutral, QColor(246, 116, 0));
        QCOMPARE(c.focus, QColor(104, 107, 111));
        QVERIFY(!DesktopTheme::readKdeGlobals(u"/nonexistent/kdeglobals"_s).negative.isValid());
    }

    // The UI takes the desktop palette, and follows a scheme change live.
    void followsDesktopScheme()
    {
        using canalis::app::DesktopTheme;
        DesktopTheme::setKdeGlobalsPath(QStringLiteral(CANALIS_FIXTURES_DIR "/theme/kdeglobals"));
        const QPalette original = QGuiApplication::palette();
        auto restore = qScopeGuard([&] {
            QGuiApplication::setPalette(original);
            DesktopTheme::setKdeGlobalsPath({});
        });

        // Breeze Dark, as Plasma's platform theme sets it.
        QPalette dark = breezePalette(true);
        QGuiApplication::setPalette(dark);

        Ui ui({u"a_text"_s}, 0, {900, 500});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QObject *theme = ui.engine->singletonInstance<QObject *>("Canalis", "DesktopTheme");
        QVERIFY(theme);
        QCOMPARE(theme->property("source").toString(), u"desktop"_s);
        QVERIFY(theme->property("dark").toBool());
        QCOMPARE(ui.window->color(), QColor(0x14, 0x16, 0x18));
        QCOMPARE(theme->property("sidebar").value<QColor>(), QColor(0x20, 0x23, 0x26));
        QCOMPARE(theme->property("accent").value<QColor>(), QColor(0x4e, 0x51, 0x54));
        QCOMPARE(theme->property("danger").value<QColor>(), QColor(218, 68, 83));
        QCOMPARE(theme->property("focus").value<QColor>(), QColor(104, 107, 111));
        QVERIFY(ui.manager->dark());
        QSignalSpy done(ui.session, &ChatSession::turnFinished);
        ui.session->send(u"hi"_s);
        QVERIFY(done.wait(kTimeoutMs));
        ui.shot(u"theme-desktop-dark"_s);

        // Switching the scheme (as System Settings does) updates the open window.
        QPalette light = breezePalette(false);
        QSignalSpy changed(theme, SIGNAL(changed()));
        QGuiApplication::setPalette(light);
        QTRY_VERIFY(changed.count() > 0);
        QTRY_COMPARE(ui.window->color(), QColor(0xff, 0xff, 0xff));
        QVERIFY(!theme->property("dark").toBool());
        QTRY_VERIFY(!ui.manager->dark());
        QCOMPARE(theme->property("accent").value<QColor>(), QColor(0x3d, 0xae, 0xe9));
        ui.shot(u"theme-desktop-light"_s);
    }

    void themeFlagUsesFixedPalette()
    {
        canalis::app::AppUtil::setThemeOverride(u"dark"_s);
        auto restore = qScopeGuard([] { canalis::app::AppUtil::setThemeOverride({}); });
        canalis::app::DesktopTheme theme;
        QCOMPARE(theme.source(), u"fixed-dark"_s);
        QVERIFY(theme.dark());
        QCOMPARE(theme.bg(), QColor("#16191c"));
    }

    // --- Milestone 4: sidebar ---------------------------------------------------------------

    void sidebarOpensPastChat()
    {
        History history;
        Ui ui({u"a_text"_s}, 0, {1100, 800}, history.index.get());
        QVERIFY(ui.item(u"sidebar"_s));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(u"sessionRow_"_s + kResumed)) != nullptr);
        ui.click(row);
        QCOMPARE(ui.manager->current()->sessionId(), kResumed);
        QTRY_COMPARE(ui.item(u"chatTitle"_s)->property("text").toString(), u"Reply with exactly: hello channel"_s);
        QCOMPARE(ui.manager->current()->messageModel().count(), 6);
        ui.shot(u"m4-sidebar-open"_s);

        // The first message resumes it.
        QSignalSpy done(ui.manager->current(), &ChatSession::turnFinished);
        QQuickItem *input = ui.item(u"composerInput"_s);
        ui.click(input);
        typeText(ui.window, u"hi"_s);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QVERIFY(done.wait(kTimeoutMs));
        QCOMPARE(ui.backends.last()->lastOptions().resumeSessionId, kResumed);
    }

    void sidebarSearchFilters()
    {
        History history;
        Ui ui({u"a_text"_s}, 0, {1100, 800}, history.index.get());
        auto *list = qobject_cast<SessionListModel *>(ui.manager->list());
        QTRY_COMPARE(list->count(), 12); // 11 on disk + the new chat
        ui.click(ui.item(u"sidebarSearch"_s));
        typeText(ui.window, u"edit poem"_s);
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->row(0).title.left(14), u"Read poem.txt,"_s);
        ui.shot(u"m4-sidebar-search"_s);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(list->count(), 12);
    }

    void sidebarRenameAndDrafts()
    {
        History history;
        Ui ui({u"a_text"_s}, 0, {1100, 800}, history.index.get());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(u"sessionRow_"_s + kResumed)) != nullptr);

        // A draft in the new chat survives switching away: the chat stays listed and keeps it.
        ChatSession *fresh = ui.manager->current();
        ui.click(ui.item(u"composerInput"_s));
        typeText(ui.window, u"half a thought"_s);
        ui.click(row);
        QCOMPARE(ui.manager->current()->sessionId(), kResumed);
        QTRY_COMPARE(ui.item(u"composerInput"_s)->property("text").toString(), QString());
        QCOMPARE(fresh->draft(), u"half a thought"_s);
        QQuickItem *freshRow = nullptr;
        QTRY_VERIFY((freshRow = ui.item(u"sessionRow_"_s + fresh->sessionId())) != nullptr);
        ui.click(freshRow);
        QCOMPARE(ui.manager->current(), fresh);
        QTRY_COMPARE(ui.item(u"composerInput"_s)->property("text").toString(), u"half a thought"_s);

        // Double-click renames in place; Enter keeps it.
        QTRY_VERIFY((row = ui.item(u"sessionRow_"_s + kResumed)) != nullptr);
        const QPointF p = row->mapToScene(QPointF(40, row->height() / 2));
        QTest::mouseDClick(ui.window, Qt::LeftButton, {}, p.toPoint());
        QQuickItem *field = nullptr;
        QTRY_VERIFY((field = ui.item(u"renameField"_s)) != nullptr);
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_A, Qt::ControlModifier);
        typeText(ui.window, u"Signal check"_s);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(history.index->find(kResumed)->title, u"Signal check"_s);
        QTRY_VERIFY(!ui.item(u"renameField"_s));
        QCOMPARE(ui.manager->current()->sessionId(), kResumed); // the double-click's first click opened it
        QTRY_COMPARE(ui.item(u"chatTitle"_s)->property("text").toString(), u"Signal check"_s);
        ui.shot(u"m4-sidebar-renamed"_s);

        // Escape drops an edit.
        QTest::mouseDClick(ui.window, Qt::LeftButton, {}, p.toPoint());
        QTRY_VERIFY((field = ui.item(u"renameField"_s)) != nullptr);
        QTRY_VERIFY(field->hasActiveFocus());
        typeText(ui.window, u"nope"_s);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.item(u"renameField"_s));
        QCOMPARE(history.index->find(kResumed)->title, u"Signal check"_s);
    }

    void sidebarToggleAndNewChat()
    {
        History history;
        Ui ui({u"a_text"_s}, 0, {1100, 800}, history.index.get());
        QTRY_VERIFY(ui.item(u"sidebar"_s));
        QTest::keyClick(ui.window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(!ui.item(u"sidebar"_s));
        QTest::keyClick(ui.window, Qt::Key_B, Qt::ControlModifier);
        QTRY_VERIFY(ui.item(u"sidebar"_s));

        ui.manager->open(kMarkdown);
        ChatSession *past = ui.manager->current();
        ui.click(ui.item(u"newChatButton"_s));
        QVERIFY(ui.manager->current() != past);
        QCOMPARE(ui.manager->current()->cwd(), u"/work"_s);
        QCOMPARE(ui.item(u"chatTitle"_s)->property("text").toString(), u"New chat"_s);
    }

    // Milestone 5: attachments, slash commands, model and effort pickers.

    void attachmentsGoWithTheMessage()
    {
        Ui ui({u"a_text"_s}, 0, {1000, 800});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        const QString png = QStringLiteral(CANALIS_FIXTURES_DIR "/attach/signal.png");
        const QString notes = QStringLiteral(CANALIS_FIXTURES_DIR "/attach/notes.md");
        QVERIFY(ui.session->attachPath(png).isEmpty());
        QVERIFY(ui.session->attach(QUrl::fromLocalFile(notes)).isEmpty());
        QTRY_VERIFY(ui.item(u"attachmentStrip"_s));
        QTest::qWait(100); // the composer grows; click after it has
        ui.shot(u"m5-composer-attachments"_s);

        // Remove the first, keep the second.
        QQuickItem *remove = ui.item(u"removeAttachment"_s);
        QVERIFY(remove);
        ui.click(remove);
        QTRY_COMPARE(ui.session->attachmentViews().size(), 1);
        QCOMPARE(ui.session->attachmentViews().constFirst().toMap().value(u"name"_s).toString(), u"notes.md"_s);

        // A file alone can be sent: no text needed.
        QQuickItem *send = ui.item(u"sendButton"_s);
        QVERIFY(send->isEnabled());
        ui.click(send);
        QTRY_COMPARE(ui.backend->sentCount(), 1);
        QCOMPARE(ui.backend->lastMessage().attachments.size(), 1);
        QCOMPARE(ui.backend->lastMessage().attachments.constFirst().name, u"notes.md"_s);
        QVERIFY(ui.session->attachmentViews().isEmpty());
        QTRY_VERIFY(ui.item(u"sentAttachments"_s));
        QTRY_VERIFY(!ui.session->busy());

        // A picture from the clipboard: Ctrl+V in the input attaches it instead of pasting text.
        QImage image(64, 48, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        QGuiApplication::clipboard()->setImage(image);
        ui.item(u"composerInput"_s)->forceActiveFocus();
        QTest::keyClick(ui.window, Qt::Key_V, Qt::ControlModifier);
        QTRY_COMPARE(ui.session->attachmentViews().size(), 1);
        QCOMPARE(ui.session->attachmentViews().constFirst().toMap().value(u"kind"_s).toString(), u"image"_s);
        typeText(ui.window, u"what is this"_s);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.backend->sentCount(), 2);
        QCOMPARE(ui.backend->lastMessage().text, u"what is this"_s);
        QCOMPARE(ui.backend->lastMessage().attachments.constFirst().mediaType, u"image/jpeg"_s);
        QTRY_VERIFY(!ui.session->busy());
        ui.shot(u"m5-sent-attachments"_s);
    }

    void slashCommandsComplete()
    {
        Ui ui({u"a_text"_s}, 0, {1000, 800});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(!ui.session->commands().isEmpty()); // from the recorded initialize answer
        QQuickItem *input = ui.item(u"composerInput"_s);
        input->forceActiveFocus();
        typeText(ui.window, u"/comp"_s);
        QTRY_VERIFY(ui.item(u"slashList"_s));
        QQuickItem *list = ui.item(u"slashList"_s);
        QVERIFY(list->property("count").toInt() >= 1);
        ui.shot(u"m5-slash-commands"_s);
        // The first match is the one starting with what was typed.
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QCOMPARE(input->property("text").toString(), u"/compact "_s);
        QTRY_VERIFY(!ui.item(u"slashList"_s));
        // Enter now sends it as a message.
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.backend->sentCount(), 1);
        QCOMPARE(ui.backend->lastMessage().text, u"/compact"_s);

        // Escape closes the list without touching the text; arrows move through it.
        QTRY_VERIFY(!ui.session->busy());
        typeText(ui.window, u"/re"_s);
        QTRY_VERIFY(ui.item(u"slashList"_s));
        QTest::keyClick(ui.window, Qt::Key_Down);
        QCOMPARE(ui.item(u"slashList"_s)->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.item(u"slashList"_s));
        QCOMPARE(input->property("text").toString(), u"/re"_s);
    }

    void modelMenuSwitchesModel()
    {
        Ui ui({u"a_text"_s}, 0, {1000, 800});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(!ui.session->models().isEmpty());
        QQuickItem *button = ui.item(u"modelButton"_s);
        QVERIFY(button);
        ui.click(button);
        QQuickItem *sonnet = nullptr;
        QTRY_VERIFY((sonnet = ui.item(u"model_sonnet"_s)) != nullptr);
        QTest::qWait(100); // the popup is placed once its size is known; click after that
        ui.shot(u"m5-model-menu"_s);
        ui.click(sonnet);
        QTRY_COMPARE(ui.backend->lastSetModel(), u"sonnet"_s);
        QTRY_COMPARE(ui.session->modelChoice(), u"sonnet"_s);
        QCOMPARE(ui.session->model(), u"claude-sonnet-5-5"_s);
        QCOMPARE(ui.session->modelName(), u"Signal 5.5"_s);
        QTRY_VERIFY(!ui.item(u"model_sonnet"_s)); // menu closed
        QVERIFY(button->property("text").toString().startsWith(u"Signal 5.5"_s));
        // New chats start with the last choice.
        QCOMPARE(ui.manager->defaults().model, u"sonnet"_s);
    }

    void effortRestartsAgent()
    {
        Ui ui({u"a_text"_s}, 0, {1000, 800});
        QVERIFY(QTest::qWaitForWindowExposed(ui.window));
        QTRY_VERIFY(!ui.session->models().isEmpty());
        ui.session->send(u"hi"_s);
        QTRY_VERIFY(!ui.session->busy());
        ui.click(ui.item(u"modelButton"_s));
        QQuickItem *high = nullptr;
        QTRY_VERIFY((high = ui.item(u"effort_high"_s)) != nullptr);
        // The popup is placed above the button once its size is known; click only after that.
        QTRY_VERIFY(high->mapToScene({0, 0}).y() > 0 && high->mapToScene({0, 0}).y() < ui.window->height() - 60);
        QTest::qWait(50);
        ui.shot(u"m5-effort"_s);
        ui.click(high);
        QCOMPARE(ui.session->effort(), u"high"_s);
        // The process restarts with --effort high, resuming the same conversation.
        QTRY_VERIFY(ui.session->connected() && !ui.session->restarting());
        QCOMPARE(ui.backend->lastOptions().effort, u"high"_s);
        QCOMPARE(ui.backend->lastOptions().resumeSessionId, ui.session->sessionId());
        QTRY_VERIFY(ui.item(u"modelButton"_s)->property("text").toString().contains(u"high"_s));
    }
};

QTEST_MAIN(TestUi)
#include "test_ui.moc"
