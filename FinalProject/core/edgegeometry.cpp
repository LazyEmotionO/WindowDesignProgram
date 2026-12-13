#include "edgegeometry.h"

#include <algorithm>
#include <utility>

namespace {

using Interval = std::pair<int, int>; // [begin, end)

QList<Interval> subtract(const Interval &base, QList<Interval> cuts)
{
    std::sort(cuts.begin(), cuts.end());
    QList<Interval> remaining;
    int cursor = base.first;
    for (const Interval &cut : cuts) {
        const int begin = std::max(cut.first, base.first);
        const int end = std::min(cut.second, base.second);
        if (end <= begin)
            continue;
        if (begin > cursor)
            remaining.append({cursor, begin});
        cursor = std::max(cursor, end);
    }
    if (cursor < base.second)
        remaining.append({cursor, base.second});
    return remaining;
}

} // namespace

QList<QRect> outerEdgeSegments(const QList<QRect> &screens, ScreenEdge edge, int thickness, int minLength)
{
    QList<QRect> result;
    for (qsizetype i = 0; i < screens.size(); ++i) {
        const QRect &screen = screens.at(i);
        const int borderX = edge == ScreenEdge::Left ? screen.x() : screen.x() + screen.width();

        QList<Interval> touching;
        for (qsizetype j = 0; j < screens.size(); ++j) {
            if (j == i)
                continue;
            const QRect &other = screens.at(j);
            const int otherBorderX = edge == ScreenEdge::Left ? other.x() + other.width() : other.x();
            if (otherBorderX == borderX)
                touching.append({other.y(), other.y() + other.height()});
        }

        const QList<Interval> free = subtract({screen.y(), screen.y() + screen.height()}, touching);
        for (const Interval &segment : free) {
            const int length = segment.second - segment.first;
            if (length < minLength)
                continue;
            const int x = edge == ScreenEdge::Left ? screen.x() : screen.x() + screen.width() - thickness;
            result.append(QRect(x, segment.first, thickness, length));
        }
    }
    return result;
}
