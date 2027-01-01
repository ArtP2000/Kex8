/* Win32 Vulkan presentation adapted from Wine's dlls/dxgi/swapchain.c.
 * Copyright 2008 Henri Verbeet for CodeWeavers
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifdef KEX_WINE_VKD3D
#define COBJMACROS
#include "winevkd3d.h"

struct KX_WINE_SWAPCHAIN {
    ID3D12CommandQueue *queue;
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFence fence;
    VkCommandPool pool;
    VkCommandBuffer command;
    VkExtent2D source_extent;
    VkExtent2D target_extent;
    VkFormat target_format;
    UINT buffer_count;
    VkImage sources[DXGI_MAX_SWAP_CHAIN_BUFFERS];
    VkImage targets[DXGI_MAX_SWAP_CHAIN_BUFFERS];
    PFN_vkGetDeviceProcAddr get_device_proc;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR get_surface_caps;
    PFN_vkCreateSwapchainKHR create_swapchain;
    PFN_vkGetSwapchainImagesKHR get_swapchain_images;
    PFN_vkd3d_acquire_vk_queue acquire_queue;
    PFN_vkd3d_release_vk_queue release_queue;
    PFN_vkDestroySurfaceKHR destroy_surface;
    PFN_vkDestroySwapchainKHR destroy_swapchain;
    PFN_vkDestroyFence destroy_fence;
    PFN_vkDestroyCommandPool destroy_pool;
    PFN_vkResetFences reset_fences;
    PFN_vkAcquireNextImageKHR acquire_image;
    PFN_vkWaitForFences wait_fences;
    PFN_vkQueuePresentKHR queue_present;
    PFN_vkQueueWaitIdle queue_wait_idle;
    PFN_vkQueueSubmit queue_submit;
    PFN_vkResetCommandBuffer reset_command;
    PFN_vkBeginCommandBuffer begin_command;
    PFN_vkEndCommandBuffer end_command;
    PFN_vkCmdPipelineBarrier barrier;
    PFN_vkCmdBlitImage blit;
    BOOL check_extent;
    BOOL invalid;
};

/* Attach the Vulkan image lifetime to the DXGI buffer returned to the application. */
typedef struct KX_WINE_IMAGE {
    IUnknown iface;
    LONG refs;
    ID3D12Device *owner;
    VkDevice device;
    VkImage image;
    VkDeviceMemory memory;
    PFN_vkDestroyImage destroy_image;
    PFN_vkFreeMemory free_memory;
} KX_WINE_IMAGE;

static const GUID image_owner_key = {0x00f35bd8, 0x5a67, 0x4572, {0x8b, 0x22, 0x5f, 0x4a, 0x94, 0xc6, 0x80, 0x2e}};

static ULONG STDMETHODCALLTYPE image_addref(IUnknown *iface)
{
    KX_WINE_IMAGE *image = CONTAINING_RECORD(iface, KX_WINE_IMAGE, iface);
    return InterlockedIncrement(&image->refs);
}

static HRESULT STDMETHODCALLTYPE image_query(IUnknown *iface, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!IsEqualIID(iid, &IID_IUnknown))
        return E_NOINTERFACE;
    *out = iface;
    image_addref(iface);
    return S_OK;
}

static ULONG STDMETHODCALLTYPE image_release(IUnknown *iface)
{
    KX_WINE_IMAGE *image = CONTAINING_RECORD(iface, KX_WINE_IMAGE, iface);
    LONG refs = InterlockedDecrement(&image->refs);
    if (!refs) {
        if (image->image)
            image->destroy_image(image->device, image->image, NULL);
        if (image->memory)
            image->free_memory(image->device, image->memory, NULL);
        ID3D12Device_Release(image->owner);
        HeapFree(GetProcessHeap(), 0, image);
    }
    return refs;
}

static IUnknownVtbl image_vtable = {image_query, image_addref, image_release};

static HRESULT present_result(VkResult result)
{
    switch (result) {
    case VK_SUCCESS:
    case VK_SUBOPTIMAL_KHR:
        return S_OK;
    case VK_ERROR_OUT_OF_DATE_KHR:
    case VK_ERROR_SURFACE_LOST_KHR:
        return DXGI_STATUS_OCCLUDED;
    case VK_ERROR_DEVICE_LOST:
        return DXGI_ERROR_DEVICE_REMOVED;
    case VK_ERROR_OUT_OF_HOST_MEMORY:
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return E_OUTOFMEMORY;
    default:
        return DXGI_ERROR_UNSUPPORTED;
    }
}

