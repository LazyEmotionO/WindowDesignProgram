#ifndef CFHTML_H
#define CFHTML_H

#include <QByteArray>
#include <QString>

// Result of parsing the Windows "HTML Format" (CF_HTML) payload that browsers
// put on the clipboard and into drag-and-drop data.
struct CfHtml
{
    bool valid = false;
    QString sourceUrl; // "SourceURL:" header; empty when the source did not provide one
    QString fragment;  // the selected HTML between StartFragment and EndFragment
};

// Parses a CF_HTML payload. Header offsets are byte offsets into the UTF-8 data;
// when they are unusable the <!--StartFragment--> markers are used instead.
CfHtml parseCfHtml(const QByteArray &raw);

#endif // CFHTML_H
