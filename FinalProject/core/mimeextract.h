// ============================================================================
// mimeextract.h：整理拖放／剪貼簿資料（QMimeData）
// ----------------------------------------------------------------------------
// 不同程式拖出或複製的資料格式都不一樣：瀏覽器給 HTML + 純文字 + 網址，
// 檔案總管給檔案清單，截圖工具給圖片，PDF 閱讀器通常只給純文字。
// Qt 用 QMimeData 包裝這些資料，每種格式以一個 MIME 類型表示。
// 本檔負責兩個方向：
//   extractContent()：QMimeData → ExtractedContent（統一成「文字／HTML／圖片／檔案」）
//   createMimeData()：口袋片段 → QMimeData（放回剪貼簿或拖出去）
// 所屬層級：核心層（可單元測試）
// ============================================================================
#ifndef MIMEEXTRACT_H
#define MIMEEXTRACT_H

#include <QImage>
#include <QMetaType>
#include <QString>
#include <QStringList>

class QMimeData;

// 從拖放或剪貼簿資料中整理出的有用內容。
// 不論來源是瀏覽器、檔案總管、Office 或 PDF 閱讀器，都整理成同一個結構。
struct ExtractedContent
{
    QString kind;  // 內容種類："files"、"image"、"html"、"text"；什麼都沒有時為空字串
    QString text;  // 純文字內容
    QString html;  // HTML 內容（保留粗體、連結等格式）
    QImage image;  // 圖片（截圖、從網頁拖出的圖片）
    QStringList files;  // 本機檔案的完整路徑清單
    QString sourceUrl;  // 來源網址
    QString urlMethod;  // 網址來源："cf_html"（HTML Format 的 SourceURL）或 "link"（拖曳的是連結本身）
    QStringList formats;  // 提供了哪些 MIME 格式（除錯與診斷用）
    QString pocketItemId;  // 資料是從 EdgeFlow 口袋拖出或複製出去的話，這裡是片段 ID

    bool isEmpty() const { return kind.isEmpty(); }  // 沒有可用內容
};
// 讓 ExtractedContent 可以放進 QVariant、透過訊號傳遞
Q_DECLARE_METATYPE(ExtractedContent)

// 從拖放或剪貼簿資料取出內容；能找到的話一併取出來源網址
ExtractedContent extractContent(const QMimeData &mime);

// Qt 在 Windows 上用這種 MIME 類型讀取「原始」剪貼簿格式，
// 例如 windowsMimeType("HTML Format") 可以讀到含 SourceURL 標頭的完整 HTML Format。
QString windowsMimeType(const QString &formatName);

// 依副檔名判斷是否為常見的圖片檔（png、jpg、gif、bmp、webp）。
// 接收端收到圖片檔時，會放成「圖片」到剪貼簿，讓對方可以直接 Ctrl+V 貼出圖。
bool isImageFile(const QString &path);

// 前置宣告：完整定義在 pocketstore.h，這裡只需要知道它存在
struct PocketItem;

// 產生資料的用途：Clipboard = 放回剪貼簿；Drag = 從口袋拖出去
enum class MimePurpose { Clipboard, Drag };

// 把口袋片段轉成 QMimeData，用來放回剪貼簿或拖曳出去：
//   Clipboard：圖片只放「圖片」格式，讓 Word、PowerPoint、LINE 按 Ctrl+V 貼上的是圖
//   Drag：圖片另外附上圖片檔路徑，讓檔案總管也能接收
//   文字保留 HTML 格式；檔案轉成檔案清單。
// 回傳的物件由呼叫端負責釋放（交給剪貼簿或 QDrag 後由它們接手）。
QMimeData *createMimeData(const PocketItem &item, MimePurpose purpose);

#endif // MIMEEXTRACT_H
