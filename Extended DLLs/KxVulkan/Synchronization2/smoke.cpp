#include <windows.h>
#include <vulkan/vulkan_core.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const char LayerName[] = "VK_LAYER_KHRONOS_synchronization2";
static const char ExtensionName[] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
static const uint32_t FillPattern = 0x12345678;
static const size_t BufferSize = sizeof(FillPattern);

static void Require(bool Condition, const char *Message)
{
	if (!Condition) {
		std::fprintf(stderr, "%s\n", Message);
		std::exit(EXIT_FAILURE);
	}
}

static void Check(VkResult Result, const char *Operation)
{
	if (Result != VK_SUCCESS) {
		std::fprintf(stderr, "%s returned %d\n", Operation, static_cast<int>(Result));
		std::exit(EXIT_FAILURE);
	}
}

template <typename Proc>
static Proc RequireProc(PFN_vkVoidFunction Address, const char *Name)
{
	Require(Address != nullptr, Name);
	return reinterpret_cast<Proc>(Address);
}

#define LOAD_INSTANCE_PROC(Name) \
	const auto Name = RequireProc<PFN_##Name>(GetInstanceProcAddr(Instance, #Name), #Name)
#define LOAD_DEVICE_PROC(Name) \
	const auto Name = RequireProc<PFN_##Name>(GetDeviceProcAddr(Device, #Name), #Name)
#define CHECK_VK(Name, ...) Check(Name(__VA_ARGS__), #Name)