static VkResult wait_present_queue(KX_WINE_SWAPCHAIN *sc)
{
    VkQueue queue = sc->acquire_queue(sc->queue);
    if (!queue)
        return VK_ERROR_DEVICE_LOST;
    VkResult result = sc->queue_wait_idle(queue);
    sc->release_queue(sc->queue);
    return result;
}

void KxWineDestroySwapchain(KX_WINE_SWAPCHAIN *sc)
{
    if (!sc)
        return;
    if (sc->swapchain)
        wait_present_queue(sc);
    if (sc->pool)
        sc->destroy_pool(sc->device, sc->pool, NULL);
    if (sc->fence)
        sc->destroy_fence(sc->device, sc->fence, NULL);
    if (sc->swapchain)
        sc->destroy_swapchain(sc->device, sc->swapchain, NULL);
    if (sc->surface)
        sc->destroy_surface(sc->instance, sc->surface, NULL);
    HeapFree(GetProcessHeap(), 0, sc);
}

static VkFormat back_buffer_format(const DXGI_SWAP_CHAIN_DESC1 *desc)
{
    if (desc->BufferCount < 2 || desc->BufferCount > DXGI_MAX_SWAP_CHAIN_BUFFERS ||
            desc->SampleDesc.Count != 1 || desc->SampleDesc.Quality || !desc->Width || !desc->Height)
        return VK_FORMAT_UNDEFINED;

    switch (desc->Format) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

static HRESULT create_back_buffers(KX_WINE_SWAPCHAIN *sc, ID3D12Device *device,
    VkFormat format, const DXGI_SWAP_CHAIN_DESC1 *desc, ID3D12Resource **buffers, VkImage *images)
{
    PFN_vkGetInstanceProcAddr get_instance = KxWineVulkan();
    PFN_vkd3d_create_image_resource wrap_image =
        (PFN_vkd3d_create_image_resource)KxWineVkd3dProc("vkd3d_create_image_resource");
    PFN_vkGetPhysicalDeviceMemoryProperties memory_properties =
        (PFN_vkGetPhysicalDeviceMemoryProperties)get_instance(sc->instance, "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkGetPhysicalDeviceImageFormatProperties image_properties =
        (PFN_vkGetPhysicalDeviceImageFormatProperties)get_instance(sc->instance, "vkGetPhysicalDeviceImageFormatProperties");
    PFN_vkGetPhysicalDeviceFormatProperties format_properties =
        (PFN_vkGetPhysicalDeviceFormatProperties)get_instance(sc->instance, "vkGetPhysicalDeviceFormatProperties");
    if (!wrap_image || !memory_properties || !image_properties || !format_properties)
        return DXGI_ERROR_UNSUPPORTED;
#define DEVICE_PROC(fn) PFN_##fn fn = (PFN_##fn)sc->get_device_proc(sc->device, #fn); if (!fn) return DXGI_ERROR_UNSUPPORTED
    DEVICE_PROC(vkCreateImage);
    DEVICE_PROC(vkDestroyImage);
    DEVICE_PROC(vkGetImageMemoryRequirements);
    DEVICE_PROC(vkAllocateMemory);
    DEVICE_PROC(vkFreeMemory);
    DEVICE_PROC(vkBindImageMemory);
#undef DEVICE_PROC

    VkImageCreateInfo create = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D, .format = format,
        .extent = {desc->Width, desc->Height, 1},
        .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    struct vkd3d_image_resource_create_info resource = {
        .type = VKD3D_STRUCTURE_TYPE_IMAGE_RESOURCE_CREATE_INFO,
        .desc = {
            .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
            .Width = desc->Width, .Height = desc->Height, .DepthOrArraySize = 1, .MipLevels = 1,
            .Format = desc->Format, .SampleDesc = {1, 0}, .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
            .Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
        },
        .flags = VKD3D_RESOURCE_INITIAL_STATE_TRANSITION | VKD3D_RESOURCE_PRESENT_STATE_TRANSITION,
        .present_state = D3D12_RESOURCE_STATE_COPY_SOURCE,
    };
    if (desc->BufferUsage & DXGI_USAGE_SHADER_INPUT)
        create.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (desc->BufferUsage & DXGI_USAGE_UNORDERED_ACCESS) {
        create.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        resource.desc.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    }

    VkFormatProperties features;
    format_properties(sc->physical, format, &features);
    if (!(features.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT))
        return DXGI_ERROR_UNSUPPORTED;

    VkImageFormatProperties limits;
    VkResult supported = image_properties(sc->physical, format, create.imageType, create.tiling, create.usage, 0, &limits);
    if (supported != VK_SUCCESS)
        return present_result(supported);
    if (desc->Width > limits.maxExtent.width || desc->Height > limits.maxExtent.height)
        return DXGI_ERROR_INVALID_CALL;

    VkPhysicalDeviceMemoryProperties memory;
    memory_properties(sc->physical, &memory);

    for (UINT index = 0; index < desc->BufferCount; ++index) {
        KX_WINE_IMAGE *owner = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*owner));
        if (!owner)
            return E_OUTOFMEMORY;
        owner->iface.lpVtbl = &image_vtable;
        owner->refs = 1;
        owner->owner = device;
        owner->device = sc->device;
        owner->destroy_image = vkDestroyImage;
        owner->free_memory = vkFreeMemory;
        ID3D12Device_AddRef(device);
        VkResult vr = vkCreateImage(sc->device, &create, NULL, &owner->image);
        if (vr == VK_SUCCESS) {
            VkMemoryRequirements requirements;
            vkGetImageMemoryRequirements(sc->device, owner->image, &requirements);
            uint32_t type = UINT32_MAX;
            for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if (!(requirements.memoryTypeBits & (1u << i)))
                    continue;
                if (type == UINT32_MAX)
                    type = i;
                if (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
                    type = i;
                    break;
                }
            }
            VkMemoryAllocateInfo allocate = {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .allocationSize = requirements.size,
                .memoryTypeIndex = type,
            };
            vr = type == UINT32_MAX ? VK_ERROR_FEATURE_NOT_PRESENT :
                vkAllocateMemory(sc->device, &allocate, NULL, &owner->memory);
        }
        if (vr == VK_SUCCESS)
            vr = vkBindImageMemory(sc->device, owner->image, owner->memory, 0);
        HRESULT hr = present_result(vr);
        if (hr == S_OK) {
            resource.vk_image = owner->image;
            hr = wrap_image(device, &resource, &buffers[index]);
            if (SUCCEEDED(hr)) {
                hr = ID3D12Resource_SetPrivateDataInterface(buffers[index], &image_owner_key, &owner->iface);
                if (FAILED(hr)) {
                    ID3D12Resource_Release(buffers[index]);
                    buffers[index] = NULL;
                }
            }
            if (SUCCEEDED(hr))
                images[index] = owner->image;
        }
        image_release(&owner->iface);
        if (hr != S_OK)
            return hr;
    }
    return S_OK;
}

