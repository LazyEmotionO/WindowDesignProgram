// ============================================================================
// globalhotkey.cpp：全域快捷鍵的實作
// ----------------------------------------------------------------------------
// 流程：
//   1. 建構時註冊一個視窗類別，並建立「訊息專用視窗」（HWND_MESSAGE：不會顯示，
//      只用來接收訊息），把 this 指標存在視窗的 GWLP_USERDATA 裡
//   2. setShortcut() 把 Qt 的按鍵組合轉成 Windows 的修飾鍵與虛擬鍵碼，呼叫 RegisterHotKey
//   3. 使用者按下快捷鍵 → 系統送 WM_HOTKEY 給隱藏視窗 → hotkeyWindowProc
//      取回 this 指標 → 發出 activated() 訊號
// ============================================================================
#include "globalhotkey.h"

#include <QMetaObject>

#include <windows.h>

// MOD_NOREPEAT：按住不放時不要重複觸發（較舊的 Windows SDK 標頭檔沒有定義，這裡補上）
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

// 匿名命名空間：只在本檔使用的常數與函式
namespace {

const wchar_t kWindowClass[] = L"EdgeFlowHotkeyWindow";  // 隱藏視窗的視窗類別名稱
constexpr int kHotkeyId = 1;  // 快捷鍵編號（每個隱藏視窗只註冊一組，所以固定為 1）

// 隱藏視窗的訊息處理函式（Windows 會呼叫它）。
// 收到 WM_HOTKEY 時取回 GlobalHotkey 物件，用「佇列連線」發出 activated()：
// 訊號會排進 Qt 的事件迴圈，在一般的程式流程中處理，而不是在 Windows 的回呼裡直接執行。
// 其他訊息交給系統預設的 DefWindowProcW 處理。
LRESULT CALLBACK hotkeyWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_HOTKEY && wParam == kHotkeyId) {
        if (auto *self = reinterpret_cast<GlobalHotkey *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
            QMetaObject::invokeMethod(self, &GlobalHotkey::activated, Qt::QueuedConnection);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

// 把 Qt 的按鍵轉成 Windows 的虛擬鍵碼（Virtual-Key Code）：
// 字母 A～Z 與數字 0～9 的鍵碼就是它們的 ASCII 碼；F1～F24 是連續的 VK_F1、VK_F2……
bool toVirtualKey(Qt::Key key, UINT *vk)
{
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        *vk = UINT('A' + (key - Qt::Key_A));
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        *vk = UINT('0' + (key - Qt::Key_0));
        return true;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        *vk = UINT(VK_F1 + (key - Qt::Key_F1));
        return true;
    }
    return false;
}

} // namespace

// 建構子：建立接收快捷鍵訊息的隱藏視窗
GlobalHotkey::GlobalHotkey(QObject *parent)
    : QObject(parent)
{
    // 視窗類別只需要向系統註冊一次：static 區域變數只會初始化一次
    static const ATOM windowClass = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = hotkeyWindowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kWindowClass;
        return RegisterClassExW(&wc);
    }();
    Q_UNUSED(windowClass)
    // 父視窗設為 HWND_MESSAGE → 這是「訊息專用視窗」，不會顯示也不會出現在工作列
    HWND hwnd = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    // 把 this 存進視窗的使用者資料，訊息處理函式才能找回這個物件
    if (hwnd)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    m_hwnd = reinterpret_cast<quintptr>(hwnd);
}

// 解構子：取消註冊並銷毀隱藏視窗
GlobalHotkey::~GlobalHotkey()
{
    unregister();
    if (m_hwnd)
        DestroyWindow(reinterpret_cast<HWND>(m_hwnd));
}

// 設定並註冊快捷鍵（說明見 globalhotkey.h）
bool GlobalHotkey::setShortcut(const QKeySequence &sequence)
{
    unregister();
    m_sequence = sequence;
    m_error.clear();
    if (!m_hwnd) {
        m_error = QStringLiteral("無法建立快捷鍵視窗");
        return false;
    }
    // 只支援一組按鍵組合（不支援 Ctrl+K, Ctrl+C 這種連續按鍵）
    if (sequence.count() != 1) {
        m_error = QStringLiteral("只支援單一組快捷鍵");
        return false;
    }

    // 把 Qt 的修飾鍵轉成 Windows 的修飾鍵旗標
    const QKeyCombination combination = sequence[0];
    const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
    UINT nativeModifiers = MOD_NOREPEAT;
    if (modifiers & Qt::ControlModifier)
        nativeModifiers |= MOD_CONTROL;
    if (modifiers & Qt::AltModifier)
        nativeModifiers |= MOD_ALT;
    if (modifiers & Qt::ShiftModifier)
        nativeModifiers |= MOD_SHIFT;
    if (modifiers & Qt::MetaModifier)
        nativeModifiers |= MOD_WIN;

    // 主要按鍵轉成虛擬鍵碼
    UINT vk = 0;
    if (!toVirtualKey(combination.key(), &vk)) {
        m_error = QStringLiteral("不支援這個按鍵（請用字母、數字或 F1–F24）");
        return false;
    }
    // 向系統註冊。失敗最常見的原因是這組按鍵已經被其他程式註冊了
    if (!RegisterHotKey(reinterpret_cast<HWND>(m_hwnd), kHotkeyId, nativeModifiers, vk)) {
        m_error = GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED
                      ? QStringLiteral("%1 已被其他程式使用").arg(sequence.toString(QKeySequence::NativeText))
                      : QStringLiteral("註冊快捷鍵失敗（錯誤 %1）").arg(GetLastError());
        return false;
    }
    m_registered = true;
    return true;
}

// 取消註冊（之後按下這組按鍵就不會再觸發）
void GlobalHotkey::unregister()
{
    if (m_registered) {
        UnregisterHotKey(reinterpret_cast<HWND>(m_hwnd), kHotkeyId);
        m_registered = false;
    }
}
