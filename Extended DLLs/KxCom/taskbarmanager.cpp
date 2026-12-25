#include "Header.h"

//
// Windows.UI.Shell.TaskbarManager (Windows 10 1809). Pinning to the taskbar is
// not available to programs here, so the manager reports itself unsupported and
// every request completes with "false", which is what Windows does in that case.
//

class CTaskbarManager : public ITaskbarManager
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(ITaskbarManager)))
		{
			*ppv = static_cast<ITaskbarManager*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(ITaskbarManager) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.Shell.TaskbarManager", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_IsSupported(boolean* value) override {
		if (!value)
			return E_POINTER;

		*value = FALSE;
		return S_OK;
	}

	STDMETHODIMP get_IsPinningAllowed(boolean* value) override {
		if (!value)
			return E_POINTER;

		*value = FALSE;
		return S_OK;
	}

	STDMETHODIMP IsCurrentAppPinnedAsync(__FIAsyncOperation_1_boolean** operation) override {
		return CreateCompletedBoolOperation(FALSE, operation);
	}

	STDMETHODIMP IsAppListEntryPinnedAsync(ABI::Windows::ApplicationModel::Core::IAppListEntry* appListEntry, __FIAsyncOperation_1_boolean** operation) override {
		if (!appListEntry)
			return E_INVALIDARG;

		return CreateCompletedBoolOperation(FALSE, operation);
	}

	STDMETHODIMP RequestPinCurrentAppAsync(__FIAsyncOperation_1_boolean** operation) override {
		return CreateCompletedBoolOperation(FALSE, operation);
	}

	STDMETHODIMP RequestPinAppListEntryAsync(ABI::Windows::ApplicationModel::Core::IAppListEntry* appListEntry, __FIAsyncOperation_1_boolean** operation) override {
		if (!appListEntry)
			return E_INVALIDARG;

		return CreateCompletedBoolOperation(FALSE, operation);
	}
};

static CTaskbarManager g_TaskbarManager;

class CTaskbarManagerStatics : public ITaskbarManagerStatics
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(ITaskbarManagerStatics)))
		{
			*ppv = static_cast<ITaskbarManagerStatics*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(ITaskbarManagerStatics) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.UI.Shell.TaskbarManager", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP GetDefault(ITaskbarManager** result) override {
		if (!result)
			return E_POINTER;

		*result = &g_TaskbarManager;
		return S_OK;
	}
};

static CTaskbarManagerStatics g_TaskbarManagerStatics;

ITaskbarManagerStatics* GetTaskbarManagerStatics()
{
	return &g_TaskbarManagerStatics;
}
