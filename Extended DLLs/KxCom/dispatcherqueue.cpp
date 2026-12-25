#include "Header.h"
#include <new>

//
// Windows.System.DispatcherQueue, which arrived with Windows 10 in CoreMessaging.dll.
//
// A queue belongs to one thread and runs what it is given from the message loop of
// that thread, so here it is a hidden message-only window of that thread. A message
// is only posted when the queue goes from empty to not empty, which keeps the message
// queue from filling up however much is enqueued. Items of a higher priority run
// first, and those of one priority in the order in which they came. One round runs
// what was there when it began, so that a work item which enqueues the next one
// cannot keep the window messages of the thread waiting.
//
// A deferral taken in ShutdownStarting is accepted and has no effect: the queue does
// not wait for it.
//

using ABI::Windows::Foundation::AsyncStatus;
using ABI::Windows::Foundation::IAsyncAction;
using ABI::Windows::Foundation::IAsyncActionCompletedHandler;
using ABI::Windows::Foundation::IAsyncInfo;
using ABI::Windows::Foundation::IDeferral;
using ABI::Windows::Foundation::TimeSpan;
using ABI::Windows::System::DispatcherQueuePriority;
using ABI::Windows::System::IDispatcherQueue;
using ABI::Windows::System::IDispatcherQueue2;
using ABI::Windows::System::IDispatcherQueueController;
using ABI::Windows::System::IDispatcherQueueControllerStatics;
using ABI::Windows::System::IDispatcherQueueHandler;
using ABI::Windows::System::IDispatcherQueueShutdownStartingEventArgs;
using ABI::Windows::System::IDispatcherQueueStatics;
using ABI::Windows::System::IDispatcherQueueTimer;

typedef __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_Windows__CSystem__CDispatcherQueueShutdownStartingEventArgs IShutdownStartingHandler;
typedef __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueue_IInspectable IShutdownCompletedHandler;
typedef __FITypedEventHandler_2_Windows__CSystem__CDispatcherQueueTimer_IInspectable ITickHandler;

#define WM_KEX_DISPATCH		(WM_APP + 0x3A10)
#define WM_KEX_TIMER_START	(WM_APP + 0x3A11)
#define WM_KEX_TIMER_STOP	(WM_APP + 0x3A12)
#define WM_KEX_SHUTDOWN		(WM_APP + 0x3A13)

#define PRIORITIES			3
#define MAX_HANDLERS		8

// The values of DISPATCHERQUEUE_THREAD_TYPE and _APARTMENTTYPE.
#define DQTYPE_THREAD_DEDICATED		1
#define DQTYPE_THREAD_CURRENT		2
#define DQTAT_COM_NONE				0

static const wchar_t WindowClassName[] = L"Kex8DispatcherQueue";

//
// Event handlers, which may be added and removed from any thread.
//
template <class THandler>
class CHandlerList
{
	SRWLOCK m_Lock;
	THandler* m_Handlers[MAX_HANDLERS];
	__int64 m_Tokens[MAX_HANDLERS];
	__int64 m_NextToken;

public:
	CHandlerList() : m_NextToken(0) {
		InitializeSRWLock(&m_Lock);

		for (int Index = 0; Index < MAX_HANDLERS; ++Index) {
			m_Handlers[Index] = nullptr;
			m_Tokens[Index] = 0;
		}
	}

	~CHandlerList() {
		for (int Index = 0; Index < MAX_HANDLERS; ++Index) {
			if (m_Handlers[Index])
				m_Handlers[Index]->Release();
		}
	}

	HRESULT Add(THandler* Handler, EventRegistrationToken* Token) {
		HRESULT Result = E_OUTOFMEMORY;

		if (!Handler || !Token)
			return E_POINTER;

		AcquireSRWLockExclusive(&m_Lock);

		for (int Index = 0; Index < MAX_HANDLERS; ++Index) {
			if (!m_Handlers[Index]) {
				Handler->AddRef();
				m_Handlers[Index] = Handler;
				m_Tokens[Index] = ++m_NextToken;
				Token->value = m_Tokens[Index];
				Result = S_OK;
				break;
			}
		}

		ReleaseSRWLockExclusive(&m_Lock);
		return Result;
	}

