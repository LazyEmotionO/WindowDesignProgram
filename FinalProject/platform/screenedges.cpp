// ============================================================================
// screenedges.cpp：感應條位置計算的實作
// ----------------------------------------------------------------------------
// 步驟：
//   1. nativeScreens()：對 Qt 的每個 QScreen，取得 Windows 的螢幕代碼（HMONITOR），
//      再用 GetMonitorInfoW 讀出實體像素範圍
//   2. outerEdgeSegments()（edgegeometry）：算出外側邊緣線段
//   3. 依所在螢幕的縮放比例，換算感應條的實體寬度與 Qt 邏輯座標
// ============================================================================
#include "screenedges.h"

#include <QGuiApplication>
#include <QScreen>
#include <QtGui/qscreen_platform.h>

#include <cmath>
#include <windows.h>

// 匿名命名空間：只在本檔使用的型別與輔助函式
namespace {

// 一個螢幕：Qt 的螢幕物件 + Windows 裝置名稱 + 實體像素範圍
struct NativeScreen
{
    QScreen *screen = nullptr;
    QString deviceName;
    QRect rect;
};

// 列出所有螢幕的實體像素範圍
QList<NativeScreen> nativeScreens()
{
    QList<NativeScreen> result;
    const auto screens = QGuiApplication::screens();
    for (QScreen *screen : screens) {
        // 透過 Qt 的原生介面取得這個螢幕在 Windows 中的代碼（HMONITOR）
        auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        if (!native)
            continue;
        // GetMonitorInfoW 讀出螢幕的實體像素範圍（rcMonitor）與裝置名稱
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

// 所有螢幕的實體像素矩形
QList<QRect> nativeMonitorRects()
{
    QList<QRect> rects;
    const auto screens = nativeScreens();
    for (const NativeScreen &screen : screens)
        rects.append(screen.rect);
    return rects;
}

// 計算感應條位置（說明見 screenedges.h）
QList<EdgePlacement> computeEdgePlacements(int thicknessLogical, int minLengthLogical)
{
    const QList<NativeScreen> screens = nativeScreens();
    QList<QRect> rects;
    for (const NativeScreen &screen : screens)
        rects.append(screen.rect);

    QList<EdgePlacement> placements;
    for (ScreenEdge edge : {ScreenEdge::Left, ScreenEdge::Right}) {
        // 先以 1 像素寬計算外側邊緣，之後再依各螢幕的縮放比例決定實際寬度
        const QList<QRect> segments = outerEdgeSegments(rects, edge, 1);
        for (const QRect &segment : segments) {
            // 找出這段邊緣屬於哪個螢幕
            const NativeScreen *owner = nullptr;
            for (const NativeScreen &screen : screens) {
                if (screen.rect.contains(segment.topLeft())) {
                    owner = &screen;
                    break;
                }
            }
            if (!owner)
                continue;
            // 換算成邏輯長度後太短的就跳過
            const qreal dpr = owner->screen->devicePixelRatio();
            if (segment.height() / dpr < minLengthLogical)
                continue;

            // 實體寬度 = 邏輯寬度 × 縮放比例（無條件進位，至少 1 像素）；右邊緣往內放
            const int thickness = int(std::ceil(thicknessLogical * dpr));
            EdgePlacement placement;
            placement.edge = edge;
            placement.screen = owner->screen;
            placement.deviceName = owner->deviceName;
            placement.devicePixelRatio = dpr;
            placement.nativeRect = edge == ScreenEdge::Left
                                       ? QRect(segment.x(), segment.y(), thickness, segment.height())
                                       : QRect(segment.x() + 1 - thickness, segment.y(), thickness, segment.height());
            // 換算 Qt 邏輯座標：Qt 保留每個螢幕左上角的位置，螢幕內的距離與大小則除以縮放比例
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

// 用 GetWindowRect 取得視窗的實體像素矩形
QRect nativeWindowRect(quintptr hwnd)
{
    RECT r;
    if (!GetWindowRect(reinterpret_cast<HWND>(hwnd), &r))
        return {};
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}
