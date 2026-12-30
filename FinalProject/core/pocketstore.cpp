// ============================================================================
// pocketstore.cpp：口袋資料模型的實作
// ----------------------------------------------------------------------------
// 分成兩部分：
//   PocketItem：單一片段的 JSON 轉換、分組鍵、清單摘要
//   PocketStore：片段清單的增刪改、存讀檔（JSON）與匯出 Markdown
// 口袋檔（pocket.json）格式：
//   { "format": "edgeflow-pocket", "version": 1, "items": [ 片段, 片段, ... ] }
// ============================================================================
#include "pocketstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>

// 匿名命名空間：只在本檔使用的輔助函式
namespace {

// 呼叫端有傳 error 指標時才寫入錯誤訊息（error 可以是 nullptr）
QString setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return message;
}

// 把多行文字轉成 Markdown 引用區塊：每行前面加上「  > 」
QString quoteLines(const QString &text)
{
    QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    for (QString &line : lines)
        line = QStringLiteral("  > ") + line.trimmed();
    return lines.join(QLatin1Char('\n'));
}

} // namespace

// ---------------------------------------------------------------- PocketItem（單一片段）

// 把片段轉成 JSON 物件；時間用 ISO 8601（含毫秒）格式保存
QJsonObject PocketItem::toJson() const
{
    return QJsonObject{
        {QStringLiteral("id"), id},
        {QStringLiteral("capturedAt"), capturedAt.toString(Qt::ISODateWithMs)},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("text"), text},
        {QStringLiteral("html"), html},
        {QStringLiteral("imagePath"), imagePath},
        {QStringLiteral("files"), QJsonArray::fromStringList(files)},
        {QStringLiteral("originalFiles"), QJsonArray::fromStringList(originalFiles)},
        {QStringLiteral("source"), QJsonObject{
             {QStringLiteral("windowTitle"), source.windowTitle},
             {QStringLiteral("processName"), source.processName},
             {QStringLiteral("url"), source.url},
             {QStringLiteral("urlMethod"), source.urlMethod},
         }},
        {QStringLiteral("importance"), importance},
        {QStringLiteral("receivedFrom"), receivedFrom},
    };
}

// 從 JSON 物件還原片段。缺少的欄位會得到空值，
// 所以舊版口袋檔（沒有 originalFiles、receivedFrom）也能正常讀取。
PocketItem PocketItem::fromJson(const QJsonObject &object)
{
    PocketItem item;
    item.id = object.value(QStringLiteral("id")).toString();
    item.capturedAt = QDateTime::fromString(object.value(QStringLiteral("capturedAt")).toString(), Qt::ISODateWithMs);
    item.kind = object.value(QStringLiteral("kind")).toString();
    item.text = object.value(QStringLiteral("text")).toString();
    item.html = object.value(QStringLiteral("html")).toString();
    item.imagePath = object.value(QStringLiteral("imagePath")).toString();
    for (const QJsonValue &file : object.value(QStringLiteral("files")).toArray())
        item.files.append(file.toString());
    for (const QJsonValue &file : object.value(QStringLiteral("originalFiles")).toArray())
        item.originalFiles.append(file.toString());
    const QJsonObject source = object.value(QStringLiteral("source")).toObject();
    item.source.windowTitle = source.value(QStringLiteral("windowTitle")).toString();
    item.source.processName = source.value(QStringLiteral("processName")).toString();
    item.source.url = source.value(QStringLiteral("url")).toString();
    item.source.urlMethod = source.value(QStringLiteral("urlMethod")).toString();
    // 舊版口袋檔沒有這個欄位 → 0（普通）；超出範圍的值也拉回 -1～1
    item.importance = qBound(-1, object.value(QStringLiteral("importance")).toInt(0), 1);
    item.receivedFrom = object.value(QStringLiteral("receivedFrom")).toString();
    return item;
}

