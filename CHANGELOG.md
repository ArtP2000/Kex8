# Changelog

## 1.0.1 (2027-01-02)

- Adds experimental Direct3D 12 through Wine VKD3D 2.2 for x86 and x64 applications. The installer bundles both libraries, and the **Advanced options** dialog lets each application select a D3D12 backend.
- Rejects unsupported DXGI swap chain formats and preserves the current back buffers if a resize fails in the Wine VKD3D backend.
- Adds a VKD3D test application covering D3D12 device creation, GPU readback and windowed presentation. Moves the library build files to `Tools` for separate rebuilds.
- Fixes Debug linking on x86 and x64.
- Installs the x64 and x86 copies of `KxDll.dll` in `System32` and `SysWOW64`, respectively, and provides the Schannex source through the release source archive.

## 1.0.0

First public release of Kex8.

- Runs selected x86 and x64 applications on Windows 8.1 x64 with Update by extending Win32 and WinRT APIs.
- Adds per-file compatibility settings in Explorer for executables and MSI packages, with application management in Kex8 Configuration.
- Supports per-application Windows version reporting and compatibility settings inherited by child processes.
- Implements `GetTempPath2` behavior for LocalSystem and returns Windows 8.1 process mitigation options in the 128-bit format requested by newer applications.
- Adds Schannel client TLS 1.3, bundled ICU and DirectWrite Core, and experimental x64 Direct3D 12 support through D3D12 On 7.
- Refreshes the Schannex root certificate bundle from Mozilla NSS.
- Includes a Windows installer and uninstaller, application logs, and static import diagnostics.
