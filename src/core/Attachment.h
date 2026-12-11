// Files and pictures sent along with a message: images, PDFs and text files.
//
// - Images are scaled to at most kMaxImageEdge pixels on the long side (larger ones cost tokens
//   without helping the model) and kept as PNG, JPEG, GIF or WebP.
// - PDFs go as they are, up to kMaxPdfBytes.
// - Text files (source code, notes, JSON...) go as text, up to kMaxTextBytes, wrapped in an
//   <attached_file> tag so past chats can show them as attachments again.
// Anything else is refused with a reason.
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

class QImage;

namespace canalis {

struct Attachment {
    enum class Kind { Image, Pdf, Text };
    Kind kind = Kind::Text;
    QString name;      // shown on the chip
    QString path;      // the source file; empty for a pasted picture
    QString mediaType; // "image/png", "application/pdf", "text/plain"
    QByteArray data;   // what is sent: image bytes, PDF bytes, or UTF-8 text
    qint64 sourceBytes = 0;
    QString thumbnail; // images only: a small PNG as a data: URL
};

// One message from the user.
struct UserMessage {
    // Plain text converts on its own, so `send(u"hi"_s)` works.
    UserMessage(QString t = {}, QList<Attachment> a = {}) : text(std::move(t)), attachments(std::move(a)) {} // NOLINT
    QString text;
    QList<Attachment> attachments;
};

namespace attachments {

constexpr int kMaxImageEdge = 1568;
constexpr qint64 kMaxImageBytes = 5 * 1024 * 1024;        // after scaling; the API's own limit
constexpr qint64 kMaxImageSourceBytes = 40 * 1024 * 1024; // before scaling
constexpr qint64 kMaxPdfBytes = 20 * 1024 * 1024;
constexpr qint64 kMaxTextBytes = 256 * 1024;
constexpr int kMaxCount = 20;
constexpr int kThumbnailEdge = 160;

// Load a file. On failure returns nullopt and sets `error` to a sentence for the user.
std::optional<Attachment> fromFile(const QString &path, QString *error);
// A picture (pasted from the clipboard). `name` is shown on the chip.
std::optional<Attachment> fromImage(const QImage &image, const QString &name, QString *error);

// The text block a text attachment is sent as.
QString wrapText(const Attachment &a);
// Undo wrapText: true if `block` is one, with the name filled in.
bool unwrapText(const QString &block, QString *name);

// For QML: {name, kind: "image"|"pdf"|"text", size: "12 KB", thumbnail}.
QVariantMap toVariant(const Attachment &a);
// The same for an attachment seen in a past chat. `imageData` (images only) makes a thumbnail.
QVariantMap pastView(const QString &kind, const QString &name, const QByteArray &imageData = {});
// "980 B", "12 KB", "3.4 MB".
QString formatBytes(qint64 bytes);

} // namespace attachments
} // namespace canalis
