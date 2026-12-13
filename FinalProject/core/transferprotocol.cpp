#include "transferprotocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

namespace {
const QByteArray kMagic("EDGF");
constexpr int kPrefixBytes = 8; // magic + length
} // namespace

QByteArray encodeFrameHeader(const TransferHeader &header)
{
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
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    QByteArray frame = kMagic;
    char length[4];
    qToBigEndian<quint32>(quint32(json.size()), length);
    frame.append(length, 4);
    frame.append(json);
    return frame;
}

bool FrameDecoder::feed(const QByteArray &data)
{
    if (!m_error.isEmpty())
        return false;
    if (m_headerReady)
        return acceptPayload(data);

    m_buffer.append(data);
    if (m_buffer.size() < kPrefixBytes)
        return true;
    if (!m_buffer.startsWith(kMagic))
        return fail(QStringLiteral("bad magic"));
    const quint32 length = qFromBigEndian<quint32>(m_buffer.constData() + 4);
    if (length > kMaxHeaderBytes)
        return fail(QStringLiteral("header too large"));
    if (m_buffer.size() < kPrefixBytes + qsizetype(length))
        return true;

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(m_buffer.mid(kPrefixBytes, length), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("bad header json"));
    const QJsonObject object = doc.object();
    if (object.value(QStringLiteral("v")).toInt() != 1)
        return fail(QStringLiteral("unsupported version"));

    m_header.kind = object.value(QStringLiteral("kind")).toString();
    m_header.name = object.value(QStringLiteral("name")).toString();
    m_header.mime = object.value(QStringLiteral("mime")).toString();
    m_header.size = object.value(QStringLiteral("size")).toInteger(-1);
    m_header.sha256 = object.value(QStringLiteral("sha256")).toString();
    m_header.senderId = object.value(QStringLiteral("senderId")).toString();
    m_header.senderName = object.value(QStringLiteral("senderName")).toString();
    const QJsonObject source = object.value(QStringLiteral("source")).toObject();
    m_header.sourceTitle = source.value(QStringLiteral("windowTitle")).toString();
    m_header.sourceProcess = source.value(QStringLiteral("processName")).toString();
    m_header.sourceUrl = source.value(QStringLiteral("url")).toString();
    m_header.sourceUrlMethod = source.value(QStringLiteral("urlMethod")).toString();
    m_header.capturedAt = source.value(QStringLiteral("capturedAt")).toString();
    if (m_header.size < 0)
        return fail(QStringLiteral("bad payload size"));

    m_headerReady = true;
    const QByteArray rest = m_buffer.mid(kPrefixBytes + length);
    m_buffer.clear();
    return rest.isEmpty() || acceptPayload(rest);
}

QByteArray FrameDecoder::takePayload()
{
    QByteArray out;
    out.swap(m_payload);
    return out;
}

bool FrameDecoder::acceptPayload(const QByteArray &data)
{
    if (data.size() > m_header.size - m_payloadReceived)
        return fail(QStringLiteral("more data than announced"));
    m_payload.append(data);
    m_payloadReceived += data.size();
    return true;
}

bool FrameDecoder::fail(const QString &reason)
{
    m_error = reason;
    return false;
}