static HRESULT refresh_targets(KX_WINE_SWAPCHAIN *sc)
{
    VkSurfaceCapabilitiesKHR caps;
    VkResult result = sc->get_surface_caps(sc->physical, sc->surface, &caps);
    if (result != VK_SUCCESS)
        return present_result(result);
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
            !(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
        return DXGI_ERROR_UNSUPPORTED;

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        extent.width = max(caps.minImageExtent.width, min(sc->source_extent.width, caps.maxImageExtent.width));
        extent.height = max(caps.minImageExtent.height, min(sc->source_extent.height, caps.maxImageExtent.height));
    }
    if (!extent.width || !extent.height)
        return DXGI_STATUS_OCCLUDED;
    if (sc->swapchain && !sc->invalid && extent.width == sc->target_extent.width && extent.height == sc->target_extent.height) {
        sc->check_extent = FALSE;
        return S_OK;
    }

    VkSwapchainKHR old = sc->swapchain;
    if (old) {
        result = wait_present_queue(sc);
        if (result != VK_SUCCESS)
            return present_result(result);
    }

    VkSwapchainCreateInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = sc->surface,
        .minImageCount = max(sc->buffer_count, caps.minImageCount),
        .imageFormat = sc->target_format,
        .imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .presentMode = VK_PRESENT_MODE_FIFO_KHR,
        .clipped = VK_TRUE,
        .oldSwapchain = old,
    };
    if (caps.maxImageCount)
        info.minImageCount = min(info.minImageCount, caps.maxImageCount);

    VkSwapchainKHR swapchain;
    result = sc->create_swapchain(sc->device, &info, NULL, &swapchain);
    // Vulkan retires the previous target even when creation fails. The DXGI buffers are independent.
    if (old)
        sc->destroy_swapchain(sc->device, old, NULL);
    sc->swapchain = VK_NULL_HANDLE;
    if (result != VK_SUCCESS)
        return present_result(result);

    uint32_t count = ARRAYSIZE(sc->targets);
    result = sc->get_swapchain_images(sc->device, swapchain, &count, sc->targets);
    if (result != VK_SUCCESS || !count) {
        sc->destroy_swapchain(sc->device, swapchain, NULL);
        return result == VK_SUCCESS ? DXGI_ERROR_UNSUPPORTED : present_result(result);
    }
    sc->swapchain = swapchain;
    sc->target_extent = extent;
    sc->check_extent = FALSE;
    sc->invalid = FALSE;
    return S_OK;
}