	HRESULT Remove(EventRegistrationToken Token) {
		THandler* Removed = nullptr;

		AcquireSRWLockExclusive(&m_Lock);

		for (int Index = 0; Index < MAX_HANDLERS; ++Index) {
			if (m_Handlers[Index] && m_Tokens[Index] == Token.value) {
				Removed = m_Handlers[Index];
				m_Handlers[Index] = nullptr;
				break;
			}
		}

		ReleaseSRWLockExclusive(&m_Lock);

		if (Removed)
			Removed->Release();

		return S_OK;
	}

	// Called without the lock held, as a handler may add or remove handlers.
	template <class TSender, class TArgs>
	void Raise(TSender* Sender, TArgs* Args) {
		THandler* Copy[MAX_HANDLERS];
		int Count = 0;

		AcquireSRWLockShared(&m_Lock);

		for (int Index = 0; Index < MAX_HANDLERS; ++Index) {
			if (m_Handlers[Index]) {
				m_Handlers[Index]->AddRef();
				Copy[Count++] = m_Handlers[Index];
			}
		}

		ReleaseSRWLockShared(&m_Lock);

		for (int Index = 0; Index < Count; ++Index) {
			Copy[Index]->Invoke(Sender, Args);
			Copy[Index]->Release();
		}
	}
};

//
// The action which ShutdownQueueAsync returns. The queue completes it.
//
class CShutdownAction : public IAsyncAction, public IAsyncInfo
{
	LONG m_Refs;
	SRWLOCK m_Lock;
	BOOL m_Done;
	BOOL m_HandlerSet;
	IAsyncActionCompletedHandler* m_Handler;

public:
	CShutdownAction() : m_Refs(1), m_Done(FALSE), m_HandlerSet(FALSE), m_Handler(nullptr) {
		InitializeSRWLock(&m_Lock);
	}

	virtual ~CShutdownAction() {
		if (m_Handler)
			m_Handler->Release();
	}

	void Complete() {
		IAsyncActionCompletedHandler* Handler;

		AcquireSRWLockExclusive(&m_Lock);
		m_Done = TRUE;
		Handler = m_Handler;
		m_Handler = nullptr;
		ReleaseSRWLockExclusive(&m_Lock);

		if (Handler) {
			Handler->Invoke(this, AsyncStatus::Completed);
			Handler->Release();
		}
	}

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IAsyncAction)))
		{
			*ppv = static_cast<IAsyncAction*>(this);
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

	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_Refs); }

	STDMETHODIMP_(ULONG) Release() override {
		ULONG Refs = InterlockedDecrement(&m_Refs);
		if (Refs == 0)
			delete this;
		return Refs;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IAsyncAction), __uuidof(IAsyncInfo) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.Foundation.IAsyncAction", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP put_Completed(IAsyncActionCompletedHandler* Handler) override {
		BOOL RunNow = FALSE;

		if (!Handler)
			return E_INVALIDARG;

		AcquireSRWLockExclusive(&m_Lock);

		if (m_HandlerSet) {
			ReleaseSRWLockExclusive(&m_Lock);
			return E_ILLEGAL_DELEGATE_ASSIGNMENT;
		}

		m_HandlerSet = TRUE;

		if (m_Done) {
			RunNow = TRUE;
		} else {
			Handler->AddRef();
			m_Handler = Handler;
		}

		ReleaseSRWLockExclusive(&m_Lock);

		if (RunNow)
			Handler->Invoke(this, AsyncStatus::Completed);

		return S_OK;
	}

	STDMETHODIMP get_Completed(IAsyncActionCompletedHandler** Handler) override {
		if (!Handler)
			return E_POINTER;

		AcquireSRWLockShared(&m_Lock);
		*Handler = m_Handler;

		if (m_Handler)
			m_Handler->AddRef();

		ReleaseSRWLockShared(&m_Lock);
		return S_OK;
	}

	STDMETHODIMP GetResults() override { return S_OK; }

	STDMETHODIMP get_Id(unsigned __int32* Id) override {
		if (!Id)
			return E_POINTER;

		*Id = 1;
		return S_OK;
	}

	STDMETHODIMP get_Status(AsyncStatus* Status) override {
		if (!Status)
			return E_POINTER;

		AcquireSRWLockShared(&m_Lock);
		*Status = m_Done ? AsyncStatus::Completed : AsyncStatus::Started;
		ReleaseSRWLockShared(&m_Lock);
		return S_OK;
	}

	STDMETHODIMP get_ErrorCode(HRESULT* ErrorCode) override {
		if (!ErrorCode)
			return E_POINTER;

		*ErrorCode = S_OK;
		return S_OK;
	}

	STDMETHODIMP Cancel() override { return S_OK; }
	STDMETHODIMP Close() override { return S_OK; }
};

