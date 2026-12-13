#ifndef MIMEEXTRACT_H
#define MIMEEXTRACT_H

#include <QImage>
#include <QMetaType>
#include <QString>
#include <QStringList>

class QMimeData;

// The useful parts of a drop, normalised across the formats different
// applications offer (browsers, Explorer, Office, PDF readers...).
struct ExtractedContent
{
    QString kind; // "files", "image", "html", "text"; empty when nothing usable was dropped
    QString text;
    QString html;
    QImage image;
    QStringList files;
    QString sourceUrl;
    QString urlMethod;   // "cf_html" (page URL from HTML Format) or "link" (dragged link)
    QStringList formats; // every MIME format that was offered, for diagnostics
    QString pocketItemId; // set when the data was dragged or copied out of EdgeFlow's own pocket

    bool isEmpty() const { return kind.isEmpty(); }
};
Q_DECLARE_METATYPE(ExtractedContent)

// Extracts content and, when available, the page URL of a drop or clipboard payload.
ExtractedContent extractContent(const QMimeData &mime);

// The MIME type Qt uses on Windows to expose a raw clipboard format by name,
// e.g. windowsMimeType("HTML Format").
QString windowsMimeType(const QString &formatName);

// True for common picture files (by extension), which a receiver should offer
// as a pasteable image rather than as a file.
bool isImageFile(const QString &path);

struct PocketItem;

enum class MimePurpose { Clipboard, Drag };

// Builds the data for putting a pocket item back on the clipboard or dragging it out.
// Clipboard: an image is offered as a picture only, so Ctrl+V pastes an image in
// Word, PowerPoint or LINE. Drag: the image file is added so Explorer accepts it too.
// Text keeps its HTML formatting; files become a file list. Caller owns the result.
QMimeData *createMimeData(const PocketItem &item, MimePurpose purpose);

#endif // MIMEEXTRACT_H
