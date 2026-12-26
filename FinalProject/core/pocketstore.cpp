#include "pocketstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUrl>

namespace {

QString setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return message;
}

QString quoteLines(const QString &text)
{
    QStringList lines = text.trimmed().split(QLatin1Char('\n'));
    for (QString &line : lines)
        line = QStringLiteral("  > ") + line.trimmed();
    return lines.join(QLatin1Char('\n'));
}

} // namespace

// ---------------------------------------------------------------- PocketItem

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
        {QStringLiteral("receivedFrom"), receivedFrom},
    };
}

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
    item.receivedFrom = object.value(QStringLiteral("receivedFrom")).toString();
    return item;
}

QString PocketItem::groupKey() const
{
    if (!source.url.isEmpty()) {
        QUrl url(source.url);
        url.setFragment(QString());
        return QStringLiteral("url:") + url.toString();
    }
    return QStringLiteral("app:") + source.processName + QLatin1Char('|') + source.windowTitle;
}

QString PocketItem::groupTitle() const
{
    if (!source.windowTitle.isEmpty())
        return source.windowTitle;
    if (!source.url.isEmpty())
        return source.url;
    return source.processName.isEmpty() ? QStringLiteral("未知來源") : source.processName;
}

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
    const QString simplified = text.simplified();
    return simplified.size() > maxChars ? simplified.left(maxChars) + QStringLiteral("…") : simplified;
}

// ---------------------------------------------------------------- PocketStore

PocketStore::PocketStore(QObject *parent)
    : QObject(parent)
{
}

const PocketItem *PocketStore::find(const QString &id) const
{
    for (const PocketItem &item : m_items) {
        if (item.id == id)
            return &item;
    }
    return nullptr;
}

void PocketStore::add(const PocketItem &item)
{
    m_items.append(item);
    emit changed();
}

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

int PocketStore::removeItems(const QStringList &ids)
{
    const qsizetype removed = m_items.removeIf([&ids](const PocketItem &item) { return ids.contains(item.id); });
    if (removed > 0)
        emit changed();
    return int(removed);
}

void PocketStore::clear()
{
    if (m_items.isEmpty())
        return;
    m_items.clear();
    emit changed();
}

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

bool PocketStore::save(const QString &path, QString *error) const
{
    QJsonArray array;
    for (const PocketItem &item : m_items)
        array.append(item.toJson());
    const QJsonObject root{{QStringLiteral("format"), QStringLiteral("edgeflow-pocket")},
                           {QStringLiteral("version"), 1},
                           {QStringLiteral("items"), array}};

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
    // Keep groups in the order their first snippet was captured.
    QStringList order;
    QHash<QString, QList<const PocketItem *>> groups;
    for (const PocketItem &item : m_items) {
        const QString key = item.groupKey();
        if (!groups.contains(key))
            order.append(key);
        groups[key].append(&item);
    }

    QString md;
    md += QStringLiteral("# EdgeFlow 口袋匯出\n\n");
    md += QStringLiteral("匯出時間：%1，共 %2 個片段\n")
              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")))
              .arg(m_items.size());

    for (const QString &key : order) {
        const QList<const PocketItem *> &items = groups.value(key);
        const PocketItem &first = *items.first();
        md += QStringLiteral("\n## %1\n\n").arg(first.groupTitle());
        if (!first.source.url.isEmpty())
            md += QStringLiteral("來源：<%1>\n\n").arg(QUrl(first.source.url).adjusted(QUrl::RemoveFragment).toString());
        else if (!first.source.processName.isEmpty())
            md += QStringLiteral("來源程式：%1\n\n").arg(first.source.processName);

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

bool PocketStore::exportMarkdown(const QString &path, QString *error) const
{
    const QFileInfo target(path);
    const QString imageDirName = target.completeBaseName() + QStringLiteral("_images");
    const QDir baseDir = target.absoluteDir();
    if (!baseDir.mkpath(QStringLiteral("."))) {
        setError(error, QStringLiteral("無法建立資料夾 %1").arg(baseDir.absolutePath()));
        return false;
    }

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
    const QString fileDirName = target.completeBaseName() + QStringLiteral("_files");
    const auto fileLink = [&](const PocketItem &item, const QString &file) {
        const QFileInfo info(file);
        const QString relative = fileDirName + QLatin1Char('/') + item.id + QLatin1Char('/') + info.fileName();
        if (!info.isFile())
            return QUrl::fromLocalFile(file).toString(); // a folder: link to where it is
        baseDir.mkpath(fileDirName + QLatin1Char('/') + item.id);
        QFile::remove(baseDir.filePath(relative));
        if (!QFile::copy(file, baseDir.filePath(relative)))
            copyFailed = true;
        return relative;
    };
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
