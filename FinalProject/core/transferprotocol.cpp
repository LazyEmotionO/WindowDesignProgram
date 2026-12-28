// ============================================================================
// transferprotocol.cpp：封包編碼與逐步解碼的實作
// ----------------------------------------------------------------------------
// 封包格式見 transferprotocol.h。
// FrameDecoder 是一個簡單的狀態機：
//   狀態 1（標頭未完成）：把資料累積在 m_buffer，直到「標記 + 長度 + JSON」都到齊
//   狀態 2（標頭已完成）：之後收到的資料全部當成內容，交給 acceptPayload()
// ============================================================================
#include "transferprotocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

// 匿名命名空間：只在本檔使用的常數
namespace {
const QByteArray kMagic("EDGF");  // 封包開頭的 4 個字元，用來確認這是 EdgeFlow 的封包
constexpr int kPrefixBytes = 8;  // 標記 4 位元組 + 標頭長度 4 位元組
} // namespace

// 編碼封包前段（說明見 transferprotocol.h）
QByteArray encodeFrameHeader(const TransferHeader &header)
{
    // 1. 基本欄位放進 JSON 物件；"v" 是協定版本（目前為 1）
    QJsonObject object{
        {QStringLiteral("v"), 1},
        {QStringLiteral("kind"), header.kind},
        {QStringLiteral("name"), header.name},
        {QStringLiteral("mime"), header.mime},
        {QStringLiteral("size"), double(header.size)},
        {QStringLiteral("sha256"), header.sha256},
        {QStringLiteral("senderId"), header.senderId},
        {QStringLiteral("senderName"), header.senderName},
    };
    // 2. 有出處資訊才加入 "source" 物件；沒有就不放，讓標頭保持精簡
    if (!header.sourceTitle.isEmpty() || !header.sourceProcess.isEmpty() || !header.sourceUrl.isEmpty()
        || !header.capturedAt.isEmpty()) {
        object.insert(QStringLiteral("source"), QJsonObject{
                                                    {QStringLiteral("windowTitle"), header.sourceTitle},
                                                    {QStringLiteral("processName"), header.sourceProcess},
                                                    {QStringLiteral("url"), header.sourceUrl},
                                                    {QStringLiteral("urlMethod"), header.sourceUrlMethod},
                                                    {QStringLiteral("capturedAt"), header.capturedAt},
                                                });
    }
    // 3. 轉成緊湊格式的 JSON 文字（不含多餘空白與換行）
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    // 4. 組出封包前段："EDGF" + 長度（4 位元組，大端序）+ JSON
    QByteArray frame = kMagic;
    char length[4];
    qToBigEndian<quint32>(quint32(json.size()), length);
    frame.append(length, 4);
    frame.append(json);
    return frame;
}

// 餵入新收到的位元組（說明見 transferprotocol.h）
bool FrameDecoder::feed(const QByteArray &data)
{
    // 已經失敗過就不再處理
    if (!m_error.isEmpty())
        return false;
    // 標頭已經解析完：之後收到的都是內容
    if (m_headerReady)
        return acceptPayload(data);

    // 標頭還沒收齊：先累積起來，至少要等前 8 個位元組（標記 + 長度）到齊
    m_buffer.append(data);
    if (m_buffer.size() < kPrefixBytes)
        return true;
    // 開頭不是 "EDGF" → 不是 EdgeFlow 的封包
    if (!m_buffer.startsWith(kMagic))
        return fail(QStringLiteral("不是 EdgeFlow 的封包"));
    // 第 5～8 個位元組是標頭 JSON 的長度（大端序），長度過大直接拒絕
    const quint32 length = qFromBigEndian<quint32>(m_buffer.constData() + 4);
    if (length > kMaxHeaderBytes)
        return fail(QStringLiteral("標頭過大"));
    // JSON 還沒收完整：先回傳，等下一段資料
    if (m_buffer.size() < kPrefixBytes + qsizetype(length))
        return true;

    // 解析標頭 JSON，並檢查協定版本
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(m_buffer.mid(kPrefixBytes, length), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("標頭 JSON 格式錯誤"));
    const QJsonObject object = doc.object();
    if (object.value(QStringLiteral("v")).toInt() != 1)
        return fail(QStringLiteral("不支援的協定版本"));

    // 逐一取出欄位；缺少的欄位會得到空字串（size 缺少時為 -1）
    m_header.kind = object.value(QStringLiteral("kind")).toString();
    m_header.name = object.value(QStringLiteral("name")).toString();
    m_header.mime = object.value(QStringLiteral("mime")).toString();
    m_header.size = object.value(QStringLiteral("size")).toInteger(-1);
    m_header.sha256 = object.value(QStringLiteral("sha256")).toString();
    m_header.senderId = object.value(QStringLiteral("senderId")).toString();
    m_header.senderName = object.value(QStringLiteral("senderName")).toString();
    // 出處欄位放在 "source" 物件裡；舊版沒有這個物件，取出來都是空字串
    const QJsonObject source = object.value(QStringLiteral("source")).toObject();
    m_header.sourceTitle = source.value(QStringLiteral("windowTitle")).toString();
    m_header.sourceProcess = source.value(QStringLiteral("processName")).toString();
    m_header.sourceUrl = source.value(QStringLiteral("url")).toString();
    m_header.sourceUrlMethod = source.value(QStringLiteral("urlMethod")).toString();
    m_header.capturedAt = source.value(QStringLiteral("capturedAt")).toString();
    if (m_header.size < 0)
        return fail(QStringLiteral("內容大小不正確"));

    // 標頭完成。同一段資料中如果標頭後面已經跟著內容，直接交給 acceptPayload()
    m_headerReady = true;
    const QByteArray rest = m_buffer.mid(kPrefixBytes + length);
    m_buffer.clear();
    return rest.isEmpty() || acceptPayload(rest);
}

// 把累積的內容交給呼叫端並清空內部緩衝區（用 swap 交換，不必複製資料）
QByteArray FrameDecoder::takePayload()
{
    QByteArray out;
    out.swap(m_payload);
    return out;
}

// 接收內容：累計數量不能超過標頭宣告的 size，超過代表對方送錯或資料被竄改
bool FrameDecoder::acceptPayload(const QByteArray &data)
{
    if (data.size() > m_header.size - m_payloadReceived)
        return fail(QStringLiteral("收到的資料比宣告的多"));
    m_payload.append(data);
    m_payloadReceived += data.size();
    return true;
}

// 記錄錯誤並回傳 false，讓呼叫端可以直接寫成 return fail(...)
bool FrameDecoder::fail(const QString &reason)
{
    m_error = reason;
    return false;
}
