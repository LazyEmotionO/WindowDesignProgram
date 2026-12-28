// ============================================================================
// peerservice.cpp：區網探索與傳輸的實作
// ----------------------------------------------------------------------------
// 主要流程：
//   start()            → TCP 開始監聽、UDP 綁定探索埠、啟動定時廣播
//   announce()         → 每 2 秒送出 hello（每張網卡各送一次廣播）
//   readDatagrams()    → 收到別人的 hello，更新裝置清單
//   send()             → 連線 → 送標頭 → 分段送內容 → 等對方回覆 OK/ERR
//   readIncoming()     → 收資料 → SHA-256 檢查 → 存檔 → 回覆 → 發出 itemReceived()
// 逾時：連線階段 8 秒、傳送階段「20 秒沒有進度」，由同一個 watchdog 計時器處理。
// ============================================================================
#include "peerservice.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>

#include <memory>

// 匿名命名空間：只在本檔使用的常數與輔助函式
namespace {

const QString kAppTag = QStringLiteral("EdgeFlow");  // hello 封包的 "app" 欄位，用來過濾掉其他程式的廣播
constexpr qint64 kSendChunk = 256 * 1024;  // 每次交給 socket 的資料量（256 KB）

// 計算資料的 SHA-256，回傳十六進位字串（64 個字元）
QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// 把「IPv4 對應的 IPv6 位址」（例如 ::ffff:192.168.1.5）轉回一般的 IPv4 位址
QHostAddress plainIPv4(const QHostAddress &address)
{
    bool ok = false;
    const quint32 ipv4 = address.toIPv4Address(&ok);
    return ok ? QHostAddress(ipv4) : address;
}

} // namespace

// 建構子：建立 UDP socket、TCP 伺服器、廣播計時器，並連接訊號與槽。
// 這些物件都以 this 為 parent，PeerService 被刪除時會一起自動釋放。
PeerService::PeerService(PeerServiceOptions options, QObject *parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_udp(new QUdpSocket(this))
    , m_server(new QTcpServer(this))
    , m_announceTimer(new QTimer(this))
{
    // 沒有指定名稱時使用電腦名稱
    if (m_options.deviceName.isEmpty())
        m_options.deviceName = QSysInfo::machineHostName();
    // 收到 UDP 封包 → readDatagrams()；有新的 TCP 連線 → acceptConnections()
    connect(m_udp, &QUdpSocket::readyRead, this, &PeerService::readDatagrams);
    connect(m_server, &QTcpServer::newConnection, this, &PeerService::acceptConnections);
    // 計時器每次觸發：廣播 hello，並清掉太久沒消息的裝置
    connect(m_announceTimer, &QTimer::timeout, this, [this] {
        announce();
        prunePeers();
    });
}

// 啟動服務：先開 TCP 監聽，再綁定 UDP 探索埠，最後開始定時廣播
bool PeerService::start(QString *error)
{
    if (!m_server->listen(m_options.bindAddress, m_options.tcpPort)) {
        if (error)
            *error = QStringLiteral("TCP 監聽失敗：%1").arg(m_server->errorString());
        return false;
    }
    // ShareAddress：允許同一台電腦上的多個 EdgeFlow 共用探索埠（單機測試時需要）
    const auto mode = QAbstractSocket::ShareAddress | QAbstractSocket::ReuseAddressHint;
    if (!m_udp->bind(m_options.bindAddress, m_options.discoveryPort, mode)) {
        if (error)
            *error = QStringLiteral("UDP 探索埠 %1 綁定失敗：%2").arg(m_options.discoveryPort).arg(m_udp->errorString());
        m_server->close();
        return false;
    }
    // 開始定時廣播，並立刻先廣播一次，讓別台馬上就能看到
    m_announceTimer->start(m_options.announceIntervalMs);
    announce();
    return true;
}

// 實際使用的 TCP 埠（tcpPort 設為 0 時由系統分配）
quint16 PeerService::tcpPort() const
{
    return m_server->serverPort();
}

// 目前找到的裝置清單
QList<PeerInfo> PeerService::peers() const
{
    return m_peers.values();
}

// hello 封包：告訴別人「我是誰、名字、TCP 埠」
QByteArray PeerService::helloDatagram() const
{
    const QJsonObject hello{{QStringLiteral("app"), kAppTag},
                            {QStringLiteral("v"), 1},
                            {QStringLiteral("id"), m_id},
                            {QStringLiteral("name"), m_options.deviceName},
                            {QStringLiteral("tcp"), int(tcpPort())}};
    return QJsonDocument(hello).toJson(QJsonDocument::Compact);
}

namespace {
// 要拿來廣播的網卡：已啟用、正在運作、支援廣播，而且不是本機迴路（127.0.0.1）
bool isDiscoveryInterface(const QNetworkInterface &iface)
{
    const auto flags = iface.flags();
    return flags.testFlag(QNetworkInterface::IsUp) && flags.testFlag(QNetworkInterface::IsRunning)
           && flags.testFlag(QNetworkInterface::CanBroadcast) && !flags.testFlag(QNetworkInterface::IsLoopBack);
}
} // namespace

// 本機所有可廣播網卡的 IPv4 位址（顯示在介面上，方便確認兩台是否同網段）
QStringList PeerService::localIPv4Addresses()
{
    QStringList addresses;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        if (!isDiscoveryInterface(iface))
            continue;
        const auto entries = iface.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull())
                addresses.append(entry.ip().toString());
        }
    }
    return addresses;
}

