// ============================================================================
// uiaurl.cpp：UI Automation 讀取網址列的實作
// ----------------------------------------------------------------------------
// UI Automation 是 COM 介面，使用流程：
//   1. CoInitializeEx：初始化 COM（每個執行緒都要）
//   2. CoCreateInstance(CUIAutomation)：建立 UI Automation 物件
//   3. ElementFromHandle：由視窗代碼取得視窗的 UI 元素
//   4. CreatePropertyCondition + FindFirst：找第一個 Edit 類型的子元素
//   5. GetCurrentPropertyValue(Value)：讀取它的文字
//   6. Release 所有 COM 物件，CoUninitialize
// COM 物件使用「參考計數」管理記憶體，用完一定要呼叫 Release()。
// ============================================================================
#include "uiaurl.h"

#include <QElapsedTimer>
#include <QStringList>

#include <windows.h>
#include <uiautomation.h>

// 匿名命名空間：只在本檔使用的輔助函式
namespace {

// 釋放 COM 物件（呼叫 Release() 並把指標設成 nullptr，避免重複釋放）
template<typename T>
void release(T *&pointer)
{
    if (pointer) {
        pointer->Release();
        pointer = nullptr;
    }
}

} // namespace

// 讀取視窗裡第一個 Edit 控制項的值（說明見 uiaurl.h）
UiaReadResult readFirstEditValue(quintptr handle)
{
    UiaReadResult result;
    QElapsedTimer timer;
    timer.start();

    // 初始化 COM。只有成功初始化時，結束前才需要 CoUninitialize()
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool mustUninitialize = SUCCEEDED(init);

    IUIAutomation *automation = nullptr;
    IUIAutomationElement *root = nullptr;
    IUIAutomationCondition *condition = nullptr;
    IUIAutomationElement *edit = nullptr;

    // 建立 UI Automation 物件，取得目標視窗的根元素
    HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(IUIAutomation), reinterpret_cast<void **>(&automation));
    if (SUCCEEDED(hr))
        hr = automation->ElementFromHandle(reinterpret_cast<HWND>(handle), &root);
    if (SUCCEEDED(hr) && root) {
        // 建立搜尋條件：「控制項類型 = Edit（輸入框）」
        VARIANT controlType;
        VariantInit(&controlType);
        controlType.vt = VT_I4;
        controlType.lVal = UIA_EditControlTypeId;
        hr = automation->CreatePropertyCondition(UIA_ControlTypePropertyId, controlType, &condition);
    }
    if (SUCCEEDED(hr) && condition)
        // 在整個視窗的子元素中找第一個符合條件的（瀏覽器中就是網址列）
        hr = root->FindFirst(TreeScope_Descendants, condition, &edit);
    if (SUCCEEDED(hr) && edit) {
        // 讀取 Edit 的「值」（Value 屬性），也就是網址列上的文字
        VARIANT value;
        VariantInit(&value);
        hr = edit->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &value);
        if (SUCCEEDED(hr) && value.vt == VT_BSTR && value.bstrVal)
            result.value = QString::fromWCharArray(value.bstrVal);
        VariantClear(&value);
    }

    // 整理錯誤訊息（hr 是 Windows 的 HRESULT 錯誤碼，以 16 進位顯示）
    if (FAILED(hr))
        result.error = QStringLiteral("UI Automation 失敗 (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0'));
    else if (!edit)
        result.error = QStringLiteral("視窗中找不到輸入框");

    // 依建立的相反順序釋放所有 COM 物件
    release(edit);
    release(condition);
    release(root);
    release(automation);
    if (mustUninitialize)
        CoUninitialize();

    result.elapsedMs = int(timer.elapsed());
    return result;
}

// 已知的瀏覽器執行檔名稱（不分大小寫）
bool isKnownBrowser(const QString &processName)
{
    static const QStringList browsers{
        QStringLiteral("chrome.exe"), QStringLiteral("msedge.exe"), QStringLiteral("firefox.exe"),
        QStringLiteral("brave.exe"), QStringLiteral("opera.exe"), QStringLiteral("vivaldi.exe"),
    };
    return browsers.contains(processName.toLower());
}

// 把網址列文字整理成完整網址（說明見 uiaurl.h）
QString normalizeAddressBarText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(QStringLiteral("://")))
        return trimmed;
    if (trimmed.contains(QLatin1Char(' ')) || !trimmed.contains(QLatin1Char('.')))
        return {};  // 有空格或沒有 "." → 是搜尋關鍵字，不是網址
    return QStringLiteral("https://") + trimmed;
}
