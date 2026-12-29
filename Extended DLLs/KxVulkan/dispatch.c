#include <Kex8Nt.h>
#include <string.h>
#include "kxvulkan.h"

typedef KXVULKAN_PROC (WINAPI *VK_GET_INSTANCE_PROC_ADDR)(struct VkInstance_T *, PCSTR);
typedef KXVULKAN_PROC (WINAPI *VK_GET_DEVICE_PROC_ADDR)(struct VkDevice_T *, PCSTR);

typedef struct _KXVULKAN_ALIAS {
	ANSI_STRING Core;
	ANSI_STRING Khr;
} KXVULKAN_ALIAS;

#define KXVULKAN_PROMOTED_COMMAND(Name) \
	{ RTL_CONSTANT_STRING(#Name), RTL_CONSTANT_STRING(#Name "KHR") }

STATIC CONST KXVULKAN_ALIAS Properties2Aliases[] = {
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceFeatures2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceProperties2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceFormatProperties2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceImageFormatProperties2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceQueueFamilyProperties2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceMemoryProperties2),
	KXVULKAN_PROMOTED_COMMAND(vkGetPhysicalDeviceSparseImageFormatProperties2),
};

STATIC CONST KXVULKAN_ALIAS DynamicRenderingAliases[] = {
	KXVULKAN_PROMOTED_COMMAND(vkCmdBeginRendering),
	KXVULKAN_PROMOTED_COMMAND(vkCmdEndRendering),
};

STATIC PCSTR KxVulkanFindAlias(
	IN	PCSTR					Name,
	IN	CONST KXVULKAN_ALIAS	*Aliases,
	IN	ULONG					Count,
	IN	BOOL					CoreEnabled,
	IN	BOOL					KhrEnabled)
{
	ANSI_STRING Requested;
	ULONG Index;

	RtlInitAnsiString(&Requested, Name);
	for (Index = 0; Index < Count; ++Index) {
		CONST KXVULKAN_ALIAS *Alias = &Aliases[Index];
		if (KhrEnabled && Requested.Length == Alias->Core.Length &&
			memcmp(Requested.Buffer, Alias->Core.Buffer, Requested.Length) == 0) {
			return Alias->Khr.Buffer;
		}

		if (CoreEnabled && Requested.Length == Alias->Khr.Length &&
			memcmp(Requested.Buffer, Alias->Khr.Buffer, Requested.Length) == 0) {
			return Alias->Core.Buffer;
		}
	}

	return NULL;
}

STATIC PVOID KxVulkanGetLoaderExport(
	IN	HMODULE			Loader,
	IN	PANSI_STRING	Name)
{
	PVOID Address;

	// The low bits of handles for resource or data-file mappings are tagged.
	if (Loader == NULL || ((ULONG_PTR) Loader & 3) != 0 ||
		!NT_SUCCESS(LdrGetProcedureAddress(Loader, Name, 0, &Address))) {
		return NULL;
	}

	return Address;
}

KXVULKAN_PROC WINAPI KxVulkanResolveInstanceCommand(
	IN	HMODULE					Loader,
	IN	struct VkInstance_T		*Instance OPTIONAL,
	IN	PCSTR					Name,
	IN	DWORD					EnabledPaths)
{
	STATIC ANSI_STRING ExportName = RTL_CONSTANT_STRING("vkGetInstanceProcAddr");
	VK_GET_INSTANCE_PROC_ADDR GetInstanceProcAddr;
	KXVULKAN_PROC Command;
	PCSTR Alternate;

	if (Name == NULL || *Name == '\0') {
		return NULL;
	}

	GetInstanceProcAddr = (VK_GET_INSTANCE_PROC_ADDR) KxVulkanGetLoaderExport(Loader, &ExportName);
	if (GetInstanceProcAddr == NULL) {
		return NULL;
	}

	Command = GetInstanceProcAddr(Instance, Name);
	if (Command != NULL || Instance == NULL ||
		(EnabledPaths & (KXVULKAN_PROPERTIES2_CORE | KXVULKAN_PROPERTIES2_KHR)) == 0) {
		return Command;
	}

	Alternate = KxVulkanFindAlias(Name, Properties2Aliases, ARRAYSIZE(Properties2Aliases),
		(EnabledPaths & KXVULKAN_PROPERTIES2_CORE) != 0,
		(EnabledPaths & KXVULKAN_PROPERTIES2_KHR) != 0);

	return Alternate ? GetInstanceProcAddr(Instance, Alternate) : NULL;
}

KXVULKAN_PROC WINAPI KxVulkanResolveDeviceCommand(
	IN	HMODULE					Loader,
	IN	struct VkInstance_T		*Instance OPTIONAL,
	IN	struct VkDevice_T		*Device,
	IN	PCSTR					Name,
	IN	DWORD					EnabledPaths)
{
	STATIC ANSI_STRING ExportName = RTL_CONSTANT_STRING("vkGetDeviceProcAddr");
	VK_GET_DEVICE_PROC_ADDR GetDeviceProcAddr;
	KXVULKAN_PROC Command;
	PCSTR Alternate;

	if (Device == NULL || Name == NULL || *Name == '\0') {
		return NULL;
	}

	GetDeviceProcAddr = (VK_GET_DEVICE_PROC_ADDR) KxVulkanGetLoaderExport(Loader, &ExportName);
	if (GetDeviceProcAddr == NULL && Instance != NULL) {
		GetDeviceProcAddr = (VK_GET_DEVICE_PROC_ADDR)
			KxVulkanGetInstanceCommand(Loader, Instance, "vkGetDeviceProcAddr");
	}

	if (GetDeviceProcAddr == NULL) {
		return NULL;
	}

	Command = GetDeviceProcAddr(Device, Name);
	if (Command != NULL ||
		(EnabledPaths & (KXVULKAN_DYNAMIC_RENDERING_CORE | KXVULKAN_DYNAMIC_RENDERING_KHR)) == 0) {
		return Command;
	}

	Alternate = KxVulkanFindAlias(Name, DynamicRenderingAliases, ARRAYSIZE(DynamicRenderingAliases),
		(EnabledPaths & KXVULKAN_DYNAMIC_RENDERING_CORE) != 0,
		(EnabledPaths & KXVULKAN_DYNAMIC_RENDERING_KHR) != 0);

	return Alternate ? GetDeviceProcAddr(Device, Alternate) : NULL;
}

KXVULKAN_PROC WINAPI KxVulkanGetInstanceCommand(
	IN	HMODULE					Loader,
	IN	struct VkInstance_T		*Instance OPTIONAL,
	IN	PCSTR					Name)
{
	return KxVulkanResolveInstanceCommand(Loader, Instance, Name, 0);
}

KXVULKAN_PROC WINAPI KxVulkanGetDeviceCommand(
	IN	HMODULE					Loader,
	IN	struct VkInstance_T		*Instance OPTIONAL,
	IN	struct VkDevice_T		*Device,
	IN	PCSTR					Name)
{
	return KxVulkanResolveDeviceCommand(Loader, Instance, Device, Name, 0);
}
