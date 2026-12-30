// ============================================================================
// mainwindow.cpp：口袋主視窗的實作
// ----------------------------------------------------------------------------
// 本檔依功能分成幾個區塊：
//   匿名命名空間     PocketTree（片段清單）與預覽、出處相關的輔助函式
//   建構與解構       建立介面、讀取口袋、連接各模組的訊號
//   介面建立與初始化 QAction、選單、工具列、清單、裝置面板、系統匣、網路、快捷鍵、感應條
//   收集與傳送       放下、收進口袋、讀網址、傳送、接收
//   畫面更新         清單、預覽、裝置清單、狀態列
//   選單動作         開啟、另存、匯出、刪除、複製、結束
//   資料位置         口袋檔、截圖、檔案複本、接收資料夾
// 主要資料流：
//   拖到左邊 → EdgeStrip::contentDropped → onContentDropped → addToPocket → PocketStore
//   拖到右邊 → onContentDropped → sendCaptured → sendContent → PeerService::send
//   收到內容 → PeerService::itemReceived → onItemReceived → PocketStore + 剪貼簿
//   PocketStore::changed → refreshTree / updateStatus / 自動存檔
// ============================================================================
#include "mainwindow.h"

#include "edgestrip.h"
#include "globalhotkey.h"
#include "screenedges.h"
#include "filestore.h"
#include "testlog.h"
#include "uiaurl.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTextBrowser>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <functional>

// 匿名命名空間：只在本檔使用的常數、類別與輔助函式
namespace {

constexpr int kStripThickness = 2;  // 感應條待命時的厚度（邏輯像素）
constexpr int kMinEdgeLength = 200;  // 比 200 邏輯像素短的邊緣不放感應條
const QString kReceiveAlertKey = QStringLiteral("receiveAlert");  // settings.ini 中「收到內容時跳出提醒」的欄位名稱
const QString kPreviewScheme = QStringLiteral("edgeflow-preview");  // 預覽區「再試一次」連結使用的自訂網址開頭
const QString kPrepareOfficeKey = QStringLiteral("prepareOfficePreview");  // settings.ini 中「收到 Word、PPT 時先準備預覽」的欄位名稱
const QString kKnownSendersKey = QStringLiteral("knownSenders");  // settings.ini 中「信任的電腦」清單（名稱|IP），在確認視窗選「信任並開啟」時加入
constexpr int kTrayRecentMs = 30000;  // Windows 通知出現後 30 秒內點，才直接開啟檔案
constexpr int kIdRole = Qt::UserRole;  // 清單項目中存放 ID 的資料角色（Qt::UserRole 是自訂資料的起始編號）

// PocketTree：口袋的片段清單，繼承 QTreeWidget 並加上兩個功能：
//   1. 片段可以拖出去（拖進 Word、檔案總管，或拖到右邊緣傳送）
//   2. Ctrl+C 複製整個片段（圖片、含格式的文字或檔案），而不是只複製那一行字
class PocketTree : public QTreeWidget
{
public:
    using MimeProvider = std::function<QMimeData *(const QString &id)>;  // 依片段 ID 產生拖曳資料的函式（由 MainWindow 提供）

    explicit PocketTree(MimeProvider provider, QWidget *parent = nullptr)
        : QTreeWidget(parent)
        , m_provider(std::move(provider))
    {
        // 只允許從清單拖出去，不接受拖進來
        setDragEnabled(true);
        setDragDropMode(QAbstractItemView::DragOnly);
    }

    void setCopyHandler(std::function<void()> handler) { m_onCopy = std::move(handler); }  // 設定按下 Ctrl+C 時要執行的動作

protected:
    // 清單元件內建的 Ctrl+C 只會複製那一行的文字。
    // 在 ShortcutOverride 事件中接受 Ctrl+C，代表「這個按鍵由我自己處理」，
    // Qt 就會把它當成一般按鍵送到下面的 keyPressEvent()。
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent *>(event)->matches(QKeySequence::Copy)) {
            event->accept();
            return true;
        }
        return QTreeWidget::event(event);
    }

    // 收到 Ctrl+C：呼叫複製函式；其他按鍵照原本的方式處理（方向鍵、Delete……）
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->matches(QKeySequence::Copy)) {
            if (m_onCopy)
                m_onCopy();
            event->accept();
            return;
        }
        QTreeWidget::keyPressEvent(event);
    }

    // 拖曳時可能提供的格式：純文字、HTML、檔案清單
    QStringList mimeTypes() const override
    {
        return {QStringLiteral("text/plain"), QStringLiteral("text/html"), QStringLiteral("text/uri-list")};
    }

    // 開始拖曳時，Qt 會呼叫這裡取得拖曳資料
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
    {
        if (items.isEmpty())
            return nullptr;
        // 選了多筆時，只拖滑鼠按住的那一筆（目前項目）；群組標題沒有片段 ID，不能拖
        const QTreeWidgetItem *item = items.contains(currentItem()) ? currentItem() : items.first();
        const QString id = item->data(0, kIdRole).toString();
        return id.isEmpty() ? nullptr : m_provider(id);
    }

private:
    MimeProvider m_provider;  // 產生拖曳資料的函式
    std::function<void()> m_onCopy;  // Ctrl+C 的處理函式
};

// 把片段的出處轉成傳輸標頭的出處欄位；種類、檔名與內容由呼叫端再補上
TransferHeader provenanceHeader(const SourceInfo &source, const QDateTime &capturedAt)
{
    TransferHeader header;
    header.sourceTitle = source.windowTitle;
    header.sourceProcess = source.processName;
    header.sourceUrl = source.url;
    header.sourceUrlMethod = source.urlMethod;
    header.capturedAt = capturedAt.toString(Qt::ISODateWithMs);
    return header;
}

// 這些片段之中，有沒有從別台電腦收到的檔案或圖片（刪除時會移到資源回收筒，確認視窗要先說明）
bool containsReceivedFiles(const QList<PocketItem> &items)
{
    for (const PocketItem &item : items) {
        if (!item.receivedFrom.isEmpty() && (item.kind == QLatin1String("image") || !item.files.isEmpty()))
            return true;
    }
    return false;
}

constexpr int kSendUrlWaitMs = 1500;  // 傳送前最多等 1.5 秒讀瀏覽器網址列，讀不到就照樣送出
constexpr qint64 kMaxPocketCopyBytes = 200LL * 1024 * 1024;  // 單次收進口袋的檔案複本上限（200 MB），超過的保留原位置

// 產生預覽區中一個檔案的 HTML：圖片直接顯示、文字檔顯示內容、其他檔案顯示大小與類型，
// 並附上「開啟檔案」「開啟所在資料夾」連結
QString filePreviewHtml(const QString &path)
{
    const QFileInfo info(path);
    const QString native = QDir::toNativeSeparators(path).toHtmlEscaped();
    const QString folderLink = QStringLiteral("<a href=\"%1\">開啟所在資料夾</a>")
                                   .arg(QUrl::fromLocalFile(info.absolutePath()).toString().toHtmlEscaped());
    QString html = QStringLiteral("<h4>%1</h4>").arg(info.fileName().toHtmlEscaped());
    // 資料夾：不預覽內容，只提供開啟位置的連結
    if (info.isDir())
        return html + QStringLiteral("<p>資料夾（沒有複製進口袋）：<code>%1</code><br>%2</p>").arg(native, folderLink);

    // 讀取檔案資訊；找不到檔案時顯示提示
    const FilePreview preview = previewFile(path);
    if (!preview.exists)
        return html + QStringLiteral("<p>找不到檔案：<code>%1</code></p>").arg(native);

    QStringList facts{formatFileSize(preview.size)};
    if (!preview.typeName.isEmpty())
        facts.append(preview.typeName.toHtmlEscaped());
    QStringList links;
    if (!isRunnableFile(path))  // 程式與腳本不提供一鍵開啟，避免誤執行
        links.append(QStringLiteral("<a href=\"%1\">開啟檔案</a>").arg(QUrl::fromLocalFile(path).toString().toHtmlEscaped()));
    links.append(folderLink);
    html += QStringLiteral("<p><span style=\"color:gray\">%1</span>　%2</p>")
                .arg(facts.join(QStringLiteral(" · ")), links.join(QStringLiteral("　")));

    // 依類型顯示內容。檔案內容都經過 toHtmlEscaped() 跳脫，避免內容裡的 < > 被當成 HTML 解讀
    if (preview.isImage) {
        html += QStringLiteral("<p><img src=\"%1\" width=\"420\"></p>").arg(QUrl::fromLocalFile(path).toString());
    } else if (preview.isText) {
        html += QStringLiteral("<pre style=\"white-space: pre-wrap\">%1</pre>").arg(preview.text.toHtmlEscaped());
        if (preview.truncated)
            html += QStringLiteral("<p style=\"color:gray\">（檔案較大，只顯示開頭部分；完整內容請按「開啟檔案」）</p>");
    } else if (!PdfPreview::isPdf(path) && PdfPreview::officeApp(path).isEmpty()) {  // PDF、Word、PowerPoint 由 MainWindow 接著顯示
        html += QStringLiteral("<p style=\"color:gray\">這種檔案無法在這裡預覽，內容已完整保存，可以按「開啟檔案」用預設程式開啟。</p>");
    }
    return html;
}

// 把網址的取得方式轉成介面上顯示的說明文字
QString methodLabel(const QString &method)
{
    if (method == QLatin1String("cf_html"))
        return QStringLiteral("拖曳資料中的 SourceURL");
    if (method == QLatin1String("uia"))
        return QStringLiteral("UI Automation 讀取網址列");
    if (method == QLatin1String("link"))
        return QStringLiteral("拖曳的連結本身");
    return QStringLiteral("無（僅記錄視窗標題）");
}

// 文字全部都是網址時，回傳這些網址；只要夾雜其他文字就回傳空清單
QList<QUrl> linksIn(const QString &text)
{
    // simplified() 把換行與連續空白都變成一個空格，再用空格切開，每一段檢查一次
    const QStringList parts = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QList<QUrl> links;
    for (const QString &part : parts) {
        const QUrl url(part);
        const bool isWeb = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
        if (!isWeb || url.host().isEmpty())
            return {};
        links.append(url);
    }
    return links;
}

// 通知上對網址的說明；不是網址就回傳空字串
//   一個網址：        「網址：tw.news.yahoo.com」
//   多個、同一個網站：「3 個網址：tw.news.yahoo.com」
//   多個、不同網站：  「3 個網址：tw.news.yahoo.com 等」（顯示第一個網站）
QString describeLinks(const QString &text)
{
    const QList<QUrl> links = linksIn(text);
    if (links.isEmpty())
        return QString();
    const QString first = links.first().host();
    if (links.size() == 1)
        return QStringLiteral("網址：%1").arg(first);
    const bool sameSite = std::all_of(links.cbegin(), links.cend(), [&first](const QUrl &url) { return url.host() == first; });
    return QStringLiteral("%1 個網址：%2%3").arg(links.size()).arg(first, sameSite ? QString() : QStringLiteral(" 等"));
}

// 點通知時可以直接開啟的東西：單一個 PDF、Word、PowerPoint 檔，或單一個網址。
// 其他一律回傳空網址，改成開口袋。用「允許清單」的方式判斷，程式檔與沒列到的類型都不會被直接開啟
QUrl directOpenTarget(const PocketItem &item)
{
    if (item.kind == QLatin1String("text")) {
        const QList<QUrl> links = linksIn(item.text);
        return links.size() == 1 ? links.first() : QUrl();
    }
    if (item.kind != QLatin1String("files") || item.files.size() != 1)
        return QUrl();
    const QString path = item.files.first();
    // PDF 要副檔名與內容都符合：系統是依副檔名決定用什麼程式開啟的
    const bool pdf = QFileInfo(path).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0 && PdfPreview::isPdf(path);
    return pdf || !PdfPreview::officeApp(path).isEmpty() ? QUrl::fromLocalFile(path) : QUrl();
}

// 記住「認識的電腦」用的字串：名稱與 IP 都相同才算同一台
QString senderKey(const QString &name, const QString &address)
{
    return name.simplified() + QLatin1Char('|') + address;
}

