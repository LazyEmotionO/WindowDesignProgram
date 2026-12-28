// ============================================================================
// dragmonitor.cpp：全域拖曳偵測的實作
// ----------------------------------------------------------------------------
// poll() 每 30 毫秒執行一次，做兩件事：
//   1. 拖曳偵測：按鍵按下時記住位置；按住並移動超過 8 像素 → 開始拖曳；
//      按鍵放開 → 延遲 400 毫秒後通知拖曳結束
//   2. 停留偵測：沒有按鍵時，游標停在左邊緣區域 600 毫秒 → restingAtEdge()
// ============================================================================
#include "dragmonitor.h"

#include <windows.h>

// 建構子：連接輪詢計時器，並設定「放開後延遲通知」的計時器
DragMonitor::DragMonitor(QObject *parent)
    : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &DragMonitor::poll);
    m_releaseDelay.setSingleShot(true);
    m_releaseDelay.setInterval(kReleaseDelayMs);
    connect(&m_releaseDelay, &QTimer::timeout, this, [this] {
        // 先讓放下動作完成，感應條才回到滑鼠穿透的狀態（太早切回去，放下會落到後面的視窗）
        m_dragging = false;
        emit draggingChanged(false);
    });
}

// 開始定時輪詢
void DragMonitor::start(int intervalMs)
{
    m_timer.start(intervalMs);
}

// 設定停留偵測區域（螢幕設定改變時會重新設定）
void DragMonitor::setRestZones(const QList<QPair<ScreenEdge, QRect>> &zones)
{
    m_zones = zones;
    m_restZone = -1;
}

// 讀取一次滑鼠狀態（每 30 毫秒呼叫一次）
void DragMonitor::poll()
{
    // 「主要按鍵」通常是左鍵；使用者在設定中左右鍵對調時改看右鍵
    const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    // GetAsyncKeyState 回傳值的最高位元（0x8000）表示「此刻按鍵按著」，不論哪個程式在前景
    const bool down = (GetAsyncKeyState(button) & 0x8000) != 0;
    POINT cursor;
    // 目前游標位置（實體像素）
    if (!GetCursorPos(&cursor))
        return;
    const QPoint pos(cursor.x, cursor.y);

    // --- 1. 拖曳偵測 ---
    if (down) {
        if (!m_pressed) {  // 剛按下：記住按下的位置
            m_pressed = true;
            m_pressPos = pos;
        } else if (!m_dragging && (pos - m_pressPos).manhattanLength() >= kDragThreshold) {  // 按住並移動超過門檻（|dx| + |dy| ≥ 8）：開始拖曳
            m_releaseDelay.stop();
            m_dragging = true;
            emit draggingChanged(true);
        }
    } else if (m_pressed) {  // 剛放開：如果正在拖曳，延遲一下再通知結束
        m_pressed = false;
        if (m_dragging)
            m_releaseDelay.start();
    }

    // --- 2. 停留偵測：沒有按鍵時，找出游標所在的區域 ---
    int zone = -1;
    if (!down) {
        for (qsizetype i = 0; i < m_zones.size(); ++i) {
            if (m_zones.at(i).second.contains(pos)) {
                zone = int(i);
                break;
            }
        }
    }
    // 換了區域就重新計時；在同一區域停滿 600 毫秒就通知一次
    if (zone != m_restZone) {
        m_restZone = zone;
        m_restFired = false;
        m_restClock.restart();
    } else if (zone >= 0 && !m_restFired && m_restClock.elapsed() >= kRestMs) {
        m_restFired = true;
        emit restingAtEdge(m_zones.at(zone).first);
    }
}
