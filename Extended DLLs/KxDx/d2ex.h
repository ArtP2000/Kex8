#pragma once

//
// d2ex: Direct2D 1.3 (Windows 10) interfaces on top of the native Direct2D 1.2
// of Windows 8.1. The native objects stay as they are; their QueryInterface is
// taught to answer ID2D1DeviceContext2 / ID2D1Device2 / ID2D1Factory3 with small proxies whose
// inherited methods are forwarded to the native object.
//
// This code was ported into KxDx.dll, which imports the real d2d1.dll directly:
// KxDll.dll never rewrites the imports of its own extended DLLs, so these
// d2d1.dll imports keep resolving to the real Windows 8.1 d2d1.dll. (The
// original d2ex.dll used the SecondSystem d2d0.dll copy instead.)
//

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_3.h>

//
// Vtable slots, counted from the SDK headers (d2d1.h .. d2d1_3.h).
//

// ID2D1Factory .. ID2D1Factory2
#define FACTORY_SLOT_CREATE_WIC_RT				13
#define FACTORY_SLOT_CREATE_HWND_RT				14
#define FACTORY_SLOT_CREATE_DXGI_SURFACE_RT		15
#define FACTORY_SLOT_CREATE_DC_RT				16
#define FACTORY1_SLOT_CREATE_DEVICE				17
#define FACTORY2_SLOT_CREATE_DEVICE				27
#define FACTORY2_SLOT_COUNT						28		// up to ID2D1Factory2 (Windows 8.1)
#define FACTORY3_SLOT_COUNT						29		// ID2D1Factory3 adds CreateDevice

// ID2D1Resource .. ID2D1DeviceContext2
#define DC_SLOT_GET_DEVICE						73
#define DC1_SLOT_COUNT							95		// up to ID2D1DeviceContext1 (Windows 8.1)
#define DC2_SLOT_COUNT							106		// ID2D1DeviceContext2 adds 11 methods

// ID2D1Resource .. ID2D1Device2
#define DEVICE_SLOT_CREATE_DEVICE_CONTEXT		4
#define DEVICE1_SLOT_COUNT						12
#define DEVICE2_SLOT_COUNT						15

#define SLOT_QUERY_INTERFACE					0
#define SLOT_RELEASE							2

//
// hooks.cpp
//

// Patches native objects as they are created
void PrepareFactory(IUnknown* Factory);
void PrepareDevice(ID2D1Device* Device, IDXGIDevice* DxgiDevice);
void PrepareRenderTarget(IUnknown* RenderTarget, IDXGIDevice* DxgiDevice);

// Calls the native method a patched slot replaced
void* GetOriginalMethod(void* Object, UINT Slot);

//
// proxy.cpp
//

HRESULT GetDeviceContext2Proxy(ID2D1DeviceContext* Native, void** Proxy);
HRESULT GetDevice2Proxy(ID2D1Device* Native, void** Proxy);
HRESULT GetFactory3Proxy(ID2D1Factory2* Native, void** Proxy);

// ID2D1Device -> the IDXGIDevice it was created from (Direct2D 1.2 cannot tell)
void RememberDxgiDevice(ID2D1Device* Device, IDXGIDevice* DxgiDevice);
void ForgetDxgiDevice(void* Device);
IDXGIDevice* LookupDxgiDevice(ID2D1Device* Device);	// AddRef'd, or NULL

// The device of the DXGI surface a context draws to (AddRef'd, or NULL)
IDXGIDevice* GetTargetDxgiDevice(ID2D1DeviceContext* Context);

//
// thunks.cpp
//

// Code that replaces `this` with the proxy's native object and jumps to the same slot
void* GetForwardThunk(UINT Slot);
