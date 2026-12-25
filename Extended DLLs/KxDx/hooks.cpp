#include "d2ex.h"

//
// Native Direct2D objects are taught the new interfaces by patching slots of their
// vtables. Every object of a class shares its vtable, so each slot is patched once,
// and one hook serves all the vtables it was put into: the table below tells it
// which native method it replaced there.
//

enum PATCH_KIND {
	KIND_RENDER_TARGET,		// any render target or device context: answers ID2D1DeviceContext2
	KIND_DEVICE,			// ID2D1Device: answers ID2D1Device2
	KIND_FACTORY,			// ID2D1Factory: answers ID2D1Factory3
	KIND_OTHER
};

struct PATCH {
	void**		Vtbl;
	UINT		Slot;
	PATCH_KIND	Kind;
	void*		Original;
};

#define MAX_PATCHES 128

static SRWLOCK PatchLock = SRWLOCK_INIT;
static PATCH Patches[MAX_PATCHES];
static UINT PatchCount;

static PATCH* FindPatch(void** Vtbl, UINT Slot)
{
	UINT Index;

	for (Index = 0; Index < PatchCount; Index++) {
		if (Patches[Index].Vtbl == Vtbl && Patches[Index].Slot == Slot)
			return &Patches[Index];
	}

	return NULL;
}

// The patched vtables belong to d2d1.dll, which can outlive this DLL: a plugin that
// imports d2d1 through KxDx may be unloaded while something else keeps d2d1 loaded.
// So once a hook is in place this DLL has to stay. Called with PatchLock held.
static BOOL PinThisModule()
{
	static BOOL Pinned;
	HMODULE Module;

	if (!Pinned) {
		Pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
									(LPCWSTR)PinThisModule, &Module);
	}

	return Pinned;
}

// Returns TRUE if the slot was patched by this call
static BOOL PatchSlot(void* Object, UINT Slot, void* Hook, PATCH_KIND Kind)
{
	void** Vtbl = *(void***)Object;
	DWORD OldProtect;
	BOOL Patched = FALSE;

	AcquireSRWLockExclusive(&PatchLock);

	if (!FindPatch(Vtbl, Slot) && PatchCount < MAX_PATCHES && PinThisModule() &&
		VirtualProtect(&Vtbl[Slot], sizeof(void*), PAGE_READWRITE, &OldProtect)) {

		// The entry is complete before the hook can run
		Patches[PatchCount].Vtbl = Vtbl;
		Patches[PatchCount].Slot = Slot;
		Patches[PatchCount].Kind = Kind;
		Patches[PatchCount].Original = Vtbl[Slot];
		PatchCount++;

		InterlockedExchangePointer(&Vtbl[Slot], Hook);
		VirtualProtect(&Vtbl[Slot], sizeof(void*), OldProtect, &OldProtect);
		Patched = TRUE;
	}

	ReleaseSRWLockExclusive(&PatchLock);
	return Patched;
}

static BOOL GetPatch(void* Object, UINT Slot, PATCH* Patch)
{
	PATCH* Found;

	AcquireSRWLockShared(&PatchLock);

	Found = FindPatch(*(void***)Object, Slot);
	if (Found)
		*Patch = *Found;

	ReleaseSRWLockShared(&PatchLock);
	return Found != NULL;
}

void* GetOriginalMethod(void* Object, UINT Slot)
{
	PATCH Patch;

	// A hook only runs from a vtable it was put into, so the entry is always there
	if (!GetPatch(Object, Slot, &Patch))
		__fastfail(FAST_FAIL_INVALID_ARG);

	return Patch.Original;
}

#define ORIGINAL(Hook, Object, Slot) ((decltype(&Hook))GetOriginalMethod(Object, Slot))

//
// QueryInterface and Release
//

