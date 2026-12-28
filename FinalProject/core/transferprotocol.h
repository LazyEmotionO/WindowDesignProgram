// ============================================================================
// transferprotocol.h：區網傳輸的封包格式
// ----------------------------------------------------------------------------
// 一次傳輸 = 一條 TCP 連線 = 一個封包，格式如下：
//     "EDGF"（4 位元組標記）
//   | 標頭長度（4 位元組，uint32，big-endian 大端序）
//   | 標頭 JSON（UTF-8，記錄種類、檔名、大小、SHA-256、傳送端、出處）
//   | 內容（size 個位元組）
// 接收端檢查 SHA-256 後回覆 "OK\n"，失敗則回覆 "ERR 原因\n"。
// 本檔定義標頭結構 TransferHeader、編碼函式 encodeFrameHeader()，
// 以及能一段一段接收資料的解碼器 FrameDecoder。
// 所屬層級：核心層（可單元測試）
// ============================================================================
#ifndef TRANSFERPROTOCOL_H
#define TRANSFERPROTOCOL_H

#include <QByteArray>
#include <QString>

// 傳輸標頭：描述這次要傳的內容。編碼時會轉成 JSON 放在封包前段。
struct TransferHeader
{
    QString kind;  // 內容種類："text"、"image" 或 "file"
    QString name;  // 檔名（檔案與圖片才有）
    QString mime;  // MIME 類型，例如 text/plain、image/png
    qint64 size = 0;  // 內容的位元組數
    QString sha256;  // 內容的 SHA-256 雜湊值（十六進位字串），接收端用來確認內容完全正確
    QString senderId;  // 傳送端的唯一 ID（每次啟動時隨機產生）
    QString senderName;  // 傳送端的裝置名稱，接收端顯示在「傳送自」

    // 以下是「出處」欄位：記錄內容原本在哪裡擷取，讓接收端也能顯示出處。
    // 這些欄位是後來加入的；舊版 EdgeFlow 的標頭沒有它們，解碼後會是空字串（相容舊版）。
    QString sourceTitle;  // 擷取時前景視窗的標題
    QString sourceProcess;  // 擷取時前景視窗的程式名稱，例如 chrome.exe
    QString sourceUrl;  // 來源網址（沒有時為空字串）
    QString sourceUrlMethod;  // 網址的取得方式："cf_html"、"uia"、"link" 或空字串
    QString capturedAt;  // 擷取時間，ISO 8601 格式（擷取那台電腦的當地時間）
};

// 把標頭編碼成封包的前段："EDGF" + 4 位元組長度 + 標頭 JSON。
// 內容（payload）由呼叫端接在後面另外送出。
QByteArray encodeFrameHeader(const TransferHeader &header);

// 逐步解碼器：網路資料是一段一段到達的（可能一次只到幾個位元組，
// 也可能一次收到標頭加一大段內容），每收到一段就呼叫 feed()。
// 它會先湊齊標頭並解析 JSON，之後收到的位元組都當成內容累積起來。
class FrameDecoder
{
public:
    // 標頭 JSON 的長度上限（64 KB），避免錯誤或惡意的長度欄位讓程式配置大量記憶體
    static constexpr quint32 kMaxHeaderBytes = 64 * 1024;

    // 餵入新收到的位元組。格式錯誤時回傳 false，原因可由 errorString() 取得；
    // 失敗之後再呼叫也一律回傳 false。
    bool feed(const QByteArray &data);

    bool headerReady() const { return m_headerReady; }  // 標頭是否已完整解析
    const TransferHeader &header() const { return m_header; }  // 解析出的標頭（headerReady() 為 true 之後才有意義）
    QByteArray takePayload();  // 取出上次呼叫之後累積的內容位元組（取出後內部清空）
    qint64 payloadReceived() const { return m_payloadReceived; }  // 目前累計收到的內容位元組數
    bool finished() const { return m_headerReady && m_payloadReceived == m_header.size; }  // 標頭與內容都收齊了（收到的位元組數等於標頭宣告的 size）
    QString errorString() const { return m_error; }  // 格式錯誤的原因

private:
    bool acceptPayload(const QByteArray &data);  // 接收內容位元組；超過宣告的大小就視為錯誤
    bool fail(const QString &reason);  // 記錄錯誤原因並回傳 false

    QByteArray m_buffer;  // 標頭收齊之前，暫存已收到的位元組
    QByteArray m_payload;  // 已收到、尚未被 takePayload() 取走的內容
    TransferHeader m_header;  // 解析出的標頭
    bool m_headerReady = false;  // 標頭是否已解析完成
    qint64 m_payloadReceived = 0;  // 累計收到的內容位元組數
    QString m_error;  // 錯誤原因；非空字串代表解碼已經失敗
};

#endif // TRANSFERPROTOCOL_H
