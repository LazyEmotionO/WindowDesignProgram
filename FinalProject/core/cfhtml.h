// ============================================================================
// cfhtml.h：解析 Windows 的「HTML Format」（CF_HTML）資料
// ----------------------------------------------------------------------------
// 瀏覽器把網頁內容複製到剪貼簿或拖曳出去時，除了純文字，還會附上一份
// Windows 定義的 HTML Format。它的開頭是一段「Key:Value」標頭，例如：
//     Version:0.9
//     StartHTML:000000105
//     EndHTML:000000250
//     StartFragment:000000141
//     EndFragment:000000214
//     SourceURL:https://example.com/page
// 標頭之後才是 HTML 本文。其中 SourceURL 就是內容來自哪個網頁，
// EdgeFlow 用它記錄片段的「來源網址」。
// 本檔宣告解析結果的結構與解析函式，實作在 cfhtml.cpp。
// 所屬層級：核心層（只用 Qt，不呼叫 Windows API，可單元測試）
// ============================================================================
#ifndef CFHTML_H
#define CFHTML_H

#include <QByteArray>
#include <QString>

// CF_HTML 的解析結果
struct CfHtml
{
    bool valid = false;  // 是否為合法的 HTML Format（開頭必須是 "Version:"）
    QString sourceUrl;  // 標頭中的 SourceURL（來源網址）；來源沒有提供時為空字串
    QString fragment;  // 使用者選取的 HTML 片段（StartFragment 到 EndFragment 之間）
};

// 解析 CF_HTML 資料。
// raw：從剪貼簿或拖放資料取得的原始位元組。
// 標頭中的 StartFragment / EndFragment 是「UTF-8 位元組位移」；
// 如果位移缺少或超出範圍，改用 HTML 內的 <!--StartFragment--> 註解標記找片段。
CfHtml parseCfHtml(const QByteArray &raw);

#endif // CFHTML_H
