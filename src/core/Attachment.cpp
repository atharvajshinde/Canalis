#include "Attachment.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QStringDecoder>

namespace canalis::attachments {

namespace {

QString thumbnailOf(const QImage &image)
{
    if (image.isNull())
        return {};
    const QImage small = image.width() > kThumbnailEdge || image.height() > kThumbnailEdge
        ? image.scaled(kThumbnailEdge, kThumbnailEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : image;
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    small.save(&buffer, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

// Formats the API takes as they are.
QString sendableImageType(const QByteArray &format)
{
    if (format == "png")
        return QStringLiteral("image/png");
    if (format == "jpeg" || format == "jpg")
        return QStringLiteral("image/jpeg");
    if (format == "gif")
        return QStringLiteral("image/gif");
    if (format == "webp")
        return QStringLiteral("image/webp");
    return {};
}

// Scale and encode: PNG when the picture has transparency, else JPEG.
bool encodeImage(const QImage &source, Attachment *out, QString *error)
{
    QImage image = source;
    if (image.width() > kMaxImageEdge || image.height() > kMaxImageEdge)
        image = image.scaled(kMaxImageEdge, kMaxImageEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const bool alpha = image.hasAlphaChannel();
    QByteArray bytes;
    for (int quality : {90, 80, 65}) {
        bytes.clear();
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (alpha)
            image.save(&buffer, "PNG");
        else
            image.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPEG", quality);
        if (bytes.size() <= kMaxImageBytes || alpha)
            break;
    }
    if (bytes.isEmpty() || bytes.size() > kMaxImageBytes) {
        *error = QStringLiteral("The picture is too large to send, even scaled down.");
        return false;
    }
    out->data = bytes;
    out->mediaType = alpha ? QStringLiteral("image/png") : QStringLiteral("image/jpeg");
    out->thumbnail = thumbnailOf(image);
    return true;
}

bool looksLikeText(const QByteArray &data, QString *text)
{
    if (data.left(8192).contains('\0'))
        return false;
    QStringDecoder decoder(QStringDecoder::Utf8);
    QString decoded = decoder.decode(data);
    if (decoder.hasError())
        return false;
    if (decoded.startsWith(QChar(0xFEFF)))
        decoded.remove(0, 1);
    *text = decoded;
    return true;
}

QString escapeAttr(QString s)
{
    s.replace(u'&', QLatin1String("&amp;"));
    s.replace(u'"', QLatin1String("&quot;"));
    s.replace(u'<', QLatin1String("&lt;"));
    return s;
}

QString unescapeAttr(QString s)
{
    s.replace(QLatin1String("&lt;"), QLatin1String("<"));
    s.replace(QLatin1String("&quot;"), QLatin1String("\""));
    s.replace(QLatin1String("&amp;"), QLatin1String("&"));
    return s;
}

QString kindName(Attachment::Kind kind)
{
    switch (kind) {
    case Attachment::Kind::Image:
        return QStringLiteral("image");
    case Attachment::Kind::Pdf:
        return QStringLiteral("pdf");
    case Attachment::Kind::Text:
        break;
    }
    return QStringLiteral("text");
}

} // namespace

QString formatBytes(qint64 bytes)
{
    if (bytes < 1024)
        return QString::number(bytes) + QStringLiteral(" B");
    if (bytes < 1024 * 1024)
        return QString::number((bytes + 512) / 1024) + QStringLiteral(" KB");
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1) + QStringLiteral(" MB");
}

std::optional<Attachment> fromFile(const QString &path, QString *error)
{
    const QFileInfo info(path);
    if (!info.isFile()) {
        *error = QStringLiteral("%1 is not a file.").arg(info.fileName().isEmpty() ? path : info.fileName());
        return std::nullopt;
    }
    Attachment a;
    a.name = info.fileName();
    a.path = info.absoluteFilePath();
    a.sourceBytes = info.size();

    const QMimeType mime = QMimeDatabase().mimeTypeForFile(info);

    if (mime.name().startsWith(QLatin1String("image/")) && mime.name() != QLatin1String("image/svg+xml")) {
        if (a.sourceBytes > kMaxImageSourceBytes) {
            *error = QStringLiteral("%1 is too large (%2; the limit is %3).")
                         .arg(a.name, formatBytes(a.sourceBytes), formatBytes(kMaxImageSourceBytes));
            return std::nullopt;
        }
        QImageReader reader(path);
        reader.setAutoTransform(true);
        const QByteArray format = reader.format();
        const QSize size = reader.size();
        const QImage image = reader.read();
        if (image.isNull()) {
            *error = QStringLiteral("%1 could not be read as a picture.").arg(a.name);
            return std::nullopt;
        }
        a.kind = Attachment::Kind::Image;
        // Already fine as it is: send the original bytes, no quality lost.
        const QString type = sendableImageType(format);
        if (!type.isEmpty() && a.sourceBytes <= kMaxImageBytes && size.isValid()
            && size.width() <= kMaxImageEdge && size.height() <= kMaxImageEdge) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                a.data = file.readAll();
                a.mediaType = type;
                a.thumbnail = thumbnailOf(image);
                return a;
            }
        }
        if (!encodeImage(image, &a, error))
            return std::nullopt;
        return a;
    }

    if (mime.name() == QLatin1String("application/pdf")) {
        if (a.sourceBytes > kMaxPdfBytes) {
            *error = QStringLiteral("%1 is too large (%2; the limit for PDFs is %3).")
                         .arg(a.name, formatBytes(a.sourceBytes), formatBytes(kMaxPdfBytes));
            return std::nullopt;
        }
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("%1 could not be opened: %2").arg(a.name, file.errorString());
            return std::nullopt;
        }
        a.kind = Attachment::Kind::Pdf;
        a.mediaType = QStringLiteral("application/pdf");
        a.data = file.readAll();
        return a;
    }

