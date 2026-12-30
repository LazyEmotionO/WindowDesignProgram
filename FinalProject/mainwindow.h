// ============================================================================
// mainwindow.h：口袋主視窗（整個程式的控制中心）
// ----------------------------------------------------------------------------
// MainWindow 繼承 QMainWindow，負責：
//   介面：選單列、工具列、片段清單、預覽區、區網裝置面板、狀態列、系統匣
//   收集：感應條放下、Ctrl+Alt+X → 建立片段並記錄出處
//   傳送：右邊緣、Ctrl+Alt+S、Ctrl+T → 透過 PeerService 傳給其他電腦
//   接收：其他電腦傳來的內容 → 收進口袋並放進剪貼簿
//   管理：預覽、複製、多選刪除、存檔與匯出 Markdown
// 它擁有並串接其他模組：EdgeStrip（感應條）、DragMonitor（拖曳偵測）、
// PocketStore（資料）、PeerService（網路）、GlobalHotkey（快捷鍵）。
// 所屬層級：介面層
// ============================================================================
#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "appoptions.h"
#include "dragmonitor.h"
#include "foregroundinfo.h"
#include "mimeextract.h"
#include "pdfpreview.h"
#include "peerservice.h"
#include "pocketstore.h"

#include <QElapsedTimer>
#include <QHash>
#include <functional>
#include <QIcon>
#include <QMainWindow>
#include <QStringList>
#include <QTimer>

// 前置宣告：標頭檔只用到這些類別的指標，完整定義在 .cpp 才 include
class EdgeStrip;
class GlobalHotkey;
class QAction;
class QLabel;
class QListWidget;
class QMenu;
class QSystemTrayIcon;
class QTextBrowser;
class QTreeWidget;
class QUrl;

// 一則「收到內容」的通知
struct ReceiveNotice
{
    QString itemId;  // 口袋片段的 ID（點通知時用來找到它）
    QString senderName;  // 傳送端的電腦名稱
    QString address;  // 傳送端的 IP 位址（取自實際連線，不是對方自己填的）
    bool knownSender = true;  // 使用者以前選過信任這台電腦（名稱 + IP 都相同）；false 時顯示「不認識的 IP」
    QString description;  // 傳了什麼，例如「檔案：報告.pdf（1.2 MB）」
};

// 口袋主視窗：依出處分組列出片段、顯示出處、匯出筆記，並管理感應條與區網傳輸
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(const AppOptions &options, QWidget *parent = nullptr);  // 建立介面、讀取口袋、啟動感應條與網路
    ~MainWindow() override;  // 刪除感應條（它們是獨立的頂層視窗）

    void showPocket();  // 顯示口袋視窗並帶到最前面

    // 把檔案移到資源回收筒的方式（成功回傳 true）。預設用 QFile::moveToTrash；
    // 測試時換成假的，避免真的把檔案丟進使用者的資源回收筒
    using TrashHandler = std::function<bool(const QString &path)>;
    void setTrashHandler(TrashHandler handler);

protected:
    void closeEvent(QCloseEvent *event) override;  // 按 X 時縮到系統匣，而不是結束程式

