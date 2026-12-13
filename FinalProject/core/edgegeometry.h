#ifndef EDGEGEOMETRY_H
#define EDGEGEOMETRY_H

#include <QList>
#include <QRect>

enum class ScreenEdge { Left, Right };

// Returns the parts of each screen's left or right border that are outer edges of
// the virtual desktop, i.e. where no other screen touches it, so the cursor
// actually stops there. Each segment is `thickness` wide and lies inside its screen.
// Segments shorter than `minLength` are dropped. All rects must share one
// coordinate system (use native pixels for mixed-DPI setups).
QList<QRect> outerEdgeSegments(const QList<QRect> &screens, ScreenEdge edge,
                               int thickness, int minLength = 1);

#endif // EDGEGEOMETRY_H
