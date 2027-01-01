/* D3D12 device creation adapted from Wine's dlls/d3d12/d3d12_main.c.
 * Copyright 2018 Józef Kucia for CodeWeavers
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifdef KEX_WINE_VKD3D
#define COBJMACROS
#include "winevkd3d.h"
#include <string.h>

static INIT_ONCE loader_once = INIT_ONCE_STATIC_INIT;
static INIT_ONCE vkd3d_once = INIT_ONCE_STATIC_INIT;
static PFN_vkGetInstanceProcAddr get_instance_proc_addr;
static HMODULE vkd3d_module;
static const GUID device_type = {0x4eadc4d7, 0x211b, 0x424f, {0xa6, 0x21, 0x90, 0xfe, 0x5a, 0xc0, 0x73, 0x6b}};
static const DWORD device_marker = 0x22;

static BOOL CALLBACK load_vkd3d(INIT_ONCE *once, void *parameter, void **context)
{
    static const WCHAR name[] = L"libvkd3d.dll";
    HMODULE module;
    WCHAR path[MAX_PATH];
    DWORD length;
    WCHAR *file;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (PCWSTR)load_vkd3d, &module))
        return TRUE;
    length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path))
        return TRUE;
    for (file = path + length; file > path && file[-1] != L'\\'; --file) {}
    if (file == path || (SIZE_T)(file - path) + ARRAYSIZE(name) > ARRAYSIZE(path))
        return TRUE;
    lstrcpyW(file, name);
    vkd3d_module = LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    return TRUE;
}

FARPROC KxWineVkd3dProc(PCSTR name)
{
    InitOnceExecuteOnce(&vkd3d_once, load_vkd3d, NULL, NULL);
    return vkd3d_module ? GetProcAddress(vkd3d_module, name) : NULL;
}

static BOOL CALLBACK load_vulkan(INIT_ONCE *once, void *parameter, void **context)
{
    HMODULE loader = LoadLibraryExW(L"vulkan-1.dll", NULL, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (loader) {
        get_instance_proc_addr = (PFN_vkGetInstanceProcAddr)GetProcAddress(loader, "vkGetInstanceProcAddr");
        if (!get_instance_proc_addr)
            FreeLibrary(loader);
    }
    return TRUE;
}

static HRESULT signal_event(HANDLE event)
{
    return SetEvent(event) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

PFN_vkGetInstanceProcAddr KxWineVulkan(VOID)
{
    InitOnceExecuteOnce(&loader_once, load_vulkan, NULL, NULL);
    return get_instance_proc_addr;
}

BOOL KxWineOwnsDevice(ID3D12Device *device)
{
    DWORD marker = 0;
    UINT size = sizeof(marker);
    return SUCCEEDED(ID3D12Device_GetPrivateData(device, &device_type, &size, &marker)) &&
        size == sizeof(marker) && marker == device_marker;
}

static HRESULT find_adapter(VkInstance instance, IUnknown *object, struct vkd3d_device_create_info *device)
{
    IDXGIAdapter *adapter;
    DXGI_ADAPTER_DESC desc = {0};
    HRESULT hr;
    if (object) {
        hr = IUnknown_QueryInterface(object, &IID_IDXGIAdapter, (void **)&adapter);
        if (FAILED(hr))
            return E_INVALIDARG;
        hr = IDXGIAdapter_GetDesc(adapter, &desc);
        IDXGIAdapter_Release(adapter);
        if (FAILED(hr))
            return hr;
    }

    PFN_vkEnumeratePhysicalDevices enumerate = (PFN_vkEnumeratePhysicalDevices)
        get_instance_proc_addr(instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties2 properties = (PFN_vkGetPhysicalDeviceProperties2)
        get_instance_proc_addr(instance, "vkGetPhysicalDeviceProperties2");
    if (!properties)
        properties = (PFN_vkGetPhysicalDeviceProperties2)
            get_instance_proc_addr(instance, "vkGetPhysicalDeviceProperties2KHR");
    if (!enumerate || !properties)
        return object ? DXGI_ERROR_UNSUPPORTED : S_OK;

    uint32_t count = 0;
    VkResult result = enumerate(instance, &count, NULL);
    if (result != VK_SUCCESS || !count)
        return DXGI_ERROR_UNSUPPORTED;
    VkPhysicalDevice *devices = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)count * sizeof(*devices));
    if (!devices)
        return E_OUTOFMEMORY;

    result = enumerate(instance, &count, devices);
    hr = DXGI_ERROR_UNSUPPORTED;
    if (result == VK_SUCCESS || result == VK_INCOMPLETE) {
        int best = -1;
        VkPhysicalDevice pci_match = VK_NULL_HANDLE;
        UINT pci_matches = 0;
        for (uint32_t i = 0; i < count; ++i) {
            VkPhysicalDeviceIDProperties id = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
            VkPhysicalDeviceProperties2 info = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
            properties(devices[i], &info);
            if (object) {
                if (id.deviceLUIDValid && !memcmp(id.deviceLUID, &desc.AdapterLuid, VK_LUID_SIZE)) {
                    device->vk_physical_device = devices[i];
                    device->adapter_luid = desc.AdapterLuid;
                    hr = S_OK;
                    break;
                }
                if (!id.deviceLUIDValid && info.properties.vendorID == desc.VendorId &&
                    info.properties.deviceID == desc.DeviceId) {
                    pci_match = devices[i];
                    ++pci_matches;
                }
            } else {
                int rank = info.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 :
                    info.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
                if (rank > best) {
                    best = rank;
                    device->vk_physical_device = devices[i];
                    device->adapter_luid = (LUID){0};
                    if (id.deviceLUIDValid)
                        memcpy(&device->adapter_luid, id.deviceLUID, VK_LUID_SIZE);
                    hr = S_OK;
                }
            }
        }
        if (FAILED(hr) && pci_matches == 1) {
            device->vk_physical_device = pci_match;
            device->adapter_luid = desc.AdapterLuid;
            hr = S_OK;
        }
    }
    HeapFree(GetProcessHeap(), 0, devices);
    return hr;
}

HRESULT KxWineD3D12CreateDevice(IUnknown *adapter,
    D3D_FEATURE_LEVEL level, REFIID iid, void **device)
{
    static const char *const instance_extensions[] = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
    };
    static const char *const optional_extensions[] = {
        VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME,
        VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME,
    };
    static const char *const device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    const struct vkd3d_application_info app = {
        .type = VKD3D_STRUCTURE_TYPE_APPLICATION_INFO,
        .api_version = VKD3D_API_VERSION_2_2,
    };
    const struct vkd3d_optional_instance_extensions_info optional_instance = {
        .type = VKD3D_STRUCTURE_TYPE_OPTIONAL_INSTANCE_EXTENSIONS_INFO,
        .next = &app,
        .extensions = optional_extensions,
        .extension_count = ARRAYSIZE(optional_extensions),
    };
    struct vkd3d_device_create_info device_info = {
        .type = VKD3D_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .minimum_feature_level = level,
        .parent = adapter,
        .device_extensions = device_extensions,
        .device_extension_count = ARRAYSIZE(device_extensions),
    };
    struct vkd3d_instance_create_info instance_info = {
        .type = VKD3D_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .next = &optional_instance,
        .pfn_signal_event = signal_event,
        .wchar_size = sizeof(WCHAR),
        .instance_extensions = instance_extensions,
        .instance_extension_count = ARRAYSIZE(instance_extensions),
    };
    PFN_vkd3d_create_instance create_instance = (PFN_vkd3d_create_instance)KxWineVkd3dProc("vkd3d_create_instance");
    PFN_vkd3d_instance_decref release_instance = (PFN_vkd3d_instance_decref)KxWineVkd3dProc("vkd3d_instance_decref");
    PFN_vkd3d_instance_get_vk_instance get_vk_instance =
        (PFN_vkd3d_instance_get_vk_instance)KxWineVkd3dProc("vkd3d_instance_get_vk_instance");
    PFN_vkd3d_create_device create_device = (PFN_vkd3d_create_device)KxWineVkd3dProc("vkd3d_create_device");
    ID3D12Device *native;
    HRESULT hr;

    if (device)
        *device = NULL;
    instance_info.pfn_vkGetInstanceProcAddr = KxWineVulkan();
    if (!instance_info.pfn_vkGetInstanceProcAddr || !create_instance || !release_instance || !get_vk_instance || !create_device)
        return DXGI_ERROR_UNSUPPORTED;

    hr = create_instance(&instance_info, &device_info.instance);
    if (FAILED(hr))
        return hr;
    hr = find_adapter(get_vk_instance(device_info.instance), adapter, &device_info);
    if (SUCCEEDED(hr)) {
        hr = create_device(&device_info, &IID_ID3D12Device, device ? (void **)&native : NULL);
        if (SUCCEEDED(hr) && device) {
            hr = ID3D12Device_SetPrivateData(native, &device_type, sizeof(device_marker), &device_marker);
            if (SUCCEEDED(hr))
                hr = ID3D12Device_QueryInterface(native, iid, device);
            ID3D12Device_Release(native);
        }
    }
    release_instance(device_info.instance);
    return hr;
}
#endif
