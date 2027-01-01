///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dxgi12.c
//
// Abstract:
//
//     DXGI for programs which use D3D12 through D3D12 On 7 (the option "Enable
//     D3D12On7 for this program"). Windows 8.1 has neither IDXGIFactory4 nor swap
//     chains which present through a D3D12 queue, so the factory is wrapped, and
//     a swap chain for a D3D12 queue is made of D3D12 resources which are shown
//     with ID3D12CommandQueueDownlevel::Present.
//
//     The idea of doing this outside of the program comes from DirectX12On7 by
//     Roti-Poulet (https://github.com/Roti-Poulet/DirectX12On7).
//
//     Only what a program needs to get its frames on the screen is here. Adapters
//     are the real ones, so IDXGIAdapter3 is not available.
//
//     Wine VKD3D uses the same COM wrappers with a Vulkan presentation path.
//
///////////////////////////////////////////////////////////////////////////////

#if defined(_M_X64) || defined(KEX_WINE_VKD3D)

#define COBJMACROS
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include "WineVkd3d/winevkd3d.h"

#define KEX_MAX_BUFFERS		DXGI_MAX_SWAP_CHAIN_BUFFERS
#define KEX_WAIT_FOR_VBLANK	1

// ID3D12CommandQueueDownlevel, from D3D12Downlevel.h of the package of D3D12 On 7.
static const GUID IID_D3D12CommandQueueDownlevel =
	{ 0x38a8c5ef, 0x7ccb, 0x4e81, { 0x91, 0x4f, 0xa6, 0xe9, 0xd0, 0x72, 0xc4, 0x94 } };

// dxguid.lib of this SDK does not have this one.
static const GUID IID_KxFactory6 =
	{ 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };

typedef HRESULT (STDMETHODCALLTYPE *PDOWNLEVEL_PRESENT) (
	void *, ID3D12GraphicsCommandList *, ID3D12Resource *, HWND, UINT);

//
// ntdll exports this, but ntdll.lib does not list it, and __try needs it.
//
EXCEPTION_DISPOSITION __cdecl __C_specific_handler(
	struct _EXCEPTION_RECORD	*Record,
	void						*Frame,
	struct _CONTEXT				*Context,
	struct _DISPATCHER_CONTEXT	*Dispatcher)
{
	static EXCEPTION_DISPOSITION (__cdecl *Handler) (
		struct _EXCEPTION_RECORD *, void *, struct _CONTEXT *, struct _DISPATCHER_CONTEXT *);

	if (Handler == NULL) {
		*(FARPROC *) &Handler = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "__C_specific_handler");
	}

	return Handler(Record, Frame, Context, Dispatcher);
}

//
// The message about a video card which D3D12 On 7 cannot work with.
//
VOID KxDxReportUnsupportedGpu(
	BOOLEAN	EndProgram)
{
	static volatile LONG Shown = 0;

	if (InterlockedExchange(&Shown, 1) == 0) {
		MessageBoxW(NULL, L"Your GPU doesn't support D3D12On7", L"Kex8", MB_OK | MB_ICONERROR | MB_TASKMODAL);
	}

	if (EndProgram) {
		TerminateProcess(GetCurrentProcess(), 1);
	}
}

//
// Asks every real adapter. The first one a program tries is often not the one
// which can do it, so a single failure of D3D12CreateDevice says little.
//
BOOLEAN KxDxAnyAdapterHasD3D12(
	PVOID	CreateDeviceFunction)
{
	PFN_D3D12_CREATE_DEVICE CreateDevice = (PFN_D3D12_CREATE_DEVICE) CreateDeviceFunction;
	IDXGIFactory1 *Factory;
	IDXGIAdapter1 *Adapter;
	BOOLEAN Found;
	UINT Index;

	if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **) &Factory))) {
		return TRUE;
	}

	Found = FALSE;

	for (Index = 0; !Found && IDXGIFactory1_EnumAdapters1(Factory, Index, &Adapter) == S_OK; ++Index) {
		DXGI_ADAPTER_DESC1 Desc;

		if (SUCCEEDED(IDXGIAdapter1_GetDesc1(Adapter, &Desc)) && !(Desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
			Found = SUCCEEDED(CreateDevice((IUnknown *) Adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, NULL));
		}

		IDXGIAdapter1_Release(Adapter);
	}

	IDXGIFactory1_Release(Factory);
	return Found;
}

typedef struct _KX_FACTORY {
	IDXGIFactory6Vtbl	*lpVtbl;
	volatile LONG		References;
	IDXGIFactory2		*Real;
} KX_FACTORY;

typedef struct _KX_SWAPCHAIN {
	IDXGISwapChain4Vtbl			*lpVtbl;
	volatile LONG				References;
	KX_FACTORY					*Factory;
	ID3D12Device				*Device;
	ID3D12CommandQueue			*Queue;
	void						*Downlevel;
	PDOWNLEVEL_PRESENT			DownlevelPresent;
#ifdef KEX_WINE_VKD3D
	BOOL						Wine;
	KX_WINE_SWAPCHAIN			*WineSwapchain;
#endif
	HWND						Window;
	DXGI_SWAP_CHAIN_DESC1		Desc;
	ID3D12Resource				*Buffers[KEX_MAX_BUFFERS];
	ID3D12CommandAllocator		*Allocators[KEX_MAX_BUFFERS];
	UINT64						BufferFences[KEX_MAX_BUFFERS];
	ID3D12GraphicsCommandList	*List;
	ID3D12Fence					*Fence;
	UINT64						FenceValue;
	HANDLE						FenceEvent;
	HANDLE						Waitable;
	UINT						Current;
	UINT						PresentCount;
	UINT						MaximumLatency;
	DXGI_RGBA					Background;
	DXGI_MODE_ROTATION			Rotation;
	DXGI_COLOR_SPACE_TYPE		ColorSpace;
} KX_SWAPCHAIN;

#define THIS_FACTORY	((KX_FACTORY *) This)
#define THIS_SWAPCHAIN	((KX_SWAPCHAIN *) This)
#define RELEASE(Object)	do { if (Object) { IUnknown_Release((IUnknown *) (Object)); (Object) = NULL; } } while (0)

