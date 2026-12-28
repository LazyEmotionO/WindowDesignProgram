// ============================================================================
// appoptions.cpp：用 QCommandLineParser 解析命令列參數
// ----------------------------------------------------------------------------
// 每個 QCommandLineOption 定義一個參數：名稱、說明文字，以及需要值的參數的值名稱。
// 執行 FinalProject.exe --help 可以看到所有參數的說明。
// ============================================================================
#include "appoptions.h"

#include <QCommandLineParser>
#include <QCoreApplication>

AppOptions parseAppOptions(const QCoreApplication &app)
{
    // 程式說明與 --help 參數
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("EdgeFlow 螢幕邊緣磁吸口袋與跨裝置傳送門"));
    parser.addHelpOption();

    // 定義所有參數（第三個參數是值的名稱，表示這個參數後面要接一個值）
    const QCommandLineOption selfTest(QStringLiteral("selftest"), QStringLiteral("執行自我測試：screens、uia 或 net。"), QStringLiteral("name"));
    const QCommandLineOption testLog(QStringLiteral("test-log"), QStringLiteral("把事件以 JSON（一行一筆）附加到 <file>。"), QStringLiteral("file"));
    const QCommandLineOption dataDir(QStringLiteral("data-dir"), QStringLiteral("口袋與收到的檔案存放在 <dir>。"), QStringLiteral("dir"));
    const QCommandLineOption deviceName(QStringLiteral("device-name"), QStringLiteral("在其他裝置上顯示的名稱。"), QStringLiteral("name"));
    const QCommandLineOption noStrips(QStringLiteral("no-strips"), QStringLiteral("不建立邊緣感應條。"));
    const QCommandLineOption noNetwork(QStringLiteral("no-network"), QStringLiteral("停用區網傳輸。"));
    const QCommandLineOption loopback(QStringLiteral("loopback"), QStringLiteral("只綁定 127.0.0.1（單機測試用）。"));
    const QCommandLineOption noClipboard(QStringLiteral("no-clipboard"), QStringLiteral("收到的內容不寫入剪貼簿。"));
    const QCommandLineOption hidden(QStringLiteral("hidden"), QStringLiteral("啟動時不顯示主視窗。"));
    const QCommandLineOption noHotkey(QStringLiteral("no-hotkey"), QStringLiteral("不註冊全域快捷鍵。"));
    const QCommandLineOption pocketHotkey(QStringLiteral("pocket-hotkey"), QStringLiteral("「剪貼簿收進口袋」的全域快捷鍵（預設 Ctrl+Alt+X）。"), QStringLiteral("keys"));
    const QCommandLineOption hotkey(QStringLiteral("hotkey"), QStringLiteral("「傳送剪貼簿」的全域快捷鍵（預設 Ctrl+Alt+S）。"), QStringLiteral("keys"));
    const QCommandLineOption discoveryPort(QStringLiteral("discovery-port"), QStringLiteral("UDP 探索埠。"), QStringLiteral("port"));
    const QCommandLineOption tcpPort(QStringLiteral("tcp-port"), QStringLiteral("TCP 傳輸埠。"), QStringLiteral("port"));
    const QCommandLineOption discoveryTarget(QStringLiteral("discovery-target"), QStringLiteral("只把 hello 送給 host:port，不廣播（可重複指定）。"), QStringLiteral("host:port"));
    const QCommandLineOption dwell(QStringLiteral("portal-dwell"), QStringLiteral("右邊緣（傳送門）需要停留的毫秒數。"), QStringLiteral("ms"));
    const QCommandLineOption exitAfter(QStringLiteral("exit-after"), QStringLiteral("<ms> 毫秒後自動結束。"), QStringLiteral("ms"));
    parser.addOptions({selfTest, testLog, dataDir, deviceName, noStrips, noNetwork, loopback, noClipboard, hidden,
                       noHotkey, hotkey, pocketHotkey, discoveryPort, tcpPort, discoveryTarget, dwell, exitAfter});
    // 解析命令列；遇到 --help 或錯誤的參數時，會顯示說明並結束程式
    parser.process(app);

    // 把解析結果填進 AppOptions；沒有指定的參數保留預設值
    AppOptions options;
    options.selfTest = parser.value(selfTest);
    options.testLogPath = parser.value(testLog);
    options.dataDir = parser.value(dataDir);
    options.deviceName = parser.value(deviceName);
    options.enableStrips = !parser.isSet(noStrips);
    options.enableNetwork = !parser.isSet(noNetwork);
    options.loopbackOnly = parser.isSet(loopback);
    options.touchClipboard = !parser.isSet(noClipboard);
    options.startHidden = parser.isSet(hidden);
    options.enableHotkey = !parser.isSet(noHotkey);
    if (parser.isSet(hotkey))
        options.hotkey = parser.value(hotkey);
    if (parser.isSet(pocketHotkey))
        options.pocketHotkey = parser.value(pocketHotkey);
    if (parser.isSet(discoveryPort))
        options.discoveryPort = quint16(parser.value(discoveryPort).toUInt());
    if (parser.isSet(tcpPort))
        options.tcpPort = quint16(parser.value(tcpPort).toUInt());
    if (parser.isSet(dwell))
        options.portalDwellMs = parser.value(dwell).toInt();
    if (parser.isSet(exitAfter))
        options.exitAfterMs = parser.value(exitAfter).toInt();
    // --discovery-target 可以指定多次，格式為「主機:埠」（用最後一個冒號切開）
    const QStringList targets = parser.values(discoveryTarget);
    for (const QString &target : targets) {
        const qsizetype colon = target.lastIndexOf(QLatin1Char(':'));
        if (colon > 0)
            options.discoveryTargets.append({QHostAddress(target.left(colon)), quint16(target.mid(colon + 1).toUInt())});
    }
    return options;
}