// 重要程度的圓點圖示：重要 = 紅色實心、不急 = 灰色空心、普通 = 黃色（只用在選單，清單上不顯示）
QIcon importanceIcon(int importance)
{
    QPixmap pixmap(32, 32);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (importance < 0) {
        painter.setPen(QPen(QColor(0x8A, 0x8F, 0x94), 4));
        painter.setBrush(Qt::NoBrush);
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(importance > 0 ? QColor(0xE5, 0x39, 0x35) : QColor(0xF2, 0xB7, 0x05));
    }
    painter.drawEllipse(QRectF(6, 6, 20, 20));
    return QIcon(pixmap);
}

// 把拖放內容整理成 JSON（只寫進測試紀錄，文字只保留前 200 字）
QJsonObject contentToJson(const ExtractedContent &content)
{
    return QJsonObject{{QStringLiteral("kind"), content.kind},
                       {QStringLiteral("text"), content.text.left(200)},
                       {QStringLiteral("sourceUrl"), content.sourceUrl},
                       {QStringLiteral("urlMethod"), content.urlMethod},
                       {QStringLiteral("files"), QJsonArray::fromStringList(content.files)},
                       {QStringLiteral("formats"), QJsonArray::fromStringList(content.formats)}};
}

} // namespace

// 建構子：建立整個介面並啟動各項功能
MainWindow::MainWindow(const AppOptions &options, QWidget *parent)
    : QMainWindow(parent)
    , m_options(options)
    , m_pdfPreview(this)
    , m_officePreview(this)
{
    setWindowTitle(tr("EdgeFlow 口袋"));
    resize(1000, 640);

    // 1. 建立介面。QAction 要先建立，因為選單、工具列、系統匣都會用到它們
    createActions();
    createMenus();
    createToolBar();
    createCentralWidget();
    createPeerDock();
    createStatusBar();
    createTray();

    // 2. 自動存檔：口袋一有變動就重新整理畫面，並在 400 ms 後存檔
    //    （單次計時器重新 start() 會重新計時，短時間內多次變動只會存一次）
    m_autosave.setSingleShot(true);
    m_autosave.setInterval(400);
    connect(&m_autosave, &QTimer::timeout, this, [this] {
        QString error;
        if (!m_store.save(pocketPath(), &error))
            statusBar()->showMessage(error, 5000);
    });
    connect(&m_store, &PocketStore::changed, this, [this] {
        refreshTree();
        updateStatus();
        m_autosave.start();
    });
    // 3. 讀取上次的口袋
    if (QFileInfo::exists(pocketPath())) {
        QString error;
        if (!m_store.load(pocketPath(), &error))
            statusBar()->showMessage(error, 8000);
    }

    // 4. 拖曳偵測：拖曳開始／結束時通知感應條；游標停在左邊緣時叫出口袋視窗
    connect(&m_dragMonitor, &DragMonitor::draggingChanged, this, &MainWindow::setDragging);
    connect(&m_dragMonitor, &DragMonitor::restingAtEdge, this, [this](ScreenEdge edge) {
        if (edge == ScreenEdge::Left && m_actStrips->isChecked())
            showPocket();
    });
    // 接上或拔掉螢幕時，重新計算感應條的位置
    connect(qApp, &QGuiApplication::screenAdded, this, &MainWindow::rebuildStrips);
    connect(qApp, &QGuiApplication::screenRemoved, this, &MainWindow::rebuildStrips);
    setStripsEnabled(m_options.enableStrips);
    m_dragMonitor.start();

    // 5. 區網服務與全域快捷鍵
    if (m_options.enableNetwork)
        startNetwork();
    setupHotkey();

    // 6. 第一次更新畫面
    refreshTree();
    refreshPeers();
    updateStatus();

    // 記錄感應條位置（測試紀錄用）
    QJsonArray strips;
    for (const EdgeStrip *strip : std::as_const(m_strips)) {
        const QRect r = strip->nativeAnchor();
        strips.append(QJsonObject{{QStringLiteral("edge"), strip->edge() == ScreenEdge::Left ? QStringLiteral("left") : QStringLiteral("right")},
                                  {QStringLiteral("rect"), QJsonArray{r.x(), r.y(), r.width(), r.height()}}});
    }
    TestLog::write(QStringLiteral("started"), {{QStringLiteral("strips"), strips},
                                              {QStringLiteral("tcpPort"), m_peers ? int(m_peers->tcpPort()) : 0}});
}

// 解構子：感應條是沒有 parent 的獨立頂層視窗，不會自動刪除，要自己刪
MainWindow::~MainWindow()
{
    qDeleteAll(m_strips);
}

// ------------------------------------------------------------------ 介面建立與初始化

// 取得圖示：優先使用系統主題圖示（Windows 11 的 Segoe 圖示），沒有時改用 Qt 內建的標準圖示
QIcon MainWindow::themedIcon(QIcon::ThemeIcon name, int fallback) const
{
    const QIcon icon = QIcon::fromTheme(name);
    return icon.isNull() ? style()->standardIcon(QStyle::StandardPixmap(fallback)) : icon;
}

// 建立所有 QAction。每個動作設定：圖示、文字（& 後面的字母是 Alt 快速鍵）、
// 快捷鍵、狀態列提示，並把 triggered 訊號連接到對應的函式
void MainWindow::createActions()
{
    // 檔案：開啟、另存、匯出、離開
    m_actOpen = new QAction(themedIcon(QIcon::ThemeIcon::DocumentOpen, QStyle::SP_DialogOpenButton), tr("開啟口袋檔(&O)…"), this);
    m_actOpen->setShortcut(QKeySequence::Open);
    m_actOpen->setStatusTip(tr("開啟之前另存的口袋檔"));
    connect(m_actOpen, &QAction::triggered, this, &MainWindow::openPocketFile);

    m_actSaveAs = new QAction(themedIcon(QIcon::ThemeIcon::DocumentSaveAs, QStyle::SP_DialogSaveButton), tr("另存口袋檔(&S)…"), this);
    m_actSaveAs->setShortcut(QKeySequence::Save);
    m_actSaveAs->setStatusTip(tr("口袋會自動儲存；這裡可另存一份副本"));
    connect(m_actSaveAs, &QAction::triggered, this, &MainWindow::savePocketFileAs);

    m_actExport = new QAction(themedIcon(QIcon::ThemeIcon::DocumentSend, QStyle::SP_FileDialogDetailedView), tr("匯出 Markdown(&E)…"), this);
    m_actExport->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    m_actExport->setStatusTip(tr("依出處分組，匯出附來源連結的 Markdown 筆記"));
    connect(m_actExport, &QAction::triggered, this, &MainWindow::exportMarkdown);

    m_actQuit = new QAction(themedIcon(QIcon::ThemeIcon::ApplicationExit, QStyle::SP_DialogCloseButton), tr("離開(&X)"), this);
    m_actQuit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    m_actQuit->setStatusTip(tr("關閉 EdgeFlow 與邊緣感應條"));
    connect(m_actQuit, &QAction::triggered, this, &MainWindow::quit);

    // 編輯：刪除、清空
    m_actDelete = new QAction(themedIcon(QIcon::ThemeIcon::EditDelete, QStyle::SP_TrashIcon), tr("刪除片段(&D)"), this);
    m_actDelete->setShortcut(QKeySequence::Delete);
    m_actDelete->setStatusTip(tr("從口袋刪除選取的片段"));
    connect(m_actDelete, &QAction::triggered, this, &MainWindow::deleteSelected);

    m_actClear = new QAction(themedIcon(QIcon::ThemeIcon::EditClear, QStyle::SP_DialogResetButton), tr("清空口袋"), this);
    m_actClear->setStatusTip(tr("刪除口袋中的所有片段"));
    connect(m_actClear, &QAction::triggered, this, &MainWindow::clearPocket);

    // 傳送：傳送選取的片段、傳送剪貼簿（快捷鍵來自命令列設定，預設 Ctrl+Alt+S）
    m_actSend = new QAction(themedIcon(QIcon::ThemeIcon::NetworkWireless, QStyle::SP_ArrowRight), tr("傳送到裝置(&T)"), this);
    m_actSend->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
    m_actSend->setStatusTip(tr("把選取的片段傳到右側清單選取的裝置"));
    connect(m_actSend, &QAction::triggered, this, &MainWindow::sendSelected);

    m_actSendClipboard = new QAction(themedIcon(QIcon::ThemeIcon::EditPaste, QStyle::SP_DialogApplyButton), tr("傳送剪貼簿(&C)"), this);
    m_actSendClipboard->setShortcut(QKeySequence(m_options.hotkey));
    m_actSendClipboard->setStatusTip(tr("把剪貼簿裡的截圖、文字或檔案傳到選取的裝置；在任何程式中按 %1 也可以")
                                         .arg(QKeySequence(m_options.hotkey).toString(QKeySequence::NativeText)));
    connect(m_actSendClipboard, &QAction::triggered, this, &MainWindow::sendClipboard);

    // 複製：把選取的片段放回剪貼簿
    m_actCopy = new QAction(themedIcon(QIcon::ThemeIcon::EditCopy, QStyle::SP_FileDialogContentsView), tr("複製(&C)"), this);
    m_actCopy->setShortcut(QKeySequence::Copy);
    // Ctrl+C 只顯示在選單上：清單自己會處理 Ctrl+C（見 PocketTree），
    // 預覽區也需要 Ctrl+C 複製選取的文字，所以這個快捷鍵不能設成整個視窗都有效
    m_actCopy->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_actCopy->setStatusTip(tr("把選取的片段放回剪貼簿，到 Word、PPT 按 Ctrl+V 貼上（也可以連點兩下）"));
    connect(m_actCopy, &QAction::triggered, this, &MainWindow::copySelected);

    // 剪貼簿收進口袋（預設 Ctrl+Alt+X）
    m_actCaptureClipboard = new QAction(themedIcon(QIcon::ThemeIcon::ListAdd, QStyle::SP_FileDialogNewFolder), tr("剪貼簿收進口袋(&P)"), this);
    m_actCaptureClipboard->setShortcut(QKeySequence(m_options.pocketHotkey));
    m_actCaptureClipboard->setStatusTip(tr("把剪貼簿裡的文字或截圖連同出處收進口袋；在任何程式中按 %1 也可以")
                                            .arg(QKeySequence(m_options.pocketHotkey).toString(QKeySequence::NativeText)));
    connect(m_actCaptureClipboard, &QAction::triggered, this, &MainWindow::captureClipboard);

    // 重新搜尋裝置、感應條開關（可勾選）、關於
    m_actRefreshPeers = new QAction(themedIcon(QIcon::ThemeIcon::ViewRefresh, QStyle::SP_BrowserReload), tr("重新搜尋裝置"), this);
    m_actRefreshPeers->setShortcut(QKeySequence::Refresh);
    m_actRefreshPeers->setStatusTip(tr("重新整理區網內的 EdgeFlow 裝置"));
    connect(m_actRefreshPeers, &QAction::triggered, this, &MainWindow::refreshPeers);

    m_actStrips = new QAction(themedIcon(QIcon::ThemeIcon::ViewFullscreen, QStyle::SP_TitleBarMaxButton), tr("邊緣感應條(&B)"), this);
    m_actStrips->setCheckable(true);
    m_actStrips->setChecked(m_options.enableStrips);
    m_actStrips->setStatusTip(tr("開啟或關閉螢幕左右邊緣的感應條"));
    connect(m_actStrips, &QAction::toggled, this, &MainWindow::setStripsEnabled);

    // 重要程度：三個動作放在同一個子選單，Ctrl+1 / 2 / 3 也可以設定
    m_importanceMenu = new QMenu(tr("重要程度(&I)"), this);
    const auto addImportance = [this](int value, const QString &text, Qt::Key key) {
        auto *act = new QAction(importanceIcon(value), text, this);
        act->setData(value);
        act->setCheckable(true);
        act->setShortcut(QKeySequence(Qt::CTRL | key));
        act->setStatusTip(tr("設定選取片段的重要程度；重要的會排到清單最上面"));
        connect(act, &QAction::triggered, this, [this, value] { setSelectedImportance(value); });
        m_importanceMenu->addAction(act);
        m_importanceActions.append(act);
    };
    addImportance(1, tr("重要"), Qt::Key_1);
    addImportance(0, tr("普通"), Qt::Key_2);
    addImportance(-1, tr("不急"), Qt::Key_3);

    // 收到內容時跳出提醒：預設開啟。每次切換都寫進 settings.ini，下次啟動沿用
    m_actReceiveAlert = new QAction(style()->standardIcon(QStyle::SP_MessageBoxInformation), tr("收到內容時跳出提醒(&N)"), this);
    m_actReceiveAlert->setCheckable(true);
    m_actReceiveAlert->setChecked(QSettings(settingsPath(), QSettings::IniFormat).value(kReceiveAlertKey, true).toBool());
    m_actReceiveAlert->setStatusTip(tr("其他電腦傳東西進來時，跳出 Windows 通知；關閉後仍會接收，只是不跳提醒"));
    connect(m_actReceiveAlert, &QAction::toggled, this, [this](bool enabled) {
        QSettings(settingsPath(), QSettings::IniFormat).setValue(kReceiveAlertKey, enabled);
        statusBar()->showMessage(enabled ? tr("已開啟收到內容的提醒") : tr("已關閉收到內容的提醒（仍會接收）"), 4000);
    });

    // 收到 Word、PPT 時先準備預覽：預設關閉。開啟後，別人傳來的檔案不用點就會自動用 Office 打開，
    // 而傳送目前沒有配對確認，所以要由使用者自己決定（PDF 不經過 Office，一律先準備）
    m_actPrepareOffice = new QAction(tr("收到 Word、PPT 時先準備預覽(&W)"), this);
    m_actPrepareOffice->setCheckable(true);
    m_actPrepareOffice->setChecked(QSettings(settingsPath(), QSettings::IniFormat).value(kPrepareOfficeKey, false).toBool());
    m_actPrepareOffice->setStatusTip(tr("檔案一到就在背景用 Office 轉好，點開時不用等；請只在信任的網路使用"));
    connect(m_actPrepareOffice, &QAction::toggled, this, [this](bool enabled) {
        QSettings(settingsPath(), QSettings::IniFormat).setValue(kPrepareOfficeKey, enabled);
    });

    m_actAbout = new QAction(themedIcon(QIcon::ThemeIcon::HelpAbout, QStyle::SP_MessageBoxInformation), tr("關於 EdgeFlow"), this);
    connect(m_actAbout, &QAction::triggered, this, &MainWindow::about);
}

