# Changelog

## 1.0.0

First public release of Kex8.

- Runs selected x86 and x64 applications on Windows 8.1 x64 with Update by extending Win32 and WinRT APIs.
- Adds per-file compatibility settings in Explorer for executables and MSI packages, with application management in Kex8 Configuration.
- Supports per-application Windows version reporting and compatibility settings inherited by child processes.
- Implements `GetTempPath2` behavior for LocalSystem and returns Windows 8.1 process mitigation options in the 128-bit format requested by newer applications.
- Adds Schannel client TLS 1.3, bundled ICU and DirectWrite Core, and experimental x64 Direct3D 12 support through D3D12 On 7.
- Refreshes the Schannex root certificate bundle from Mozilla NSS.
- Includes a Windows installer and uninstaller, application logs, and static import diagnostics.
