///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     Kex8.h
//
// Abstract:
//
//     Definitions shared between all Kex8 components (core DLL, extended
//     DLLs, tools).
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Kex8Version.h"

//
// Registry. The key is always accessed in the 64-bit registry view
// (KEY_WOW64_64KEY), so 32-bit processes see the same values.
//
//   HKLM\SOFTWARE\Kex8
//     KexDir    REG_SZ    Installation directory, e.g. C:\Program Files\Kex8
//

#define KEX8_REGKEY_NT					L"\\Registry\\Machine\\SOFTWARE\\Kex8"
#define KEX8_REGVALUE_KEXDIR			L"KexDir"
#define KEX8_REGVALUE_VULKAN_SYNC2		L"VulkanSync2Installed"

//
// Switches for the behaviour of Kex8 as a whole, REG_DWORD values next to KexDir.
// Without the value a switch has its default; 0 turns it off, 1 on. They are
// there so that a change of behaviour can be undone on a PC without a new
// version, and so that a new one can be shipped switched off first.
//
#define KEX8_REGVALUE_INHERIT_SETTINGS	L"InheritSettings"		// children get the settings of the parent (0.3.6)
#define KEX8_REGVALUE_SHELL_RELAY		L"ShellRelay"			// cmd and PowerShell pass Kex8 on (0.3.6)
#define KEX8_REGVALUE_APISET_CONTRACTS	L"ApiSetContracts"		// missing API sets go to the host of the contract (0.3.6)
#define KEX8_REGVALUE_FOREIGN_HOOKS		L"ForeignHooks"			// hook system calls in front of a jump of another program (0.3.6)
#define KEX8_REGVALUE_FORWARDED_LOOKUPS	L"ForwardedLookups"		// GetProcAddress on kernel32 gets what only kernelbase has (0.3.8)
#define KEX8_REGVALUE_ELEVATED_CHILDREN	L"ElevatedChildren"		// programs started elevated get Kex8 through Kex8Svc (0.3.12)

//
// Extended DLLs live in %KexDir%\Kex64 (64-bit) and %KexDir%\Kex32 (32-bit).
//

#define KEX8_SUBDIR_64					L"\\Kex64"
#define KEX8_SUBDIR_32					L"\\Kex32"

//
// Per-program options, stored in the IFEO key of the program, next to
// VerifierDlls/GlobalFlag/VerifierFlags:
//
//   KEX_Verbose       REG_DWORD   1 = also log every rewritten image and import
//                                 (%AppData%\Kex8\<program>.log and DebugView).
//   KEX_WinVerSpoof   REG_DWORD   Windows version the program is told about:
//                                 one of the KEX8_WINVER_* values. Non-Windows
//                                 modules only; Windows DLLs see the real one.
//   KEX_DisableTls13  REG_DWORD   1 = use the Schannel of Windows 8.1 (no TLS 1.3).
//   KEX_DisableForChild REG_DWORD 1 = child processes do not inherit Kex8. One
//                                 which has an entry of its own still uses it.
//

#define KEX8_IFEO_VERBOSE				L"KEX_Verbose"
#define KEX8_IFEO_WINVER_SPOOF			L"KEX_WinVerSpoof"
#define KEX8_IFEO_DISABLE_TLS13			L"KEX_DisableTls13"
#define KEX8_IFEO_DISABLE_FOR_CHILD		L"KEX_DisableForChild"
#define KEX8_IFEO_ENABLE_D3D12			L"KEX_EnableD3D12"
#define KEX8_IFEO_ENABLE_VULKAN_SYNC2	L"KEX_EnableVulkanSync2"
#define KEX8_IFEO_ENABLE_VKD3D			L"KEX_EnableVkd3d"
#define KEX8_IFEO_LIMITED_MODE			L"KEX_LimitedMode"

//
// Values of KEX_LimitedMode, for programs of Windows which get only this from Kex8:
//   STARTER  they can start programs marked as subsystem 10.0
//   TLS      that, and their SSPI goes to KxSspi for TLS 1.2 and 1.3
//
#define KEX8_LIMITED_STARTER			1
#define KEX8_LIMITED_TLS				2
#define KEX8_LIMITED_MSI				3

#define KEX8_WINVER_NONE				0
#define KEX8_WINVER_7					1
#define KEX8_WINVER_8					2
#define KEX8_WINVER_81					3
#define KEX8_WINVER_10					4
#define KEX8_WINVER_11					5

//
// Child processes of a Kex8 program read this IFEO subkey instead of their own
// (see KxDll\propagte.c). It holds the same VerifierDlls, GlobalFlag and
// VerifierFlags values as the key of an enabled program. It does not exist for
// any real EXE; the installer creates it.
//

#define KEX8_IFEO_PROPAGATION_KEY		L"{Kex8PropagationVirtualKey}"
