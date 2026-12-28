// ============================================================================
// edgestrip.cpp：感應條的實作
// ----------------------------------------------------------------------------
// 重點：
//   applyMouseTransparency()：切換 WS_EX_TRANSPARENT，決定滑鼠是否穿透
//   applyNativeGeometry()：用 SetWindowPos 以實體像素擺放，Hover / Armed 時變寬
//   dropEvent()：右邊緣沒有停滿時間就放開 → 拒絕（dropRejected）
//   paintEvent()：依狀態畫出細條、漸層光暈、充電條與提示文字
// ============================================================================
#include "edgestrip.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLinearGradient>
#include <QPainter>

#include <windows.h>

// 匿名命名空間：只在本檔使用的常數
namespace {
constexpr int kHoverWidth = 48;  // Hover 時的寬度（邏輯像素）
constexpr int kArmedWidth = 200;  // Armed 時的寬度（邏輯像素），寬到可以顯示「放開即傳送」文字
const QColor kPocketColor(0x15, 0x5E, 0x63);  // 口袋（左邊緣）的顏色：深青色
const QColor kPortalColor(0xE4, 0x57, 0x2E);  // 傳送門（右邊緣）的顏色：橘色
} // namespace

// 建構子：設定視窗旗標與屬性，建立原生視窗，一開始就設成滑鼠穿透
EdgeStrip::EdgeStrip(ScreenEdge edge, const QRect &nativeAnchor, const QRect &logicalAnchor, qreal devicePixelRatio,
                     QWidget *parent)
    // Tool：不出現在工作列；Frameless：沒有標題列與邊框；StaysOnTop：永遠在最上層；
    // WindowDoesNotAcceptFocus：不搶走使用者正在操作的視窗焦點
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                          | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
    , m_edge(edge)
    , m_anchor(nativeAnchor)
    , m_dpr(devicePixelRatio)
{
    // 背景透明（待命時完全看不到）；顯示時不啟用視窗；可以接收拖放
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAcceptDrops(true);
    setWindowTitle(edge == ScreenEdge::Left ? QStringLiteral("EdgeFlow 口袋感應條") : QStringLiteral("EdgeFlow 傳送門感應條"));

    // 停留計時器只觸發一次：時間到時如果還在 Hover，就切換成 Armed
    m_dwellTimer.setSingleShot(true);
    connect(&m_dwellTimer, &QTimer::timeout, this, [this] {
        if (m_state == State::Hover)
            setState(State::Armed);
    });
    // 約每秒 30 次重繪，讓充電條平順地填滿
    m_animation.setInterval(33);
    connect(&m_animation, &QTimer::timeout, this, qOverload<>(&QWidget::update));

    // 先告訴 Qt 正確的大小，否則 show() 時會套用預設的 640×480
    setGeometry(logicalAnchor);
    winId();  // 現在就建立原生視窗，才能設定 Windows 視窗樣式與實體像素位置
    applyMouseTransparency(true);
    applyNativeGeometry();
}

// 設定傳送目標名稱，並重繪
void EdgeStrip::setTargetLabel(const QString &label)
{
    m_targetLabel = label;
    update();
}

// DragMonitor 偵測到拖曳開始 → Ready；拖曳結束 → 回到 Idle
void EdgeStrip::setDragActive(bool active)
{
    m_dragActive = active;
    if (active && m_state == State::Idle)
        setState(State::Ready);
    else if (!active && m_state != State::Idle)
        setState(State::Idle);
}

// 拖曳的東西進入感應條：接受（複製動作），開始計時並切換成 Hover
void EdgeStrip::dragEnterEvent(QDragEnterEvent *event)
{
    event->setDropAction(Qt::CopyAction);
    event->accept();
    m_hoverClock.start();
    setState(State::Hover);
    // 傳送門需要停留：啟動停留計時器
    if (m_dwellMs > 0)
        m_dwellTimer.start(m_dwellMs);
}

