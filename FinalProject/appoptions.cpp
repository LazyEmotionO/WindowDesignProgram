#include "appoptions.h"

#include <QCommandLineParser>
#include <QCoreApplication>

AppOptions parseAppOptions(const QCoreApplication &app)
{
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("EdgeFlow 螢幕邊緣磁吸口袋與跨裝置傳送門"));
    parser.addHelpOption();

    const QCommandLineOption selfTest(QStringLiteral("selftest"), QStringLiteral("Run a self test: screens, uia, net."), QStringLiteral("name"));
    const QCommandLineOption testLog(QStringLiteral("test-log"), QStringLiteral("Append JSON event lines to <file>."), QStringLiteral("file"));
    const QCommandLineOption dataDir(QStringLiteral("data-dir"), QStringLiteral("Keep pocket and received files in <dir>."), QStringLiteral("dir"));
    const QCommandLineOption deviceName(QStringLiteral("device-name"), QStringLiteral("Name shown to other devices."), QStringLiteral("name"));
    const QCommandLineOption noStrips(QStringLiteral("no-strips"), QStringLiteral("Do not create edge strips."));
    const QCommandLineOption noNetwork(QStringLiteral("no-network"), QStringLiteral("Disable LAN transfer."));
    const QCommandLineOption loopback(QStringLiteral("loopback"), QStringLiteral("Bind to 127.0.0.1 only."));
    const QCommandLineOption noClipboard(QStringLiteral("no-clipboard"), QStringLiteral("Do not write received items to the clipboard."));
    const QCommandLineOption hidden(QStringLiteral("hidden"), QStringLiteral("Start with the main window hidden."));
    const QCommandLineOption noHotkey(QStringLiteral("no-hotkey"), QStringLiteral("Do not register the global hotkeys."));
    const QCommandLineOption pocketHotkey(QStringLiteral("pocket-hotkey"), QStringLiteral("Global clipboard-to-pocket hotkey (default Ctrl+Alt+X)."), QStringLiteral("keys"));
    const QCommandLineOption hotkey(QStringLiteral("hotkey"), QStringLiteral("Global send-clipboard hotkey (default Ctrl+Alt+S)."), QStringLiteral("keys"));
    const QCommandLineOption discoveryPort(QStringLiteral("discovery-port"), QStringLiteral("UDP discovery port."), QStringLiteral("port"));
    const QCommandLineOption tcpPort(QStringLiteral("tcp-port"), QStringLiteral("TCP transfer port."), QStringLiteral("port"));
    const QCommandLineOption discoveryTarget(QStringLiteral("discovery-target"), QStringLiteral("Announce to host:port instead of broadcasting (repeatable)."), QStringLiteral("host:port"));
    const QCommandLineOption dwell(QStringLiteral("portal-dwell"), QStringLiteral("Right-edge dwell time in ms."), QStringLiteral("ms"));
    const QCommandLineOption exitAfter(QStringLiteral("exit-after"), QStringLiteral("Quit after <ms> milliseconds."), QStringLiteral("ms"));
    parser.addOptions({selfTest, testLog, dataDir, deviceName, noStrips, noNetwork, loopback, noClipboard, hidden,
                       noHotkey, hotkey, pocketHotkey, discoveryPort, tcpPort, discoveryTarget, dwell, exitAfter});
    parser.process(app);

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
    const QStringList targets = parser.values(discoveryTarget);
    for (const QString &target : targets) {
        const qsizetype colon = target.lastIndexOf(QLatin1Char(':'));
        if (colon > 0)
            options.discoveryTargets.append({QHostAddress(target.left(colon)), quint16(target.mid(colon + 1).toUInt())});
    }
    return options;
}
