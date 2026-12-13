#ifndef FOREGROUNDINFO_H
#define FOREGROUNDINFO_H

#include <QMetaType>
#include <QString>

// The window the user is working in when something is captured.
struct ForegroundInfo
{
    quintptr hwnd = 0;
    quint32 processId = 0;
    QString title;
    QString processName; // e.g. "chrome.exe"
};
Q_DECLARE_METATYPE(ForegroundInfo)

ForegroundInfo queryForegroundWindow();
ForegroundInfo queryWindow(quintptr hwnd);

#endif // FOREGROUNDINFO_H
