#ifndef KEX_WINE_VKD3D_H
#define KEX_WINE_VKD3D_H

#ifdef KEX_WINE_VKD3D
#define VK_USE_PLATFORM_WIN32_KHR
#define VKD3D_NO_WIN32_TYPES
#define VKD3D_NO_PROTOTYPES
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#include <vkd3d.h>

FARPROC KxWineVkd3dProc(PCSTR name);
PFN_vkGetInstanceProcAddr KxWineVulkan(VOID);
HRESULT KxWineD3D12CreateDevice(IUnknown *adapter, D3D_FEATURE_LEVEL level, REFIID iid, void **device);
BOOL KxWineOwnsDevice(ID3D12Device *device);

typedef struct KX_WINE_SWAPCHAIN KX_WINE_SWAPCHAIN;
HRESULT KxWineCreateSwapchain(ID3D12Device *device, ID3D12CommandQueue *queue, HWND window,
    const DXGI_SWAP_CHAIN_DESC1 *desc, ID3D12Resource **buffers, KX_WINE_SWAPCHAIN **out);
HRESULT KxWineResizeBuffers(KX_WINE_SWAPCHAIN *swapchain, ID3D12Device *device,
    const DXGI_SWAP_CHAIN_DESC1 *desc, ID3D12Resource **buffers);
void KxWineDestroySwapchain(KX_WINE_SWAPCHAIN *swapchain);
HRESULT KxWinePresentImage(KX_WINE_SWAPCHAIN *swapchain, UINT buffer);
#endif

#endif
