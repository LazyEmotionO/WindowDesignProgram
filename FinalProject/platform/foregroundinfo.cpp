#include "foregroundinfo.h"

#include <QFileInfo>

#include <iterator>
#include <windows.h>

ForegroundInfo queryWindow(quintptr handle)
{
    ForegroundInfo info;
    HWND hwnd = reinterpret_cast<HWND>(handle);
    if (!hwnd)
        return info;
    info.hwnd = handle;

    wchar_t title[512];
    const int length = GetWindowTextW(hwnd, title, int(std::size(title)));
    info.title = QString::fromWCharArray(title, length);

    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    info.processId = processId;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = DWORD(std::size(path));
        if (QueryFullProcessImageNameW(process, 0, path, &size))
            info.processName = QFileInfo(QString::fromWCharArray(path, int(size))).fileName();
        CloseHandle(process);
    }
    return info;
}

ForegroundInfo queryForegroundWindow()
{
    return queryWindow(reinterpret_cast<quintptr>(GetForegroundWindow()));
}