private:
    // --- 建立介面 ---
    void createActions();  // 建立所有 QAction（圖示、快捷鍵、狀態列提示）
    void createMenus();  // 選單列
    void createToolBar();  // 工具列
    void createCentralWidget();  // 中央區域：片段清單 + 預覽
    void createPeerDock();  // 右側「區網裝置」面板
    void createStatusBar();  // 狀態列
    void createTray();  // 系統匣圖示與選單
    QIcon themedIcon(QIcon::ThemeIcon name, int fallback) const;  // 優先用系統圖示，沒有時用 Qt 內建圖示

    // --- 啟動各項功能 ---
    void startNetwork();  // 啟動區網服務
    void setupHotkey();  // 註冊兩組全域快捷鍵
    void rebuildStrips();  // 依目前的螢幕重新建立感應條
    void setStripsEnabled(bool enabled);  // 開關感應條
    void setDragging(bool dragging);  // 通知所有感應條：拖曳開始或結束

    // --- 收集與傳送 ---
    void onContentDropped(ScreenEdge edge, const ExtractedContent &content, const ForegroundInfo &source);  // 感應條收到放下的內容
    QString addToPocket(const ExtractedContent &content, const ForegroundInfo &source);  // 收進口袋，回傳新片段的 ID（失敗時為空字串）
    void captureClipboard();  // Ctrl+Alt+X：剪貼簿收進口袋
    void resolveUrlWithUiAutomation(const QString &itemId, quintptr hwnd);  // 在背景讀網址列，補到片段的出處
    void sendCaptured(const ExtractedContent &content, const ForegroundInfo &window);  // 傳送剛拖曳或複製的內容
    void sendItem(const PocketItem &item);  // 傳送口袋裡的片段，沿用它記錄的出處
    void sendContent(const ExtractedContent &content, const SourceInfo &source, const QDateTime &capturedAt);  // 組出傳輸標頭並交給 PeerService
    void sendClipboard();  // Ctrl+Alt+S：傳送剪貼簿
    ForegroundInfo clipboardSourceWindow() const;  // 按下剪貼簿快捷鍵時的來源視窗
    // 在背景執行緒讀瀏覽器網址列，完成後呼叫 done(網址)；
    // 失敗或超過 timeoutMs（0 = 不限時間）時，done 收到空字串
    void readBrowserUrl(quintptr hwnd, int timeoutMs, std::function<void(const QString &url)> done);
    void notify(const QString &title, const QString &text);  // 狀態列訊息 + 系統匣通知
    void onSendFinished(const QString &transferId, bool ok, qint64 bytes, qint64 elapsedMs, const QString &error);  // 一次傳送結束
    Q_INVOKABLE void onTrayMessageClicked();  // 點 Windows 通知：直接開啟剛收到的內容
    void showTrayMessage(const QString &title, const QString &text);  // 一般的 Windows 通知（點了只會開口袋）
    void openReceived(const ReceiveNotice &notice, int count);  // 依種類直接開啟檔案、網站或口袋
    void onItemReceived(const ReceivedItem &item);  // 收到其他電腦傳來的內容

    // --- 畫面更新 ---
    void refreshTree();  // 依出處分組重建片段清單
    void showItem(const QString &id);  // 預覽單一片段
    QString extraSourceRows(const PocketItem &item) const;  // 出處表格的額外列（傳送自、原始位置）
    void refreshPreview();  // 依選取狀態更新預覽：單選顯示內容，多選列出清單
    QString officePreviewHtml(const QString &path, qsizetype index);  // Word / PowerPoint 的預覽：停在這個片段一下子就自動轉檔
    QString pdfPreviewHtml(const PdfPages &pdf);  // PDF 各頁的 HTML；還沒轉好時顯示「正在產生預覽」
    void openPreviewLink(const QUrl &url);  // 按下預覽區的連結：網頁交給瀏覽器，檔案與資料夾交給系統開啟
    void showSelectionSummary(const QStringList &ids);  // 多選時的預覽清單
    void refreshPeers();  // 更新裝置清單
    void updateStatus();  // 更新狀態列與各動作是否可用
    QString selectedItemId() const;  // 剛好選了一個片段時回傳它的 ID，否則為空字串
    QStringList selectedItemIds() const;  // 所有選取的片段 ID（依清單順序）
    void selectItem(const QString &id);  // 選取指定的片段
    QString targetPeerId() const;  // 右側清單選取的裝置 ID
    QString targetPeerName() const;  // 右側清單選取的裝置名稱

    // --- 選單動作 ---
    void openPocketFile();  // 開啟口袋檔
    void savePocketFileAs();  // 另存口袋檔
    void exportMarkdown();  // 匯出 Markdown
    void setSelectedImportance(int importance);  // 設定選取片段的重要程度（1 重要、0 普通、-1 不急）
    void deleteSelected();  // 刪除選取的片段
    void clearPocket();  // 清空口袋
    // 刪除片段時清理檔案的結果
    struct CleanupResult {
        int trashed = 0;     // 移到資源回收筒的「收到的檔案」數量
        QStringList failed;  // 無法移到資源回收筒的檔名（例如正被其他程式開啟）
    };
    CleanupResult deletePocketCopies(const QList<PocketItem> &items);  // 刪除口袋自己的截圖與檔案複本；收到的檔案移到資源回收筒
    void showDeletionResult(int removed, const CleanupResult &result);  // 狀態列顯示刪除了幾筆、檔案如何處理
    void sendSelected();  // 傳送選取的片段
    void copySelected();  // 把選取的片段放回剪貼簿
    void about();  // 關於
    void quit();  // 存檔並結束程式

    // --- 資料位置 ---
    QString settingsPath() const;  // 使用者設定 settings.ini 的位置
    QString pocketPath() const;  // 口袋檔 pocket.json 的位置
    QString imageDir() const;  // 截圖資料夾
    QString filesDir() const;  // 檔案複本資料夾（每個片段一個子資料夾）
    QString receiveDir() const;  // 收到的檔案存放的資料夾

    // --- 成員變數 ---
    AppOptions m_options;  // 命令列設定
    PocketStore m_store;  // 口袋資料
    DragMonitor m_dragMonitor;  // 全域拖曳偵測
    QString m_previewItemId;  // 預覽區目前顯示的片段 ID；沒有選取時也可能是游標所在的片段，多選或空白時為空
    QStringList m_officeRequested;  // 已經要求轉檔的 Word / PowerPoint 檔
    QTimer m_officeDelay;  // 選到 Word / PowerPoint 後稍等一下才轉檔，快速滑過清單時不會一直啟動 Office
    PdfPreview m_pdfPreview;  // 在背景把 PDF 轉成圖片，給預覽區顯示
    PdfPreview m_officePreview;  // Word、PowerPoint 用另一個，各自排隊，PDF 不必等 Office
    PeerService *m_peers = nullptr;  // 區網服務（停用網路時為 nullptr）
    GlobalHotkey *m_hotkey = nullptr;  // Ctrl+Alt+S：把剪貼簿傳給選取的裝置
    GlobalHotkey *m_pocketHotkey = nullptr;  // Ctrl+Alt+X：把剪貼簿收進口袋
    QList<EdgeStrip *> m_strips;  // 所有感應條
    QHash<QString, QStringList> m_dropFormats;  // 片段 ID → 放下時提供的資料格式（診斷用）
    QHash<QString, QString> m_pendingSends;  // 傳輸 ID → 說明文字（傳送結束時顯示「已傳送 ○○」）
    QTimer m_autosave;  // 口袋變動後 400 ms 自動存檔
    bool m_quitting = false;  // 正在結束程式（此時關閉視窗不縮到系統匣）
    bool m_trayHintShown = false;  // 是否已顯示過「仍在執行」的提示
    TrashHandler m_moveToTrash;  // 移到資源回收筒的方式；沒設定時用 QFile::moveToTrash

    // 介面元件
    QTreeWidget *m_tree = nullptr;  // 片段清單（實際型別是 .cpp 裡的 PocketTree）
    QTextBrowser *m_preview = nullptr;  // 預覽區
    QListWidget *m_peerList = nullptr;  // 裝置清單
    QLabel *m_localDevice = nullptr;  // 本機資訊（名稱、IP、快捷鍵狀態）
    QLabel *m_stripStatus = nullptr;  // 狀態列：感應條
    QLabel *m_peerStatus = nullptr;  // 狀態列：裝置數
    QLabel *m_itemStatus = nullptr;  // 狀態列：片段數
    // Windows 只會通知「有人點了通知」，不會說是哪一則，所以要自己記住最後一則收到的內容
    ReceiveNotice m_trayNotice;  // 最後一則「收到內容」通知
    int m_trayCount = 0;  // 短時間內收到幾項；0 表示最後一則通知不是「收到內容」
    QElapsedTimer m_trayTime;  // 距離最後一則通知多久
    QSystemTrayIcon *m_tray = nullptr;  // 系統匣圖示
    QMenu *m_viewMenu = nullptr;  // 「檢視」選單

    // 選單與工具列上的動作。同一個 QAction 可以同時放在選單、工具列與右鍵選單，
    // 文字、圖示、快捷鍵與啟用狀態都會一起變動。
    QAction *m_actOpen = nullptr;
    QAction *m_actSaveAs = nullptr;
    QAction *m_actExport = nullptr;
    QAction *m_actQuit = nullptr;
    QAction *m_actCopy = nullptr;
    QAction *m_actDelete = nullptr;
    QAction *m_actClear = nullptr;
    QAction *m_actSend = nullptr;
    QAction *m_actSendClipboard = nullptr;
    QAction *m_actCaptureClipboard = nullptr;
    QAction *m_actRefreshPeers = nullptr;
    QAction *m_actStrips = nullptr;
    QMenu *m_importanceMenu = nullptr;  // 「重要程度」子選單（編輯選單與右鍵選單共用）
    QList<QAction *> m_importanceActions;  // 重要、普通、不急三個動作；data() 是對應的數值
    QAction *m_actPrepareOffice = nullptr;  // 收到 Word / PowerPoint 時先在背景準備預覽（可勾選，預設關閉）
    QAction *m_actReceiveAlert = nullptr;  // 收到內容時跳出提醒（可勾選，設定會記住）
    QAction *m_actAbout = nullptr;
};

#endif // MAINWINDOW_H