// 選單列：檔案、編輯、傳送、檢視、說明（&F 表示可以按 Alt+F 開啟）
void MainWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(tr("檔案(&F)"));
    file->addAction(m_actOpen);
    file->addAction(m_actSaveAs);
    file->addAction(m_actExport);
    file->addSeparator();
    file->addAction(m_actQuit);

    QMenu *edit = menuBar()->addMenu(tr("編輯(&E)"));
    edit->addAction(m_actCopy);
    edit->addAction(m_actCaptureClipboard);
    edit->addMenu(m_importanceMenu);
    edit->addSeparator();
    edit->addAction(m_actDelete);
    edit->addAction(m_actClear);

    QMenu *transfer = menuBar()->addMenu(tr("傳送(&T)"));
    transfer->addAction(m_actSendClipboard);
    transfer->addAction(m_actSend);
    transfer->addAction(m_actRefreshPeers);
    transfer->addSeparator();
    transfer->addAction(m_actReceiveAlert);
    transfer->addAction(m_actPrepareOffice);

    m_viewMenu = menuBar()->addMenu(tr("檢視(&V)"));
    m_viewMenu->addAction(m_actStrips);

    QMenu *help = menuBar()->addMenu(tr("說明(&H)"));
    help->addAction(m_actAbout);
}

// 工具列：放常用的動作，用分隔線分成檔案、口袋、傳送、檢視四組
void MainWindow::createToolBar()
{
    QToolBar *bar = addToolBar(tr("常用"));
    bar->setObjectName(QStringLiteral("mainToolBar"));
    bar->addAction(m_actOpen);
    bar->addAction(m_actSaveAs);
    bar->addAction(m_actExport);
    bar->addSeparator();
    bar->addAction(m_actCaptureClipboard);
    bar->addAction(m_actDelete);
    bar->addSeparator();
    bar->addAction(m_actSendClipboard);
    bar->addAction(m_actSend);
    bar->addAction(m_actRefreshPeers);
    bar->addSeparator();
    bar->addAction(m_actStrips);
    bar->addAction(m_actReceiveAlert);
}

// 中央區域：左邊是片段清單（PocketTree），右邊是預覽（QTextBrowser），
// 中間用 QSplitter 分隔，可以拖動調整寬度
void MainWindow::createCentralWidget()
{
    auto *splitter = new QSplitter(this);
    // 建立清單，並提供「依 ID 產生拖曳資料」的函式
    m_tree = new PocketTree([this](const QString &id) -> QMimeData * {
        const PocketItem *item = m_store.find(id);
        TestLog::write(QStringLiteral("pocket_drag_start"), {{QStringLiteral("kind"), item ? item->kind : QString()}});
        return item ? createMimeData(*item, MimePurpose::Drag) : nullptr;
    }, splitter);
    m_tree->setHeaderLabels({tr("片段（依出處分組）"), tr("時間")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    // 可以多選（Ctrl+點選、Shift+點選、Ctrl+A），用來一次刪除多筆
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // 目前項目或選取範圍改變時：更新預覽與狀態列
    const auto selectionChanged = [this] {
        refreshPreview();
        updateStatus();
    };
    connect(m_tree, &QTreeWidget::currentItemChanged, this, selectionChanged);
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, selectionChanged);

    // 把片段放回剪貼簿的三種方式：清單有焦點時按 Ctrl+C（預覽區保留自己的 Ctrl+C
    // 用來複製選取的文字）、連點兩下、右鍵選單
    static_cast<PocketTree *>(m_tree)->setCopyHandler([this] { copySelected(); });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
        if (!item->data(0, kIdRole).toString().isEmpty())
            copySelected();
    });
    // 右鍵選單：在群組標題按右鍵會選取整組；在已選取的範圍內按右鍵會保留多選
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QTreeWidgetItem *item = m_tree->itemAt(pos);
        if (!item)
            return;
        if (item->data(0, kIdRole).toString().isEmpty()) {
            // 群組標題（沒有片段 ID）：選取這一組的全部片段
            m_tree->clearSelection();
            for (int c = 0; c < item->childCount(); ++c)
                item->child(c)->setSelected(true);
        } else if (!item->isSelected()) {
            m_tree->setCurrentItem(item);  // 點在未選取的項目上才改成只選它；點在已選取的範圍內就保留多選
        }
        QMenu menu(this);
        menu.addAction(m_actCopy);
        menu.addAction(m_actSend);
        menu.addMenu(m_importanceMenu);
        menu.addSeparator();
        menu.addAction(m_actDelete);
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    });

    // 預覽區：顯示 HTML；按下連結（網址、開啟檔案）時用系統預設程式開啟。清單與預覽寬度比例 3:4。
    // 不能只用 setOpenExternalLinks(true)：它只處理網頁，遇到 file:/// 會直接在預覽區裡打開，
    // PDF 變成亂碼、資料夾變成空白。所以關掉內建行為，全部交給 openPreviewLink() 處理
    m_preview = new QTextBrowser(splitter);
    m_preview->setOpenLinks(false);
    connect(m_preview, &QTextBrowser::anchorClicked, this, &MainWindow::openPreviewLink);
    // 選到 Word / PowerPoint 並停留 400 ms：開始轉檔
    m_officeDelay.setSingleShot(true);
    m_officeDelay.setInterval(400);
    connect(&m_officeDelay, &QTimer::timeout, this, [this] {
        const PocketItem *item = m_store.find(m_previewItemId);  // 預覽區正在顯示的片段
        if (!item)
            return;
        bool added = false;
        for (const QString &file : item->files) {
            if (!PdfPreview::officeApp(file).isEmpty() && !m_officeRequested.contains(file)) {
                m_officeRequested.append(file);
                added = true;
            }
        }
        if (added)
            refreshPreview();
    });
    // 轉好了：如果使用者還在看這個片段，就更新預覽
    const auto previewReady = [this](const QString &path) {
        const PocketItem *item = m_store.find(m_previewItemId);
        if (item && item->files.contains(path))
            refreshPreview();
    };
    connect(&m_pdfPreview, &PdfPreview::finished, this, previewReady);
    connect(&m_officePreview, &PdfPreview::finished, this, previewReady);
    splitter->addWidget(m_tree);
    splitter->addWidget(m_preview);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 4);
    setCentralWidget(splitter);
}

// 右側「區網裝置」停駐面板：上面是本機資訊（名稱、IP、快捷鍵狀態），下面是找到的裝置清單。
// 面板可以在「檢視」選單中開關。
void MainWindow::createPeerDock()
{
    auto *dock = new QDockWidget(tr("區網裝置"), this);
    dock->setObjectName(QStringLiteral("peerDock"));
    auto *panel = new QWidget(dock);
    auto *layout = new QVBoxLayout(panel);
    m_localDevice = new QLabel(panel);
    m_localDevice->setWordWrap(true);
    m_peerList = new QListWidget(panel);
    layout->addWidget(m_localDevice);
    layout->addWidget(m_peerList);
    dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, dock);
    m_viewMenu->addAction(dock->toggleViewAction());
    // 換選傳送目標時，更新感應條上顯示的目標名稱
    connect(m_peerList, &QListWidget::currentRowChanged, this, [this] {
        for (EdgeStrip *strip : std::as_const(m_strips))
            strip->setTargetLabel(targetPeerName());
    });
}

// 狀態列右側的三個常駐欄位：感應條狀態、裝置數、片段數
void MainWindow::createStatusBar()
{
    m_stripStatus = new QLabel(this);
    m_peerStatus = new QLabel(this);
    m_itemStatus = new QLabel(this);
    statusBar()->addPermanentWidget(m_stripStatus);
    statusBar()->addPermanentWidget(m_peerStatus);
    statusBar()->addPermanentWidget(m_itemStatus);
}

// 系統匣圖示：點一下開啟口袋視窗；右鍵選單提供常用功能
void MainWindow::createTray()
{
    setWindowIcon(themedIcon(QIcon::ThemeIcon::DocumentOpenRecent, QStyle::SP_DirIcon));
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;
    m_tray = new QSystemTrayIcon(windowIcon(), this);
    m_tray->setToolTip(tr("EdgeFlow：把東西拖到螢幕左邊收進口袋，停在右邊傳到其他電腦"));
    auto *menu = new QMenu(this);
    menu->addAction(tr("開啟口袋"), this, &MainWindow::showPocket);
    menu->addAction(m_actCaptureClipboard);
    menu->addAction(m_actSendClipboard);
    menu->addAction(m_actStrips);
    menu->addAction(m_actReceiveAlert);
    menu->addSeparator();
    menu->addAction(m_actQuit);
    m_tray->setContextMenu(menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            showPocket();
    });
    connect(m_tray, &QSystemTrayIcon::messageClicked, this, &MainWindow::onTrayMessageClicked);
    m_tray->show();
    // 關閉主視窗時不要結束程式（感應條與快捷鍵要繼續運作）
    QApplication::setQuitOnLastWindowClosed(false);
}

