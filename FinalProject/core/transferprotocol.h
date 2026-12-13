#ifndef TRANSFERPROTOCOL_H
#define TRANSFERPROTOCOL_H

#include <QByteArray>
#include <QString>

// One transfer = one TCP connection carrying a single frame:
//   "EDGF" | uint32 big-endian header length | header JSON (UTF-8) | payload (size bytes)
// The receiver answers "OK\n" after the SHA-256 check, or "ERR <reason>\n".
struct TransferHeader
{
    QString kind;  // "text", "image" or "file"
    QString name;  // file name for files and images
    QString mime;
    qint64 size = 0;
    QString sha256; // hex digest of the payload
    QString senderId;
    QString senderName;

    // Where the content was captured, so the receiver can show its provenance.
    // Optional: headers from older versions have none of these.
    QString sourceTitle;
    QString sourceProcess;
    QString sourceUrl;
    QString sourceUrlMethod;
    QString capturedAt; // ISO 8601, local time of the capturing computer
};

QByteArray encodeFrameHeader(const TransferHeader &header);

// Incremental decoder: feed bytes as they arrive from the socket.
class FrameDecoder
{
public:
    static constexpr quint32 kMaxHeaderBytes = 64 * 1024;

    // Returns false once the stream is malformed; errorString() says why.
    bool feed(const QByteArray &data);

    bool headerReady() const { return m_headerReady; }
    const TransferHeader &header() const { return m_header; }
    QByteArray takePayload(); // payload bytes decoded since the previous call
    qint64 payloadReceived() const { return m_payloadReceived; }
    bool finished() const { return m_headerReady && m_payloadReceived == m_header.size; }
    QString errorString() const { return m_error; }

private:
    bool acceptPayload(const QByteArray &data);
    bool fail(const QString &reason);

    QByteArray m_buffer;
    QByteArray m_payload;
    TransferHeader m_header;
    bool m_headerReady = false;
    qint64 m_payloadReceived = 0;
    QString m_error;
};

#endif // TRANSFERPROTOCOL_H