//
// A deferral does nothing here, see the top of the file.
//
class CDeferral : public IDeferral
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDeferral)))
		{
			*ppv = static_cast<IDeferral*>(this);
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDeferral) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.Foundation.Deferral", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP Complete() override { return S_OK; }
};

static CDeferral g_Deferral;

class CShutdownStartingArgs : public IDispatcherQueueShutdownStartingEventArgs
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueueShutdownStartingEventArgs)))
		{
			*ppv = static_cast<IDispatcherQueueShutdownStartingEventArgs*>(this);
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueueShutdownStartingEventArgs) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueueShutdownStartingEventArgs", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP GetDeferral(IDeferral** Result) override {
		if (!Result)
			return E_POINTER;

		*Result = &g_Deferral;
		return S_OK;
	}
};

static CShutdownStartingArgs g_ShutdownStartingArgs;

struct WorkItem {
	WorkItem* Next;
	IDispatcherQueueHandler* Handler;
};

class CDispatcherQueue;
class CTimer;

static DWORD volatile g_QueueTls = TLS_OUT_OF_INDEXES;

static CDispatcherQueue* CurrentThreadQueue()
{
	return (g_QueueTls == TLS_OUT_OF_INDEXES) ? nullptr : (CDispatcherQueue*) TlsGetValue(g_QueueTls);
}

class CDispatcherQueue : public IDispatcherQueue, public IDispatcherQueue2
{
	LONG m_Refs;
	HWND volatile m_Window;
	DWORD m_ThreadId;
	SRWLOCK m_Lock;
	WorkItem* m_Head[PRIORITIES];
	WorkItem* m_Tail[PRIORITIES];
	ULONG m_Count;
	BOOL m_Posted;
	BOOL m_Closed;				// takes no more work
	BOOL m_ShutdownBegun;
	CShutdownAction* m_Action;
	CTimer* m_ArmedTimers;		// only touched on the thread of the queue
	CHandlerList<IShutdownStartingHandler> m_Starting;
	CHandlerList<IShutdownCompletedHandler> m_Completed;

	static int PriorityIndex(int Priority) {
		return (Priority > 0) ? 0 : (Priority < 0) ? 2 : 1;
	}

public:
	CDispatcherQueue() : m_Refs(1), m_Window(nullptr), m_ThreadId(0), m_Count(0), m_Posted(FALSE),
		m_Closed(FALSE), m_ShutdownBegun(FALSE), m_Action(nullptr), m_ArmedTimers(nullptr)
	{
		InitializeSRWLock(&m_Lock);

		for (int Index = 0; Index < PRIORITIES; ++Index) {
			m_Head[Index] = nullptr;
			m_Tail[Index] = nullptr;
		}
	}

	virtual ~CDispatcherQueue() {
		if (m_Action)
			m_Action->Release();
	}

	HWND Window() const { return m_Window; }

	// On the thread of the queue.
	BOOL Attach();
	void Drain();
	void Finish();
	void Arm(CTimer* Timer);
	void Disarm(CTimer* Timer);
	BOOL IsArmed(CTimer* Timer);