static HRESULT STDMETHODCALLTYPE Hooked_QueryInterface(IUnknown* This, REFIID riid, void** ppv)
{
	HRESULT (STDMETHODCALLTYPE* Original)(IUnknown*, REFIID, void**);
	IUnknown* Native = NULL;
	HRESULT Result;
	PATCH Patch;

	if (!GetPatch(This, SLOT_QUERY_INTERFACE, &Patch))
		__fastfail(FAST_FAIL_INVALID_ARG);

	Original = (decltype(Original))Patch.Original;

	if (ppv && Patch.Kind == KIND_RENDER_TARGET && IsEqualIID(riid, __uuidof(ID2D1DeviceContext2))) {
		Result = Original(This, __uuidof(ID2D1DeviceContext), (void**)&Native);
		if (SUCCEEDED(Result)) {
			Result = GetDeviceContext2Proxy((ID2D1DeviceContext*)Native, ppv);
			Native->Release();
		}
		else {
			*ppv = NULL;
		}
		return Result;
	}

	if (ppv && Patch.Kind == KIND_DEVICE && IsEqualIID(riid, __uuidof(ID2D1Device2))) {
		Result = Original(This, __uuidof(ID2D1Device), (void**)&Native);
		if (SUCCEEDED(Result)) {
			Result = GetDevice2Proxy((ID2D1Device*)Native, ppv);
			Native->Release();
		}
		else {
			*ppv = NULL;
		}
		return Result;
	}

	if (ppv && Patch.Kind == KIND_FACTORY && IsEqualIID(riid, __uuidof(ID2D1Factory3))) {
		Result = Original(This, __uuidof(ID2D1Factory2), (void**)&Native);
		if (SUCCEEDED(Result)) {
			Result = GetFactory3Proxy((ID2D1Factory2*)Native, ppv);
			Native->Release();
		}
		else {
			*ppv = NULL;
		}
		return Result;
	}

	return Original(This, riid, ppv);
}

static ULONG STDMETHODCALLTYPE Hooked_DeviceRelease(IUnknown* This)
{
	ULONG RefCount = ORIGINAL(Hooked_DeviceRelease, This, SLOT_RELEASE)(This);

	// Only the address is left: drop what was remembered about it
	if (RefCount == 0)
		ForgetDxgiDevice(This);

	return RefCount;
}

//
// ID2D1Factory .. ID2D1Factory2: catch every render target and device as it is created
//

