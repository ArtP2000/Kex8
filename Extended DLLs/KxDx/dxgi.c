///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dxgi.c
//
// Abstract:
//
//     Swap chains on Windows 8.1. DXGI_SWAP_EFFECT_FLIP_DISCARD arrived with
//     Windows 10, and programs written since then ask for it without checking.
//     Here creating such a swap chain fails, and some programs (Qt 6.5 for one)
//     go on to use the swap chain they did not get.
//
//     FLIP_SEQUENTIAL is the flip model of Windows 8.1 and has the same
//     requirements (at least two buffers, no multisampling, the same formats).
//     The only difference is that the back buffer keeps its contents, which a
//     program expecting them to be discarded does not notice.
//
//     Programs reach the factory in several ways, also from a device through
//     IDXGIAdapter::GetParent, so the methods are replaced in the vtable which
//     all the factories of the process share.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <dxgi1_3.h>
#include <KexApi.h>

#if defined(_M_X64) || defined(KEX_WINE_VKD3D)
// The D3D12 backends share the DXGI factory wrapper.
HRESULT WINAPI Wrap12_CreateDXGIFactory1(REFIID RefIID, void **Factory);
#  define USE_WRAPPER(RefIID, Factory) if (KexIsD3D12On7Enabled() || KexIsVkd3dEnabled()) return Wrap12_CreateDXGIFactory1(RefIID, Factory)
#else
#  define USE_WRAPPER(RefIID, Factory)
#endif

#define SWAP_EFFECT_FLIP_DISCARD	((DXGI_SWAP_EFFECT) 4)

#define SLOT_CREATE_SWAP_CHAIN					10
#define SLOT_CREATE_SWAP_CHAIN_FOR_HWND			15
#define SLOT_CREATE_SWAP_CHAIN_FOR_CORE_WINDOW	16
#define SLOT_CREATE_SWAP_CHAIN_FOR_COMPOSITION	24

typedef HRESULT (STDMETHODCALLTYPE *PFN_CREATE_SWAP_CHAIN) (
	IDXGIFactory *, IUnknown *, DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **);

typedef HRESULT (STDMETHODCALLTYPE *PFN_CREATE_FOR_HWND) (
	IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *,
	const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **);

typedef HRESULT (STDMETHODCALLTYPE *PFN_CREATE_FOR_CORE_WINDOW) (
	IDXGIFactory2 *, IUnknown *, IUnknown *, const DXGI_SWAP_CHAIN_DESC1 *,
	IDXGIOutput *, IDXGISwapChain1 **);

typedef HRESULT (STDMETHODCALLTYPE *PFN_CREATE_FOR_COMPOSITION) (
	IDXGIFactory2 *, IUnknown *, const DXGI_SWAP_CHAIN_DESC1 *,
	IDXGIOutput *, IDXGISwapChain1 **);

static PFN_CREATE_SWAP_CHAIN OriginalCreateSwapChain;
static PFN_CREATE_FOR_HWND OriginalCreateForHwnd;
static PFN_CREATE_FOR_CORE_WINDOW OriginalCreateForCoreWindow;
static PFN_CREATE_FOR_COMPOSITION OriginalCreateForComposition;

static INIT_ONCE HooksOnce = INIT_ONCE_STATIC_INIT;

