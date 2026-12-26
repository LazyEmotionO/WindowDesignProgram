#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include "appoptions.h"
#include "dragmonitor.h"
#include "foregroundinfo.h"
#include "mimeextract.h"
#include "peerservice.h"
#include "pocketstore.h"

#include <QHash>
#include <functional>
#include <QIcon>
#include <QMainWindow>
#include <QStringList>
#include <QTimer>

class EdgeStrip;
class GlobalHotkey;
class QAction;
class QLabel;
class QListWidget;
class QMenu;
class QSystemTrayIcon;
class QTextBrowser;
class QTreeWidget;

// The pocket manager. Lists captured snippets grouped by where they came from,
// shows their provenance, exports them, and owns the edge strips and LAN transfer.
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(const AppOptions &options, QWidget *parent = nullptr);
    ~MainWindow() override;

    void showPocket();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void createActions();
    void createMenus();
    void createToolBar();
    void createCentralWidget();
    void createPeerDock();
    void createStatusBar();
    void createTray();
    QIcon themedIcon(QIcon::ThemeIcon name, int fallback) const;

    void startNetwork();
    void setupHotkey();
    void rebuildStrips();
    void setStripsEnabled(bool enabled);
    void setDragging(bool dragging);

    void onContentDropped(ScreenEdge edge, const ExtractedContent &content, const ForegroundInfo &source);
    QString addToPocket(const ExtractedContent &content, const ForegroundInfo &source); // returns the new item id
    void captureClipboard();
    void resolveUrlWithUiAutomation(const QString &itemId, quintptr hwnd);
    void sendCaptured(const ExtractedContent &content, const ForegroundInfo &window); // just dragged or copied
    void sendItem(const PocketItem &item);                                            // keeps its stored provenance
    void sendContent(const ExtractedContent &content, const SourceInfo &source, const QDateTime &capturedAt);
    void sendClipboard();
    ForegroundInfo clipboardSourceWindow() const;
    // Reads a browser's address bar off the GUI thread; `done` gets "" on failure or after timeoutMs (0 = no limit).
    void readBrowserUrl(quintptr hwnd, int timeoutMs, std::function<void(const QString &url)> done);
    void notify(const QString &title, const QString &text);
    void onSendFinished(const QString &transferId, bool ok, qint64 bytes, qint64 elapsedMs, const QString &error);
    void onItemReceived(const ReceivedItem &item);

    void refreshTree();
    void showItem(const QString &id);
    QString extraSourceRows(const PocketItem &item) const;
    void refreshPreview();                            // current snippet, or a list when several are selected
    void showSelectionSummary(const QStringList &ids);
    void refreshPeers();
    void updateStatus();
    QString selectedItemId() const;      // the one selected snippet, or empty when 0 or several are selected
    QStringList selectedItemIds() const; // every selected snippet, in list order
    void selectItem(const QString &id);
    QString targetPeerId() const;
    QString targetPeerName() const;

    void openPocketFile();
    void savePocketFileAs();
    void exportMarkdown();
    void deleteSelected();
    void clearPocket();
    void deletePocketCopies(const QList<PocketItem> &items) const;
    void sendSelected();
    void copySelected();
    void about();
    void quit();

    QString pocketPath() const;
    QString imageDir() const;
    QString filesDir() const; // full copies of captured files, one folder per snippet
    QString receiveDir() const;

    AppOptions m_options;
    PocketStore m_store;
    DragMonitor m_dragMonitor;
    PeerService *m_peers = nullptr;
    GlobalHotkey *m_hotkey = nullptr;       // send clipboard to the selected device
    GlobalHotkey *m_pocketHotkey = nullptr; // put clipboard into the pocket
    QList<EdgeStrip *> m_strips;
    QHash<QString, QStringList> m_dropFormats; // item id -> formats seen at drop (diagnostics)
    QHash<QString, QString> m_pendingSends;    // transfer id -> description
    QTimer m_autosave;
    bool m_quitting = false;
    bool m_trayHintShown = false;

    QTreeWidget *m_tree = nullptr;
    QTextBrowser *m_preview = nullptr;
    QListWidget *m_peerList = nullptr;
    QLabel *m_localDevice = nullptr;
    QLabel *m_stripStatus = nullptr;
    QLabel *m_peerStatus = nullptr;
    QLabel *m_itemStatus = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QMenu *m_viewMenu = nullptr;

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
    QAction *m_actAbout = nullptr;
};

#endif // MAINWINDOW_H