// 分組鍵：有網址時依網址分組（去掉 # 後面的錨點，同一頁不同段落算同一組）；
// 沒有網址時依「程式名稱 + 視窗標題」分組
QString PocketItem::groupKey() const
{
    if (!source.url.isEmpty()) {
        QUrl url(source.url);
        url.setFragment(QString());
        return QStringLiteral("url:") + url.toString();
    }
    return QStringLiteral("app:") + source.processName + QLatin1Char('|') + source.windowTitle;
}

// 群組標題：優先顯示視窗標題，其次網址，最後是程式名稱
QString PocketItem::groupTitle() const
{
    if (!source.windowTitle.isEmpty())
        return source.windowTitle;
    if (!source.url.isEmpty())
        return source.url;
    return source.processName.isEmpty() ? QStringLiteral("未知來源") : source.processName;
}

// 清單上的一行摘要：圖片與檔案顯示檔名，文字則取前 maxChars 個字
QString PocketItem::summary(int maxChars) const
{
    if (kind == QLatin1String("image"))
        return QStringLiteral("[圖片] ") + QFileInfo(imagePath).fileName();
    if (kind == QLatin1String("files")) {
        QStringList names;
        for (const QString &file : files)
            names.append(QFileInfo(file).fileName());
        return QStringLiteral("[檔案] ") + names.join(QStringLiteral(", "));
    }
    // simplified() 會把換行與連續空白合併成一個空格，讓摘要保持一行
    const QString simplified = text.simplified();
    return simplified.size() > maxChars ? simplified.left(maxChars) + QStringLiteral("…") : simplified;
}

// ---------------------------------------------------------------- PocketStore（整個口袋）

PocketStore::PocketStore(QObject *parent)
    : QObject(parent)
{
}

// 依 ID 找片段，回傳指標；找不到回傳 nullptr。
// 注意：指標在口袋內容變動後可能失效，不要長期保存。
const PocketItem *PocketStore::find(const QString &id) const
{
    for (const PocketItem &item : m_items) {
        if (item.id == id)
            return &item;
    }
    return nullptr;
}

// 新增片段到清單最後，並通知介面
void PocketStore::add(const PocketItem &item)
{
    m_items.append(item);
    emit changed();
}

// 刪除單一片段
bool PocketStore::remove(const QString &id)
{
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == id) {
            m_items.removeAt(i);
            emit changed();
            return true;
        }
    }
    return false;
}

// 一次刪除多個片段：removeIf 一次掃過整個清單，最後只發出一次 changed()，
// 避免介面重新整理很多次
int PocketStore::removeItems(const QStringList &ids)
{
    const qsizetype removed = m_items.removeIf([&ids](const PocketItem &item) { return ids.contains(item.id); });
    if (removed > 0)
        emit changed();
    return int(removed);
}

// 清空口袋（本來就是空的就不發出通知）
void PocketStore::clear()
{
    if (m_items.isEmpty())
        return;
    m_items.clear();
    emit changed();
}

// 更新出處：UI Automation 在背景讀到網址後會呼叫這裡
bool PocketStore::updateSource(const QString &id, const SourceInfo &source)
{
    for (PocketItem &item : m_items) {
        if (item.id == id) {
            item.source = source;
            emit changed();
            return true;
        }
    }
    return false;
}

// 設定重要程度：全部改完才發出一次 changed()，避免介面重新整理很多次
int PocketStore::setImportance(const QStringList &ids, int importance)
{
    const int value = qBound(-1, importance, 1);
    int updated = 0;
    for (PocketItem &item : m_items) {
        if (item.importance != value && ids.contains(item.id)) {
            item.importance = value;
            ++updated;
        }
    }
    if (updated > 0)
        emit changed();
    return updated;
}

