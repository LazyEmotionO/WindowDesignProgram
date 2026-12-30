// ============================================================================
// tst_mainwindow.cpp：口袋主視窗的視窗層測試（QtTest）
// ----------------------------------------------------------------------------
// 建立真正的 MainWindow，用 QTest 直接把滑鼠點擊與按鍵事件送進元件，
// 驗證多選、刪除、右鍵選單、兩個視窗互傳並保留出處、檔案內容保存、
// 預覽連結交給系統開啟、刪除時把收到的檔案移到資源回收筒等流程。
// 請以 QT_QPA_PLATFORM=offscreen 執行：視窗不會出現在螢幕上，
// 也不會用到真實的滑鼠、鍵盤與剪貼簿。
// ============================================================================
#include "appoptions.h"
#include "mainwindow.h"
#include "pocketstore.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QMimeData>
#include <QUrl>
#include <QHostAddress>
#include <QImage>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QTreeWidget>

#include <memory>

// 測試開始時的口袋內容（兩個出處群組）：
//   Group A：alpha one、alpha two
//   Group B：beta one、beta two
// 攔截 QDesktopServices::openUrl()：測試時記下要開啟的網址，不會真的開啟程式或檔案總管
class UrlCatcher : public QObject
{
    Q_OBJECT
public slots:
    // 由 QDesktopServices::setUrlHandler() 指定：系統要開啟網址時改呼叫這裡
    void open(const QUrl &url) { urls.append(url); }

public:
    QList<QUrl> urls;  // 依點擊順序記下的網址
};

class TestMainWindow : public QObject
{
    Q_OBJECT

private:
    // 建立測試用的文字片段
    static PocketItem makeItem(const QString &id, const QString &text, const QString &windowTitle)
    {
        PocketItem item;
        item.id = id;
        item.kind = QStringLiteral("text");
        item.text = text;
        item.capturedAt = QDateTime::currentDateTime();
        item.source.windowTitle = windowTitle;
        item.source.processName = QStringLiteral("test.exe");
        return item;
    }

    // 以下輔助函式用來找出視窗裡的元件：片段清單、某一列、群組標題、動作
    QTreeWidget *tree() const { return m_window->findChild<QTreeWidget *>(); }

    QTreeWidgetItem *row(const QString &text) const
    {
        const QList<QTreeWidgetItem *> found = tree()->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
        return found.value(0);
    }

    QTreeWidgetItem *groupHeader(const QString &title) const
    {
        for (int g = 0; g < tree()->topLevelItemCount(); ++g) {
            if (tree()->topLevelItem(g)->text(0).contains(title))
                return tree()->topLevelItem(g);
        }
        return nullptr;
    }

    QAction *action(const QString &prefix) const
    {
        for (QAction *a : m_window->findChildren<QAction *>()) {
            if (a->text().startsWith(prefix))
                return a;
        }
        return nullptr;
    }

    // 在指定視窗中找文字以 prefix 開頭的動作
    static QAction *actionOf(const QWidget &window, const QString &prefix)
    {
        for (QAction *a : window.findChildren<QAction *>()) {
            if (a->text().startsWith(prefix))
                return a;
        }
        return nullptr;
    }

    // 網路測試用的設定：只綁定 127.0.0.1，直接把 hello 送給對方；關閉感應條、快捷鍵與剪貼簿
    static AppOptions networkOptions(const QString &dir, const QString &name, quint16 port, quint16 target)
    {
        AppOptions o;
        o.dataDir = dir;
        o.deviceName = name;
        o.enableStrips = false;
        o.enableHotkey = false;
        o.touchClipboard = false;
        o.loopbackOnly = true;
        o.discoveryPort = port;
        o.discoveryTargets = {{QHostAddress(QHostAddress::LocalHost), target}};
        return o;
    }

    // 找出文字以 prefix 開頭的片段列（跳過群組標題）
    static QTreeWidgetItem *rowStartingWith(QTreeWidget *tree, const QString &prefix)
    {
        const QList<QTreeWidgetItem *> found = tree->findItems(prefix, Qt::MatchStartsWith | Qt::MatchRecursive);
        for (QTreeWidgetItem *item : found) {
            if (item->parent())
                return item;  // 有 parent 的才是片段，沒有 parent 的是群組標題
        }
        return nullptr;
    }