HRESULT KxWineCreateSwapchain(ID3D12Device *device, ID3D12CommandQueue *queue, HWND window,
    const DXGI_SWAP_CHAIN_DESC1 *desc, ID3D12Resource **buffers, KX_WINE_SWAPCHAIN **out)
{
    PFN_vkGetInstanceProcAddr get_instance = KxWineVulkan();
    KX_WINE_SWAPCHAIN *sc;
    VkSurfaceFormatKHR *formats = NULL;
    HRESULT hr = DXGI_ERROR_UNSUPPORTED;
    uint32_t family, format_count = 0;
    VkBool32 supported;
    VkFormat format = back_buffer_format(desc);
    VkResult vr;

    *out = NULL;
    if (format == VK_FORMAT_UNDEFINED)
        return DXGI_ERROR_INVALID_CALL;
    if (!get_instance)
        return hr;

#define VKD3D_PROC(fn) PFN_##fn fn = (PFN_##fn)KxWineVkd3dProc(#fn); if (!fn) return hr
    VKD3D_PROC(vkd3d_instance_from_device);
    VKD3D_PROC(vkd3d_instance_get_vk_instance);
    VKD3D_PROC(vkd3d_get_vk_device);
    VKD3D_PROC(vkd3d_get_vk_physical_device);
    VKD3D_PROC(vkd3d_get_vk_queue_family_index);
    VKD3D_PROC(vkd3d_acquire_vk_queue);
    VKD3D_PROC(vkd3d_release_vk_queue);
#undef VKD3D_PROC

    sc = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*sc));
    if (!sc)
        return E_OUTOFMEMORY;
    sc->queue = queue;
    sc->acquire_queue = vkd3d_acquire_vk_queue;
    sc->release_queue = vkd3d_release_vk_queue;
    sc->instance = vkd3d_instance_get_vk_instance(vkd3d_instance_from_device(device));
    sc->device = vkd3d_get_vk_device(device);
    sc->physical = vkd3d_get_vk_physical_device(device);
    family = vkd3d_get_vk_queue_family_index(queue);

#define INSTANCE_PROC(fn) PFN_##fn fn = (PFN_##fn)get_instance(sc->instance, #fn); if (!fn) goto fail
    INSTANCE_PROC(vkGetDeviceProcAddr);
    INSTANCE_PROC(vkCreateWin32SurfaceKHR);
    INSTANCE_PROC(vkGetPhysicalDeviceSurfaceSupportKHR);
    INSTANCE_PROC(vkGetPhysicalDeviceSurfaceCapabilitiesKHR);
    INSTANCE_PROC(vkGetPhysicalDeviceSurfaceFormatsKHR);
    INSTANCE_PROC(vkGetPhysicalDeviceFormatProperties);
#undef INSTANCE_PROC
    sc->get_device_proc = vkGetDeviceProcAddr;
    sc->get_surface_caps = vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
    sc->destroy_surface = (PFN_vkDestroySurfaceKHR)get_instance(sc->instance, "vkDestroySurfaceKHR");
    if (!sc->destroy_surface)
        goto fail;

