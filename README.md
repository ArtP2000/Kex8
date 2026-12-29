# Kex8

Kex8 is an API compatibility layer for running selected Windows 10 desktop applications on Windows 8.1. It is based on work from VxKex by vxiiduu and VxKex NEXT by YuZhouRen86.

Version 1.0.0 (see [CHANGELOG.md](CHANGELOG.md)).

## Requirements

- Windows 8.1 x64 with Update (KB2919355).
- Administrator rights to install Kex8.
- Applications can be either 32-bit (x86) or 64-bit (x64). Compatibility depends on the application's version, its dependencies, and the features it uses.

## Install and enable Kex8

1. Download the setup executable from the repository's **Releases** page and run it. Setup installs Kex8 under **Program Files → Kex8**.
2. In File Explorer, open the target executable's **Properties** and select the **Kex8** tab. You can also use this tab on an MSI package or a shortcut to either file type.
3. Select **Enable Kex8 for this program**, then click **Apply**. Close any running instance and launch the application again.
4. To disable Kex8 for the application, clear the same checkbox and restart the application.

![The Kex8 tab in Firefox properties, with Kex8 enabled](Images/example.png)

Kex8 stores settings by full path. Open **Kex8 Configuration** from the Start menu to manage enabled applications, update an entry after a move, or check an executable for missing imports. If the application has a version check, you can select the Windows version it sees on the **Kex8** tab. Use one compatibility layer per executable.

To uninstall Kex8, close applications that use it and remove **Kex8** from **Control Panel → Programs and Features**.

## What Kex8 provides

- Additional Win32 and WinRT APIs for applications that expect a newer version of Windows. Kex8 redirects selected DLL imports and supplies fallbacks for some dynamic lookups.
- Per-application Windows version reporting, DirectWrite settings, and control over whether child processes inherit Kex8.
- TLS 1.3 for supported Schannel client applications, ICU for compatible Qt applications, and DirectWrite Core.
- Experimental Direct3D 12 support for x64 applications using a separately installed D3D12 On 7 runtime. See the [runtime setup instructions](Installer/D3D12On7.txt).
- Per-application VKD3D-Proton and DXVK, using a separately supplied DLL set. See the [VKD3D folder instructions](Installer/VKD3D.txt).
- Vulkan DLL imports and lookups use the loader selected by Windows, including loaders shipped with applications. KxVulkan provides optional runtime command resolution for a caller-supplied Vulkan loader.
- Loader diagnostics, crash logs, and an import checker.

## Chromium on Windows 8.1

Chromium 159.0.8154.113 (64-bit) running with Kex8.

![Chromium first-run screen with sign-in options](Images/chromium-firstrun.png)

*First launch.*

![About Chromium showing version 159.0.8154.113 (64-bit)](Images/chromium-verinfo.png)

*About Chromium.*

## Firefox on Windows 8.1

Firefox 162.0.2 (64-bit) running with Kex8.

![Firefox showing its New Tab page](Images/firefox.png)

*New Tab page.*

![About Mozilla Firefox showing version 162.0.2 (64-bit)](Images/firefox-verinfo.png)

*About Firefox.*

## Build from source

Install the MSVC v142 C++ toolset (Visual Studio 2019 or compatible Build Tools), the Windows 8.1 SDK, and the Windows 10 SDK 10.0.19041.0. Install [negruțiu's fork of NSIS 3](https://github.com/negrutiu/nsis/) to package the installer.

From a Command Prompt at the repository root, run

    Tools\Build.cmd
    Tools\Build.cmd Debug
    Tools\Build.cmd Release installer

The default is Release. The script builds both platforms under `Build\x64` and `Build\Win32`. The last command also creates `Installer\Kex8-Setup-<version>.exe`.

For a version bump, add an `## Unreleased` section to [CHANGELOG.md](CHANGELOG.md), then run `Tools\Release.cmd` with the new version.

| Path | Contents |
| --- | --- |
| [KxDll](KxDll/) | Loader and per-process compatibility settings |
| [Extended DLLs](Extended%20DLLs/) | API extensions, forwarders, and Schannex |
| [Common](Common/) and [Common Headers](Common%20Headers/) | Shared code, headers, and version resources |
| [KexShlEx](KexShlEx/) and [Kex8Cfg](Kex8Cfg/) | Explorer property page and configuration utility |
| [Kex8Svc](Kex8Svc/) and [KexPrep64](KexPrep64/) | Support service and process preparation helper |
| [Installer](Installer/) | NSIS setup and uninstaller |
| [Prebuilt DLLs](Prebuilt%20DLLs/) and [Import Libraries](Import%20Libraries/) | Runtime files and build dependencies |
| [Tools](Tools/) | Build, release, regeneration, and diagnostic scripts |

To regenerate forwarders after updating an extension's exports, run `Tools\GenDefs.cmd` with Python 3 on Windows 8.1 x64. `Tools\BuildIcu.py` and `Tools\MakeCaList.py` are used when refreshing the bundled ICU and certificate data.

Callers using KxVulkan explicitly can use [kxvulkan.h](Extended%20DLLs/KxVulkan/kxvulkan.h) to resolve commands through the actual loader. Pass the original loader's module handle and the corresponding Vulkan instance or device. A null instance selects global commands. The resolver returns the loader's result, including a null pointer for unavailable commands.

`KxVulkanResolveInstanceCommand` and `KxVulkanResolveDeviceCommand` also accept flags for the core and KHR command paths available to the caller. After a failed native lookup, they can try the equivalent name for physical-device properties queries or dynamic rendering. Set the flags from the API version and extensions used to create the handles. The dynamic rendering flags also require that the feature was enabled on the device.

Run `Tools\GenDefs.cmd Vulkan` to regenerate KxVulkan's compatibility forwarders from `System32\vulkan-1.dll` and `SysWOW64\vulkan-1.dll`. These exports serve existing callers that load KxVulkan by name. Ordinary Vulkan imports and runtime command resolution work independently of that list.

The [optional Synchronization2 build](Extended%20DLLs/KxVulkan/Synchronization2/README.md) supplies the Khronos `VK_KHR_synchronization2` layer. When the installer includes it, open **Advanced options** on the Kex8 tab for the application's EXE and select **Enable Vulkan Synchronization2**. Apply the settings and restart the application.

## Credits and third-party notices

See the [third-party notices](Installer/Licenses/THIRD-PARTY.txt) for upstream credits, ported components, and bundled license terms.
