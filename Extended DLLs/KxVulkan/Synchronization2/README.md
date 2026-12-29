# Synchronization2 for Kex8

This optional build packages the Khronos `VK_LAYER_KHRONOS_synchronization2` layer as a DLL and JSON manifest. The application's Vulkan loader discovers and activates the layer. The layer supplies `VK_KHR_synchronization2` and defers to native driver support by default.

## Build and test

Use CMake 3.28 or later, Git, Visual Studio 2019 with MSVC v142, the Windows 8.1 SDK, and the Windows 10 SDK 10.0.19041.0 for the UCRT. CMake checks out the pinned Vulkan-ExtensionLayer, Vulkan-Headers and Vulkan-Utility-Libraries revisions.

Run from the repository root.

```cmd
cmake -S "Extended DLLs/KxVulkan/Synchronization2" -B Build/VulkanSync2/x64 -G "Visual Studio 16 2019" -A x64,version=8.1 -T v142,host=x64
cmake --build Build/VulkanSync2/x64 --config Release -- /p:TargetUniversalCRTVersion=10.0.19041.0
ctest --test-dir Build/VulkanSync2/x64 -C Release --output-on-failure -V
```

For x86, use `-A Win32,version=8.1` and `Build/VulkanSync2/x86`. Each build places its DLL, manifest, and license texts in `layer/Release` under the corresponding build directory. Keep these files together when distributing the layer.

The tests report whether the driver advertises the extension on its own, then activate the layer through instance creation and through the process environment. Both activation tests record a Synchronization2 barrier, submit a real command buffer using `vkQueueSubmit2KHR`, and check the GPU's buffer data.

## Package with Kex8

After building Release for both architectures, run `Tools\Build.cmd Release installer`. Setup includes both layer builds and registers them as explicit layers for the matching Vulkan loader architectures. In Kex8 Properties, open **Advanced options** and select **Enable Vulkan Synchronization2**. Apply the settings to request the installed layer at the next launch of the selected EXE. Kex8 honors a custom `VK_LAYER_PATH` supplied by the program launcher. An application that uses such a search path can request the layer using the launch method below.

## Run from the build directory

Use a batch file with the layer directory for the application's architecture.

```cmd
@echo off
setlocal
set "VK_LAYER_PATH=C:\path\to\Kex8\Build\VulkanSync2\x64\layer\Release"
set "VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_synchronization2"
"C:\path\to\application.exe" %*
endlocal
```

Applications that control instance creation can also request the layer by name. See the [Khronos Synchronization2 layer documentation](https://github.com/KhronosGroup/Vulkan-ExtensionLayer/blob/main/docs/synchronization2_layer.md).