	HRESULT BeginShutdown(IAsyncAction** Operation);

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueue)))
		{
			*ppv = static_cast<IDispatcherQueue*>(this);
		}
		else if (IsEqualGUID(riid, __uuidof(IDispatcherQueue2)))
		{
			*ppv = static_cast<IDispatcherQueue2*>(this);
		}
		else
		{
			return E_NOINTERFACE;
		}

		AddRef();
		return S_OK;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_Refs); }

	STDMETHODIMP_(ULONG) Release() override {
		ULONG Refs = InterlockedDecrement(&m_Refs);
		if (Refs == 0)
			delete this;
		return Refs;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueue), __uuidof(IDispatcherQueue2) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueue", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP CreateTimer(IDispatcherQueueTimer** Result) override;

	STDMETHODIMP TryEnqueue(IDispatcherQueueHandler* Callback, boolean* Result) override {
		return TryEnqueueWithPriority(ABI::Windows::System::DispatcherQueuePriority_Normal, Callback, Result);
	}

	STDMETHODIMP TryEnqueueWithPriority(DispatcherQueuePriority Priority, IDispatcherQueueHandler* Callback, boolean* Result) override {
		WorkItem* Item;
		BOOL NeedPost = FALSE;
		BOOL Added = FALSE;
		int Index = PriorityIndex((int) Priority);

		if (!Callback || !Result)
			return E_POINTER;

		Item = new (std::nothrow) WorkItem;

		if (!Item)
			return E_OUTOFMEMORY;

		Item->Next = nullptr;
		Item->Handler = Callback;
		Callback->AddRef();

		AcquireSRWLockExclusive(&m_Lock);

		if (!m_Closed) {
			if (m_Tail[Index])
				m_Tail[Index]->Next = Item;
			else
				m_Head[Index] = Item;

			m_Tail[Index] = Item;
			++m_Count;
			Added = TRUE;

			if (!m_Posted) {
				m_Posted = TRUE;
				NeedPost = TRUE;
			}
		}

		ReleaseSRWLockExclusive(&m_Lock);

		if (!Added) {
			Callback->Release();
			delete Item;
			*Result = FALSE;
			return S_OK;
		}

		if (NeedPost)
			PostMessageW(m_Window, WM_KEX_DISPATCH, 0, 0);

		*Result = TRUE;
		return S_OK;
	}

	STDMETHODIMP add_ShutdownStarting(IShutdownStartingHandler* Handler, EventRegistrationToken* Token) override {
		return m_Starting.Add(Handler, Token);
	}

	STDMETHODIMP remove_ShutdownStarting(EventRegistrationToken Token) override {
		return m_Starting.Remove(Token);
	}

	STDMETHODIMP add_ShutdownCompleted(IShutdownCompletedHandler* Handler, EventRegistrationToken* Token) override {
		return m_Completed.Add(Handler, Token);
	}

	STDMETHODIMP remove_ShutdownCompleted(EventRegistrationToken Token) override {
		return m_Completed.Remove(Token);
	}

	STDMETHODIMP get_HasThreadAccess(boolean* Value) override {
		if (!Value)
			return E_POINTER;

		*Value = (GetCurrentThreadId() == m_ThreadId);
		return S_OK;
	}
};

class CTimer : public IDispatcherQueueTimer
{
	LONG m_Refs;
	CDispatcherQueue* m_Queue;
	__int64 volatile m_Interval;
	BOOL volatile m_Repeating;
	LONG volatile m_Running;
	CHandlerList<ITickHandler> m_Ticks;

public:
	CTimer* NextArmed;

	explicit CTimer(CDispatcherQueue* Queue) : m_Refs(1), m_Queue(Queue), m_Interval(0), m_Repeating(TRUE), m_Running(0), NextArmed(nullptr) {
		Queue->AddRef();
	}

	virtual ~CTimer() {
		m_Queue->Release();
	}

	UINT Milliseconds() const {
		// A division of 64-bit numbers would need the CRT on x86.
		unsigned __int64 Ticks = (m_Interval > 0) ? (unsigned __int64) m_Interval : 0;
		UINT Halved = 0;
		UINT Ms;

		while (Ticks > 0xFFFFFFFFULL) {
			Ticks >>= 1;
			++Halved;
		}

		Ms = (UINT) Ticks / 10000;

		if (Halved != 0 && Ms > (0x7FFFFFFFU >> Halved))
			return 0x7FFFFFFF;

		Ms <<= Halved;
		return (Ms < 1) ? 1 : (Ms > 0x7FFFFFFF) ? 0x7FFFFFFF : Ms;
	}

