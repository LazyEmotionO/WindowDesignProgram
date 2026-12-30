// ============================================================================
// tst_core.cpp：核心層的單元測試（QtTest）
// ----------------------------------------------------------------------------
// 測試 core/ 底下的模組，不需要真實的螢幕或網路：
//   CF_HTML 解析、外側邊緣計算、傳輸封包編解碼、口袋存讀與匯出、
//   檔案複本與預覽、拖放資料整理、本機 127.0.0.1 上的實際傳輸。
// QtTest 的用法：private slots 裡的每個函式就是一個測試案例，
// QCOMPARE / QVERIFY 檢查結果，失敗時會印出位置與實際值。
// 建置 tests/tests.pro 後執行 tst_core.exe 即可。
// ============================================================================
#include "cfhtml.h"
#include "edgegeometry.h"
#include "filestore.h"
#include "mimeextract.h"
#include "peerservice.h"
#include "pocketstore.h"
#include "transferprotocol.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QtEndian>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QMimeData>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QStringEncoder>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QTest>
#include <QUrl>

#include <memory>

// 匿名命名空間：測試用的輔助函式
namespace {

// 依照瀏覽器的方式組出 CF_HTML 資料，標頭中的位元組位移都是正確的
QByteArray makeCfHtml(const QByteArray &fragment, const QByteArray &sourceUrl)
{
    const QByteArray prefix = "<html><body>\r\n<!--StartFragment-->";
    const QByteArray suffix = "<!--EndFragment-->\r\n</body>\r\n</html>";
    QByteArray header = "Version:0.9\r\nStartHTML:%1\r\nEndHTML:%2\r\nStartFragment:%3\r\nEndFragment:%4\r\n";
    if (!sourceUrl.isEmpty())
        header += "SourceURL:" + sourceUrl + "\r\n";
    const auto pad = [](qsizetype v) { return QByteArray::number(v).rightJustified(10, '0'); };
    const qsizetype headerSize = header.size() - 8 + 40;  // 四個 %n 佔位符（各 2 字元）會換成 10 位數字
    const qsizetype startHtml = headerSize;
    const qsizetype startFragment = startHtml + prefix.size();
    const qsizetype endFragment = startFragment + fragment.size();
    const qsizetype endHtml = endFragment + suffix.size();
    header.replace("%1", pad(startHtml));
    header.replace("%2", pad(endHtml));
    header.replace("%3", pad(startFragment));
    header.replace("%4", pad(endFragment));
    return header + prefix + fragment + suffix;
}

// Qt 在 Windows 上讀取 HTML Format 的 MIME 類型
QString windowsHtmlMime()
{
    return windowsMimeType("HTML Format");
}

} // namespace

