///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dxgiext.cpp
//
// Abstract:
//
//     IDXGIFactory4 to 7 and IDXGIAdapter3 and 4, which Windows 8.1 does not have.
//
//     They are small objects in front of the real factory or adapter. Extending
//     the vtable of the real object is not possible: DXGI has methods of its own
//     right after the standard ones, in the slots the new interfaces would need.
//
//     The real objects answer QueryInterface for the new interfaces with such an
//     object, so a program gets one however it came by the factory or adapter. A
//     program which does not ask for the new interfaces gets the real object as
//     before. Everything else a proxy is asked for goes to the real object, and
//     Windows gets to the real one that way if a proxy is passed to it.
//
//     With "Enable D3D12On7" this stays out of the way: dxgi12.c has its own objects.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <dxgi1_6.h>
#include <d3d11.h>
#include <new>
#include <KexApi.h>

// Asks a proxy for the real object. No real object knows this interface.
static const GUID IID_KxRealObject = { 0x7b3f4a10, 0x5c2d, 0x4e8a, { 0x9b, 0x61, 0x2f, 0x7a, 0x10, 0xd4, 0xc8, 0x35 } };

typedef HRESULT (STDMETHODCALLTYPE *PFN_QUERY_INTERFACE) (IUnknown *, REFIID, void **);

static PFN_QUERY_INTERFACE g_RealFactoryQueryInterface;
static PFN_QUERY_INTERFACE g_RealAdapterQueryInterface;

#define MAX_ADAPTERS 16

static BOOL IsNewFactoryInterface(REFIID Iid)
{
	return Iid == __uuidof(IDXGIFactory4) || Iid == __uuidof(IDXGIFactory5) ||
		   Iid == __uuidof(IDXGIFactory6) || Iid == __uuidof(IDXGIFactory7);
}

static BOOL IsNewAdapterInterface(REFIID Iid)
{
	return Iid == __uuidof(IDXGIAdapter3) || Iid == __uuidof(IDXGIAdapter4);
}

class CAdapterProxy : public IDXGIAdapter4
{
	LONG Refs;
	IDXGIAdapter2 *Real;

