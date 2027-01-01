# Wine VKD3D test application

Build the test with the MSVC v142 toolset and the Windows 10 SDK. It uses the headers from the SDK and builds independently of `libvkd3d`.

```cmd
cmake -S Tests\WineVkd3d -B Build\Tests\WineVkd3d\x64 -G "Visual Studio 16 2019" -A x64 -DCMAKE_SYSTEM_VERSION=10.0.19041.0
cmake --build Build\Tests\WineVkd3d\x64 --config Release
cmake -S Tests\WineVkd3d -B Build\Tests\WineVkd3d\x86 -G "Visual Studio 16 2019" -A Win32 -DCMAKE_SYSTEM_VERSION=10.0.19041.0
cmake --build Build\Tests\WineVkd3d\x86 --config Release
```

On Windows 8.1, install Kex8 and enable **Kex8** and **Advanced options → Enable VKD3D for this program** in the properties of the test EXE for each architecture. Run the executable from a console to see the result. Exit code 0 indicates success.

```cmd
Build\Tests\WineVkd3d\x64\Release\Kex8Vkd3dTest.exe
```

The app checks D3D12 device creation, adapter LUIDs, root signatures and a GPU buffer copy. It opens BGRA and RGBA windows, draws four colors, resizes the window and verifies that rejected swap chain operations preserve the buffers. Use `--present` to skip the display pauses or `--device-only` to run without presentation. An explicit path to a KxDx test DLL can be supplied before the option when running against a staged build. With both backends disabled, use `--disabled` and that DLL path to test the D3D12 fallback.
