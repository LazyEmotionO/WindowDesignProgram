// ============================================================================
// tools/dndprobe/main.cpp：端對端測試工具（模擬真實的拖放與點擊）
// ----------------------------------------------------------------------------
// 用 Windows 的 SendInput 產生「真的」滑鼠動作，驗證 EdgeFlow 的感應條：
//   click 模式：在邊緣點一下，確認點擊會穿透感應條、落到後面的視窗
//   drag 模式：從測試視窗拖一段文字到邊緣，確認感應條能接收、會不會搶焦點、
//              傳送門的停留時間判斷是否正確
// 用法：
//   dndprobe click --edge left|right --out result.json
//   dndprobe drag  --edge left|right [--hold-ms N] [--source-url URL] [--text T] --out result.json
// 安全措施：只有目標位置的視窗屬於本工具或 EdgeFlow（FinalProject.exe）時才會放開或點擊；
// 否則會移回自己的視窗再放開，絕不會把東西放進使用者的其他程式。
// ============================================================================

#include "edgegeometry.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QTimer>

#include <atomic>
#include <cmath>
#include <thread>
#include <windows.h>

// 匿名命名空間：只在本檔使用的函式與類別
namespace {

// ---------------------------------------------------------------- Win32 輔助函式

// 用 EnumDisplayMonitors 列出所有螢幕的實體像素矩形
QList<QRect> monitorRects()
{
    QList<QRect> rects;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM param) -> BOOL {
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(monitor, &info)) {
            const RECT &r = info.rcMonitor;
            reinterpret_cast<QList<QRect> *>(param)->append(QRect(r.left, r.top, r.right - r.left, r.bottom - r.top));
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&rects));
    return rects;
}

// 用 SendInput 把游標移到指定的實體像素位置（座標換算成虛擬桌面的 0～65535）
void moveTo(const QPoint &p)
{
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = LONG(std::lround((p.x() - vx) * 65535.0 / (vw - 1)));
    input.mi.dy = LONG(std::lround((p.y() - vy) * 65535.0 / (vh - 1)));
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    SendInput(1, &input, sizeof(INPUT));
}

// 用 SendInput 按下或放開滑鼠左鍵
void leftButton(bool down)
{
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(INPUT));
}

// 暫停目前的執行緒（只在送出滑鼠動作的背景執行緒使用）
void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

// 某個視窗的資訊：代碼、標題、類別名稱、所屬程式
struct WindowInfo
{
    QString title;
    QString process;
    quint32 pid = 0;
};

// 讀取視窗的標題、類別名稱與所屬程式
WindowInfo describe(HWND hwnd)
{
    WindowInfo info;
    if (!hwnd)
        return info;
    wchar_t title[256];
    info.title = QString::fromWCharArray(title, GetWindowTextW(hwnd, title, 256));
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    info.pid = pid;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH * 2];
        DWORD size = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(process, 0, path, &size))
            info.process = QFileInfo(QString::fromWCharArray(path, int(size))).fileName();
        CloseHandle(process);
    }
    return info;
}

// 某個位置最上層的頂層視窗（WindowFromPoint 找到的可能是子視窗，用 GetAncestor 取最外層）
WindowInfo windowAt(const QPoint &p)
{
    return describe(GetAncestor(WindowFromPoint(POINT{p.x(), p.y()}), GA_ROOT));
}

// 是不是本工具或 EdgeFlow 的視窗（只有這兩種情況才允許點擊或放開）
bool isOurs(const WindowInfo &w)
{
    return w.pid == GetCurrentProcessId() || w.process.compare(QStringLiteral("FinalProject.exe"), Qt::CaseInsensitive) == 0;
}

// 把視窗資訊轉成 JSON（寫進測試結果）
QJsonObject toJson(const WindowInfo &w)
{
    return {{QStringLiteral("title"), w.title}, {QStringLiteral("process"), w.process}};
}