// 送出 hello
void PeerService::announce()
{
    const QByteArray hello = helloDatagram();
    // 有指定目標（測試或手動 IP）：只送給這些目標
    if (!m_options.discoveryTargets.isEmpty()) {
        for (const auto &target : std::as_const(m_options.discoveryTargets))
            m_udp->writeDatagram(hello, target.first, target.second);
        return;
    }
    // 在每張網卡各送一次廣播：Windows 上送到 255.255.255.255 只會從其中一張網卡出去，
    // 有多張網卡（例如有線 + Wi-Fi + 虛擬網卡）時可能送錯地方，所以改送各網段的廣播位址
    QSet<QString> sent;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        if (!isDiscoveryInterface(iface))
            continue;
        const auto entries = iface.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.broadcast().isNull())
                continue;
            // 同一個廣播位址只送一次
            if (sent.contains(entry.broadcast().toString()))
                continue;
            sent.insert(entry.broadcast().toString());
            m_udp->writeDatagram(hello, entry.broadcast(), m_options.discoveryPort);
        }
    }
    // 一張可用的網卡都沒有時，退回送 255.255.255.255
    if (sent.isEmpty())
        m_udp->writeDatagram(hello, QHostAddress::Broadcast, m_options.discoveryPort);
}

// 讀取收到的 hello 封包，更新裝置清單
void PeerService::readDatagrams()
{
    bool changed = false;
    while (m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_udp->receiveDatagram();
        const QJsonObject hello = QJsonDocument::fromJson(datagram.data()).object();
        // 不是 EdgeFlow 的封包、或版本不符 → 忽略
        if (hello.value(QStringLiteral("app")).toString() != kAppTag || hello.value(QStringLiteral("v")).toInt() != 1)
            continue;
        const QString id = hello.value(QStringLiteral("id")).toString();
        const int port = hello.value(QStringLiteral("tcp")).toInt();
        // 忽略自己送出的廣播與不合法的埠號
        if (id.isEmpty() || id == m_id || port <= 0 || port > 65535)
            continue;

        // 對方的位址取自封包的來源位址（不相信封包內容裡寫的 IP）
        PeerInfo updated;
        updated.id = id;
        updated.name = hello.value(QStringLiteral("name")).toString();
        updated.address = plainIPv4(datagram.senderAddress());
        updated.tcpPort = quint16(port);
        updated.lastSeen = QDateTime::currentDateTimeUtc();

        // 新裝置，或名稱、位址、埠有變 → 稍後通知介面更新清單
        const auto it = m_peers.constFind(id);
        if (it == m_peers.constEnd() || it->address != updated.address || it->tcpPort != updated.tcpPort
            || it->name != updated.name)
            changed = true;
        m_peers.insert(id, updated);
    }
    if (changed)
        emit peersChanged();
}

