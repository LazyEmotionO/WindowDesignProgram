// ============================================================================
// dragmonitor.h：偵測「任何程式」正在拖曳
// ----------------------------------------------------------------------------
// 感應條平常是滑鼠穿透的，所以 EdgeFlow 必須自己知道「現在有人在拖曳」，
// 才能及時把感應條切換成可接收的狀態。
// 做法是每 30 毫秒輪詢一次滑鼠按鍵與游標位置（GetAsyncKeyState、GetCursorPos）。
// 不用全域滑鼠 hook 的原因：hook 會讓整台電腦的每個滑鼠事件都先經過 EdgeFlow，
// 程式一忙碌就會拖慢所有程式的滑鼠反應；輪詢只佔約 0.3% 的單核 CPU。
// 所屬層級：介面層（使用 Win32 API 讀取滑鼠狀態）
// ============================================================================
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

// 監看全域滑鼠狀態：
//   draggingChanged(true)：按住主要按鍵並移動超過門檻時發出；放開後稍等一下發出 false
//   restingAtEdge()：沒有按鍵、游標停在邊緣區域一段時間時發出
// 所有座標都是實體像素。
class DragMonitor : public QObject
{
    Q_OBJECT

public:
    static constexpr int kDragThreshold = 8;  // 移動超過 8 像素才算開始拖曳（避免一般點擊被誤判）
    static constexpr int kRestMs = 600;  // 游標停在左邊緣 600 毫秒 → 叫出口袋視窗
    static constexpr int kReleaseDelayMs = 400;  // 放開後延遲 400 毫秒才通知拖曳結束，讓放下動作先完成

    explicit DragMonitor(QObject *parent = nullptr);

    void start(int intervalMs = 30);  // 開始輪詢（預設每 30 毫秒一次）
    void setRestZones(const QList<QPair<ScreenEdge, QRect>> &zones);  // 設定「停留」偵測區域（左邊緣感應條的位置）
    bool isDragging() const { return m_dragging; }  // 目前是否正在拖曳

signals:
    void draggingChanged(bool dragging);  // 拖曳開始或結束
    void restingAtEdge(ScreenEdge edge);  // 游標在某個邊緣停留夠久

private:
    void poll();  // 讀取一次滑鼠狀態並更新判斷

    QTimer m_timer;  // 輪詢計時器
    QTimer m_releaseDelay;  // 放開後的延遲計時器
    bool m_pressed = false;  // 上一次輪詢時按鍵是否按著
    bool m_dragging = false;  // 是否判定為拖曳中
    QPoint m_pressPos;  // 按下時的游標位置
    QList<QPair<ScreenEdge, QRect>> m_zones;  // 停留偵測區域
    int m_restZone = -1;  // 游標目前所在的區域編號（-1 = 不在任何區域）
    bool m_restFired = false;  // 這次停留是否已經通知過（避免重複觸發）
    QElapsedTimer m_restClock;  // 游標進入區域後開始計時
};

#endif // DRAGMONITOR_H
