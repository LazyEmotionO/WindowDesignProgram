// ============================================================================
// edgestrip.h：螢幕邊緣的感應條
// ----------------------------------------------------------------------------
// 每條外側邊緣放一個 EdgeStrip：無邊框、永遠置頂、不搶焦點的細長小視窗。
// 最重要的設計是「平常不擋滑鼠、拖曳時才接收」：
//   平常設成滑鼠穿透（WS_EX_TRANSPARENT），點擊會直接落到後面的視窗，
//   例如最大化視窗最右邊的捲軸仍然可以正常拖動；
//   DragMonitor 偵測到有人在拖曳時，才關掉穿透，讓它可以接收放下的內容。
// 左邊緣（口袋）放開就收；右邊緣（傳送門）必須停留一段時間才會傳送，避免誤觸。
// 所屬層級：介面層（Qt Widgets + 少量 Win32 視窗樣式設定）
// ============================================================================
#ifndef EDGESTRIP_H
#define EDGESTRIP_H

#include "edgegeometry.h"
#include "foregroundinfo.h"
#include "mimeextract.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

// 感應條的四種狀態：
//   Idle（待命）：完全透明且滑鼠穿透，不擋任何點擊
//   Ready（準備）：桌面上某處正在拖曳，感應條顯示細色條並開始接收放下
//   Hover（懸停）：拖曳中的東西移到感應條上；傳送門開始計算停留時間
//   Armed（就緒）：傳送門停留時間已滿，現在放開就會傳送
// 位置與大小一律用實體像素處理，混合 DPI 的多螢幕也能精準貼齊。
class EdgeStrip : public QWidget
{
    Q_OBJECT

public:
    enum class State { Idle, Ready, Hover, Armed };  // 四種狀態，說明見上方

    // edge：左或右邊緣；nativeAnchor：實體像素位置；logicalAnchor：Qt 邏輯座標位置；
    // devicePixelRatio：所在螢幕的縮放比例
    EdgeStrip(ScreenEdge edge, const QRect &nativeAnchor, const QRect &logicalAnchor, qreal devicePixelRatio,
              QWidget *parent = nullptr);

    ScreenEdge edge() const { return m_edge; }  // 左邊緣或右邊緣
    QRect nativeAnchor() const { return m_anchor; }  // 待命時的實體像素位置
    State state() const { return m_state; }  // 目前狀態

    void setDwellMs(int ms) { m_dwellMs = ms; }  // 停留多久才進入 Armed（0 = 不需要停留，左邊緣使用）
    void setTargetLabel(const QString &label);  // Armed 時顯示的傳送目標名稱
    void setDragActive(bool active);  // 通知感應條：桌面上是否有人正在拖曳

signals:
    void contentDropped(ScreenEdge edge, const ExtractedContent &content, const ForegroundInfo &source);  // 有內容放下來了（content：內容；source：拖曳來源的視窗）
    void dropRejected(ScreenEdge edge, int heldMs);  // 傳送門停留時間不足就放開，視為誤觸（heldMs：實際停留的毫秒數）

protected:
    // 以下覆寫 QWidget 的事件處理函式：拖曳進入、移動、離開、放下、繪圖、顯示
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void setState(State state);  // 切換狀態，並更新穿透設定、大小與畫面
    void applyNativeGeometry();  // 依目前狀態用實體像素擺放視窗
    void applyMouseTransparency(bool transparent);  // 開啟或關閉滑鼠穿透
    int nativeWidthFor(State state) const;  // 各狀態的實體寬度
    qreal dwellProgress() const;  // 停留進度 0.0～1.0（畫充電條用）

    ScreenEdge m_edge;  // 左或右邊緣
    QRect m_anchor;  // 待命時的實體像素位置與大小
    qreal m_dpr;  // 所在螢幕的縮放比例
    State m_state = State::Idle;  // 目前狀態
    int m_dwellMs = 0;  // 需要停留的毫秒數
    bool m_dragActive = false;  // 桌面上是否正在拖曳
    QString m_targetLabel;  // 傳送目標名稱
    QElapsedTimer m_hoverClock;  // 從拖曳進入開始計時，計算停留了多久
    QTimer m_dwellTimer;  // 停留時間到 → 切換成 Armed
    QTimer m_animation;  // Hover 時定時重繪，讓充電條動起來
};

#endif // EDGESTRIP_H