// ------------------------------------------------------------------ swap chain

static VOID Sc_WaitFor(
	KX_SWAPCHAIN	*Sc,
	UINT64			Value)
{
	if (ID3D12Fence_GetCompletedValue(Sc->Fence) < Value &&
		SUCCEEDED(ID3D12Fence_SetEventOnCompletion(Sc->Fence, Value, Sc->FenceEvent))) {

		WaitForSingleObject(Sc->FenceEvent, INFINITE);
	}
}

static VOID Sc_WaitIdle(
	KX_SWAPCHAIN	*Sc)
{
	if (SUCCEEDED(ID3D12CommandQueue_Signal(Sc->Queue, Sc->Fence, ++Sc->FenceValue))) {
		Sc_WaitFor(Sc, Sc->FenceValue);
	}
}

static VOID Sc_ReleaseBuffers(
	KX_SWAPCHAIN	*Sc)
{
	UINT Index;

	RELEASE(Sc->List);
#ifdef KEX_WINE_VKD3D
	KxWineDestroySwapchain(Sc->WineSwapchain);
	Sc->WineSwapchain = NULL;
#endif

	for (Index = 0; Index < KEX_MAX_BUFFERS; ++Index) {
		RELEASE(Sc->Buffers[Index]);
		RELEASE(Sc->Allocators[Index]);
		Sc->BufferFences[Index] = 0;
	}
}

static VOID Sc_ResolveBufferSize(HWND Window, DXGI_SWAP_CHAIN_DESC1 *Desc)
{
	if (Desc->Width == 0 || Desc->Height == 0) {
		RECT Client = { 0 };

		GetClientRect(Window, &Client);
		if (Desc->Width == 0) Desc->Width = max(Client.right, 1);
		if (Desc->Height == 0) Desc->Height = max(Client.bottom, 1);
	}
}

static HRESULT Sc_CreateBuffers(KX_SWAPCHAIN *Sc)
{
	D3D12_HEAP_PROPERTIES Heap;
	D3D12_RESOURCE_DESC Resource;
	HRESULT Result;
	UINT Index;

	Sc_ResolveBufferSize(Sc->Window, &Sc->Desc);

#ifdef KEX_WINE_VKD3D
	if (Sc->Wine) {
		Sc->Current = 0;
		Result = KxWineCreateSwapchain(Sc->Device, Sc->Queue, Sc->Window, &Sc->Desc, Sc->Buffers, &Sc->WineSwapchain);
		return Result != S_OK && SUCCEEDED(Result) ? DXGI_ERROR_UNSUPPORTED : Result;
	}
#endif

	ZeroMemory(&Heap, sizeof(Heap));
	Heap.Type = D3D12_HEAP_TYPE_DEFAULT;

	ZeroMemory(&Resource, sizeof(Resource));
	Resource.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	Resource.Width = Sc->Desc.Width;
	Resource.Height = Sc->Desc.Height;
	Resource.DepthOrArraySize = 1;
	Resource.MipLevels = 1;
	Resource.Format = Sc->Desc.Format;
	Resource.SampleDesc.Count = 1;
	Resource.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

	for (Index = 0; Index < Sc->Desc.BufferCount; ++Index) {
		Result = ID3D12Device_CreateCommittedResource(
			Sc->Device, &Heap, D3D12_HEAP_FLAG_NONE, &Resource, D3D12_RESOURCE_STATE_PRESENT,
			NULL, &IID_ID3D12Resource, (void **) &Sc->Buffers[Index]);

		if (SUCCEEDED(Result)) {
			Result = ID3D12Device_CreateCommandAllocator(
				Sc->Device, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
				(void **) &Sc->Allocators[Index]);
		}

		if (FAILED(Result)) {
			Sc_ReleaseBuffers(Sc);
			return Result;
		}
	}

	Result = ID3D12Device_CreateCommandList(
		Sc->Device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, Sc->Allocators[0], NULL,
		&IID_ID3D12GraphicsCommandList, (void **) &Sc->List);

	if (SUCCEEDED(Result)) {
		Result = ID3D12GraphicsCommandList_Close(Sc->List);
	}
	if (FAILED(Result)) {
		Sc_ReleaseBuffers(Sc);
	}

	Sc->Current = 0;
	return Result;
}

static HRESULT STDMETHODCALLTYPE Sc_QueryInterface(IDXGISwapChain4 *This, REFIID Iid, void **Object)
{
	if (Object == NULL) {
		return E_POINTER;
	}

	if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IDXGIObject) || IsEqualIID(Iid, &IID_IDXGIDeviceSubObject) ||
		IsEqualIID(Iid, &IID_IDXGISwapChain) || IsEqualIID(Iid, &IID_IDXGISwapChain1) || IsEqualIID(Iid, &IID_IDXGISwapChain2) ||
		IsEqualIID(Iid, &IID_IDXGISwapChain3) || IsEqualIID(Iid, &IID_IDXGISwapChain4)) {

		InterlockedIncrement(&THIS_SWAPCHAIN->References);
		*Object = This;
		return S_OK;
	}

	*Object = NULL;
	return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Sc_AddRef(IDXGISwapChain4 *This)
{
	return (ULONG) InterlockedIncrement(&THIS_SWAPCHAIN->References);
}

static ULONG STDMETHODCALLTYPE Sc_Release(IDXGISwapChain4 *This)
{
	KX_SWAPCHAIN *Sc = THIS_SWAPCHAIN;
	ULONG Remaining = (ULONG) InterlockedDecrement(&Sc->References);

	if (Remaining == 0) {
		Sc_WaitIdle(Sc);
		Sc_ReleaseBuffers(Sc);
		RELEASE(Sc->Fence);
		RELEASE(Sc->Downlevel);
		RELEASE(Sc->Queue);
		RELEASE(Sc->Device);
		IDXGIFactory6_Release((IDXGIFactory6 *) Sc->Factory);

		if (Sc->FenceEvent) CloseHandle(Sc->FenceEvent);
		if (Sc->Waitable) CloseHandle(Sc->Waitable);

		HeapFree(GetProcessHeap(), 0, Sc);
	}

	return Remaining;
}