// 啟動區網服務：依命令列設定建立 PeerService，並連接裝置清單、收到內容、傳送結束三個訊號
void MainWindow::startNetwork()
{
    PeerServiceOptions options;
    options.deviceName = m_options.deviceName;
    options.bindAddress = m_options.loopbackOnly ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(QHostAddress::AnyIPv4);
    options.discoveryPort = m_options.discoveryPort;
    options.tcpPort = m_options.tcpPort;
    options.discoveryTargets = m_options.discoveryTargets;
    options.receiveDir = receiveDir();
    m_peers = new PeerService(options, this);
    connect(m_peers, &PeerService::peersChanged, this, &MainWindow::refreshPeers);
    connect(m_peers, &PeerService::itemReceived, this, &MainWindow::onItemReceived);
    connect(m_peers, &PeerService::sendFinished, this, &MainWindow::onSendFinished);

    QString error;
    // 啟動失敗（例如埠號被佔用）：顯示原因，傳送功能停用
    if (!m_peers->start(&error)) {
        statusBar()->showMessage(error, 10000);
        TestLog::write(QStringLiteral("net_error"), {{QStringLiteral("error"), error}});
        m_localDevice->setText(tr("區網傳送無法啟動：%1").arg(error));
        return;
    }
    // 顯示本機名稱、IP 與 TCP 埠，方便確認兩台電腦是否在同一個網段
    const QStringList addresses = m_options.loopbackOnly ? QStringList{QStringLiteral("127.0.0.1")}
                                                         : PeerService::localIPv4Addresses();
    m_localDevice->setText(tr("本機：%1（IP %2，TCP %3）")
                               .arg(m_peers->deviceName(),
                                    addresses.isEmpty() ? tr("沒有可用的網路") : addresses.join(QStringLiteral("、")))
                               .arg(m_peers->tcpPort()));
    TestLog::write(QStringLiteral("net_started"), {{QStringLiteral("addresses"), QJsonArray::fromStringList(addresses)},
                                                   {QStringLiteral("tcpPort"), int(m_peers->tcpPort())}});
}

// 註冊兩組全域快捷鍵，並把結果（可用或被佔用）顯示在裝置面板
void MainWindow::setupHotkey()
{
    if (!m_options.enableHotkey)
        return;

    QStringList lines;
    bool allOk = true;
    // 註冊一組快捷鍵的共用程式：建立 GlobalHotkey、連接到對應的函式、記錄結果
    const auto registerHotkey = [&](GlobalHotkey *&hotkey, const QString &keysText, void (MainWindow::*slot)(),
                                    const QString &name, const QString &purpose) {
        hotkey = new GlobalHotkey(this);
        connect(hotkey, &GlobalHotkey::activated, this, slot);
        const QKeySequence sequence(keysText);
        const bool ok = hotkey->setShortcut(sequence);
        const QString keys = sequence.toString(QKeySequence::NativeText);
        TestLog::write(QStringLiteral("hotkey"), {{QStringLiteral("name"), name},
                                                  {QStringLiteral("ok"), ok},
                                                  {QStringLiteral("keys"), keys},
                                                  {QStringLiteral("error"), hotkey->errorString()}});
        lines.append(ok ? tr("%1：%2").arg(keys, purpose)
                        : tr("%1 無法使用（%2），請改用工具列按鈕").arg(keys, hotkey->errorString()));
        allOk = allOk && ok;
    };
    // Ctrl+Alt+S：傳送剪貼簿；Ctrl+Alt+X：剪貼簿收進口袋
    registerHotkey(m_hotkey, m_options.hotkey, &MainWindow::sendClipboard, QStringLiteral("send"), tr("傳送剪貼簿"));
    registerHotkey(m_pocketHotkey, m_options.pocketHotkey, &MainWindow::captureClipboard, QStringLiteral("pocket"),
                   tr("剪貼簿收進口袋"));

    const QString text = lines.join(QLatin1Char('\n'));
    m_localDevice->setText(m_localDevice->text().isEmpty() ? text : m_localDevice->text() + QLatin1Char('\n') + text);
    if (!allOk)
        statusBar()->showMessage(tr("部分快捷鍵已被其他程式使用，請改用工具列按鈕"), 10000);
}

// 依目前的螢幕設定重新建立所有感應條（啟動時、螢幕增減時、開關感應條時）
void MainWindow::rebuildStrips()
{
    qDeleteAll(m_strips);
    m_strips.clear();
    if (!m_actStrips->isChecked()) {
        m_dragMonitor.setRestZones({});
        updateStatus();
        return;
    }

    // 計算外側邊緣，每一段建立一條感應條：右邊緣設定停留時間（傳送門），左邊緣不需要停留
    QList<QPair<ScreenEdge, QRect>> restZones;
    const QList<EdgePlacement> placements = computeEdgePlacements(kStripThickness, kMinEdgeLength);
    for (const EdgePlacement &placement : placements) {
        auto *strip = new EdgeStrip(placement.edge, placement.nativeRect, placement.logicalRect, placement.devicePixelRatio);
        strip->setDwellMs(placement.edge == ScreenEdge::Right ? m_options.portalDwellMs : 0);
        strip->setTargetLabel(targetPeerName());
        connect(strip, &EdgeStrip::contentDropped, this, &MainWindow::onContentDropped);
        connect(strip, &EdgeStrip::dropRejected, this, [this](ScreenEdge, int heldMs) {
            statusBar()->showMessage(tr("停留時間不足（%1 ms），未傳送").arg(heldMs), 4000);
            TestLog::write(QStringLiteral("drop_rejected"), {{QStringLiteral("heldMs"), heldMs}});
        });
        strip->show();
        m_strips.append(strip);
        // 左邊緣同時是「停留叫出口袋」的偵測區域
        if (placement.edge == ScreenEdge::Left)
            restZones.append({placement.edge, placement.nativeRect});
    }
    m_dragMonitor.setRestZones(restZones);
    updateStatus();
}

// 開關感應條
void MainWindow::setStripsEnabled(bool enabled)
{
    if (m_actStrips->isChecked() != enabled)
        m_actStrips->setChecked(enabled);  // 勾選狀態改變會觸發 toggled()，再次呼叫本函式並走到 rebuildStrips()
    else
        rebuildStrips();
}

// DragMonitor 偵測到拖曳開始或結束：通知所有感應條切換狀態
void MainWindow::setDragging(bool dragging)
{
    for (EdgeStrip *strip : std::as_const(m_strips))
        strip->setDragActive(dragging);
    TestLog::write(QStringLiteral("drag_active"), {{QStringLiteral("active"), dragging}});
    updateStatus();
}

// ------------------------------------------------------------------ 收集與傳送

// 感應條收到放下的內容：右邊緣 → 傳送；左邊緣 → 收進口袋
void MainWindow::onContentDropped(ScreenEdge edge, const ExtractedContent &content, const ForegroundInfo &source)
{
    // 拖曳來源是不是 EdgeFlow 自己（例如從口袋清單拖出去的）
    const bool fromSelf = source.processId == quint32(QCoreApplication::applicationPid());
    QJsonObject log = contentToJson(content);
    log.insert(QStringLiteral("edge"), edge == ScreenEdge::Left ? QStringLiteral("left") : QStringLiteral("right"));
    log.insert(QStringLiteral("foregroundTitle"), source.title);
    log.insert(QStringLiteral("foregroundProcess"), source.processName);
    log.insert(QStringLiteral("foregroundIsSelf"), fromSelf);
    TestLog::write(QStringLiteral("drop"), log);

    if (content.isEmpty()) {
        statusBar()->showMessage(tr("拖進來的內容無法辨識"), 4000);
        return;
    }
    // 從口袋清單拖出來的資料帶有片段 ID。不能只看前景視窗：從檔案總管直接拖檔案時，
    // Windows 不一定會先把檔案總管切到最前面，前景可能還是 EdgeFlow，會誤判成「已經在口袋裡」
    const bool fromPocket = m_store.find(content.pocketItemId) != nullptr;
    const bool outsideFiles = !fromPocket && content.kind == QLatin1String("files");
    // 前景是 EdgeFlow、但檔案是從外面拖來的：出處改記檔案所在的資料夾
    ForegroundInfo origin = source;
    if (fromSelf && outsideFiles) {
        origin = ForegroundInfo();
        origin.title = tr("資料夾：%1").arg(QFileInfo(content.files.value(0)).dir().dirName());
    }
    // 右邊緣：傳給右側清單選取的裝置
    if (edge == ScreenEdge::Right) {
        sendCaptured(content, origin);
        return;
    }
    // 左邊緣但來源是口袋本身（清單上的片段，或預覽區選取的文字）：不重複收
    if (fromPocket || (fromSelf && !outsideFiles)) {
        statusBar()->showMessage(tr("這個片段已經在口袋裡了"), 3000);
        return;
    }
    addToPocket(content, origin);
}

// 收進口袋：建立片段、記錄出處；圖片存檔、檔案複製；必要時在背景補上網址。
// 回傳新片段的 ID，失敗時回傳空字串。
QString MainWindow::addToPocket(const ExtractedContent &content, const ForegroundInfo &source)
{
    PocketItem item;
    // 片段的基本資料：唯一 ID、擷取時間、內容與出處
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.capturedAt = QDateTime::currentDateTime();
    item.kind = content.kind;
    item.text = content.text;
    item.html = content.html;
    item.files = content.files;
    item.source.windowTitle = source.title;
    item.source.processName = source.processName;
    item.source.url = content.sourceUrl;
    item.source.urlMethod = content.urlMethod;

    if (content.kind == QLatin1String("files")) {
        // 檔案：完整複製一份到 files/<片段ID>/，原檔之後被移動或刪除也不影響；
        // 沒有複製的（資料夾或太大）跳出通知說明原因
        const CopyResult copy = copyFilesInto(content.files, QDir(filesDir()).filePath(item.id), kMaxPocketCopyBytes);
        item.files = copy.stored;
        item.originalFiles = content.files;
        if (!copy.skipped.isEmpty())
            notify(tr("部分檔案沒有複製進口袋"), copy.skipped.join(QLatin1Char('\n')));
    }

    // 圖片：存成 images/<片段ID>.png
    if (content.kind == QLatin1String("image")) {
        QDir().mkpath(imageDir());
        item.imagePath = QDir(imageDir()).filePath(item.id + QStringLiteral(".png"));
        if (!content.image.save(item.imagePath)) {
            notify(tr("無法收進口袋"), tr("圖片無法儲存到 %1").arg(QDir::toNativeSeparators(item.imagePath)));
            return QString();
        }
    }

    // 加入口袋（會觸發 changed() → 重新整理清單並自動存檔），並選取新的片段
    m_dropFormats.insert(item.id, content.formats);
    m_store.add(item);
    selectItem(item.id);
    statusBar()->showMessage(tr("已收進口袋：%1").arg(item.summary(30)), 4000);

    // 來自瀏覽器卻沒有網址（例如截圖）：在背景用 UI Automation 讀網址列，讀到後再補上
    if (item.source.url.isEmpty() && isKnownBrowser(source.processName))
        resolveUrlWithUiAutomation(item.id, source.hwnd);
    return item.id;
}

// Ctrl+Alt+X：把剪貼簿內容收進口袋（PDF 複製的文字、Win+Shift+S 的截圖等）
void MainWindow::captureClipboard()
{
    // 前景視窗就是使用者正在看的文件：Win+Shift+S 截圖後，Windows 會把焦點還給它。
    // 如果是在 EdgeFlow 自己的視窗裡按的，沒有合適的來源視窗，出處就記為「剪貼簿」。
    const ForegroundInfo source = clipboardSourceWindow();

    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    const ExtractedContent content = mime ? extractContent(*mime) : ExtractedContent();
    QJsonObject log = contentToJson(content);
    log.insert(QStringLiteral("sourceTitle"), source.title);
    log.insert(QStringLiteral("sourceProcess"), source.processName);
    TestLog::write(QStringLiteral("pocket_capture"), log);

    const QString keys = QKeySequence(m_options.pocketHotkey).toString(QKeySequence::NativeText);
    if (content.isEmpty()) {
        notify(tr("剪貼簿是空的"), tr("先複製文字或截圖（Win+Shift+S），再按 %1").arg(keys));
        return;
    }
    // 剪貼簿內容是從口袋複製出去的：已經在口袋裡了
    if (m_store.find(content.pocketItemId)) {
        notify(tr("已經在口袋裡了"), tr("剪貼簿裡是從口袋複製出來的片段"));
        return;
    }
    const QString id = addToPocket(content, source);
    if (const PocketItem *item = id.isEmpty() ? nullptr : m_store.find(id))
        notify(tr("已收進口袋"), tr("%1（出處：%2）").arg(item->summary(30), source.title));
}

