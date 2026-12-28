// ============================================================================
// mimeextract.cpp：拖放／剪貼簿資料的解析與產生
// ----------------------------------------------------------------------------
// extractContent() 的判斷順序：檔案 → 圖片 → HTML → 純文字，
// 並同時尋找來源網址（先找 HTML Format 的 SourceURL，再找拖曳連結）。
// ============================================================================
#include "mimeextract.h"

#include "cfhtml.h"
#include "pocketstore.h"

#include <QFileInfo>
#include <QMimeData>
#include <QTextDocumentFragment>
#include <QUrl>

// 匿名命名空間：只在本檔使用的輔助函式與常數
namespace {

// 把 Windows 的 UTF-16 字串資料轉成 QString，並截掉 '\0' 之後的部分。
// 用來讀取 UniformResourceLocatorW（拖曳連結時附帶的網址）。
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

// 口袋片段被拖出或複製時附帶的私有格式，內容是片段 ID；其他程式不認得會直接忽略。
// 之後如果再把這份資料傳送出去，就能找回片段原本記錄的出處。
const QString kPocketItemMime = QStringLiteral("application/x-edgeflow-pocket-item");

} // namespace

// 組出 Qt 在 Windows 上表示原始剪貼簿格式的 MIME 類型字串
QString windowsMimeType(const QString &formatName)
{
    return QStringLiteral("application/x-qt-windows-mime;value=\"%1\"").arg(formatName);
}

// 口袋片段 → QMimeData（說明見 mimeextract.h）
QMimeData *createMimeData(const PocketItem &item, MimePurpose purpose)
{
    auto *mime = new QMimeData;
    // 圖片：放入圖片資料；拖曳時再加上檔案路徑
    if (item.kind == QLatin1String("image")) {
        mime->setImageData(QImage(item.imagePath));
        if (purpose == MimePurpose::Drag)
            mime->setUrls({QUrl::fromLocalFile(item.imagePath)});
    } else if (item.kind == QLatin1String("files")) {
        // 檔案：轉成 file:/// 網址清單，檔案總管、Word 都看得懂
        QList<QUrl> urls;
        for (const QString &file : item.files)
            urls.append(QUrl::fromLocalFile(file));
        mime->setUrls(urls);
    } else {
        // 文字：放純文字；有 HTML 的話也放，讓 Word 貼上時保留格式
        mime->setText(item.text);
        if (!item.html.isEmpty())
            mime->setHtml(item.html);
    }
    // 附上片段 ID，之後傳送時可以找回原始出處
    mime->setData(kPocketItemMime, item.id.toUtf8());
    return mime;
}

// 依副檔名判斷是否為圖片檔（不分大小寫）
bool isImageFile(const QString &path)
{
    static const QStringList extensions{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                        QStringLiteral("gif"), QStringLiteral("bmp"), QStringLiteral("webp")};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}

// QMimeData → ExtractedContent（說明見 mimeextract.h）
ExtractedContent extractContent(const QMimeData &mime)
{
    ExtractedContent content;
    // 記下所有格式（診斷用），並讀取是否為口袋拖出的資料
    content.formats = mime.formats();
    content.pocketItemId = QString::fromUtf8(mime.data(kPocketItemMime));

    // 1. 找來源網址：瀏覽器會把 "SourceURL:" 放在原始 HTML Format 的標頭裡
    const CfHtml cfHtml = parseCfHtml(mime.data(windowsMimeType(QStringLiteral("HTML Format"))));
    if (!cfHtml.sourceUrl.isEmpty()) {
        content.sourceUrl = cfHtml.sourceUrl;
        content.urlMethod = QStringLiteral("cf_html");
    } else {
        // 沒有 SourceURL 時，檢查是不是拖曳了一個連結（UniformResourceLocatorW）
        const QString link = utf16String(mime.data(windowsMimeType(QStringLiteral("UniformResourceLocatorW"))));
        if (!link.isEmpty()) {
            content.sourceUrl = link;
            content.urlMethod = QStringLiteral("link");
        }
    }

    // 2. 檔案：全部都是本機檔案時，視為「檔案」
    //    （網頁圖片也可能帶有 http 網址，那種不算檔案）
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

    // 3. 圖片：不是檔案、但有圖片資料（截圖、網頁圖片）
    if (content.kind.isEmpty() && mime.hasImage()) {
        content.image = qvariant_cast<QImage>(mime.imageData());
        if (!content.image.isNull())
            content.kind = QStringLiteral("image");
    }

    // 4. 文字與 HTML：都讀出來；只有 HTML 沒有純文字時，從 HTML 轉出純文字
    if (mime.hasHtml())
        content.html = mime.html();
    if (mime.hasText())
        content.text = mime.text();
    if (content.text.isEmpty() && !content.html.isEmpty())
        content.text = QTextDocumentFragment::fromHtml(content.html).toPlainText();

    // 前面都不是時，依有沒有 HTML 決定種類是 "html" 還是 "text"
    if (content.kind.isEmpty()) {
        if (!content.html.isEmpty())
            content.kind = QStringLiteral("html");
        else if (!content.text.isEmpty())
            content.kind = QStringLiteral("text");
    }
    return content;
}
