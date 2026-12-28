// ============================================================================
// selftest.cpp：自我測試的實作
// ----------------------------------------------------------------------------
// 每個測試把結果整理成一個 JSON 物件，由 report() 輸出並回傳結束碼。
// ============================================================================
#include "selftest.h"

#include "appoptions.h"
#include "edgestrip.h"
#include "peerservice.h"
#include "screenedges.h"
#include "testlog.h"
#include "uiaurl.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QRandomGenerator>
#include <QScreen>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <cstdio>
#include <functional>
#include <memory>
#include <windows.h>

// 匿名命名空間：只在本檔使用的測試函式
namespace {

// 把矩形轉成 JSON 陣列 [x, y, 寬, 高]
QJsonArray rectJson(const QRect &r)
{
    return QJsonArray{r.x(), r.y(), r.width(), r.height()};
}

// 執行事件迴圈直到條件成立或逾時。不使用 sleep，網路 socket 才能全速處理事件；
// 每 1 毫秒檢查一次條件。
bool waitUntil(const std::function<bool()> &condition, int timeoutMs)
{
    if (condition())
        return true;
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(1);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if (condition())
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    return condition();
}

// 執行事件迴圈一段時間（讓視窗有時間顯示、計時器有時間觸發）
void pump(int ms)
{
    waitUntil([] { return false; }, ms);
}

// 輸出測試結果（標準輸出 + 測試紀錄），回傳結束碼：通過 0、失敗 1
int report(const QString &name, bool pass, QJsonObject result)
{
    result.insert(QStringLiteral("test"), name);
    result.insert(QStringLiteral("pass"), pass);
    TestLog::write(QStringLiteral("selftest"), result);
    const QByteArray line = QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n';
    std::fputs(line.constData(), stdout);
    std::fflush(stdout);
    return pass ? 0 : 1;
}

// 檢查視窗是否設定了滑鼠穿透（WS_EX_TRANSPARENT + WS_EX_LAYERED）
bool isMouseTransparent(const QWidget &widget)
{
    const LONG_PTR style = GetWindowLongPtrW(reinterpret_cast<HWND>(widget.winId()), GWL_EXSTYLE);
    return (style & WS_EX_TRANSPARENT) && (style & WS_EX_LAYERED);
}

// ---------------------------------------------------------------- screens：感應條位置與穿透

// 建立所有感應條，逐一檢查：
//   1. 實際的視窗位置是否等於計算出的實體像素位置
//   2. 待命時滑鼠穿透、拖曳中可以接收、拖曳結束後又恢復穿透
int screensTest()
{
    // 記錄 Qt 看到的螢幕（邏輯座標）與 Windows 的螢幕（實體像素），方便比對
    QJsonArray screens;
    const auto qtScreens = QGuiApplication::screens();
    for (QScreen *screen : qtScreens) {
        screens.append(QJsonObject{{QStringLiteral("name"), screen->name()},
                                   {QStringLiteral("qtGeometry"), rectJson(screen->geometry())},
                                   {QStringLiteral("dpr"), screen->devicePixelRatio()}});
    }
    QJsonArray native;
    for (const QRect &r : nativeMonitorRects())
        native.append(rectJson(r));

    bool pass = true;
    QJsonArray strips;
    std::vector<std::unique_ptr<EdgeStrip>> windows;
    const QList<EdgePlacement> placements = computeEdgePlacements(2, 200);
    for (const EdgePlacement &placement : placements) {
        auto strip = std::make_unique<EdgeStrip>(placement.edge, placement.nativeRect, placement.logicalRect,
                                                 placement.devicePixelRatio);
        strip->show();
        pump(150);
        // 實際位置與待命時的穿透狀態
        const QRect actual = nativeWindowRect(quintptr(strip->winId()));
        const bool idleTransparent = isMouseTransparent(*strip);
        // 模擬拖曳開始 → 應該可以接收；拖曳結束 → 應該恢復穿透
        strip->setDragActive(true);
        pump(50);
        const bool readyAcceptsInput = !isMouseTransparent(*strip);
        strip->setDragActive(false);
        pump(50);
        const bool backToTransparent = isMouseTransparent(*strip);
        const bool ok = actual == placement.nativeRect && idleTransparent && readyAcceptsInput && backToTransparent;
        pass = pass && ok;
        strips.append(QJsonObject{
            {QStringLiteral("edge"), placement.edge == ScreenEdge::Left ? QStringLiteral("left") : QStringLiteral("right")},
            {QStringLiteral("device"), placement.deviceName},
            {QStringLiteral("dpr"), placement.devicePixelRatio},
            {QStringLiteral("expected"), rectJson(placement.nativeRect)},
            {QStringLiteral("logical"), rectJson(placement.logicalRect)},
            {QStringLiteral("actual"), rectJson(actual)},
            {QStringLiteral("idleClickThrough"), idleTransparent},
            {QStringLiteral("acceptsInputWhileDragging"), readyAcceptsInput},
            {QStringLiteral("clickThroughAfterDrag"), backToTransparent},
            {QStringLiteral("ok"), ok}});
        windows.push_back(std::move(strip));
    }
    pass = pass && !placements.isEmpty();
    return report(QStringLiteral("screens"), pass,
                  {{QStringLiteral("qtScreens"), screens}, {QStringLiteral("nativeMonitors"), native}, {QStringLiteral("strips"), strips}});
}

// ---------------------------------------------------------------- UI Automation：讀取輸入框

// 開一個只有輸入框的測試視窗，用 readFirstEditValue() 讀它的值，必須讀到預期的網址
int uiaTest()
{
    const QString expected = QStringLiteral("https://example.com/edgeflow-uia-test");
    QWidget window;
    window.setWindowTitle(QStringLiteral("EdgeFlow UI Automation 自我測試"));
    window.resize(440, 80);
    auto *edit = new QLineEdit(expected, &window);
    edit->setGeometry(10, 20, 420, 30);
    window.show();
    pump(500);

    // 和正式程式一樣在背景執行緒讀取，主執行緒繼續處理事件（視窗必須能回應 UI Automation 的查詢）
    auto future = QtConcurrent::run(readFirstEditValue, quintptr(window.winId()));
    waitUntil([&future] { return future.isFinished(); }, 10000);
    const UiaReadResult result = future.isFinished() ? future.result() : UiaReadResult{};
    const bool pass = result.value == expected;
    return report(QStringLiteral("uia"), pass,
                  {{QStringLiteral("value"), result.value},
                   {QStringLiteral("error"), result.error},
                   {QStringLiteral("elapsedMs"), result.elapsedMs}});
}

// ---------------------------------------------------------------- 區網傳輸：本機互傳

// 在本機建立兩個 PeerService 互相探索，再傳送三種大小的內容，檢查內容是否完全相同
int netTest()
{
    QTemporaryDir dir;
    const auto options = [&dir](const QString &name, quint16 port, quint16 target) {
        PeerServiceOptions o;
        o.deviceName = name;
        o.bindAddress = QHostAddress::LocalHost;  // 只綁定 127.0.0.1：測試時不會跳出防火牆詢問
        o.discoveryPort = port;
        o.discoveryTargets = {{QHostAddress::LocalHost, target}};
        o.receiveDir = dir.filePath(name);
        o.announceIntervalMs = 250;
        return o;
    };
    // 兩個服務互相把對方的探索埠設為目標
    PeerService sender(options(QStringLiteral("sender"), 45631, 45632));
    PeerService receiver(options(QStringLiteral("receiver"), 45632, 45631));
    QString error;
    if (!sender.start(&error) || !receiver.start(&error))
        return report(QStringLiteral("net"), false, {{QStringLiteral("error"), error}});

    // 等待雙方互相找到，並記錄花了多久
    QElapsedTimer discovery;
    discovery.start();
    if (!waitUntil([&] { return !sender.peers().isEmpty() && !receiver.peers().isEmpty(); }, 5000))
        return report(QStringLiteral("net"), false, {{QStringLiteral("error"), QStringLiteral("雙方沒有互相找到")}});
    const qint64 discoveryMs = discovery.elapsed();

    // 接收端收到內容時記下來（檔案則讀回存檔的內容）
    QByteArray lastReceived;
    bool lastIntegrity = false;
    QObject::connect(&receiver, &PeerService::itemReceived, [&](const ReceivedItem &item) {
        lastIntegrity = item.integrityOk;
        if (item.filePath.isEmpty()) {
            lastReceived = item.data;
        } else {
            QFile file(item.filePath);
            lastReceived = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        }
    });

    // 三個測試案例：2 KB 文字、1 MB 檔案、10 MB 檔案，內容都是隨機位元組
    struct Case { QString name; QString kind; qsizetype bytes; };
    const QList<Case> cases{{QStringLiteral("text 2 KB"), QStringLiteral("text"), 2 * 1024},
                            {QStringLiteral("file 1 MB"), QStringLiteral("file"), 1024 * 1024},
                            {QStringLiteral("file 10 MB"), QStringLiteral("file"), 10 * 1024 * 1024}};
    bool pass = true;
    QJsonArray results;
    const QString peerId = sender.peers().first().id;
    for (const Case &c : cases) {
        QByteArray payload(c.bytes, Qt::Uninitialized);
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(payload.data()), payload.size() / 4);
        lastReceived.clear();
        bool finished = false;
        bool ok = false;
        qint64 elapsed = 0;
        QString sendError;
        // 記錄這次傳送的結果
        const auto connection = QObject::connect(&sender, &PeerService::sendFinished,
                                                 [&](const QString &, bool success, qint64, qint64 ms, const QString &err) {
                                                     finished = true;
                                                     ok = success;
                                                     elapsed = ms;
                                                     sendError = err;
                                                 });
        TransferHeader header;
        header.kind = c.kind;
        header.name = QStringLiteral("payload.bin");
        sender.send(peerId, header, payload);
        waitUntil([&] { return finished; }, 30000);
        waitUntil([&] { return !lastReceived.isEmpty(); }, 2000);
        QObject::disconnect(connection);

        // 內容完全相同且 SHA-256 檢查通過才算成功；同時計算傳輸速度（MB/s）
        const bool same = lastReceived == payload && lastIntegrity;
        pass = pass && ok && same;
        const double mbPerSec = elapsed > 0 ? (double(c.bytes) / (1024.0 * 1024.0)) / (double(elapsed) / 1000.0) : 0.0;
        results.append(QJsonObject{{QStringLiteral("case"), c.name},
                                   {QStringLiteral("ok"), ok && same},
                                   {QStringLiteral("elapsedMs"), double(elapsed)},
                                   {QStringLiteral("MBps"), qRound(mbPerSec * 10) / 10.0},
                                   {QStringLiteral("error"), sendError}});
    }
    return report(QStringLiteral("net"), pass,
                  {{QStringLiteral("discoveryMs"), double(discoveryMs)}, {QStringLiteral("transfers"), results}});
}

} // namespace

// 依名稱執行自我測試
int runSelfTest(const AppOptions &options)
{
    if (options.selfTest == QLatin1String("screens"))
        return screensTest();
    if (options.selfTest == QLatin1String("uia"))
        return uiaTest();
    if (options.selfTest == QLatin1String("net"))
        return netTest();
    return report(options.selfTest, false, {{QStringLiteral("error"), QStringLiteral("沒有這個自我測試")}});
}