	explicit CAdapterProxy(IDXGIAdapter2 *RealAdapter) : Refs(1), Real(RealAdapter) {}

public:
	static HRESULT Create(IUnknown *Source, REFIID Iid, void **Out)
	{
		IDXGIAdapter2 *RealAdapter;
		HRESULT Result = g_RealAdapterQueryInterface(Source, __uuidof(IDXGIAdapter2), (void **) &RealAdapter);

		if (FAILED(Result)) {
			*Out = nullptr;
			return Result;
		}

		void *Memory = HeapAlloc(GetProcessHeap(), 0, sizeof(CAdapterProxy));

		if (Memory == nullptr) {
			RealAdapter->Release();
			*Out = nullptr;
			return E_OUTOFMEMORY;
		}

		CAdapterProxy *Proxy = new (Memory) CAdapterProxy(RealAdapter);

		Result = Proxy->QueryInterface(Iid, Out);
		Proxy->Release();
		return Result;
	}

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Iid, void **Out) override
	{
		if (Out == nullptr) {
			return E_POINTER;
		}

		if (Iid == IID_KxRealObject) {
			Real->AddRef();
			*Out = Real;
			return S_OK;
		}

		if (Iid == __uuidof(IDXGIObject) || Iid == __uuidof(IDXGIAdapter) || Iid == __uuidof(IDXGIAdapter1) ||
			Iid == __uuidof(IDXGIAdapter2) || IsNewAdapterInterface(Iid)) {

			AddRef();
			*Out = static_cast<IDXGIAdapter4 *>(this);
			return S_OK;
		}

		return Real->QueryInterface(Iid, Out);
	}

	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&Refs); }

	ULONG STDMETHODCALLTYPE Release() override
	{
		LONG Remaining = InterlockedDecrement(&Refs);

		if (Remaining == 0) {
			Real->Release();
			HeapFree(GetProcessHeap(), 0, this);
		}

		return Remaining;
	}

	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID Name, UINT Size, const void *Data) override { return Real->SetPrivateData(Name, Size, Data); }
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID Name, const IUnknown *Unknown) override { return Real->SetPrivateDataInterface(Name, Unknown); }
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID Name, UINT *Size, void *Data) override { return Real->GetPrivateData(Name, Size, Data); }
	HRESULT STDMETHODCALLTYPE GetParent(REFIID Iid, void **Parent) override { return Real->GetParent(Iid, Parent); }
	HRESULT STDMETHODCALLTYPE EnumOutputs(UINT Index, IDXGIOutput **Output) override { return Real->EnumOutputs(Index, Output); }
	HRESULT STDMETHODCALLTYPE GetDesc(DXGI_ADAPTER_DESC *Desc) override { return Real->GetDesc(Desc); }
	HRESULT STDMETHODCALLTYPE CheckInterfaceSupport(REFGUID Name, LARGE_INTEGER *Version) override { return Real->CheckInterfaceSupport(Name, Version); }
	HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_ADAPTER_DESC1 *Desc) override { return Real->GetDesc1(Desc); }
	HRESULT STDMETHODCALLTYPE GetDesc2(DXGI_ADAPTER_DESC2 *Desc) override { return Real->GetDesc2(Desc); }

	// Protected content and memory budgets do not exist as such on Windows 8.1.
	HRESULT STDMETHODCALLTYPE RegisterHardwareContentProtectionTeardownStatusEvent(HANDLE, DWORD *) override { return DXGI_ERROR_UNSUPPORTED; }
	void STDMETHODCALLTYPE UnregisterHardwareContentProtectionTeardownStatus(DWORD) override {}

	//
	// There is no budget on Windows 8.1, so the whole of the memory is reported
	// and how much of it is in use is not known.
	//
	HRESULT STDMETHODCALLTYPE QueryVideoMemoryInfo(UINT NodeIndex, DXGI_MEMORY_SEGMENT_GROUP Group, DXGI_QUERY_VIDEO_MEMORY_INFO *Info) override
	{
		DXGI_ADAPTER_DESC Desc;
		HRESULT Result;

		if (Info == nullptr || NodeIndex != 0 ||
			(Group != DXGI_MEMORY_SEGMENT_GROUP_LOCAL && Group != DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL)) {

			return E_INVALIDARG;
		}

		Result = Real->GetDesc(&Desc);

		if (FAILED(Result)) {
			return Result;
		}

		BOOL Dedicated = (Desc.DedicatedVideoMemory != 0);

		ZeroMemory(Info, sizeof(*Info));

		if (Group == DXGI_MEMORY_SEGMENT_GROUP_LOCAL) {
			Info->Budget = Dedicated ? Desc.DedicatedVideoMemory : Desc.SharedSystemMemory;
		} else {
			Info->Budget = Dedicated ? Desc.SharedSystemMemory : 0;
		}

		Info->AvailableForReservation = Info->Budget / 2;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE SetVideoMemoryReservation(UINT, DXGI_MEMORY_SEGMENT_GROUP, UINT64) override { return S_OK; }

	// The budget does not change, so the event is never set.
	HRESULT STDMETHODCALLTYPE RegisterVideoMemoryBudgetChangeNotificationEvent(HANDLE, DWORD *Cookie) override
	{
		if (Cookie == nullptr) {
			return E_INVALIDARG;
		}

		*Cookie = 1;
		return S_OK;
	}

	void STDMETHODCALLTYPE UnregisterVideoMemoryBudgetChangeNotification(DWORD) override {}

	HRESULT STDMETHODCALLTYPE GetDesc3(DXGI_ADAPTER_DESC3 *Desc) override
	{
		DXGI_ADAPTER_DESC2 Old;
		HRESULT Result;

		if (Desc == nullptr) {
			return E_INVALIDARG;
		}

		Result = Real->GetDesc2(&Old);

		if (FAILED(Result)) {
			return Result;
		}

		CopyMemory(Desc->Description, Old.Description, sizeof(Desc->Description));
		Desc->VendorId = Old.VendorId;
		Desc->DeviceId = Old.DeviceId;
		Desc->SubSysId = Old.SubSysId;
		Desc->Revision = Old.Revision;
		Desc->DedicatedVideoMemory = Old.DedicatedVideoMemory;
		Desc->DedicatedSystemMemory = Old.DedicatedSystemMemory;
		Desc->SharedSystemMemory = Old.SharedSystemMemory;
		Desc->AdapterLuid = Old.AdapterLuid;
		Desc->Flags = (DXGI_ADAPTER_FLAG3) Old.Flags;
		Desc->GraphicsPreemptionGranularity = Old.GraphicsPreemptionGranularity;
		Desc->ComputePreemptionGranularity = Old.ComputePreemptionGranularity;
		return S_OK;
	}
};

class CFactoryProxy : public IDXGIFactory7
{
	LONG Refs;
	IDXGIFactory3 *Real;

