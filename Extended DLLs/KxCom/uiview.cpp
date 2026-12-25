#include "Header.h"

class CUIViewSettings : public IUIViewSettings
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IUIViewSettings)))
		{
			*ppv = static_cast<IUIViewSettings*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override {
		return 1;
	}

	STDMETHODIMP_(ULONG) Release() override {
		return 1;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IUIViewSettings) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.ViewManagement.UIViewSettings", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_UserInteractionMode(_Out_ UserInteractionMode* InteractionMode) override {
		if (!InteractionMode)
			return E_POINTER;

		*InteractionMode = ABI::Windows::UI::ViewManagement::UserInteractionMode_Mouse;
		return S_OK;
	}
};

static CUIViewSettings g_UIViewSettings;

IUIViewSettings* GetUiViewSettings()
{
	return &g_UIViewSettings;
}

class CUIViewSettingsInterop : public IUIViewSettingsInterop
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IUIViewSettingsInterop)))
		{
			*ppv = static_cast<IUIViewSettingsInterop*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override {
		return 1;
	}

	STDMETHODIMP_(ULONG) Release() override {
		return 1;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IUIViewSettingsInterop) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.ViewManagement.UIViewSettings", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP GetForWindow(HWND appWindow, REFIID riid, void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (!IsWindow(appWindow))
			return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);

		return g_UIViewSettings.QueryInterface(riid, ppv);
	}
};

static CUIViewSettingsInterop g_UIViewSettingsInterop;

IUIViewSettingsInterop* GetUiViewSettingsInterop()
{
	return &g_UIViewSettingsInterop;
}