// 在背景讀瀏覽器網址列，讀到後更新片段的出處（不限時間）
void MainWindow::resolveUrlWithUiAutomation(const QString &itemId, quintptr hwnd)
{
    readBrowserUrl(hwnd, 0, [this, itemId](const QString &url) {
        const PocketItem *item = m_store.find(itemId);
        if (!item || url.isEmpty())
            return;
        SourceInfo source = item->source;
        source.url = url;
        source.urlMethod = QStringLiteral("uia");
        m_store.updateSource(itemId, source);
    });
}

// 在背景執行緒讀瀏覽器網址列，完成後在主執行緒呼叫 done(網址)。
// UI Automation 可能要等幾十毫秒，放到背景執行緒（QtConcurrent::run）畫面才不會卡住。
// answered 確保 done 只會被呼叫一次（逾時與完成兩者先到先算）。
void MainWindow::readBrowserUrl(quintptr hwnd, int timeoutMs, std::function<void(const QString &)> done)
{
    auto answered = std::make_shared<bool>(false);
    const auto answer = [answered, done](const QString &url) {
        if (*answered)
            return;
        *answered = true;
        done(url);
    };
    // QFutureWatcher 監看背景工作，完成時在主執行緒發出 finished 訊號
    auto *watcher = new QFutureWatcher<UiaReadResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, answer] {
        const UiaReadResult result = watcher->result();
        watcher->deleteLater();
        const QString url = normalizeAddressBarText(result.value);
        TestLog::write(QStringLiteral("uia_url"), {{QStringLiteral("ok"), !url.isEmpty()},
                                                   {QStringLiteral("elapsedMs"), result.elapsedMs},
                                                   {QStringLiteral("error"), result.error}});
        answer(url);
    });
    // 有時間限制：時間到就先以空字串回答（背景工作之後才完成也不會再回答一次）
    if (timeoutMs > 0)
        QTimer::singleShot(timeoutMs, this, [answer] { answer(QString()); });
    // 在 Qt 的執行緒池裡執行 readFirstEditValue(hwnd)
    watcher->setFuture(QtConcurrent::run(readFirstEditValue, hwnd));
}

// 按下剪貼簿快捷鍵時，使用者正在操作的視窗。如果是 EdgeFlow 自己（按工具列按鈕），
// 沒有更好的出處，就記為「剪貼簿」。
ForegroundInfo MainWindow::clipboardSourceWindow() const
{
    ForegroundInfo window = queryForegroundWindow();
    if (window.processId == quint32(QCoreApplication::applicationPid()) || window.title.isEmpty()) {
        window = ForegroundInfo();
        window.title = tr("剪貼簿");
    }
    return window;
}

// Ctrl+Alt+S：把剪貼簿內容傳給選取的裝置
void MainWindow::sendClipboard()
{
    const ForegroundInfo window = clipboardSourceWindow();
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    const ExtractedContent content = mime ? extractContent(*mime) : ExtractedContent();
    TestLog::write(QStringLiteral("clipboard_send"), contentToJson(content));
    if (content.isEmpty()) {
        notify(tr("剪貼簿是空的"), tr("先截圖（Win+Shift+S）或複製文字、檔案，再傳送"));
        return;
    }
    sendCaptured(content, window);
}

// 傳送剛拖曳或複製的內容：組出出處後交給 sendContent()
void MainWindow::sendCaptured(const ExtractedContent &content, const ForegroundInfo &window)
{
    if (const PocketItem *item = content.pocketItemId.isEmpty() ? nullptr : m_store.find(content.pocketItemId)) {
        sendItem(*item);  // 從口袋拖出或複製的：沿用片段原本的出處
        return;
    }
    // 出處 = 前景視窗 + 資料中附帶的網址
    SourceInfo source;
    source.windowTitle = window.title;
    source.processName = window.processName;
    source.url = content.sourceUrl;
    source.urlMethod = content.urlMethod;
    const QDateTime capturedAt = QDateTime::currentDateTime();
    // 已經有網址、或來源不是瀏覽器：直接傳送
    if (!source.url.isEmpty() || !isKnownBrowser(window.processName)) {
        sendContent(content, source, capturedAt);
        return;
    }
    // 來源是瀏覽器但沒有網址（例如截圖）：先讀網址列，最多等 kSendUrlWaitMs，避免傳送被拖太久
    readBrowserUrl(window.hwnd, kSendUrlWaitMs, [this, content, source, capturedAt](const QString &url) mutable {
        if (!url.isEmpty()) {
            source.url = url;
            source.urlMethod = QStringLiteral("uia");
        }
        sendContent(content, source, capturedAt);
    });
}

// 傳送口袋裡的片段：轉回 ExtractedContent，出處與擷取時間沿用片段原本記錄的
void MainWindow::sendItem(const PocketItem &item)
{
    ExtractedContent content;
    content.kind = item.kind;
    content.text = item.text;
    content.files = item.files;
    if (item.kind == QLatin1String("image"))
        content.image = QImage(item.imagePath);
    sendContent(content, item.source, item.capturedAt);
}

// 顯示訊息：一律顯示在狀態列；使用者正在用其他程式時，另外跳出系統匣通知
void MainWindow::notify(const QString &title, const QString &text)
{
    statusBar()->showMessage(text, 6000);
    if (m_tray && !isActiveWindow())
        showTrayMessage(title, text);
}

// 一般的 Windows 通知。它和收到檔案無關，所以清掉記錄，點了只會開口袋，不會誤開之前的檔案
void MainWindow::showTrayMessage(const QString &title, const QString &text)
{
    m_trayCount = 0;
    setProperty("lastNotification", QString(title + QLatin1Char('\n') + text));  // 給自動測試檢查通知內容
    if (m_tray)
        m_tray->showMessage(title, text, QSystemTrayIcon::Information, 4000);
}

// 使用者點了 Windows 通知。只有「剛收到、而且只有一項」才確定是哪個檔案，直接開啟；
// 短時間內收到好幾項，或通知已經放了一陣子，就開口袋讓使用者自己選，避免開錯
void MainWindow::onTrayMessageClicked()
{
    if (m_trayCount == 0) {
        showPocket();
        return;
    }
    const bool recent = m_trayTime.isValid() && m_trayTime.elapsed() < kTrayRecentMs;
    openReceived(m_trayNotice, recent ? m_trayCount : 2);
}

// 實際傳送：依內容種類組成傳輸標頭（含出處）交給 PeerService。
// 檔案每個各傳一次；圖片轉成 PNG；文字以 UTF-8 傳送。
void MainWindow::sendContent(const ExtractedContent &content, const SourceInfo &source, const QDateTime &capturedAt)
{
    const QString peerId = targetPeerId();
    // 沒有可傳送的裝置
    if (!m_peers || peerId.isEmpty()) {
        notify(tr("無法傳送"), tr("找不到可傳送的裝置：請在另一台電腦開啟 EdgeFlow"));
        TestLog::write(QStringLiteral("portal_no_peer"), contentToJson(content));
        return;
    }

    // m_pendingSends 記住每個傳輸 ID 對應的說明，傳送結束時用來顯示「已傳送 ○○」
    QStringList ids;
    if (content.kind == QLatin1String("files")) {
        for (const QString &file : content.files) {
            const QString id = m_peers->sendFile(peerId, file, provenanceHeader(source, capturedAt));
            m_pendingSends.insert(id, QFileInfo(file).fileName());
            ids.append(id);
        }
    } else if (content.kind == QLatin1String("image")) {
        // 圖片：先轉成 PNG 格式的位元組再傳送
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        content.image.save(&buffer, "PNG");
        TransferHeader header = provenanceHeader(source, capturedAt);
        header.kind = QStringLiteral("image");
        header.name = QStringLiteral("截圖_%1.png").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
        header.mime = QStringLiteral("image/png");
        const QString id = m_peers->send(peerId, header, png);
        m_pendingSends.insert(id, header.name);
        ids.append(id);
    } else {
        TransferHeader header = provenanceHeader(source, capturedAt);
        header.kind = QStringLiteral("text");
        header.mime = QStringLiteral("text/plain");
        const QString id = m_peers->send(peerId, header, content.text.toUtf8());
        m_pendingSends.insert(id, tr("文字（%1 字）").arg(content.text.size()));
        ids.append(id);
    }
    statusBar()->showMessage(tr("傳送到 %1…").arg(targetPeerName()));
    TestLog::write(QStringLiteral("send_started"), {{QStringLiteral("peer"), targetPeerName()},
                                                    {QStringLiteral("transfers"), QJsonArray::fromStringList(ids)}});
}

// 傳送結束（成功或失敗）：顯示結果
void MainWindow::onSendFinished(const QString &transferId, bool ok, qint64 bytes, qint64 elapsedMs, const QString &error)
{
    const QString what = m_pendingSends.take(transferId);
    const QString message = ok ? tr("已傳送 %1（%2 KB，%3 ms）").arg(what).arg(bytes / 1024).arg(elapsedMs)
                               : tr("傳送 %1 失敗：%2").arg(what, error);
    notify(ok ? tr("已傳送") : tr("傳送失敗"), message);
    TestLog::write(QStringLiteral("send_result"), {{QStringLiteral("ok"), ok},
                                                   {QStringLiteral("bytes"), double(bytes)},
                                                   {QStringLiteral("elapsedMs"), double(elapsedMs)},
                                                   {QStringLiteral("error"), error}});
}

