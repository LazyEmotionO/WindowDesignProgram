#ifndef FILESTORE_H
#define FILESTORE_H

#include <QString>
#include <QStringList>

// Files in the pocket: keeping a full copy of what was captured, and reading
// enough of it to show in the preview.

struct CopyResult
{
    QStringList stored;  // one entry per source: the pocket copy, or the original path when it was not copied
    QStringList skipped; // why some sources were kept in place, ready to show to the user
};

// Copies every regular file into `targetDir` (created when needed). Folders, missing
// files and files that would take the total past `maxTotalBytes` are kept by reference.
CopyResult copyFilesInto(const QStringList &sources, const QString &targetDir, qint64 maxTotalBytes);

struct FilePreview
{
    bool exists = false;
    qint64 size = 0;
    QString typeName; // human-readable type, e.g. "PDF document"
    bool isImage = false;
    bool isText = false;
    QString text;     // decoded text when isText, at most maxTextBytes of the file
    bool truncated = false;
};

// Reads what the preview needs. Text is decoded as UTF-8, UTF-16 (with a BOM) or,
// failing both, the Windows code page (Big5 on Traditional Chinese systems).
FilePreview previewFile(const QString &path, qint64 maxTextBytes = 256 * 1024);

// Programs and scripts: the preview never offers to open these with one click.
bool isRunnableFile(const QString &path);

QString formatFileSize(qint64 bytes);

#endif // FILESTORE_H