// 移除 peerTimeoutMs 內都沒有再收到 hello 的裝置（對方關閉程式或離開網路）
void PeerService::prunePeers()
{
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addMSecs(-m_options.peerTimeoutMs);
    bool changed = false;
    for (auto it = m_peers.begin(); it != m_peers.end();) {
        if (it->lastSeen < cutoff) {
            it = m_peers.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed)
        emit peersChanged();
}

// 用 singleShot(0) 延到下一輪事件迴圈才發出失敗通知：
// 這樣 send() 會先把傳輸 ID 回傳給呼叫端，呼叫端才收得到對應的 sendFinished()
void PeerService::failLater(const QString &transferId, const QString &error)
{
    QTimer::singleShot(0, this, [this, transferId, error] { emit sendFinished(transferId, false, 0, 0, error); });
}

// 傳送一個項目（說明見 peerservice.h）
QString PeerService::send(const QString &peerId, TransferHeader header, const QByteArray &payload)
{
    const QString transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto peerIt = m_peers.constFind(peerId);
    // 先檢查：對方還在清單上、內容沒有超過上限
    if (peerIt == m_peers.constEnd()) {
        failLater(transferId, QStringLiteral("找不到裝置"));
        return transferId;
    }
    if (payload.size() > kMaxPayloadBytes) {
        failLater(transferId, QStringLiteral("超過單次傳送上限 200 MB"));
        return transferId;
    }

    // 補上標頭的大小、SHA-256 與傳送端資訊
    header.size = payload.size();
    header.sha256 = sha256Hex(payload);
    header.senderId = m_id;
    header.senderName = m_options.deviceName;

    // 這次傳輸專用的 socket。以下幾個狀態用 shared_ptr 包起來，
    // 讓多個 lambda（訊號處理函式）可以共用同一份資料
    auto *socket = new QTcpSocket(this);
    auto timer = std::make_shared<QElapsedTimer>();
    auto reply = std::make_shared<QByteArray>();
    auto done = std::make_shared<bool>(false);
    const qint64 bytes = payload.size();
    timer->start();

    // 結束傳輸（成功或失敗都走這裡）：done 確保只通知一次，然後關閉並稍後刪除 socket
    const auto finish = [this, socket, timer, done, transferId, bytes](bool ok, const QString &error) {
        if (*done)
            return;
        *done = true;
        emit sendFinished(transferId, ok, bytes, timer->elapsed(), error);
        socket->disconnectFromHost();
        socket->deleteLater();
    };

    // watchdog 計時器同時負責兩個階段：先是「連線逾時」，連上後變成「沒有進度逾時」。
    // 每當網路接受一段資料就重新計時，所以慢速網路只要一直有進度就不會被中斷。
    auto *watchdog = new QTimer(socket);
    watchdog->setSingleShot(true);
    const QString peerName = peerIt->name;
    connect(watchdog, &QTimer::timeout, socket, [this, socket, finish, peerName] {
        // 還沒連上 → 多半是對方離線或防火牆擋住；已連上 → 傳送停滯太久
        if (socket->state() != QAbstractSocket::ConnectedState)
            finish(false, QStringLiteral("連不上 %1（對方可能已離線，或防火牆擋住了 EdgeFlow）").arg(peerName));
        else
            finish(false, QStringLiteral("傳送逾時（%1 秒沒有進度）").arg(m_options.sendIdleTimeoutMs / 1000.0));
        socket->abort();
    });

    // 分段送出內容。Windows 會一次接受一大筆寫入，讓程式看不到真正的傳送進度；
    // 改成每次最多保持 2 段（512 KB）在 socket 裡等待，才有真實的進度回報（bytesWritten）。
    auto offset = std::make_shared<qint64>(0);
    const auto pump = [socket, payload, offset] {
        while (*offset < payload.size() && socket->bytesToWrite() < 2 * kSendChunk) {
            const qint64 n = qMin(kSendChunk, payload.size() - *offset);
            socket->write(payload.constData() + *offset, n);
            *offset += n;
        }
    };
    // 連上之後：計時器切換成「沒有進度」模式，送出封包標頭，開始分段送內容
    connect(socket, &QTcpSocket::connected, this, [this, socket, watchdog, header, pump] {
        watchdog->start(m_options.sendIdleTimeoutMs);
        socket->write(encodeFrameHeader(header));
        pump();
    });
    // 每送出一段：重新計時，並補上下一段
    connect(socket, &QTcpSocket::bytesWritten, watchdog, [this, watchdog, pump] {
        watchdog->start(m_options.sendIdleTimeoutMs);
        pump();
    });
    // 讀取對方的回覆，收到換行代表回覆完整："OK" 成功，否則是 "ERR 原因"
    connect(socket, &QTcpSocket::readyRead, this, [socket, reply, finish] {
        reply->append(socket->readAll());
        if (!reply->contains('\n'))
            return;
        const bool ok = reply->startsWith("OK");
        finish(ok, ok ? QString() : QString::fromUtf8(reply->trimmed()));
    });
    // 連線錯誤（例如被拒絕、中途斷線）
    connect(socket, &QTcpSocket::errorOccurred, this, [socket, finish](QAbstractSocket::SocketError) {
        finish(false, socket->errorString());
    });
    // 先以「連線逾時」開始計時，然後發起連線（非同步，結果透過上面的訊號通知）
    watchdog->start(m_options.connectTimeoutMs);
    socket->connectToHost(peerIt->address, peerIt->tcpPort);
    return transferId;
}

// 傳送檔案：檢查能否讀取與大小上限，填好種類、檔名、MIME 類型後交給 send()
QString PeerService::sendFile(const QString &peerId, const QString &path, TransferHeader header)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        const QString transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        failLater(transferId, QStringLiteral("無法讀取 %1：%2").arg(path, file.errorString()));
        return transferId;
    }
    if (file.size() > kMaxPayloadBytes) {
        const QString transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        failLater(transferId, QStringLiteral("超過單次傳送上限 200 MB"));
        return transferId;
    }
    header.kind = QStringLiteral("file");
    header.name = QFileInfo(path).fileName();
    header.mime = QMimeDatabase().mimeTypeForFile(path).name();
    return send(peerId, header, file.readAll());
}

