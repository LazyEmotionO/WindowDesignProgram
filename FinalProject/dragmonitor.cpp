#include "dragmonitor.h"

#include <windows.h>

DragMonitor::DragMonitor(QObject *parent)
    : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &DragMonitor::poll);
    m_releaseDelay.setSingleShot(true);
    m_releaseDelay.setInterval(kReleaseDelayMs);
    connect(&m_releaseDelay, &QTimer::timeout, this, [this] {
        // Let the drop finish before the strips go back to being click-through.
        m_dragging = false;
        emit draggingChanged(false);
    });
}

void DragMonitor::start(int intervalMs)
{
    m_timer.start(intervalMs);
}

void DragMonitor::setRestZones(const QList<QPair<ScreenEdge, QRect>> &zones)
{
    m_zones = zones;
    m_restZone = -1;
}

void DragMonitor::poll()
{
    const int button = GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
    const bool down = (GetAsyncKeyState(button) & 0x8000) != 0;
    POINT cursor;
    if (!GetCursorPos(&cursor))
        return;
    const QPoint pos(cursor.x, cursor.y);

    if (down) {
        if (!m_pressed) {
            m_pressed = true;
            m_pressPos = pos;
        } else if (!m_dragging && (pos - m_pressPos).manhattanLength() >= kDragThreshold) {
            m_releaseDelay.stop();
            m_dragging = true;
            emit draggingChanged(true);
        }
    } else if (m_pressed) {
        m_pressed = false;
        if (m_dragging)
            m_releaseDelay.start();
    }

    int zone = -1;
    if (!down) {
        for (qsizetype i = 0; i < m_zones.size(); ++i) {
            if (m_zones.at(i).second.contains(pos)) {
                zone = int(i);
                break;
            }
        }
    }
    if (zone != m_restZone) {
        m_restZone = zone;
        m_restFired = false;
        m_restClock.restart();
    } else if (zone >= 0 && !m_restFired && m_restClock.elapsed() >= kRestMs) {
        m_restFired = true;
        emit restingAtEdge(m_zones.at(zone).first);
    }
}