	// On the thread of the queue.
	void Tick() {
		if (!m_Repeating) {
			InterlockedExchange(&m_Running, 0);
			m_Queue->Disarm(this);
		}

		m_Ticks.Raise(static_cast<IDispatcherQueueTimer*>(this), (IInspectable*) nullptr);
	}

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueueTimer)))
		{
			*ppv = static_cast<IDispatcherQueueTimer*>(this);
			AddRef();
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_Refs); }

	STDMETHODIMP_(ULONG) Release() override {
		ULONG Refs = InterlockedDecrement(&m_Refs);
		if (Refs == 0)
			delete this;
		return Refs;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueueTimer) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueueTimer", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_Interval(TimeSpan* Value) override {
		if (!Value)
			return E_POINTER;

		Value->Duration = m_Interval;
		return S_OK;
	}

	STDMETHODIMP put_Interval(TimeSpan Value) override {
		m_Interval = Value.Duration;
		return S_OK;
	}

	STDMETHODIMP get_IsRunning(boolean* Value) override {
		if (!Value)
			return E_POINTER;

		*Value = (m_Running != 0);
		return S_OK;
	}

	STDMETHODIMP get_IsRepeating(boolean* Value) override {
		if (!Value)
			return E_POINTER;

		*Value = (m_Repeating != FALSE);
		return S_OK;
	}

	STDMETHODIMP put_IsRepeating(boolean Value) override {
		m_Repeating = Value;
		return S_OK;
	}

	// The window procedure releases the reference which goes with the message.
	HRESULT PostToQueue(UINT Message) {
		HWND Window = m_Queue->Window();

		if (!Window)
			return RO_E_CLOSED;

		AddRef();

		if (!PostMessageW(Window, Message, 0, (LPARAM) static_cast<IDispatcherQueueTimer*>(this))) {
			Release();
			return HRESULT_FROM_WIN32(GetLastError());
		}

		return S_OK;
	}

	STDMETHODIMP Start() override {
		HRESULT Result = PostToQueue(WM_KEX_TIMER_START);

		if (SUCCEEDED(Result))
			InterlockedExchange(&m_Running, 1);

		return Result;
	}

	STDMETHODIMP Stop() override {
		InterlockedExchange(&m_Running, 0);
		PostToQueue(WM_KEX_TIMER_STOP);
		return S_OK;
	}

	STDMETHODIMP add_Tick(ITickHandler* Handler, EventRegistrationToken* Token) override {
		return m_Ticks.Add(Handler, Token);
	}

	STDMETHODIMP remove_Tick(EventRegistrationToken Token) override {
		return m_Ticks.Remove(Token);
	}
};

STDMETHODIMP CDispatcherQueue::CreateTimer(IDispatcherQueueTimer** Result)
{
	if (!Result)
		return E_POINTER;

	*Result = new (std::nothrow) CTimer(this);
	return *Result ? S_OK : E_OUTOFMEMORY;
}

BOOL CDispatcherQueue::IsArmed(CTimer* Timer)
{
	for (CTimer* Current = m_ArmedTimers; Current; Current = Current->NextArmed) {
		if (Current == Timer)
			return TRUE;
	}

	return FALSE;
}

//
// A timer which is armed holds a reference to itself, or it could go away with the
// Win32 timer still pointing at it.
//
void CDispatcherQueue::Arm(CTimer* Timer)
{
	if (!IsArmed(Timer)) {
		Timer->AddRef();
		Timer->NextArmed = m_ArmedTimers;
		m_ArmedTimers = Timer;
	}

	SetTimer(m_Window, (UINT_PTR) Timer, Timer->Milliseconds(), nullptr);
}

void CDispatcherQueue::Disarm(CTimer* Timer)
{
	for (CTimer** Link = &m_ArmedTimers; *Link; Link = &(*Link)->NextArmed) {
		if (*Link == Timer) {
			*Link = Timer->NextArmed;
			Timer->NextArmed = nullptr;
			KillTimer(m_Window, (UINT_PTR) Timer);
			Timer->Release();
			return;
		}
	}
}

