// Milestone 5 (desktop polish), core side: attachments, the message the CLI gets, lore names,
// models and slash commands from the backend, switching model and effort, and past chats with
// attachments. Over FakeBackend and recorded fixtures; no live `claude` calls.

#include "backends/claudecode/ClaudeCodeBackend.h"
#include "backends/claudecode/StreamJsonParser.h"
#include "backends/claudecode/Transcript.h"
#include "backends/fake/FakeBackend.h"
#include "core/Attachment.h"
#include "core/ChatSession.h"
#include "core/Lore.h"
#include "core/SessionManager.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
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

QString attachFile(const QString &name)
{
    return QStringLiteral(CANALIS_FIXTURES_DIR "/attach/") + name;
}

// The initialize answer recorded in a fixture.
QJsonObject initializeBody(const QString &name)
{
    QFile f(fixture(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    while (!f.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
        if (o.value(u"type"_s).toString() == u"control_response"_s)
            return o.value(u"response"_s).toObject().value(u"response"_s).toObject();
    }
    return {};
}

struct Chat {
    explicit Chat(const QStringList &names = {u"a_text"_s})
    {
        QStringList files;
        for (const QString &n : names)
            files << fixture(n);
        backend = new fake::FakeBackend(files);
        backend->setLineDelayMs(0);
        session = std::make_unique<ChatSession>(backend, StartOptions{.cwd = u"/work"_s});
    }
    bool turn(const QString &text)
    {
        QSignalSpy done(session.get(), &ChatSession::turnFinished);
        session->send(text);
        return done.wait(kTimeoutMs);
    }
    fake::FakeBackend *backend;
    std::unique_ptr<ChatSession> session;
};

} // namespace

class TestPolish : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(Lore::instance().load(QStringLiteral(CANALIS_SOURCE_DIR "/lore/models.json")));
        QDir().mkpath(QStringLiteral(CANALIS_TEST_TMP));
    }

    // --- Attachments ---

    void smallPictureIsSentAsItIs()
    {
        QString error;
        const auto a = attachments::fromFile(attachFile(u"signal.png"_s), &error);
        QVERIFY2(a, qPrintable(error));
        QCOMPARE(a->kind, Attachment::Kind::Image);
        QCOMPARE(a->mediaType, u"image/png"_s);
        QFile f(attachFile(u"signal.png"_s));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(a->data, f.readAll()); // no quality lost
        QVERIFY(a->thumbnail.startsWith(u"data:image/png;base64,"_s));
        const QImage thumb = QImage::fromData(QByteArray::fromBase64(a->thumbnail.mid(22).toLatin1()));
        QVERIFY(!thumb.isNull());
        QVERIFY(thumb.width() <= attachments::kThumbnailEdge && thumb.height() <= attachments::kThumbnailEdge);
        QCOMPARE(attachments::toVariant(*a).value(u"kind"_s).toString(), u"image"_s);
    }

    void largePictureIsScaledDown()
    {
        QString error;
        const auto a = attachments::fromFile(attachFile(u"big.jpg"_s), &error); // 3000x2000
        QVERIFY2(a, qPrintable(error));
        QCOMPARE(a->mediaType, u"image/jpeg"_s);
        QImage sent = QImage::fromData(a->data);
        QCOMPARE(sent.width(), attachments::kMaxImageEdge);
        QCOMPARE(sent.height(), 1045); // 2000 * 1568 / 3000, rounded
    }

    void pastedPictureWithTransparencyStaysPng()
    {
        QImage image(300, 200, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        QString error;
        const auto a = attachments::fromImage(image, u"Pasted picture 1"_s, &error);
        QVERIFY2(a, qPrintable(error));
        QCOMPARE(a->mediaType, u"image/png"_s);
        QVERIFY(a->path.isEmpty());
        QVERIFY(!attachments::fromImage(QImage(), u"x"_s, &error));
        QVERIFY(!error.isEmpty());
    }

    void pdfAndTextFiles()
    {
        QString error;
        const auto pdf = attachments::fromFile(attachFile(u"signal.pdf"_s), &error);
        QVERIFY2(pdf, qPrintable(error));
        QCOMPARE(pdf->kind, Attachment::Kind::Pdf);
        QCOMPARE(pdf->mediaType, u"application/pdf"_s);
        QVERIFY(pdf->data.startsWith("%PDF"));

        const auto text = attachments::fromFile(attachFile(u"notes.md"_s), &error);
        QVERIFY2(text, qPrintable(error));
        QCOMPARE(text->kind, Attachment::Kind::Text);
        QVERIFY(QString::fromUtf8(text->data).contains(u"Noise adds entropy."_s));
        QCOMPARE(attachments::toVariant(*text).value(u"size"_s).toString(), u"86 B"_s);

        // As sent, and read back from a past chat.
        const QString wrapped = attachments::wrapText(*text);
        QVERIFY(wrapped.startsWith(u"<attached_file name=\"notes.md\" path=\""_s));
        QString name;
        QVERIFY(attachments::unwrapText(wrapped, &name));
        QCOMPARE(name, u"notes.md"_s);
        QVERIFY(!attachments::unwrapText(u"just text"_s, &name));

        // Odd names survive the round trip.
        Attachment odd = *text;
        odd.name = u"a \"b\" <c> & d.txt"_s;
        QVERIFY(attachments::unwrapText(attachments::wrapText(odd), &name));
        QCOMPARE(name, odd.name);
    }

    void unsupportedFilesAreRefused()
    {
        QString error;
        QVERIFY(!attachments::fromFile(attachFile(u"random.bin"_s), &error));
        QVERIFY2(error.contains(u"not a picture, PDF or text file"_s), qPrintable(error));
        QVERIFY(!attachments::fromFile(attachFile(u"missing.txt"_s), &error));
        QVERIFY2(error.contains(u"is not a file"_s), qPrintable(error));

        QTemporaryDir dir(QStringLiteral(CANALIS_TEST_TMP "/polish-XXXXXX"));
        QFile big(dir.filePath(u"huge.log"_s));
        QVERIFY(big.open(QIODevice::WriteOnly));
        big.write(QByteArray(attachments::kMaxTextBytes + 1, 'x'));
        big.close();
        QVERIFY(!attachments::fromFile(big.fileName(), &error));
        QVERIFY2(error.contains(u"too large"_s), qPrintable(error));
    }

    void formatBytes()
    {
        QCOMPARE(attachments::formatBytes(980), u"980 B"_s);
        QCOMPARE(attachments::formatBytes(12 * 1024), u"12 KB"_s);
        QCOMPARE(attachments::formatBytes(3565158), u"3.4 MB"_s);
    }

    // --- What the CLI gets ---

    void userMessageBlocks()
    {
        using claudecode::ClaudeCodeBackend;
        // Text only: a plain string, as before.
        QJsonObject plain = ClaudeCodeBackend::buildUserMessage(UserMessage(u"hello"_s));
        QCOMPARE(plain.value(u"message"_s).toObject().value(u"content"_s).toString(), u"hello"_s);

        QString error;
        UserMessage m(u"what are these?"_s);
        m.attachments << *attachments::fromFile(attachFile(u"notes.md"_s), &error)
                      << *attachments::fromFile(attachFile(u"signal.png"_s), &error)
                      << *attachments::fromFile(attachFile(u"signal.pdf"_s), &error);
        const QJsonArray blocks =
            ClaudeCodeBackend::buildUserMessage(m).value(u"message"_s).toObject().value(u"content"_s).toArray();
        QCOMPARE(blocks.size(), 4);
        // Pictures and documents first, then text files, then the words.
        QCOMPARE(blocks[0].toObject().value(u"type"_s).toString(), u"image"_s);
        const QJsonObject source = blocks[0].toObject().value(u"source"_s).toObject();
        QCOMPARE(source.value(u"type"_s).toString(), u"base64"_s);
        QCOMPARE(source.value(u"media_type"_s).toString(), u"image/png"_s);
        QCOMPARE(QByteArray::fromBase64(source.value(u"data"_s).toString().toLatin1()), m.attachments[1].data);
        QCOMPARE(blocks[1].toObject().value(u"type"_s).toString(), u"document"_s);
        QCOMPARE(blocks[1].toObject().value(u"source"_s).toObject().value(u"media_type"_s).toString(),
                 u"application/pdf"_s);
        QVERIFY(blocks[2].toObject().value(u"text"_s).toString().startsWith(u"<attached_file name=\"notes.md\""_s));
        QCOMPARE(blocks[3].toObject().value(u"text"_s).toString(), u"what are these?"_s);

        // Attachments alone: no empty text block.
        m.text.clear();
        QCOMPARE(ClaudeCodeBackend::buildUserMessage(m).value(u"message"_s).toObject().value(u"content"_s).toArray().size(),
                 3);
    }

    void effortFlag()
    {
        StartOptions o;
        QVERIFY(!claudecode::ClaudeCodeBackend::buildArguments(o).contains(u"--effort"_s));
        o.effort = u"high"_s;
        const QStringList args = claudecode::ClaudeCodeBackend::buildArguments(o);
        const qsizetype at = args.indexOf(u"--effort"_s);
        QVERIFY(at > 0);
        QCOMPARE(args.at(at + 1), u"high"_s);
    }

    // --- Lore names ---

    void loreNames()
    {
        Lore &lore = Lore::instance();
        QVERIFY(lore.count() >= 4);
        QCOMPARE(lore.name(u"claude-opus-5-5"_s), u"Entropy 5.5"_s);
        QCOMPARE(lore.name(u"claude-haiku-5-5"_s), u"Bit 5.5"_s);
        QCOMPARE(lore.display(u"claude-unknown-9"_s, u"Unknown 9"_s), u"Unknown 9"_s);
        QCOMPARE(lore.display(u"claude-unknown-9"_s), u"claude-unknown-9"_s);
        lore.setEnabled(false);
        QCOMPARE(lore.display(u"claude-opus-5-5"_s, u"Opus 5.5"_s), u"Opus 5.5"_s);
        lore.setEnabled(true);

        Lore bad;
        QString error;
        QVERIFY(!bad.loadJson("not json", &error));
        QVERIFY(!error.isEmpty());
    }

    // --- Models and slash commands ---

    void capabilitiesFromInitialize()
    {
        const auto caps = claudecode::StreamJsonParser::parseCapabilities(initializeBody(u"a_text"_s));
        QVERIFY(caps);
        QVERIFY(caps->models.size() >= 5);
        const ModelInfo &first = caps->models.constFirst();
        QCOMPARE(first.value, u"default"_s);
        QVERIFY(!first.resolvedModel.isEmpty());
        QVERIFY(first.effortLevels.contains(u"high"_s));
        QVERIFY(std::any_of(caps->models.begin(), caps->models.end(), [](const ModelInfo &m) { return m.secondary; }));
        QVERIFY(std::any_of(caps->commands.begin(), caps->commands.end(),
                            [](const SlashCommand &c) { return c.name == u"compact"_s && !c.description.isEmpty(); }));
        // Internal entries are left out.
        QVERIFY(std::none_of(caps->commands.begin(), caps->commands.end(),
                             [](const SlashCommand &c) { return c.name.startsWith(u"__"_s); }));
        QVERIFY(!claudecode::StreamJsonParser::parseCapabilities(QJsonObject{{u"pid"_s, 1}}));
    }

    void chatGetsModelsAndCommands()
    {
        Chat chat;
        QSignalSpy got(chat.session.get(), &ChatSession::capabilitiesReceived);
        chat.session->start();
        QVERIFY(got.wait(kTimeoutMs));
        QVERIFY(chat.session->hasOwnCapabilities());
        const QVariantList models = chat.session->models();
        QVERIFY(!models.isEmpty());
        const QVariantMap def = models.constFirst().toMap();
        QCOMPARE(def.value(u"value"_s).toString(), u"default"_s);
        QCOMPARE(def.value(u"name"_s).toString(), u"Default (Entropy 5.5)"_s);
        QVERIFY(!chat.session->commands().isEmpty());
    }

    void switchModel()
    {
        Chat chat;
        // Before the process runs: remembered for its start; the name resolves through the list.
        chat.session->setCapabilities(*claudecode::StreamJsonParser::parseCapabilities(initializeBody(u"a_text"_s)),
                                      false);
        QSignalSpy choice(chat.session.get(), &ChatSession::choiceChanged);
        chat.session->setModel(u"fable"_s);
        QCOMPARE(chat.session->modelChoice(), u"fable"_s);
        QCOMPARE(chat.session->model(), u"claude-fable-5-2"_s);
        QCOMPARE(chat.session->modelName(), u"Capacity 5.2"_s);
        QCOMPARE(choice.size(), 1);
        QVERIFY(chat.turn(u"hi"_s));
        QCOMPARE(chat.backend->lastOptions().model, u"fable"_s);

        // While it runs: a set_model request, confirmed by the backend.
        chat.session->setModel(u"sonnet"_s);
        QCOMPARE(chat.backend->lastSetModel(), u"sonnet"_s);
        QTRY_COMPARE(chat.session->modelChoice(), u"sonnet"_s);
        QCOMPARE(chat.session->modelName(), u"Signal 5.5"_s);
        // Back to the default.
        chat.session->setModel(QString());
        QTRY_COMPARE(chat.session->modelChoice(), QString());
    }

    void switchEffort()
    {
        Chat chat({u"a_text"_s});
        chat.session->setEffort(u"low"_s); // not running: just remembered
        QCOMPARE(chat.session->effort(), u"low"_s);
        QVERIFY(chat.turn(u"one"_s));
        QCOMPARE(chat.backend->lastOptions().effort, u"low"_s);
        const QString id = chat.session->sessionId();

        // Running and idle: restart with the new effort, resuming the conversation.
        chat.session->setEffort(u"max"_s);
        QVERIFY(chat.session->restarting());
        QTRY_VERIFY(chat.session->connected() && !chat.session->restarting());
        QCOMPARE(chat.backend->lastOptions().effort, u"max"_s);
        QCOMPARE(chat.backend->lastOptions().resumeSessionId, id);
        QVERIFY(chat.turn(u"two"_s));
    }

    void effortRefusedDuringTurn()
    {
        Chat chat({u"a_text"_s});
        chat.backend->setLineDelayMs(20);
        chat.session->send(u"slow"_s);
        QVERIFY(chat.session->busy());
        chat.session->setEffort(u"high"_s);
        QCOMPARE(chat.session->effort(), QString());
        const MessageModel &m = chat.session->messageModel();
        bool found = false;
        for (int i = 0; i < m.count(); ++i)
            found = found || m.item(i).text.contains(u"Stop the running turn before changing the effort"_s);
        QVERIFY(found);
        QTRY_VERIFY(!chat.session->busy());
    }

    void attachmentsGoWithTheNextMessage()
    {
        Chat chat;
        QSignalSpy changed(chat.session.get(), &ChatSession::attachmentsChanged);
        QVERIFY(chat.session->attachPath(attachFile(u"signal.png"_s)).isEmpty());
        QVERIFY(chat.session->attach(QUrl::fromLocalFile(attachFile(u"notes.md"_s))).isEmpty());
        QVERIFY(!chat.session->attach(QUrl(u"https://example.com/a.png"_s)).isEmpty());
        QVERIFY(!chat.session->attachPath(attachFile(u"random.bin"_s)).isEmpty());
        QCOMPARE(chat.session->attachmentViews().size(), 2);
        QCOMPARE(changed.size(), 2);
        chat.session->removeAttachment(5); // out of range: ignored
        QCOMPARE(chat.session->attachmentViews().size(), 2);

        // Attachments alone are a message.
        QVERIFY(chat.turn(QString()));
        QCOMPARE(chat.backend->lastMessage().attachments.size(), 2);
        QVERIFY(chat.session->attachmentViews().isEmpty());
        const MessageModel &m = chat.session->messageModel();
        QCOMPARE(m.item(0).kind, MessageModel::Kind::User);
        QCOMPARE(m.item(0).attachments.size(), 2);
        QCOMPARE(m.item(0).attachments.at(1).toMap().value(u"name"_s).toString(), u"notes.md"_s);

        // At most kMaxCount per message.
        for (int i = 0; i < attachments::kMaxCount; ++i)
            QVERIFY(chat.session->attachPath(attachFile(u"notes.md"_s)).isEmpty());
        QVERIFY(chat.session->attachPath(attachFile(u"notes.md"_s)).contains(u"At most"_s));
        chat.session->clearAttachments();
        QVERIFY(chat.session->attachmentViews().isEmpty());
    }

    // --- Shared list, cache and probe ---

    void managerCachesAndProbes()
    {
        QTemporaryDir dir(QStringLiteral(CANALIS_TEST_TMP "/polish-XXXXXX"));
        const QString cache = dir.filePath(u"capabilities.json"_s);
        QList<fake::FakeBackend *> made;
        auto factory = [&made]() -> IAgentBackend * {
            auto *b = new fake::FakeBackend({fixture(u"a_text"_s)});
            b->setLineDelayMs(0);
            made << b;
            return b;
        };
        {
            SessionManager manager(factory, StartOptions{.cwd = u"/work"_s}, nullptr);
            manager.setCapabilitiesCache(cache);
            QVERIFY(!manager.hasCapabilities());
            manager.newChat();
            QVERIFY(manager.current()->models().isEmpty());
            // The probe starts a backend only to learn the list, then stops it.
            QSignalSpy changed(&manager, &SessionManager::capabilitiesChanged);
            manager.probeCapabilities();
            QVERIFY(changed.wait(kTimeoutMs));
            QVERIFY(manager.hasCapabilities());
            QTRY_VERIFY(!made.last()->running());
            // The chat on screen got the list as a fallback, before its own process started.
            QVERIFY(!manager.current()->models().isEmpty());
            QVERIFY(!manager.current()->hasOwnCapabilities());
            QVERIFY(QFile::exists(cache));
            // A second probe does nothing: the list is known.
            const qsizetype before = made.size();
            manager.probeCapabilities();
            QCOMPARE(made.size(), before);

            // Picking a model becomes the default for new chats.
            QSignalSpy defaults(&manager, &SessionManager::defaultsChanged);
            manager.current()->setModel(u"haiku"_s);
            QCOMPARE(defaults.size(), 1);
            QCOMPARE(manager.defaults().model, u"haiku"_s);
        }
        // A new run reads the cache: no probe needed.
        SessionManager again(factory, StartOptions{.cwd = u"/work"_s}, nullptr);
        again.setCapabilitiesCache(cache);
        QVERIFY(again.hasCapabilities());
        QVERIFY(!again.capabilities().commands.isEmpty());
        again.newChat();
        QCOMPARE(again.current()->models().constFirst().toMap().value(u"value"_s).toString(), u"default"_s);
    }

    // --- Past chats ---

    void pastChatShowsAttachments()
    {
        const QString path = QStringLiteral(CANALIS_FIXTURES_DIR "/attach/-home-user-Projects-Canalis--scratch-spike-"
                                            "sandbox/2b69966f-a2d1-4183-98ca-95100a5c5b7c.jsonl");
        const Transcript t = claudecode::loadTranscript(path);
        QVERIFY2(t.error.isEmpty(), qPrintable(t.error));
        std::vector<HistoryPrompt> prompts;
        for (const HistoryItem &item : t.items) {
            if (const auto *p = std::get_if<HistoryPrompt>(&item))
                prompts.push_back(*p);
        }
        // One prompt row: the CLI's "[Image: source: ...]" note is not shown.
        QCOMPARE(prompts.size(), size_t(1));
        QCOMPARE(prompts[0].text, u"Describe each attached file in one short line each. No tools."_s);
        QCOMPARE(prompts[0].attachments.size(), 3);
        const QVariantMap image = prompts[0].attachments.at(0).toMap();
        QCOMPARE(image.value(u"kind"_s).toString(), u"image"_s);
        QVERIFY(image.value(u"thumbnail"_s).toString().startsWith(u"data:image/png;base64,"_s));
        QCOMPARE(prompts[0].attachments.at(1).toMap().value(u"kind"_s).toString(), u"pdf"_s);
        QCOMPARE(prompts[0].attachments.at(2).toMap().value(u"name"_s).toString(), u"notes.md"_s);

        const SessionSummary s = claudecode::summarizeTranscript(path);
        QCOMPARE(s.firstPrompt, u"Describe each attached file in one short line each. No tools."_s);

        // Into a chat: the user row carries the chips.
        Chat chat;
        chat.session->loadHistory(t);
        QCOMPARE(chat.session->messageModel().item(0).attachments.size(), 3);
    }
};

QTEST_MAIN(TestPolish)
#include "test_polish.moc"
