// ============================================================================
// foregroundinfo.h：取得前景視窗（使用者正在操作的視窗）的資訊
// ----------------------------------------------------------------------------
// 拖曳或按下快捷鍵的當下，前景視窗就是內容的來源程式。
// EdgeFlow 用它記錄出處：視窗標題（例如網頁標題、檔名）與程式名稱。
// 所屬層級：平台層（呼叫 Windows API）
// ============================================================================
#ifndef FOREGROUNDINFO_H
#define FOREGROUNDINFO_H

#include <QMetaType>
#include <QString>

// 擷取當下使用者正在操作的視窗
struct ForegroundInfo
{
    quintptr hwnd = 0;  // 視窗代碼（HWND），存成整數，讓其他檔案不必 include <windows.h>
    quint32 processId = 0;  // 程式的行程 ID（用來判斷是不是 EdgeFlow 自己）
    QString title;  // 視窗標題
    QString processName;  // 程式的執行檔名稱，例如 "chrome.exe"
};
// 讓 ForegroundInfo 可以透過訊號傳遞
Q_DECLARE_METATYPE(ForegroundInfo)

// 取得目前前景視窗的資訊
ForegroundInfo queryForegroundWindow();
// 取得指定視窗的資訊
ForegroundInfo queryWindow(quintptr hwnd);

#endif // FOREGROUNDINFO_H
