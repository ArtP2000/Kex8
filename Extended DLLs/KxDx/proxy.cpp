#include "d2ex.h"

//
// Proxies for ID2D1DeviceContext2, ID2D1Device2 and ID2D1Factory3. One proxy per native object,
// so repeated QueryInterface calls return the same pointer (COM identity).
// QueryInterface for any other interface, including the older ID2D1DeviceContext /
// ID2D1Device, returns the native object: a proxy must never travel back into
// native Direct2D, which would not recognize it.
//

struct PROXY {
	void**		Vtbl;		// must stay first: the thunks read Native at offset sizeof(void*)
	IUnknown*	Native;
	LONG		RefCount;
	PROXY*		Next;
};

struct DXGI_DEVICE_ENTRY {
	void*				Device;		// the native ID2D1Device pointer
	void*				Identity;	// its IUnknown, in case the device is reached through another pointer
	IDXGIDevice*		DxgiDevice;
	DXGI_DEVICE_ENTRY*	Next;
};

static SRWLOCK Lock = SRWLOCK_INIT;
static PROXY* Proxies;
static DXGI_DEVICE_ENTRY* DxgiDevices;

static void* DeviceContext2Vtbl[DC2_SLOT_COUNT];
static void* Device2Vtbl[DEVICE2_SLOT_COUNT];
static void* Factory3Vtbl[FACTORY3_SLOT_COUNT];
static INIT_ONCE VtblOnce = INIT_ONCE_STATIC_INIT;

static void* GetIdentity(IUnknown* Object)
{
	IUnknown* Identity = NULL;

	if (FAILED(Object->QueryInterface(IID_PPV_ARGS(&Identity))))
		return NULL;

	Identity->Release();	// only the address is kept
	return Identity;
}

//
// ID2D1Device -> IDXGIDevice
//

void RememberDxgiDevice(ID2D1Device* Device, IDXGIDevice* DxgiDevice)
{
	DXGI_DEVICE_ENTRY* Entry;
	void* Identity = GetIdentity(Device);

	AcquireSRWLockExclusive(&Lock);

	for (Entry = DxgiDevices; Entry; Entry = Entry->Next) {
		if (Entry->Device == Device)
			break;
	}

	if (!Entry && (Entry = (DXGI_DEVICE_ENTRY*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Entry)))) {
		Entry->Device = Device;
		Entry->Next = DxgiDevices;
		DxgiDevices = Entry;
	}

	if (Entry && Entry->DxgiDevice != DxgiDevice) {
		if (Entry->DxgiDevice)
			Entry->DxgiDevice->Release();
		Entry->DxgiDevice = DxgiDevice;
		DxgiDevice->AddRef();
	}

	if (Entry)
		Entry->Identity = Identity;

	ReleaseSRWLockExclusive(&Lock);
}

// Called from the device's final Release: the object no longer exists, only its address
void ForgetDxgiDevice(void* Device)
{
	DXGI_DEVICE_ENTRY** Link;
	DXGI_DEVICE_ENTRY* Entry = NULL;

	AcquireSRWLockExclusive(&Lock);

	for (Link = &DxgiDevices; *Link; Link = &(*Link)->Next) {
		if ((*Link)->Device == Device || (*Link)->Identity == Device) {
			Entry = *Link;
			*Link = Entry->Next;
			break;
		}
	}

	ReleaseSRWLockExclusive(&Lock);

	if (Entry) {
		Entry->DxgiDevice->Release();
		HeapFree(GetProcessHeap(), 0, Entry);
	}
}

IDXGIDevice* LookupDxgiDevice(ID2D1Device* Device)
{
	DXGI_DEVICE_ENTRY* Entry;
	IDXGIDevice* DxgiDevice = NULL;
	void* Identity = GetIdentity(Device);

	AcquireSRWLockShared(&Lock);

	for (Entry = DxgiDevices; Entry; Entry = Entry->Next) {
		if (Entry->Device == Device || (Identity && Entry->Identity == Identity)) {
			DxgiDevice = Entry->DxgiDevice;
			DxgiDevice->AddRef();
			break;
		}
	}

	ReleaseSRWLockShared(&Lock);
	return DxgiDevice;
}

//
// Proxy registry
//

