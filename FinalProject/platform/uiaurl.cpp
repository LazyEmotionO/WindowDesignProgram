#include "uiaurl.h"

#include <QElapsedTimer>
#include <QStringList>

#include <windows.h>
#include <uiautomation.h>

namespace {

template<typename T>
void release(T *&pointer)
{
    if (pointer) {
        pointer->Release();
        pointer = nullptr;
    }
}

} // namespace

UiaReadResult readFirstEditValue(quintptr handle)
{
    UiaReadResult result;
    QElapsedTimer timer;
    timer.start();

    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool mustUninitialize = SUCCEEDED(init);

    IUIAutomation *automation = nullptr;
    IUIAutomationElement *root = nullptr;
    IUIAutomationCondition *condition = nullptr;
    IUIAutomationElement *edit = nullptr;

    HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(IUIAutomation), reinterpret_cast<void **>(&automation));
    if (SUCCEEDED(hr))
        hr = automation->ElementFromHandle(reinterpret_cast<HWND>(handle), &root);
    if (SUCCEEDED(hr) && root) {
        VARIANT controlType;
        VariantInit(&controlType);
        controlType.vt = VT_I4;
        controlType.lVal = UIA_EditControlTypeId;
        hr = automation->CreatePropertyCondition(UIA_ControlTypePropertyId, controlType, &condition);
    }
    if (SUCCEEDED(hr) && condition)
        hr = root->FindFirst(TreeScope_Descendants, condition, &edit);
    if (SUCCEEDED(hr) && edit) {
        VARIANT value;
        VariantInit(&value);
        hr = edit->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &value);
        if (SUCCEEDED(hr) && value.vt == VT_BSTR && value.bstrVal)
            result.value = QString::fromWCharArray(value.bstrVal);
        VariantClear(&value);
    }

    if (FAILED(hr))
        result.error = QStringLiteral("UI Automation 失敗 (0x%1)").arg(quint32(hr), 8, 16, QLatin1Char('0'));
    else if (!edit)
        result.error = QStringLiteral("視窗中找不到輸入框");

    release(edit);
    release(condition);
    release(root);
    release(automation);
    if (mustUninitialize)
        CoUninitialize();

    result.elapsedMs = int(timer.elapsed());
    return result;
}

bool isKnownBrowser(const QString &processName)
{
    static const QStringList browsers{
        QStringLiteral("chrome.exe"), QStringLiteral("msedge.exe"), QStringLiteral("firefox.exe"),
        QStringLiteral("brave.exe"), QStringLiteral("opera.exe"), QStringLiteral("vivaldi.exe"),
    };
    return browsers.contains(processName.toLower());
}

QString normalizeAddressBarText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(QStringLiteral("://")))
        return trimmed;
    if (trimmed.contains(QLatin1Char(' ')) || !trimmed.contains(QLatin1Char('.')))
        return {}; // a search term, not an address
    return QStringLiteral("https://") + trimmed;
}
