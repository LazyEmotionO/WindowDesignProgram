// ============================================================================
// edgegeometry.h：計算多螢幕環境下「真正的外側邊緣」
// ----------------------------------------------------------------------------
// 多個螢幕在 Windows 裡會拼成一個「虛擬桌面」。例如左右並排的兩個螢幕，
// 左螢幕的右邊緣和右螢幕的左邊緣是接在一起的，滑鼠會直接穿過去，
// 那裡就不能當作「甩過去會被卡住」的邊緣。
// 本檔提供 outerEdgeSegments()：找出每個螢幕左/右邊緣中，沒有和其他螢幕
// 相接的部分，EdgeFlow 只在這些地方放感應條（EdgeStrip）。
// 所屬層級：核心層（純幾何計算，可單元測試）
// ============================================================================
#ifndef EDGEGEOMETRY_H
#define EDGEGEOMETRY_H

#include <QList>
#include <QRect>

// 螢幕的哪一側：Left = 左邊緣（磁吸口袋），Right = 右邊緣（傳送門）
enum class ScreenEdge { Left, Right };

// 回傳每個螢幕左邊緣（或右邊緣）中屬於虛擬桌面「外側」的線段，
// 也就是沒有其他螢幕貼著、滑鼠移到那裡會停住的地方。
//   screens：所有螢幕的矩形，必須使用同一套座標（混合 DPI 時請用實體像素）
//   edge：要計算左邊緣還是右邊緣
//   thickness：回傳線段的寬度（感應條的厚度），線段位於螢幕內側
//   minLength：比這個長度短的碎段不回傳
QList<QRect> outerEdgeSegments(const QList<QRect> &screens, ScreenEdge edge,
                               int thickness, int minLength = 1);

#endif // EDGEGEOMETRY_H