static HRESULT FindOrCreateProxy(IUnknown* Native, void** Vtbl, void** Out)
{
	PROXY* Proxy;

	*Out = NULL;

	AcquireSRWLockExclusive(&Lock);

	for (Proxy = Proxies; Proxy; Proxy = Proxy->Next) {
		if (Proxy->Native == Native && Proxy->Vtbl == Vtbl) {
			InterlockedIncrement(&Proxy->RefCount);
			break;
		}
	}

	if (!Proxy && (Proxy = (PROXY*)HeapAlloc(GetProcessHeap(), 0, sizeof(*Proxy)))) {
		Proxy->Vtbl = Vtbl;
		Proxy->Native = Native;
		Proxy->RefCount = 1;
		Proxy->Next = Proxies;
		Proxies = Proxy;
		Native->AddRef();
	}

	ReleaseSRWLockExclusive(&Lock);

	*Out = Proxy;
	return Proxy ? S_OK : E_OUTOFMEMORY;
}

static ULONG STDMETHODCALLTYPE Proxy_AddRef(PROXY* Proxy)
{
	return InterlockedIncrement(&Proxy->RefCount);
}

static ULONG STDMETHODCALLTYPE Proxy_Release(PROXY* Proxy)
{
	PROXY** Link;
	ULONG RefCount;

	// Under the lock, so FindOrCreateProxy cannot revive a proxy that is being freed
	AcquireSRWLockExclusive(&Lock);

	RefCount = InterlockedDecrement(&Proxy->RefCount);
	if (RefCount == 0) {
		for (Link = &Proxies; *Link; Link = &(*Link)->Next) {
			if (*Link == Proxy) {
				*Link = Proxy->Next;
				break;
			}
		}
	}

	ReleaseSRWLockExclusive(&Lock);

	if (RefCount == 0) {
		Proxy->Native->Release();
		HeapFree(GetProcessHeap(), 0, Proxy);
	}

	return RefCount;
}

//
// ID2D1DeviceContext2
//

static HRESULT STDMETHODCALLTYPE DeviceContext2_QueryInterface(PROXY* Proxy, REFIID riid, void** ppv)
{
	if (!ppv)
		return E_POINTER;

	if (IsEqualIID(riid, __uuidof(ID2D1DeviceContext2))) {
		Proxy_AddRef(Proxy);
		*ppv = Proxy;
		return S_OK;
	}

	return Proxy->Native->QueryInterface(riid, ppv);
}

// The IDXGIDevice behind a context that draws to a DXGI surface. The devices Direct2D 1.2
// creates by itself (HWND, WIC and DC render targets) hide theirs: GetSurface fails
// with D2DERR_INVALID_CALL for every bitmap they make.
IDXGIDevice* GetTargetDxgiDevice(ID2D1DeviceContext* Context)
{
	ID2D1Image* Target = NULL;
	ID2D1Bitmap1* Bitmap = NULL;
	IDXGISurface* Surface = NULL;
	IDXGIDevice* DxgiDevice = NULL;

	Context->GetTarget(&Target);
	if (Target && SUCCEEDED(Target->QueryInterface(IID_PPV_ARGS(&Bitmap))) && SUCCEEDED(Bitmap->GetSurface(&Surface))) {
		Surface->GetDevice(IID_PPV_ARGS(&DxgiDevice));
	}

	if (Surface) Surface->Release();
	if (Bitmap) Bitmap->Release();
	if (Target) Target->Release();
	return DxgiDevice;
}

// Devices that Direct2D created by itself (e.g. for an HWND render target) were never
// seen by D2D1CreateDevice / CreateDevice: learn their IDXGIDevice from the target.
static void STDMETHODCALLTYPE DeviceContext2_GetDevice(PROXY* Proxy, ID2D1Device** Device)
{
	ID2D1DeviceContext* Native = (ID2D1DeviceContext*)Proxy->Native;
	IDXGIDevice* DxgiDevice;

	Native->GetDevice(Device);
	if (!Device || !*Device)
		return;

	DxgiDevice = LookupDxgiDevice(*Device);
	if (!DxgiDevice)
		DxgiDevice = GetTargetDxgiDevice(Native);

	PrepareDevice(*Device, DxgiDevice);

	if (DxgiDevice)
		DxgiDevice->Release();
}

