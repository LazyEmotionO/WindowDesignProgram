// ============================================================================
// globalhotkey.h：全域快捷鍵（Ctrl+Alt+S、Ctrl+Alt+X）
// ----------------------------------------------------------------------------
// 一般的 Qt 快捷鍵只在自己的視窗有焦點時才有作用；全域快捷鍵則是
// 不論使用者正在用哪個程式，按下時都會觸發。
// 做法：用 Windows 的 RegisterHotKey 向系統註冊按鍵組合，並建立一個
// 看不見的「訊息專用視窗」接收系統送來的 WM_HOTKEY 訊息。
// 所屬層級：平台層（呼叫 Windows API）
// ============================================================================
#ifndef GLOBALHOTKEY_H
#define GLOBALHOTKEY_H

#include <QKeySequence>
#include <QObject>

// 全域快捷鍵：任何程式在前景時按下都會觸發 activated() 訊號。
// 因為是由系統直接送訊息給隱藏視窗，在選單、對話框或拖放進行中也能正常運作。
class GlobalHotkey : public QObject
{
    Q_OBJECT

public:
    explicit GlobalHotkey(QObject *parent = nullptr);  // 建立接收訊息用的隱藏視窗
    ~GlobalHotkey() override;  // 取消註冊並銷毀隱藏視窗

    // 設定快捷鍵：支援 Ctrl / Alt / Shift / Win 加上字母、數字或 F1～F24。
    // 按鍵不支援、或已被其他程式佔用時回傳 false，原因可由 errorString() 取得。
    bool setShortcut(const QKeySequence &sequence);
    QKeySequence shortcut() const { return m_sequence; }  // 目前設定的按鍵組合
    bool isRegistered() const { return m_registered; }  // 是否註冊成功
    QString errorString() const { return m_error; }  // 註冊失敗的原因

signals:
    void activated();  // 快捷鍵被按下

private:
    void unregister();  // 取消註冊

    quintptr m_hwnd = 0;  // 隱藏視窗的代碼（HWND）
    bool m_registered = false;  // 是否已向系統註冊
    QKeySequence m_sequence;  // 按鍵組合
    QString m_error;  // 錯誤訊息
};

#endif // GLOBALHOTKEY_H
