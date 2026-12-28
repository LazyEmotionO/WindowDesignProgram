// ============================================================================
// edgegeometry.cpp：外側邊緣計算的實作
// ----------------------------------------------------------------------------
// 做法：對每個螢幕的那條邊，先找出「被其他螢幕貼住」的垂直區間，
// 再從整條邊扣掉這些區間（subtract），剩下的就是外側邊緣。
// ============================================================================
#include "edgegeometry.h"

#include <algorithm>
#include <utility>

// 匿名命名空間：只在本檔使用的型別與輔助函式
namespace {

using Interval = std::pair<int, int>;  // 一段區間 [begin, end)：包含 begin、不包含 end

// 從 base 區間扣掉所有 cuts 區間，回傳剩下的部分。
// 例：base = [0, 1080)，cuts = { [0, 500) } → 剩下 [500, 1080)。
// 做法：先把 cuts 依起點排序，再用 cursor 從左往右掃過去。
QList<Interval> subtract(const Interval &base, QList<Interval> cuts)
{
    std::sort(cuts.begin(), cuts.end());
    QList<Interval> remaining;
    int cursor = base.first;
    for (const Interval &cut : cuts) {
        // 只看這段 cut 和 base 重疊的部分
        const int begin = std::max(cut.first, base.first);
        const int end = std::min(cut.second, base.second);
        if (end <= begin)
            continue;
        // cursor 到這段 cut 開頭之間沒有被蓋住 → 保留
        if (begin > cursor)
            remaining.append({cursor, begin});
        cursor = std::max(cursor, end);
    }
    // 最後一段 cut 之後到 base 結尾，也是沒被蓋住的部分
    if (cursor < base.second)
        remaining.append({cursor, base.second});
    return remaining;
}

} // namespace

// 計算外側邊緣（說明見 edgegeometry.h）
QList<QRect> outerEdgeSegments(const QList<QRect> &screens, ScreenEdge edge, int thickness, int minLength)
{
    QList<QRect> result;
    for (qsizetype i = 0; i < screens.size(); ++i) {
        const QRect &screen = screens.at(i);
        // 這個螢幕要檢查的那條邊的 x 座標（左邊緣或右邊緣）
        const int borderX = edge == ScreenEdge::Left ? screen.x() : screen.x() + screen.width();

        // 找出其他螢幕中剛好貼在這條邊上的（例如「左螢幕的右邊緣 = 右螢幕的左邊緣」），
        // 記下它們佔用的垂直範圍
        QList<Interval> touching;
        for (qsizetype j = 0; j < screens.size(); ++j) {
            if (j == i)
                continue;
            const QRect &other = screens.at(j);
            const int otherBorderX = edge == ScreenEdge::Left ? other.x() + other.width() : other.x();
            if (otherBorderX == borderX)
                touching.append({other.y(), other.y() + other.height()});
        }

        // 整條邊扣掉被貼住的部分，剩下的就是滑鼠真的會停住的外側邊緣
        const QList<Interval> free = subtract({screen.y(), screen.y() + screen.height()}, touching);
        for (const Interval &segment : free) {
            const int length = segment.second - segment.first;
            // 太短的碎段（例如兩個螢幕高度不同留下的一小截）不放感應條
            if (length < minLength)
                continue;
            // 感應條放在螢幕內側：左邊緣從 x 開始；右邊緣往內縮 thickness
            const int x = edge == ScreenEdge::Left ? screen.x() : screen.x() + screen.width() - thickness;
            result.append(QRect(x, segment.first, thickness, length));
        }
    }
    return result;
}
