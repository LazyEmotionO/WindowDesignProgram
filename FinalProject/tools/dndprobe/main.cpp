// dndprobe: drives a real Windows drag-and-drop (or a click) with synthetic mouse
// input so EdgeFlow's edge strips can be verified end to end.
//
//   dndprobe click --edge left|right --out result.json
//   dndprobe drag  --edge left|right [--hold-ms N] [--source-url URL] [--text T] --out result.json
//
// Safety: the probe only releases or clicks when the window under the target point
// belongs to the probe or to EdgeFlow (FinalProject.exe); otherwise it moves back
// and releases over its own window, so nothing is ever dropped into the user's apps.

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

namespace {

// ---------------------------------------------------------------- Win32 helpers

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

void leftButton(bool down)
{
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    SendInput(1, &input, sizeof(INPUT));
}

void sleepMs(int ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

struct WindowInfo
{
    QString title;
    QString process;
    quint32 pid = 0;
};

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

WindowInfo windowAt(const QPoint &p)
{
    return describe(GetAncestor(WindowFromPoint(POINT{p.x(), p.y()}), GA_ROOT));
}

bool isOurs(const WindowInfo &w)
{
    return w.pid == GetCurrentProcessId() || w.process.compare(QStringLiteral("FinalProject.exe"), Qt::CaseInsensitive) == 0;
}

QJsonObject toJson(const WindowInfo &w)
{
    return {{QStringLiteral("title"), w.title}, {QStringLiteral("process"), w.process}};
}

QRect nativeRectOf(QWidget *w)
{
    RECT r;
    GetWindowRect(reinterpret_cast<HWND>(w->winId()), &r);
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

void placeNative(QWidget *w, const QRect &r, bool topmost)
{
    // Twice: moving onto a monitor with a different scale factor triggers WM_DPICHANGED,
    // which resizes the window; the second call lands it exactly once it is on that monitor.
    for (int i = 0; i < 2; ++i) {
        SetWindowPos(reinterpret_cast<HWND>(w->winId()), topmost ? HWND_TOPMOST : HWND_TOP, r.x(), r.y(), r.width(),
                     r.height(), SWP_SHOWWINDOW);
        QApplication::processEvents();
    }
}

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

// ---------------------------------------------------------------- probe windows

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
        result = drag.exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction); // blocks until release on Windows
    }

private:
    QByteArray m_text;
    QByteArray m_url;
    QPoint m_press;
};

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
        dropped = true; // the drop fell through the edge strip
        event->acceptProposedAction();
    }
    void mousePressEvent(QMouseEvent *) override { clicked = true; }
};

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addPositionalArgument(QStringLiteral("mode"), QStringLiteral("click or drag"));
    const QCommandLineOption edgeOpt(QStringLiteral("edge"), QStringLiteral("left or right"), QStringLiteral("edge"), QStringLiteral("left"));
    const QCommandLineOption holdOpt(QStringLiteral("hold-ms"), QStringLiteral("Time to hold at the edge."), QStringLiteral("ms"), QStringLiteral("150"));
    const QCommandLineOption urlOpt(QStringLiteral("source-url"), QStringLiteral("SourceURL in the HTML Format."), QStringLiteral("url"));
    const QCommandLineOption textOpt(QStringLiteral("text"), QStringLiteral("Dragged text."), QStringLiteral("text"), QStringLiteral("EdgeFlow 拖放測試文字"));
    const QCommandLineOption outOpt(QStringLiteral("out"), QStringLiteral("Write the JSON result here."), QStringLiteral("file"));
    parser.addOptions({edgeOpt, holdOpt, urlOpt, textOpt, outOpt});
    parser.process(app);

    const QString mode = parser.positionalArguments().value(0);
    const ScreenEdge edge = parser.value(edgeOpt) == QLatin1String("right") ? ScreenEdge::Right : ScreenEdge::Left;
    const int holdMs = parser.value(holdOpt).toInt();
    QJsonObject result{{QStringLiteral("mode"), mode}, {QStringLiteral("edge"), parser.value(edgeOpt)}, {QStringLiteral("holdMs"), holdMs}};

    const auto finish = [&](int code) {
        const QByteArray json = QJsonDocument(result).toJson(QJsonDocument::Compact);
        if (parser.isSet(outOpt)) {
            QFile out(parser.value(outOpt));
            if (out.open(QIODevice::WriteOnly))
                out.write(json);
        }
        QTimer::singleShot(0, &app, [code] { QCoreApplication::exit(code); });
    };

    // Target: middle of the longest outer edge segment.
    const QList<QRect> segments = outerEdgeSegments(monitorRects(), edge, 1, 300);
    if (segments.isEmpty()) {
        result.insert(QStringLiteral("error"), QStringLiteral("no outer edge found"));
        finish(2);
        return QApplication::exec();
    }
    QRect segment = segments.first();
    for (const QRect &s : segments)
        if (s.height() > segment.height())
            segment = s;
    const QPoint target(segment.x(), segment.y() + segment.height() / 2);
    result.insert(QStringLiteral("target"), QJsonArray{target.x(), target.y()});

    // A window of ours under the strip: catches clicks / drops that fall through.
    Catcher catcher(QStringLiteral("probe catcher"));
    const QRect catcherRect = edge == ScreenEdge::Left ? QRect(target.x(), target.y() - 150, 360, 300)
                                                       : QRect(target.x() - 359, target.y() - 150, 360, 300);
    // Topmost so it is above the user's windows, then lift EdgeFlow's strips above it again:
    // the strip must be the top window at the edge for the click-through check to mean anything.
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

    std::atomic<bool> done{false};
    std::thread driver;
    WindowInfo atTarget;
    WindowInfo foregroundAfter;
    bool released = false;

    if (mode == QLatin1String("click")) {
        driver = std::thread([&] {
            sleepMs(400);
            moveTo(target);
            sleepMs(200);
            atTarget = windowAt(target);
            if (isOurs(atTarget)) { // never click into someone else's window
                leftButton(true);
                sleepMs(60);
                leftButton(false);
                released = true;
            }
            sleepMs(300);
            moveTo(catcherRect.center() + QPoint(edge == ScreenEdge::Left ? 120 : -120, 0));
            done = true;
        });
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

    // drag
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
        leftButton(true); // also activates the source window, like a real user
        sleepMs(120);
        for (int i = 1; i <= 5; ++i) {
            moveTo(start + QPoint(i * 6, 0));
            sleepMs(40);
        }
        sleepMs(300); // drag loop running; EdgeFlow notices the drag
        const QPoint from = start + QPoint(30, 0);
        constexpr int steps = 30;
        for (int i = 1; i <= steps; ++i) {
            const double t = double(i) / steps;
            moveTo(QPoint(int(from.x() + (target.x() - from.x()) * t), int(from.y() + (target.y() - from.y()) * t)));
            sleepMs(16);
        }
        for (int waited = 0; waited < holdMs; waited += 50) { // keep pushing against the edge
            moveTo(target);
            sleepMs(50);
        }
        atTarget = windowAt(target);
        if (!isOurs(atTarget)) {
            moveTo(start); // never drop into someone else's window
            sleepMs(200);
        }
        leftButton(false);
        released = true;
        sleepMs(500);
        foregroundAfter = describe(GetForegroundWindow());
        moveTo(start);
        done = true;
    });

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
    QTimer::singleShot(20000, &app, [&] {
        if (done)
            return;
        result.insert(QStringLiteral("error"), QStringLiteral("timeout"));
        leftButton(false);
        finish(3);
    });
    return QApplication::exec();
}
