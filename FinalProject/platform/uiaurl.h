#ifndef UIAURL_H
#define UIAURL_H

#include <QString>

struct UiaReadResult
{
    QString value;
    QString error;
    int elapsedMs = 0;
};

// Reads the value of the first Edit control inside a top-level window through
// Windows UI Automation. In Chromium browsers and Firefox that is the address bar.
// Blocking; call it from a worker thread.
UiaReadResult readFirstEditValue(quintptr hwnd);

bool isKnownBrowser(const QString &processName);

// Address bars often hide the scheme ("example.com/page"); make it a full URL.
QString normalizeAddressBarText(const QString &text);

#endif // UIAURL_H
