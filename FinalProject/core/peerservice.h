// ============================================================================
// peerservice.h：區網裝置探索與點對點傳輸
// ----------------------------------------------------------------------------
// 探索（UDP）：每 2 秒在每張網卡上廣播一個「hello」封包，內容是
//              {"app":"EdgeFlow","v":1,"id":…,"name":…,"tcp":傳輸埠}；
//              收到別台的 hello 就加進裝置清單，7 秒沒消息就移除。
// 傳送（TCP）：一個項目開一條 TCP 連線，送出 transferprotocol.h 定義的封包，
//              內容分成 256 KB 一段送出。
// 接收：用 FrameDecoder 收資料 → 檢查 SHA-256 → 檔案存到接收資料夾
//       → 回覆 "OK" 或 "ERR 原因"。
// 所屬層級：核心層（只用 Qt Network，可在本機 127.0.0.1 上做單元測試）
// ============================================================================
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

// 前置宣告：標頭檔只用到指標，完整定義在 .cpp 才 include，可以加快編譯
class QTcpServer;
class QTcpSocket;
class QTimer;
class QUdpSocket;

// PeerService 的設定值（預設值就是一般使用時的設定）
struct PeerServiceOptions
{
    QString deviceName;  // 在其他電腦清單上顯示的名稱；空字串時使用電腦名稱
    QHostAddress bindAddress = QHostAddress::AnyIPv4;  // 綁定的位址：AnyIPv4 = 所有網卡；測試時可用 127.0.0.1
    quint16 discoveryPort = 45454;  // UDP 探索埠（兩台電腦必須相同）
    quint16 tcpPort = 0;  // TCP 傳輸埠；0 表示由系統自動挑一個空的埠，實際埠號會寫在 hello 裡
    // 空清單：在每張 IPv4 網卡上廣播。
    // 有內容：只送給這些「主機:埠」（手動指定 IP 或本機測試時使用）。
    QList<QPair<QHostAddress, quint16>> discoveryTargets;
    QString receiveDir;  // 收到的檔案要存到哪個資料夾
    int announceIntervalMs = 2000;  // 每隔多久廣播一次 hello（毫秒）
    int peerTimeoutMs = 7000;  // 多久沒收到某台的 hello 就把它移出清單（毫秒）
    int connectTimeoutMs = 8000;  // 連線多久沒有回應就放棄（通常是對方防火牆擋住）
    int sendIdleTimeoutMs = 20000;  // 傳送中多久「完全沒有進度」才判定逾時；只看進度，不限制總時間
};

// 清單上的一台裝置
struct PeerInfo
{
    QString id;  // 裝置的唯一 ID（對方每次啟動時隨機產生）
    QString name;  // 裝置名稱
    QHostAddress address;  // IP 位址（從 hello 封包的來源位址得知）
    quint16 tcpPort = 0;  // 對方的 TCP 傳輸埠
    QDateTime lastSeen;  // 最後一次收到 hello 的時間（UTC）
};

// 收到的一個項目
struct ReceivedItem
{
    TransferHeader header;  // 標頭（種類、檔名、出處……）
    QByteArray data;  // 內容的原始位元組（文字就是 UTF-8 文字）
    QString filePath;  // 檔案與圖片存檔後的路徑
    bool integrityOk = false;  // SHA-256 是否相符（內容完整正確）
    QHostAddress from;  // 傳送端的 IP 位址
};
// 讓 ReceivedItem 可以透過訊號傳遞、放進 QVariant
Q_DECLARE_METATYPE(ReceivedItem)

// 區網點對點傳輸服務。
// 用法：建立 → start() → 監聽 peersChanged() 取得裝置清單 → send() / sendFile() 傳送；
// 收到東西時發出 itemReceived()，每次傳送結束（成功或失敗）發出 sendFinished()。
class PeerService : public QObject
{
    Q_OBJECT

public:
    // 本機用來廣播的網卡 IPv4 位址（已啟用、正在運作、不是 127.0.0.1）。
    // 兩台電腦的位址在同一個網段（例如都是 192.168.1.x）時才找得到彼此。
    static QStringList localIPv4Addresses();

    // 單次傳送的內容上限：200 MB（接收端會整個讀進記憶體，所以需要上限）
    static constexpr qint64 kMaxPayloadBytes = 200LL * 1024 * 1024;

    explicit PeerService(PeerServiceOptions options, QObject *parent = nullptr);

    bool start(QString *error = nullptr);  // 開始監聽 TCP 並綁定 UDP 探索埠；失敗時回傳 false，error 寫入原因
    QString id() const { return m_id; }  // 本機的唯一 ID
    QString deviceName() const { return m_options.deviceName; }  // 本機的裝置名稱
    quint16 tcpPort() const;  // 實際使用的 TCP 埠
    QList<PeerInfo> peers() const;  // 目前找到的裝置

    // 傳送一個項目。函式會馬上回傳一個傳輸 ID；
    // 結果之後透過 sendFinished(傳輸 ID, 是否成功, …) 通知。
    QString send(const QString &peerId, TransferHeader header, const QByteArray &payload);
    // 傳送檔案：讀取 path 的內容後呼叫 send()。
    // header 可以事先帶入出處（source*、capturedAt），kind、name、mime 會在這裡填好。
    QString sendFile(const QString &peerId, const QString &path, TransferHeader header = {});

signals:
    void peersChanged();  // 裝置清單有變動（新增、移除、名稱或位址改變）
    void itemReceived(const ReceivedItem &item);  // 收到一個項目（已通過 SHA-256 檢查）
    void sendFinished(const QString &transferId, bool ok, qint64 bytes, qint64 elapsedMs, const QString &error);  // 一次傳送結束：ok 是否成功、bytes 大小、elapsedMs 花費時間、error 失敗原因

private:
    QByteArray helloDatagram() const;  // 產生 hello 廣播的內容
    void announce();  // 送出 hello（廣播或送給指定目標）
    void readDatagrams();  // 讀取收到的 hello，更新裝置清單
    void prunePeers();  // 移除太久沒消息的裝置
    void acceptConnections();  // 接受新的 TCP 連線（有人要傳東西過來）
    void readIncoming(QTcpSocket *socket);  // 讀取某條連線收到的資料並解碼
    QString saveReceived(const QString &name, const QByteArray &data) const;  // 把收到的檔案安全地存到接收資料夾
    void failLater(const QString &transferId, const QString &error);  // 稍後（下一輪事件迴圈）發出失敗的 sendFinished()

    PeerServiceOptions m_options;  // 設定值
    QString m_id;  // 本機唯一 ID（UUID）
    QUdpSocket *m_udp = nullptr;  // 探索用的 UDP socket
    QTcpServer *m_server = nullptr;  // 接收用的 TCP 伺服器
    QTimer *m_announceTimer = nullptr;  // 定時廣播 hello 的計時器
    QHash<QString, PeerInfo> m_peers;  // 找到的裝置：ID → 裝置資訊
    QHash<QTcpSocket *, FrameDecoder> m_incoming;  // 每條接收中的連線各有一個解碼器
};

#endif // PEERSERVICE_H
