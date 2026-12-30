// ============================================================================
// pocketstore.h：口袋的資料模型
// ----------------------------------------------------------------------------
// SourceInfo：片段的出處（視窗標題、程式名稱、網址）
// PocketItem：口袋裡的一個片段（文字、HTML、圖片或檔案，加上出處與時間）
// PocketStore：整個口袋，負責新增、刪除、存檔、讀檔與匯出 Markdown。
//              內容一有變動就發出 changed() 訊號，讓介面重新整理並自動存檔。
// 所屬層級：核心層（不依賴介面，可單元測試）
// ============================================================================
#ifndef POCKETSTORE_H
#define POCKETSTORE_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QStringList>

#include <functional>

// 片段的出處：擷取當下是從哪個視窗、哪個程式、哪個網址來的
struct SourceInfo
{
    QString windowTitle;  // 前景視窗的標題，例如「反向傳播 - 維基百科 - Google Chrome」
    QString processName;  // 程式名稱，例如 chrome.exe
    QString url;  // 來源網址；找不到時為空字串
    QString urlMethod;  // 網址的取得方式："cf_html"、"uia"、"link"，找不到網址時為空字串
};

// 口袋裡的一個片段
struct PocketItem
{
    QString id;  // 唯一 ID（UUID），也用來命名圖片檔與檔案複本資料夾
    QDateTime capturedAt;  // 擷取時間
    QString kind;  // 種類："text"、"html"、"image"、"files"
    QString text;  // 純文字內容
    QString html;  // HTML 內容（保留格式）
    QString imagePath;  // 圖片檔路徑（kind 為 "image" 時）
    QStringList files;  // 口袋保存的檔案複本（檔案太大或是資料夾時，記錄的是原始路徑）
    QStringList originalFiles;  // 擷取當下檔案原本所在的位置
    SourceInfo source;  // 出處
    int importance = 0;  // 重要程度：1 = 重要、0 = 普通（預設）、-1 = 不急
    QString receivedFrom;  // 從區網收到時，傳送端的裝置名稱；自己收集的片段為空字串

    QJsonObject toJson() const;  // 轉成 JSON（存檔用）
    static PocketItem fromJson(const QJsonObject &object);  // 從 JSON 還原（讀檔用）

    QString groupKey() const;  // 分組鍵：鍵相同的片段來自同一個網頁或同一個視窗
    QString groupTitle() const;  // 群組標題（清單上顯示的出處名稱）
    QString summary(int maxChars = 60) const;  // 清單上顯示的一行摘要
};

// 整個口袋：依擷取順序排列的片段清單。
// 繼承 QObject 是為了能發出 changed() 訊號（Qt 的訊號與槽機制）。
class PocketStore : public QObject
{
    Q_OBJECT

public:
    explicit PocketStore(QObject *parent = nullptr);

    const QList<PocketItem> &items() const { return m_items; }  // 所有片段（唯讀）
    const PocketItem *find(const QString &id) const;  // 依 ID 找片段；找不到回傳 nullptr

    void add(const PocketItem &item);  // 新增一個片段
    bool remove(const QString &id);  // 刪除一個片段；成功回傳 true
    int removeItems(const QStringList &ids);  // 一次刪除多個片段，回傳實際刪除的數量；只發出一次 changed()
    void clear();  // 清空口袋
    bool updateSource(const QString &id, const SourceInfo &source);  // 更新某個片段的出處（例如 UI Automation 晚一點才讀到網址）

    int setImportance(const QStringList &ids, int importance);  // 一次設定多個片段的重要程度，回傳實際改變的數量；只發出一次 changed()
    // 清單的顯示順序：先排群組（看組內最重要的片段），同一組內再把重要的排前面；
    // 重要程度相同時維持原本的擷取順序。只影響顯示，不會改變 items() 的順序
    QList<const PocketItem *> displayOrder() const;

    bool save(const QString &path, QString *error = nullptr) const;  // 存成 JSON 檔；失敗時 error 會寫入原因
    bool load(const QString &path, QString *error = nullptr);  // 從 JSON 檔讀回口袋

    // 依出處分組，產生 Markdown 文字。
    // imageLink / fileLink 決定圖片與檔案的連結位置；沒有提供時使用檔案本身的 file:/// 網址。
    QString toMarkdown(const std::function<QString(const PocketItem &)> &imageLink = {},
                       const std::function<QString(const PocketItem &, const QString &file)> &fileLink = {}) const;
    // 匯出 Markdown 檔，並把圖片與檔案一起複製到 .md 旁邊的「<名稱>_images/」與「<名稱>_files/」
    bool exportMarkdown(const QString &path, QString *error = nullptr) const;

signals:
    void changed();  // 口袋內容有任何變動時發出

private:
    QList<PocketItem> m_items;  // 片段清單（依擷取順序）
};

#endif // POCKETSTORE_H