	explicit CFactoryProxy(IDXGIFactory3 *RealFactory) : Refs(1), Real(RealFactory) {}

public:
	static HRESULT Create(IDXGIFactory3 *RealFactory, REFIID Iid, void **Out)
	{
		void *Memory = HeapAlloc(GetProcessHeap(), 0, sizeof(CFactoryProxy));

		if (Memory == nullptr) {
			*Out = nullptr;
			return E_OUTOFMEMORY;
		}

		RealFactory->AddRef();

		CFactoryProxy *Proxy = new (Memory) CFactoryProxy(RealFactory);
		HRESULT Result = Proxy->QueryInterface(Iid, Out);

		Proxy->Release();
		return Result;
	}

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID Iid, void **Out) override
	{
		if (Out == nullptr) {
			return E_POINTER;
		}

		if (Iid == IID_KxRealObject) {
			Real->AddRef();
			*Out = Real;
			return S_OK;
		}

		if (Iid == __uuidof(IDXGIObject) || Iid == __uuidof(IDXGIFactory) || Iid == __uuidof(IDXGIFactory1) ||
			Iid == __uuidof(IDXGIFactory2) || Iid == __uuidof(IDXGIFactory3) || IsNewFactoryInterface(Iid)) {

			AddRef();
			*Out = static_cast<IDXGIFactory7 *>(this);
			return S_OK;
		}

		return Real->QueryInterface(Iid, Out);
	}

	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&Refs); }

	ULONG STDMETHODCALLTYPE Release() override
	{
		LONG Remaining = InterlockedDecrement(&Refs);

		if (Remaining == 0) {
			Real->Release();
			HeapFree(GetProcessHeap(), 0, this);
		}

		return Remaining;
	}

	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID Name, UINT Size, const void *Data) override { return Real->SetPrivateData(Name, Size, Data); }
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID Name, const IUnknown *Unknown) override { return Real->SetPrivateDataInterface(Name, Unknown); }
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID Name, UINT *Size, void *Data) override { return Real->GetPrivateData(Name, Size, Data); }
	HRESULT STDMETHODCALLTYPE GetParent(REFIID Iid, void **Parent) override { return Real->GetParent(Iid, Parent); }
	HRESULT STDMETHODCALLTYPE EnumAdapters(UINT Index, IDXGIAdapter **Adapter) override { return Real->EnumAdapters(Index, Adapter); }
	HRESULT STDMETHODCALLTYPE MakeWindowAssociation(HWND Window, UINT Flags) override { return Real->MakeWindowAssociation(Window, Flags); }
	HRESULT STDMETHODCALLTYPE GetWindowAssociation(HWND *Window) override { return Real->GetWindowAssociation(Window); }
	HRESULT STDMETHODCALLTYPE CreateSwapChain(IUnknown *Device, DXGI_SWAP_CHAIN_DESC *Desc, IDXGISwapChain **SwapChain) override { return Real->CreateSwapChain(Device, Desc, SwapChain); }
	HRESULT STDMETHODCALLTYPE CreateSoftwareAdapter(HMODULE Module, IDXGIAdapter **Adapter) override { return Real->CreateSoftwareAdapter(Module, Adapter); }
	HRESULT STDMETHODCALLTYPE EnumAdapters1(UINT Index, IDXGIAdapter1 **Adapter) override { return Real->EnumAdapters1(Index, Adapter); }
	BOOL STDMETHODCALLTYPE IsCurrent() override { return Real->IsCurrent(); }
	BOOL STDMETHODCALLTYPE IsWindowedStereoEnabled() override { return Real->IsWindowedStereoEnabled(); }
	HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IUnknown *Device, HWND Window, const DXGI_SWAP_CHAIN_DESC1 *Desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *Fullscreen, IDXGIOutput *Output, IDXGISwapChain1 **SwapChain) override { return Real->CreateSwapChainForHwnd(Device, Window, Desc, Fullscreen, Output, SwapChain); }
	HRESULT STDMETHODCALLTYPE CreateSwapChainForCoreWindow(IUnknown *Device, IUnknown *Window, const DXGI_SWAP_CHAIN_DESC1 *Desc, IDXGIOutput *Output, IDXGISwapChain1 **SwapChain) override { return Real->CreateSwapChainForCoreWindow(Device, Window, Desc, Output, SwapChain); }
	HRESULT STDMETHODCALLTYPE GetSharedResourceAdapterLuid(HANDLE Resource, LUID *Luid) override { return Real->GetSharedResourceAdapterLuid(Resource, Luid); }
	HRESULT STDMETHODCALLTYPE RegisterStereoStatusWindow(HWND Window, UINT Message, DWORD *Cookie) override { return Real->RegisterStereoStatusWindow(Window, Message, Cookie); }
	HRESULT STDMETHODCALLTYPE RegisterStereoStatusEvent(HANDLE Event, DWORD *Cookie) override { return Real->RegisterStereoStatusEvent(Event, Cookie); }
	void STDMETHODCALLTYPE UnregisterStereoStatus(DWORD Cookie) override { Real->UnregisterStereoStatus(Cookie); }
	HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusWindow(HWND Window, UINT Message, DWORD *Cookie) override { return Real->RegisterOcclusionStatusWindow(Window, Message, Cookie); }
	HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusEvent(HANDLE Event, DWORD *Cookie) override { return Real->RegisterOcclusionStatusEvent(Event, Cookie); }
	void STDMETHODCALLTYPE UnregisterOcclusionStatus(DWORD Cookie) override { Real->UnregisterOcclusionStatus(Cookie); }
	HRESULT STDMETHODCALLTYPE CreateSwapChainForComposition(IUnknown *Device, const DXGI_SWAP_CHAIN_DESC1 *Desc, IDXGIOutput *Output, IDXGISwapChain1 **SwapChain) override { return Real->CreateSwapChainForComposition(Device, Desc, Output, SwapChain); }
	UINT STDMETHODCALLTYPE GetCreationFlags() override { return Real->GetCreationFlags(); }

	HRESULT STDMETHODCALLTYPE EnumAdapterByLuid(LUID Luid, REFIID Iid, void **Adapter) override
	{
		IDXGIAdapter1 *Current;

		if (Adapter == nullptr) {
			return E_INVALIDARG;
		}

		for (UINT Index = 0; Real->EnumAdapters1(Index, &Current) == S_OK; ++Index) {
			DXGI_ADAPTER_DESC1 Desc;
			BOOL Found = SUCCEEDED(Current->GetDesc1(&Desc)) &&
						 Desc.AdapterLuid.LowPart == Luid.LowPart &&
						 Desc.AdapterLuid.HighPart == Luid.HighPart;

			if (Found) {
				HRESULT Result = Current->QueryInterface(Iid, Adapter);

				Current->Release();
				return Result;
			}

			Current->Release();
		}

		*Adapter = nullptr;
		return DXGI_ERROR_NOT_FOUND;
	}

	HRESULT STDMETHODCALLTYPE EnumWarpAdapter(REFIID Iid, void **Adapter) override
	{
		ID3D11Device *Device;
		IDXGIDevice *DxgiDevice;
		IDXGIAdapter *Warp;
		HRESULT Result;

		if (Adapter == nullptr) {
			return E_INVALIDARG;
		}

		*Adapter = nullptr;

		Result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &Device, nullptr, nullptr);

		if (FAILED(Result)) {
			return Result;
		}

		Result = Device->QueryInterface(__uuidof(IDXGIDevice), (void **) &DxgiDevice);
		Device->Release();

		if (FAILED(Result)) {
			return Result;
		}

		Result = DxgiDevice->GetAdapter(&Warp);
		DxgiDevice->Release();

		if (FAILED(Result)) {
			return Result;
		}

		Result = Warp->QueryInterface(Iid, Adapter);
		Warp->Release();
		return Result;
	}

	// Tearing needs a newer flip model. Everything else is not a known feature.
	HRESULT STDMETHODCALLTYPE CheckFeatureSupport(DXGI_FEATURE Feature, void *Data, UINT Size) override
	{
		if (Feature != DXGI_FEATURE_PRESENT_ALLOW_TEARING || Data == nullptr || Size != sizeof(BOOL)) {
			return E_INVALIDARG;
		}

		*(BOOL *) Data = FALSE;
		return S_OK;
	}

	//
	// How much memory of its own an adapter has decides between a separate and an
	// integrated video card: an order of the adapters which is good enough here.
	//
	HRESULT STDMETHODCALLTYPE EnumAdapterByGpuPreference(UINT Index, DXGI_GPU_PREFERENCE Preference, REFIID Iid, void **Adapter) override
	{
		SIZE_T Memory[MAX_ADAPTERS];
		UINT Order[MAX_ADAPTERS];
		UINT Count = 0;
		IDXGIAdapter1 *Current;
		HRESULT Result;

		if (Adapter == nullptr) {
			return E_INVALIDARG;
		}

		*Adapter = nullptr;

		if (Preference != DXGI_GPU_PREFERENCE_UNSPECIFIED &&
			Preference != DXGI_GPU_PREFERENCE_MINIMUM_POWER &&
			Preference != DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE) {

			return E_INVALIDARG;
		}

		while (Count < MAX_ADAPTERS && Real->EnumAdapters1(Count, &Current) == S_OK) {
			DXGI_ADAPTER_DESC1 Desc;

			Memory[Count] = SUCCEEDED(Current->GetDesc1(&Desc)) ? Desc.DedicatedVideoMemory : 0;
			Order[Count] = Count;
			++Count;
			Current->Release();
		}

		if (Index >= Count) {
			return DXGI_ERROR_NOT_FOUND;
		}

		if (Preference != DXGI_GPU_PREFERENCE_UNSPECIFIED) {
			for (UINT Sorted = 1; Sorted < Count; ++Sorted) {
				UINT Value = Order[Sorted];
				UINT Place = Sorted;

				while (Place > 0 && (Preference == DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE
										? Memory[Order[Place - 1]] < Memory[Value]
										: Memory[Order[Place - 1]] > Memory[Value])) {

					Order[Place] = Order[Place - 1];
					--Place;
				}

				Order[Place] = Value;
			}
		}

		Result = Real->EnumAdapters1(Order[Index], &Current);

		if (FAILED(Result)) {
			return Result;
		}

		Result = Current->QueryInterface(Iid, Adapter);
		Current->Release();
		return Result;
	}

	// Adapters do not come and go here in any way a program has to know about.
	HRESULT STDMETHODCALLTYPE RegisterAdaptersChangedEvent(HANDLE, DWORD *Cookie) override
	{
		if (Cookie == nullptr) {
			return E_INVALIDARG;
		}

		*Cookie = 1;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE UnregisterAdaptersChangedEvent(DWORD) override { return S_OK; }
};

