#ifndef SCREENEDGES_H
#define SCREENEDGES_H

#include "edgegeometry.h"

#include <QList>
#include <QRect>
#include <QString>

class QScreen;

struct EdgePlacement
{
    ScreenEdge edge = ScreenEdge::Left;
    QScreen *screen = nullptr;
    QString deviceName;    // e.g. "\\.\DISPLAY1"
    QRect nativeRect;      // physical pixels, as used by SetWindowPos / GetCursorPos
    QRect logicalRect;     // the same strip in Qt's device-independent coordinates
    qreal devicePixelRatio = 1.0;
};

// Strips along the outer left/right edges of the desktop. Computed in native pixels
// so that monitors with different scaling (125% + 100%) are handled correctly.
QList<EdgePlacement> computeEdgePlacements(int thicknessLogical, int minLengthLogical);

// Native monitor rectangles, in the same coordinates as nativeRect above.
QList<QRect> nativeMonitorRects();

QRect nativeWindowRect(quintptr hwnd);

#endif // SCREENEDGES_H