int main(int Argc, char **Argv)
{
	const bool NativeProbe = Argc == 2 && std::strcmp(Argv[1], "--native") == 0;
	const bool EnvironmentLayer = Argc == 2 && std::strcmp(Argv[1], "--environment") == 0;
	Require(Argc == 1 || NativeProbe || EnvironmentLayer, "Expected no arguments, --native, or --environment.");

	const HMODULE Loader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	Require(Loader != nullptr, "Could not load the system vulkan-1.dll.");
	const auto GetInstanceProcAddr =
		reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(Loader, "vkGetInstanceProcAddr"));
	Require(GetInstanceProcAddr != nullptr, "The system loader has no vkGetInstanceProcAddr.");

	VkInstance Instance = VK_NULL_HANDLE;
	LOAD_INSTANCE_PROC(vkEnumerateInstanceLayerProperties);
	LOAD_INSTANCE_PROC(vkCreateInstance);

	if (!NativeProbe) {
		uint32_t LayerCount = 0;
		CHECK_VK(vkEnumerateInstanceLayerProperties, &LayerCount, nullptr);
		std::vector<VkLayerProperties> Layers(LayerCount);
		CHECK_VK(vkEnumerateInstanceLayerProperties, &LayerCount, Layers.data());
		bool FoundLayer = false;
		for (const auto &Layer : Layers) {
			if (std::strcmp(Layer.layerName, LayerName) == 0) {
				FoundLayer = true;
				break;
			}
		}
		Require(FoundLayer, "The system loader did not discover the Synchronization2 layer.");
	}

	VkApplicationInfo AppInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
	AppInfo.pApplicationName = "Kex8 Synchronization2 smoke test";
	AppInfo.apiVersion = VK_API_VERSION_1_0;
	const char *EnabledLayer = LayerName;
	VkInstanceCreateInfo InstanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	InstanceInfo.pApplicationInfo = &AppInfo;
	if (!NativeProbe && !EnvironmentLayer) {
		InstanceInfo.enabledLayerCount = 1;
		InstanceInfo.ppEnabledLayerNames = &EnabledLayer;
	}
	CHECK_VK(vkCreateInstance, &InstanceInfo, nullptr, &Instance);

	LOAD_INSTANCE_PROC(vkDestroyInstance);
	LOAD_INSTANCE_PROC(vkEnumeratePhysicalDevices);
	LOAD_INSTANCE_PROC(vkGetPhysicalDeviceProperties);
	LOAD_INSTANCE_PROC(vkGetPhysicalDeviceQueueFamilyProperties);
	LOAD_INSTANCE_PROC(vkGetPhysicalDeviceMemoryProperties);
	LOAD_INSTANCE_PROC(vkEnumerateDeviceExtensionProperties);
	LOAD_INSTANCE_PROC(vkCreateDevice);
	const auto GetDeviceProcAddr =
		RequireProc<PFN_vkGetDeviceProcAddr>(GetInstanceProcAddr(Instance, "vkGetDeviceProcAddr"), "vkGetDeviceProcAddr");

	uint32_t DeviceCount = 0;
	CHECK_VK(vkEnumeratePhysicalDevices, Instance, &DeviceCount, nullptr);
	Require(DeviceCount > 0, "The Vulkan instance has no physical devices.");
	std::vector<VkPhysicalDevice> PhysicalDevices(DeviceCount);
	CHECK_VK(vkEnumeratePhysicalDevices, Instance, &DeviceCount, PhysicalDevices.data());

	const VkPhysicalDevice PhysicalDevice = PhysicalDevices.front();
	VkPhysicalDeviceProperties Properties{};
	vkGetPhysicalDeviceProperties(PhysicalDevice, &Properties);
	std::printf("Device: %s (Vulkan %u.%u.%u)\n", Properties.deviceName, VK_API_VERSION_MAJOR(Properties.apiVersion),
		VK_API_VERSION_MINOR(Properties.apiVersion), VK_API_VERSION_PATCH(Properties.apiVersion));

	uint32_t ExtensionCount = 0;
	const char *ExtensionLayer = NativeProbe ? nullptr : LayerName;
	CHECK_VK(vkEnumerateDeviceExtensionProperties, PhysicalDevice, ExtensionLayer, &ExtensionCount, nullptr);
	std::vector<VkExtensionProperties> Extensions(ExtensionCount);
	CHECK_VK(vkEnumerateDeviceExtensionProperties, PhysicalDevice, ExtensionLayer, &ExtensionCount, Extensions.data());
	bool FoundExtension = false;
	for (const auto &Extension : Extensions) {
		if (std::strcmp(Extension.extensionName, ExtensionName) == 0) {
			FoundExtension = true;
			break;
		}
	}
	if (NativeProbe) {
		std::printf("Native VK_KHR_synchronization2: %s\n", FoundExtension ? "available" : "absent");
		vkDestroyInstance(Instance, nullptr);
		FreeLibrary(Loader);
		return EXIT_SUCCESS;
	}
	Require(FoundExtension, "The layer did not advertise VK_KHR_synchronization2.");

	uint32_t QueueFamilyCount = 0;
	vkGetPhysicalDeviceQueueFamilyProperties(PhysicalDevice, &QueueFamilyCount, nullptr);
	std::vector<VkQueueFamilyProperties> QueueFamilies(QueueFamilyCount);
	vkGetPhysicalDeviceQueueFamilyProperties(PhysicalDevice, &QueueFamilyCount, QueueFamilies.data());
	uint32_t QueueFamily = 0;
	for (; QueueFamily < QueueFamilyCount; ++QueueFamily) {
		const auto &Family = QueueFamilies[QueueFamily];
		if (Family.queueCount && (Family.queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT))) {
			break;
		}
	}
	Require(QueueFamily < QueueFamilyCount, "The physical device has no transfer-capable queue.");

	const float Priority = 1.0f;
	VkDeviceQueueCreateInfo QueueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
	QueueInfo.queueFamilyIndex = QueueFamily;
	QueueInfo.queueCount = 1;
	QueueInfo.pQueuePriorities = &Priority;
	VkPhysicalDeviceSynchronization2FeaturesKHR Feature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
	Feature.synchronization2 = VK_TRUE;
	const char *EnabledExtension = ExtensionName;
	VkDeviceCreateInfo DeviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
	DeviceInfo.pNext = &Feature;
	DeviceInfo.queueCreateInfoCount = 1;
	DeviceInfo.pQueueCreateInfos = &QueueInfo;
	DeviceInfo.enabledExtensionCount = 1;
	DeviceInfo.ppEnabledExtensionNames = &EnabledExtension;
	VkDevice Device = VK_NULL_HANDLE;
	CHECK_VK(vkCreateDevice, PhysicalDevice, &DeviceInfo, nullptr, &Device);

	LOAD_DEVICE_PROC(vkGetDeviceQueue);
	LOAD_DEVICE_PROC(vkCreateBuffer);
	LOAD_DEVICE_PROC(vkGetBufferMemoryRequirements);
	LOAD_DEVICE_PROC(vkAllocateMemory);
	LOAD_DEVICE_PROC(vkBindBufferMemory);
	LOAD_DEVICE_PROC(vkCreateCommandPool);
	LOAD_DEVICE_PROC(vkAllocateCommandBuffers);
	LOAD_DEVICE_PROC(vkBeginCommandBuffer);
	LOAD_DEVICE_PROC(vkCmdFillBuffer);
	LOAD_DEVICE_PROC(vkCmdPipelineBarrier2KHR);
	LOAD_DEVICE_PROC(vkEndCommandBuffer);
	LOAD_DEVICE_PROC(vkQueueSubmit2KHR);
	LOAD_DEVICE_PROC(vkCreateFence);
	LOAD_DEVICE_PROC(vkWaitForFences);
	LOAD_DEVICE_PROC(vkMapMemory);
	LOAD_DEVICE_PROC(vkInvalidateMappedMemoryRanges);
	LOAD_DEVICE_PROC(vkUnmapMemory);
	LOAD_DEVICE_PROC(vkDestroyFence);
	LOAD_DEVICE_PROC(vkDestroyCommandPool);
	LOAD_DEVICE_PROC(vkDestroyBuffer);
	LOAD_DEVICE_PROC(vkFreeMemory);
	LOAD_DEVICE_PROC(vkDestroyDevice);

	VkQueue Queue = VK_NULL_HANDLE;
	vkGetDeviceQueue(Device, QueueFamily, 0, &Queue);

	VkBufferCreateInfo BufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	BufferInfo.size = BufferSize;
	BufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	VkBuffer Buffer = VK_NULL_HANDLE;
	CHECK_VK(vkCreateBuffer, Device, &BufferInfo, nullptr, &Buffer);

	VkMemoryRequirements MemoryRequirements{};
	vkGetBufferMemoryRequirements(Device, Buffer, &MemoryRequirements);
	VkPhysicalDeviceMemoryProperties MemoryProperties{};
	vkGetPhysicalDeviceMemoryProperties(PhysicalDevice, &MemoryProperties);
	uint32_t MemoryType = 0;
	for (; MemoryType < MemoryProperties.memoryTypeCount; ++MemoryType) {
		if ((MemoryRequirements.memoryTypeBits & (1u << MemoryType)) &&
			(MemoryProperties.memoryTypes[MemoryType].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
			break;
		}
	}
	Require(MemoryType < MemoryProperties.memoryTypeCount, "The buffer has no host-visible memory type.");
	VkMemoryAllocateInfo MemoryInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	MemoryInfo.allocationSize = MemoryRequirements.size;
	MemoryInfo.memoryTypeIndex = MemoryType;
	VkDeviceMemory Memory = VK_NULL_HANDLE;
	CHECK_VK(vkAllocateMemory, Device, &MemoryInfo, nullptr, &Memory);
	CHECK_VK(vkBindBufferMemory, Device, Buffer, Memory, 0);

	VkCommandPoolCreateInfo PoolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	PoolInfo.queueFamilyIndex = QueueFamily;
	VkCommandPool Pool = VK_NULL_HANDLE;
	CHECK_VK(vkCreateCommandPool, Device, &PoolInfo, nullptr, &Pool);
	VkCommandBufferAllocateInfo CommandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	CommandInfo.commandPool = Pool;
	CommandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	CommandInfo.commandBufferCount = 1;
	VkCommandBuffer Command = VK_NULL_HANDLE;
	CHECK_VK(vkAllocateCommandBuffers, Device, &CommandInfo, &Command);

	VkCommandBufferBeginInfo BeginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	CHECK_VK(vkBeginCommandBuffer, Command, &BeginInfo);
	vkCmdFillBuffer(Command, Buffer, 0, BufferSize, FillPattern);
	VkMemoryBarrier2KHR Barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2_KHR};
	Barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT_KHR;
	Barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT_KHR;
	Barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT_KHR;
	Barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT_KHR;
	VkDependencyInfoKHR Dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO_KHR};
	Dependency.memoryBarrierCount = 1;
	Dependency.pMemoryBarriers = &Barrier;
	vkCmdPipelineBarrier2KHR(Command, &Dependency);
	CHECK_VK(vkEndCommandBuffer, Command);

	VkCommandBufferSubmitInfoKHR CommandSubmit{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO_KHR};
	CommandSubmit.commandBuffer = Command;
	CommandSubmit.deviceMask = 1;
	VkSubmitInfo2KHR Submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2_KHR};
	Submit.commandBufferInfoCount = 1;
	Submit.pCommandBufferInfos = &CommandSubmit;
	VkFenceCreateInfo FenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	VkFence Fence = VK_NULL_HANDLE;
	CHECK_VK(vkCreateFence, Device, &FenceInfo, nullptr, &Fence);
	CHECK_VK(vkQueueSubmit2KHR, Queue, 1, &Submit, Fence);
	CHECK_VK(vkWaitForFences, Device, 1, &Fence, VK_TRUE, 10000000000ULL);

	void *Mapped = nullptr;
	CHECK_VK(vkMapMemory, Device, Memory, 0, VK_WHOLE_SIZE, 0, &Mapped);
	if (!(MemoryProperties.memoryTypes[MemoryType].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
		VkMappedMemoryRange Range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
		Range.memory = Memory;
		Range.size = VK_WHOLE_SIZE;
		CHECK_VK(vkInvalidateMappedMemoryRanges, Device, 1, &Range);
	}
	uint32_t Readback = 0;
	std::memcpy(&Readback, Mapped, sizeof(Readback));
	vkUnmapMemory(Device, Memory);
	vkDestroyFence(Device, Fence, nullptr);
	vkDestroyCommandPool(Device, Pool, nullptr);
	vkDestroyBuffer(Device, Buffer, nullptr);
	vkFreeMemory(Device, Memory, nullptr);
	vkDestroyDevice(Device, nullptr);
	vkDestroyInstance(Instance, nullptr);
	FreeLibrary(Loader);

	Require(Readback == FillPattern, "GPU readback did not match the submitted pattern.");
	std::puts("Synchronization2 pipeline barrier, queue submission and GPU readback passed.");
	return EXIT_SUCCESS;
}
