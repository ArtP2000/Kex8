#pragma once
#include <Windows.h>

#include <Unknwn.h>
#include <initguid.h>
#include <inspectable.h>
#include <winstring.h>
#include <roapi.h>

#include <uiviewsettingsinterop.h>
#include <EventToken.h>
#include <windows.ui.core.h>
#include <windows.ui.viewmanagement.h>
#include <inputpaneinterop.h>
#include <windows.system.h>
#include <windows.system.userprofile.h>
#include <windows.foundation.metadata.h>
#include <windows.system.profile.systemmanufacturers.h>
#include <windows.system.profile.h>
#include <windows.ui.shell.h>
#include <WeakReference.h>
#include <dwmapi.h>

// Не объявлен в заголовках SDK
#define SPI_GETCARETBROWSING 0x104C

// Токен, который выдают объекты, никогда не вызывающие свои события
#define FAKE_EVENT_TOKEN 0xdeadbeef

// Т.к. определения интерфейсов в ABI::, то приходится делать так
using ABI::Windows::UI::ViewManagement::IUISettings;
using ABI::Windows::UI::ViewManagement::IUISettings2;
using ABI::Windows::UI::ViewManagement::IUISettings3;
using ABI::Windows::UI::ViewManagement::IUISettings4;
using ABI::Windows::UI::ViewManagement::IUISettings5;
using ABI::Windows::UI::ViewManagement::IUISettings6;
using ABI::Windows::UI::ViewManagement::IUIViewSettings;
using ABI::Windows::UI::ViewManagement::IAccessibilitySettings;
using ABI::Windows::UI::ViewManagement::HandPreference;
using ABI::Windows::UI::ViewManagement::UserInteractionMode;
using ABI::Windows::Foundation::Size;
using ABI::Windows::UI::ViewManagement::UIElementType;
using ABI::Windows::UI::Color;
using ABI::Windows::UI::ViewManagement::UIColorType;

using ABI::Windows::UI::Core::ICoreWindowStatic;
using ABI::Windows::UI::Core::ICoreWindow;
using ABI::Windows::UI::ViewManagement::IInputPane;
using ABI::Windows::UI::ViewManagement::IInputPane2;
using ABI::Windows::System::ILauncherStatics;
using ABI::Windows::Foundation::IUriRuntimeClass;
using ABI::Windows::Foundation::IUriRuntimeClassFactory;
using ABI::Windows::System::UserProfile::IGlobalizationPreferencesStatics;
using ABI::Windows::System::Profile::SystemManufacturers::ISmbiosInformationStatics;
using ABI::Windows::Foundation::Metadata::IApiInformationStatics;
using ABI::Windows::System::Profile::IAnalyticsInfoStatics;
using ABI::Windows::System::Profile::IAnalyticsVersionInfo;
using ABI::Windows::UI::Shell::ITaskbarManagerStatics;
using ABI::Windows::UI::Shell::ITaskbarManager;

//
// Real Windows version, from KUSER_SHARED_DATA (a read-only page the kernel maps
// at 0x7FFE0000 in every process). Compatibility layers such as SecondSystem spoof
// RtlGetVersion/GetVersionEx, but cannot change this page.
//
inline BOOL IsRealWindows81OrGreater()
{
    const ULONG Major = *(const volatile ULONG*)(ULONG_PTR)(0x7FFE0000 + 0x26C);   // NtMajorVersion
    const ULONG Minor = *(const volatile ULONG*)(ULONG_PTR)(0x7FFE0000 + 0x270);   // NtMinorVersion

    return (Major > 6) || (Major == 6 && Minor >= 3);
}

//
// Общие помощники для реализаций IInspectable
//

inline HRESULT CreateHString(PCWSTR String, HSTRING* Out)
{
    return WindowsCreateString(String, (UINT32)lstrlenW(String), Out);
}

// Копирует список IID в память CoTaskMem, как того требует IInspectable::GetIids
inline HRESULT CopyIids(const IID* Source, ULONG Count, ULONG* IidCount, IID** Iids)
{
    if (!IidCount || !Iids)
        return E_POINTER;

    *IidCount = 0;
    *Iids = (IID*)CoTaskMemAlloc(Count * sizeof(IID));
    if (!*Iids)
        return E_OUTOFMEMORY;

    memcpy(*Iids, Source, Count * sizeof(IID));
    *IidCount = Count;
    return S_OK;
}

template <ULONG N>
inline HRESULT CopyIids(const IID (&Source)[N], ULONG* IidCount, IID** Iids)
{
    return CopyIids(Source, N, IidCount, Iids);
}

inline HRESULT GetBaseTrust(TrustLevel* Level)
{
    if (!Level)
        return E_POINTER;

    *Level = BaseTrust;
    return S_OK;
}

//
// Слабая ссылка на объект, живущий всё время работы процесса (статический синглтон):
// она всегда разрешается в этот объект.
//
class CSingletonWeakReference : public IWeakReference
{
private:
    IInspectable* Target;

public:
    constexpr explicit CSingletonWeakReference(IInspectable* target) : Target(target) {}

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv)
            return E_POINTER;

        *ppv = nullptr;
        if (IsEqualGUID(riid, IID_IUnknown) || IsEqualGUID(riid, __uuidof(IWeakReference))) {
            *ppv = static_cast<IWeakReference*>(this);
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }

    STDMETHODIMP Resolve(REFIID riid, IInspectable** objectReference) override {
        if (!objectReference)
            return E_POINTER;
        return Target->QueryInterface(riid, (void**)objectReference);
    }
};

// Уже завершённая операция IAsyncOperation<bool> (completedop.cpp)
HRESULT CreateCompletedBoolOperation(boolean Result, __FIAsyncOperation_1_boolean** Operation);

//
// Таблица классов (actfact.cpp)
//

HRESULT GetRuntimeClassFactory(HSTRING ClassId, REFIID riid, void** Factory);
BOOL IsRuntimeClassImplemented(PCWSTR ClassName);

//
// Объекты-синглтоны реализаций
//

IUIViewSettingsInterop* GetUiViewSettingsInterop();
IUIViewSettings* GetUiViewSettings();
IInputPane* GetInputPane();
IInputPaneInterop* GetInputPaneInterop();
IUISettings* GetUISettings();
IApiInformationStatics* GetApiInformationStatics();
IAnalyticsInfoStatics* GetAnalyticsInfoStatics();
ITaskbarManagerStatics* GetTaskbarManagerStatics();
IInspectable* GetDispatcherQueueStatics();
IInspectable* GetDispatcherQueueControllerStatics();