// 視窗目前的實體像素位置
QRect nativeRectOf(QWidget *w)
{
    RECT r;
    GetWindowRect(reinterpret_cast<HWND>(w->winId()), &r);
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

// 用實體像素擺放視窗
void placeNative(QWidget *w, const QRect &r, bool topmost)
{
    // 擺兩次：移到縮放比例不同的螢幕時會觸發 WM_DPICHANGED，視窗大小會被改掉；
    // 第二次擺放時視窗已經在那個螢幕上，就會剛好落在正確位置
    for (int i = 0; i < 2; ++i) {
        SetWindowPos(reinterpret_cast<HWND>(w->winId()), topmost ? HWND_TOPMOST : HWND_TOP, r.x(), r.y(), r.width(),
                     r.height(), SWP_SHOWWINDOW);
        QApplication::processEvents();
    }
}

// 組出含 SourceURL 的 CF_HTML，模擬瀏覽器拖曳網頁文字時附帶的資料
QByteArray cfHtml(const QByteArray &fragment, const QByteArray &sourceUrl)
{
    const QByteArray prefix = "<html><body>\r\n<!--StartFragment-->";
    const QByteArray suffix = "<!--EndFragment-->\r\n</body>\r\n</html>";
    QByteArray header = "Version:0.9\r\nStartHTML:%1\r\nEndHTML:%2\r\nStartFragment:%3\r\nEndFragment:%4\r\nSourceURL:"
                        + sourceUrl + "\r\n";
    const auto pad = [](qsizetype v) { return QByteArray::number(v).rightJustified(10, '0'); };
    const qsizetype start = header.size() - 8 + 40;
    const qsizetype fragStart = start + prefix.size();
    const qsizetype fragEnd = fragStart + fragment.size();
    header.replace("%1", pad(start)).replace("%2", pad(fragEnd + suffix.size()));
    header.replace("%3", pad(fragStart)).replace("%4", pad(fragEnd));
    return header + prefix + fragment + suffix;
}

// ---------------------------------------------------------------- 測試用視窗

// 拖曳來源：滑鼠按下並移動後，用 QDrag 拖出一段文字（可附帶 SourceURL）
class DragSource : public QLabel
{
public:
    DragSource(QByteArray text, QByteArray url)
        : QLabel(QStringLiteral("EdgeFlow DnD Probe\n（測試用拖曳來源）"))
        , m_text(std::move(text))
        , m_url(std::move(url))
    {
        setWindowTitle(QStringLiteral("EdgeFlow DnD Probe Source"));
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAlignment(Qt::AlignCenter);
        setStyleSheet(QStringLiteral("background:#155E63;color:white;font-size:16px;"));
    }

    Qt::DropAction result = Qt::IgnoreAction;
    bool dragStarted = false;

protected:
    void mousePressEvent(QMouseEvent *event) override { m_press = event->position().toPoint(); }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (dragStarted || !(event->buttons() & Qt::LeftButton))
            return;
        if ((event->position().toPoint() - m_press).manhattanLength() < QApplication::startDragDistance())
            return;
        dragStarted = true;
        auto *mime = new QMimeData;
        mime->setText(QString::fromUtf8(m_text));
        if (!m_url.isEmpty())
            mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"HTML Format\""), cfHtml(m_text, m_url));
        QDrag drag(this);
        drag.setMimeData(mime);
        result = drag.exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);  // 在 Windows 上會停在這裡，直到放開滑鼠才回傳結果
    }

private:
    QByteArray m_text;
    QByteArray m_url;
    QPoint m_press;
};

// 接收器：放在感應條正後方。如果點擊或放下「穿透」了感應條，就會落到這裡
class Catcher : public QLabel
{
public:
    explicit Catcher(const QString &title)
        : QLabel(title)
    {
        setWindowTitle(QStringLiteral("EdgeFlow DnD Probe Catcher"));
        setWindowFlags(Qt::FramelessWindowHint | Qt::Tool);
        setAlignment(Qt::AlignCenter);
        setStyleSheet(QStringLiteral("background:#FCE9E3;color:#E4572E;font-size:14px;"));
        setAcceptDrops(true);
    }

    bool dropped = false;
    bool clicked = false;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override { event->acceptProposedAction(); }
    void dropEvent(QDropEvent *event) override
    {
        dropped = true;  // 放下穿透了感應條
        event->acceptProposedAction();
    }
    void mousePressEvent(QMouseEvent *) override { clicked = true; }
};

} // namespace