// 有人連進來：替每條連線建立一個解碼器，並在資料到達時呼叫 readIncoming()
void PeerService::acceptConnections()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        m_incoming.insert(socket, FrameDecoder());
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { readIncoming(socket); });
        // 對方斷線：移除解碼器，並稍後刪除 socket（deleteLater 會等目前的事件處理完才刪）
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_incoming.remove(socket);
            socket->deleteLater();
        });
    }
}

// 處理某條連線收到的資料：解碼 → 檢查 → 存檔 → 回覆
void PeerService::readIncoming(QTcpSocket *socket)
{
    const auto it = m_incoming.find(socket);
    if (it == m_incoming.end())
        return;
    FrameDecoder &decoder = it.value();

    // 拒絕這次傳輸：回覆 "ERR 原因" 後斷線
    const auto reject = [this, socket](const QString &reason) {
        socket->write("ERR " + reason.toUtf8() + '\n');
        socket->disconnectFromHost();
        m_incoming.remove(socket);
    };

    // 把收到的資料餵給解碼器；格式錯誤就拒絕
    if (!decoder.feed(socket->readAll())) {
        reject(decoder.errorString());
        return;
    }
    // 標頭一到就先檢查大小，太大直接拒絕，不必等內容收完
    if (decoder.headerReady() && decoder.header().size > kMaxPayloadBytes) {
        reject(QStringLiteral("內容超過 200 MB 上限"));
        return;
    }
    // 內容還沒收完：等下一段資料
    if (!decoder.finished())
        return;

    // 內容收齊了：整理成 ReceivedItem，並比對 SHA-256（不分大小寫）
    ReceivedItem item;
    item.header = decoder.header();
    item.data = decoder.takePayload();
    item.from = plainIPv4(socket->peerAddress());
    item.integrityOk = sha256Hex(item.data).compare(item.header.sha256, Qt::CaseInsensitive) == 0;
    m_incoming.remove(socket);

    // 雜湊不符：內容在傳輸中損壞或被竄改 → 拒絕
    if (!item.integrityOk) {
        socket->write(QStringLiteral("ERR 內容檢查不符（SHA-256）\n").toUtf8());
        socket->disconnectFromHost();
        return;
    }
    // 檔案與圖片要先存檔，存不了也要告訴傳送端
    if (item.header.kind == QLatin1String("file") || item.header.kind == QLatin1String("image")) {
        item.filePath = saveReceived(item.header.name, item.data);
        if (item.filePath.isEmpty()) {
            socket->write(QStringLiteral("ERR 接收端無法存檔\n").toUtf8());
            socket->disconnectFromHost();
            return;
        }
    }
    // 一切正常：回覆 OK，並通知介面收到了東西
    socket->write("OK\n");
    socket->disconnectFromHost();
    emit itemReceived(item);
}

// 把收到的檔案存到接收資料夾，回傳存檔路徑；失敗回傳空字串
QString PeerService::saveReceived(const QString &name, const QByteArray &data) const
{
    QDir dir(m_options.receiveDir.isEmpty() ? QDir::tempPath() + QStringLiteral("/EdgeFlow") : m_options.receiveDir);
    if (!dir.mkpath(QStringLiteral(".")))
        return {};

    // 絕不信任網路傳來的路徑：只保留檔名，並把 Windows 檔名不允許的字元換成 "_"。
    // 這樣對方就算送來 "..\..\Windows\x.exe" 這種名稱，也只會存成接收資料夾裡的 "x.exe"
    // （防止「路徑穿越」攻擊）。
    QString safeName = QFileInfo(name).fileName();
    safeName.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])")), QStringLiteral("_"));
    if (safeName.isEmpty() || safeName == QLatin1String(".") || safeName == QLatin1String(".."))
        safeName = QStringLiteral("received.bin");

    // 已經有同名檔案時改名成「名稱 (2).副檔名」，不覆蓋舊檔
    const QFileInfo info(safeName);
    QString candidate = dir.filePath(safeName);
    for (int n = 2; QFile::exists(candidate); ++n) {
        const QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
        candidate = dir.filePath(QStringLiteral("%1 (%2)%3").arg(info.completeBaseName()).arg(n).arg(suffix));
    }
    QFile file(candidate);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        return {};
    return candidate;
}
