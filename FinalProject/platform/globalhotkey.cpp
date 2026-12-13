#include "globalhotkey.h"

#include <QMetaObject>

#include <windows.h>

#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

namespace {

const wchar_t kWindowClass[] = L"EdgeFlowHotkeyWindow";
constexpr int kHotkeyId = 1;

LRESULT CALLBACK hotkeyWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_HOTKEY && wParam == kHotkeyId) {
        if (auto *self = reinterpret_cast<GlobalHotkey *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
            QMetaObject::invokeMethod(self, &GlobalHotkey::activated, Qt::QueuedConnection);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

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

GlobalHotkey::GlobalHotkey(QObject *parent)
    : QObject(parent)
{
    static const ATOM windowClass = [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = hotkeyWindowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kWindowClass;
        return RegisterClassExW(&wc);
    }();
    Q_UNUSED(windowClass)
    HWND hwnd = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    if (hwnd)
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    m_hwnd = reinterpret_cast<quintptr>(hwnd);
}

GlobalHotkey::~GlobalHotkey()
{
    unregister();
    if (m_hwnd)
        DestroyWindow(reinterpret_cast<HWND>(m_hwnd));
}

bool GlobalHotkey::setShortcut(const QKeySequence &sequence)
{
    unregister();
    m_sequence = sequence;
    m_error.clear();
    if (!m_hwnd) {
        m_error = QStringLiteral("無法建立快捷鍵視窗");
        return false;
    }
    if (sequence.count() != 1) {
        m_error = QStringLiteral("只支援單一組快捷鍵");
        return false;
    }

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

    UINT vk = 0;
    if (!toVirtualKey(combination.key(), &vk)) {
        m_error = QStringLiteral("不支援這個按鍵（請用字母、數字或 F1–F24）");
        return false;
    }
    if (!RegisterHotKey(reinterpret_cast<HWND>(m_hwnd), kHotkeyId, nativeModifiers, vk)) {
        m_error = GetLastError() == ERROR_HOTKEY_ALREADY_REGISTERED
                      ? QStringLiteral("%1 已被其他程式使用").arg(sequence.toString(QKeySequence::NativeText))
                      : QStringLiteral("註冊快捷鍵失敗（錯誤 %1）").arg(GetLastError());
        return false;
    }
    m_registered = true;
    return true;
}

void GlobalHotkey::unregister()
{
    if (m_registered) {
        UnregisterHotKey(reinterpret_cast<HWND>(m_hwnd), kHotkeyId);
        m_registered = false;
    }
}
