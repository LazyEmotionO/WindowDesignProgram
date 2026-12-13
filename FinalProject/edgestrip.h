#ifndef EDGESTRIP_H
#define EDGESTRIP_H

#include "edgegeometry.h"
#include "foregroundinfo.h"
#include "mimeextract.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

// A thin always-on-top strip along an outer screen edge.
//
// Idle:   fully transparent and transparent to the mouse, so it never blocks
//         clicks (e.g. on a maximised window's scroll bar).
// Ready:  a drag is in progress somewhere; the strip accepts drops.
// Hover:  the drag is over the strip; a portal strip starts its dwell timer.
// Armed:  the portal's dwell time has passed; releasing now sends the item.
//
// Geometry is handled in native pixels so mixed-DPI monitor layouts work.
class EdgeStrip : public QWidget
{
    Q_OBJECT

public:
    enum class State { Idle, Ready, Hover, Armed };

    EdgeStrip(ScreenEdge edge, const QRect &nativeAnchor, const QRect &logicalAnchor, qreal devicePixelRatio,
              QWidget *parent = nullptr);

    ScreenEdge edge() const { return m_edge; }
    QRect nativeAnchor() const { return m_anchor; }
    State state() const { return m_state; }

    void setDwellMs(int ms) { m_dwellMs = ms; }
    void setTargetLabel(const QString &label);
    void setDragActive(bool active); // a drag is in progress somewhere on the desktop

signals:
    void contentDropped(ScreenEdge edge, const ExtractedContent &content, const ForegroundInfo &source);
    void dropRejected(ScreenEdge edge, int heldMs);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void setState(State state);
    void applyNativeGeometry();
    void applyMouseTransparency(bool transparent);
    int nativeWidthFor(State state) const;
    qreal dwellProgress() const;

    ScreenEdge m_edge;
    QRect m_anchor;
    qreal m_dpr;
    State m_state = State::Idle;
    int m_dwellMs = 0;
    bool m_dragActive = false;
    QString m_targetLabel;
    QElapsedTimer m_hoverClock;
    QTimer m_dwellTimer;
    QTimer m_animation;
};

#endif // EDGESTRIP_H
