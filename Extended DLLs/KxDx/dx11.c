///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dx11.c
//
// Abstract:
//
//     Replacements and additions for d3d11.dll on Windows 8.1. Programs get
//     their "d3d11.dll" imports rewritten to "kxdx.dll" by KxDll.dll. Every
//     other d3d11.dll export is forwarded by forwards.c.
//
//       - D3D11CreateDevice and D3D11CreateDeviceAndSwapChain are replaced to strip the feature levels that
//         Windows 8.1 does not support (12_0 and up). Some programs pass them,
//         which makes the real D3D11CreateDevice fail, but works on Windows 10.
//         (Ported from VxKex by vxiiduu.)
//       - D3D11On12CreateDevice (Windows 10) is stubbed: "11 on 12" interop
//         cannot work without D3D12.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <d3d11.h>

VOID KxDxInstallSwapChainHooks(VOID);
IDXGIAdapter *KxDxRealAdapter(IDXGIAdapter *Adapter, IDXGIAdapter **Held);

//
// Goes after a replacement function. The /export directive in forwards.c names
// it without the __stdcall decoration of x86, which the linker only resolves
// in .def files.
//
#ifdef _M_X64
#  define KEX_REPLACEMENT(Name, ArgumentBytes)
#else
#  define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#endif

// There are only ~13 D3D feature levels, so a fixed-size buffer is always large
// enough. It avoids _alloca, which would pull in the __chkstk CRT helper that
// this CRT-less DLL does not provide.
#define MAX_FEATURE_LEVELS 32

//
// Removes the feature levels not supported on Windows 8.1. The list is only
// replaced (by Buffer) if a level has to go.
//
static VOID FilterFeatureLevels(
	IN OUT	const D3D_FEATURE_LEVEL	**FeatureLevels,
	IN OUT	UINT					*Count,
	OUT		D3D_FEATURE_LEVEL		*Buffer)
{
	UINT NewCount;
	UINT Index;

	if (*FeatureLevels == NULL || *Count == 0) {
		return;
	}

	NewCount = 0;

	for (Index = 0; Index < *Count && NewCount < MAX_FEATURE_LEVELS; ++Index) {
		if ((*FeatureLevels)[Index] <= D3D_FEATURE_LEVEL_11_1) {
			Buffer[NewCount++] = (*FeatureLevels)[Index];
		}
	}

	if (NewCount != *Count) {
		*FeatureLevels = Buffer;
		*Count = NewCount;
	}
}

//
// Some programs call D3D11CreateDevice with D3D12 feature levels. This fails
// on Windows 8.1 (which only goes up to feature level 11_1), but works on
// Windows 10.
//
HRESULT WINAPI Ext_D3D11CreateDevice(
	IN	IDXGIAdapter			*pAdapter OPTIONAL,
	IN	D3D_DRIVER_TYPE			DriverType,
	IN	HMODULE					Software,
	IN	UINT					Flags,
	IN	const D3D_FEATURE_LEVEL	*pFeatureLevels OPTIONAL,
	IN	UINT					nFeatureLevels,
	IN	UINT					SDKVersion,
	OUT	ID3D11Device			**ppDevice OPTIONAL,
	OUT	D3D_FEATURE_LEVEL		*pFeatureLevel OPTIONAL,
	OUT	ID3D11DeviceContext		**ppImmediateContext)
{
	D3D_FEATURE_LEVEL NewFeatureLevels[MAX_FEATURE_LEVELS];
	IDXGIAdapter *Held;
	HRESULT Result;

	KxDxInstallSwapChainHooks();
	FilterFeatureLevels(&pFeatureLevels, &nFeatureLevels, NewFeatureLevels);
	pAdapter = KxDxRealAdapter(pAdapter, &Held);

	Result = D3D11CreateDevice(
		pAdapter,
		DriverType,
		Software,
		Flags,
		pFeatureLevels,
		nFeatureLevels,
		SDKVersion,
		ppDevice,
		pFeatureLevel,
		ppImmediateContext);

	if (Held != NULL) {
		Held->lpVtbl->Release(Held);
	}

	return Result;
}

KEX_REPLACEMENT(Ext_D3D11CreateDevice, 40)

HRESULT WINAPI Ext_D3D11CreateDeviceAndSwapChain(
	IN	IDXGIAdapter				*pAdapter OPTIONAL,
	IN	D3D_DRIVER_TYPE				DriverType,
	IN	HMODULE						Software,
	IN	UINT						Flags,
	IN	const D3D_FEATURE_LEVEL		*pFeatureLevels OPTIONAL,
	IN	UINT						nFeatureLevels,
	IN	UINT						SDKVersion,
	IN	const DXGI_SWAP_CHAIN_DESC	*pSwapChainDesc OPTIONAL,
	OUT	IDXGISwapChain				**ppSwapChain OPTIONAL,
	OUT	ID3D11Device				**ppDevice OPTIONAL,
	OUT	D3D_FEATURE_LEVEL			*pFeatureLevel OPTIONAL,
	OUT	ID3D11DeviceContext			**ppImmediateContext OPTIONAL)
{
	D3D_FEATURE_LEVEL NewFeatureLevels[MAX_FEATURE_LEVELS];
	IDXGIAdapter *Held;
	HRESULT Result;

	KxDxInstallSwapChainHooks();
	FilterFeatureLevels(&pFeatureLevels, &nFeatureLevels, NewFeatureLevels);
	pAdapter = KxDxRealAdapter(pAdapter, &Held);

	Result = D3D11CreateDeviceAndSwapChain(
		pAdapter,
		DriverType,
		Software,
		Flags,
		pFeatureLevels,
		nFeatureLevels,
		SDKVersion,
		pSwapChainDesc,
		ppSwapChain,
		ppDevice,
		pFeatureLevel,
		ppImmediateContext);

	if (Held != NULL) {
		Held->lpVtbl->Release(Held);
	}

	return Result;
}

KEX_REPLACEMENT(Ext_D3D11CreateDeviceAndSwapChain, 48)

//
// Windows 10 adds D3D11On12CreateDevice for "11 on 12" interop. D3D12 does not
// exist on Windows 8.1, so there is nothing sensible to do here.
//
HRESULT WINAPI D3D11On12CreateDevice(
	IN	IUnknown				*pDevice,
	IN	UINT					Flags,
	IN	const D3D_FEATURE_LEVEL	*pFeatureLevels OPTIONAL,
	IN	UINT					FeatureLevels,
	IN	IUnknown * const		*ppCommandQueues OPTIONAL,
	IN	UINT					NumQueues,
	IN	UINT					NodeMask,
	OUT	ID3D11Device			**ppDevice OPTIONAL,
	OUT	ID3D11DeviceContext		**ppImmediateContext OPTIONAL,
	OUT	D3D_FEATURE_LEVEL		*pChosenFeatureLevel OPTIONAL)
{
	UNREFERENCED_PARAMETER(pDevice);
	UNREFERENCED_PARAMETER(Flags);
	UNREFERENCED_PARAMETER(pFeatureLevels);
	UNREFERENCED_PARAMETER(FeatureLevels);
	UNREFERENCED_PARAMETER(ppCommandQueues);
	UNREFERENCED_PARAMETER(NumQueues);
	UNREFERENCED_PARAMETER(NodeMask);
	UNREFERENCED_PARAMETER(ppDevice);
	UNREFERENCED_PARAMETER(ppImmediateContext);
	UNREFERENCED_PARAMETER(pChosenFeatureLevel);

	return E_NOTIMPL;
}