void CDispatcherQueue::Drain()
{
	ULONG Round;

	AcquireSRWLockExclusive(&m_Lock);
	m_Posted = FALSE;
	Round = m_Count;
	ReleaseSRWLockExclusive(&m_Lock);

	while (Round-- != 0) {
		WorkItem* Item = nullptr;

		AcquireSRWLockExclusive(&m_Lock);

		for (int Index = 0; Index < PRIORITIES && !Item; ++Index) {
			Item = m_Head[Index];

			if (Item) {
				m_Head[Index] = Item->Next;

				if (!m_Head[Index])
					m_Tail[Index] = nullptr;

				--m_Count;
			}
		}

		ReleaseSRWLockExclusive(&m_Lock);

		if (!Item)
			return;

		Item->Handler->Invoke();
		Item->Handler->Release();
		delete Item;
	}
}

static LRESULT CALLBACK QueueWindowProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
	CDispatcherQueue* Queue = (CDispatcherQueue*) GetWindowLongPtrW(Window, GWLP_USERDATA);

	switch (Message) {
	case WM_KEX_DISPATCH:
		if (Queue)
			Queue->Drain();

		return 0;

	case WM_KEX_TIMER_START:
	case WM_KEX_TIMER_STOP: {
		CTimer* Timer = static_cast<CTimer*>((IDispatcherQueueTimer*) LParam);

		if (Queue) {
			if (Message == WM_KEX_TIMER_START)
				Queue->Arm(Timer);
			else
				Queue->Disarm(Timer);
		}

		Timer->Release();
		return 0;
	}

	case WM_TIMER: {
		CTimer* Timer = (CTimer*) WParam;

		if (Queue && Queue->IsArmed(Timer)) {
			Timer->AddRef();
			Timer->Tick();
			Timer->Release();
		}

		return 0;
	}

	case WM_KEX_SHUTDOWN:
		if (Queue)
			Queue->Finish();

		return 0;
	}

	return DefWindowProcW(Window, Message, WParam, LParam);
}

BOOL CDispatcherQueue::Attach()
{
	static LONG volatile ClassRegistered = 0;

	if (InterlockedExchange(&ClassRegistered, 1) == 0) {
		WNDCLASSW Class = {};

		Class.lpfnWndProc = QueueWindowProc;
		Class.hInstance = GetModuleHandleW(nullptr);
		Class.lpszClassName = WindowClassName;
		RegisterClassW(&Class);
	}

	m_Window = CreateWindowExW(0, WindowClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);

	if (!m_Window)
		return FALSE;

	m_ThreadId = GetCurrentThreadId();
	SetWindowLongPtrW(m_Window, GWLP_USERDATA, (LONG_PTR) this);

	if (g_QueueTls == TLS_OUT_OF_INDEXES) {
		DWORD Slot = TlsAlloc();

		if (InterlockedCompareExchange((LONG volatile*) &g_QueueTls, (LONG) Slot, (LONG) TLS_OUT_OF_INDEXES) != (LONG) TLS_OUT_OF_INDEXES)
			TlsFree(Slot);
	}

	TlsSetValue(g_QueueTls, this);
	return TRUE;
}

HRESULT CDispatcherQueue::BeginShutdown(IAsyncAction** Operation)
{
	BOOL First;

	AcquireSRWLockExclusive(&m_Lock);
	First = !m_ShutdownBegun;

	if (First) {
		m_Action = new (std::nothrow) CShutdownAction();

		if (!m_Action) {
			ReleaseSRWLockExclusive(&m_Lock);
			return E_OUTOFMEMORY;
		}

		m_ShutdownBegun = TRUE;
	}

	*Operation = m_Action;
	m_Action->AddRef();
	ReleaseSRWLockExclusive(&m_Lock);

	if (First)
		PostMessageW(m_Window, WM_KEX_SHUTDOWN, 0, 0);

	return S_OK;
}