// 測試類別：每個 private slot 是一個測試案例
class TestCore : public QObject
{
    Q_OBJECT

private slots:
    // ---- CF_HTML 解析 ----------------------------------------------------
    // 讀得到 SourceURL 與選取的片段
    void cfHtmlReadsSourceUrlAndFragment()
    {
        const QByteArray raw = makeCfHtml("<b>重點段落</b>", "https://example.com/article?id=7");
        const CfHtml parsed = parseCfHtml(raw);
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.sourceUrl, QStringLiteral("https://example.com/article?id=7"));
        QCOMPARE(parsed.fragment, QStringLiteral("<b>重點段落</b>"));
    }

    // 沒有 SourceURL 時仍然取得片段
    void cfHtmlWithoutSourceUrlStillGivesFragment()
    {
        const CfHtml parsed = parseCfHtml(makeCfHtml("plain", QByteArray()));
        QVERIFY(parsed.valid);
        QVERIFY(parsed.sourceUrl.isEmpty());
        QCOMPARE(parsed.fragment, QStringLiteral("plain"));
    }

    // 位移錯誤時改用 <!--StartFragment--> 標記
    void cfHtmlFallsBackToMarkersWhenOffsetsAreWrong()
    {
        QByteArray raw = makeCfHtml("abc", "https://x.test/");
        raw.replace("StartFragment:", "StartFragment:9");  // 故意破壞位移
        const CfHtml parsed = parseCfHtml(raw);
        QCOMPARE(parsed.fragment, QStringLiteral("abc"));
    }

    // 不是 CF_HTML 的資料判為無效
    void cfHtmlRejectsNonCfHtml()
    {
        QVERIFY(!parseCfHtml("<html>no header</html>").valid);
        QVERIFY(!parseCfHtml(QByteArray()).valid);
    }

    // ---- 外側邊緣計算 ----------------------------------------------------
    // 單一螢幕：左右邊緣都是整條
    void singleScreenHasFullHeightEdges()
    {
        const QList<QRect> screens{QRect(0, 0, 1920, 1080)};
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Left, 2), QList<QRect>{QRect(0, 0, 2, 1080)});
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Right, 2), QList<QRect>{QRect(1918, 0, 2, 1080)});
    }

    // 左右並排、高度相同：相接的內側邊緣不放感應條
    void sideBySideScreensShareNoInnerEdge()
    {
        const QList<QRect> screens{QRect(0, 0, 1920, 1080), QRect(1920, 0, 1920, 1080)};
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Left, 2), QList<QRect>{QRect(0, 0, 2, 1080)});
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Right, 2), QList<QRect>{QRect(3838, 0, 2, 1080)});
    }

    // 並排但高度位置不同：內側邊緣沒被貼住的那一段仍是外側邊緣
    void offsetScreensExposePartOfTheInnerEdge()
    {
        // 實際的雙螢幕配置：左邊 2560x1440，右邊 1920x1080 且低 148 像素
        const QList<QRect> screens{QRect(0, 0, 2560, 1440), QRect(2560, 148, 1920, 1080)};
        const QList<QRect> right = outerEdgeSegments(screens, ScreenEdge::Right, 2);
        QCOMPARE(right.size(), 3);
        QVERIFY(right.contains(QRect(2558, 0, 2, 148)));
        QVERIFY(right.contains(QRect(2558, 1228, 2, 212)));
        QVERIFY(right.contains(QRect(4478, 148, 2, 1080)));
        const QList<QRect> rightLong = outerEdgeSegments(screens, ScreenEdge::Right, 2, 200);
        QCOMPARE(rightLong.size(), 2);  // 148 像素的碎段被忽略
    }

    // 上下堆疊：兩個螢幕都保有完整的左右邊緣
    void stackedScreensBothKeepSideEdges()
    {
        const QList<QRect> screens{QRect(0, 0, 1920, 1080), QRect(0, 1080, 1920, 1080)};
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Left, 1).size(), 2);
        QCOMPARE(outerEdgeSegments(screens, ScreenEdge::Right, 1).size(), 2);
    }

    // ---- 傳輸封包 --------------------------------------------------------
    // 一次只餵一個位元組也能正確解出標頭與內容（模擬網路資料分段到達）
    void frameRoundTripByteByByte()
    {
        TransferHeader header;
        header.kind = QStringLiteral("text");
        header.name = QStringLiteral("筆記.txt");
        header.mime = QStringLiteral("text/plain");
        const QByteArray payload = QStringLiteral("跨裝置傳送測試").toUtf8();
        header.size = payload.size();
        header.sha256 = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());

        const QByteArray stream = encodeFrameHeader(header) + payload;
        FrameDecoder decoder;
        QByteArray collected;
        for (char byte : stream) {
            QVERIFY(decoder.feed(QByteArray(1, byte)));
            collected += decoder.takePayload();
        }
        QVERIFY(decoder.finished());
        QCOMPARE(decoder.header().name, header.name);
        QCOMPARE(decoder.header().sha256, header.sha256);
        QCOMPARE(collected, payload);
    }

    // 開頭不是 "EDGF" 的資料被拒絕
    void frameRejectsBadMagic()
    {
        FrameDecoder decoder;
        QVERIFY(!decoder.feed(QByteArray("NOPE\0\0\0\0", 8)));
        QVERIFY(!decoder.errorString().isEmpty());
    }

    // 收到的內容比標頭宣告的多時被拒絕
    void frameRejectsMoreDataThanAnnounced()
    {
        TransferHeader header;
        header.kind = QStringLiteral("text");
        header.size = 3;
        FrameDecoder decoder;
        QVERIFY(!decoder.feed(encodeFrameHeader(header) + "abcd"));
    }

    // 標頭長度超過上限時被拒絕
    void frameRejectsHugeHeader()
    {
        QByteArray bad = "EDGF";
        bad += QByteArray::fromHex("7fffffff");
        FrameDecoder decoder;
        QVERIFY(!decoder.feed(bad));
    }

    // ---- 口袋資料 --------------------------------------------------------
    // 存檔後讀回，內容與出處都相同
    void pocketSaveLoadRoundTrip()
    {
        QTemporaryDir dir;
        PocketStore store;
        store.add(makeItem(QStringLiteral("a"), QStringLiteral("第一段"), QStringLiteral("https://a.test/p1")));
        store.add(makeItem(QStringLiteral("b"), QStringLiteral("第二段"), QString()));
        const QString path = dir.filePath(QStringLiteral("pocket.json"));
        QVERIFY(store.save(path));

        PocketStore loaded;
        QVERIFY(loaded.load(path));
        QCOMPARE(loaded.items().size(), 2);
        QCOMPARE(loaded.items().at(0).text, QStringLiteral("第一段"));
        QCOMPARE(loaded.items().at(0).source.url, QStringLiteral("https://a.test/p1"));
        QCOMPARE(loaded.items().at(1).source.processName, QStringLiteral("notepad.exe"));
    }

    // 匯出 Markdown 時依出處分組
    void markdownGroupsBySource()
    {
        PocketStore store;
        store.add(makeItem(QStringLiteral("1"), QStringLiteral("甲"), QStringLiteral("https://a.test/page#x")));
        store.add(makeItem(QStringLiteral("2"), QStringLiteral("乙"), QString()));
        store.add(makeItem(QStringLiteral("3"), QStringLiteral("丙"), QStringLiteral("https://a.test/page#y")));
        const QString md = store.toMarkdown();
        QCOMPARE(md.count(QStringLiteral("\n## ")), 2);  // 同一網頁算一組、記事本另一組
        QVERIFY(md.indexOf(QStringLiteral("甲")) < md.indexOf(QStringLiteral("丙")));
        QVERIFY(md.contains(QStringLiteral("https://a.test/page")));
    }

    // 匯出 Markdown 時圖片複製到 <名稱>_images/ 並使用相對連結
    void markdownExportCopiesImages()
    {
        QTemporaryDir dir;
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        const QString imagePath = dir.filePath(QStringLiteral("cap.png"));
        QVERIFY(image.save(imagePath));
        PocketItem item = makeItem(QStringLiteral("img"), QString(), QStringLiteral("https://a.test/"));
        item.kind = QStringLiteral("image");
        item.imagePath = imagePath;
        PocketStore store;
        store.add(item);
        const QString mdPath = dir.filePath(QStringLiteral("out/notes.md"));
        QVERIFY(store.exportMarkdown(mdPath));
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("out/notes_images/img.png"))));
        QFile md(mdPath);
        QVERIFY(md.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(md.readAll()).contains(QStringLiteral("](notes_images/img.png)")));
    }

    // 匯出 Markdown 時檔案複製到 <名稱>_files/ 並使用相對連結
    void markdownExportCopiesFiles()
    {
        QTemporaryDir dir;
        const QString source = dir.filePath(QStringLiteral("pocket/files/f1/報告.txt"));
        QVERIFY(QDir().mkpath(QFileInfo(source).absolutePath()));
        QFile file(source);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("report body");
        file.close();
        PocketItem item = makeItem(QStringLiteral("f1"), QString(), QString());
        item.kind = QStringLiteral("files");
        item.files = {source};
        PocketStore store;
        store.add(item);
        const QString mdPath = dir.filePath(QStringLiteral("out/notes.md"));
        QVERIFY(store.exportMarkdown(mdPath));
        QFile copied(dir.filePath(QStringLiteral("out/notes_files/f1/報告.txt")));
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QCOMPARE(copied.readAll(), QByteArray("report body"));
        QFile md(mdPath);
        QVERIFY(md.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(md.readAll()).contains(QStringLiteral("](notes_files/f1/報告.txt)")));
    }

    // 片段的「原始位置」可以存檔與讀回
    void pocketItemKeepsOriginalFileLocation()
    {
        PocketItem item = makeItem(QStringLiteral("f"), QString(), QString());
        item.kind = QStringLiteral("files");
        item.files = {QStringLiteral("C:/pocket/files/f/a.docx")};
        item.originalFiles = {QStringLiteral("D:/作業/a.docx")};
        QCOMPARE(PocketItem::fromJson(item.toJson()).originalFiles, item.originalFiles);
    }

    // ---- 檔案完整保存與預覽 ----------------------------------------------
    // 建立測試用的檔案（資料夾不存在時一併建立），成功時回傳路徑
    static QString writeFile(const QString &path, const QByteArray &bytes)
    {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            return {};
        return path;
    }

    // 複本與原檔內容完全相同，刪掉原檔後複本仍然存在
    void copiedFilesAreIdenticalAndSurviveTheOriginal()
    {
        QTemporaryDir dir;
        QByteArray bytes(300 * 1024, Qt::Uninitialized);
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(bytes.data()), bytes.size() / 4);
        const QString original = writeFile(dir.filePath(QStringLiteral("src/data.bin")), bytes);
        QVERIFY(!original.isEmpty());

        const CopyResult result = copyFilesInto({original}, dir.filePath(QStringLiteral("pocket/item1")), 10 * 1024 * 1024);
        QCOMPARE(result.stored.size(), 1);
        QVERIFY(result.skipped.isEmpty());
        QVERIFY(result.stored.first() != original);
        QVERIFY(QFile::remove(original));
        QFile copy(result.stored.first());
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), bytes);
    }

    // 不同資料夾的同名檔案會得到不同的複本名稱
    void sameNamedFilesGetDistinctCopies()
    {
        QTemporaryDir dir;
        const QString a = writeFile(dir.filePath(QStringLiteral("a/notes.txt")), "first");
        const QString b = writeFile(dir.filePath(QStringLiteral("b/notes.txt")), "second");
        const CopyResult result = copyFilesInto({a, b}, dir.filePath(QStringLiteral("pocket")), 1024);
        QCOMPARE(result.stored.size(), 2);
        QVERIFY(result.stored.at(0) != result.stored.at(1));
        QFile second(result.stored.at(1));
        QVERIFY(second.open(QIODevice::ReadOnly));
        QCOMPARE(second.readAll(), QByteArray("second"));
    }

    // 資料夾與超過大小上限的檔案不複製，保留原路徑並回報原因
    void foldersAndOversizedFilesStayInPlace()
    {
        QTemporaryDir dir;
        const QString folder = dir.filePath(QStringLiteral("a folder"));
        QVERIFY(QDir().mkpath(folder));
        const QString small = writeFile(dir.filePath(QStringLiteral("small.txt")), QByteArray(10, 'x'));
        const QString big = writeFile(dir.filePath(QStringLiteral("big.bin")), QByteArray(100, 'y'));
        const CopyResult result = copyFilesInto({folder, small, big}, dir.filePath(QStringLiteral("pocket")), 50);
        QCOMPARE(result.stored.size(), 3);
        QCOMPARE(result.stored.at(0), folder);  // 資料夾只記錄原路徑
        QVERIFY(result.stored.at(1) != small); // copied
        QCOMPARE(result.stored.at(2), big);  // 超過上限：只記錄原路徑
        QCOMPARE(result.skipped.size(), 2);
    }

    // 預覽能正確解碼 UTF-8 與 UTF-16（有 BOM）的中文文字
    void previewDecodesUtf8AndUtf16Text()
    {
        QTemporaryDir dir;
        const QString utf8 = writeFile(dir.filePath(QStringLiteral("a.txt")), QStringLiteral("第一行\n第二行").toUtf8());
        FilePreview preview = previewFile(utf8);
        QVERIFY(preview.isText);
        QCOMPARE(preview.text, QStringLiteral("第一行\n第二行"));

        QStringEncoder toUtf16(QStringEncoder::Utf16LE, QStringEncoder::Flag::WriteBom);
        const QString utf16 = writeFile(dir.filePath(QStringLiteral("b.csv")), toUtf16.encode(QStringLiteral("名稱,數量")));
        preview = previewFile(utf16);
        QVERIFY(preview.isText);
        QCOMPARE(preview.text, QStringLiteral("名稱,數量"));
    }

    // 含 0 位元組的檔案不當成文字；過長的文字只讀開頭；圖片與不存在的檔案判斷正確
    void previewTreatsBinaryAsBinaryAndTruncatesLongText()
    {
        QTemporaryDir dir;
        const QString binary = writeFile(dir.filePath(QStringLiteral("blob.txt")), QByteArray("ab\0cd", 5));
        FilePreview preview = previewFile(binary);
        QVERIFY(!preview.isText);
        QCOMPARE(preview.size, qint64(5));

        const QString longText = writeFile(dir.filePath(QStringLiteral("long.log")), QByteArray(5000, 'z'));
        preview = previewFile(longText, 1000);
        QVERIFY(preview.isText);
        QVERIFY(preview.truncated);
        QCOMPARE(preview.text.size(), 1000);

        const QString picture = dir.filePath(QStringLiteral("pic.png"));
        QImage(3, 3, QImage::Format_RGB32).save(picture);
        QVERIFY(previewFile(picture).isImage);
        QVERIFY(!previewFile(dir.filePath(QStringLiteral("missing.txt"))).exists);
    }

    // 程式檔（exe、bat）被認出來，一般文件不會
    void runnableFilesAreRecognised()
    {
        QVERIFY(isRunnableFile(QStringLiteral("C:/x/setup.EXE")));
        QVERIFY(isRunnableFile(QStringLiteral("run.bat")));
        QVERIFY(!isRunnableFile(QStringLiteral("report.pdf")));
    }

    // ---- 拖放資料整理 ----------------------------------------------------
    // 有 HTML Format 時使用其中的 SourceURL 當來源網址
    void extractPrefersCfHtmlSourceUrl()
    {
        QMimeData mime;
        mime.setText(QStringLiteral("selected text"));
        mime.setData(windowsHtmlMime(), makeCfHtml("selected text", "https://news.test/a"));
        const ExtractedContent c = extractContent(mime);
        QCOMPARE(c.kind, QStringLiteral("text"));
        QCOMPARE(c.sourceUrl, QStringLiteral("https://news.test/a"));
        QCOMPARE(c.urlMethod, QStringLiteral("cf_html"));
    }

    // 檔案總管拖出的本機檔案整理成檔案清單
    void extractLocalFiles()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("a.txt"));
        QFile f(file);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.close();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(file)});
        const ExtractedContent c = extractContent(mime);
        QCOMPARE(c.kind, QStringLiteral("files"));
        QCOMPARE(c.files, QStringList{file});
    }

    // 只有圖片資料時整理成圖片
    void extractImage()
    {
        QImage image(2, 2, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QMimeData mime;
        mime.setImageData(image);
        QCOMPARE(extractContent(mime).kind, QStringLiteral("image"));
    }

    // 從瀏覽器「複製圖片」：雖然附帶網址，仍然當成圖片
    void extractCopiedWebImageIsImage()
    {
        // 瀏覽器的「複製圖片」會把圖片和圖片的網址一起放進剪貼簿
        QImage image(3, 3, QImage::Format_RGB32);
        image.fill(Qt::green);
        QMimeData mime;
        mime.setImageData(image);
        mime.setUrls({QUrl(QStringLiteral("https://example.com/photo.png"))});
        QCOMPARE(extractContent(mime).kind, QStringLiteral("image"));
    }

    // 依副檔名認出圖片檔（不分大小寫）
    void imageFilesAreRecognisedByExtension()
    {
        QVERIFY(isImageFile(QStringLiteral("C:/x/截圖.PNG")));
        QVERIFY(isImageFile(QStringLiteral("photo.jpeg")));
        QVERIFY(!isImageFile(QStringLiteral("report.pdf")));
        QVERIFY(!isImageFile(QStringLiteral("noextension")));
    }

    // 重要程度：影響群組與組內的顯示順序、會存檔，舊版口袋檔視為普通
    void importanceSortsGroupsAndItemsAndIsSaved()
    {
        PocketStore store;
        const auto add = [&store](const char *id, const char *window) {
            PocketItem item;
            item.id = QString::fromLatin1(id);
            item.kind = QStringLiteral("text");
            item.source.windowTitle = QString::fromLatin1(window);
            store.add(item);
        };
        const auto order = [](const PocketStore &s) {
            QStringList ids;
            for (const PocketItem *item : s.displayOrder())
                ids << item->id;
            return ids.join(QLatin1Char(' '));
        };
        // 兩組交錯加入：都是普通時，依群組與擷取順序
        add("a1", "A");
        add("b1", "B");
        add("a2", "A");
        add("b2", "B");
        add("c1", "C");
        QCOMPARE(order(store), QStringLiteral("a1 a2 b1 b2 c1"));

        // b2 設為重要：B 組移到最上面，b2 在組內排第一；a1 設為不急：只在組內往後
        QSignalSpy changed(&store, &PocketStore::changed);
        QCOMPARE(store.setImportance({QStringLiteral("b2")}, 1), 1);
        QCOMPARE(store.setImportance({QStringLiteral("a1")}, -1), 1);
        QCOMPARE(store.setImportance({QStringLiteral("a1")}, -1), 0);  // 沒有改變就不通知
        QCOMPARE(changed.size(), 2);
        QCOMPARE(order(store), QStringLiteral("b2 b1 a2 a1 c1"));
        QCOMPARE(store.items().first().id, QStringLiteral("a1"));  // 原始順序不變

        // 整組都不急 → 沉到最下面
        store.setImportance({QStringLiteral("a1"), QStringLiteral("a2")}, -1);
        QCOMPARE(order(store), QStringLiteral("b2 b1 c1 a1 a2"));

        // 存檔再讀回，順序相同；舊版口袋檔沒有這個欄位時視為普通
        QTemporaryDir dir;
        QVERIFY(store.save(dir.filePath(QStringLiteral("p.json"))));
        PocketStore loaded;
        QVERIFY(loaded.load(dir.filePath(QStringLiteral("p.json"))));
        QCOMPARE(order(loaded), order(store));
        QCOMPARE(PocketItem::fromJson(QJsonObject()).importance, 0);
    }

    // 一次刪除多個片段：只刪指定的，而且只發出一次 changed()
    void removeItemsDeletesOnlyListedItemsOnce()
    {
        PocketStore store;
        for (const QString &id : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")})
            store.add(makeItem(id, id, QString()));
        QSignalSpy changed(&store, &PocketStore::changed);
        QCOMPARE(store.removeItems({QStringLiteral("a"), QStringLiteral("c"), QStringLiteral("missing")}), 2);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(store.items().size(), 1);
        QCOMPARE(store.items().first().id, QStringLiteral("b"));
        QCOMPARE(store.removeItems({QStringLiteral("missing")}), 0);
        QCOMPARE(changed.count(), 1);
    }

    // 複製圖片到剪貼簿時只放圖片；拖曳時另外附上檔案
    void copiedImageIsPictureOnly()
    {
        // 剪貼簿上的圖片不能附檔案，否則 Word / PowerPoint 可能貼成「檔案物件」而不是圖片。
        // 拖曳時則要附上檔案，檔案總管才能接收。
        QTemporaryDir dir;
        QImage image(5, 4, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        const QString path = dir.filePath(QStringLiteral("shot.png"));
        QVERIFY(image.save(path));
        PocketItem item = makeItem(QStringLiteral("img"), QString(), QString());
        item.kind = QStringLiteral("image");
        item.imagePath = path;

        std::unique_ptr<QMimeData> clip(createMimeData(item, MimePurpose::Clipboard));
        QVERIFY(clip->hasImage());
        QVERIFY(!clip->hasUrls());
        QCOMPARE(qvariant_cast<QImage>(clip->imageData()).size(), QSize(5, 4));

        std::unique_ptr<QMimeData> drag(createMimeData(item, MimePurpose::Drag));
        QVERIFY(drag->hasImage());
        QCOMPARE(drag->urls(), QList<QUrl>{QUrl::fromLocalFile(path)});
    }

    // 複製文字時保留 HTML 格式
    void copiedTextKeepsFormatting()
    {
        PocketItem item = makeItem(QStringLiteral("t"), QStringLiteral("粗體文字"), QString());
        item.kind = QStringLiteral("html");
        item.html = QStringLiteral("<b>粗體文字</b>");
        std::unique_ptr<QMimeData> clip(createMimeData(item, MimePurpose::Clipboard));
        QCOMPARE(clip->text(), QStringLiteral("粗體文字"));
        QVERIFY(clip->html().contains(QStringLiteral("<b>")));
    }

    // 複製檔案時放成檔案清單
    void copiedFilesAreAFileList()
    {
        PocketItem item = makeItem(QStringLiteral("f"), QString(), QString());
        item.kind = QStringLiteral("files");
        item.files = {QStringLiteral("C:/data/a.xlsx"), QStringLiteral("C:/data/b.pdf")};
        std::unique_ptr<QMimeData> clip(createMimeData(item, MimePurpose::Clipboard));
        QCOMPARE(clip->urls().size(), 2);
        QVERIFY(!clip->hasImage());
    }

    // 只有 HTML 時，從 HTML 轉出純文字
    void extractHtmlFallsBackToPlainText()
    {
        QMimeData mime;
        mime.setHtml(QStringLiteral("<p>Hello <b>world</b></p>"));
        const ExtractedContent c = extractContent(mime);
        QCOMPARE(c.kind, QStringLiteral("html"));
        QCOMPARE(c.text.trimmed(), QStringLiteral("Hello world"));
    }

    // 傳輸標頭的出處欄位可以正確編碼與解碼
    void transferHeaderCarriesSource()
    {
        TransferHeader header;
        header.kind = QStringLiteral("text");
        header.size = 3;
        header.sourceTitle = QStringLiteral("反向傳播 - 維基百科 - Google Chrome");
        header.sourceProcess = QStringLiteral("chrome.exe");
        header.sourceUrl = QStringLiteral("https://zh.wikipedia.org/wiki/反向传播算法");
        header.sourceUrlMethod = QStringLiteral("cf_html");
        header.capturedAt = QStringLiteral("2026-12-08T21:05:07.123");
        FrameDecoder decoder;
        QVERIFY(decoder.feed(encodeFrameHeader(header) + "abc"));
        QVERIFY(decoder.finished());
        QCOMPARE(decoder.header().sourceTitle, header.sourceTitle);
        QCOMPARE(decoder.header().sourceProcess, header.sourceProcess);
        QCOMPARE(decoder.header().sourceUrl, header.sourceUrl);
        QCOMPARE(decoder.header().sourceUrlMethod, header.sourceUrlMethod);
        QCOMPARE(decoder.header().capturedAt, header.capturedAt);
    }

    // 舊版標頭（沒有出處欄位）仍然可以解碼
    void transferHeaderWithoutSourceStaysCompatible()
    {
        // 舊版 EdgeFlow 的標頭完全沒有 "source" 物件
        const QByteArray json = R"({"v":1,"kind":"text","name":"","mime":"text/plain","size":2,"sha256":"","senderId":"x","senderName":"Old"})";
        QByteArray frame("EDGF");
        char length[4];
        qToBigEndian<quint32>(quint32(json.size()), length);
        frame.append(length, 4);
        frame.append(json);
        frame.append("hi");
        FrameDecoder decoder;
        QVERIFY(decoder.feed(frame));
        QVERIFY(decoder.finished());
        QVERIFY(decoder.header().sourceUrl.isEmpty());
        QVERIFY(decoder.header().sourceTitle.isEmpty());
        QCOMPARE(decoder.header().senderName, QStringLiteral("Old"));
    }

    // 片段的「傳送自」可以存檔與讀回
    void pocketItemKeepsWhoSentIt()
    {
        PocketItem item = makeItem(QStringLiteral("r"), QStringLiteral("收到的"), QStringLiteral("https://a.test/p"));
        item.receivedFrom = QStringLiteral("主力機");
        QCOMPARE(PocketItem::fromJson(item.toJson()).receivedFrom, QStringLiteral("主力機"));
        QVERIFY(PocketItem::fromJson(makeItem(QStringLiteral("n"), QStringLiteral("x"), QString()).toJson()).receivedFrom.isEmpty());
    }

    // 從口袋拖出或複製的資料帶有片段 ID；其他程式的資料沒有
    void pocketDataNamesItsPocketItem()
    {
        // 從口袋拖出或複製的片段必須記得自己是哪一筆，之後再傳送時才能沿用片段記錄的出處
        PocketItem item = makeItem(QStringLiteral("item-42"), QStringLiteral("片段"), QStringLiteral("https://a.test/p"));
        for (const MimePurpose purpose : {MimePurpose::Drag, MimePurpose::Clipboard}) {
            std::unique_ptr<QMimeData> mime(createMimeData(item, purpose));
            QCOMPARE(extractContent(*mime).pocketItemId, QStringLiteral("item-42"));
        }
        QMimeData foreign;
        foreign.setText(QStringLiteral("from another app"));
        QVERIFY(extractContent(foreign).pocketItemId.isEmpty());
    }

    // ---- 區網傳輸（在本機 127.0.0.1 上實際傳送）--------------------------
    // 傳送檔案時，出處跟著送到接收端
    void transferDeliversSourceToReceiver()
    {
        QTemporaryDir dir;
        PeerService peerA(loopbackOptions(QStringLiteral("A"), 45631, 45632, dir.filePath(QStringLiteral("a"))));
        PeerService peerB(loopbackOptions(QStringLiteral("B"), 45632, 45631, dir.filePath(QStringLiteral("b"))));
        QString error;
        QVERIFY2(peerA.start(&error), qPrintable(error));
        QVERIFY2(peerB.start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!peerA.peers().isEmpty(), 5000);

        QSignalSpy received(&peerB, &PeerService::itemReceived);
        const QString path = dir.filePath(QStringLiteral("notes.txt"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("notes");
        file.close();
        TransferHeader meta;
        meta.sourceTitle = QStringLiteral("報告.docx - Word");
        meta.sourceProcess = QStringLiteral("WINWORD.EXE");
        peerA.sendFile(peerA.peers().first().id, path, meta);

        QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, 5000);
        const ReceivedItem item = received.first().first().value<ReceivedItem>();
        QCOMPARE(item.header.kind, QStringLiteral("file"));
        QCOMPARE(item.header.name, QStringLiteral("notes.txt"));
        QCOMPARE(item.header.sourceTitle, QStringLiteral("報告.docx - Word"));
        QCOMPARE(item.header.sourceProcess, QStringLiteral("WINWORD.EXE"));
    }

    // 本機 IP 清單都是 IPv4，而且不是 127.0.0.1
    void localAddressesAreUsableIPv4()
    {
        for (const QString &text : PeerService::localIPv4Addresses()) {
            const QHostAddress address(text);
            QCOMPARE(address.protocol(), QAbstractSocket::IPv4Protocol);
            QVERIFY2(!address.isLoopback(), qPrintable(text));
        }
    }

    // 慢速網路：總時間超過逾時設定，但一直有進度，就不能被中斷
    void slowTransferIsNotCutOffWhileItProgresses()
    {
        // Wi-Fi 比本機慢得多，大檔案可能要傳好幾分鐘。只有「停滯」（超過 sendIdleTimeoutMs 沒有進度）
        // 才能判定失敗，總時間長短不算。
        QTemporaryDir dir;
        PeerServiceOptions a = loopbackOptions(QStringLiteral("A"), 45621, 45629, dir.filePath(QStringLiteral("a")));
        a.sendIdleTimeoutMs = 1000;
        PeerService sender(a);
        QString error;
        QVERIFY2(sender.start(&error), qPrintable(error));
        SlowReceiver receiver;
        QVERIFY(receiver.start(45621, 2 * 1024 * 1024, 100));  // 模擬慢速網路：每秒只有幾 MB
        QTRY_VERIFY_WITH_TIMEOUT(!sender.peers().isEmpty(), 3000);

        QSignalSpy finished(&sender, &PeerService::sendFinished);
        TransferHeader header;
        header.kind = QStringLiteral("file");
        header.name = QStringLiteral("big.bin");
        sender.send(QStringLiteral("slow"), header, QByteArray(24 * 1024 * 1024, 'x'));

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QVERIFY2(finished.first().at(1).toBool(), qPrintable(finished.first().at(4).toString()));
        QVERIFY2(finished.first().at(3).toLongLong() > 2 * a.sendIdleTimeoutMs,
                 "the transfer should have lasted longer than the idle timeout");
    }

    // 對方連上後完全不讀資料：超過沒有進度的時間限制就判定逾時
    void stalledTransferFailsAfterIdleTimeout()
    {
        QTemporaryDir dir;
        PeerServiceOptions a = loopbackOptions(QStringLiteral("A"), 45623, 45629, dir.filePath(QStringLiteral("a")));
        a.sendIdleTimeoutMs = 500;
        PeerService sender(a);
        QString error;
        QVERIFY2(sender.start(&error), qPrintable(error));
        SlowReceiver receiver;
        QVERIFY(receiver.start(45623, 64 * 1024, 0));  // 接受連線後完全不讀、不回覆
        QTRY_VERIFY_WITH_TIMEOUT(!sender.peers().isEmpty(), 3000);

        QSignalSpy finished(&sender, &PeerService::sendFinished);
        TransferHeader header;
        header.kind = QStringLiteral("text");
        sender.send(QStringLiteral("slow"), header, QByteArray("hello"));

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QVERIFY(!finished.first().at(1).toBool());
        QVERIFY2(finished.first().at(4).toString().contains(QStringLiteral("逾時")), qPrintable(finished.first().at(4).toString()));
    }

    // 基本傳輸：雙方互相找到，256 KB 隨機資料完整送達並存檔
    void peerLoopbackTransfer()
    {
        QTemporaryDir dir;
        PeerServiceOptions a = loopbackOptions(QStringLiteral("A"), 45611, 45612, dir.filePath(QStringLiteral("a")));
        PeerServiceOptions b = loopbackOptions(QStringLiteral("B"), 45612, 45611, dir.filePath(QStringLiteral("b")));
        PeerService peerA(a), peerB(b);
        QString error;
        QVERIFY2(peerA.start(&error), qPrintable(error));
        QVERIFY2(peerB.start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(!peerA.peers().isEmpty() && !peerB.peers().isEmpty(), 5000);

        QSignalSpy received(&peerB, &PeerService::itemReceived);
        QSignalSpy finished(&peerA, &PeerService::sendFinished);
        QByteArray payload(256 * 1024, Qt::Uninitialized);
        QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(payload.data()), payload.size() / 4);
        TransferHeader header;
        header.kind = QStringLiteral("file");
        header.name = QStringLiteral("blob.bin");
        peerA.send(peerA.peers().first().id, header, payload);

        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QVERIFY2(finished.first().at(1).toBool(), qPrintable(finished.first().at(4).toString()));
        QTRY_COMPARE_WITH_TIMEOUT(received.size(), 1, 5000);
        const ReceivedItem item = received.first().first().value<ReceivedItem>();
        QVERIFY(item.integrityOk);
        QFile saved(item.filePath);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), payload);
    }

// 以下是測試用的輔助函式與類別
private:
    // 建立測試用的片段：有網址時模擬來自 Chrome，沒有時模擬來自記事本
    static PocketItem makeItem(const QString &id, const QString &text, const QString &url)
    {
        PocketItem item;
        item.id = id;
        item.kind = QStringLiteral("text");
        item.text = text;
        item.capturedAt = QDateTime::currentDateTime();
        item.source.url = url;
        item.source.urlMethod = url.isEmpty() ? QString() : QStringLiteral("cf_html");
        item.source.windowTitle = url.isEmpty() ? QStringLiteral("無標題 - 記事本") : QStringLiteral("文章 - Google Chrome");
        item.source.processName = url.isEmpty() ? QStringLiteral("notepad.exe") : QStringLiteral("chrome.exe");
        return item;
    }

    // 模擬的接收端：在 127.0.0.1 上向傳送端宣告自己，之後每 everyMs 毫秒讀 chunk 個位元組
    // （everyMs 為 0 時完全不讀也不回覆，用來模擬停滯）
    struct SlowReceiver
    {
        QTcpServer server;
        QTimer pump;
        QTcpSocket *socket = nullptr;
        FrameDecoder decoder;

        bool start(quint16 senderDiscoveryPort, qint64 chunk, int everyMs)
        {
            if (!server.listen(QHostAddress::LocalHost))
                return false;
            QObject::connect(&server, &QTcpServer::newConnection, &server, [this, chunk, everyMs] {
                socket = server.nextPendingConnection();
                socket->setReadBufferSize(chunk);
                if (everyMs <= 0)
                    return;
                QObject::connect(&pump, &QTimer::timeout, socket, [this, chunk] {
                    decoder.feed(socket->read(chunk));
                    if (decoder.finished()) {
                        pump.stop();
                        socket->write("OK\n");
                    }
                });
                pump.start(everyMs);
            });
            const QByteArray hello = QJsonDocument(QJsonObject{{QStringLiteral("app"), QStringLiteral("EdgeFlow")},
                                                               {QStringLiteral("v"), 1},
                                                               {QStringLiteral("id"), QStringLiteral("slow")},
                                                               {QStringLiteral("name"), QStringLiteral("Slow")},
                                                               {QStringLiteral("tcp"), int(server.serverPort())}})
                                         .toJson(QJsonDocument::Compact);
            QUdpSocket udp;
            return udp.writeDatagram(hello, QHostAddress::LocalHost, senderDiscoveryPort) == hello.size();
        }
    };

    // 本機測試用的 PeerService 設定：只綁定 127.0.0.1，直接把 hello 送給對方的探索埠
    static PeerServiceOptions loopbackOptions(const QString &name, quint16 port, quint16 targetPort, const QString &dir)
    {
        PeerServiceOptions o;
        o.deviceName = name;
        o.bindAddress = QHostAddress::LocalHost;
        o.discoveryPort = port;
        o.discoveryTargets = {{QHostAddress::LocalHost, targetPort}};
        o.receiveDir = dir;
        o.announceIntervalMs = 200;
        return o;
    }
};

// QTEST_MAIN 產生 main()，執行所有測試案例；moc 檔提供 Q_OBJECT 需要的程式碼
QTEST_MAIN(TestCore)
#include "tst_core.moc"
