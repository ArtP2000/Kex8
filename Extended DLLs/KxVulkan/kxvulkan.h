#ifndef KXVULKAN_H
#define KXVULKAN_H

#include <windows.h>

struct VkInstance_T;
struct VkDevice_T;

typedef void (WINAPI *KXVULKAN_PROC)(void);

// Select only command families usable with the supplied dispatch handles.
// PROPERTIES2_CORE requires the Vulkan 1.1 core path.
// PROPERTIES2_KHR requires VK_KHR_get_physical_device_properties2 enabled on Instance.
// Both DYNAMIC_RENDERING flags require dynamicRendering enabled on Device.
// Select the core flag for Vulkan 1.3 core or the KHR flag for
// VK_KHR_dynamic_rendering enabled on Device.
#define KXVULKAN_PROPERTIES2_CORE       0x0001UL
#define KXVULKAN_PROPERTIES2_KHR        0x0002UL
#define KXVULKAN_DYNAMIC_RENDERING_CORE 0x0004UL
#define KXVULKAN_DYNAMIC_RENDERING_KHR  0x0008UL

#ifdef __cplusplus
extern "C" {
#endif

// Keep Loader and the Vulkan dispatch handles alive while using the returned
// address. Loader is the HMODULE of the Vulkan loader that owns the handles.
// A NULL Instance requests a global command.
KXVULKAN_PROC WINAPI KxVulkanGetInstanceCommand(
	HMODULE Loader,
	struct VkInstance_T *Instance,
	const char *Name);

// The instance is optional if the loader exports vkGetDeviceProcAddr. When
// provided, it must own Device. Vulkan device commands require a live Device.
KXVULKAN_PROC WINAPI KxVulkanGetDeviceCommand(
	HMODULE Loader,
	struct VkInstance_T *Instance,
	struct VkDevice_T *Device,
	const char *Name);

// Try an equivalent core or KHR name when the native lookup returns NULL.
// EnabledPaths describes the context of this call and may be zero.
KXVULKAN_PROC WINAPI KxVulkanResolveInstanceCommand(
	HMODULE Loader,
	struct VkInstance_T *Instance,
	const char *Name,
	DWORD EnabledPaths);

KXVULKAN_PROC WINAPI KxVulkanResolveDeviceCommand(
	HMODULE Loader,
	struct VkInstance_T *Instance,
	struct VkDevice_T *Device,
	const char *Name,
	DWORD EnabledPaths);

#ifdef __cplusplus
}
#endif

#endif