// 清單的顯示順序（說明見 pocketstore.h）
QList<const PocketItem *> PocketStore::displayOrder() const
{
    // 1. 每個群組記下：第幾個出現、組內最高的重要程度
    struct Group
    {
        qsizetype order = 0;
        int highest = -1;
    };
    QHash<QString, Group> groups;
    struct Entry
    {
        const PocketItem *item;
        QString key;
    };
    QList<Entry> entries;
    for (const PocketItem &item : m_items) {
        const QString key = item.groupKey();
        if (!groups.contains(key))
            groups.insert(key, Group{groups.size(), -1});
        Group &group = groups[key];
        group.highest = qMax(group.highest, item.importance);
        entries.append({&item, key});
    }
    // 2. 依序比較：群組的重要程度 → 群組出現的先後 → 片段的重要程度。
    //    stable_sort 會讓「比起來一樣」的片段維持原本的順序
    std::stable_sort(entries.begin(), entries.end(), [&groups](const Entry &a, const Entry &b) {
        const Group ga = groups.value(a.key);
        const Group gb = groups.value(b.key);
        if (ga.highest != gb.highest)
            return ga.highest > gb.highest;
        if (ga.order != gb.order)
            return ga.order < gb.order;
        return a.item->importance > b.item->importance;
    });
    QList<const PocketItem *> sorted;
    for (const Entry &entry : std::as_const(entries))
        sorted.append(entry.item);
    return sorted;
}

// 把口袋存成 JSON 檔
bool PocketStore::save(const QString &path, QString *error) const
{
    QJsonArray array;
    for (const PocketItem &item : m_items)
        array.append(item.toJson());
    const QJsonObject root{{QStringLiteral("format"), QStringLiteral("edgeflow-pocket")},
                           {QStringLiteral("version"), 1},
                           {QStringLiteral("items"), array}};

    // 資料夾不存在時先建立。
    // QSaveFile 會先寫到暫存檔，commit() 成功才取代原檔，
    // 所以寫到一半當機也不會把舊的口袋檔弄壞。
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("無法寫入 %1：%2").arg(path, file.errorString()));
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        setError(error, QStringLiteral("儲存 %1 失敗：%2").arg(path, file.errorString()));
        return false;
    }
    return true;
}

// 從 JSON 檔讀回口袋；格式不對時保留原本的內容並回報錯誤
bool PocketStore::load(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("無法開啟 %1：%2").arg(path, file.errorString()));
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    const QJsonObject root = doc.object();
    if (parseError.error != QJsonParseError::NoError
        || root.value(QStringLiteral("format")).toString() != QLatin1String("edgeflow-pocket")) {
        setError(error, QStringLiteral("%1 不是 EdgeFlow 口袋檔（%2）").arg(path, parseError.errorString()));
        return false;
    }
    // 先全部讀進暫存清單，成功後才取代目前的內容
    QList<PocketItem> items;
    for (const QJsonValue &value : root.value(QStringLiteral("items")).toArray())
        items.append(PocketItem::fromJson(value.toObject()));
    m_items = items;
    emit changed();
    return true;
}