#define DEVICE_PROC(fn) PFN_##fn fn = (PFN_##fn)vkGetDeviceProcAddr(sc->device, #fn); if (!fn) goto fail
#define SAVE_DEVICE_PROC(field, fn) sc->field = (PFN_##fn)vkGetDeviceProcAddr(sc->device, #fn); if (!sc->field) goto fail
    DEVICE_PROC(vkCreateFence);
    DEVICE_PROC(vkCreateCommandPool);
    DEVICE_PROC(vkAllocateCommandBuffers);
    SAVE_DEVICE_PROC(create_swapchain, vkCreateSwapchainKHR);
    SAVE_DEVICE_PROC(get_swapchain_images, vkGetSwapchainImagesKHR);
    SAVE_DEVICE_PROC(destroy_swapchain, vkDestroySwapchainKHR);
    SAVE_DEVICE_PROC(destroy_fence, vkDestroyFence);
    SAVE_DEVICE_PROC(destroy_pool, vkDestroyCommandPool);
    SAVE_DEVICE_PROC(reset_fences, vkResetFences);
    SAVE_DEVICE_PROC(acquire_image, vkAcquireNextImageKHR);
    SAVE_DEVICE_PROC(wait_fences, vkWaitForFences);
    SAVE_DEVICE_PROC(queue_present, vkQueuePresentKHR);
    SAVE_DEVICE_PROC(queue_wait_idle, vkQueueWaitIdle);
    SAVE_DEVICE_PROC(queue_submit, vkQueueSubmit);
    SAVE_DEVICE_PROC(reset_command, vkResetCommandBuffer);
    SAVE_DEVICE_PROC(begin_command, vkBeginCommandBuffer);
    SAVE_DEVICE_PROC(end_command, vkEndCommandBuffer);
    SAVE_DEVICE_PROC(barrier, vkCmdPipelineBarrier);
    SAVE_DEVICE_PROC(blit, vkCmdBlitImage);
#undef SAVE_DEVICE_PROC
#undef DEVICE_PROC

    VkWin32SurfaceCreateInfoKHR surface_info = {
        .sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = (HINSTANCE)GetWindowLongPtrW(window, GWLP_HINSTANCE),
        .hwnd = window,
    };
    vr = vkCreateWin32SurfaceKHR(sc->instance, &surface_info, NULL, &sc->surface);
    if (vr != VK_SUCCESS) {
        hr = present_result(vr);
        goto fail;
    }
    if (vkGetPhysicalDeviceSurfaceSupportKHR(sc->physical, family, sc->surface, &supported) != VK_SUCCESS || !supported)
        goto fail;

    sc->source_extent.width = desc->Width;
    sc->source_extent.height = desc->Height;
    sc->buffer_count = desc->BufferCount;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(sc->physical, sc->surface, &format_count, NULL) != VK_SUCCESS || !format_count)
        goto fail;
    formats = HeapAlloc(GetProcessHeap(), 0, (SIZE_T)format_count * sizeof(*formats));
    if (!formats) {
        hr = E_OUTOFMEMORY;
        goto fail;
    }
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(sc->physical, sc->surface, &format_count, formats) != VK_SUCCESS)
        goto fail;
    VkFormatProperties properties;
    for (uint32_t index = 0; index < format_count; ++index) {
        VkFormat candidate = formats[index].format == VK_FORMAT_UNDEFINED ? format : formats[index].format;
        if (formats[index].colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            continue;
        vkGetPhysicalDeviceFormatProperties(sc->physical, candidate, &properties);
        if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
            continue;
        if (candidate == format || sc->target_format == VK_FORMAT_UNDEFINED)
            sc->target_format = candidate;
        if (candidate == format)
            break;
    }
    if (sc->target_format == VK_FORMAT_UNDEFINED)
        goto fail;

    hr = refresh_targets(sc);
    if (hr != S_OK)
        goto fail;
    VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    vr = vkCreateFence(sc->device, &fence_info, NULL, &sc->fence);
    VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = family,
    };
    if (vr == VK_SUCCESS)
        vr = vkCreateCommandPool(sc->device, &pool_info, NULL, &sc->pool);
    VkCommandBufferAllocateInfo command_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = sc->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1,
    };
    if (vr == VK_SUCCESS)
        vr = vkAllocateCommandBuffers(sc->device, &command_info, &sc->command);
    if (vr != VK_SUCCESS) {
        hr = present_result(vr);
        goto fail;
    }
    hr = create_back_buffers(sc, device, format, desc, buffers, sc->sources);
    if (hr != S_OK)
        goto fail;
    HeapFree(GetProcessHeap(), 0, formats);
    *out = sc;
    return S_OK;

fail:
    if (formats)
        HeapFree(GetProcessHeap(), 0, formats);
    KxWineDestroySwapchain(sc);
    for (UINT i = 0; i < desc->BufferCount; ++i) {
        if (buffers[i])
            ID3D12Resource_Release(buffers[i]);
        buffers[i] = NULL;
    }
    return hr;
}