// 使用者點了「收到內容」的通知：
//   一個 PDF / Word / PowerPoint → 用電腦上對應的程式開啟
//   一個網址                     → 用預設瀏覽器開啟
//   純文字、圖片、其他檔案、一次好幾項或好幾個網址 → 開啟口袋並選取最新的一項
// 第一次來自不認識的電腦、而且是可以直接開啟的內容時，先跳出確認視窗問使用者信不信任這台電腦
// （傳送目前沒有配對確認）：選「信任並開啟」才開啟並記住它，之後它傳來的內容點通知就直接開啟；
// 選「先在口袋查看」則只開口袋，也不記成信任。信任只能由這個視窗明確選擇，點通知本身不算。
void MainWindow::openReceived(const ReceiveNotice &notice, int count)
{
    m_trayCount = 0;  // 已經處理過了：之後再點 Windows 通知只開口袋，不會重複開同一個檔案
    const PocketItem *item = m_store.find(notice.itemId);
    const QUrl target = item && count == 1 ? directOpenTarget(*item) : QUrl();
    bool trusted = notice.knownSender;
    if (!trusted && !target.isEmpty()) {
        QMessageBox box(QMessageBox::Question, tr("不認識的電腦"),
                        tr("第一次收到「%1」（IP：%2）傳來的內容：\n%3\n\n"
                           "這是你信任的電腦嗎？信任後會直接開啟，之後它傳來的內容，點通知也會直接開啟。")
                            .arg(notice.senderName.simplified(), notice.address, notice.description),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.button(QMessageBox::Yes)->setText(tr("信任並開啟"));
        box.button(QMessageBox::No)->setText(tr("先在口袋查看"));
        box.setDefaultButton(QMessageBox::No);  // 直接按 Enter 或 Esc 都是比較保守的「先在口袋查看」
        box.setEscapeButton(QMessageBox::No);
        trusted = box.exec() == QMessageBox::Yes;
        if (trusted) {
            // 記下這台電腦（名稱 + IP 都相同才算同一台），下次不再標示「不認識的 IP」（最多記 200 台）
            QSettings settings(settingsPath(), QSettings::IniFormat);
            QStringList known = settings.value(kKnownSendersKey).toStringList();
            const QString key = senderKey(notice.senderName, notice.address);
            if (!known.contains(key)) {
                known.append(key);
                settings.setValue(kKnownSendersKey, known.mid(qMax<qsizetype>(0, known.size() - 200)));
            }
        }
    }

    if (trusted && !target.isEmpty() && QDesktopServices::openUrl(target))
        return;  // 已經直接開啟，不用再跳出口袋
    showPocket();
    selectItem(notice.itemId);
    if (!trusted && !target.isEmpty())
        statusBar()->showMessage(tr("已先在口袋顯示，確認出處後可以按「開啟檔案」開啟"), 10000);
    else if (!target.isEmpty())
        statusBar()->showMessage(tr("無法直接開啟，請確認電腦有安裝可以開啟它的程式：%1").arg(target.toDisplayString(QUrl::PreferLocalFile)), 10000);
}

// 收到其他電腦傳來的內容：建立片段（沿用對方記錄的出處），並放進剪貼簿，
// 讓使用者可以直接按 Ctrl+V 貼上
void MainWindow::onItemReceived(const ReceivedItem &received)
{
    const TransferHeader &header = received.header;
    const bool hasSource = !header.sourceTitle.isEmpty() || !header.sourceUrl.isEmpty();
    TestLog::write(QStringLiteral("received"), {{QStringLiteral("kind"), header.kind},
                                                {QStringLiteral("bytes"), double(header.size)},
                                                {QStringLiteral("from"), header.senderName},
                                                {QStringLiteral("hasSource"), hasSource},
                                                {QStringLiteral("integrityOk"), received.integrityOk}});

    PocketItem item;
    // 建立片段：擷取時間沿用對方記錄的時間，並記下「傳送自」
    item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    item.capturedAt = QDateTime::fromString(header.capturedAt, Qt::ISODateWithMs);
    if (!item.capturedAt.isValid())
        item.capturedAt = QDateTime::currentDateTime();
    item.receivedFrom = header.senderName;
    // 有出處就沿用
    if (hasSource) {
        item.source.windowTitle = header.sourceTitle;
        item.source.processName = header.sourceProcess;
        item.source.url = header.sourceUrl;
        item.source.urlMethod = header.sourceUrlMethod;
    } else {  // 舊版 EdgeFlow 傳來的沒有出處：只知道是哪台傳的
        item.source.windowTitle = tr("來自 %1").arg(header.senderName);
        item.source.processName = QStringLiteral("EdgeFlow");
    }
    QString notice;
    QString clipboardFormat = QStringLiteral("none");
    // 依種類放進剪貼簿（touchClipboard 為 false 時不動剪貼簿，測試時使用）
    if (header.kind == QLatin1String("text")) {
        item.kind = QStringLiteral("text");
        item.text = QString::fromUtf8(received.data);
        notice = tr("文字已放進剪貼簿");
        if (m_options.touchClipboard) {
            QGuiApplication::clipboard()->setText(item.text);
            clipboardFormat = QStringLiteral("text");
        }
    } else if (header.kind == QLatin1String("image") || isImageFile(received.filePath)) {
        // 截圖與圖片檔都放成「圖片」到剪貼簿，按 Ctrl+V 就能貼到 LINE、Word、小畫家；
        // 檔案本身也保留在接收資料夾
        const QImage image(received.filePath);
        if (!image.isNull()) {
            item.kind = QStringLiteral("image");
            item.imagePath = received.filePath;
            notice = tr("圖片已放進剪貼簿，按 Ctrl+V 即可貼上");
            if (m_options.touchClipboard) {
                QGuiApplication::clipboard()->setImage(image);
                clipboardFormat = QStringLiteral("image");
            }
        } else {
            item.kind = QStringLiteral("files");
            item.files = {received.filePath};
            notice = tr("檔案已存到 %1").arg(QDir::toNativeSeparators(receiveDir()));
        }
    } else {
        // 其他檔案：放成「檔案」到剪貼簿，在檔案總管按 Ctrl+V 就能貼上
        item.kind = QStringLiteral("files");
        item.files = {received.filePath};
        notice = tr("檔案已存到 %1，並可直接貼上").arg(QDir::toNativeSeparators(receiveDir()));
        if (m_options.touchClipboard) {
            auto *mime = new QMimeData;
            mime->setUrls({QUrl::fromLocalFile(received.filePath)});
            QGuiApplication::clipboard()->setMimeData(mime);
            clipboardFormat = QStringLiteral("files");
        }
    }
    TestLog::write(QStringLiteral("clipboard_written"), {{QStringLiteral("format"), clipboardFormat}});
    // 加入口袋並通知使用者
    m_store.add(item);
    // 先在背景把預覽轉好，使用者點開時就能直接看到
    if (!item.files.isEmpty()) {
        if (PdfPreview::isPdf(received.filePath)) {
            m_pdfPreview.prepare(received.filePath);
        } else if (m_actPrepareOffice->isChecked() && !PdfPreview::officeApp(received.filePath).isEmpty()) {
            m_officeRequested.append(received.filePath);
            m_officePreview.prepare(received.filePath);
        }
    }
    // Windows 通知：哪台電腦（名稱與 IP）傳了什麼。網址只顯示網站名稱、文字只顯示字數，不把內容秀在畫面上
    ReceiveNotice info;
    info.itemId = item.id;
    info.senderName = header.senderName;
    info.address = received.from.toString();
    info.knownSender = QSettings(settingsPath(), QSettings::IniFormat).value(kKnownSendersKey).toStringList()
                            .contains(senderKey(info.senderName, info.address));
    const QString links = item.kind == QLatin1String("text") ? describeLinks(item.text) : QString();
    if (!links.isEmpty())
        info.description = links;
    else if (item.kind == QLatin1String("text"))
        info.description = tr("文字（%1 字）").arg(item.text.size());
    else
        info.description = (item.kind == QLatin1String("image") ? tr("圖片：%1（%2）") : tr("檔案：%1（%2）"))
                                .arg(QFileInfo(received.filePath).fileName(), formatFileSize(received.data.size()));
    const bool alert = m_actReceiveAlert->isChecked();  // 使用者關閉提醒時，不跳通知，只更新狀態列
    if (alert) {
        // 通知寫明傳了什麼與 IP；點它會直接開啟（見 onTrayMessageClicked()）
        const bool together = m_trayCount > 0 && m_trayTime.elapsed() < kTrayRecentMs;
        const int count = together ? m_trayCount + 1 : 1;
        const QString sender = (info.knownSender ? tr("IP：%1") : tr("⚠ 不認識的 IP：%1")).arg(info.address);
        showTrayMessage(tr("收到來自 %1 的內容").arg(header.senderName.simplified()),
                        QStringLiteral("%1\n%2\n%3").arg(info.description, sender, count > 1 ? tr("共收到 %1 項，點一下開啟口袋").arg(count) : tr("點一下開啟")));
        m_trayNotice = info;
        m_trayCount = count;
        m_trayTime.start();
    }
    statusBar()->showMessage(tr("收到來自 %1 的內容：%2").arg(header.senderName, notice), 6000);
}

// ------------------------------------------------------------------ 畫面更新

// 依出處分組重建片段清單：每個出處一個粗體的群組標題，底下是該出處的片段。
// 順序由 displayOrder() 決定：有重要片段的群組在最上面，組內重要的也排前面。
// 重建前先記住選取狀態，重建後恢復，使用者的選取才不會被打斷。
void MainWindow::refreshTree()
{
    const QStringList selectedIds = selectedItemIds();
    const QTreeWidgetItem *previous = m_tree->currentItem();
    const QString currentId = previous ? previous->data(0, kIdRole).toString() : QString();
    m_tree->clear();
    QHash<QString, QTreeWidgetItem *> groups;
    QTreeWidgetItem *current = nullptr;
    const QList<const PocketItem *> ordered = m_store.displayOrder();
    for (const PocketItem *entry : ordered) {
        const PocketItem &item = *entry;
        QTreeWidgetItem *group = groups.value(item.groupKey());
        if (!group) {
            group = new QTreeWidgetItem(m_tree, {item.groupTitle()});
            group->setToolTip(0, item.source.url.isEmpty() ? item.source.processName : item.source.url);
            QFont bold = group->font(0);
            bold.setBold(true);
            group->setFont(0, bold);
            // 群組標題不能選取也不能拖曳：Shift 選取範圍跨過標題時，才不會把整組都選進來
            group->setFlags(group->flags() & ~(Qt::ItemIsDragEnabled | Qt::ItemIsSelectable));
            groups.insert(item.groupKey(), group);
        }
        // 片段項目：第一欄是摘要、第二欄是時間，片段 ID 存在 kIdRole
        auto *child = new QTreeWidgetItem(group, {item.summary(), item.capturedAt.toString(QStringLiteral("HH:mm:ss"))});
        child->setData(0, kIdRole, item.id);
        // 重要與不急才顯示圓點；普通不顯示，清單才不會太花
        if (item.importance != 0) {
            child->setIcon(0, importanceIcon(item.importance));
            child->setToolTip(0, item.importance > 0 ? tr("重要") : tr("不急"));
        }
        if (selectedIds.contains(item.id))
            child->setSelected(true);
        if (item.id == currentId)
            current = child;
    }
    // 全部展開、恢復目前項目（NoUpdate：不改變選取範圍），再更新預覽
    m_tree->expandAll();
    if (current)
        m_tree->setCurrentItem(current, 0, QItemSelectionModel::NoUpdate);
    refreshPreview();
}

// 更新預覽：選了多筆時列出清單，否則顯示選取（或目前）的片段
void MainWindow::refreshPreview()
{
    const QStringList ids = selectedItemIds();
    if (ids.size() > 1) {
        showSelectionSummary(ids);
        return;
    }
    const QTreeWidgetItem *current = m_tree->currentItem();
    showItem(ids.size() == 1 ? ids.first() : current ? current->data(0, kIdRole).toString() : QString());
}

// Word / PowerPoint 的預覽：選到之後自動用 Office 轉檔（關閉巨集、開的是複本），好了就顯示各頁。
// 「再試一次」連結裡的編號是檔案在片段中的順序（一個片段可能有好幾個檔案）
QString MainWindow::officePreviewHtml(const QString &path, qsizetype index)
{
    const QString app = PdfPreview::officeApp(path) == QLatin1String("word") ? QStringLiteral("Word") : QStringLiteral("PowerPoint");
    const auto link = [index](const QString &text) {
        return QStringLiteral("<a href=\"%1:%2\">%3</a>").arg(kPreviewScheme).arg(index).arg(text);
    };
    const QString loading = tr("<p style=\"color:gray\">正在用 %1 產生預覽，第一次可能要等十幾秒…</p>").arg(app);
    if (!m_officeRequested.contains(path)) {
        m_officeDelay.start();  // 時間到仍停在這個片段才真的開始轉檔（見 createCentralWidget()）
        return loading;
    }
    const PdfPages pages = m_officePreview.pages(path);
    if (pages.state == PdfPages::State::Loading)
        return loading;
    if (pages.state == PdfPages::State::Failed)
        return tr("<p style=\"color:gray\">無法產生預覽，請按「開啟檔案」。<br>原因：%1</p><p>%2</p>")
            .arg(pages.error.toHtmlEscaped(), link(tr("再試一次")));
    return pdfPreviewHtml(pages);
}

// PDF、Word、PowerPoint 的預覽：顯示第一頁與總頁數，讓使用者快速認出是哪份檔案
QString MainWindow::pdfPreviewHtml(const PdfPages &pdf)
{
    if (pdf.state == PdfPages::State::Loading)
        return tr("<p style=\"color:gray\">正在產生 PDF 預覽…</p>");
    if (pdf.state == PdfPages::State::Failed)
        return tr("<p style=\"color:gray\">這個 PDF 無法在這裡預覽（可能有密碼或已損壞），請按「開啟檔案」。<br>原因：%1</p>").arg(pdf.error.toHtmlEscaped());
    // 圖片寬度配合預覽區，太寬或太窄都不好讀
    const int width = qBound(300, m_preview->viewport()->width() - 40, 900);
    // 預覽區自己縮小圖片時不會做平滑處理，小字會糊成鋸齒。所以先用平滑方式縮成剛好的大小
    // （乘上螢幕縮放比例），存在原圖旁邊；同樣大小縮過一次就直接沿用
    const int pixels = qRound(width * m_preview->devicePixelRatioF());
    const auto scaledPage = [pixels](const QString &original) {
        const QFileInfo info(original);
        const QString path = info.dir().filePath(QStringLiteral("view-%1-%2").arg(pixels).arg(info.fileName()));
        if (!QFileInfo::exists(path)
            && !QImage(original).scaledToWidth(pixels, Qt::SmoothTransformation).save(path, "PNG", 80))
            return original;  // 存不了就用原圖，只是字比較不清楚
        return path;
    };
    QString html;
    for (qsizetype i = 0; i < pdf.images.size(); ++i) {
        html += tr("<p style=\"color:gray\">第 %1 頁，共 %2 頁</p>").arg(i + 1).arg(pdf.pageCount);
        html += QStringLiteral("<p><img src=\"%1\" width=\"%2\"></p>").arg(QUrl::fromLocalFile(scaledPage(pdf.images.at(i))).toString()).arg(width);
    }
    if (pdf.pageCount > pdf.images.size())
        html += tr("<p style=\"color:gray\">（只顯示第一頁，完整內容請按「開啟檔案」）</p>");
    return html;
}

// 按下預覽區的連結。
//   http / https：用瀏覽器開啟
//   檔案、資料夾：只開預覽區正在顯示的片段的檔案與它所在的資料夾，而且不開程式檔。
//     出處網址可能是別台電腦傳來的，如果寫成 file:///...exe，點了也不會執行
// 「正在顯示的片段」用 m_previewItemId，不用選取狀態：沒有選取時預覽區仍會顯示游標所在的片段，
// 用選取狀態判斷的話，它自己的檔案連結也會被當成陌生連結擋下來。
void MainWindow::openPreviewLink(const QUrl &url)
{
    // 「再試一次」：找出是哪個檔案，忘記上次的結果並重新轉檔
    if (url.scheme() == kPreviewScheme) {
        const PocketItem *item = m_store.find(m_previewItemId);
        const QString path = item ? item->files.value(url.path().toInt()) : QString();
        if (PdfPreview::officeApp(path).isEmpty())
            return;
        m_officePreview.forget(path);
        refreshPreview();
        return;
    }
    bool allowed = url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https");
    if (url.isLocalFile()) {
        const QString path = QDir::cleanPath(url.toLocalFile());
        const PocketItem *item = m_store.find(m_previewItemId);
        const QStringList files = item ? item->files : QStringList();
        for (const QString &file : files) {
            const QFileInfo info(file);
            const bool isFile = path.compare(QDir::cleanPath(info.absoluteFilePath()), Qt::CaseInsensitive) == 0;
            const bool isFolder = path.compare(QDir::cleanPath(info.absolutePath()), Qt::CaseInsensitive) == 0;
            if ((isFile && !isRunnableFile(path)) || isFolder)
                allowed = true;
        }
    }
    if (!allowed) {
        statusBar()->showMessage(tr("為了安全，不開啟這個連結：%1").arg(url.toString()), 6000);
        return;
    }
    if (!QDesktopServices::openUrl(url))
        statusBar()->showMessage(tr("無法開啟，請確認電腦有可以開啟它的程式：%1").arg(url.toDisplayString(QUrl::PreferLocalFile)), 8000);
}

// 多選時的預覽：列出選了哪些片段（最多 50 筆），刪除前可以再確認一次
void MainWindow::showSelectionSummary(const QStringList &ids)
{
    m_previewItemId.clear();  // 多選清單沒有單一片段的連結
    constexpr int kMaxListed = 50;
    QString html = tr("<h3>已選取 %1 個片段</h3>"
                      "<p>按 <b>Delete</b> 一次刪除。複製與傳送一次只能選一個片段。</p><ol>")
                       .arg(ids.size());
    for (qsizetype i = 0; i < ids.size() && i < kMaxListed; ++i) {
        const PocketItem *item = m_store.find(ids.at(i));
        if (!item)
            continue;
        html += QStringLiteral("<li>%1 <span style=\"color:gray\">— %2，%3</span></li>")
                    .arg(item->summary(40).toHtmlEscaped(), item->groupTitle().toHtmlEscaped(),
                         item->capturedAt.toString(QStringLiteral("MM-dd HH:mm")));
    }
    html += QStringLiteral("</ol>");
    if (ids.size() > kMaxListed)
        html += tr("<p>……另外 %1 個</p>").arg(ids.size() - kMaxListed);
    m_preview->setHtml(html);
}

// 出處表格中視情況才有的列：「傳送自」（從區網收到的片段）與「原始位置」（檔案原本的路徑）
QString MainWindow::extraSourceRows(const PocketItem &item) const
{
    QString rows;
    if (!item.receivedFrom.isEmpty())
        rows += tr("<tr><td><b>傳送自</b></td><td>%1</td></tr>").arg(item.receivedFrom.toHtmlEscaped());
    if (!item.originalFiles.isEmpty()) {
        QStringList paths;
        for (const QString &file : item.originalFiles)
            paths.append(QDir::toNativeSeparators(file).toHtmlEscaped());
        rows += tr("<tr><td><b>原始位置</b></td><td>%1</td></tr>").arg(paths.join(QStringLiteral("<br>")));
    }
    return rows;
}

// 預覽單一片段：內容 + 出處表格 + 拖放資料格式（診斷用）。沒有選取時顯示使用說明。
void MainWindow::showItem(const QString &id)
{
    const PocketItem *item = id.isEmpty() ? nullptr : m_store.find(id);
    m_previewItemId = item ? id : QString();  // 記下預覽區顯示的是哪個片段（連結與轉檔都以它為準）
    if (!item) {
        m_preview->setHtml(tr("<h3>EdgeFlow 口袋</h3>"
                              "<p>把網頁文字、圖片或檔案<b>拖到螢幕最左邊放開</b>，就會連同出處收進這裡。</p>"
                              "<p>拖曳時<b>停在螢幕最右邊 0.3 秒</b>再放開，會傳到右側清單選取的電腦。</p>"
                              "<p>PDF 文字或截圖：複製或按 Win+Shift+S 後，按 <b>Ctrl+Alt+X</b> 收進口袋。</p>"
                              "<p>在左邊清單選一筆按 <b>Ctrl+C</b>（或連點兩下），就能到 Word、PPT 按 Ctrl+V 貼上。</p>"
                              "<p>按住 Ctrl 或 Shift 點選（或 Ctrl+A 全選）可一次選取多筆，按 <b>Delete</b> 一起刪除；在出處標題按右鍵可選取整組。</p>"
                              "<p>滑鼠停在螢幕左邊緣 0.6 秒可叫出這個視窗。</p>"));
        return;
    }

    QString html;
    // 內容：圖片、檔案（逐一預覽）或文字（跳脫 HTML 字元，換行改成 <br>）
    if (item->kind == QLatin1String("image")) {
        html += QStringLiteral("<p><img src=\"%1\" width=\"420\"></p>").arg(QUrl::fromLocalFile(item->imagePath).toString());
    } else if (item->kind == QLatin1String("files")) {
        m_officePreview.clearPending();
        m_pdfPreview.clearPending();  // 之前選過、還沒開始轉的 PDF 不用轉了
        for (qsizetype i = 0; i < item->files.size(); ++i) {
            const QString &file = item->files.at(i);
            html += filePreviewHtml(file);
            if (PdfPreview::isPdf(file))
                html += pdfPreviewHtml(m_pdfPreview.pages(file));
            else if (!PdfPreview::officeApp(file).isEmpty() && QFileInfo(file).isFile())
                html += officePreviewHtml(file, i);
        }
    } else {
        html += QStringLiteral("<p>%1</p>").arg(item->text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
    }

    // 出處表格。文字都先 toHtmlEscaped()，避免網頁標題裡的 < > 被當成 HTML
    const QString url = item->source.url.isEmpty()
                            ? tr("（無）")
                            : QStringLiteral("<a href=\"%1\">%2</a>").arg(item->source.url.toHtmlEscaped(), item->source.url.toHtmlEscaped());
    html += tr("<h4>出處</h4><table cellpadding=\"3\">"
               "<tr><td><b>視窗</b></td><td>%1</td></tr>"
               "<tr><td><b>程式</b></td><td>%2</td></tr>"
               "<tr><td><b>網址</b></td><td>%3</td></tr>"
               "<tr><td><b>網址來源</b></td><td>%4</td></tr>"
               "<tr><td><b>時間</b></td><td>%5</td></tr>%6</table>")
                .arg(item->source.windowTitle.toHtmlEscaped(), item->source.processName.toHtmlEscaped(), url,
                     methodLabel(item->source.urlMethod),
                     item->capturedAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                     extraSourceRows(*item));

    // 這次執行期間拖進來的片段，額外列出拖放資料的格式（除錯用）
    const QStringList formats = m_dropFormats.value(item->id);
    if (!formats.isEmpty()) {
        html += tr("<h4>拖放資料格式（診斷用）</h4><ul>");
        for (const QString &format : formats)
            html += QStringLiteral("<li><code>%1</code></li>").arg(format.toHtmlEscaped());
        html += QStringLiteral("</ul>");
    }
    m_preview->setHtml(html);
}

// 更新右側裝置清單，盡量保留原本選取的裝置；沒有選取時自動選第一台
void MainWindow::refreshPeers()
{
    const QString previous = targetPeerId();
    m_peerList->clear();
    if (m_peers) {
        const QList<PeerInfo> peers = m_peers->peers();
        for (const PeerInfo &peer : peers) {
            auto *row = new QListWidgetItem(tr("%1　%2").arg(peer.name, peer.address.toString()), m_peerList);
            row->setData(kIdRole, peer.id);
            row->setData(kIdRole + 1, peer.name);  // kIdRole 存裝置 ID，kIdRole + 1 存裝置名稱
            if (peer.id == previous)
                m_peerList->setCurrentItem(row);
        }
        if (!m_peerList->currentItem() && m_peerList->count() > 0)
            m_peerList->setCurrentRow(0);
    }
    for (EdgeStrip *strip : std::as_const(m_strips))
        strip->setTargetLabel(targetPeerName());
    updateStatus();
}

// 更新狀態列文字，以及各動作是否可用（例如沒選片段時「複製」會變灰）
void MainWindow::updateStatus()
{
    if (m_strips.isEmpty())
        m_stripStatus->setText(tr("感應條：關閉"));
    else
        m_stripStatus->setText(m_dragMonitor.isDragging() ? tr("感應條：拖曳中（%1 條）").arg(m_strips.size())
                                                          : tr("感應條：待命（%1 條）").arg(m_strips.size()));
    m_peerStatus->setText(m_peers ? tr("裝置：%1 台").arg(m_peerList->count()) : tr("裝置：未啟用"));
    m_itemStatus->setText(tr("口袋：%1 個片段").arg(m_store.items().size()));

    const bool hasSelection = !selectedItemId().isEmpty();  // 剛好選了一個片段
    const qsizetype selectedCount = selectedItemIds().size();
    // 複製與傳送一次只處理一個片段；刪除可以一次多個，選單文字也會顯示數量
    m_actCopy->setEnabled(hasSelection);
    m_actDelete->setEnabled(selectedCount > 0);
    m_actDelete->setText(selectedCount > 1 ? tr("刪除 %1 個片段(&D)").arg(selectedCount) : tr("刪除片段(&D)"));
    m_actSend->setEnabled(hasSelection && !targetPeerId().isEmpty());
    // 重要程度：有選取才能設定（可多選）；只選一個時，在它目前的程度打勾
    const PocketItem *single = hasSelection ? m_store.find(selectedItemId()) : nullptr;
    m_importanceMenu->setEnabled(selectedCount > 0);
    for (QAction *act : std::as_const(m_importanceActions)) {
        act->setEnabled(selectedCount > 0);
        act->setChecked(single && single->importance == act->data().toInt());
    }
    if (selectedCount > 1)
        m_itemStatus->setText(tr("口袋：%1 個片段（已選取 %2 個）").arg(m_store.items().size()).arg(selectedCount));
    m_actExport->setEnabled(!m_store.items().isEmpty());
    m_actClear->setEnabled(!m_store.items().isEmpty());
}

// 剛好選了一個片段時回傳它的 ID；沒選或選了多個時回傳空字串
QString MainWindow::selectedItemId() const
{
    const QStringList ids = selectedItemIds();
    return ids.size() == 1 ? ids.first() : QString();
}

// 依清單順序列出所有選取的片段 ID（群組標題不能選取，只需要檢查片段項目）
QStringList MainWindow::selectedItemIds() const
{
    QStringList ids;
    if (!m_tree)
        return ids;
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        const QTreeWidgetItem *group = m_tree->topLevelItem(g);
        for (int c = 0; c < group->childCount(); ++c) {
            if (group->child(c)->isSelected())
                ids.append(group->child(c)->data(0, kIdRole).toString());
        }
    }
    return ids;
}

// 選取指定 ID 的片段（剛收進口袋時使用）
void MainWindow::selectItem(const QString &id)
{
    for (int g = 0; g < m_tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *group = m_tree->topLevelItem(g);
        for (int c = 0; c < group->childCount(); ++c) {
            if (group->child(c)->data(0, kIdRole).toString() == id) {
                m_tree->setCurrentItem(group->child(c));
                return;
            }
        }
    }
}

// 右側清單目前選取的傳送目標
QString MainWindow::targetPeerId() const
{
    const QListWidgetItem *current = m_peerList ? m_peerList->currentItem() : nullptr;
    return current ? current->data(kIdRole).toString() : QString();
}

QString MainWindow::targetPeerName() const
{
    const QListWidgetItem *current = m_peerList ? m_peerList->currentItem() : nullptr;
    return current ? current->data(kIdRole + 1).toString() : QString();
}

// ------------------------------------------------------------------ 選單動作

// 開啟之前另存的口袋檔（取代目前的內容）
void MainWindow::openPocketFile()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("開啟口袋檔"), QString(), tr("EdgeFlow 口袋 (*.json)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!m_store.load(path, &error))
        QMessageBox::warning(this, tr("無法開啟"), error);
}

// 另存口袋檔（口袋本身會自動存檔，這裡是另外存一份副本）
void MainWindow::savePocketFileAs()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("另存口袋檔"), QStringLiteral("pocket.json"), tr("EdgeFlow 口袋 (*.json)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!m_store.save(path, &error))
        QMessageBox::warning(this, tr("無法儲存"), error);
    else
        statusBar()->showMessage(tr("已另存到 %1").arg(QDir::toNativeSeparators(path)), 4000);
}

// 匯出 Markdown 筆記
void MainWindow::exportMarkdown()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("匯出 Markdown"), QStringLiteral("筆記.md"), tr("Markdown (*.md)"));
    if (path.isEmpty())
        return;
    QString error;
    if (!m_store.exportMarkdown(path, &error))
        QMessageBox::warning(this, tr("匯出失敗"), error);
    else
        statusBar()->showMessage(tr("已匯出到 %1").arg(QDir::toNativeSeparators(path)), 4000);
}