    // 目前清單上所有片段的文字（依順序）
    QStringList rows() const
    {
        QStringList names;
        for (int g = 0; g < tree()->topLevelItemCount(); ++g) {
            for (int c = 0; c < tree()->topLevelItem(g)->childCount(); ++c)
                names << tree()->topLevelItem(g)->child(c)->text(0);
        }
        return names;
    }

    // 模擬點擊某一列（可以加上 Ctrl、Shift）
    void click(QTreeWidgetItem *item, Qt::KeyboardModifiers modifiers = {})
    {
        QVERIFY(item);
        QTest::mouseClick(tree()->viewport(), Qt::LeftButton, modifiers, tree()->visualItemRect(item).center());
    }

    // 自動回答下一個跳出的確認視窗，並記錄是否真的有跳出來。
    // singleShot(0) 會在確認視窗的事件迴圈開始後才執行，所以找得到那個視窗。
    void answerNextMessageBox(QMessageBox::StandardButton answer)
    {
        m_sawMessageBox = false;
        QTimer::singleShot(0, this, [this, answer] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                m_sawMessageBox = true;
                box->button(answer)->click();
            }
        });
    }

    QTemporaryDir m_dir;  // 每次測試的資料夾（測試結束自動刪除）
    std::unique_ptr<MainWindow> m_window;  // 受測的主視窗
    bool m_sawMessageBox = false;  // 是否跳出過確認視窗