static HRESULT STDMETHODCALLTYPE Hooked_CreateWicBitmapRenderTarget(ID2D1Factory* This, IWICBitmap* Target, const D2D1_RENDER_TARGET_PROPERTIES* Properties, ID2D1RenderTarget** RenderTarget)
{
	HRESULT Result = ORIGINAL(Hooked_CreateWicBitmapRenderTarget, This, FACTORY_SLOT_CREATE_WIC_RT)(This, Target, Properties, RenderTarget);

	if (SUCCEEDED(Result) && RenderTarget && *RenderTarget)
		PrepareRenderTarget(*RenderTarget, NULL);

	return Result;
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateHwndRenderTarget(ID2D1Factory* This, const D2D1_RENDER_TARGET_PROPERTIES* Properties, const D2D1_HWND_RENDER_TARGET_PROPERTIES* HwndProperties, ID2D1HwndRenderTarget** RenderTarget)
{
	HRESULT Result = ORIGINAL(Hooked_CreateHwndRenderTarget, This, FACTORY_SLOT_CREATE_HWND_RT)(This, Properties, HwndProperties, RenderTarget);

	if (SUCCEEDED(Result) && RenderTarget && *RenderTarget)
		PrepareRenderTarget(*RenderTarget, NULL);

	return Result;
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateDxgiSurfaceRenderTarget(ID2D1Factory* This, IDXGISurface* Surface, const D2D1_RENDER_TARGET_PROPERTIES* Properties, ID2D1RenderTarget** RenderTarget)
{
	HRESULT Result = ORIGINAL(Hooked_CreateDxgiSurfaceRenderTarget, This, FACTORY_SLOT_CREATE_DXGI_SURFACE_RT)(This, Surface, Properties, RenderTarget);
	IDXGIDevice* DxgiDevice = NULL;

	if (SUCCEEDED(Result) && RenderTarget && *RenderTarget) {
		if (Surface)
			Surface->GetDevice(IID_PPV_ARGS(&DxgiDevice));

		PrepareRenderTarget(*RenderTarget, DxgiDevice);

		if (DxgiDevice)
			DxgiDevice->Release();
	}

	return Result;
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateDCRenderTarget(ID2D1Factory* This, const D2D1_RENDER_TARGET_PROPERTIES* Properties, ID2D1DCRenderTarget** RenderTarget)
{
	HRESULT Result = ORIGINAL(Hooked_CreateDCRenderTarget, This, FACTORY_SLOT_CREATE_DC_RT)(This, Properties, RenderTarget);

	if (SUCCEEDED(Result) && RenderTarget && *RenderTarget)
		PrepareRenderTarget(*RenderTarget, NULL);

	return Result;
}

static HRESULT STDMETHODCALLTYPE Hooked_Factory1CreateDevice(ID2D1Factory1* This, IDXGIDevice* DxgiDevice, ID2D1Device** Device)
{
	HRESULT Result = ORIGINAL(Hooked_Factory1CreateDevice, This, FACTORY1_SLOT_CREATE_DEVICE)(This, DxgiDevice, Device);

	if (SUCCEEDED(Result) && Device && *Device)
		PrepareDevice(*Device, DxgiDevice);

	return Result;
}

static HRESULT STDMETHODCALLTYPE Hooked_Factory2CreateDevice(ID2D1Factory2* This, IDXGIDevice* DxgiDevice, ID2D1Device1** Device)
{
	HRESULT Result = ORIGINAL(Hooked_Factory2CreateDevice, This, FACTORY2_SLOT_CREATE_DEVICE)(This, DxgiDevice, Device);

	if (SUCCEEDED(Result) && Device && *Device)
		PrepareDevice(*Device, DxgiDevice);

	return Result;
}

void PrepareFactory(IUnknown* Factory)
{
	ID2D1Factory* Factory0 = NULL;
	ID2D1Factory1* Factory1 = NULL;
	ID2D1Factory2* Factory2 = NULL;

	if (SUCCEEDED(Factory->QueryInterface(IID_PPV_ARGS(&Factory0)))) {
		PatchSlot(Factory0, FACTORY_SLOT_CREATE_WIC_RT, (void*)Hooked_CreateWicBitmapRenderTarget, KIND_OTHER);
		PatchSlot(Factory0, FACTORY_SLOT_CREATE_HWND_RT, (void*)Hooked_CreateHwndRenderTarget, KIND_OTHER);
		PatchSlot(Factory0, FACTORY_SLOT_CREATE_DXGI_SURFACE_RT, (void*)Hooked_CreateDxgiSurfaceRenderTarget, KIND_OTHER);
		PatchSlot(Factory0, FACTORY_SLOT_CREATE_DC_RT, (void*)Hooked_CreateDCRenderTarget, KIND_OTHER);
		PatchSlot(Factory0, SLOT_QUERY_INTERFACE, (void*)Hooked_QueryInterface, KIND_FACTORY);
		Factory0->Release();
	}

	if (SUCCEEDED(Factory->QueryInterface(IID_PPV_ARGS(&Factory1)))) {
		PatchSlot(Factory1, FACTORY1_SLOT_CREATE_DEVICE, (void*)Hooked_Factory1CreateDevice, KIND_OTHER);
		Factory1->Release();
	}

	if (SUCCEEDED(Factory->QueryInterface(IID_PPV_ARGS(&Factory2)))) {
		PatchSlot(Factory2, FACTORY2_SLOT_CREATE_DEVICE, (void*)Hooked_Factory2CreateDevice, KIND_OTHER);
		Factory2->Release();
	}
}

//
// Devices and render targets
//

static void PatchRenderTarget(IUnknown* RenderTarget)
{
	PatchSlot(RenderTarget, SLOT_QUERY_INTERFACE, (void*)Hooked_QueryInterface, KIND_RENDER_TARGET);
}

void PrepareDevice(ID2D1Device* Device, IDXGIDevice* DxgiDevice)
{
	ID2D1DeviceContext* Context = NULL;

	if (DxgiDevice)
		RememberDxgiDevice(Device, DxgiDevice);

	PatchSlot(Device, SLOT_RELEASE, (void*)Hooked_DeviceRelease, KIND_OTHER);

	if (PatchSlot(Device, SLOT_QUERY_INTERFACE, (void*)Hooked_QueryInterface, KIND_DEVICE)) {
		// First device of its class: its contexts (including the ones DirectComposition
		// hands out from BeginDraw) share one vtable, patch it through a throwaway context
		if (SUCCEEDED(Device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &Context))) {
			PatchRenderTarget(Context);
			Context->Release();
		}
	}
}

void PrepareRenderTarget(IUnknown* RenderTarget, IDXGIDevice* DxgiDevice)
{
	ID2D1DeviceContext* Context = NULL;
	ID2D1Device* Device = NULL;
	IDXGIDevice* TargetDevice = NULL;

	PatchRenderTarget(RenderTarget);

	if (FAILED(RenderTarget->QueryInterface(IID_PPV_ARGS(&Context))))
		return;

	PatchRenderTarget(Context);

	Context->GetDevice(&Device);
	if (Device) {
		if (!DxgiDevice)
			DxgiDevice = TargetDevice = GetTargetDxgiDevice(Context);

		PrepareDevice(Device, DxgiDevice);
		Device->Release();
	}

	if (TargetDevice)
		TargetDevice->Release();

	Context->Release();
}