// 設定選取片段的重要程度。資料變動後清單會自動重新排序並存檔，選取的片段維持選取
void MainWindow::setSelectedImportance(int importance)
{
    const QStringList ids = selectedItemIds();
    if (ids.isEmpty())
        return;
    m_store.setImportance(ids, importance);
    updateStatus();  // 點了原本就打勾的項目時資料沒有變動，也要把勾選狀態還原
    const QString label = importance > 0 ? tr("重要") : importance < 0 ? tr("不急") : tr("普通");
    statusBar()->showMessage(tr("已將 %1 個片段設為「%2」").arg(ids.size()).arg(label), 4000);
}

// 刪除選取的片段：2 筆以上先確認；刪除後一併清掉口袋自己的複本
void MainWindow::deleteSelected()
{
    const QStringList ids = selectedItemIds();
    if (ids.isEmpty())
        return;
    // 先複製一份要刪除的片段資料（刪除後就找不到了），之後用來清理檔案
    QList<PocketItem> removedItems;
    for (const QString &id : ids) {
        if (const PocketItem *item = m_store.find(id))
            removedItems.append(*item);
    }
    // 2 筆以上先確認；其中有收到的檔案時，一併說明檔案會移到資源回收筒
    if (ids.size() > 1) {
        QString question = tr("確定要刪除選取的 %1 個片段嗎？").arg(ids.size());
        if (containsReceivedFiles(removedItems))
            question += tr("\n從別台電腦收到的檔案會一併移到資源回收筒。");
        if (QMessageBox::question(this, tr("刪除片段"), question) != QMessageBox::Yes)
            return;
    }
    const int removed = m_store.removeItems(ids);
    showDeletionResult(removed, deletePocketCopies(removedItems));
}

