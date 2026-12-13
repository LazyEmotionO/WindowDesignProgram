#ifndef PEERSERVICE_H
#define PEERSERVICE_H

#include "transferprotocol.h"

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPair>

class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;

struct PeerServiceOptions
{
    QString deviceName;
    QHostAddress bindAddress = QHostAddress::AnyIPv4;
    quint16 discoveryPort = 45454;
    quint16 tcpPort = 0; // 0 = any free port
    // Empty: broadcast on every IPv4 interface. Otherwise announce only to these
    // host:port pairs (used for manual IPs and for loopback tests).
    QList<QPair<QHostAddress, quint16>> discoveryTargets;
    QString receiveDir;
    int announceIntervalMs = 2000;
    int peerTimeoutMs = 7000;
    int connectTimeoutMs = 8000;    // no answer at all: usually a firewall on the other computer
    int sendIdleTimeoutMs = 20000;  // fail only after this long without progress, never for total time
};

struct PeerInfo
{
    QString id;
    QString name;
    QHostAddress address;
    quint16 tcpPort = 0;
    QDateTime lastSeen;
};

struct ReceivedItem
{
    TransferHeader header;
    QByteArray data;  // payload for text items
    QString filePath; // where file and image payloads were saved
    bool integrityOk = false;
    QHostAddress from;
};
Q_DECLARE_METATYPE(ReceivedItem)

// LAN peer-to-peer transfer: UDP announcements for discovery, one TCP connection
// per item, SHA-256 checked by the receiver which replies "OK" or "ERR".
class PeerService : public QObject
{
    Q_OBJECT

public:
    // IPv4 addresses of the adapters discovery broadcasts on (up, running, not loopback).
    // Two computers can find each other when these share a subnet, e.g. 192.168.1.x.
    static QStringList localIPv4Addresses();

    static constexpr qint64 kMaxPayloadBytes = 200LL * 1024 * 1024;

    explicit PeerService(PeerServiceOptions options, QObject *parent = nullptr);

    bool start(QString *error = nullptr);
    QString id() const { return m_id; }
    QString deviceName() const { return m_options.deviceName; }
    quint16 tcpPort() const;
    QList<PeerInfo> peers() const;

    // Sends one item. The outcome arrives through sendFinished() with the returned id.
    QString send(const QString &peerId, TransferHeader header, const QByteArray &payload);
    // `header` may carry provenance (source*, capturedAt); kind, name and mime are filled in here.
    QString sendFile(const QString &peerId, const QString &path, TransferHeader header = {});

signals:
    void peersChanged();
    void itemReceived(const ReceivedItem &item);
    void sendFinished(const QString &transferId, bool ok, qint64 bytes, qint64 elapsedMs, const QString &error);

private:
    QByteArray helloDatagram() const;
    void announce();
    void readDatagrams();
    void prunePeers();
    void acceptConnections();
    void readIncoming(QTcpSocket *socket);
    QString saveReceived(const QString &name, const QByteArray &data) const;
    void failLater(const QString &transferId, const QString &error);

    PeerServiceOptions m_options;
    QString m_id;
    QUdpSocket *m_udp = nullptr;
    QTcpServer *m_server = nullptr;
    QTimer *m_announceTimer = nullptr;
    QHash<QString, PeerInfo> m_peers;
    QHash<QTcpSocket *, FrameDecoder> m_incoming;
};

#endif // PEERSERVICE_H