// 主程式：解析參數 → 找出目標邊緣 → 擺好接收器 → 在背景執行緒送出滑鼠動作 → 輸出結果
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    // 命令列參數
    QCommandLineParser parser;
    parser.addPositionalArgument(QStringLiteral("mode"), QStringLiteral("click（點擊）或 drag（拖曳）"));
    const QCommandLineOption edgeOpt(QStringLiteral("edge"), QStringLiteral("left 或 right"), QStringLiteral("edge"), QStringLiteral("left"));
    const QCommandLineOption holdOpt(QStringLiteral("hold-ms"), QStringLiteral("在邊緣停留的毫秒數。"), QStringLiteral("ms"), QStringLiteral("150"));
    const QCommandLineOption urlOpt(QStringLiteral("source-url"), QStringLiteral("HTML Format 中的 SourceURL。"), QStringLiteral("url"));
    const QCommandLineOption textOpt(QStringLiteral("text"), QStringLiteral("要拖曳的文字。"), QStringLiteral("text"), QStringLiteral("EdgeFlow 拖放測試文字"));
    const QCommandLineOption outOpt(QStringLiteral("out"), QStringLiteral("把 JSON 結果寫到這個檔案。"), QStringLiteral("file"));
    parser.addOptions({edgeOpt, holdOpt, urlOpt, textOpt, outOpt});
    parser.process(app);

    const QString mode = parser.positionalArguments().value(0);
    const ScreenEdge edge = parser.value(edgeOpt) == QLatin1String("right") ? ScreenEdge::Right : ScreenEdge::Left;
    const int holdMs = parser.value(holdOpt).toInt();
    QJsonObject result{{QStringLiteral("mode"), mode}, {QStringLiteral("edge"), parser.value(edgeOpt)}, {QStringLiteral("holdMs"), holdMs}};

    // 寫出 JSON 結果並結束程式
    const auto finish = [&](int code) {
        const QByteArray json = QJsonDocument(result).toJson(QJsonDocument::Compact);
        if (parser.isSet(outOpt)) {
            QFile out(parser.value(outOpt));
            if (out.open(QIODevice::WriteOnly))
                out.write(json);
        }
        QTimer::singleShot(0, &app, [code] { QCoreApplication::exit(code); });
    };

    // 目標位置：最長那段外側邊緣的中點
    const QList<QRect> segments = outerEdgeSegments(monitorRects(), edge, 1, 300);
    if (segments.isEmpty()) {
        result.insert(QStringLiteral("error"), QStringLiteral("找不到外側邊緣"));
        finish(2);
        return QApplication::exec();
    }
    QRect segment = segments.first();
    for (const QRect &s : segments)
        if (s.height() > segment.height())
            segment = s;
    const QPoint target(segment.x(), segment.y() + segment.height() / 2);
    result.insert(QStringLiteral("target"), QJsonArray{target.x(), target.y()});

    // 在感應條下方放一個自己的視窗：接住穿透過來的點擊或放下
    Catcher catcher(QStringLiteral("測試接收區"));
    const QRect catcherRect = edge == ScreenEdge::Left ? QRect(target.x(), target.y() - 150, 360, 300)
                                                       : QRect(target.x() - 359, target.y() - 150, 360, 300);
    // 接收器設為最上層，蓋過使用者的視窗；再把 EdgeFlow 的感應條拉到它上面。
    // 感應條必須是邊緣最上層的視窗，「點擊會穿透」的檢查才有意義。
    catcher.setWindowFlag(Qt::WindowStaysOnTopHint);
    catcher.show();
    QApplication::processEvents();
    placeNative(&catcher, catcherRect, true);
    QJsonArray stripsLifted;
    for (const wchar_t *title : {L"EdgeFlow 口袋感應條", L"EdgeFlow 傳送門感應條"}) {
        if (HWND strip = FindWindowW(nullptr, title)) {
            SetWindowPos(strip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            stripsLifted.append(QString::fromWCharArray(title));
        }
    }
    result.insert(QStringLiteral("stripsAboveCatcher"), stripsLifted);

    // 滑鼠動作在背景執行緒送出（主執行緒要繼續處理事件，拖放才能進行）；done 表示動作完成
    std::atomic<bool> done{false};
    std::thread driver;
    WindowInfo atTarget;
    WindowInfo foregroundAfter;
    bool released = false;

    // click 模式：移到目標位置點一下，再看接收器有沒有收到點擊
    if (mode == QLatin1String("click")) {
        driver = std::thread([&] {
            sleepMs(400);
            moveTo(target);
            sleepMs(200);
            atTarget = windowAt(target);
            if (isOurs(atTarget)) {  // 絕不點擊其他程式的視窗
                leftButton(true);
                sleepMs(60);
                leftButton(false);
                released = true;
            }
            sleepMs(300);
            moveTo(catcherRect.center() + QPoint(edge == ScreenEdge::Left ? 120 : -120, 0));
            done = true;
        });
        // 主執行緒每 50 毫秒檢查背景動作是否完成，完成後整理結果
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!done)
                return;
            poll.stop();
            driver.join();
            result.insert(QStringLiteral("windowAtTarget"), toJson(atTarget));
            result.insert(QStringLiteral("clicked"), released);
            result.insert(QStringLiteral("clickReachedWindowBelow"), catcher.clicked);
            finish(0);
        });
        poll.start(50);
        return QApplication::exec();
    }

    // drag 模式：從畫面中央的拖曳來源拖到邊緣，停留 holdMs 毫秒後放開
    DragSource source(parser.value(textOpt).toUtf8(), parser.value(urlOpt).toUtf8());
    const QRect primary = monitorRects().value(0);
    const QRect sourceRect(primary.center().x() - 180, primary.center().y() - 90, 360, 180);
    source.show();
    QApplication::processEvents();
    placeNative(&source, sourceRect, true);
    const QPoint start = nativeRectOf(&source).center();

    driver = std::thread([&] {
        sleepMs(400);
        moveTo(start);
        sleepMs(150);
        leftButton(true);  // 按下（同時讓來源視窗變成前景，和真人操作一樣）
        sleepMs(120);
        // 先小幅移動，超過拖曳門檻讓 QDrag 開始
        for (int i = 1; i <= 5; ++i) {
            moveTo(start + QPoint(i * 6, 0));
            sleepMs(40);
        }
        sleepMs(300);  // 拖放已經開始，讓 EdgeFlow 有時間偵測到拖曳
        // 分 30 步平滑移動到目標位置
        const QPoint from = start + QPoint(30, 0);
        constexpr int steps = 30;
        for (int i = 1; i <= steps; ++i) {
            const double t = double(i) / steps;
            moveTo(QPoint(int(from.x() + (target.x() - from.x()) * t), int(from.y() + (target.y() - from.y()) * t)));
            sleepMs(16);
        }
        for (int waited = 0; waited < holdMs; waited += 50) {  // 持續往邊緣推，模擬使用者停在邊緣
            moveTo(target);
            sleepMs(50);
        }
        // 放開前確認目標位置是我們的視窗，否則移回來源再放開
        atTarget = windowAt(target);
        if (!isOurs(atTarget)) {
            moveTo(start);  // 絕不把東西放進其他程式的視窗
            sleepMs(200);
        }
        leftButton(false);
        released = true;
        sleepMs(500);
        // 記錄放下後的前景視窗（確認感應條沒有搶走焦點）
        foregroundAfter = describe(GetForegroundWindow());
        moveTo(start);
        done = true;
    });

    // 主執行緒每 50 毫秒檢查背景動作是否完成，完成後整理拖放結果
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &app, [&] {
        if (!done)
            return;
        poll.stop();
        driver.join();
        const QString action = source.result == Qt::CopyAction ? QStringLiteral("copy")
                             : source.result == Qt::MoveAction ? QStringLiteral("move")
                                                               : QStringLiteral("none");
        result.insert(QStringLiteral("dragStarted"), source.dragStarted);
        result.insert(QStringLiteral("windowAtTargetBeforeRelease"), toJson(atTarget));
        result.insert(QStringLiteral("dropAction"), action);
        result.insert(QStringLiteral("fellThroughToWindowBelow"), catcher.dropped);
        result.insert(QStringLiteral("foregroundAfterDrop"), toJson(foregroundAfter));
        finish(0);
    });
    poll.start(50);
    // 最多等 20 秒，逾時就放開滑鼠並結束
    QTimer::singleShot(20000, &app, [&] {
        if (done)
            return;
        result.insert(QStringLiteral("error"), QStringLiteral("逾時"));
        leftButton(false);
        finish(3);
    });
    return QApplication::exec();
}
