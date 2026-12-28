// ============================================================================
// filestore.h：把檔案完整保存進口袋，並讀取預覽用的內容
// ----------------------------------------------------------------------------
// 拖進口袋的檔案會複製一份到口袋自己的資料夾（files/<片段ID>/），
// 原始檔案之後被移動或刪除也不影響。預覽時用 previewFile() 判斷
// 這是圖片、文字還是其他檔案，文字檔會讀出內容直接顯示。
// 所屬層級：核心層（可單元測試）
// ============================================================================
#ifndef FILESTORE_H
#define FILESTORE_H

#include <QString>
#include <QStringList>

// （本檔的函式都是獨立的工具函式，不需要建立物件）

// copyFilesInto() 的結果
struct CopyResult
{
    QStringList stored;  // 每個來源各一筆：成功時是口袋裡的複本路徑，沒複製時是原始路徑
    QStringList skipped;  // 沒有複製的原因（例如資料夾、檔案太大），可直接顯示給使用者
};

// 把一般檔案複製到 targetDir（資料夾不存在時會自動建立）。
// 資料夾、找不到的檔案、會讓總大小超過 maxTotalBytes 的檔案，保留原位置（只記錄路徑）。
// 同名檔案會自動改名成「名稱 (2).副檔名」。
CopyResult copyFilesInto(const QStringList &sources, const QString &targetDir, qint64 maxTotalBytes);

// previewFile() 的結果：預覽區需要的資訊
struct FilePreview
{
    bool exists = false;  // 檔案是否存在（而且是一般檔案）
    qint64 size = 0;  // 檔案大小（位元組）
    QString typeName;  // 可讀的檔案類型說明，例如「PDF document」
    bool isImage = false;  // 是否為圖片檔
    bool isText = false;  // 是否可以當成文字顯示
    QString text;  // isText 時解碼後的文字，最多讀 maxTextBytes 位元組
    bool truncated = false;  // 檔案比 maxTextBytes 大，只讀了開頭一部分
};

// 讀取預覽需要的資訊。文字依序嘗試：UTF-16 / UTF-8（有 BOM 時依 BOM）、
// UTF-8、Windows 系統編碼（繁體中文 Windows 是 Big5），所以舊的 Big5 文字檔也能正常顯示。
FilePreview previewFile(const QString &path, qint64 maxTextBytes = 256 * 1024);

// 是否為程式或腳本（exe、bat、ps1 等）；預覽區不提供一鍵開啟這類檔案，避免誤執行
bool isRunnableFile(const QString &path);

// 把位元組數轉成好讀的字串，例如 "1.5 MB"
QString formatFileSize(qint64 bytes);

#endif // FILESTORE_H
