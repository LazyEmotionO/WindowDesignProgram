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

namespace {

const QString kAppTag = QStringLiteral("EdgeFlow");
constexpr qint64 kSendChunk = 256 * 1024; // bytes handed to the socket at a time

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QHostAddress plainIPv4(const QHostAddress &address)
{
    bool ok = false;
    const quint32 ipv4 = address.toIPv4Address(&ok);
    return ok ? QHostAddress(ipv4) : address;
}

} // namespace

PeerService::PeerService(PeerServiceOptions options, QObject *parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_udp(new QUdpSocket(this))
    , m_server(new QTcpServer(this))
    , m_announceTimer(new QTimer(this))
{
    if (m_options.deviceName.isEmpty())
        m_options.deviceName = QSysInfo::machineHostName();
    connect(m_udp, &QUdpSocket::readyRead, this, &PeerService::readDatagrams);
    connect(m_server, &QTcpServer::newConnection, this, &PeerService::acceptConnections);
    connect(m_announceTimer, &QTimer::timeout, this, [this] {
        announce();
        prunePeers();
    });
}

bool PeerService::start(QString *error)
{
    if (!m_server->listen(m_options.bindAddress, m_options.tcpPort)) {
        if (error)
            *error = QStringLiteral("TCP 監聽失敗：%1").arg(m_server->errorString());
        return false;
    }
    const auto mode = QAbstractSocket::ShareAddress | QAbstractSocket::ReuseAddressHint;
    if (!m_udp->bind(m_options.bindAddress, m_options.discoveryPort, mode)) {
        if (error)
            *error = QStringLiteral("UDP 探索埠 %1 綁定失敗：%2").arg(m_options.discoveryPort).arg(m_udp->errorString());
        m_server->close();
        return false;
    }
    m_announceTimer->start(m_options.announceIntervalMs);
    announce();
    return true;
}

quint16 PeerService::tcpPort() const
{
    return m_server->serverPort();
}

QList<PeerInfo> PeerService::peers() const
{
    return m_peers.values();
}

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
bool isDiscoveryInterface(const QNetworkInterface &iface)
{
    const auto flags = iface.flags();
    return flags.testFlag(QNetworkInterface::IsUp) && flags.testFlag(QNetworkInterface::IsRunning)
           && flags.testFlag(QNetworkInterface::CanBroadcast) && !flags.testFlag(QNetworkInterface::IsLoopBack);
}
} // namespace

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

void PeerService::announce()
{
    const QByteArray hello = helloDatagram();
    if (!m_options.discoveryTargets.isEmpty()) {
        for (const auto &target : std::as_const(m_options.discoveryTargets))
            m_udp->writeDatagram(hello, target.first, target.second);
        return;
    }
    // Broadcast on each interface: 255.255.255.255 only leaves through one adapter on Windows.
    QSet<QString> sent;
    const auto interfaces = QNetworkInterface::allInterfaces();
    for (const QNetworkInterface &iface : interfaces) {
        if (!isDiscoveryInterface(iface))
            continue;
        const auto entries = iface.addressEntries();
        for (const QNetworkAddressEntry &entry : entries) {
            if (entry.ip().protocol() != QAbstractSocket::IPv4Protocol || entry.broadcast().isNull())
                continue;
            if (sent.contains(entry.broadcast().toString()))
                continue;
            sent.insert(entry.broadcast().toString());
            m_udp->writeDatagram(hello, entry.broadcast(), m_options.discoveryPort);
        }
    }
    if (sent.isEmpty())
        m_udp->writeDatagram(hello, QHostAddress::Broadcast, m_options.discoveryPort);
}

void PeerService::readDatagrams()
{
    bool changed = false;
    while (m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_udp->receiveDatagram();
        const QJsonObject hello = QJsonDocument::fromJson(datagram.data()).object();
        if (hello.value(QStringLiteral("app")).toString() != kAppTag || hello.value(QStringLiteral("v")).toInt() != 1)
            continue;
        const QString id = hello.value(QStringLiteral("id")).toString();
        const int port = hello.value(QStringLiteral("tcp")).toInt();
        if (id.isEmpty() || id == m_id || port <= 0 || port > 65535)
            continue;

        PeerInfo updated;
        updated.id = id;
        updated.name = hello.value(QStringLiteral("name")).toString();
        updated.address = plainIPv4(datagram.senderAddress());
        updated.tcpPort = quint16(port);
        updated.lastSeen = QDateTime::currentDateTimeUtc();

        const auto it = m_peers.constFind(id);
        if (it == m_peers.constEnd() || it->address != updated.address || it->tcpPort != updated.tcpPort
            || it->name != updated.name)
            changed = true;
        m_peers.insert(id, updated);
    }
    if (changed)
        emit peersChanged();
}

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

void PeerService::failLater(const QString &transferId, const QString &error)
{
    QTimer::singleShot(0, this, [this, transferId, error] { emit sendFinished(transferId, false, 0, 0, error); });
}

