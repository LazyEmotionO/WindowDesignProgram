// ============================================================================
// uiaurl.h：用 UI Automation 讀取瀏覽器網址列
// ----------------------------------------------------------------------------
// UI Automation 是 Windows 提供給螢幕閱讀器等輔助工具的介面，
// 可以讀取其他程式視窗裡的控制項內容。瀏覽器的網址列是一個「Edit」控制項，
// 讀它的值就能知道目前開的網頁網址。
// 用途：當拖曳／複製的資料本身沒有附網址（例如截圖）時，用它補上來源網址。
// 所屬層級：平台層（使用 Windows COM 介面）
// ============================================================================
#ifndef UIAURL_H
#define UIAURL_H

#include <QString>

// readFirstEditValue() 的結果
struct UiaReadResult
{
    QString value;  // 讀到的文字（網址列內容）
    QString error;  // 失敗原因；成功時為空字串
    int elapsedMs = 0;  // 花費時間（毫秒），用於測試與效能記錄
};

// 透過 UI Automation 讀取視窗裡第一個 Edit 控制項的值。
// 在 Chrome、Edge 等 Chromium 瀏覽器與 Firefox 中，第一個 Edit 就是網址列。
// 這個函式會等待結果（可能花幾十毫秒），請在背景執行緒呼叫，避免畫面卡住。
UiaReadResult readFirstEditValue(quintptr hwnd);

// 是否為已知的瀏覽器程式（只對瀏覽器使用 UI Automation 讀網址）
bool isKnownBrowser(const QString &processName);

// 網址列常把 "https://" 隱藏起來（只顯示 "example.com/page"），這裡補成完整網址；
// 看起來像搜尋關鍵字（有空格或沒有 "."）時回傳空字串
QString normalizeAddressBarText(const QString &text);

#endif // UIAURL_H
