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
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QStatusBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTimer>
#include <QTreeWidget>

#include <memory>

// 代替系統接收「開啟網址／檔案」的要求，只記錄不執行
class UrlRecorder : public QObject
{
    Q_OBJECT

public:
    QList<QUrl> opened;

public slots:
    void open(const QUrl &url) { opened.append(url); }
};

// 測試開始時的口袋內容（兩個出處群組）：
//   Group A：alpha one、alpha two
//   Group B：beta one、beta two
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

    // 收到的 PDF：預覽不顯示亂碼；「開啟檔案」「開啟所在資料夾」交給系統開啟，預覽區內容不變；
    // 出處網址如果是 file:// 之類的本機程式，點了也不會執行
    void previewLinksOpenOutsideThePreview()
    {
        QTemporaryDir data;
        const QString pdf = data.filePath(QStringLiteral("期末 報告#1.pdf"));
        QFile file(pdf);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("%PDF-1.4\n1 0 obj << /Type /Catalog >> endobj\n");  // 開頭全是英文字的 PDF 最容易被誤認成文字檔
        file.close();
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("p1"), QString(), QStringLiteral("Group P"));
        item.kind = QStringLiteral("files");
        item.files = {pdf};
        item.source.url = QStringLiteral("file:///C:/Windows/System32/calc.exe");
        store.add(item);
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        MainWindow window(options);
        window.show();
        auto *list = window.findChild<QTreeWidget *>();
        list->setCurrentItem(rowStartingWith(list, QStringLiteral("[檔案]")));
        auto *preview = window.findChild<QTextBrowser *>();
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains(QStringLiteral("無法在這裡預覽")), 65000);  // 內容不完整的 PDF：等轉檔失敗
        const QString before = preview->toPlainText();
        QVERIFY2(!before.contains(QStringLiteral("/Catalog")), qPrintable(before));

        // 攔下「交給系統開啟」的要求，記錄開了什麼，不會真的開啟程式
        UrlRecorder recorder;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &recorder, "open");
        const auto clickLink = [preview](const QString &text) {
            const QTextCursor found = preview->document()->find(text);
            QVERIFY(!found.isNull());
            QTextCursor inside(preview->document());
            inside.setPosition(found.selectionStart() + 1);
            preview->setTextCursor(inside);
            preview->ensureCursorVisible();
            QTest::mouseClick(preview->viewport(), Qt::LeftButton, {}, preview->cursorRect(inside).center());
        };
        clickLink(QStringLiteral("開啟檔案"));
        QCOMPARE(preview->toPlainText(), before);
        QCOMPARE(recorder.opened.size(), 1);
        QCOMPARE(recorder.opened.last().toLocalFile(), pdf);
        clickLink(QStringLiteral("開啟所在資料夾"));
        QCOMPARE(preview->toPlainText(), before);
        QCOMPARE(recorder.opened.size(), 2);
        QCOMPARE(QDir(recorder.opened.last().toLocalFile()), QDir(data.path()));
        clickLink(QStringLiteral("calc.exe"));
        QCOMPARE(preview->toPlainText(), before);
        QCOMPARE(recorder.opened.size(), 2);  // 沒有開啟
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
    }

    // 點 Windows 通知：PDF、Word、PPT、單一網址直接開啟；純文字、多個網址、圖片、其他檔案、一次多項則開口袋。
    // 第一次來自不認識的 IP：先跳出確認視窗，選「信任並開啟」才開啟並記住這台電腦，之後就直接開啟
    void clickingNotificationOpensTheRightThing()
    {
        QTemporaryDir senderDir;
        QTemporaryDir receiverDir;
        const auto write = [&senderDir](const QString &name, const QByteArray &data) {
            const QString path = senderDir.filePath(name);
            QFile file(path);
            if (file.open(QIODevice::WriteOnly))
                file.write(data);
            return path;
        };
        QImage picture(8, 8, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(senderDir.filePath(QStringLiteral("pic.png"))));

        struct Case { QString id; QString text; QString file; QString opens; };  // opens 為空字串：應該開口袋
        const QList<Case> cases{
            {QStringLiteral("t0"), {}, write(QStringLiteral("first.pdf"), "%PDF-1.4 x"), QStringLiteral("first.pdf")},  // 不認識的 IP：確認後開啟
            {QStringLiteral("t1"), {}, write(QStringLiteral("a.pdf"), "%PDF-1.4 x"), QStringLiteral("a.pdf")},
            {QStringLiteral("t2"), {}, write(QStringLiteral("b.docx"), "x"), QStringLiteral("b.docx")},
            {QStringLiteral("t3"), {}, write(QStringLiteral("c.pptx"), "x"), QStringLiteral("c.pptx")},
            {QStringLiteral("t4"), QStringLiteral("https://example.com/page?a=1"), {}, QStringLiteral("https://example.com/page?a=1")},
            {QStringLiteral("t5"), QStringLiteral("hello text"), {}, {}},
            {QStringLiteral("t6"), QStringLiteral("https://a.example https://b.example"), {}, {}},
            {QStringLiteral("t7"), {}, senderDir.filePath(QStringLiteral("pic.png")), {}},
            {QStringLiteral("t8"), {}, write(QStringLiteral("d.zip"), "PK"), {}},
            {QStringLiteral("t9"), {}, write(QStringLiteral("e.exe"), "%PDF-MZ"), {}},
            {QStringLiteral("t10"), {}, write(QStringLiteral("fake.pdf"), "MZ"), {}},
        };
        PocketStore store;
        for (const Case &c : cases) {
            PocketItem item = makeItem(c.id, c.text, QStringLiteral("Group ") + c.id);
            if (!c.file.isEmpty()) {
                item.kind = QStringLiteral("files");
                item.files = {c.file};
            }
            store.add(item);
        }
        QVERIFY(store.save(senderDir.filePath(QStringLiteral("pocket.json"))));
        MainWindow sender(networkOptions(senderDir.path(), QStringLiteral("Sender-PC"), 45711, 45712));
        MainWindow receiver(networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45712, 45711));
        QTRY_VERIFY_WITH_TIMEOUT(sender.findChild<QListWidget *>()->currentItem() != nullptr, 5000);
        auto *senderTree = sender.findChild<QTreeWidget *>();
        QAction *send = actionOf(sender, QStringLiteral("傳送到"));

        UrlRecorder recorder;
        const QStringList schemes{QStringLiteral("file"), QStringLiteral("http"), QStringLiteral("https")};
        for (const QString &scheme : schemes)
            QDesktopServices::setUrlHandler(scheme, &recorder, "open");
        const auto notification = [&receiver] { return receiver.property("lastNotification").toString(); };
        const auto clickTray = [&receiver] { QVERIFY(QMetaObject::invokeMethod(&receiver, "onTrayMessageClicked")); };
        const auto sendItemAt = [&](int index) {
            receiver.setProperty("lastNotification", QString());
            senderTree->setCurrentItem(senderTree->topLevelItem(index)->child(0));
            send->trigger();
        };
        for (int i = 0; i < cases.size(); ++i) {
            receiver.hide();
            recorder.opened.clear();
            sendItemAt(i);
            QTRY_VERIFY_WITH_TIMEOUT(!notification().isEmpty(), 5000);
            // 第一次收到標示「不認識的 IP」；選了信任之後就不再標示
            QCOMPARE(notification().contains(QStringLiteral("不認識")), i == 0);
            if (i == 0)
                answerNextMessageBox(QMessageBox::Yes);  // 「信任並開啟」
            clickTray();
            QCOMPARE(m_sawMessageBox, i == 0);  // 只有不認識的電腦才會詢問
            m_sawMessageBox = false;
            QVERIFY2(receiver.isVisible() == cases.at(i).opens.isEmpty(), qPrintable(cases.at(i).id));
            QCOMPARE(recorder.opened.size(), cases.at(i).opens.isEmpty() ? 0 : 1);
            if (!cases.at(i).opens.isEmpty())
                QVERIFY2(recorder.opened.first().toString().endsWith(cases.at(i).opens), qPrintable(recorder.opened.first().toString()));
        }

        // 同一則通知再點一次：不會重複開同一個檔案，只開口袋
        receiver.hide();
        recorder.opened.clear();
        clickTray();
        QVERIFY(receiver.isVisible());
        QVERIFY(recorder.opened.isEmpty());

        // 短時間內收到兩項：不知道點的是哪一則，開口袋讓使用者選
        receiver.hide();
        sendItemAt(0);
        QTRY_VERIFY_WITH_TIMEOUT(!notification().isEmpty(), 5000);
        sendItemAt(3);
        QTRY_VERIFY_WITH_TIMEOUT(notification().contains(QStringLiteral("共收到 2 項")), 5000);
        clickTray();
        QVERIFY(receiver.isVisible());
        QVERIFY(recorder.opened.isEmpty());
        for (const QString &scheme : schemes)
            QDesktopServices::unsetUrlHandler(scheme);
    }

    // 收到 PDF 時先在背景轉好：點開時不用等，馬上看到頁面
    void receivedPdfIsReadyBeforeItIsOpened()
    {
        QTemporaryDir senderDir;
        QTemporaryDir receiverDir;
        const QString pdf = senderDir.filePath(QStringLiteral("slides.pdf"));
        {
            QPdfWriter writer(pdf);
            QPainter painter(&writer);
            painter.drawText(1000, 1000, QStringLiteral("Page 1"));
        }
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("s1"), QString(), QStringLiteral("Group S"));
        item.kind = QStringLiteral("files");
        item.files = {pdf};
        store.add(item);
        QVERIFY(store.save(senderDir.filePath(QStringLiteral("pocket.json"))));
        MainWindow sender(networkOptions(senderDir.path(), QStringLiteral("Sender-PC"), 45707, 45708));
        MainWindow receiver(networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45708, 45707));
        QVERIFY(!actionOf(receiver, QStringLiteral("收到 Word、PPT 時先準備預覽"))->isChecked());  // 預設關閉
        auto *senderTree = sender.findChild<QTreeWidget *>();
        auto *receiverTree = receiver.findChild<QTreeWidget *>();
        QSignalSpy prepared(receiver.findChild<PdfPreview *>(), &PdfPreview::finished);
        QTRY_VERIFY_WITH_TIMEOUT(sender.findChild<QListWidget *>()->currentItem() != nullptr, 5000);
        senderTree->setCurrentItem(rowStartingWith(senderTree, QStringLiteral("[檔案]")));
        actionOf(sender, QStringLiteral("傳送到"))->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(prepared.size(), 1, 65000);  // 還沒點開就已經轉好
        receiverTree->setCurrentItem(rowStartingWith(receiverTree, QStringLiteral("[檔案]")));
        QVERIFY(receiver.findChild<QTextBrowser *>()->toPlainText().contains(QStringLiteral("第 1 頁，共 1 頁")));
        QCOMPARE(prepared.size(), 1);
    }

    // 選到 Word 檔並停留一下就自動轉換；有密碼或損壞的檔案說明原因，並可以再試一次
    void officeFilesArePreviewedAutomatically()
    {
        QTemporaryDir data;
        const QString path = data.filePath(QStringLiteral("report.docx"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a zip file");
        file.close();
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("w1"), QString(), QStringLiteral("Group W"));
        item.kind = QStringLiteral("files");
        item.files = {path};
        store.add(item);
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        MainWindow window(options);
        auto *list = window.findChild<QTreeWidget *>();
        auto *preview = window.findChild<QTextBrowser *>();
        list->setCurrentItem(rowStartingWith(list, QStringLiteral("[檔案]")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("正在用 Word 產生預覽")));
        QTRY_VERIFY(preview->toPlainText().contains(QStringLiteral("有密碼或已損壞")));
        emit preview->anchorClicked(QUrl(QStringLiteral("edgeflow-preview:0")));  // 再試一次：檔案沒變，結果相同
        QVERIFY(preview->toPlainText().contains(QStringLiteral("有密碼或已損壞")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("再試一次")));
        emit preview->anchorClicked(QUrl(QStringLiteral("edgeflow-preview:9")));  // 不存在的編號：忽略
    }

    // PDF 直接在口袋裡顯示：只顯示第一頁，並標示總頁數
    void pdfPagesAreShownInThePocket()
    {
        QTemporaryDir data;
        const QString pdf = data.filePath(QStringLiteral("報告 $(x) 'a' #1.pdf"));  // 檔名帶特殊符號也要正常
        {
            QPdfWriter writer(pdf);
            QPainter painter(&writer);
            for (int i = 1; i <= 32; ++i) {
                if (i > 1)
                    writer.newPage();
                painter.drawText(1000, 1000, QStringLiteral("Page %1").arg(i));
            }
        }
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("p1"), QString(), QStringLiteral("Group P"));
        item.kind = QStringLiteral("files");
        item.files = {pdf};
        store.add(item);
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        AppOptions options;
        options.dataDir = data.path();
        options.enableStrips = false;
        options.enableNetwork = false;
        options.enableHotkey = false;
        MainWindow window(options);
        window.show();
        auto *list = window.findChild<QTreeWidget *>();
        auto *preview = window.findChild<QTextBrowser *>();
        list->setCurrentItem(rowStartingWith(list, QStringLiteral("[檔案]")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("正在產生 PDF 預覽")));
        QTRY_VERIFY_WITH_TIMEOUT(preview->toPlainText().contains(QStringLiteral("第 1 頁，共 32 頁")), 65000);
        QCOMPARE(preview->toHtml().count(QStringLiteral("<img ")), PdfPreview::kMaxPages);
        QVERIFY(preview->toPlainText().contains(QStringLiteral("只顯示第一頁")));
    }

    // 標成重要後排到清單最上面，選取維持不變；可以多選一起改；重新開啟後仍然保留
    void importantSnippetsMoveToTheTop()
    {
        // 依完整文字找動作（「重要程度」選單本身也以「重要」開頭）
        const auto level = [this](const QString &text) -> QAction * {
            for (QAction *a : m_window->findChildren<QAction *>()) {
                if (a->text() == text)
                    return a;
            }
            return nullptr;
        };
        click(row(QStringLiteral("beta two")));
        level(QStringLiteral("重要"))->trigger();
        QCOMPARE(rows(), QStringList({QStringLiteral("beta two"), QStringLiteral("beta one"), QStringLiteral("alpha one"), QStringLiteral("alpha two")}));
        QCOMPARE(tree()->selectedItems().size(), 1);
        QCOMPARE(tree()->selectedItems().first()->text(0), QStringLiteral("beta two"));
        QVERIFY(!row(QStringLiteral("beta two"))->icon(0).isNull());
        QVERIFY(row(QStringLiteral("beta one"))->icon(0).isNull());
        QVERIFY(level(QStringLiteral("重要"))->isChecked());

        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        level(QStringLiteral("不急"))->trigger();
        QCOMPARE(rows(), QStringList({QStringLiteral("alpha two"), QStringLiteral("alpha one"), QStringLiteral("beta one"), QStringLiteral("beta two")}));
        QCOMPARE(tree()->selectedItems().size(), 2);

        QTest::qWait(600);  // 等自動存檔（400 ms）
        PocketStore saved;
        QVERIFY(saved.load(m_dir.filePath(QStringLiteral("pocket.json"))));
        QCOMPARE(saved.find(QStringLiteral("b2"))->importance, -1);
        click(row(QStringLiteral("alpha one")));  // 最後不按 Ctrl 點一下：清掉 Qt 記住的 Ctrl 狀態，才不會影響下一個測試
    }

    // 收到別台電腦的內容時，通知寫明電腦名稱、IP 與內容；網址只顯示網站名稱；可以關閉，設定會記住
    void receivingShowsWhichComputerSentIt()
    {
        QTemporaryDir senderDir;
        QTemporaryDir receiverDir;
        PocketStore store;
        store.add(makeItem(QStringLiteral("n1"), QStringLiteral("first note"), QStringLiteral("Group N")));
        store.add(makeItem(QStringLiteral("n2"), QStringLiteral("second note"), QStringLiteral("Group N")));
        store.add(makeItem(QStringLiteral("n3"), QStringLiteral("https://tw.news.yahoo.com/%E5%BF%AB%E8%A8%8A-%E6%81%AD%E5%96%9C-074200710.html"), QStringLiteral("Group N")));
        store.add(makeItem(QStringLiteral("n5"), QStringLiteral("https://a.example/1\nhttps://a.example/2"), QStringLiteral("Group N")));
        store.add(makeItem(QStringLiteral("n6"), QStringLiteral("https://b.example/1\r\n\r\nhttps://c.example/2 https://b.example/3\n"), QStringLiteral("Group N")));
        store.add(makeItem(QStringLiteral("n4"), QStringLiteral("看這個 https://example.com/a"), QStringLiteral("Group N")));
        QVERIFY(store.save(senderDir.filePath(QStringLiteral("pocket.json"))));

        MainWindow sender(networkOptions(senderDir.path(), QStringLiteral("Sender-PC"), 45703, 45704));
        MainWindow receiver(networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45704, 45703));
        sender.show();
        receiver.show();
        auto *senderTree = sender.findChild<QTreeWidget *>();
        auto *receiverTree = receiver.findChild<QTreeWidget *>();
        QTRY_VERIFY_WITH_TIMEOUT(sender.findChild<QListWidget *>()->currentItem() != nullptr, 5000);
        QAction *send = actionOf(sender, QStringLiteral("傳送到"));
        QVERIFY(send);

        // 傳一項並等通知出現，回傳通知內容
        const auto notification = [&receiver] { return receiver.property("lastNotification").toString(); };
        const auto sendAndWait = [&](const QString &prefix) {
            receiver.setProperty("lastNotification", QString());
            senderTree->setCurrentItem(rowStartingWith(senderTree, prefix));
            send->trigger();
            for (int i = 0; i < 100 && notification().isEmpty(); ++i)
                QTest::qWait(50);
            return notification();
        };
        const QString first = sendAndWait(QStringLiteral("first note"));
        QVERIFY2(first.contains(QStringLiteral("Sender-PC")) && first.contains(QStringLiteral("127.0.0.1")), qPrintable(first));
        const QString second = sendAndWait(QStringLiteral("second note"));
        QVERIFY(second.contains(QStringLiteral("文字（11 字）")) && second.contains(QStringLiteral("共收到 2 項")));

        // 網址只顯示網站名稱；多個網址顯示數量，不同網站加上「等」；一段話裡夾著網址仍算文字
        QVERIFY(sendAndWait(QStringLiteral("https://tw.news")).contains(QStringLiteral("\n網址：tw.news.yahoo.com\n")));
        QVERIFY(sendAndWait(QStringLiteral("https://a.example")).contains(QStringLiteral("\n2 個網址：a.example\n")));
        QVERIFY(sendAndWait(QStringLiteral("https://b.example")).contains(QStringLiteral("\n3 個網址：b.example 等\n")));
        QVERIFY(sendAndWait(QStringLiteral("看這個")).contains(QStringLiteral("\n文字（")));

        // 點通知：收到好幾項，開口袋並選取最新的一項
        QVERIFY(QMetaObject::invokeMethod(&receiver, "onTrayMessageClicked"));
        QVERIFY(receiverTree->currentItem()->text(0).startsWith(QStringLiteral("看這個")));

        // 關閉提醒：東西照樣收進口袋，但沒有通知
        QAction *alert = actionOf(receiver, QStringLiteral("收到內容時跳出提醒"));
        QVERIFY(alert && alert->isChecked());  // 預設開啟
        alert->trigger();
        receiver.setProperty("lastNotification", QString());
        senderTree->setCurrentItem(rowStartingWith(senderTree, QStringLiteral("second note")));
        send->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(receiverTree->findItems(QStringLiteral("second note"), Qt::MatchExactly | Qt::MatchRecursive).size(), 2, 5000);
        QVERIFY(notification().isEmpty());

        // 設定會記住：用同一個資料夾重新開啟，仍然是關閉的
        {
            AppOptions again = networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45704, 45703);
            again.enableNetwork = false;
            MainWindow reopened(again);
            QVERIFY(!actionOf(reopened, QStringLiteral("收到內容時跳出提醒"))->isChecked());
        }

        // 重新開啟提醒：又會通知
        alert->trigger();
        QVERIFY(!sendAndWait(QStringLiteral("first note")).isEmpty());
    }

    // 收進口袋的檔案保留完整內容：預覽顯示全文，刪掉原檔後內容仍在，刪除片段時清掉複本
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

    // 測試機第一次收到主力機傳來的檔案，點通知時選「先在口袋查看」：不直接開檔、也不記成信任，
    // 但口袋裡的「開啟檔案」「開啟所在資料夾」要能直接用
    void firstFileFromUnknownComputerOpensFromThePocket()
    {
        QTemporaryDir senderDir;
        QTemporaryDir receiverDir;
        const QString pdf = senderDir.filePath(QStringLiteral("report.pdf"));
        QFile out(pdf);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write("%PDF-1.4 x");
        out.close();
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("f1"), QString(), QStringLiteral("Group F"));
        item.kind = QStringLiteral("files");
        item.files = {pdf};
        store.add(item);
        QVERIFY(store.save(senderDir.filePath(QStringLiteral("pocket.json"))));
        MainWindow sender(networkOptions(senderDir.path(), QStringLiteral("Sender-PC"), 45731, 45732));
        MainWindow receiver(networkOptions(receiverDir.path(), QStringLiteral("Receiver-PC"), 45732, 45731));
        QTRY_VERIFY_WITH_TIMEOUT(sender.findChild<QListWidget *>()->currentItem() != nullptr, 5000);

        // 主力機傳送；測試機跳出「不認識的 IP」通知
        auto *senderTree = sender.findChild<QTreeWidget *>();
        senderTree->setCurrentItem(rowStartingWith(senderTree, QStringLiteral("[檔案]")));
        actionOf(sender, QStringLiteral("傳送到"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!receiver.property("lastNotification").toString().isEmpty(), 5000);
        QVERIFY(receiver.property("lastNotification").toString().contains(QStringLiteral("不認識")));

        // 點通知：跳出確認視窗，選「先在口袋查看」→ 開口袋並選取它，不直接開檔
        UrlRecorder recorder;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &recorder, "open");
        receiver.hide();
        answerNextMessageBox(QMessageBox::No);
        QVERIFY(QMetaObject::invokeMethod(&receiver, "onTrayMessageClicked"));
        QVERIFY(m_sawMessageBox);
        QVERIFY(receiver.isVisible());
        QVERIFY(recorder.opened.isEmpty());

        // 在口袋裡用滑鼠點預覽區的兩個連結：都要交給系統開啟
        auto *preview = receiver.findChild<QTextBrowser *>();
        const auto clickLink = [preview](const QString &text) {
            const QTextCursor found = preview->document()->find(text);
            QVERIFY2(!found.isNull(), qPrintable(text));
            QTextCursor inside(preview->document());
            inside.setPosition(found.selectionStart() + 1);
            preview->setTextCursor(inside);
            preview->ensureCursorVisible();
            QTest::mouseClick(preview->viewport(), Qt::LeftButton, {}, preview->cursorRect(inside).center());
        };
        clickLink(QStringLiteral("開啟檔案"));
        clickLink(QStringLiteral("開啟所在資料夾"));
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
        QVERIFY2(recorder.opened.size() == 2, qPrintable(receiver.statusBar()->currentMessage()));
        QCOMPARE(QFileInfo(recorder.opened.at(0).toLocalFile()).fileName(), QStringLiteral("report.pdf"));

        // 沒有選信任：同一台電腦再傳一次，通知仍標示「不認識的 IP」
        receiver.setProperty("lastNotification", QString());
        actionOf(sender, QStringLiteral("傳送到"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!receiver.property("lastNotification").toString().isEmpty(), 5000);
        QVERIFY(receiver.property("lastNotification").toString().contains(QStringLiteral("不認識")));
    }

    // 用 Ctrl+點一下取消選取後，預覽區仍顯示游標所在的片段；
    // 它自己的「開啟所在資料夾」要能開，不能被當成陌生連結擋下來
    void previewLinksStillWorkAfterSelectionIsCleared()
    {
        QTemporaryDir data;
        const QString file = data.filePath(QStringLiteral("files/n1/notes.txt"));
        QDir().mkpath(QFileInfo(file).absolutePath());
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write("hello");
        out.close();
        PocketStore store;
        PocketItem item = makeItem(QStringLiteral("n1"), QString(), QStringLiteral("Group N"));
        item.kind = QStringLiteral("files");
        item.files = {file};
        store.add(item);
        QVERIFY(store.save(data.filePath(QStringLiteral("pocket.json"))));
        MainWindow window(pocketOnlyOptions(data));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // 選取片段，再按住 Ctrl 點同一列：取消選取，但它仍是目前項目，預覽內容不變
        auto *list = window.findChild<QTreeWidget *>();
        QTreeWidgetItem *row = rowStartingWith(list, QStringLiteral("[檔案]"));
        list->setCurrentItem(row);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::ControlModifier, list->visualItemRect(row).center());
        QVERIFY(list->selectedItems().isEmpty());
        auto *preview = window.findChild<QTextBrowser *>();
        QVERIFY(preview->toPlainText().contains(QStringLiteral("開啟所在資料夾")));

        // 點「開啟所在資料夾」：應該交給系統開啟（攔截下來記錄，不會真的開檔案總管）
        UrlRecorder recorder;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &recorder, "open");
        emit preview->anchorClicked(QUrl::fromLocalFile(QFileInfo(file).absolutePath()));
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
        QCOMPARE(recorder.opened.size(), 1);
        QVERIFY2(!window.statusBar()->currentMessage().contains(QStringLiteral("為了安全")),
                 qPrintable(window.statusBar()->currentMessage()));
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
