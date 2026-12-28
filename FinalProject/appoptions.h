// ============================================================================
// appoptions.h：命令列參數
// ----------------------------------------------------------------------------
// AppOptions 集中所有可調整的設定。預設值就是一般使用者的設定；
// 其他參數讓自動化測試可以在不碰真實資料的情況下執行程式，
// 例如指定資料夾、只綁定 127.0.0.1、關閉剪貼簿寫入等。
// ============================================================================
#ifndef APPOPTIONS_H
#define APPOPTIONS_H

#include <QHostAddress>
#include <QList>
#include <QPair>
#include <QString>

// 前置宣告：parseAppOptions() 只用到它的參考
class QCoreApplication;

// 命令列設定（每個欄位對應一個命令列參數，見 appoptions.cpp）
struct AppOptions
{
    QString selfTest;  // --selftest：自我測試名稱 "screens"、"uia" 或 "net"；一般執行時為空
    QString testLogPath;  // --test-log：每個收集／傳送事件寫一行 JSON 到這個檔案
    QString dataDir;  // --data-dir：口袋、截圖、收到的檔案放在這裡；空字串時使用系統預設位置
    QString deviceName;  // --device-name：在其他電腦上顯示的名稱
    bool enableStrips = true;  // 是否建立邊緣感應條（--no-strips 關閉）
    bool enableNetwork = true;  // 是否啟動區網傳輸（--no-network 關閉）
    bool loopbackOnly = false;  // --loopback：只綁定 127.0.0.1（單機測試，不會跳出防火牆詢問）
    bool touchClipboard = true;  // 收到內容時是否寫入剪貼簿（--no-clipboard 關閉）
    bool startHidden = false;  // --hidden：啟動時不顯示主視窗
    bool enableHotkey = true;  // 是否註冊全域快捷鍵（--no-hotkey 關閉）
    QString hotkey = QStringLiteral("Ctrl+Alt+S");  // --hotkey：「傳送剪貼簿」的全域快捷鍵
    QString pocketHotkey = QStringLiteral("Ctrl+Alt+X");  // --pocket-hotkey：「剪貼簿收進口袋」的全域快捷鍵
    quint16 discoveryPort = 45454;  // --discovery-port：UDP 探索埠
    quint16 tcpPort = 0;  // --tcp-port：TCP 傳輸埠（0 = 自動）
    QList<QPair<QHostAddress, quint16>> discoveryTargets;  // --discovery-target：只送 hello 給這些「主機:埠」，不廣播（可重複指定）
    int portalDwellMs = 300;  // --portal-dwell：傳送門需要停留的毫秒數
    int exitAfterMs = 0;  // --exit-after：幾毫秒後自動結束（0 = 不自動結束）
};

// 讀取命令列參數並回傳設定
AppOptions parseAppOptions(const QCoreApplication &app);

#endif // APPOPTIONS_H
