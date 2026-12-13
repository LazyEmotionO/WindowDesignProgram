#ifndef DRAGMONITOR_H
#define DRAGMONITOR_H

#include "edgegeometry.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPoint>
#include <QRect>
#include <QTimer>

// Watches the global mouse state (any application) by polling, which costs far
// less than a system-wide hook:
//  - draggingChanged(true) once the primary button is held and the cursor has
//    moved past a small threshold; false shortly after it is released.
//  - restingAtEdge() when the cursor sits on an edge zone with no button held.
// All coordinates are native (physical) pixels.
class DragMonitor : public QObject
{
    Q_OBJECT

public:
    static constexpr int kDragThreshold = 8;
    static constexpr int kRestMs = 600;
    static constexpr int kReleaseDelayMs = 400;

    explicit DragMonitor(QObject *parent = nullptr);

    void start(int intervalMs = 30);
    void setRestZones(const QList<QPair<ScreenEdge, QRect>> &zones);
    bool isDragging() const { return m_dragging; }

signals:
    void draggingChanged(bool dragging);
    void restingAtEdge(ScreenEdge edge);

private:
    void poll();

    QTimer m_timer;
    QTimer m_releaseDelay;
    bool m_pressed = false;
    bool m_dragging = false;
    QPoint m_pressPos;
    QList<QPair<ScreenEdge, QRect>> m_zones;
    int m_restZone = -1;
    bool m_restFired = false;
    QElapsedTimer m_restClock;
};

#endif // DRAGMONITOR_H
