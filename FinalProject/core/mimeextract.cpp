#include "mimeextract.h"

#include "cfhtml.h"
#include "pocketstore.h"

#include <QFileInfo>
#include <QMimeData>
#include <QTextDocumentFragment>
#include <QUrl>

namespace {

QString utf16String(const QByteArray &data)
{
    if (data.size() < 2)
        return {};
    QString value = QString::fromUtf16(reinterpret_cast<const char16_t *>(data.constData()), data.size() / 2);
    const qsizetype nul = value.indexOf(QChar(u'\0'));
    if (nul >= 0)
        value.truncate(nul);
    return value.trimmed();
}

// Private format added to data that leaves the pocket; other programs ignore it.
const QString kPocketItemMime = QStringLiteral("application/x-edgeflow-pocket-item");

} // namespace

QString windowsMimeType(const QString &formatName)
{
    return QStringLiteral("application/x-qt-windows-mime;value=\"%1\"").arg(formatName);
}

QMimeData *createMimeData(const PocketItem &item, MimePurpose purpose)
{
    auto *mime = new QMimeData;
    if (item.kind == QLatin1String("image")) {
        mime->setImageData(QImage(item.imagePath));
        if (purpose == MimePurpose::Drag)
            mime->setUrls({QUrl::fromLocalFile(item.imagePath)});
    } else if (item.kind == QLatin1String("files")) {
        QList<QUrl> urls;
        for (const QString &file : item.files)
            urls.append(QUrl::fromLocalFile(file));
        mime->setUrls(urls);
    } else {
        mime->setText(item.text);
        if (!item.html.isEmpty())
            mime->setHtml(item.html);
    }
    mime->setData(kPocketItemMime, item.id.toUtf8());
    return mime;
}

bool isImageFile(const QString &path)
{
    static const QStringList extensions{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                        QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("webp")};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

ExtractedContent extractContent(const QMimeData &mime)
{
    ExtractedContent content;
    content.formats = mime.formats();
    content.pocketItemId = QString::fromUtf8(mime.data(kPocketItemMime));

    // Page URL: browsers put "SourceURL:" into the raw HTML Format header.
    const CfHtml cfHtml = parseCfHtml(mime.data(windowsMimeType(QStringLiteral("HTML Format"))));
    if (!cfHtml.sourceUrl.isEmpty()) {
        content.sourceUrl = cfHtml.sourceUrl;
        content.urlMethod = QStringLiteral("cf_html");
    } else {
        const QString link = utf16String(mime.data(windowsMimeType(QStringLiteral("UniformResourceLocatorW"))));
        if (!link.isEmpty()) {
            content.sourceUrl = link;
            content.urlMethod = QStringLiteral("link");
        }
    }

    if (mime.hasUrls()) {
        const QList<QUrl> urls = mime.urls();
        QStringList localFiles;
        for (const QUrl &url : urls) {
            if (url.isLocalFile())
                localFiles.append(url.toLocalFile());
        }
        if (!localFiles.isEmpty() && localFiles.size() == urls.size()) {
            content.kind = QStringLiteral("files");
            content.files = localFiles;
        }
    }

    if (content.kind.isEmpty() && mime.hasImage()) {
        content.image = qvariant_cast<QImage>(mime.imageData());
        if (!content.image.isNull())
            content.kind = QStringLiteral("image");
    }

    if (mime.hasHtml())
        content.html = mime.html();
    if (mime.hasText())
        content.text = mime.text();
    if (content.text.isEmpty() && !content.html.isEmpty())
        content.text = QTextDocumentFragment::fromHtml(content.html).toPlainText();

    if (content.kind.isEmpty()) {
        if (!content.html.isEmpty())
            content.kind = QStringLiteral("html");
        else if (!content.text.isEmpty())
            content.kind = QStringLiteral("text");
    }
    return content;
}