// 拖曳在感應條上移動
void EdgeStrip::dragMoveEvent(QDragMoveEvent *event)
{
    // 一律接受：滑鼠被擋在螢幕邊緣不動時，Qt 會沿用上一次的回答、不再詢問，
    // 所以停留時間是否足夠改在 dropEvent() 判斷
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

// 拖曳離開感應條：停止計時，回到 Ready（或 Idle）
void EdgeStrip::dragLeaveEvent(QDragLeaveEvent *event)
{
    Q_UNUSED(event)
    m_dwellTimer.stop();
    setState(m_dragActive ? State::Ready : State::Idle);
}

// 放下：判斷停留時間，整理內容，發出 contentDropped()
void EdgeStrip::dropEvent(QDropEvent *event)
{
    // 先讀前景視窗：感應條不搶焦點，所以前景視窗就是使用者拖曳出來的那個程式
    const ForegroundInfo source = queryForegroundWindow();
    const int heldMs = m_hoverClock.isValid() ? int(m_hoverClock.elapsed()) : 0;
    m_dwellTimer.stop();

    // 傳送門還沒停滿時間就放開
    if (m_dwellMs > 0 && m_state != State::Armed) {
        event->ignore();  // 拒絕這次放下：視為不小心經過
        setState(m_dragActive ? State::Ready : State::Idle);
        emit dropRejected(m_edge, heldMs);
        return;
    }

    // 把拖放資料整理成文字、圖片或檔案，接受放下並通知 MainWindow
    const ExtractedContent content = extractContent(*event->mimeData());
    event->setDropAction(Qt::CopyAction);
    event->accept();
    setState(m_dragActive ? State::Ready : State::Idle);
    emit contentDropped(m_edge, content, source);
}

// 繪製感應條。視窗背景是透明的，所以畫出來的透明度就是看到的樣子
void EdgeStrip::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter painter(this);
    // 先把整個區域清成完全透明（Source 模式會直接覆蓋，而不是疊加）
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    if (m_state == State::Idle)
        return;  // 待命時什麼都不畫：螢幕上完全看不到

    // 接下來改回一般的疊加模式，並開啟反鋸齒
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool left = m_edge == ScreenEdge::Left;
    const QColor accent = left ? kPocketColor : kPortalColor;

    // Ready：畫一條半透明的細色條，提示「可以拖到這裡」
    if (m_state == State::Ready) {
        QColor line = accent;
        line.setAlpha(170);
        painter.fillRect(rect(), line);
        return;
    }

    // Hover / Armed：從螢幕邊緣往內的漸層光暈。透明度永遠不會是 0，
    // 因為完全透明的像素會被 Windows 當成「不存在」，拖曳就落不到那裡
    QLinearGradient glow(left ? rect().topLeft() : rect().topRight(), left ? rect().topRight() : rect().topLeft());
    QColor strong = accent;
    strong.setAlpha(m_state == State::Armed ? 240 : 210);
    QColor faint = accent;
    faint.setAlpha(m_state == State::Armed ? 190 : 12);
    glow.setColorAt(0.0, strong);
    glow.setColorAt(1.0, faint);
    painter.fillRect(rect(), glow);

    // 提示文字用白色粗體
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setBold(true);
    font.setPointSizeF(10.5);
    painter.setFont(font);

    // Armed：在中間顯示「放開即傳送到 ○○」
    if (m_state == State::Armed) {
        const QString label = m_targetLabel.isEmpty() ? tr("放開即傳送")
                                                      : tr("放開即傳送到\n%1").arg(m_targetLabel);
        painter.drawText(rect().adjusted(12, 0, -12, 0), Qt::AlignCenter | Qt::TextWordWrap, label);
        return;
    }

    // Hover 中的傳送門：
    if (!left && m_dwellMs > 0) {
        // 充電條：停留越久填得越滿，填滿就進入 Armed
        const qreal progress = dwellProgress();
        const QRectF bar(left ? 4 : width() - 10, height() * (1.0 - progress), 6, height() * progress);
        painter.fillRect(bar, QColor(255, 255, 255, 220));
    }

    // Hover：沿著感應條直向顯示提示文字（左邊轉 90 度，右邊轉 -90 度）
    const QString label = left ? tr("放開 → 收進口袋") : tr("停留開啟傳送門");
    painter.save();
    painter.translate(rect().center());
    painter.rotate(left ? 90 : -90);
    painter.drawText(QRect(-height() / 2, -width() / 2, height(), width()), Qt::AlignCenter, label);
    painter.restore();
}