    // Everything else must be text.
    if (a.sourceBytes > kMaxTextBytes) {
        const bool text = mime.inherits(QStringLiteral("text/plain"));
        *error = text ? QStringLiteral("%1 is too large to attach as text (%2; the limit is %3). Mention its path "
                                       "instead and the agent can read it.")
                            .arg(a.name, formatBytes(a.sourceBytes), formatBytes(kMaxTextBytes))
                      : QStringLiteral("%1 can't be attached: it is not a picture, PDF or text file.").arg(a.name);
        return std::nullopt;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1 could not be opened: %2").arg(a.name, file.errorString());
        return std::nullopt;
    }
    QString text;
    if (!looksLikeText(file.readAll(), &text)) {
        *error = QStringLiteral("%1 can't be attached: it is not a picture, PDF or text file.").arg(a.name);
        return std::nullopt;
    }
    a.kind = Attachment::Kind::Text;
    a.mediaType = QStringLiteral("text/plain");
    a.data = text.toUtf8();
    return a;
}

std::optional<Attachment> fromImage(const QImage &image, const QString &name, QString *error)
{
    if (image.isNull()) {
        *error = QStringLiteral("There is no picture to attach.");
        return std::nullopt;
    }
    Attachment a;
    a.kind = Attachment::Kind::Image;
    a.name = name;
    if (!encodeImage(image, &a, error))
        return std::nullopt;
    a.sourceBytes = a.data.size();
    return a;
}

QString wrapText(const Attachment &a)
{
    QString body = QString::fromUtf8(a.data);
    if (!body.endsWith(u'\n'))
        body += u'\n';
    return QStringLiteral("<attached_file name=\"%1\" path=\"%2\">\n").arg(escapeAttr(a.name), escapeAttr(a.path))
           + body + QStringLiteral("</attached_file>");
}

bool unwrapText(const QString &block, QString *name)
{
    static const QRegularExpression head(QStringLiteral("^<attached_file name=\"([^\"]*)\"[^>]*>\\n"));
    const QRegularExpressionMatch m = head.match(block);
    if (!m.hasMatch() || !block.endsWith(QLatin1String("</attached_file>")))
        return false;
    *name = unescapeAttr(m.captured(1));
    return true;
}

QVariantMap toVariant(const Attachment &a)
{
    return {{QStringLiteral("name"), a.name},
            {QStringLiteral("kind"), kindName(a.kind)},
            {QStringLiteral("size"), formatBytes(a.kind == Attachment::Kind::Image ? a.data.size() : a.sourceBytes)},
            {QStringLiteral("thumbnail"), a.thumbnail}};
}

QVariantMap pastView(const QString &kind, const QString &name, const QByteArray &imageData)
{
    QString thumbnail;
    if (!imageData.isEmpty())
        thumbnail = thumbnailOf(QImage::fromData(imageData));
    return {{QStringLiteral("name"), name},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("size"), QString()},
            {QStringLiteral("thumbnail"), thumbnail}};
}

} // namespace canalis::attachments