// 清空口袋（先確認）
void MainWindow::clearPocket()
{
    const QList<PocketItem> removedItems = m_store.items();
    QString question = tr("確定要刪除口袋中的 %1 個片段嗎？").arg(removedItems.size());
    if (containsReceivedFiles(removedItems))
        question += tr("\n從別台電腦收到的檔案會一併移到資源回收筒。");
    if (QMessageBox::question(this, tr("清空口袋"), question) == QMessageBox::Yes) {
        m_store.clear();
        showDeletionResult(removedItems.size(), deletePocketCopies(removedItems));
    }
}

// 刪除片段時一併清理檔案，依檔案所在位置分成三種處理：
//  1. 口袋自己保存的截圖與檔案複本（images/、files/）→ 直接刪除
//  2. 從別台電腦收到、存在接收資料夾（「下載\EdgeFlow」）的檔案 → 移到資源回收筒，刪錯還能還原
//  3. 其他位置的檔案（使用者的原始檔案）→ 一律不動
// 第 2 種只處理接收時建立的片段（有「傳送自」）；自己收集的片段即使檔案剛好在接收資料夾也不動。
MainWindow::CleanupResult MainWindow::deletePocketCopies(const QList<PocketItem> &items)
{
    // 判斷 path 是否位於 folder 之內（Windows 的路徑不分大小寫）
    const auto inside = [](const QString &path, const QString &folder) {
        const QString file = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
        const QString base = QDir::cleanPath(QFileInfo(folder).absoluteFilePath()) + QLatin1Char('/');
        return file.startsWith(base, Qt::CaseInsensitive);
    };
    CleanupResult result;
    // 收到的檔案移到資源回收筒；移不動（例如正被其他程式開啟）就記下檔名，檔案留在原處
    const auto trashIfReceived = [&](const PocketItem &item, const QString &path) {
        if (item.receivedFrom.isEmpty() || !inside(path, receiveDir()) || !QFileInfo::exists(path))
            return;
        const bool moved = m_moveToTrash ? m_moveToTrash(path) : QFile::moveToTrash(path);
        if (moved)
            ++result.trashed;
        else
            result.failed.append(QFileInfo(path).fileName());
    };
    for (const PocketItem &item : items) {
        if (item.kind == QLatin1String("image")) {
            if (inside(item.imagePath, imageDir()))
                QFile::remove(item.imagePath);  // 1. 口袋自己的截圖
            else
                trashIfReceived(item, item.imagePath);  // 2. 收到的圖片
        }
        for (const QString &file : item.files) {
            if (inside(file, filesDir()))
                QFile::remove(file);  // 1. 口袋自己的檔案複本
            else
                trashIfReceived(item, file);  // 2. 收到的檔案
        }
        // 移除已經清空的 files/<片段ID>/ 資料夾；ID 含有路徑字元時跳過，避免刪到其他位置
        if (!item.id.isEmpty() && !item.id.contains(QLatin1Char('/')) && !item.id.contains(QLatin1Char('\\'))
            && !item.id.startsWith(QLatin1Char('.')))
            QDir(filesDir()).rmdir(item.id);  // rmdir 只會刪除空資料夾
    }
    return result;
}

// 狀態列顯示刪除結果，例如「已刪除 2 個片段，收到的檔案（1 個）已移到資源回收筒」。
// 有檔案移不動時顯示久一點，並說明要使用者自己處理。
void MainWindow::showDeletionResult(int removed, const CleanupResult &result)
{
    QString message = tr("已刪除 %1 個片段").arg(removed);
    if (result.trashed > 0)
        message += tr("，收到的檔案（%1 個）已移到資源回收筒").arg(result.trashed);
    if (!result.failed.isEmpty()) {
        message += tr("；%1 無法移到資源回收筒（可能正被其他程式開啟），請關閉後自行刪除")
                       .arg(result.failed.join(QStringLiteral("、")));
        statusBar()->showMessage(message, 15000);
        return;
    }
    statusBar()->showMessage(message, 6000);
}

// 測試用：換掉「移到資源回收筒」的方式
void MainWindow::setTrashHandler(TrashHandler handler)
{
    m_moveToTrash = std::move(handler);
}

// 把選取的片段放回剪貼簿（Ctrl+C、連點兩下、右鍵「複製」）
void MainWindow::copySelected()
{
    const PocketItem *item = m_store.find(selectedItemId());
    if (!item)
        return;
    if (item->kind == QLatin1String("image") && !QFileInfo::exists(item->imagePath)) {
        notify(tr("無法複製"), tr("圖片檔已不存在：%1").arg(QDir::toNativeSeparators(item->imagePath)));
        return;
    }
    QMimeData *mime = createMimeData(*item, MimePurpose::Clipboard);
    TestLog::write(QStringLiteral("pocket_copy"), {{QStringLiteral("kind"), item->kind},
                                                   {QStringLiteral("formats"), QJsonArray::fromStringList(mime->formats())}});
    QGuiApplication::clipboard()->setMimeData(mime);  // 交給剪貼簿之後，由剪貼簿負責釋放 mime
    notify(tr("已複製"), tr("%1 已放進剪貼簿，到 Word 或 PPT 按 Ctrl+V 貼上").arg(item->summary(30)));
}

// 傳送選取的片段（Ctrl+T）
void MainWindow::sendSelected()
{
    if (const PocketItem *item = m_store.find(selectedItemId()))
        sendItem(*item);
}

// 「關於」對話框
void MainWindow::about()
{
    QMessageBox::about(this, tr("關於 EdgeFlow"),
                       tr("<b>EdgeFlow</b> 螢幕邊緣磁吸口袋與跨裝置傳送門（技術驗證原型）<br>"
                          "Qt %1・視窗程式設計期末專題").arg(QString::fromLatin1(qVersion())));
}

// 結束程式：停止自動存檔計時，立刻存檔，然後離開
void MainWindow::quit()
{
    m_quitting = true;
    m_autosave.stop();
    m_store.save(pocketPath());
    QApplication::quit();
}

// 顯示口袋視窗並帶到最前面（從系統匣或游標停在左邊緣時叫出）
void MainWindow::showPocket()
{
    showNormal();
    raise();
    activateWindow();
}

// 按下視窗的 X：有系統匣時只隱藏視窗（感應條與快捷鍵繼續運作），第一次會跳出提示；
// 真正結束程式要從系統匣選「離開」
void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_tray && !m_quitting) {
        hide();
        event->ignore();
        if (!m_trayHintShown) {
            m_trayHintShown = true;
            showTrayMessage(tr("EdgeFlow 仍在執行"), tr("感應條會繼續運作；要結束請在系統匣圖示按右鍵選「離開」。"));
        }
        return;
    }
    QMainWindow::closeEvent(event);
}

// ------------------------------------------------------------------ 資料位置

// 口袋檔：有 --data-dir 時放在指定資料夾；否則在 %APPDATA%\EdgeFlow\EdgeFlow\pocket.json
QString MainWindow::pocketPath() const
{
    if (!m_options.dataDir.isEmpty())
        return QDir(m_options.dataDir).filePath(QStringLiteral("pocket.json"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("pocket.json"));
}

// 使用者設定：口袋檔旁邊的 settings.ini
QString MainWindow::settingsPath() const
{
    return QFileInfo(pocketPath()).absoluteDir().filePath(QStringLiteral("settings.ini"));
}

// 檔案複本：口袋檔旁邊的 files/ 資料夾
QString MainWindow::filesDir() const
{
    return QFileInfo(pocketPath()).absoluteDir().filePath(QStringLiteral("files"));
}

// 截圖：口袋檔旁邊的 images/ 資料夾
QString MainWindow::imageDir() const
{
    return QFileInfo(pocketPath()).absoluteDir().filePath(QStringLiteral("images"));
}

// 收到的檔案：有 --data-dir 時放在其中的 received/；否則放在「下載\EdgeFlow」
QString MainWindow::receiveDir() const
{
    if (!m_options.dataDir.isEmpty())
        return QDir(m_options.dataDir).filePath(QStringLiteral("received"));
    return QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).filePath(QStringLiteral("EdgeFlow"));
}
