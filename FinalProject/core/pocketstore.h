#ifndef POCKETSTORE_H
#define POCKETSTORE_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QStringList>

#include <functional>

// Where a captured snippet came from.
struct SourceInfo
{
    QString windowTitle;
    QString processName;
    QString url;
    QString urlMethod; // "cf_html", "uia", "link", or empty when no URL was found
};

struct PocketItem
{
    QString id;
    QDateTime capturedAt;
    QString kind; // "text", "html", "image", "files"
    QString text;
    QString html;
    QString imagePath;
    QStringList files;         // full copies kept by the pocket (or the originals, when too big or a folder)
    QStringList originalFiles; // where the files were when they were captured
    SourceInfo source;
    QString receivedFrom; // device name when the snippet arrived over the LAN, else empty

    QJsonObject toJson() const;
    static PocketItem fromJson(const QJsonObject &object);

    QString groupKey() const; // items with the same key come from the same page or window
    QString groupTitle() const;
    QString summary(int maxChars = 60) const;
};

// The pocket: an ordered list of captured snippets with their provenance.
class PocketStore : public QObject
{
    Q_OBJECT

public:
    explicit PocketStore(QObject *parent = nullptr);

    const QList<PocketItem> &items() const { return m_items; }
    const PocketItem *find(const QString &id) const;

    void add(const PocketItem &item);
    bool remove(const QString &id);
    int removeItems(const QStringList &ids); // returns how many were removed; emits changed() once
    void clear();
    bool updateSource(const QString &id, const SourceInfo &source);

    bool save(const QString &path, QString *error = nullptr) const;
    bool load(const QString &path, QString *error = nullptr);

    // Markdown grouped by source. `imageLink` maps an image item to the link target;
    // by default the image's own file URL is used.
    // `imageLink` / `fileLink` map an image or a file to its link target; by default the file URL is used.
    QString toMarkdown(const std::function<QString(const PocketItem &)> &imageLink = {},
                       const std::function<QString(const PocketItem &, const QString &file)> &fileLink = {}) const;
    // Writes Markdown and copies images next to it into "<name>_images/".
    bool exportMarkdown(const QString &path, QString *error = nullptr) const;

signals:
    void changed();

private:
    QList<PocketItem> m_items;
};

#endif // POCKETSTORE_H
