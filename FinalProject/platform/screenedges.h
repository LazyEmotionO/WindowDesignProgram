// ============================================================================
// screenedges.h：決定感應條要放在螢幕的哪些位置
// ----------------------------------------------------------------------------
// Windows 的座標分兩種：
//   實體像素（native）：螢幕真正的像素，SetWindowPos、GetCursorPos 使用這種
//   邏輯座標（logical）：Qt 使用的「與縮放無關」座標，會除以縮放比例
// 兩個螢幕縮放比例不同時（例如 125% + 100%），邏輯座標拼起來會對不齊，
// 所以本檔先用實體像素算出外側邊緣，再換算成 Qt 的邏輯座標。
// 所屬層級：平台層（呼叫 Windows API）
// ============================================================================
#ifndef SCREENEDGES_H
#define SCREENEDGES_H

#include "edgegeometry.h"

#include <QList>
#include <QRect>
#include <QString>

// 前置宣告：Qt 的螢幕物件
class QScreen;

// 一條感應條的位置資訊
struct EdgePlacement
{
    ScreenEdge edge = ScreenEdge::Left;  // 左邊緣或右邊緣
    QScreen *screen = nullptr;  // 所在的螢幕
    QString deviceName;  // 螢幕的裝置名稱，例如 "\\.\DISPLAY1"
    QRect nativeRect;  // 實體像素座標（給 SetWindowPos 使用）
    QRect logicalRect;  // 同一條感應條在 Qt 邏輯座標中的位置
    qreal devicePixelRatio = 1.0;  // 螢幕縮放比例，例如 125% 時為 1.25
};

// 計算所有感應條的位置：沿著桌面最外側的左、右邊緣放置。
// 以實體像素計算，所以不同縮放比例的螢幕（125% + 100%）也能精準貼齊。
//   thicknessLogical：感應條厚度（邏輯像素）
//   minLengthLogical：比這個短的邊緣不放感應條（邏輯像素）
QList<EdgePlacement> computeEdgePlacements(int thicknessLogical, int minLengthLogical);

// 所有螢幕的實體像素矩形（和上面的 nativeRect 是同一套座標）
QList<QRect> nativeMonitorRects();

// 取得某個視窗的實體像素矩形（自我測試用）
QRect nativeWindowRect(quintptr hwnd);

#endif // SCREENEDGES_H