// 視窗顯示時重新套用穿透設定與實體像素位置
void EdgeStrip::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyMouseTransparency(m_state == State::Idle);
    // QShowEvent 會在原生視窗真正出現之前就送達，所以用 singleShot(0) 延到下一輪事件迴圈再修正位置
    QTimer::singleShot(0, this, [this] {
        applyMouseTransparency(m_state == State::Idle);
        applyNativeGeometry();
    });
}

// 切換狀態：更新滑鼠穿透（只有 Idle 時穿透）、視窗寬度、動畫與畫面
void EdgeStrip::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    applyMouseTransparency(state == State::Idle);
    applyNativeGeometry();
    // 只有傳送門在 Hover 時需要動畫（充電條）
    if (state == State::Hover && m_dwellMs > 0)
        m_animation.start();
    else
        m_animation.stop();
    if (!isVisible())
        show();
    repaint();  // 立即重繪：新的透明度要馬上生效，拖放的命中判斷才會正確
}

// 各狀態的實體寬度：Hover 與 Armed 依縮放比例放大；Idle 與 Ready 維持原本的細條
int EdgeStrip::nativeWidthFor(State state) const
{
    switch (state) {
    case State::Hover:
        return qRound(kHoverWidth * m_dpr);
    case State::Armed:
        return qRound(kArmedWidth * m_dpr);
    case State::Idle:
    case State::Ready:
        break;
    }
    return m_anchor.width();
}

// 用 Win32 的 SetWindowPos 以實體像素擺放視窗，並維持在最上層（HWND_TOPMOST）。
// 右邊緣變寬時往左（往螢幕內）長，所以 x 要減去寬度。SWP_NOACTIVATE：不搶焦點。
void EdgeStrip::applyNativeGeometry()
{
    const int width = nativeWidthFor(m_state);
    const int x = m_edge == ScreenEdge::Left ? m_anchor.x() : m_anchor.x() + m_anchor.width() - width;
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, x, m_anchor.y(), width, m_anchor.height(),
                 SWP_NOACTIVATE);
}

// 設定 Windows 延伸視窗樣式（Extended Window Style）：
//   WS_EX_LAYERED：分層視窗，支援逐像素透明
//   WS_EX_NOACTIVATE：點到也不會變成前景視窗
//   WS_EX_TOOLWINDOW：不出現在工作列與 Alt+Tab
//   WS_EX_TRANSPARENT：滑鼠穿透，事件直接交給後面的視窗（只在待命時開啟）
void EdgeStrip::applyMouseTransparency(bool transparent)
{
    HWND hwnd = reinterpret_cast<HWND>(winId());
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    style |= WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    if (transparent)
        style |= WS_EX_TRANSPARENT;
    else
        style &= ~LONG_PTR(WS_EX_TRANSPARENT);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style);
}

// 停留進度：已停留時間 ÷ 需要的時間，限制在 0.0～1.0 之間
qreal EdgeStrip::dwellProgress() const
{
    if (m_dwellMs <= 0 || !m_hoverClock.isValid())
        return 1.0;
    return qBound<qreal>(0.0, qreal(m_hoverClock.elapsed()) / m_dwellMs, 1.0);
}