static HRESULT STDMETHODCALLTYPE Hooked_FactoryQueryInterface(IUnknown *This, REFIID Iid, void **Out)
{
	if (Out != nullptr && IsNewFactoryInterface(Iid) && !KexIsD3D12On7Enabled()) {
		IDXGIFactory3 *Real;
		HRESULT Result = g_RealFactoryQueryInterface(This, __uuidof(IDXGIFactory3), (void **) &Real);

		if (FAILED(Result)) {
			*Out = nullptr;
			return Result;
		}

		Result = CFactoryProxy::Create(Real, Iid, Out);
		Real->Release();
		return Result;
	}

	return g_RealFactoryQueryInterface(This, Iid, Out);
}

static HRESULT STDMETHODCALLTYPE Hooked_AdapterQueryInterface(IUnknown *This, REFIID Iid, void **Out)
{
	if (Out != nullptr && IsNewAdapterInterface(Iid) && !KexIsD3D12On7Enabled()) {
		return CAdapterProxy::Create(This, Iid, Out);
	}

	return g_RealAdapterQueryInterface(This, Iid, Out);
}

static BOOL PatchQueryInterface(void **Vtable, void *Hook, PFN_QUERY_INTERFACE *Original)
{
	DWORD OldProtect;

	if (!VirtualProtect(Vtable, sizeof(void *), PAGE_READWRITE, &OldProtect)) {
		return FALSE;
	}

	*Original = (PFN_QUERY_INTERFACE) Vtable[0];
	Vtable[0] = Hook;
	VirtualProtect(Vtable, sizeof(void *), OldProtect, &OldProtect);
	return TRUE;
}

