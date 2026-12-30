// ============================================================================
// filestore.cpp：檔案複本與預覽的實作
// ============================================================================
#include "filestore.h"

#include "mimeextract.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QStringDecoder>

// 匿名命名空間：只在本檔使用的輔助函式
namespace {

// 在 dir 裡找一個不會撞名的路徑：已經有 a.txt 就改用 a (2).txt、a (3).txt……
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

// 把位元組解碼成文字，自動判斷編碼
QString decodeText(const QByteArray &bytes)
{
    if (const auto encoding = QStringConverter::encodingForData(bytes)) {  // 有 BOM（位元組順序標記）就直接依它判斷編碼（UTF-8 / UTF-16 / UTF-32）
        QStringDecoder decoder(*encoding);
        return decoder.decode(bytes);
    }
    // 沒有 BOM：先試 UTF-8。解碼器是「有狀態」的，只讀了一部分時，
    // 最後被切斷的半個字不會被當成錯誤。
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8.decode(bytes);
    if (!utf8.hasError())
        return text;
    // 不是合法的 UTF-8 → 改用 Windows 系統編碼（繁體中文系統為 Big5）
    QStringDecoder local(QStringDecoder::System);
    return local.decode(bytes);
}

// 用檔案開頭的位元組判斷是不是文字檔
bool looksLikeText(const QByteArray &head, const QMimeType &mime)
{
    // PDF 開頭常常是看得懂的英文字，但後面都是壓縮資料，當成文字顯示會變成亂碼
    if (head.startsWith("%PDF-"))
        return false;
    if (QStringConverter::encodingForData(head))
        return true;  // UTF-16/32 文字本來就含有 0 位元組，但有 BOM 可以認出來
    // 含有 0 位元組的幾乎都是二進位檔（圖片、壓縮檔、執行檔）
    if (head.contains('\0'))
        return false;
    // 副檔名對應的類型屬於文字（.txt、.csv、.cpp、.json……）
    if (mime.inherits(QStringLiteral("text/plain")))
        return true;
    QStringDecoder utf8(QStringDecoder::Utf8);
    utf8.decode(head);
    return !utf8.hasError();  // 類型不明但內容是合法的 UTF-8，也當成文字顯示
}

} // namespace

// 把檔案複製進口袋（說明見 filestore.h）
CopyResult copyFilesInto(const QStringList &sources, const QString &targetDir, qint64 maxTotalBytes)
{
    CopyResult result;
    const QDir dir(targetDir);
    qint64 total = 0;  // 目前已複製的總大小
    for (const QString &source : sources) {
        const QFileInfo info(source);
        const QString name = QDir::toNativeSeparators(source);
        // 找不到的檔案：保留原路徑並記下原因
        if (!info.exists()) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("找不到 %1").arg(name));
            continue;
        }
        // 資料夾不複製（可能非常大），保留原位置
        if (!info.isFile()) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("資料夾不複製，保留原位置：%1").arg(name));
            continue;
        }
        // 超過大小上限：保留原位置
        if (total + info.size() > maxTotalBytes) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("檔案太大（%1），保留原位置：%2").arg(formatFileSize(info.size()), name));
            continue;
        }
        // 需要時才建立目的資料夾
        if (!dir.mkpath(QStringLiteral("."))) {
            result.stored.append(source);
            result.skipped.append(QStringLiteral("無法建立資料夾 %1").arg(QDir::toNativeSeparators(targetDir)));
            continue;
        }
        // 複製到不會撞名的路徑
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

// 讀取預覽資訊（說明見 filestore.h）
FilePreview previewFile(const QString &path, qint64 maxTextBytes)
{
    FilePreview preview;
    const QFileInfo info(path);
    preview.exists = info.isFile();
    if (!preview.exists)
        return preview;
    preview.size = info.size();
    // QMimeDatabase 依副檔名與內容判斷檔案類型，comment() 是可讀的說明文字
    const QMimeType mime = QMimeDatabase().mimeTypeForFile(info);
    preview.typeName = mime.comment();
    preview.isImage = isImageFile(path);
    // 圖片不需要讀內容，預覽時直接用 <img> 顯示
    if (preview.isImage)
        return preview;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return preview;
    // 先讀開頭 8 KB 判斷是不是文字，是的話才讀完其餘部分
    const QByteArray head = file.read(qMin<qint64>(maxTextBytes, 8 * 1024));
    preview.isText = looksLikeText(head, mime);
    if (!preview.isText)
        return preview;
    // 讀到上限為止；檔案比上限大時標記為 truncated
    const QByteArray bytes = head + file.read(qMax<qint64>(0, maxTextBytes - head.size()));
    preview.truncated = preview.size > bytes.size();
    preview.text = decodeText(bytes);
    return preview;
}

// 可以直接執行的檔案類型（依副檔名，不分大小寫）
bool isRunnableFile(const QString &path)
{
    static const QStringList runnable{QStringLiteral("exe"), QStringLiteral("com"), QStringLiteral("bat"),
                                      QStringLiteral("cmd"), QStringLiteral("ps1"), QStringLiteral("vbs"),
                                      QStringLiteral("js"),  QStringLiteral("msi"), QStringLiteral("scr"),
                                      QStringLiteral("lnk"), QStringLiteral("jar"), QStringLiteral("hta")};
    return runnable.contains(QFileInfo(path).suffix().toLower());
}

// 1024 進位：B → KB → MB，保留一位小數
QString formatFileSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}
