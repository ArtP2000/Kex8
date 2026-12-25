#include "Header.h"
#include <new>

using ABI::Windows::Foundation::AsyncStatus;
using ABI::Windows::Foundation::IAsyncInfo;

//
// Уже завершённая операция IAsyncOperation<bool>: результат известен сразу,
// обработчик Completed вызывается немедленно. Используется TaskbarManager.
//
class CCompletedBoolOperation : public __FIAsyncOperation_1_boolean, public IAsyncInfo
{
private:
	LONG RefCount;
	boolean Result;
	BOOL Closed;
	__FIAsyncOperationCompletedHandler_1_boolean* Handler;

	explicit CCompletedBoolOperation(boolean result) : RefCount(1), Result(result), Closed(FALSE), Handler(nullptr) {}

	virtual ~CCompletedBoolOperation() {
		if (Handler)
			Handler->Release();
	}

public:
	static HRESULT Create(boolean result, __FIAsyncOperation_1_boolean** operation) {
		CCompletedBoolOperation* NewObject = new (std::nothrow) CCompletedBoolOperation(result);
		if (!NewObject)
			return E_OUTOFMEMORY;

		*operation = NewObject;
		return S_OK;
	}

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(__FIAsyncOperation_1_boolean)))
		{
			*ppv = static_cast<__FIAsyncOperation_1_boolean*>(this);
		}
		else if (IsEqualGUID(riid, __uuidof(IAsyncInfo)))
		{
			*ppv = static_cast<IAsyncInfo*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}
		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override {
		return InterlockedIncrement(&RefCount);
	}

	STDMETHODIMP_(ULONG) Release() override {
		ULONG NewRefCount = InterlockedDecrement(&RefCount);
		if (NewRefCount == 0)
			delete this;
		return NewRefCount;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(__FIAsyncOperation_1_boolean), __uuidof(IAsyncInfo) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.Foundation.IAsyncOperation`1<Boolean>", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP put_Completed(__FIAsyncOperationCompletedHandler_1_boolean* handler) override {
		if (!handler)
			return E_INVALIDARG;
		if (Closed)
			return E_ILLEGAL_METHOD_CALL;
		if (Handler)
			return E_ILLEGAL_DELEGATE_ASSIGNMENT;

		Handler = handler;
		Handler->AddRef();

		// Обработчик может освободить последнюю ссылку на нас
		AddRef();
		Handler->Invoke(this, AsyncStatus::Completed);
		Release();
		return S_OK;
	}

	STDMETHODIMP get_Completed(__FIAsyncOperationCompletedHandler_1_boolean** handler) override {
		if (!handler)
			return E_POINTER;
		*handler = nullptr;
		if (Closed)
			return E_ILLEGAL_METHOD_CALL;

		*handler = Handler;
		if (Handler)
			Handler->AddRef();
		return S_OK;
	}

	STDMETHODIMP GetResults(boolean* results) override {
		if (!results)
			return E_POINTER;
		if (Closed)
			return E_ILLEGAL_METHOD_CALL;

		*results = Result;
		return S_OK;
	}

	STDMETHODIMP get_Id(UINT32* id) override {
		if (!id)
			return E_POINTER;

		*id = 1;
		return S_OK;
	}

	STDMETHODIMP get_Status(AsyncStatus* status) override {
		if (!status)
			return E_POINTER;
		if (Closed)
			return E_ILLEGAL_METHOD_CALL;

		*status = AsyncStatus::Completed;
		return S_OK;
	}

	STDMETHODIMP get_ErrorCode(HRESULT* errorCode) override {
		if (!errorCode)
			return E_POINTER;

		*errorCode = S_OK;
		return S_OK;
	}

	STDMETHODIMP Cancel() override {
		return S_OK;
	}

	STDMETHODIMP Close() override {
		Closed = TRUE;
		return S_OK;
	}
};

HRESULT CreateCompletedBoolOperation(boolean Result, __FIAsyncOperation_1_boolean** Operation)
{
	if (!Operation)
		return E_POINTER;

	*Operation = nullptr;
	return CCompletedBoolOperation::Create(Result, Operation);
}
