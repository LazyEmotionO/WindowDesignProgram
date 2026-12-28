// ============================================================================
// foregroundinfo.cpp：用 Win32 API 讀取視窗標題與程式名稱
// ----------------------------------------------------------------------------
// 使用的 Windows API：
//   GetForegroundWindow()        取得前景視窗
//   GetWindowTextW()             讀取視窗標題
//   GetWindowThreadProcessId()   由視窗查出所屬程式（行程）的 ID
//   OpenProcess() + QueryFullProcessImageNameW()   由行程 ID 查出執行檔完整路徑
// ============================================================================
#include "foregroundinfo.h"

#include <QFileInfo>

#include <iterator>
#include <windows.h>

// 取得指定視窗的標題、行程 ID 與程式名稱
ForegroundInfo queryWindow(quintptr handle)
{
    ForegroundInfo info;
    HWND hwnd = reinterpret_cast<HWND>(handle);
    if (!hwnd)
        return info;
    info.hwnd = handle;

    // 讀取視窗標題（Windows 的寬字元字串，最多 511 個字）
    wchar_t title[512];
    const int length = GetWindowTextW(hwnd, title, int(std::size(title)));
    info.title = QString::fromWCharArray(title, length);

    // 查出視窗屬於哪個行程
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    info.processId = processId;
    // 用「有限查詢」權限開啟行程，讀取執行檔路徑後只取檔名（例如 chrome.exe）。
    // 這個權限不需要系統管理員，也能查詢大多數一般程式。用完必須 CloseHandle。
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = DWORD(std::size(path));
        if (QueryFullProcessImageNameW(process, 0, path, &size))
            info.processName = QFileInfo(QString::fromWCharArray(path, int(size))).fileName();
        CloseHandle(process);
    }
    return info;
}

// 取得目前前景視窗（使用者正在操作的視窗）的資訊
ForegroundInfo queryForegroundWindow()
{
    return queryWindow(reinterpret_cast<quintptr>(GetForegroundWindow()));
}
