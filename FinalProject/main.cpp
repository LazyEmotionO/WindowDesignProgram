// ============================================================================
// main.cpp：程式進入點
// ----------------------------------------------------------------------------
// 1. 建立 QApplication（所有 Qt 視窗程式都需要一個）
// 2. 讀取命令列參數（appoptions）
// 3. 有 --selftest 時只執行自我測試並結束；否則建立口袋主視窗並進入事件迴圈
// ============================================================================
#include "appoptions.h"
#include "mainwindow.h"
#include "selftest.h"
#include "testlog.h"

#include <QApplication>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // 應用程式與組織名稱決定資料存放位置：%APPDATA%\EdgeFlow\EdgeFlow
    QApplication::setApplicationName(QStringLiteral("EdgeFlow"));
    QApplication::setOrganizationName(QStringLiteral("EdgeFlow"));

    // 讀取命令列參數，並設定測試紀錄檔（沒有 --test-log 時不寫紀錄）
    const AppOptions options = parseAppOptions(app);
    TestLog::setPath(options.testLogPath);
    // 自我測試模式：執行完就結束，回傳值 0 表示通過
    if (!options.selfTest.isEmpty())
        return runSelfTest(options);

    // 建立口袋主視窗；--hidden 時一開始不顯示（只在系統匣運作）
    MainWindow window(options);
    if (!options.startHidden)
        window.show();
    // --exit-after：指定時間後自動結束（自動化測試用）
    if (options.exitAfterMs > 0)
        QTimer::singleShot(options.exitAfterMs, &app, &QApplication::quit);
    // 進入事件迴圈：之後程式都在處理事件（滑鼠、計時器、網路……），直到呼叫 quit()
    return QApplication::exec();
}
