#include "appoptions.h"
#include "mainwindow.h"
#include "pocketstore.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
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
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeWidget>

#include <memory>

// Pocket list with two source groups:
//   Group A: alpha one, alpha two
//   Group B: beta one, beta two
class TestMainWindow : public QObject
{
    Q_OBJECT

private:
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

    static QAction *actionOf(const QWidget &window, const QString &prefix)
    {
        for (QAction *a : window.findChildren<QAction *>()) {
            if (a->text().startsWith(prefix))
                return a;
        }
        return nullptr;
    }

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

    static QTreeWidgetItem *rowStartingWith(QTreeWidget *tree, const QString &prefix)
    {
        const QList<QTreeWidgetItem *> found = tree->findItems(prefix, Qt::MatchStartsWith | Qt::MatchRecursive);
        for (QTreeWidgetItem *item : found) {
            if (item->parent())
                return item; // a snippet, not a group header
        }
        return nullptr;
    }

    QStringList rows() const
    {
        QStringList names;
        for (int g = 0; g < tree()->topLevelItemCount(); ++g) {
            for (int c = 0; c < tree()->topLevelItem(g)->childCount(); ++c)
                names << tree()->topLevelItem(g)->child(c)->text(0);
        }
        return names;
    }

    void click(QTreeWidgetItem *item, Qt::KeyboardModifiers modifiers = {})
    {
        QVERIFY(item);
        QTest::mouseClick(tree()->viewport(), Qt::LeftButton, modifiers, tree()->visualItemRect(item).center());
    }

    // Answers the next modal message box (if one opens) and remembers that it did.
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

    QTemporaryDir m_dir;
    std::unique_ptr<MainWindow> m_window;
    bool m_sawMessageBox = false;

private slots:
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

    void cleanup() { m_window.reset(); }

    void ctrlClickSelectsSeveralSnippets()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        QCOMPARE(tree()->selectedItems().size(), 2);
        QCOMPARE(action(QStringLiteral("刪除"))->text(), QStringLiteral("刪除 2 個片段(&D)"));
        QVERIFY(m_window->findChild<QTextBrowser *>()->toPlainText().contains(QStringLiteral("已選取 2 個片段")));
    }

    void singleSnippetActionsAreDisabledForSeveral()
    {
        click(row(QStringLiteral("alpha one")));
        QVERIFY(action(QStringLiteral("複製"))->isEnabled());
        click(row(QStringLiteral("alpha two")), Qt::ControlModifier);
        QVERIFY(!action(QStringLiteral("複製"))->isEnabled());
    }

    void batchDeleteAsksAndCanBeCancelled()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        answerNextMessageBox(QMessageBox::No);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(m_sawMessageBox);
        QCOMPARE(rows().size(), 4);
    }

    void batchDeleteRemovesAllSelected()
    {
        click(row(QStringLiteral("alpha one")));
        click(row(QStringLiteral("beta two")), Qt::ControlModifier);
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(m_sawMessageBox);
        QCOMPARE(rows(), (QStringList{QStringLiteral("alpha two"), QStringLiteral("beta one")}));
    }

    void shiftRangeDoesNotPullInWholeGroup()
    {
        // alpha two .. beta one crosses the "Group B" header; beta two must stay.
        click(row(QStringLiteral("alpha two")));
        click(row(QStringLiteral("beta one")), Qt::ShiftModifier);
        QCOMPARE(tree()->selectedItems().size(), 2);
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QCOMPARE(rows(), (QStringList{QStringLiteral("alpha one"), QStringLiteral("beta two")}));
    }

    void ctrlASelectsEverySnippet()
    {
        click(row(QStringLiteral("alpha one")));
        QTest::keyClick(tree(), Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(tree()->selectedItems().size(), 4); // headers are not selectable
        QCOMPARE(action(QStringLiteral("刪除"))->text(), QStringLiteral("刪除 4 個片段(&D)"));
    }

    void singleDeleteNeedsNoConfirmation()
    {
        click(row(QStringLiteral("beta one")));
        answerNextMessageBox(QMessageBox::Yes);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(!m_sawMessageBox);
        QCOMPARE(rows().size(), 3);
        QVERIFY(!rows().contains(QStringLiteral("beta one")));
    }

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

    void sentSnippetsKeepTheirProvenance()
    {
        // Two windows talk over loopback. The receiver must show where each snippet was
        // originally captured, not just which computer sent it.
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

        // 1) text captured from a web page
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

        // 2) a screenshot taken from a PDF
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

    void capturedFileKeepsItsFullContent()
    {
        // The pocket keeps its own copy: the content stays even after the original is gone.
        QTemporaryDir outside;
        const QString original = outside.filePath(QStringLiteral("report.txt"));
        QFile file(original);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QStringLiteral("期末報告內容\n第二行").toUtf8());
        file.close();

        auto *mime = new QMimeData; // offscreen platform: an in-process clipboard, not the real one
        mime->setUrls({QUrl::fromLocalFile(original)});
        QGuiApplication::clipboard()->setMimeData(mime);
        action(QStringLiteral("剪貼簿收進口袋"))->trigger();

        QTreeWidgetItem *captured = nullptr;
        QTRY_VERIFY((captured = row(QStringLiteral("[檔案] report.txt"))) != nullptr);
        tree()->setCurrentItem(captured);
        auto *preview = m_window->findChild<QTextBrowser *>();
        QVERIFY2(preview->toPlainText().contains(QStringLiteral("期末報告內容")), qPrintable(preview->toPlainText()));
        QVERIFY(preview->toPlainText().contains(QDir::toNativeSeparators(original))); // original location is shown

        const QDir pocketFiles(m_dir.filePath(QStringLiteral("files")));
        QVERIFY(QFile::remove(original));
        tree()->setCurrentItem(row(QStringLiteral("alpha one")));
        tree()->setCurrentItem(row(QStringLiteral("[檔案] report.txt")));
        QVERIFY(preview->toPlainText().contains(QStringLiteral("第二行")));

        const QStringList copies = pocketFiles.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(copies.size(), 1);
        action(QStringLiteral("刪除"))->trigger();
        QVERIFY(!row(QStringLiteral("[檔案] report.txt")));
        QVERIFY(!pocketFiles.exists(copies.first())); // the pocket's copy is removed with the snippet
    }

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
        QVERIFY(m_window); // keep the fixture alive; only `window` is used here
        actionOf(window, QStringLiteral("刪除"))->trigger();
        QVERIFY(list->findItems(QStringLiteral("[檔案] received.txt"), Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
        QVERIFY(QFile::exists(received));
    }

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

QTEST_MAIN(TestMainWindow)
#include "tst_mainwindow.moc"