//
// Returns the description to use: Copy, if it had to be changed.
//
static const DXGI_SWAP_CHAIN_DESC1 *AdaptDesc1(
	IN	const DXGI_SWAP_CHAIN_DESC1	*Desc,
	OUT	DXGI_SWAP_CHAIN_DESC1		*Copy)
{
	if (Desc == NULL || Desc->SwapEffect != SWAP_EFFECT_FLIP_DISCARD) {
		return Desc;
	}

	*Copy = *Desc;
	Copy->SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
	return Copy;
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateSwapChain(
	IDXGIFactory			*This,
	IUnknown				*Device,
	DXGI_SWAP_CHAIN_DESC	*Desc,
	IDXGISwapChain			**SwapChain)
{
	DXGI_SWAP_CHAIN_DESC Copy;

	if (Desc != NULL && Desc->SwapEffect == SWAP_EFFECT_FLIP_DISCARD) {
		Copy = *Desc;
		Copy.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
		Desc = &Copy;
	}

	return OriginalCreateSwapChain(This, Device, Desc, SwapChain);
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateForHwnd(
	IDXGIFactory2							*This,
	IUnknown								*Device,
	HWND									Window,
	const DXGI_SWAP_CHAIN_DESC1				*Desc,
	const DXGI_SWAP_CHAIN_FULLSCREEN_DESC	*FullscreenDesc,
	IDXGIOutput								*RestrictToOutput,
	IDXGISwapChain1							**SwapChain)
{
	DXGI_SWAP_CHAIN_DESC1 Copy;

	return OriginalCreateForHwnd(
		This, Device, Window, AdaptDesc1(Desc, &Copy), FullscreenDesc, RestrictToOutput, SwapChain);
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateForCoreWindow(
	IDXGIFactory2				*This,
	IUnknown					*Device,
	IUnknown					*Window,
	const DXGI_SWAP_CHAIN_DESC1	*Desc,
	IDXGIOutput					*RestrictToOutput,
	IDXGISwapChain1				**SwapChain)
{
	DXGI_SWAP_CHAIN_DESC1 Copy;

	return OriginalCreateForCoreWindow(
		This, Device, Window, AdaptDesc1(Desc, &Copy), RestrictToOutput, SwapChain);
}

static HRESULT STDMETHODCALLTYPE Hooked_CreateForComposition(
	IDXGIFactory2				*This,
	IUnknown					*Device,
	const DXGI_SWAP_CHAIN_DESC1	*Desc,
	IDXGIOutput					*RestrictToOutput,
	IDXGISwapChain1				**SwapChain)
{
	DXGI_SWAP_CHAIN_DESC1 Copy;

	return OriginalCreateForComposition(
		This, Device, AdaptDesc1(Desc, &Copy), RestrictToOutput, SwapChain);
}

static BOOL PatchSlot(
	IN	PVOID	*Vtable,
	IN	ULONG	Slot,
	IN	PVOID	Hook,
	OUT	PVOID	*Original)
{
	DWORD OldProtect;

	if (!VirtualProtect(&Vtable[Slot], sizeof(PVOID), PAGE_READWRITE, &OldProtect)) {
		return FALSE;
	}

	*Original = Vtable[Slot];
	Vtable[Slot] = Hook;
	VirtualProtect(&Vtable[Slot], sizeof(PVOID), OldProtect, &OldProtect);
	return TRUE;
}

VOID KxDxInstallInterfaceHooks(IDXGIFactory2 *Factory);
BOOL KxDxIsNewFactoryInterface(REFIID RefIID);

static BOOL CALLBACK InstallHooks(
	PINIT_ONCE	InitOnce,
	PVOID		Parameter,
	PVOID		*Context)
{
	IDXGIFactory2 *Factory;
	HMODULE ThisModule;

	UNREFERENCED_PARAMETER(InitOnce);
	UNREFERENCED_PARAMETER(Parameter);
	UNREFERENCED_PARAMETER(Context);

	if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory2, (void **) &Factory))) {
		return TRUE;
	}

	//
	// The vtable belongs to dxgi.dll, which can outlive this DLL, so a DLL with
	// its hooks in place has to stay.
	//

	if (GetModuleHandleExW(
			GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
			(LPCWSTR) InstallHooks,
			&ThisModule)) {

		PVOID *Vtable = *(PVOID **) Factory;

		PatchSlot(Vtable, SLOT_CREATE_SWAP_CHAIN, (PVOID) Hooked_CreateSwapChain, (PVOID *) &OriginalCreateSwapChain);
		PatchSlot(Vtable, SLOT_CREATE_SWAP_CHAIN_FOR_HWND, (PVOID) Hooked_CreateForHwnd, (PVOID *) &OriginalCreateForHwnd);
		PatchSlot(Vtable, SLOT_CREATE_SWAP_CHAIN_FOR_CORE_WINDOW, (PVOID) Hooked_CreateForCoreWindow, (PVOID *) &OriginalCreateForCoreWindow);
		PatchSlot(Vtable, SLOT_CREATE_SWAP_CHAIN_FOR_COMPOSITION, (PVOID) Hooked_CreateForComposition, (PVOID *) &OriginalCreateForComposition);
		KxDxInstallInterfaceHooks(Factory);
	}

	Factory->lpVtbl->Release(Factory);
	return TRUE;
}

VOID KxDxInstallSwapChainHooks(
	VOID)
{
	InitOnceExecuteOnce(&HooksOnce, InstallHooks, NULL, NULL);
}

//
// Windows 8.1 knows nothing of the factory interfaces of Windows 10 and refuses to
// create them, so a real factory is asked for it instead.
//
static HRESULT CreateNewFactory(
	IN	UINT	Flags,
	IN	REFIID	RefIID,
	OUT	void	**Factory)
{
	IDXGIFactory2 *Real;
	HRESULT Result;

	Result = CreateDXGIFactory2(Flags, &IID_IDXGIFactory2, (void **) &Real);

	if (SUCCEEDED(Result)) {
		Result = Real->lpVtbl->QueryInterface(Real, RefIID, Factory);
		Real->lpVtbl->Release(Real);
	}

	return Result;
}

static HRESULT CreateFactory(
	IN	ULONG	Version,
	IN	REFIID	RefIID,
	OUT	void	**Factory)
{
	if (KxDxIsNewFactoryInterface(RefIID)) {
		return CreateNewFactory(0, RefIID, Factory);
	}

	return (Version == 0) ? CreateDXGIFactory(RefIID, Factory) : CreateDXGIFactory1(RefIID, Factory);
}

HRESULT WINAPI Ext_CreateDXGIFactory(
	IN	REFIID	RefIID,
	OUT	void	**Factory)
{
	KxDxInstallSwapChainHooks();
	USE_WRAPPER(RefIID, Factory);
	return CreateFactory(0, RefIID, Factory);
}

HRESULT WINAPI Ext_CreateDXGIFactory1(
	IN	REFIID	RefIID,
	OUT	void	**Factory)
{
	KxDxInstallSwapChainHooks();
	USE_WRAPPER(RefIID, Factory);
	return CreateFactory(1, RefIID, Factory);
}

HRESULT WINAPI Ext_CreateDXGIFactory2(
	IN	UINT	Flags,
	IN	REFIID	RefIID,
	OUT	void	**Factory)
{
	KxDxInstallSwapChainHooks();
	USE_WRAPPER(RefIID, Factory);

	if (KxDxIsNewFactoryInterface(RefIID)) {
		return CreateNewFactory(Flags, RefIID, Factory);
	}

	return CreateDXGIFactory2(Flags, RefIID, Factory);
}

//
// Windows 10 1803: there is nothing to declare it to here.
//
HRESULT WINAPI Ext_DXGIDeclareAdapterRemovalSupport(
	VOID)
{
	return S_OK;
}