//
// Called once, with a real factory, from where the other methods are replaced.
//
extern "C" VOID KxDxInstallInterfaceHooks(
	IN	IDXGIFactory2	*Factory)
{
	IDXGIAdapter1 *Adapter;

	PatchQueryInterface(*(void ***) Factory, (void *) Hooked_FactoryQueryInterface, &g_RealFactoryQueryInterface);

	if (Factory->EnumAdapters1(0, &Adapter) == S_OK) {
		PatchQueryInterface(*(void ***) Adapter, (void *) Hooked_AdapterQueryInterface, &g_RealAdapterQueryInterface);
		Adapter->Release();
	}
}

extern "C" BOOL KxDxIsNewFactoryInterface(
	IN	REFIID	Iid)
{
	return IsNewFactoryInterface(Iid) && g_RealFactoryQueryInterface != nullptr && !KexIsD3D12On7Enabled();
}

//
// The real adapter behind what a program passes to D3D11. Held is to be released
// afterwards, and is null if the program passed a real one.
//
extern "C" IDXGIAdapter *KxDxRealAdapter(
	IN	IDXGIAdapter	*Adapter OPTIONAL,
	OUT	IDXGIAdapter	**Held)
{
	*Held = nullptr;

	if (Adapter != nullptr && SUCCEEDED(Adapter->QueryInterface(IID_KxRealObject, (void **) Held))) {
		return *Held;
	}

	return Adapter;
}