static HRESULT STDMETHODCALLTYPE Sc_SetPrivateData(IDXGISwapChain4 *This, REFGUID Name, UINT Size, const void *Data)
{
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetPrivateDataInterface(IDXGISwapChain4 *This, REFGUID Name, const IUnknown *Unknown)
{
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetPrivateData(IDXGISwapChain4 *This, REFGUID Name, UINT *Size, void *Data)
{
	return DXGI_ERROR_NOT_FOUND;
}

static HRESULT STDMETHODCALLTYPE Sc_GetParent(IDXGISwapChain4 *This, REFIID Iid, void **Parent)
{
	return IDXGIFactory6_QueryInterface((IDXGIFactory6 *) THIS_SWAPCHAIN->Factory, Iid, Parent);
}

static HRESULT STDMETHODCALLTYPE Sc_GetDevice(IDXGISwapChain4 *This, REFIID Iid, void **Device)
{
	return ID3D12CommandQueue_QueryInterface(THIS_SWAPCHAIN->Queue, Iid, Device);
}

//
// Some drivers have no way of showing a frame from D3D12 On 7, for instance when
// the display is connected to another video card, and fail with an exception.
//
static HRESULT Sc_CallDownlevelPresent(
	KX_SWAPCHAIN	*Sc,
	UINT			Index,
	UINT			Flags)
{
	HRESULT Result;

#ifdef _M_X64
	__try {
		Result = Sc->DownlevelPresent(Sc->Downlevel, Sc->List, Sc->Buffers[Index], Sc->Window, Flags);
	} __except (EXCEPTION_EXECUTE_HANDLER) {
		KxDxReportUnsupportedGpu(TRUE);
		Result = DXGI_ERROR_UNSUPPORTED;
	}
#else
	Result = DXGI_ERROR_UNSUPPORTED;
#endif

	return Result;
}

#ifdef KEX_WINE_VKD3D
static HRESULT Sc_WaitForWineQueue(KX_SWAPCHAIN *Sc)
{
	HRESULT Result;
	Result = ID3D12CommandQueue_Signal(Sc->Queue, Sc->Fence, ++Sc->FenceValue);
	if (FAILED(Result))
		return Result;
	Result = ID3D12Fence_SetEventOnCompletion(Sc->Fence, Sc->FenceValue, Sc->FenceEvent);
	if (FAILED(Result))
		return Result;
	if (WaitForSingleObject(Sc->FenceEvent, INFINITE) != WAIT_OBJECT_0 ||
		ID3D12Fence_GetCompletedValue(Sc->Fence) == MAXUINT64)
		return DXGI_ERROR_DEVICE_REMOVED;
	return S_OK;
}
#endif

static HRESULT STDMETHODCALLTYPE Sc_Present(IDXGISwapChain4 *This, UINT SyncInterval, UINT Flags)
{
	KX_SWAPCHAIN *Sc = THIS_SWAPCHAIN;
	UINT Index = Sc->Current;
	HRESULT Result;

	if (Flags & DXGI_PRESENT_TEST) {
		return S_OK;
	}
#ifdef KEX_WINE_VKD3D
	if (Sc->Wine) {
		Result = Sc_WaitForWineQueue(Sc);
		if (SUCCEEDED(Result))
			Result = KxWinePresentImage(Sc->WineSwapchain, Index);
	} else
#endif
	{
		if (Sc->List == NULL)
			return DXGI_ERROR_INVALID_CALL;
		Sc_WaitFor(Sc, Sc->BufferFences[Index]);
		Result = ID3D12CommandAllocator_Reset(Sc->Allocators[Index]);
		if (SUCCEEDED(Result)) {
			Result = ID3D12GraphicsCommandList_Reset(Sc->List, Sc->Allocators[Index], NULL);
		}
		if (SUCCEEDED(Result)) {
			// This closes the list and executes it.
			Result = Sc_CallDownlevelPresent(Sc, Index, SyncInterval != 0 ? KEX_WAIT_FOR_VBLANK : 0);
		}
	}

	if (Result != S_OK) {
		return Result;
	}

	if (SUCCEEDED(ID3D12CommandQueue_Signal(Sc->Queue, Sc->Fence, ++Sc->FenceValue))) {
		Sc->BufferFences[Index] = Sc->FenceValue;

		if (Sc->Waitable) {
			ID3D12Fence_SetEventOnCompletion(Sc->Fence, Sc->FenceValue, Sc->Waitable);
		}
	}

	Sc->Current = (Index + 1) % Sc->Desc.BufferCount;
	++Sc->PresentCount;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetBuffer(IDXGISwapChain4 *This, UINT Buffer, REFIID Iid, void **Surface)
{
	if (Buffer >= THIS_SWAPCHAIN->Desc.BufferCount || !THIS_SWAPCHAIN->Buffers[Buffer]) {
		return DXGI_ERROR_INVALID_CALL;
	}

	return ID3D12Resource_QueryInterface(THIS_SWAPCHAIN->Buffers[Buffer], Iid, Surface);
}

static HRESULT STDMETHODCALLTYPE Sc_SetFullscreenState(IDXGISwapChain4 *This, BOOL Fullscreen, IDXGIOutput *Target)
{
	return Fullscreen ? DXGI_ERROR_NOT_CURRENTLY_AVAILABLE : S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetFullscreenState(IDXGISwapChain4 *This, BOOL *Fullscreen, IDXGIOutput **Target)
{
	if (Fullscreen) *Fullscreen = FALSE;
	if (Target) *Target = NULL;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetDesc(IDXGISwapChain4 *This, DXGI_SWAP_CHAIN_DESC *Desc)
{
	KX_SWAPCHAIN *Sc = THIS_SWAPCHAIN;

	if (Desc == NULL) {
		return E_INVALIDARG;
	}

	ZeroMemory(Desc, sizeof(*Desc));
	Desc->BufferDesc.Width = Sc->Desc.Width;
	Desc->BufferDesc.Height = Sc->Desc.Height;
	Desc->BufferDesc.Format = Sc->Desc.Format;
	Desc->SampleDesc = Sc->Desc.SampleDesc;
	Desc->BufferUsage = Sc->Desc.BufferUsage;
	Desc->BufferCount = Sc->Desc.BufferCount;
	Desc->OutputWindow = Sc->Window;
	Desc->Windowed = TRUE;
	Desc->SwapEffect = Sc->Desc.SwapEffect;
	Desc->Flags = Sc->Desc.Flags;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_ResizeBuffers(IDXGISwapChain4 *This, UINT Count, UINT Width, UINT Height, DXGI_FORMAT Format, UINT Flags)
{
	KX_SWAPCHAIN *Sc = THIS_SWAPCHAIN;
	DXGI_SWAP_CHAIN_DESC1 Desc = Sc->Desc;

	if (Count > KEX_MAX_BUFFERS) {
		return DXGI_ERROR_INVALID_CALL;
	}

	if (Count != 0) Desc.BufferCount = Count;
	if (Format != DXGI_FORMAT_UNKNOWN) Desc.Format = Format;
	Desc.Width = Width;
	Desc.Height = Height;
	Desc.Flags = Flags;

#ifdef KEX_WINE_VKD3D
	if (Sc->Wine) {
		UINT Index;
		HRESULT Result = Sc_WaitForWineQueue(Sc);
		if (FAILED(Result))
			return Result;
		for (Index = 0; Index < Sc->Desc.BufferCount; ++Index) {
			if (Sc->Buffers[Index]) {
				ID3D12Resource_AddRef(Sc->Buffers[Index]);
				if (ID3D12Resource_Release(Sc->Buffers[Index]) > 1)
					return DXGI_ERROR_INVALID_CALL;
			}
		}
		Sc_ResolveBufferSize(Sc->Window, &Desc);
		Result = KxWineResizeBuffers(Sc->WineSwapchain, Sc->Device, &Desc, Sc->Buffers);
		if (Result == S_OK) {
			Sc->Desc = Desc;
			Sc->Current = 0;
			ZeroMemory(Sc->BufferFences, sizeof(Sc->BufferFences));
		}
		return Result;
	}
#endif
	Sc_WaitIdle(Sc);
	Sc_ReleaseBuffers(Sc);
	Sc->Desc = Desc;
	return Sc_CreateBuffers(Sc);
}

static HRESULT STDMETHODCALLTYPE Sc_ResizeTarget(IDXGISwapChain4 *This, const DXGI_MODE_DESC *Parameters)
{
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetContainingOutput(IDXGISwapChain4 *This, IDXGIOutput **Output)
{
	KX_SWAPCHAIN *Sc = THIS_SWAPCHAIN;
	HMONITOR Monitor = MonitorFromWindow(Sc->Window, MONITOR_DEFAULTTOPRIMARY);
	IDXGIAdapter1 *Adapter;
	UINT AdapterIndex;

	if (Output == NULL) {
		return E_INVALIDARG;
	}

	*Output = NULL;

	for (AdapterIndex = 0; IDXGIFactory2_EnumAdapters1(Sc->Factory->Real, AdapterIndex, &Adapter) == S_OK; ++AdapterIndex) {
		IDXGIOutput *Candidate;
		UINT OutputIndex;

		for (OutputIndex = 0; IDXGIAdapter1_EnumOutputs(Adapter, OutputIndex, &Candidate) == S_OK; ++OutputIndex) {
			DXGI_OUTPUT_DESC Desc;

			if (SUCCEEDED(IDXGIOutput_GetDesc(Candidate, &Desc)) && Desc.Monitor == Monitor) {
				IDXGIAdapter1_Release(Adapter);
				*Output = Candidate;
				return S_OK;
			}

			IDXGIOutput_Release(Candidate);
		}

		IDXGIAdapter1_Release(Adapter);
	}

	return DXGI_ERROR_UNSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE Sc_GetFrameStatistics(IDXGISwapChain4 *This, DXGI_FRAME_STATISTICS *Stats)
{
	return DXGI_ERROR_FRAME_STATISTICS_DISJOINT;
}

static HRESULT STDMETHODCALLTYPE Sc_GetLastPresentCount(IDXGISwapChain4 *This, UINT *Count)
{
	if (Count == NULL) return E_INVALIDARG;
	*Count = THIS_SWAPCHAIN->PresentCount;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetDesc1(IDXGISwapChain4 *This, DXGI_SWAP_CHAIN_DESC1 *Desc)
{
	if (Desc == NULL) return E_INVALIDARG;
	*Desc = THIS_SWAPCHAIN->Desc;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetFullscreenDesc(IDXGISwapChain4 *This, DXGI_SWAP_CHAIN_FULLSCREEN_DESC *Desc)
{
	if (Desc == NULL) return E_INVALIDARG;
	ZeroMemory(Desc, sizeof(*Desc));
	Desc->Windowed = TRUE;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetHwnd(IDXGISwapChain4 *This, HWND *Window)
{
	if (Window == NULL) return E_INVALIDARG;
	*Window = THIS_SWAPCHAIN->Window;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetCoreWindow(IDXGISwapChain4 *This, REFIID Iid, void **Window)
{
	if (Window) *Window = NULL;
	return DXGI_ERROR_INVALID_CALL;
}

static HRESULT STDMETHODCALLTYPE Sc_Present1(IDXGISwapChain4 *This, UINT SyncInterval, UINT Flags, const DXGI_PRESENT_PARAMETERS *Parameters)
{
	return Sc_Present(This, SyncInterval, Flags);
}

static BOOL STDMETHODCALLTYPE Sc_IsTemporaryMonoSupported(IDXGISwapChain4 *This)
{
	return FALSE;
}

static HRESULT STDMETHODCALLTYPE Sc_GetRestrictToOutput(IDXGISwapChain4 *This, IDXGIOutput **Output)
{
	if (Output == NULL) return E_INVALIDARG;
	*Output = NULL;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetBackgroundColor(IDXGISwapChain4 *This, const DXGI_RGBA *Color)
{
	if (Color == NULL) return E_INVALIDARG;
	THIS_SWAPCHAIN->Background = *Color;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetBackgroundColor(IDXGISwapChain4 *This, DXGI_RGBA *Color)
{
	if (Color == NULL) return E_INVALIDARG;
	*Color = THIS_SWAPCHAIN->Background;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetRotation(IDXGISwapChain4 *This, DXGI_MODE_ROTATION Rotation)
{
	THIS_SWAPCHAIN->Rotation = Rotation;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetRotation(IDXGISwapChain4 *This, DXGI_MODE_ROTATION *Rotation)
{
	if (Rotation == NULL) return E_INVALIDARG;
	*Rotation = THIS_SWAPCHAIN->Rotation;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetSourceSize(IDXGISwapChain4 *This, UINT Width, UINT Height)
{
	return DXGI_ERROR_INVALID_CALL;
}

static HRESULT STDMETHODCALLTYPE Sc_GetSourceSize(IDXGISwapChain4 *This, UINT *Width, UINT *Height)
{
	if (Width) *Width = THIS_SWAPCHAIN->Desc.Width;
	if (Height) *Height = THIS_SWAPCHAIN->Desc.Height;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetMaximumFrameLatency(IDXGISwapChain4 *This, UINT Latency)
{
	THIS_SWAPCHAIN->MaximumLatency = Latency;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_GetMaximumFrameLatency(IDXGISwapChain4 *This, UINT *Latency)
{
	if (Latency == NULL) return E_INVALIDARG;
	*Latency = THIS_SWAPCHAIN->MaximumLatency;
	return S_OK;
}

static HANDLE STDMETHODCALLTYPE Sc_GetFrameLatencyWaitableObject(IDXGISwapChain4 *This)
{
	HANDLE Duplicate = NULL;

	if (THIS_SWAPCHAIN->Waitable) {
		DuplicateHandle(GetCurrentProcess(), THIS_SWAPCHAIN->Waitable, GetCurrentProcess(), &Duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS);
	}

	return Duplicate;
}

static HRESULT STDMETHODCALLTYPE Sc_SetMatrixTransform(IDXGISwapChain4 *This, const DXGI_MATRIX_3X2_F *Matrix)
{
	return DXGI_ERROR_INVALID_CALL;
}

static HRESULT STDMETHODCALLTYPE Sc_GetMatrixTransform(IDXGISwapChain4 *This, DXGI_MATRIX_3X2_F *Matrix)
{
	return DXGI_ERROR_INVALID_CALL;
}

static UINT STDMETHODCALLTYPE Sc_GetCurrentBackBufferIndex(IDXGISwapChain4 *This)
{
	return THIS_SWAPCHAIN->Current;
}

static HRESULT STDMETHODCALLTYPE Sc_CheckColorSpaceSupport(IDXGISwapChain4 *This, DXGI_COLOR_SPACE_TYPE ColorSpace, UINT *Support)
{
	if (Support == NULL) return E_INVALIDARG;
	*Support = (ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) ? DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT : 0;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_SetColorSpace1(IDXGISwapChain4 *This, DXGI_COLOR_SPACE_TYPE ColorSpace)
{
	if (ColorSpace != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) return E_INVALIDARG;
	THIS_SWAPCHAIN->ColorSpace = ColorSpace;
	return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sc_ResizeBuffers1(
	IDXGISwapChain4 *This, UINT Count, UINT Width, UINT Height, DXGI_FORMAT Format, UINT Flags,
	const UINT *NodeMask, IUnknown *const *Queue)
{
	return Sc_ResizeBuffers(This, Count, Width, Height, Format, Flags);
}

static HRESULT STDMETHODCALLTYPE Sc_SetHDRMetaData(IDXGISwapChain4 *This, DXGI_HDR_METADATA_TYPE Type, UINT Size, void *MetaData)
{
	return (Type == DXGI_HDR_METADATA_TYPE_NONE) ? S_OK : DXGI_ERROR_UNSUPPORTED;
}

static IDXGISwapChain4Vtbl SwapChainVtable = {
	Sc_QueryInterface, Sc_AddRef, Sc_Release,
	Sc_SetPrivateData, Sc_SetPrivateDataInterface, Sc_GetPrivateData, Sc_GetParent,
	Sc_GetDevice,
	Sc_Present, Sc_GetBuffer, Sc_SetFullscreenState, Sc_GetFullscreenState, Sc_GetDesc, Sc_ResizeBuffers,
	Sc_ResizeTarget, Sc_GetContainingOutput, Sc_GetFrameStatistics, Sc_GetLastPresentCount,
	Sc_GetDesc1, Sc_GetFullscreenDesc, Sc_GetHwnd, Sc_GetCoreWindow, Sc_Present1, Sc_IsTemporaryMonoSupported,
	Sc_GetRestrictToOutput, Sc_SetBackgroundColor, Sc_GetBackgroundColor, Sc_SetRotation, Sc_GetRotation,
	Sc_SetSourceSize, Sc_GetSourceSize, Sc_SetMaximumFrameLatency, Sc_GetMaximumFrameLatency,
	Sc_GetFrameLatencyWaitableObject, Sc_SetMatrixTransform, Sc_GetMatrixTransform,
	Sc_GetCurrentBackBufferIndex, Sc_CheckColorSpaceSupport, Sc_SetColorSpace1, Sc_ResizeBuffers1,
	Sc_SetHDRMetaData
};

static ID3D12CommandQueue *KxpAsD3D12Queue(
	IUnknown	*Device)
{
	ID3D12CommandQueue *Queue = NULL;

	if (Device == NULL || FAILED(IUnknown_QueryInterface(Device, &IID_ID3D12CommandQueue, (void **) &Queue))) {
		return NULL;
	}

	return Queue;
}

//
// Takes over the reference to Queue.
//
static HRESULT KxpCreateSwapChain(
	KX_FACTORY					*Factory,
	ID3D12CommandQueue			*Queue,
	HWND						Window,
	const DXGI_SWAP_CHAIN_DESC1	*Desc,
	IDXGISwapChain1				**Out)
{
	KX_SWAPCHAIN *Sc;
	HRESULT Result;

	*Out = NULL;

	if (Desc == NULL || Desc->BufferCount == 0 || Desc->BufferCount > KEX_MAX_BUFFERS || Window == NULL) {
		IUnknown_Release((IUnknown *) Queue);
		return DXGI_ERROR_INVALID_CALL;
	}

	Sc = (KX_SWAPCHAIN *) HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Sc));

	if (Sc == NULL) {
		IUnknown_Release((IUnknown *) Queue);
		return E_OUTOFMEMORY;
	}

	Sc->lpVtbl = &SwapChainVtable;
	Sc->References = 1;
	Sc->Factory = Factory;
	IDXGIFactory6_AddRef((IDXGIFactory6 *) Factory);
	Sc->Queue = Queue;
	Sc->Window = Window;
	Sc->Desc = *Desc;
	Sc->MaximumLatency = 3;
	Sc->ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

	Result = ID3D12CommandQueue_GetDevice(Queue, &IID_ID3D12Device, (void **) &Sc->Device);

	if (SUCCEEDED(Result)) {
#ifdef KEX_WINE_VKD3D
		Sc->Wine = KxWineOwnsDevice(Sc->Device);
		if (!Sc->Wine)
#endif
		Result = ID3D12CommandQueue_QueryInterface(Queue, &IID_D3D12CommandQueueDownlevel, &Sc->Downlevel);
	}

	if (SUCCEEDED(Result)) {
		if (Sc->Downlevel)
			Sc->DownlevelPresent = (PDOWNLEVEL_PRESENT) (*(void ***) Sc->Downlevel)[3];
		Result = ID3D12Device_CreateFence(Sc->Device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **) &Sc->Fence);
	}

	if (SUCCEEDED(Result)) {
		Sc->FenceEvent = CreateEventW(NULL, FALSE, FALSE, NULL);

		if (Desc->Flags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) {
			Sc->Waitable = CreateEventW(NULL, FALSE, TRUE, NULL);
		}

		Result = (Sc->FenceEvent != NULL) ? Sc_CreateBuffers(Sc) : E_OUTOFMEMORY;
	}

	if (FAILED(Result)) {
		// Sc_Release needs the fence for waiting.
		if (Sc->Fence != NULL && Sc->FenceEvent != NULL) {
			Sc_Release((IDXGISwapChain4 *) Sc);
		} else {
			if (Sc->Waitable) CloseHandle(Sc->Waitable);
			RELEASE(Sc->Fence);
			RELEASE(Sc->Downlevel);
			RELEASE(Sc->Queue);
			RELEASE(Sc->Device);
			IDXGIFactory6_Release((IDXGIFactory6 *) Factory);
			HeapFree(GetProcessHeap(), 0, Sc);
		}

		return Result;
	}

	*Out = (IDXGISwapChain1 *) Sc;
	return S_OK;
}

// --------------------------------------------------------------------- factory

static HRESULT STDMETHODCALLTYPE F_QueryInterface(IDXGIFactory6 *This, REFIID Iid, void **Object)
{
	if (Object == NULL) {
		return E_POINTER;
	}

	if (IsEqualIID(Iid, &IID_IUnknown) || IsEqualIID(Iid, &IID_IDXGIObject) || IsEqualIID(Iid, &IID_IDXGIFactory) ||
		IsEqualIID(Iid, &IID_IDXGIFactory1) || IsEqualIID(Iid, &IID_IDXGIFactory2) || IsEqualIID(Iid, &IID_IDXGIFactory3) ||
		IsEqualIID(Iid, &IID_IDXGIFactory4) || IsEqualIID(Iid, &IID_IDXGIFactory5) || IsEqualIID(Iid, &IID_KxFactory6)) {

		InterlockedIncrement(&THIS_FACTORY->References);
		*Object = This;
		return S_OK;
	}

	*Object = NULL;
	return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE F_AddRef(IDXGIFactory6 *This)
{
	return (ULONG) InterlockedIncrement(&THIS_FACTORY->References);
}

static ULONG STDMETHODCALLTYPE F_Release(IDXGIFactory6 *This)
{
	ULONG Remaining = (ULONG) InterlockedDecrement(&THIS_FACTORY->References);

	if (Remaining == 0) {
		IDXGIFactory2_Release(THIS_FACTORY->Real);
		HeapFree(GetProcessHeap(), 0, This);
	}

	return Remaining;
}

static HRESULT STDMETHODCALLTYPE F_SetPrivateData(IDXGIFactory6 *This, REFGUID Name, UINT Size, const void *Data)
{
	return IDXGIFactory2_SetPrivateData(THIS_FACTORY->Real, Name, Size, Data);
}

static HRESULT STDMETHODCALLTYPE F_SetPrivateDataInterface(IDXGIFactory6 *This, REFGUID Name, const IUnknown *Unknown)
{
	return IDXGIFactory2_SetPrivateDataInterface(THIS_FACTORY->Real, Name, Unknown);
}

static HRESULT STDMETHODCALLTYPE F_GetPrivateData(IDXGIFactory6 *This, REFGUID Name, UINT *Size, void *Data)
{
	return IDXGIFactory2_GetPrivateData(THIS_FACTORY->Real, Name, Size, Data);
}

static HRESULT STDMETHODCALLTYPE F_GetParent(IDXGIFactory6 *This, REFIID Iid, void **Parent)
{
	return IDXGIFactory2_GetParent(THIS_FACTORY->Real, Iid, Parent);
}

static HRESULT STDMETHODCALLTYPE F_EnumAdapters(IDXGIFactory6 *This, UINT Index, IDXGIAdapter **Adapter)
{
	return IDXGIFactory2_EnumAdapters(THIS_FACTORY->Real, Index, Adapter);
}

static HRESULT STDMETHODCALLTYPE F_MakeWindowAssociation(IDXGIFactory6 *This, HWND Window, UINT Flags)
{
	return IDXGIFactory2_MakeWindowAssociation(THIS_FACTORY->Real, Window, Flags);
}

static HRESULT STDMETHODCALLTYPE F_GetWindowAssociation(IDXGIFactory6 *This, HWND *Window)
{
	return IDXGIFactory2_GetWindowAssociation(THIS_FACTORY->Real, Window);
}

static HRESULT STDMETHODCALLTYPE F_CreateSwapChain(IDXGIFactory6 *This, IUnknown *Device, DXGI_SWAP_CHAIN_DESC *Desc, IDXGISwapChain **SwapChain)
{
	ID3D12CommandQueue *Queue = KxpAsD3D12Queue(Device);
	DXGI_SWAP_CHAIN_DESC1 Desc1;

	if (Queue == NULL) {
		return IDXGIFactory2_CreateSwapChain(THIS_FACTORY->Real, Device, Desc, SwapChain);
	}

	if (Desc == NULL || SwapChain == NULL) {
		IUnknown_Release((IUnknown *) Queue);
		return DXGI_ERROR_INVALID_CALL;
	}

	ZeroMemory(&Desc1, sizeof(Desc1));
	Desc1.Width = Desc->BufferDesc.Width;
	Desc1.Height = Desc->BufferDesc.Height;
	Desc1.Format = Desc->BufferDesc.Format;
	Desc1.SampleDesc = Desc->SampleDesc;
	Desc1.BufferUsage = Desc->BufferUsage;
	Desc1.BufferCount = Desc->BufferCount;
	Desc1.SwapEffect = Desc->SwapEffect;
	Desc1.Flags = Desc->Flags;

	return KxpCreateSwapChain(THIS_FACTORY, Queue, Desc->OutputWindow, &Desc1, (IDXGISwapChain1 **) SwapChain);
}

static HRESULT STDMETHODCALLTYPE F_CreateSoftwareAdapter(IDXGIFactory6 *This, HMODULE Module, IDXGIAdapter **Adapter)
{
	return IDXGIFactory2_CreateSoftwareAdapter(THIS_FACTORY->Real, Module, Adapter);
}

static HRESULT STDMETHODCALLTYPE F_EnumAdapters1(IDXGIFactory6 *This, UINT Index, IDXGIAdapter1 **Adapter)
{
	return IDXGIFactory2_EnumAdapters1(THIS_FACTORY->Real, Index, Adapter);
}

static BOOL STDMETHODCALLTYPE F_IsCurrent(IDXGIFactory6 *This)
{
	return IDXGIFactory2_IsCurrent(THIS_FACTORY->Real);
}

static BOOL STDMETHODCALLTYPE F_IsWindowedStereoEnabled(IDXGIFactory6 *This)
{
	return IDXGIFactory2_IsWindowedStereoEnabled(THIS_FACTORY->Real);
}

static HRESULT STDMETHODCALLTYPE F_CreateSwapChainForHwnd(
	IDXGIFactory6 *This, IUnknown *Device, HWND Window, const DXGI_SWAP_CHAIN_DESC1 *Desc,
	const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *Fullscreen, IDXGIOutput *Restrict, IDXGISwapChain1 **SwapChain)
{
	ID3D12CommandQueue *Queue = KxpAsD3D12Queue(Device);

	if (Queue == NULL) {
		return IDXGIFactory2_CreateSwapChainForHwnd(THIS_FACTORY->Real, Device, Window, Desc, Fullscreen, Restrict, SwapChain);
	}

	if (SwapChain == NULL) {
		IUnknown_Release((IUnknown *) Queue);
		return DXGI_ERROR_INVALID_CALL;
	}

	return KxpCreateSwapChain(THIS_FACTORY, Queue, Window, Desc, SwapChain);
}

static HRESULT STDMETHODCALLTYPE F_CreateSwapChainForCoreWindow(
	IDXGIFactory6 *This, IUnknown *Device, IUnknown *Window, const DXGI_SWAP_CHAIN_DESC1 *Desc,
	IDXGIOutput *Restrict, IDXGISwapChain1 **SwapChain)
{
	return IDXGIFactory2_CreateSwapChainForCoreWindow(THIS_FACTORY->Real, Device, Window, Desc, Restrict, SwapChain);
}

static HRESULT STDMETHODCALLTYPE F_GetSharedResourceAdapterLuid(IDXGIFactory6 *This, HANDLE Resource, LUID *Luid)
{
	return IDXGIFactory2_GetSharedResourceAdapterLuid(THIS_FACTORY->Real, Resource, Luid);
}

static HRESULT STDMETHODCALLTYPE F_RegisterStereoStatusWindow(IDXGIFactory6 *This, HWND Window, UINT Message, DWORD *Cookie)
{
	return IDXGIFactory2_RegisterStereoStatusWindow(THIS_FACTORY->Real, Window, Message, Cookie);
}

static HRESULT STDMETHODCALLTYPE F_RegisterStereoStatusEvent(IDXGIFactory6 *This, HANDLE Event, DWORD *Cookie)
{
	return IDXGIFactory2_RegisterStereoStatusEvent(THIS_FACTORY->Real, Event, Cookie);
}

static void STDMETHODCALLTYPE F_UnregisterStereoStatus(IDXGIFactory6 *This, DWORD Cookie)
{
	IDXGIFactory2_UnregisterStereoStatus(THIS_FACTORY->Real, Cookie);
}

static HRESULT STDMETHODCALLTYPE F_RegisterOcclusionStatusWindow(IDXGIFactory6 *This, HWND Window, UINT Message, DWORD *Cookie)
{
	return IDXGIFactory2_RegisterOcclusionStatusWindow(THIS_FACTORY->Real, Window, Message, Cookie);
}

static HRESULT STDMETHODCALLTYPE F_RegisterOcclusionStatusEvent(IDXGIFactory6 *This, HANDLE Event, DWORD *Cookie)
{
	return IDXGIFactory2_RegisterOcclusionStatusEvent(THIS_FACTORY->Real, Event, Cookie);
}

static void STDMETHODCALLTYPE F_UnregisterOcclusionStatus(IDXGIFactory6 *This, DWORD Cookie)
{
	IDXGIFactory2_UnregisterOcclusionStatus(THIS_FACTORY->Real, Cookie);
}

static HRESULT STDMETHODCALLTYPE F_CreateSwapChainForComposition(
	IDXGIFactory6 *This, IUnknown *Device, const DXGI_SWAP_CHAIN_DESC1 *Desc, IDXGIOutput *Restrict, IDXGISwapChain1 **SwapChain)
{
	return IDXGIFactory2_CreateSwapChainForComposition(THIS_FACTORY->Real, Device, Desc, Restrict, SwapChain);
}

static UINT STDMETHODCALLTYPE F_GetCreationFlags(IDXGIFactory6 *This)
{
	return 0;
}

static HRESULT STDMETHODCALLTYPE F_EnumAdapterByLuid(IDXGIFactory6 *This, LUID Luid, REFIID Iid, void **Object)
{
	IDXGIAdapter1 *Adapter;
	UINT Index;

	if (Object == NULL) {
		return E_POINTER;
	}

	*Object = NULL;

	for (Index = 0; IDXGIFactory2_EnumAdapters1(THIS_FACTORY->Real, Index, &Adapter) == S_OK; ++Index) {
		DXGI_ADAPTER_DESC1 Desc;

		if (SUCCEEDED(IDXGIAdapter1_GetDesc1(Adapter, &Desc)) &&
			Desc.AdapterLuid.LowPart == Luid.LowPart && Desc.AdapterLuid.HighPart == Luid.HighPart) {

			HRESULT Result = IDXGIAdapter1_QueryInterface(Adapter, Iid, Object);

			IDXGIAdapter1_Release(Adapter);
			return Result;
		}

		IDXGIAdapter1_Release(Adapter);
	}

	return DXGI_ERROR_NOT_FOUND;
}

static HRESULT STDMETHODCALLTYPE F_EnumWarpAdapter(IDXGIFactory6 *This, REFIID Iid, void **Object)
{
	if (Object) *Object = NULL;
	return DXGI_ERROR_NOT_FOUND;
}

static HRESULT STDMETHODCALLTYPE F_CheckFeatureSupport(IDXGIFactory6 *This, DXGI_FEATURE Feature, void *Data, UINT Size)
{
	if (Feature == DXGI_FEATURE_PRESENT_ALLOW_TEARING && Data != NULL && Size == sizeof(BOOL)) {
		*(BOOL *) Data = FALSE;
		return S_OK;
	}

	return E_INVALIDARG;
}

//
// On a laptop the first adapter is the integrated one, so "high performance"
// means the adapters with the most memory of their own first.
//
static HRESULT STDMETHODCALLTYPE F_EnumAdapterByGpuPreference(
	IDXGIFactory6 *This, UINT Index, DXGI_GPU_PREFERENCE Preference, REFIID Iid, void **Object)
{
	IDXGIAdapter1 *Adapters[16];
	SIZE_T Memory[16];
	UINT Count;
	UINT Outer;
	HRESULT Result;

	if (Object == NULL) {
		return E_POINTER;
	}

	*Object = NULL;

	for (Count = 0; Count < ARRAYSIZE(Adapters); ++Count) {
		DXGI_ADAPTER_DESC1 Desc;

		if (IDXGIFactory2_EnumAdapters1(THIS_FACTORY->Real, Count, &Adapters[Count]) != S_OK) {
			break;
		}

		Memory[Count] = SUCCEEDED(IDXGIAdapter1_GetDesc1(Adapters[Count], &Desc)) ? Desc.DedicatedVideoMemory : 0;
	}

	if (Preference == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE) {
		for (Outer = 1; Outer < Count; ++Outer) {
			UINT Inner;

			for (Inner = Outer; Inner > 0 && Memory[Inner] > Memory[Inner - 1]; --Inner) {
				IDXGIAdapter1 *Adapter = Adapters[Inner];
				SIZE_T Size = Memory[Inner];

				Adapters[Inner] = Adapters[Inner - 1];
				Memory[Inner] = Memory[Inner - 1];
				Adapters[Inner - 1] = Adapter;
				Memory[Inner - 1] = Size;
			}
		}
	}

	Result = (Index < Count) ? IDXGIAdapter1_QueryInterface(Adapters[Index], Iid, Object) : DXGI_ERROR_NOT_FOUND;

	for (Outer = 0; Outer < Count; ++Outer) {
		IDXGIAdapter1_Release(Adapters[Outer]);
	}

	return Result;
}

static IDXGIFactory6Vtbl FactoryVtable = {
	F_QueryInterface, F_AddRef, F_Release,
	F_SetPrivateData, F_SetPrivateDataInterface, F_GetPrivateData, F_GetParent,
	F_EnumAdapters, F_MakeWindowAssociation, F_GetWindowAssociation, F_CreateSwapChain, F_CreateSoftwareAdapter,
	F_EnumAdapters1, F_IsCurrent,
	F_IsWindowedStereoEnabled, F_CreateSwapChainForHwnd, F_CreateSwapChainForCoreWindow, F_GetSharedResourceAdapterLuid,
	F_RegisterStereoStatusWindow, F_RegisterStereoStatusEvent, F_UnregisterStereoStatus,
	F_RegisterOcclusionStatusWindow, F_RegisterOcclusionStatusEvent, F_UnregisterOcclusionStatus,
	F_CreateSwapChainForComposition,
	F_GetCreationFlags,
	F_EnumAdapterByLuid, F_EnumWarpAdapter,
	F_CheckFeatureSupport,
	F_EnumAdapterByGpuPreference
};

HRESULT WINAPI Wrap12_CreateDXGIFactory1(
	REFIID	Iid,
	void	**Factory)
{
	KX_FACTORY *Wrapper;
	IDXGIFactory2 *Real;
	HRESULT Result;

	if (Factory == NULL) {
		return E_INVALIDARG;
	}

	*Factory = NULL;

	// KxDx is not rewritten by KxDll, so this is the real dxgi.dll.
	Result = CreateDXGIFactory1(&IID_IDXGIFactory2, (void **) &Real);

	if (FAILED(Result)) {
		return Result;
	}

	Wrapper = (KX_FACTORY *) HeapAlloc(GetProcessHeap(), 0, sizeof(*Wrapper));

	if (Wrapper == NULL) {
		IDXGIFactory2_Release(Real);
		return E_OUTOFMEMORY;
	}

	Wrapper->lpVtbl = &FactoryVtable;
	Wrapper->References = 1;
	Wrapper->Real = Real;

	Result = F_QueryInterface((IDXGIFactory6 *) Wrapper, Iid, Factory);
	F_Release((IDXGIFactory6 *) Wrapper);
	return Result;
}

#endif
