#include "cfhtml.h"

#include <QHash>

namespace {

// Reads the "Key:Value" header lines that precede the HTML.
QHash<QByteArray, QByteArray> readHeader(const QByteArray &raw)
{
    QHash<QByteArray, QByteArray> header;
    qsizetype pos = 0;
    while (pos < raw.size() && raw.at(pos) != '<') {
        qsizetype eol = raw.indexOf('\n', pos);
        if (eol < 0)
            eol = raw.size();
        const QByteArray line = raw.mid(pos, eol - pos).trimmed();
        const qsizetype colon = line.indexOf(':');
        if (colon > 0)
            header.insert(line.left(colon).trimmed(), line.mid(colon + 1).trimmed());
        pos = eol + 1;
    }
    return header;
}

qsizetype offsetOf(const QHash<QByteArray, QByteArray> &header, const char *key)
{
    bool ok = false;
    const qlonglong value = header.value(key).toLongLong(&ok);
    return ok ? qsizetype(value) : -1;
}

QString fragmentFromMarkers(const QByteArray &raw)
{
    static const QByteArray startMarker = "<!--StartFragment-->";
    static const QByteArray endMarker = "<!--EndFragment-->";
    const qsizetype start = raw.indexOf(startMarker);
    const qsizetype end = raw.indexOf(endMarker);
    if (start < 0 || end <= start)
        return {};
    const qsizetype from = start + startMarker.size();
    return QString::fromUtf8(raw.mid(from, end - from));
}

} // namespace

CfHtml parseCfHtml(const QByteArray &input)
{
    CfHtml result;
    QByteArray raw = input;
    while (raw.endsWith('\0'))
        raw.chop(1);
    if (!raw.startsWith("Version:"))
        return result;

    const auto header = readHeader(raw);
    result.valid = true;
    result.sourceUrl = QString::fromUtf8(header.value("SourceURL"));

    const qsizetype start = offsetOf(header, "StartFragment");
    const qsizetype end = offsetOf(header, "EndFragment");
    if (start >= 0 && end > start && end <= raw.size())
        result.fragment = QString::fromUtf8(raw.mid(start, end - start));
    else
        result.fragment = fragmentFromMarkers(raw);
    return result;
}
