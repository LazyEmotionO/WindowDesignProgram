#include "filestore.h"

#include "mimeextract.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QStringDecoder>

namespace {

QString uniquePath(const QDir &dir, const QString &fileName)
{
    const QFileInfo info(fileName);
    QString candidate = dir.filePath(fileName);
    for (int n = 2; QFileInfo::exists(candidate); ++n) {
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        candidate = dir.filePath(QStringLiteral("%1 (%2)%3").arg(info.completeBaseName()).arg(n).arg(suffix));
    }
    return candidate;
}

QString decodeText(const QByteArray &bytes)
{
    if (const auto encoding = QStringConverter::encodingForData(bytes)) { // a BOM says what it is
        QStringDecoder decoder(*encoding);
        return decoder.decode(bytes);
    }
    // Stateful decoding: a character cut off at the end of a truncated read is not an error.
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8.decode(bytes);
    if (!utf8.hasError())
        return text;
    QStringDecoder local(QStringDecoder::System);
    return local.decode(bytes);
}

bool looksLikeText(const QByteArray &head, const QMimeType &mime)
{
    if (QStringConverter::encodingForData(head))
        return true; // UTF-16/32 text contains zero bytes, but its BOM gives it away
    if (head.contains('\0'))
        return false;
    if (mime.inherits(QStringLiteral("text/plain")))
        return true;
    QStringDecoder utf8(QStringDecoder::Utf8);
    utf8.decode(head);
    return !utf8.hasError(); // an unknown type that is valid UTF-8 reads fine as text
}

} // namespace

CopyResult copyFilesInto(const QStringList &sources, const QString &targetDir, qint64 maxTotalBytes)
{
    CopyResult result;
    const QDir dir(targetDir);
    qint64 total = 0;
    for (const QString &source : sources) {
        const QFileInfo info(source);
        const QString name = QDir::toNativeSeparators(source);
        if (!info.exists()) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("找不到 %1").arg(name));
            continue;
        }
        if (!info.isFile()) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("資料夾不複製，保留原位置：%1").arg(name));
            continue;
        }
        if (total + info.size() > maxTotalBytes) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("檔案太大（%1），保留原位置：%2").arg(formatFileSize(info.size()), name));
            continue;
        }
        if (!dir.mkpath(QStringLiteral("."))) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("無法建立資料夾 %1").arg(QDir::toNativeSeparators(targetDir)));
            continue;
        }
        const QString destination = uniquePath(dir, info.fileName());
        if (!QFile::copy(source, destination)) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("無法複製 %1").arg(name));
            continue;
        }
        total += info.size();
        result.stored.append(destination);
    }
    return result;
}

FilePreview previewFile(const QString &path, qint64 maxTextBytes)
{
    FilePreview preview;
    const QFileInfo info(path);
    preview.exists = info.isFile();
    if (!preview.exists)
        return preview;
    preview.size = info.size();
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(info);
    preview.typeName = mime.comment();
    preview.isImage = isImageFile(path);
    if (preview.isImage)
        return preview;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return preview;
    const QByteArray head = file.read(qMin<qint64>(maxTextBytes, 8 * 1024));
    preview.isText = looksLikeText(head, mime);
    if (!preview.isText)
        return preview;
    const QByteArray bytes = head + file.read(qMax<qint64>(0, maxTextBytes - head.size()));
    preview.truncated = preview.size > bytes.size();
    preview.text = decodeText(bytes);
    return preview;
}

bool isRunnableFile(const QString &path)
{
    static const QStringList runnable{QStringLiteral("exe"), QStringLiteral("com"), QStringLiteral("bat"),
                                      QStringLiteral("cmd"), QStringLiteral("ps1"), QStringLiteral("vbs"),
                                      QStringLiteral("js"),  QStringLiteral("msi"), QStringLiteral("scr"),
                                      QStringLiteral("lnk"), QStringLiteral("jar"), QStringLiteral("hta")};
    return runnable.contains(QFileInfo(path).suffix().toLower());
}

QString formatFileSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}