//
// Work can still be enqueued while ShutdownStarting is being raised. After that the
// queue is closed, what it holds is run, and the window goes away.
//
void CDispatcherQueue::Finish()
{
	HWND Window = m_Window;

	AddRef();
	m_Starting.Raise(static_cast<IDispatcherQueue*>(this), static_cast<IDispatcherQueueShutdownStartingEventArgs*>(&g_ShutdownStartingArgs));

	AcquireSRWLockExclusive(&m_Lock);
	m_Closed = TRUE;
	ReleaseSRWLockExclusive(&m_Lock);

	for (;;) {
		ULONG Count;

		AcquireSRWLockShared(&m_Lock);
		Count = m_Count;
		ReleaseSRWLockShared(&m_Lock);

		if (Count == 0)
			break;

		Drain();
	}

	while (m_ArmedTimers)
		Disarm(m_ArmedTimers);

	m_Completed.Raise(static_cast<IDispatcherQueue*>(this), (IInspectable*) nullptr);

	if (CurrentThreadQueue() == this)
		TlsSetValue(g_QueueTls, nullptr);

	SetWindowLongPtrW(Window, GWLP_USERDATA, 0);
	m_Window = nullptr;
	DestroyWindow(Window);

	m_Action->Complete();
	Release();
}

class CDispatcherQueueController : public IDispatcherQueueController
{
	LONG m_Refs;
	CDispatcherQueue* m_Queue;

public:
	explicit CDispatcherQueueController(CDispatcherQueue* Queue) : m_Refs(1), m_Queue(Queue) {}

	virtual ~CDispatcherQueueController() {
		m_Queue->Release();
	}

	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueueController)))
		{
			*ppv = static_cast<IDispatcherQueueController*>(this);
			AddRef();
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&m_Refs); }

	STDMETHODIMP_(ULONG) Release() override {
		ULONG Refs = InterlockedDecrement(&m_Refs);
		if (Refs == 0)
			delete this;
		return Refs;
	}

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueueController) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueueController", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP get_DispatcherQueue(IDispatcherQueue** Result) override {
		if (!Result)
			return E_POINTER;

		m_Queue->AddRef();
		*Result = static_cast<IDispatcherQueue*>(m_Queue);
		return S_OK;
	}

	STDMETHODIMP ShutdownQueueAsync(IAsyncAction** Operation) override {
		if (!Operation)
			return E_POINTER;

		*Operation = nullptr;
		return m_Queue->BeginShutdown(Operation);
	}
};

struct DedicatedStart {
	CDispatcherQueue* Queue;
	INT ApartmentType;
	HANDLE Ready;
	BOOL Attached;
};

//
// The thread holds its own reference: the controller may be released long before the
// queue is shut down, and the queue then goes on working.
//
static DWORD WINAPI DedicatedThread(LPVOID Parameter)
{
	DedicatedStart* Start = (DedicatedStart*) Parameter;
	CDispatcherQueue* Queue = Start->Queue;
	BOOL Com = FALSE;
	BOOL Attached;
	MSG Message;

	if (Start->ApartmentType != DQTAT_COM_NONE)
		Com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));

	Attached = Queue->Attach();
	Start->Attached = Attached;
	SetEvent(Start->Ready);

	if (Attached) {
		while (Queue->Window() && GetMessageW(&Message, nullptr, 0, 0) > 0)
			DispatchMessageW(&Message);
	}

	if (Com)
		CoUninitialize();

	Queue->Release();
	return 0;
}

static HRESULT CreateController(INT ThreadType, INT ApartmentType, IDispatcherQueueController** Result)
{
	CDispatcherQueue* Queue;
	CDispatcherQueueController* Controller;

	*Result = nullptr;

	if (ThreadType == DQTYPE_THREAD_CURRENT && CurrentThreadQueue())
		return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);

	Queue = new (std::nothrow) CDispatcherQueue();

	if (!Queue)
		return E_OUTOFMEMORY;

	if (ThreadType == DQTYPE_THREAD_CURRENT) {
		if (!Queue->Attach()) {
			DWORD Error = GetLastError();

			Queue->Release();
			return HRESULT_FROM_WIN32(Error);
		}
	} else {
		DedicatedStart Start;
		HANDLE Thread;

		Start.Queue = Queue;
		Start.ApartmentType = ApartmentType;
		Start.Attached = FALSE;
		Start.Ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);

		if (!Start.Ready) {
			Queue->Release();
			return HRESULT_FROM_WIN32(GetLastError());
		}

		Queue->AddRef();
		Thread = CreateThread(nullptr, 0, DedicatedThread, &Start, 0, nullptr);

		if (!Thread) {
			DWORD Error = GetLastError();

			CloseHandle(Start.Ready);
			Queue->Release();		// the reference of the thread
			Queue->Release();
			return HRESULT_FROM_WIN32(Error);
		}

		WaitForSingleObject(Start.Ready, INFINITE);
		CloseHandle(Start.Ready);
		CloseHandle(Thread);

		if (!Start.Attached) {
			Queue->Release();
			return E_FAIL;
		}
	}

	Controller = new (std::nothrow) CDispatcherQueueController(Queue);

	if (!Controller) {
		Queue->Release();
		return E_OUTOFMEMORY;
	}

	*Result = Controller;
	return S_OK;
}