HRESULT KxWineResizeBuffers(KX_WINE_SWAPCHAIN *sc, ID3D12Device *device,
    const DXGI_SWAP_CHAIN_DESC1 *desc, ID3D12Resource **buffers)
{
    VkFormat format = back_buffer_format(desc);
    if (format == VK_FORMAT_UNDEFINED)
        return DXGI_ERROR_INVALID_CALL;

    ID3D12Resource *new_buffers[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {0};
    VkImage new_images[DXGI_MAX_SWAP_CHAIN_BUFFERS] = {0};
    HRESULT hr = create_back_buffers(sc, device, format, desc, new_buffers, new_images);
    if (hr == S_OK) {
        // Publish only after every new DXGI buffer is ready. Refresh the native target at Present.
        for (UINT i = 0; i < ARRAYSIZE(new_buffers); ++i) {
            ID3D12Resource *old_buffer = buffers[i];
            buffers[i] = new_buffers[i];
            new_buffers[i] = old_buffer;
            sc->sources[i] = new_images[i];
        }
        sc->source_extent = (VkExtent2D){desc->Width, desc->Height};
        sc->buffer_count = desc->BufferCount;
        sc->check_extent = TRUE;
    }
    for (UINT i = 0; i < ARRAYSIZE(new_buffers); ++i) {
        if (new_buffers[i])
            ID3D12Resource_Release(new_buffers[i]);
    }
    return hr;
}

static VkResult record_blit(KX_WINE_SWAPCHAIN *sc, VkImage source, VkImage target)
{
    VkCommandBufferBeginInfo begin = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VkResult result = sc->reset_command(sc->command, 0);
    if (result != VK_SUCCESS)
        return result;
    result = sc->begin_command(sc->command, &begin);
    if (result != VK_SUCCESS)
        return result;

    VkImageMemoryBarrier barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = target, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
    };
    sc->barrier(sc->command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, NULL, 0, NULL, 1, &barrier);
    VkImageBlit region = {
        .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .srcOffsets = {{0, 0, 0}, {sc->source_extent.width, sc->source_extent.height, 1}},
        .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .dstOffsets = {{0, 0, 0}, {sc->target_extent.width, sc->target_extent.height, 1}},
    };
    sc->blit(sc->command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = 0;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    sc->barrier(sc->command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        0, 0, NULL, 0, NULL, 1, &barrier);
    return sc->end_command(sc->command);
}

HRESULT KxWinePresentImage(KX_WINE_SWAPCHAIN *sc, UINT buffer)
{
    uint32_t index;
    if (sc->check_extent || sc->invalid || !sc->swapchain) {
        HRESULT hr = refresh_targets(sc);
        if (hr != S_OK)
            return hr;
    }
    VkResult result = sc->reset_fences(sc->device, 1, &sc->fence);
    if (result != VK_SUCCESS)
        return present_result(result);
    result = sc->acquire_image(sc->device, sc->swapchain, UINT64_MAX, VK_NULL_HANDLE, sc->fence, &index);
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        sc->invalid = result == VK_ERROR_OUT_OF_DATE_KHR;
        return present_result(result);
    }
    sc->invalid = TRUE;
    result = sc->wait_fences(sc->device, 1, &sc->fence, VK_TRUE, UINT64_MAX);
    if (result == VK_SUCCESS)
        result = record_blit(sc, sc->sources[buffer], sc->targets[index]);
    if (result == VK_SUCCESS)
        result = sc->reset_fences(sc->device, 1, &sc->fence);
    if (result != VK_SUCCESS)
        return present_result(result);

    VkQueue queue = sc->acquire_queue(sc->queue);
    if (!queue)
        return DXGI_ERROR_DEVICE_REMOVED;
    VkSubmitInfo submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1, .pCommandBuffers = &sc->command,
    };
    VkPresentInfoKHR info = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .swapchainCount = 1, .pSwapchains = &sc->swapchain, .pImageIndices = &index,
    };
    result = sc->queue_submit(queue, 1, &submit, sc->fence);
    if (result == VK_SUCCESS)
        result = sc->wait_fences(sc->device, 1, &sc->fence, VK_TRUE, UINT64_MAX);
    if (result == VK_SUCCESS) {
        result = sc->queue_present(queue, &info);
        sc->invalid = result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR;
    }
    sc->release_queue(sc->queue);
    return present_result(result);
}
#endif
