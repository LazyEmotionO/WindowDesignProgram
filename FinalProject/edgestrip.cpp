#include "edgestrip.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLinearGradient>
#include <QPainter>

#include <windows.h>

namespace {
constexpr int kHoverWidth = 48;  // device-independent pixels
constexpr int kArmedWidth = 200;
const QColor kPocketColor(0x15, 0x5E, 0x63);
const QColor kPortalColor(0xE4, 0x57, 0x2E);
} // namespace

EdgeStrip::EdgeStrip(ScreenEdge edge, const QRect &nativeAnchor, const QRect &logicalAnchor, qreal devicePixelRatio,
                     QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
                          | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint)
    , m_edge(edge)
    , m_anchor(nativeAnchor)
    , m_dpr(devicePixelRatio)
{
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAcceptDrops(true);
    setWindowTitle(edge == ScreenEdge::Left ? QStringLiteral("EdgeFlow 口袋感應條") : QStringLiteral("EdgeFlow 傳送門感應條"));

    m_dwellTimer.setSingleShot(true);
    connect(&m_dwellTimer, &QTimer::timeout, this, [this] {
        if (m_state == State::Hover)
            setState(State::Armed);
    });
    m_animation.setInterval(33);
    connect(&m_animation, &QTimer::timeout, this, qOverload<>(&QWidget::update));

    // Give Qt the right geometry first; otherwise show() applies its default 640x480 size.
    setGeometry(logicalAnchor);
    winId(); // create the native window now so styles and geometry can be applied
    applyMouseTransparency(true);
    applyNativeGeometry();
}

void EdgeStrip::setTargetLabel(const QString &label)
{
    m_targetLabel = label;
    update();
}

void EdgeStrip::setDragActive(bool active)
{
    m_dragActive = active;
    if (active && m_state == State::Idle)
        setState(State::Ready);
    else if (!active && m_state != State::Idle)
        setState(State::Idle);
}

void EdgeStrip::dragEnterEvent(QDragEnterEvent *event)
{
    event->setDropAction(Qt::CopyAction);
    event->accept();
    m_hoverClock.start();
    setState(State::Hover);
    if (m_dwellMs > 0)
        m_dwellTimer.start(m_dwellMs);
}

void EdgeStrip::dragMoveEvent(QDragMoveEvent *event)
{
    // Always accept: Qt reuses the last answer while the cursor is pinned to the
    // screen edge, so the dwell decision is made in dropEvent instead.
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void EdgeStrip::dragLeaveEvent(QDragLeaveEvent *event)
{
    Q_UNUSED(event)
    m_dwellTimer.stop();
    setState(m_dragActive ? State::Ready : State::Idle);
}

void EdgeStrip::dropEvent(QDropEvent *event)
{
    // Read the foreground window first: it is the app the user dragged from.
    const ForegroundInfo source = queryForegroundWindow();
    const int heldMs = m_hoverClock.isValid() ? int(m_hoverClock.elapsed()) : 0;
    m_dwellTimer.stop();

    if (m_dwellMs > 0 && m_state != State::Armed) {
        event->ignore(); // released too early: treat as an accidental touch
        setState(m_dragActive ? State::Ready : State::Idle);
        emit dropRejected(m_edge, heldMs);
        return;
    }

    const ExtractedContent content = extractContent(*event->mimeData());
    event->setDropAction(Qt::CopyAction);
    event->accept();
    setState(m_dragActive ? State::Ready : State::Idle);
    emit contentDropped(m_edge, content, source);
}

void EdgeStrip::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), Qt::transparent);
    if (m_state == State::Idle)
        return; // fully transparent: nothing on screen while idle

    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool left = m_edge == ScreenEdge::Left;
    const QColor accent = left ? kPocketColor : kPortalColor;

    if (m_state == State::Ready) {
        QColor line = accent;
        line.setAlpha(170);
        painter.fillRect(rect(), line);
        return;
    }

    // Glow from the screen edge inward. Alpha never reaches 0 so the whole strip
    // stays hit-testable as a drop target.
    QLinearGradient glow(left ? rect().topLeft() : rect().topRight(), left ? rect().topRight() : rect().topLeft());
    QColor strong = accent;
    strong.setAlpha(m_state == State::Armed ? 240 : 210);
    QColor faint = accent;
    faint.setAlpha(m_state == State::Armed ? 190 : 12);
    glow.setColorAt(0.0, strong);
    glow.setColorAt(1.0, faint);
    painter.fillRect(rect(), glow);

    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setBold(true);
    font.setPointSizeF(10.5);
    painter.setFont(font);

    if (m_state == State::Armed) {
        const QString label = m_targetLabel.isEmpty() ? tr("放開即傳送")
                                                      : tr("放開即傳送到\n%1").arg(m_targetLabel);
        painter.drawText(rect().adjusted(12, 0, -12, 0), Qt::AlignCenter | Qt::TextWordWrap, label);
        return;
    }

    if (!left && m_dwellMs > 0) {
        // Charging bar: fills while the user holds the item at the edge.
        const qreal progress = dwellProgress();
        const QRectF bar(left ? 4 : width() - 10, height() * (1.0 - progress), 6, height() * progress);
        painter.fillRect(bar, QColor(255, 255, 255, 220));
    }

    const QString label = left ? tr("放開 → 收進口袋") : tr("停留開啟傳送門");
    painter.save();
    painter.translate(rect().center());
    painter.rotate(left ? 90 : -90);
    painter.drawText(QRect(-height() / 2, -width() / 2, height(), width()), Qt::AlignCenter, label);
    painter.restore();
}

void EdgeStrip::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyMouseTransparency(m_state == State::Idle);
    // QShowEvent arrives before Qt maps the native window; correct the pixels afterwards.
    QTimer::singleShot(0, this, [this] {
        applyMouseTransparency(m_state == State::Idle);
        applyNativeGeometry();
    });
}

void EdgeStrip::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    applyMouseTransparency(state == State::Idle);
    applyNativeGeometry();
    if (state == State::Hover && m_dwellMs > 0)
        m_animation.start();
    else
        m_animation.stop();
    if (!isVisible())
        show();
    repaint(); // paint synchronously so the new alpha is hit-testable right away
}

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

void EdgeStrip::applyNativeGeometry()
{
    const int width = nativeWidthFor(m_state);
    const int x = m_edge == ScreenEdge::Left ? m_anchor.x() : m_anchor.x() + m_anchor.width() - width;
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, x, m_anchor.y(), width, m_anchor.height(),
                 SWP_NOACTIVATE);
}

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

qreal EdgeStrip::dwellProgress() const
{
    if (m_dwellMs <= 0 || !m_hoverClock.isValid())
        return 1.0;
    return qBound<qreal>(0.0, qreal(m_hoverClock.elapsed()) / m_dwellMs, 1.0);
}
