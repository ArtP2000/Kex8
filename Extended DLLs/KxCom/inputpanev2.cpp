#include "Header.h"

class CInputPane : public IInputPane, public IInputPane2
{
public:
	STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IInputPane))) {
			*ppv = static_cast<IInputPane*>(this);
		}
		else if (IsEqualGUID(riid, __uuidof(IInputPane2))) {
			*ppv = static_cast<IInputPane2*>(this);
		}
		else {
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

	STDMETHODIMP GetIids(ULONG* iidCount, IID** iids) override {
		static const IID Iids[] = {
			__uuidof(IInputPane),
			__uuidof(IInputPane2)
		};
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.ViewManagement.InputPane", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	// Методы IInputPane. Экранная клавиатура на десктопе не появляется, поэтому события не вызываются.
	STDMETHODIMP add_Showing(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CInputPane_Windows__CUI__CViewManagement__CInputPaneVisibilityEventArgs* handler, EventRegistrationToken* token) override {
		if (!token)
			return E_POINTER;
		token->value = FAKE_EVENT_TOKEN;
		return S_OK;
	}
	STDMETHODIMP remove_Showing(EventRegistrationToken token) override {
		return (token.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
	}
	STDMETHODIMP add_Hiding(__FITypedEventHandler_2_Windows__CUI__CViewManagement__CInputPane_Windows__CUI__CViewManagement__CInputPaneVisibilityEventArgs* handler, EventRegistrationToken* token) override {
		if (!token)
			return E_POINTER;
		token->value = FAKE_EVENT_TOKEN;
		return S_OK;
	}
	STDMETHODIMP remove_Hiding(EventRegistrationToken token) override {
		return (token.value == FAKE_EVENT_TOKEN) ? S_OK : E_INVALIDARG;
	}
	STDMETHODIMP get_OccludedRect(ABI::Windows::Foundation::Rect* value) override {
		if (!value)
			return E_POINTER;
		// На десктопе экранная клавиатура не перекрывает окно
		value->X = 0.0f; value->Y = 0.0f;
		value->Width = 0.0f; value->Height = 0.0f;
		return S_OK;
	}

	// Методы IInputPane2
	STDMETHODIMP TryShow(boolean* result) override {
		if (result) *result = FALSE;
		return S_OK;
	}
	STDMETHODIMP TryHide(boolean* result) override {
		if (result) *result = FALSE;
		return S_OK;
	}
};

static CInputPane g_InputPane;

IInputPane* GetInputPane()
{
	return static_cast<IInputPane*>(&g_InputPane);
}

class CInputPaneInterop : public IInputPaneInterop
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IInputPaneInterop)))
		{
			*ppv = static_cast<IInputPaneInterop*>(this);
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
		static const IID Iids[] = { __uuidof(IInputPaneInterop) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.ViewManagement.InputPane", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP GetForWindow(HWND window, REFIID riid, void** inputpane) override {
		if (!inputpane)
			return E_POINTER;

		*inputpane = nullptr;

		if (!IsWindow(window))
			return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);

		// Делегируем запрос синглтону. Он сам разберется с IID.
		return g_InputPane.QueryInterface(riid, inputpane);
	}
};

static CInputPaneInterop g_InputPaneInterop;

IInputPaneInterop* GetInputPaneInterop()
{
	return &g_InputPaneInterop;
}
