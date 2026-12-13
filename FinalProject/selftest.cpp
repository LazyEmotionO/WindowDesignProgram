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

namespace {

QJsonArray rectJson(const QRect &r)
{
    return QJsonArray{r.x(), r.y(), r.width(), r.height()};
}

// Runs the event loop (no sleeping, so sockets are serviced at full speed) until
// the condition holds or the timeout expires.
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

void pump(int ms)
{
    waitUntil([] { return false; }, ms);
}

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

bool isMouseTransparent(const QWidget &widget)
{
    const LONG_PTR style = GetWindowLongPtrW(reinterpret_cast<HWND>(widget.winId()), GWL_EXSTYLE);
    return (style & WS_EX_TRANSPARENT) && (style & WS_EX_LAYERED);
}

// ---------------------------------------------------------------- screens

int screensTest()
{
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
        const QRect actual = nativeWindowRect(quintptr(strip->winId()));
        const bool idleTransparent = isMouseTransparent(*strip);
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

// ---------------------------------------------------------------- UI Automation

int uiaTest()
{
    const QString expected = QStringLiteral("https://example.com/edgeflow-uia-test");
    QWidget window;
    window.setWindowTitle(QStringLiteral("EdgeFlow UIA self test"));
    window.resize(440, 80);
    auto *edit = new QLineEdit(expected, &window);
    edit->setGeometry(10, 20, 420, 30);
    window.show();
    pump(500);

    auto future = QtConcurrent::run(readFirstEditValue, quintptr(window.winId()));
    waitUntil([&future] { return future.isFinished(); }, 10000);
    const UiaReadResult result = future.isFinished() ? future.result() : UiaReadResult{};
    const bool pass = result.value == expected;
    return report(QStringLiteral("uia"), pass,
                  {{QStringLiteral("value"), result.value},
                   {QStringLiteral("error"), result.error},
                   {QStringLiteral("elapsedMs"), result.elapsedMs}});
}

// ---------------------------------------------------------------- LAN transfer

int netTest()
{
    QTemporaryDir dir;
    const auto options = [&dir](const QString &name, quint16 port, quint16 target) {
        PeerServiceOptions o;
        o.deviceName = name;
        o.bindAddress = QHostAddress::LocalHost; // loopback: no firewall prompt during the test
        o.discoveryPort = port;
        o.discoveryTargets = {{QHostAddress::LocalHost, target}};
        o.receiveDir = dir.filePath(name);
        o.announceIntervalMs = 250;
        return o;
    };
    PeerService sender(options(QStringLiteral("sender"), 45631, 45632));
    PeerService receiver(options(QStringLiteral("receiver"), 45632, 45631));
    QString error;
    if (!sender.start(&error) || !receiver.start(&error))
        return report(QStringLiteral("net"), false, {{QStringLiteral("error"), error}});

    QElapsedTimer discovery;
    discovery.start();
    if (!waitUntil([&] { return !sender.peers().isEmpty() && !receiver.peers().isEmpty(); }, 5000))
        return report(QStringLiteral("net"), false, {{QStringLiteral("error"), QStringLiteral("peers not discovered")}});
    const qint64 discoveryMs = discovery.elapsed();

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

int runSelfTest(const AppOptions &options)
{
    if (options.selfTest == QLatin1String("screens"))
        return screensTest();
    if (options.selfTest == QLatin1String("uia"))
        return uiaTest();
    if (options.selfTest == QLatin1String("net"))
        return netTest();
    return report(options.selfTest, false, {{QStringLiteral("error"), QStringLiteral("unknown self test")}});
}