QString PeerService::send(const QString &peerId, TransferHeader header, const QByteArray &payload)
{
    const QString transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto peerIt = m_peers.constFind(peerId);
    if (peerIt == m_peers.constEnd()) {
        failLater(transferId, QStringLiteral("找不到裝置"));
        return transferId;
    }
    if (payload.size() > kMaxPayloadBytes) {
        failLater(transferId, QStringLiteral("超過單次傳送上限 200 MB"));
        return transferId;
    }

    header.size = payload.size();
    header.sha256 = sha256Hex(payload);
    header.senderId = m_id;
    header.senderName = m_options.deviceName;

    auto *socket = new QTcpSocket(this);
    auto timer = std::make_shared<QElapsedTimer>();
    auto reply = std::make_shared<QByteArray>();
    auto done = std::make_shared<bool>(false);
    const qint64 bytes = payload.size();
    timer->start();

    const auto finish = [this, socket, timer, done, transferId, bytes](bool ok, const QString &error) {
        if (*done)
            return;
        *done = true;
        emit sendFinished(transferId, ok, bytes, timer->elapsed(), error);
        socket->disconnectFromHost();
        socket->deleteLater();
    };

    // One timer for both phases: first the connection attempt, then "no progress".
    // Each chunk the network accepts restarts it, so a slow link is never cut off.
    auto *watchdog = new QTimer(socket);
    watchdog->setSingleShot(true);
    const QString peerName = peerIt->name;
    connect(watchdog, &QTimer::timeout, socket, [this, socket, finish, peerName] {
        if (socket->state() != QAbstractSocket::ConnectedState)
            finish(false, QStringLiteral("連不上 %1（對方可能已離線，或防火牆擋住了 EdgeFlow）").arg(peerName));
        else
            finish(false, QStringLiteral("傳送逾時（%1 秒沒有進度）").arg(m_options.sendIdleTimeoutMs / 1000.0));
        socket->abort();
    });

    // Feed the payload in chunks. Windows accepts one large write at once, which would
    // hide all progress from the watchdog; small chunks give real backpressure.
    auto offset = std::make_shared<qint64>(0);
    const auto pump = [socket, payload, offset] {
        while (*offset < payload.size() && socket->bytesToWrite() < 2 * kSendChunk) {
            const qint64 n = qMin(kSendChunk, payload.size() - *offset);
            socket->write(payload.constData() + *offset, n);
            *offset += n;
        }
    };
    connect(socket, &QTcpSocket::connected, this, [this, socket, watchdog, header, pump] {
        watchdog->start(m_options.sendIdleTimeoutMs);
        socket->write(encodeFrameHeader(header));
        pump();
    });
    connect(socket, &QTcpSocket::bytesWritten, watchdog, [this, watchdog, pump] {
        watchdog->start(m_options.sendIdleTimeoutMs);
        pump();
    });
    connect(socket, &QTcpSocket::readyRead, this, [socket, reply, finish] {
        reply->append(socket->readAll());
        if (!reply->contains('\n'))
            return;
        const bool ok = reply->startsWith("OK");
        finish(ok, ok ? QString() : QString::fromUtf8(reply->trimmed()));
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [socket, finish](QAbstractSocket::SocketError) {
        finish(false, socket->errorString());
    });
    watchdog->start(m_options.connectTimeoutMs);
    socket->connectToHost(peerIt->address, peerIt->tcpPort);
    return transferId;
}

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

void PeerService::acceptConnections()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        m_incoming.insert(socket, FrameDecoder());
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { readIncoming(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_incoming.remove(socket);
            socket->deleteLater();
        });
    }
}

void PeerService::readIncoming(QTcpSocket *socket)
{
    const auto it = m_incoming.find(socket);
    if (it == m_incoming.end())
        return;
    FrameDecoder &decoder = it.value();

    const auto reject = [this, socket](const QString &reason) {
        socket->write("ERR " + reason.toUtf8() + '\n');
        socket->disconnectFromHost();
        m_incoming.remove(socket);
    };

    if (!decoder.feed(socket->readAll())) {
        reject(decoder.errorString());
        return;
    }
    if (decoder.headerReady() && decoder.header().size > kMaxPayloadBytes) {
        reject(QStringLiteral("payload too large"));
        return;
    }
    if (!decoder.finished())
        return;

    ReceivedItem item;
    item.header = decoder.header();
    item.data = decoder.takePayload();
    item.from = plainIPv4(socket->peerAddress());
    item.integrityOk = sha256Hex(item.data).compare(item.header.sha256, Qt::CaseInsensitive) == 0;
    m_incoming.remove(socket);

    if (!item.integrityOk) {
        socket->write("ERR checksum mismatch\n");
        socket->disconnectFromHost();
        return;
    }
    if (item.header.kind == QLatin1String("file") || item.header.kind == QLatin1String("image")) {
        item.filePath = saveReceived(item.header.name, item.data);
        if (item.filePath.isEmpty()) {
            socket->write("ERR cannot save file\n");
            socket->disconnectFromHost();
            return;
        }
    }
    socket->write("OK\n");
    socket->disconnectFromHost();
    emit itemReceived(item);
}

QString PeerService::saveReceived(const QString &name, const QByteArray &data) const
{
    QDir dir(m_options.receiveDir.isEmpty() ? QDir::tempPath() + QStringLiteral("/EdgeFlow") : m_options.receiveDir);
    if (!dir.mkpath(QStringLiteral(".")))
        return {};

    // Never trust a path from the network: keep only the file name.
    QString safeName = QFileInfo(name).fileName();
    safeName.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x00-\x1f])")), QStringLiteral("_"));
    if (safeName.isEmpty() || safeName == QLatin1String(".") || safeName == QLatin1String(".."))
        safeName = QStringLiteral("received.bin");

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