QString PocketStore::toMarkdown(const std::function<QString(const PocketItem &)> &imageLink,
                                const std::function<QString(const PocketItem &, const QString &)> &fileLink) const
{
    // 依出處分組，群組的順序 = 該組第一個片段的擷取順序
    QStringList order;
    QHash<QString, QList<const PocketItem *>> groups;
    for (const PocketItem &item : m_items) {
        const QString key = item.groupKey();
        if (!groups.contains(key))
            order.append(key);
        groups[key].append(&item);
    }

    // Markdown 標題與匯出時間
    QString md;
    md += QStringLiteral("# EdgeFlow 口袋匯出\n\n");
    md += QStringLiteral("匯出時間：%1，共 %2 個片段\n")
              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")))
              .arg(m_items.size());

    // 每個群組：二級標題是出處，下面列出來源網址或來源程式
    for (const QString &key : order) {
        const QList<const PocketItem *> &items = groups.value(key);
        const PocketItem &first = *items.first();
        md += QStringLiteral("\n## %1\n\n").arg(first.groupTitle());
        if (!first.source.url.isEmpty())
            md += QStringLiteral("來源：<%1>\n\n").arg(QUrl(first.source.url).adjusted(QUrl::RemoveFragment).toString());
        else if (!first.source.processName.isEmpty())
            md += QStringLiteral("來源程式：%1\n\n").arg(first.source.processName);

        // 每個片段：時間 + 內容（圖片用 ![]()、檔案用連結、文字用引用區塊）
        for (const PocketItem *item : items) {
            md += QStringLiteral("- **%1**\n").arg(item->capturedAt.toString(QStringLiteral("HH:mm:ss")));
            if (item->kind == QLatin1String("image")) {
                const QString link = imageLink ? imageLink(*item) : QUrl::fromLocalFile(item->imagePath).toString();
                md += QStringLiteral("  ![截圖](%1)\n").arg(link);
            } else if (item->kind == QLatin1String("files")) {
                for (const QString &file : item->files) {
                    const QString link = fileLink ? fileLink(*item, file) : QUrl::fromLocalFile(file).toString();
                    md += QStringLiteral("  - 檔案：[%1](%2)\n").arg(QFileInfo(file).fileName(), link);
                }
            } else {
                md += quoteLines(item->text) + QLatin1Char('\n');
            }
        }
    }
    return md;
}

// 匯出 Markdown，並把圖片與檔案複製到 .md 旁邊，讓整個資料夾搬到別台電腦也能正常顯示
bool PocketStore::exportMarkdown(const QString &path, QString *error) const
{
    const QFileInfo target(path);
    const QString imageDirName = target.completeBaseName() + QStringLiteral("_images");
    const QDir baseDir = target.absoluteDir();
    if (!baseDir.mkpath(QStringLiteral("."))) {
        setError(error, QStringLiteral("無法建立資料夾 %1").arg(baseDir.absolutePath()));
        return false;
    }

    // imageLink：把圖片複製到「<名稱>_images/」，回傳相對路徑給 Markdown 使用
    bool copyFailed = false;
    const auto imageLink = [&](const PocketItem &item) {
        const QString fileName = item.id + QLatin1Char('.') + QFileInfo(item.imagePath).suffix();
        const QString destination = baseDir.filePath(imageDirName + QLatin1Char('/') + fileName);
        baseDir.mkpath(imageDirName);
        QFile::remove(destination);
        if (!QFile::copy(item.imagePath, destination))
            copyFailed = true;
        return imageDirName + QLatin1Char('/') + fileName;
    };
    // fileLink：把檔案複製到「<名稱>_files/<片段ID>/」，回傳相對路徑
    const QString fileDirName = target.completeBaseName() + QStringLiteral("_files");
    const auto fileLink = [&](const PocketItem &item, const QString &file) {
        const QFileInfo info(file);
        const QString relative = fileDirName + QLatin1Char('/') + item.id + QLatin1Char('/') + info.fileName();
        if (!info.isFile())
            return QUrl::fromLocalFile(file).toString();  // 資料夾不複製，直接連到原本的位置
        baseDir.mkpath(fileDirName + QLatin1Char('/') + item.id);
        QFile::remove(baseDir.filePath(relative));
        if (!QFile::copy(file, baseDir.filePath(relative)))
            copyFailed = true;
        return relative;
    };
    // 產生 Markdown（過程中會呼叫上面兩個 lambda 複製圖片與檔案），再寫入檔案
    const QString markdown = toMarkdown(imageLink, fileLink);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("無法寫入 %1：%2").arg(path, file.errorString()));
        return false;
    }
    file.write(markdown.toUtf8());
    if (!file.commit()) {
        setError(error, QStringLiteral("匯出 %1 失敗：%2").arg(path, file.errorString()));
        return false;
    }
    if (copyFailed) {
        setError(error, QStringLiteral("Markdown 已匯出，但有圖片或檔案無法複製"));
        return false;
    }
    return true;
}
