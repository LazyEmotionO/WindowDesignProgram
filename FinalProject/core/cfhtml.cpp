// ============================================================================
// cfhtml.cpp：CF_HTML 解析的實作
// ----------------------------------------------------------------------------
// 解析步驟：
//   1. 去掉結尾的 '\0'，確認開頭是 "Version:"（否則不是 HTML Format）。
//   2. 讀取 HTML 前面的「Key:Value」標頭（readHeader）。
//   3. 取出 SourceURL 當作來源網址。
//   4. 依 StartFragment / EndFragment 位移取出選取的片段；
//      位移不可用時，改找 <!--StartFragment--> 標記（fragmentFromMarkers）。
// ============================================================================
#include "cfhtml.h"

#include <QHash>

// 匿名命名空間：以下輔助函式只在本檔使用，不會和其他檔案的同名函式衝突
namespace {

// 讀取 HTML 之前的「Key:Value」標頭行，回傳「鍵 → 值」的雜湊表。
// 標頭在第一個 '<' 字元（HTML 的開頭）之前結束。
QHash<QByteArray, QByteArray> readHeader(const QByteArray &raw)
{
    QHash<QByteArray, QByteArray> header;
    qsizetype pos = 0;
    // 逐行讀取，直到遇到 HTML 開頭的 '<' 為止
    while (pos < raw.size() && raw.at(pos) != '<') {
        qsizetype eol = raw.indexOf('\n', pos);
        if (eol < 0)
            eol = raw.size();
        const QByteArray line = raw.mid(pos, eol - pos).trimmed();
        // 用第一個冒號切成鍵和值；網址裡的 "https:" 冒號屬於值，所以只切第一個
        const qsizetype colon = line.indexOf(':');
        if (colon > 0)
            header.insert(line.left(colon).trimmed(), line.mid(colon + 1).trimmed());
        pos = eol + 1;
    }
    return header;
}

// 從標頭取出某個位移欄位（例如 StartFragment）並轉成數字；
// 欄位不存在或不是數字時回傳 -1
qsizetype offsetOf(const QHash<QByteArray, QByteArray> &header, const char *key)
{
    bool ok = false;
    const qlonglong value = header.value(key).toLongLong(&ok);
    return ok ? qsizetype(value) : -1;
}

// 備援方法：直接在 HTML 裡尋找 <!--StartFragment--> 與 <!--EndFragment-->
// 這兩個註解標記，取出中間的內容
QString fragmentFromMarkers(const QByteArray &raw)
{
    static const QByteArray startMarker = "<!--StartFragment-->";
    static const QByteArray endMarker = "<!--EndFragment-->";
    const qsizetype start = raw.indexOf(startMarker);
    const qsizetype end = raw.indexOf(endMarker);
    if (start < 0 || end <= start)
        return {};
    const qsizetype from = start + startMarker.size();
    return QString::fromUtf8(raw.mid(from, end - from));
}

} // namespace

// 解析 CF_HTML（說明見 cfhtml.h）
CfHtml parseCfHtml(const QByteArray &input)
{
    CfHtml result;
    QByteArray raw = input;
    // 剪貼簿資料結尾常帶有 '\0' 結束字元，先去掉
    while (raw.endsWith('\0'))
        raw.chop(1);
    // 合法的 CF_HTML 一定以 "Version:" 開頭，否則視為不是這種格式
    if (!raw.startsWith("Version:"))
        return result;

    const auto header = readHeader(raw);
    result.valid = true;
    result.sourceUrl = QString::fromUtf8(header.value("SourceURL"));

    // 優先用標頭提供的位元組位移取出片段；位移不合理時改用註解標記
    const qsizetype start = offsetOf(header, "StartFragment");
    const qsizetype end = offsetOf(header, "EndFragment");
    if (start >= 0 && end > start && end <= raw.size())
        result.fragment = QString::fromUtf8(raw.mid(start, end - start));
    else
        result.fragment = fragmentFromMarkers(raw);
    return result;
}
