///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     KexApi.h
//
// Abstract:
//
//     Services which KxDll.dll exports for the extended DLLs. A project which
//     uses them needs a ProjectReference to KxDll\KxDll.vcxproj.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

//
// Log: %AppData%\Kex8\<program>.log and the debug output. Component is the name
// of the DLL ("KxDw"); no line break is needed at the end of the message.
//
// Format: %ws for PCWSTR, %hs for PCSTR, %wZ for PUNICODE_STRING, %p, %lu, %08lX.
//
__declspec(dllimport) VOID __cdecl KexLogEvent(
	IN	PCWSTR	Component,
	IN	PCWSTR	Format,
	IN	...);

// TRUE if the program has KEX_Verbose=1.
__declspec(dllimport) BOOLEAN NTAPI KexLogIsVerbose(
	VOID);

//
// Whether the caller is part of Windows. AddressInsideModule is usually
// _ReturnAddress().
//
__declspec(dllimport) BOOLEAN NTAPI AshModuleIsWindowsModule(
	IN	LPCVOID	AddressInsideModule);

//
// Windows version spoofing (IFEO KEX_WinVerSpoof). KexQuerySpoofedVersion returns
// FALSE if the program sees the real version.
//
__declspec(dllimport) BOOLEAN NTAPI KexQuerySpoofedVersion(
	OUT	PULONG	Major OPTIONAL,
	OUT	PULONG	Minor OPTIONAL,
	OUT	PULONG	Build OPTIONAL,
	OUT	PUSHORT	ServicePack OPTIONAL);

__declspec(dllimport) LONG NTAPI KexVerifyVersionInfo(
	IN	PRTL_OSVERSIONINFOEXW	Information,
	IN	ULONG					TypeMask,
	IN	ULONGLONG				ConditionMask);

//
// PROC_THREAD_ATTRIBUTE_JOB_LIST: the jobs a child created with this attribute
// list has to be assigned to.
//
__declspec(dllimport) BOOLEAN NTAPI KexRememberJobList(
	IN	PVOID			AttributeList,
	IN	CONST HANDLE	*Jobs,
	IN	ULONG			Count);

__declspec(dllimport) VOID NTAPI KexForgetJobList(
	IN	PVOID	AttributeList);

// TRUE if the program has KEX_EnableD3D12=1 (x64 only).
__declspec(dllimport) BOOLEAN NTAPI KexIsD3D12On7Enabled(
	VOID);

__declspec(dllimport) BOOLEAN NTAPI KexIsVkd3dEnabled(VOID);

// TRUE if the program has KEX_DisableTls13=1.
__declspec(dllimport) BOOLEAN NTAPI KexIsTls13Disabled(
	VOID);

#ifdef __cplusplus
}
#endif

//
// A replacement of an existing function (Ext_<name>) is exported by forwards.c
// under the original name and ordinal. On x86 the linker has to be told which
// decorated symbol that is; ArgumentBytes is the stack size of the arguments.
//
#ifndef KEX_REPLACEMENT
#  ifdef _M_X64
#    define KEX_REPLACEMENT(Name, ArgumentBytes)
#  else
#    define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#  endif
#endif