typedef struct {
	DWORD	Size;
	INT		ThreadType;
	INT		ApartmentType;
} KEX_DISPATCHER_QUEUE_OPTIONS;

extern "C" HRESULT WINAPI CreateDispatcherQueueController(
	KEX_DISPATCHER_QUEUE_OPTIONS Options,
	IDispatcherQueueController** Result)
{
	if (!Result)
		return E_POINTER;

	*Result = nullptr;

	if (Options.Size != sizeof(Options) ||
		(Options.ThreadType != DQTYPE_THREAD_DEDICATED && Options.ThreadType != DQTYPE_THREAD_CURRENT)) {

		return E_INVALIDARG;
	}

	return CreateController(Options.ThreadType, Options.ApartmentType, Result);
}

class CDispatcherQueueStatics : public IDispatcherQueueStatics
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueueStatics)))
		{
			*ppv = static_cast<IDispatcherQueueStatics*>(this);
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueueStatics) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueue", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	// A thread without a queue gets null and S_OK.
	STDMETHODIMP GetForCurrentThread(IDispatcherQueue** Result) override {
		CDispatcherQueue* Queue = CurrentThreadQueue();

		if (!Result)
			return E_POINTER;

		*Result = nullptr;

		if (Queue) {
			Queue->AddRef();
			*Result = static_cast<IDispatcherQueue*>(Queue);
		}

		return S_OK;
	}
};

class CDispatcherQueueControllerStatics : public IDispatcherQueueControllerStatics
{
public:
	STDMETHODIMP QueryInterface(_In_ REFIID riid, _Out_ void** ppv) override {
		if (!ppv)
			return E_POINTER;

		*ppv = nullptr;

		if (IsEqualGUID(riid, IID_IUnknown) ||
			IsEqualGUID(riid, IID_IAgileObject) ||
			IsEqualGUID(riid, IID_IInspectable) ||
			IsEqualGUID(riid, __uuidof(IDispatcherQueueControllerStatics)))
		{
			*ppv = static_cast<IDispatcherQueueControllerStatics*>(this);
			return S_OK;
		}

		return E_NOINTERFACE;
	}

	STDMETHODIMP_(ULONG) AddRef() override { return 1; }
	STDMETHODIMP_(ULONG) Release() override { return 1; }

	STDMETHODIMP GetIids(_Out_ ULONG* iidCount, _Out_ IID** iids) override {
		static const IID Iids[] = { __uuidof(IDispatcherQueueControllerStatics) };
		return CopyIids(Iids, iidCount, iids);
	}

	STDMETHODIMP GetRuntimeClassName(_Out_ HSTRING* className) override {
		if (!className)
			return E_POINTER;

		return CreateHString(L"Windows.System.DispatcherQueueController", className);
	}

	STDMETHODIMP GetTrustLevel(_Out_ TrustLevel* trustLevel) override {
		return GetBaseTrust(trustLevel);
	}

	STDMETHODIMP CreateOnDedicatedThread(IDispatcherQueueController** Result) override {
		if (!Result)
			return E_POINTER;

		return CreateController(DQTYPE_THREAD_DEDICATED, DQTAT_COM_NONE, Result);
	}
};

static CDispatcherQueueStatics g_DispatcherQueueStatics;
static CDispatcherQueueControllerStatics g_DispatcherQueueControllerStatics;

IInspectable* GetDispatcherQueueStatics()
{
	return &g_DispatcherQueueStatics;
}

IInspectable* GetDispatcherQueueControllerStatics()
{
	return &g_DispatcherQueueControllerStatics;
}
