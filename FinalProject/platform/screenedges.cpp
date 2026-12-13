#include "screenedges.h"

#include <QGuiApplication>
#include <QScreen>
#include <QtGui/qscreen_platform.h>

#include <cmath>
#include <windows.h>

namespace {

struct NativeScreen
{
    QScreen *screen = nullptr;
    QString deviceName;
    QRect rect;
};

QList<NativeScreen> nativeScreens()
{
    QList<NativeScreen> result;
    const auto screens = QGuiApplication::screens();
    for (QScreen *screen : screens) {
        auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        if (!native)
            continue;
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(native->handle(), &info))
            continue;
        const RECT &r = info.rcMonitor;
        result.append({screen, QString::fromWCharArray(info.szDevice),
                       QRect(r.left, r.top, r.right - r.left, r.bottom - r.top)});
    }
    return result;
}

} // namespace

QList<QRect> nativeMonitorRects()
{
    QList<QRect> rects;
    const auto screens = nativeScreens();
    for (const NativeScreen &screen : screens)
        rects.append(screen.rect);
    return rects;
}

QList<EdgePlacement> computeEdgePlacements(int thicknessLogical, int minLengthLogical)
{
    const QList<NativeScreen> screens = nativeScreens();
    QList<QRect> rects;
    for (const NativeScreen &screen : screens)
        rects.append(screen.rect);

    QList<EdgePlacement> placements;
    for (ScreenEdge edge : {ScreenEdge::Left, ScreenEdge::Right}) {
        const QList<QRect> segments = outerEdgeSegments(rects, edge, 1);
        for (const QRect &segment : segments) {
            const NativeScreen *owner = nullptr;
            for (const NativeScreen &screen : screens) {
                if (screen.rect.contains(segment.topLeft())) {
                    owner = &screen;
                    break;
                }
            }
            if (!owner)
                continue;
            const qreal dpr = owner->screen->devicePixelRatio();
            if (segment.height() / dpr < minLengthLogical)
                continue;

            const int thickness = int(std::ceil(thicknessLogical * dpr));
            EdgePlacement placement;
            placement.edge = edge;
            placement.screen = owner->screen;
            placement.deviceName = owner->deviceName;
            placement.devicePixelRatio = dpr;
            placement.nativeRect = edge == ScreenEdge::Left
                                       ? QRect(segment.x(), segment.y(), thickness, segment.height())
                                       : QRect(segment.x() + 1 - thickness, segment.y(), thickness, segment.height());
            // Qt keeps each screen's native top-left and scales sizes by the screen's ratio.
            const QRect qtGeometry = owner->screen->geometry();
            const int top = qtGeometry.y() + int(std::lround((segment.y() - owner->rect.y()) / dpr));
            const int height = int(std::lround(segment.height() / dpr));
            const int x = edge == ScreenEdge::Left ? qtGeometry.x() : qtGeometry.x() + qtGeometry.width() - thicknessLogical;
            placement.logicalRect = QRect(x, top, thicknessLogical, height);
            placements.append(placement);
        }
    }
    return placements;
}

QRect nativeWindowRect(quintptr hwnd)
{
    RECT r;
    if (!GetWindowRect(reinterpret_cast<HWND>(hwnd), &r))
        return {};
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}