// Methods added by ID2D1DeviceContext2 (Windows 10). Direct2D 1.2 has nothing to back them.
template <class T>
static HRESULT NotAvailable(T** Out)
{
	if (Out)
		*Out = NULL;
	return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateInk(PROXY*, const D2D1_INK_POINT*, ID2D1Ink** Ink)
{
	return NotAvailable(Ink);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateInkStyle(PROXY*, const D2D1_INK_STYLE_PROPERTIES*, ID2D1InkStyle** InkStyle)
{
	return NotAvailable(InkStyle);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateGradientMesh(PROXY*, const D2D1_GRADIENT_MESH_PATCH*, UINT32, ID2D1GradientMesh** GradientMesh)
{
	return NotAvailable(GradientMesh);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateImageSourceFromWic(PROXY*, IWICBitmapSource*, D2D1_IMAGE_SOURCE_LOADING_OPTIONS, D2D1_ALPHA_MODE, ID2D1ImageSourceFromWic** ImageSource)
{
	return NotAvailable(ImageSource);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateLookupTable3D(PROXY*, D2D1_BUFFER_PRECISION, const UINT32*, const BYTE*, UINT32, const UINT32*, ID2D1LookupTable3D** LookupTable)
{
	return NotAvailable(LookupTable);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateImageSourceFromDxgi(PROXY*, IDXGISurface**, UINT32, DXGI_COLOR_SPACE_TYPE, D2D1_IMAGE_SOURCE_FROM_DXGI_OPTIONS, ID2D1ImageSource** ImageSource)
{
	return NotAvailable(ImageSource);
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_GetGradientMeshWorldBounds(PROXY*, ID2D1GradientMesh*, D2D1_RECT_F*)
{
	return E_NOTIMPL;
}

static void STDMETHODCALLTYPE DeviceContext2_DrawInk(PROXY*, ID2D1Ink*, ID2D1Brush*, ID2D1InkStyle*)
{
}

static void STDMETHODCALLTYPE DeviceContext2_DrawGradientMesh(PROXY*, ID2D1GradientMesh*)
{
}

static void STDMETHODCALLTYPE DeviceContext2_DrawGdiMetafile(PROXY*, ID2D1GdiMetafile*, const D2D1_RECT_F*, const D2D1_RECT_F*)
{
}

static HRESULT STDMETHODCALLTYPE DeviceContext2_CreateTransformedImageSource(PROXY*, ID2D1ImageSource*, const D2D1_TRANSFORMED_IMAGE_SOURCE_PROPERTIES*, ID2D1TransformedImageSource** ImageSource)
{
	return NotAvailable(ImageSource);
}

//
// ID2D1Device2
//

static HRESULT STDMETHODCALLTYPE Device2_QueryInterface(PROXY* Proxy, REFIID riid, void** ppv)
{
	if (!ppv)
		return E_POINTER;

	if (IsEqualIID(riid, __uuidof(ID2D1Device2))) {
		Proxy_AddRef(Proxy);
		*ppv = Proxy;
		return S_OK;
	}

	return Proxy->Native->QueryInterface(riid, ppv);
}

static HRESULT STDMETHODCALLTYPE Device2_CreateDeviceContext(PROXY* Proxy, D2D1_DEVICE_CONTEXT_OPTIONS Options, ID2D1DeviceContext2** DeviceContext)
{
	ID2D1DeviceContext* Native = NULL;
	HRESULT Result;

	if (!DeviceContext)
		return E_POINTER;

	*DeviceContext = NULL;

	Result = ((ID2D1Device*)Proxy->Native)->CreateDeviceContext(Options, &Native);
	if (SUCCEEDED(Result)) {
		Result = GetDeviceContext2Proxy(Native, (void**)DeviceContext);
		Native->Release();
	}

	return Result;
}

// Windows 10 flushes every context drawing to the bitmap; contexts flush themselves on EndDraw here
static void STDMETHODCALLTYPE Device2_FlushDeviceContexts(PROXY*, ID2D1Bitmap*)
{
}

static HRESULT STDMETHODCALLTYPE Device2_GetDxgiDevice(PROXY* Proxy, IDXGIDevice** DxgiDevice)
{
	if (!DxgiDevice)
		return E_POINTER;

	*DxgiDevice = LookupDxgiDevice((ID2D1Device*)Proxy->Native);
	return *DxgiDevice ? S_OK : HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

//
// ID2D1Factory3
//

static HRESULT STDMETHODCALLTYPE Factory3_QueryInterface(PROXY* Proxy, REFIID riid, void** ppv)
{
	if (!ppv)
		return E_POINTER;

	if (IsEqualIID(riid, __uuidof(ID2D1Factory3))) {
		Proxy_AddRef(Proxy);
		*ppv = Proxy;
		return S_OK;
	}

	return Proxy->Native->QueryInterface(riid, ppv);
}

static HRESULT STDMETHODCALLTYPE Factory3_CreateDevice(PROXY* Proxy, IDXGIDevice* DxgiDevice, ID2D1Device2** Device)
{
	ID2D1Device1* Native = NULL;
	HRESULT Result;

	if (!Device)
		return E_POINTER;

	*Device = NULL;

	Result = ((ID2D1Factory2*)Proxy->Native)->CreateDevice(DxgiDevice, &Native);
	if (SUCCEEDED(Result)) {
		Result = Native->QueryInterface(IID_PPV_ARGS(Device));
		Native->Release();
	}

	return Result;
}

//
// Vtables: inherited methods are forwarding thunks, the rest are implemented above
//

static BOOL CALLBACK BuildVtables(PINIT_ONCE Once, PVOID Parameter, PVOID* Context)
{
	static void* const DeviceContext2Methods[DC2_SLOT_COUNT - DC1_SLOT_COUNT] = {
		(void*)DeviceContext2_CreateInk,
		(void*)DeviceContext2_CreateInkStyle,
		(void*)DeviceContext2_CreateGradientMesh,
		(void*)DeviceContext2_CreateImageSourceFromWic,
		(void*)DeviceContext2_CreateLookupTable3D,
		(void*)DeviceContext2_CreateImageSourceFromDxgi,
		(void*)DeviceContext2_GetGradientMeshWorldBounds,
		(void*)DeviceContext2_DrawInk,
		(void*)DeviceContext2_DrawGradientMesh,
		(void*)DeviceContext2_DrawGdiMetafile,
		(void*)DeviceContext2_CreateTransformedImageSource
	};
	UINT Slot;

	for (Slot = 3; Slot < DC1_SLOT_COUNT; Slot++) {
		if (!(DeviceContext2Vtbl[Slot] = GetForwardThunk(Slot)))
			return FALSE;
	}

	DeviceContext2Vtbl[0] = (void*)DeviceContext2_QueryInterface;
	DeviceContext2Vtbl[1] = (void*)Proxy_AddRef;
	DeviceContext2Vtbl[2] = (void*)Proxy_Release;
	DeviceContext2Vtbl[DC_SLOT_GET_DEVICE] = (void*)DeviceContext2_GetDevice;
	for (Slot = DC1_SLOT_COUNT; Slot < DC2_SLOT_COUNT; Slot++)
		DeviceContext2Vtbl[Slot] = DeviceContext2Methods[Slot - DC1_SLOT_COUNT];

	for (Slot = 3; Slot < DEVICE1_SLOT_COUNT; Slot++)
		Device2Vtbl[Slot] = GetForwardThunk(Slot);

	Device2Vtbl[0] = (void*)Device2_QueryInterface;
	Device2Vtbl[1] = (void*)Proxy_AddRef;
	Device2Vtbl[2] = (void*)Proxy_Release;
	Device2Vtbl[DEVICE1_SLOT_COUNT + 0] = (void*)Device2_CreateDeviceContext;
	Device2Vtbl[DEVICE1_SLOT_COUNT + 1] = (void*)Device2_FlushDeviceContexts;
	Device2Vtbl[DEVICE1_SLOT_COUNT + 2] = (void*)Device2_GetDxgiDevice;

	for (Slot = 3; Slot < FACTORY2_SLOT_COUNT; Slot++)
		Factory3Vtbl[Slot] = GetForwardThunk(Slot);

	Factory3Vtbl[0] = (void*)Factory3_QueryInterface;
	Factory3Vtbl[1] = (void*)Proxy_AddRef;
	Factory3Vtbl[2] = (void*)Proxy_Release;
	Factory3Vtbl[FACTORY2_SLOT_COUNT] = (void*)Factory3_CreateDevice;
	return TRUE;
}

HRESULT GetDeviceContext2Proxy(ID2D1DeviceContext* Native, void** Proxy)
{
	*Proxy = NULL;
	if (!InitOnceExecuteOnce(&VtblOnce, BuildVtables, NULL, NULL))
		return E_OUTOFMEMORY;

	return FindOrCreateProxy(Native, DeviceContext2Vtbl, Proxy);
}

HRESULT GetFactory3Proxy(ID2D1Factory2* Native, void** Proxy)
{
	*Proxy = NULL;
	if (!InitOnceExecuteOnce(&VtblOnce, BuildVtables, NULL, NULL))
		return E_OUTOFMEMORY;

	return FindOrCreateProxy(Native, Factory3Vtbl, Proxy);
}

HRESULT GetDevice2Proxy(ID2D1Device* Native, void** Proxy)
{
	*Proxy = NULL;
	if (!InitOnceExecuteOnce(&VtblOnce, BuildVtables, NULL, NULL))
		return E_OUTOFMEMORY;

	return FindOrCreateProxy(Native, Device2Vtbl, Proxy);
}