private slots:
    // 每個測試開始前：寫入四個片段的口袋檔，建立主視窗（關閉感應條、網路與快捷鍵）
    void init()
    {
        PocketStore store;
        store.add(makeItem(QStringLiteral("a1"), QStringLiteral("alpha one"), QStringLiteral("Group A")));
        store.add(makeItem(QStringLiteral("a2"), QStringLiteral("alpha two"), QStringLiteral("Group A")));
        store.add(makeItem(QStringLiteral("b1"), QStringLiteral("beta one"), QStringLiteral("Group B")));
        store.add(makeItem(QStringLiteral("b2"), QStringLiteral("beta two"), QStringLiteral("Group B")));
        QVERIFY(store.save(m_dir.filePath(QStringLiteral("pocket.json"))));

        AppOptions options;
        options.dataDir = m_dir.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        m_window = std::make_unique<MainWindow>(options);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        QCOMPARE(rows().size(), 4);
    }

    void cleanup() { m_window.reset(); }  // 每個測試結束後關閉主視窗

    // Ctrl+點選可以選取多筆；刪除動作顯示數量，預覽列出選了哪些
    void ctrlClickSelectsSeveralSnippets()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        QCOMPARE(tree()->selectedItems().size(), 2);
        QCOMPARE(action(QStringLiteral("刪除"))->text(), QStringLiteral("刪除 2 個片段(&D)"));
        QVERIFY(m_window->findChild<QTextBrowser *>()->toPlainText().contains(QStringLiteral("已選取 2 個片段")));
    }

    // 複製只能用在單一片段：選了多筆時變成不可用
    void singleSnippetActionsAreDisabledForSeveral()
    {
        click(row(QStringLiteral("alpha one")));
        QVERIFY(action(QStringLiteral("複製"))->isEnabled());
        click(row(QStringLiteral("alpha two")), Qt::ControlModifier);
        QVERIFY(!action(QStringLiteral("複製"))->isEnabled());
    }

    // 一次刪除多筆會先確認；按「否」就不刪
    void batchDeleteAsksAndCanBeCancelled()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        answerNextMessageBox(QMessageBox::No);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(m_sawMessageBox);
        QCOMPARE(rows().size(), 4);
    }

    // 確認後刪除所有選取的片段
    void batchDeleteRemovesAllSelected()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(m_sawMessageBox);
        QCOMPARE(rows(), (QStringList{QStringLiteral("alpha two"), QStringLiteral("beta one")}));
    }

    // Shift 範圍選取跨過群組標題時，不會把整組都選進來
    void shiftRangeDoesNotPullInWholeGroup()
    {
        // alpha two 到 beta one 的範圍跨過「Group B」標題；beta two 必須保留
        click(row(QStringLiteral("alpha two")));
        click(row(QStringLiteral("beta one")), Qt::ShiftModifier);
        QCOMPARE(tree()->selectedItems().size(), 2);
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QCOMPARE(rows(), (QStringList{QStringLiteral("alpha one"), QStringLiteral("beta two")}));
    }

    // Ctrl+A 選取所有片段
    void ctrlASelectsEverySnippet()
    {
        click(row(QStringLiteral("alpha one")));
        QTest::keyClick(tree(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(tree()->selectedItems().size(), 4);  // 群組標題不能選取，所以只有 4 個片段
        QCOMPARE(action(QStringLiteral("刪除"))->text(), QStringLiteral("刪除 4 個片段(&D)"));
    }

    // 只刪一筆時不需要確認
    void singleDeleteNeedsNoConfirmation()
    {
        click(row(QStringLiteral("beta one")));
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(!m_sawMessageBox);
        QCOMPARE(rows().size(), 3);
        QVERIFY(!rows().contains(QStringLiteral("beta one")));
    }

    // 在群組標題按右鍵會選取整組
    void rightClickOnGroupHeaderSelectsTheGroup()
    {
        QTreeWidgetItem *header = groupHeader(QStringLiteral("Group B"));
        QVERIFY(header);
        QTimer::singleShot(0, this, [] {
            if (QWidget *popup = QApplication::activePopupWidget())
                popup->close();
        });
        emit tree()->customContextMenuRequested(tree()->visualItemRect(header).center());
        QCOMPARE(tree()->selectedItems().size(), 2);
        QVERIFY(row(QStringLiteral("beta one"))->isSelected());
        QVERIFY(row(QStringLiteral("beta two"))->isSelected());
    }

    // 兩個視窗在本機互傳：接收端顯示片段原本的出處，而不只是傳送端的名稱
    void sentSnippetsKeepTheirProvenance()
    {
        // 兩個視窗透過 127.0.0.1 互傳。接收端必須顯示片段原本是在哪裡擷取的，
        // 而不是只顯示哪台電腦傳的。
        QTemporaryDir senderDir;
        QTemporaryDir receiverDir;
        PocketStore store;
        PocketItem web = makeItem(QStringLiteral("web"), QStringLiteral("Backpropagation sample"),
                                  QStringLiteral("Backpropagation - Wikipedia - Google Chrome"));
        web.source.processName = QStringLiteral("chrome.exe");
        web.source.url = QStringLiteral("https://en.wikipedia.org/wiki/Backpropagation");
        web.source.urlMethod = QStringLiteral("cf_html");
        web.capturedAt = QDateTime(QDate(2026, 12, 1), QTime(10, 20, 30));
        store.add(web);
        QImage picture(60, 40, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        PocketItem shot = makeItem(QStringLiteral("shot"), QString(), QStringLiteral("Spec.pdf - Adobe Acrobat"));
        shot.kind = QStringLiteral("image");
        shot.imagePath = senderDir.filePath(QStringLiteral("shot.png"));
        QVERIFY(picture.save(shot.imagePath));
        store.add(shot);
        QVERIFY(store.save(senderDir.filePath(QStringLiteral("pocket.json"))));

        MainWindow sender(networkOptions(senderDir.path(), QStringLiteral("Sender-PC"), 45701, 45702));
        MainWindow receiver(networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45702, 45701));
        sender.show();
        receiver.show();
        auto *senderTree = sender.findChild<QTreeWidget *>();
        auto *receiverTree = receiver.findChild<QTreeWidget *>();
        auto *receiverPreview = receiver.findChild<QTextBrowser *>();
        QTRY_VERIFY_WITH_TIMEOUT(sender.findChild<QListWidget *>()->currentItem() != nullptr, 5000);
        QAction *send = actionOf(sender, QStringLiteral("傳送到"));
        QVERIFY(send);

        // 1）從網頁擷取的文字
        senderTree->setCurrentItem(rowStartingWith(senderTree, QStringLiteral("Backpropagation sample")));
        QTRY_VERIFY(send->isEnabled());
        send->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(rowStartingWith(receiverTree, QStringLiteral("Backpropagation sample")), 5000);
        QTreeWidgetItem *text = rowStartingWith(receiverTree, QStringLiteral("Backpropagation sample"));
        QVERIFY2(!text->parent()->text(0).contains(QStringLiteral("來自")), qPrintable(text->parent()->text(0)));
        receiverTree->setCurrentItem(text);
        QString preview = receiverPreview->toPlainText();
        QVERIFY2(preview.contains(QStringLiteral("https://en.wikipedia.org/wiki/Backpropagation")), qPrintable(preview));
        QVERIFY(preview.contains(QStringLiteral("chrome.exe")));
        QVERIFY(preview.contains(QStringLiteral("2026-12-01 10:20:30")));
        QVERIFY(preview.contains(QStringLiteral("傳送自")));
        QVERIFY(preview.contains(QStringLiteral("Sender-PC")));

        // 2）從 PDF 擷取的截圖
        senderTree->setCurrentItem(rowStartingWith(senderTree, QStringLiteral("[圖片]")));
        QTRY_VERIFY(send->isEnabled());
        send->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(rowStartingWith(receiverTree, QStringLiteral("[圖片]")), 5000);
        QTreeWidgetItem *image = rowStartingWith(receiverTree, QStringLiteral("[圖片]"));
        QVERIFY2(image->parent()->text(0).contains(QStringLiteral("Spec.pdf")), qPrintable(image->parent()->text(0)));
        receiverTree->setCurrentItem(image);
        preview = receiverPreview->toPlainText();
        QVERIFY2(preview.contains(QStringLiteral("Spec.pdf - Adobe Acrobat")), qPrintable(preview));
        QVERIFY(preview.contains(QStringLiteral("Sender-PC")));
    }

    // 收進口袋的檔案保留完整內容：預覽顯示全文，刪掉原檔後內容仍在，刪除片段時清掉複本
    // 找出預覽區中文字為 text 的連結在畫面上的位置（viewport 座標）
    static QPoint anchorPoint(QTextBrowser *browser, const QString &text)
    {
        // 逐段（block）、逐片（fragment）走訪文件；同一片段內的文字格式相同
        QTextDocument *doc = browser->document();
        for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const QTextFragment fragment = it.fragment();
                // 是連結（<a href>）而且文字符合，就取它第一個字所在的矩形中心
                if (fragment.charFormat().isAnchor() && fragment.text().contains(text)) {
                    QTextCursor cursor(doc);
                    cursor.setPosition(fragment.position() + 1);
                    return browser->cursorRect(cursor).center();
                }
            }
        }
        return {};  // 找不到：回傳空座標，由呼叫端判定失敗
    }

    // 預覽區的「開啟檔案」「開啟所在資料夾」要交給系統開啟（預設程式、檔案總管），
    // 不能在預覽區裡把檔案當成文件顯示（PDF 會變成亂碼，資料夾則沒有反應）
    void previewLinksAreOpenedBySystem()
    {
        // 準備：在暫存的口袋資料夾裡放一個 PDF 複本（放在 files/<id>/ 下，和實際收進口袋時相同）
        QTemporaryDir data;
        const QString pdf = data.filePath(QStringLiteral("files/p1/規格書.pdf"));
        QDir().mkpath(QFileInfo(pdf).absolutePath());
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n1 0 obj\n"); // 二進位內容，模擬 PDF
        file.close();

        // 建立一筆指向這個 PDF 的檔案片段，存成 pocket.json，讓主視窗啟動時讀進來
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("p1"), QString(), QStringLiteral("規格書.pdf - 檔案總管"));
        item.kind = QStringLiteral("files");
        item.files = {pdf};
        store.add(item);
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;  // 只測預覽區：不開感應條、網路與快捷鍵
        MainWindow window(options);
        window.show();  // 要真的排版過，連結才有畫面座標可以點
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        // 選取這筆片段，預覽區應出現「開啟檔案」「開啟所在資料夾」兩個連結
        auto *list = window.findChild<QTreeWidget *>();
        list->setCurrentItem(list->findItems(QStringLiteral("[檔案] 規格書.pdf"), Qt::MatchExactly | Qt::MatchRecursive).value(0));
        auto *preview = window.findChild<QTextBrowser *>();
        QVERIFY(preview->toPlainText().contains(QStringLiteral("開啟檔案")));

        // 攔截 file:// 網址的開啟動作，再用滑鼠事件實際點擊兩個連結
        UrlCatcher catcher;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &catcher, "open");
        const auto clickLink = [&](const QString &text) {
            const QPoint at = anchorPoint(preview, text);
            QVERIFY2(!at.isNull(), qPrintable(text));
            QTest::mouseClick(preview->viewport(), Qt::LeftButton, {}, at);
        };
        clickLink(QStringLiteral("開啟檔案"));
        clickLink(QStringLiteral("開啟所在資料夾"));
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));  // 還原，避免影響其他測試

        // 預期：檔案與資料夾都交給系統開啟，而且預覽區仍停在原本的內容（沒有被換成檔案本身）
        QCOMPARE(catcher.urls.size(), 2);
        QCOMPARE(catcher.urls.at(0), QUrl::fromLocalFile(pdf));
        QCOMPARE(catcher.urls.at(1), QUrl::fromLocalFile(QFileInfo(pdf).absolutePath()));
        QVERIFY2(preview->toPlainText().contains(QStringLiteral("開啟所在資料夾")), "預覽區不應被換成檔案內容");
    }

    void capturedFileKeepsItsFullContent()
    {
        // 口袋保存自己的複本：原檔刪掉之後內容仍然存在
        QTemporaryDir outside;
        const QString original = outside.filePath(QStringLiteral("report.txt"));
        QFile file(original);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QStringLiteral("期末報告內容\n第二行").toUtf8());
        file.close();

        auto *mime = new QMimeData;  // offscreen 模式下是程式內部的剪貼簿，不是系統真正的剪貼簿
        mime->setUrls({QUrl::fromLocalFile(original)});
        QGuiApplication::clipboard()->setMimeData(mime);
        action(QStringLiteral("剪貼簿收進口袋"))->trigger();

        QTreeWidgetItem *captured = nullptr;
        QTRY_VERIFY((captured = row(QStringLiteral("[檔案] report.txt"))) != nullptr);
        tree()->setCurrentItem(captured);
        auto *preview = m_window->findChild<QTextBrowser *>();
        QVERIFY2(preview->toPlainText().contains(QStringLiteral("期末報告內容")), qPrintable(preview->toPlainText()));
        QVERIFY(preview->toPlainText().contains(QDir::toNativeSeparators(original)));  // 預覽顯示原始位置

        const QDir pocketFiles(m_dir.filePath(QStringLiteral("files")));
        QVERIFY(QFile::remove(original));
        tree()->setCurrentItem(row(QStringLiteral("alpha one")));
        tree()->setCurrentItem(row(QStringLiteral("[檔案] report.txt")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("第二行")));

        const QStringList copies = pocketFiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(copies.size(), 1);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(!row(QStringLiteral("[檔案] report.txt")));
        QVERIFY(!pocketFiles.exists(copies.first()));  // 刪除片段時一併刪除口袋的複本
    }

    // 刪除片段時，口袋資料夾以外的檔案（例如收到的檔案）不會被刪
    void deletingNeverTouchesFilesOutsideThePocket()
    {
        QTemporaryDir downloads;
        const QString received = downloads.filePath(QStringLiteral("received.txt"));
        QFile file(received);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep me");
        file.close();

        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("r1"), QString(), QStringLiteral("Group R"));
        item.kind = QStringLiteral("files");
        item.files = {received};
        store.add(item);
        QTemporaryDir data;
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        MainWindow window(options);
        auto *list = window.findChild<QTreeWidget *>();
        list->setCurrentItem(list->findItems(QStringLiteral("[檔案] received.txt"), Qt::MatchExactly | Qt::MatchRecursive).value(0));
        QVERIFY(m_window);  // 保留 init() 建立的主視窗；這個測試只使用自己建立的 window
        actionOf(window, QStringLiteral("刪除"))->trigger();
        QVERIFY(list->findItems(QStringLiteral("[檔案] received.txt"), Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
        QVERIFY(QFile::exists(received));
    }

    // 準備一筆檔案片段：檔案放在接收資料夾（<data>/received/）裡，並存成 pocket.json。
    // receivedFrom 不是空字串時，代表這筆是從別台電腦收到的。回傳檔案路徑；失敗回傳空字串。
    static QString prepareReceiveFolderItem(const QTemporaryDir &data, const QString &name, const QString &receivedFrom)
    {
        const QString path = data.filePath(QStringLiteral("received/") + name);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return {};
        file.write("received content");
        file.close();

        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("r1"), QString(), name + QStringLiteral(" - 檔案總管"));
        item.kind = QStringLiteral("files");
        item.files = {path};
        item.receivedFrom = receivedFrom;
        store.add(item);
        return store.save(data.filePath(QStringLiteral("pocket.json"))) ? path : QString();
    }

    // 只開口袋視窗本身的設定（不開感應條、網路與快捷鍵），資料放在 data 裡
    static AppOptions pocketOnlyOptions(const QTemporaryDir &data)
    {
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        return options;
    }

    // 選取清單中標籤為 label 的片段，按下「刪除」
    static void deleteByLabel(MainWindow &window, const QString &label)
    {
        auto *list = window.findChild<QTreeWidget *>();
        list->setCurrentItem(list->findItems(label, Qt::MatchExactly | Qt::MatchRecursive).value(0));
        actionOf(window, QStringLiteral("刪除"))->trigger();
    }

    // 刪除「從別台電腦收到」的檔案片段：接收資料夾裡的檔案移到資源回收筒（刪錯還能還原）。
    // 用假的資源回收筒記下要移動的檔案，不會真的丟進使用者的資源回收筒。
    void deletingReceivedFileMovesItToTrash()
    {
        QTemporaryDir data;
        const QString received = prepareReceiveFolderItem(data, QStringLiteral("報告.pdf"), QStringLiteral("另一台電腦"));
        QVERIFY(!received.isEmpty());
        MainWindow window(pocketOnlyOptions(data));
        QStringList trashed;
        window.setTrashHandler([&trashed](const QString &path) {
            trashed.append(path);
            return true;
        });

        deleteByLabel(window, QStringLiteral("[檔案] 報告.pdf"));

        QCOMPARE(trashed, QStringList{received});
        QVERIFY2(window.statusBar()->currentMessage().contains(QStringLiteral("資源回收筒")),
                 qPrintable(window.statusBar()->currentMessage()));
    }

    // 收到的檔案正被其他程式開啟、無法移到資源回收筒時：檔案留著，狀態列說明是哪個檔案
    void receivedFileThatCannotBeTrashedIsReported()
    {
        QTemporaryDir data;
        const QString received = prepareReceiveFolderItem(data, QStringLiteral("報告.pdf"), QStringLiteral("另一台電腦"));
        QVERIFY(!received.isEmpty());
        MainWindow window(pocketOnlyOptions(data));
        window.setTrashHandler([](const QString &) { return false; });  // 模擬移動失敗

        deleteByLabel(window, QStringLiteral("[檔案] 報告.pdf"));

        QVERIFY(QFile::exists(received));
        QVERIFY2(window.statusBar()->currentMessage().contains(QStringLiteral("報告.pdf")),
                 qPrintable(window.statusBar()->currentMessage()));
    }

    // 自己收集的片段（沒有「傳送自」）即使檔案剛好位在接收資料夾，也不能被移到資源回收筒
    void ownSnippetInReceiveFolderIsNeverTrashed()
    {
        QTemporaryDir data;
        const QString path = prepareReceiveFolderItem(data, QStringLiteral("自己的.pdf"), QString());
        QVERIFY(!path.isEmpty());
        MainWindow window(pocketOnlyOptions(data));
        QStringList trashed;
        window.setTrashHandler([&trashed](const QString &file) {
            trashed.append(file);
            return true;
        });

        deleteByLabel(window, QStringLiteral("[檔案] 自己的.pdf"));

        QVERIFY(trashed.isEmpty());
        QVERIFY(QFile::exists(path));
    }

    // 在已選取的範圍內按右鍵，保留原本的多選
    void rightClickInsideSelectionKeepsIt()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        QTimer::singleShot(0, this, [] {
            if (QWidget *popup = QApplication::activePopupWidget())
                popup->close();
        });
        emit tree()->customContextMenuRequested(tree()->visualItemRect(row(QStringLiteral("alpha one"))).center());
        QCOMPARE(tree()->selectedItems().size(), 2);
    }
};

// 產生 main() 並執行所有測試案例
QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
