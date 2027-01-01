# Wine VKD3D in Kex8

KxDx supports Direct3D 12 device creation and windowed DXGI presentation through WineHQ VKD3D 2.2. The backend loads the system or application Vulkan loader and matches an explicitly supplied DXGI adapter to its Vulkan device. It uses the installed driver's Vulkan features.

Open the application's EXE properties, enable Kex8, then select **Advanced options → Enable VKD3D for this program** and apply. Restart the application. Use one D3D12 backend per executable.

## Refresh the bundled libraries

The regular Kex8 build uses the headers and DLLs in `Prebuilt DLLs`. Setup installs the matching library alongside each `KxDx.dll`.

To regenerate both architectures, use CMake 3.28 or newer, Ninja, MinGW-w64 GCC, and WinFlexBison with Bison 3.8 and Flex 2.6 or newer. Use MSVCRT builds of MinGW-w64 for Windows 8.1. Run the refresh script from the repository root.

```cmd
powershell -NoProfile -ExecutionPolicy Bypass -File Tools\BuildVkd3d.ps1 -GccX64 C:\mingw64\bin\gcc.exe -GccX86 C:\mingw32\bin\gcc.exe -WinFlexBison C:\winflexbison
```

CMake obtains the pinned WineHQ sources, Vulkan headers, and SPIR-V headers. The script updates the two DLLs, the headers used by KxDx, and the license notices in `Prebuilt DLLs` after both builds succeed.

## Run the smoke test

After installing Kex8, enable VKD3D for the built smoke-test EXE in its properties and run it on Windows 8.1.

```cmd
Build\WineVkd3d\x64\Kex8WineVkd3dSmoke.exe --present
```

The test creates a D3D12 device through KxDx, serializes a root signature, submits a buffer copy and compares the bytes read back from the GPU. The presentation check clears frames, presents BGRA and RGBA swap chains, and resizes their back buffers.

The Wine path currently presents to HWNDs with FIFO and waits for the frame's D3D12 work before submitting the Vulkan blit. It shares the existing KxDx DXGI factory and swap-chain interfaces. Agility SDK loading and composition swap chains require separate work.

Source and license information is available in the [WineHQ VKD3D 2.2 announcement](https://list.winehq.org/hyperkitty/list/wine-announce%40list.winehq.org/thread/QBVNHPS2PLCJXA67ESIEY3XZP7BV4KRA/). The D3D12 and DXGI integration follows the [Wine D3D12 source](https://github.com/wine-mirror/wine/blob/master/dlls/d3d12/d3d12_main.c) and [Wine swap chain source](https://github.com/wine-mirror/wine/blob/master/dlls/dxgi/swapchain.c).
