// ============================================================================
// testlog.h：自動化測試用的事件紀錄
// ----------------------------------------------------------------------------
// 啟動時加上 --test-log <檔案>，程式會把每個事件（收進口袋、傳送、接收、
// 快捷鍵註冊結果……）寫成一行 JSON 附加到檔案裡，測試腳本讀這個檔案判斷結果。
// 沒有指定 --test-log 時什麼都不做。
// ============================================================================
#ifndef TESTLOG_H
#define TESTLOG_H

#include <QJsonObject>
#include <QString>

// 事件紀錄（全部是靜態函式，不需要建立物件）
class TestLog
{
public:
    static void setPath(const QString &path);  // 設定紀錄檔路徑（空字串 = 不記錄）
    static bool enabled();  // 是否有啟用紀錄
    static void write(const QString &event, QJsonObject fields = {});  // 寫一筆事件：fields 加上事件名稱與時間後，寫成一行 JSON
};

#endif // TESTLOG_H
