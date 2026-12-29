///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxdllp.h
//
// Abstract:
//
//     Private header of the Kex8 core DLL.
//
//     KxDll.dll is loaded into a process as an Application Verifier provider
//     (IFEO VerifierDlls), before any static imports of the EXE are resolved.
//     It only imports from ntdll.dll.
//
//     Responsibilities of the core:
//       - read the configuration (KexDir, per-program IFEO options)
//       - make the extended DLLs (%KexDir%\Kex32|Kex64) findable by the loader
//       - rewrite the import tables of the EXE and of every non-Windows DLL
//         which is mapped into the process (e.g. kernel32.dll -> kxbase.dll)
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Kex8Nt.h>
#include <Kex8.h>
#include <Kex8Elevation.h>
#include "childprep.h"


typedef struct _KEX8_DATA {
	BOOLEAN			Initialized;
	ULONG			Verbose;					// IFEO KEX_Verbose
	ULONG			WinVerSpoof;				// IFEO KEX_WinVerSpoof
	ULONG			DisableTls13;				// IFEO KEX_DisableTls13
	ULONG			DisableForChild;			// IFEO KEX_DisableForChild
	ULONG			EnableD3D12;				// IFEO KEX_EnableD3D12
	ULONG			EnableVulkanSync2;			// IFEO KEX_EnableVulkanSync2
	ULONG			EnableVkd3d;				// IFEO KEX_EnableVkd3d
	ULONG			LimitedMode;				// IFEO KEX_LimitedMode (KEX8_LIMITED_*)
	ULONG			DWriteMode;					// IFEO KEX_DWriteMode (KEX8_DWMODE_*)
	BOOLEAN			Relay;						// a shell of Windows which passes Kex8 on
	ULONG			TemporaryEntry;				// IFEO KEX_Temporary: started elevated by a Kex8 program (elevate.c)
	ULONG			Features;					// KEX8_FEATURE_*, from the switches in HKLM\SOFTWARE\Kex8

	PVOID			DllBase;					// base address of KxDll.dll

	//
	// NT path of the Windows directory, with a trailing backslash, e.g.
	// "\Device\HarddiskVolume2\Windows\". This is the form returned by
	// NtQueryVirtualMemory(MemoryMappedFilenameInformation), so mapped images
	// can be classified without converting their paths to DOS paths.
	//

	UNICODE_STRING	WinDirNt;

	//
	// Same, for %SystemRoot%\Temp\. Images in there are NOT considered to be
	// Windows components (installers often copy themselves to that directory).
	//

	UNICODE_STRING	WinTempDirNt;

	UNICODE_STRING	KexDir;						// C:\Program Files\Kex8
	UNICODE_STRING	Kex3264Dir;					// C:\Program Files\Kex8\Kex64

	WCHAR			WinDirNtBuffer[KEX8_PATH_CCH];
	WCHAR			WinTempDirNtBuffer[KEX8_PATH_CCH];
	WCHAR			KexDirBuffer[KEX8_PATH_CCH];
	WCHAR			Kex3264DirBuffer[KEX8_PATH_CCH];
} KEX8_DATA, *PKEX8_DATA;

EXTERN_C KEX8_DATA KexData;

//
// Offsets of ClientId.UniqueProcess and UniqueThread in the TEB.
//
#ifdef _M_X64
#  define KEX_CURRENT_PROCESS_ID()	((ULONG) __readgsqword(0x40))
#  define KEX_CURRENT_THREAD_ID()	((ULONG) __readgsqword(0x48))
#else
#  define KEX_CURRENT_PROCESS_ID()	((ULONG) __readfsdword(0x20))
#  define KEX_CURRENT_THREAD_ID()	((ULONG) __readfsdword(0x24))
#endif

//
// The switches of Kex8.h. A new change of behaviour which could go wrong on some
// PCs gets one, and may be left out of KEX8_FEATURES_DEFAULT for a version.
//
#define KEX8_FEATURE_INHERIT_SETTINGS		0x00000001
#define KEX8_FEATURE_SHELL_RELAY			0x00000002
#define KEX8_FEATURE_APISET_CONTRACTS		0x00000004
#define KEX8_FEATURE_FOREIGN_HOOKS			0x00000008
#define KEX8_FEATURE_FORWARDED_LOOKUPS		0x00000010
#define KEX8_FEATURE_ELEVATED_CHILDREN		0x00000020

#define KEX8_FEATURES_DEFAULT				0x0000003F

#define KexFeature(Feature)		((KexData.Features & (Feature)) != 0)

//
// The log: %AppData%\Kex8\<program>.log and the debug output (see log.c).
// KexLog always writes; KexLogVerbose only when KEX_Verbose=1.
//

VOID __cdecl KexLog(
	IN	PCSTR	Format,
	IN	...);

VOID __cdecl KexLogEvent(
	IN	PCWSTR	Component,
	IN	PCWSTR	Format,
	IN	...);

BOOLEAN NTAPI KexLogIsVerbose(
	VOID);

#define KexLogVerbose(...) do { if (KexData.Verbose) KexLog(__VA_ARGS__); } while (0)

//
// ash.c
//

#define KEX8_IMAGE_NAME_CCH 1024

typedef struct _KEX8_IMAGE_NAME {
	UNICODE_STRING	Name;
	WCHAR			Buffer[KEX8_IMAGE_NAME_CCH];
} KEX8_IMAGE_NAME, *PKEX8_IMAGE_NAME;

VOID KexGetBaseName(
	IN	PCUNICODE_STRING	Path,
	OUT	PUNICODE_STRING		BaseName);

NTSTATUS KexQueryImageName(
	IN	LPCVOID				Address,
	OUT	PKEX8_IMAGE_NAME	ImageName);

BOOLEAN KexIsWindowsImageName(
	IN	PCUNICODE_STRING	ImageName);

BOOLEAN NTAPI AshModuleIsWindowsModule(
	IN	LPCVOID	AddressInsideModule);

//
// cpiwbypa.c
//

VOID KexPatchSubsystemVersionCheck(
	VOID);

//
// harderr.c
//

NTSTATUS KexInstallHardErrorHandler(
	VOID);

//
// verspoof.c
//

BOOLEAN NTAPI KexQuerySpoofedVersion(
	OUT	PULONG	Major OPTIONAL,
	OUT	PULONG	Minor OPTIONAL,
	OUT	PULONG	Build OPTIONAL,
	OUT	PUSHORT	ServicePack OPTIONAL);

BOOLEAN KexQueryVersionOf(
	IN	ULONG	WinVer,
	OUT	PULONG	Major OPTIONAL,
	OUT	PULONG	Minor OPTIONAL,
	OUT	PULONG	Build OPTIONAL,
	OUT	PUSHORT	ServicePack OPTIONAL);

NTSTATUS NTAPI KexVerifyVersionInfo(
	IN	PRTL_OSVERSIONINFOEXW	Information,
	IN	ULONG					TypeMask,
	IN	ULONGLONG				ConditionMask);

//
// kexdata.c
//

NTSTATUS KexDataInitialize(
	IN	PVOID					DllBase,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL);

VOID KexBuildInheritance(
	OUT	KEX8_INHERITED	*Inherited);

BOOLEAN NTAPI KexIsTls13Disabled(
	VOID);

//
// util.c
//

BOOLEAN KexEqualNoCaseW(
	IN	PCWSTR	String1,
	IN	PCWSTR	String2);

BOOLEAN KexEqualA(
	IN	PCSTR	String1,
	IN	PCSTR	String2);

BOOLEAN KexEqualNoCaseA(
	IN	PCSTR	String1,
	IN	PCSTR	String2);

BOOLEAN KexEqualNoCaseA_N(
	IN	PCSTR	String1,
	IN	PCSTR	String2,
	IN	ULONG	Length);

ULONG KexStringLengthA(
	IN	PCSTR	String);

NTSTATUS KexProtectMemory(
	IN	PVOID	Address,
	IN	SIZE_T	Size,
	IN	ULONG	NewProtect,
	OUT	PULONG	OldProtect);

//
// What of a mapped image may be read: the headers and every section which is not
// mapped PAGE_NOACCESS. The kernel maps an image only if its sections follow
// each other in order of address, so the section table tells.
//
typedef struct _KEX_IMAGE_VIEW {
	PBYTE					Base;
	ULONG					SizeOfImage;
	ULONG					NumberOfSections;
	PIMAGE_SECTION_HEADER	Sections;
	BOOLEAN					AllReadable;	// below page alignment: one region for all
} KEX_IMAGE_VIEW;

VOID KexInitializeImageView(
	OUT	KEX_IMAGE_VIEW		*View,
	IN	PVOID				ImageBase,
	IN	PIMAGE_NT_HEADERS	NtHeaders);

ULONG KexImageReadableBytes(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG					Rva);

NTSTATUS KexWriteCode(
	IN	PVOID		Address,
	IN	CONST VOID	*Code,
	IN	SIZE_T		Length);

BOOLEAN KexIsInRange(
	IN	ULONG_PTR	Address,
	IN	SIZE_T		Size,
	IN	ULONG_PTR	Base,
	IN	SIZE_T		RangeSize);

PLDR_DATA_TABLE_ENTRY KexFindLoadedModule(
	IN	PCWSTR	BaseName);

//
// avrf.c
//

NTSTATUS KexDisableVerifierInterception(
	VOID);

//
// avrf64.c (32-bit KxDll only)
//

#ifndef _M_X64
NTSTATUS KexDisableVerifierInterception64(
	VOID);
#endif

//
// dllpath.c
//

NTSTATUS KexAddKex3264DirToSearchPath(
	IN	BOOLEAN	SkipEnvironment);

// vulkansync2.c
VOID KexEnableVulkanSync2ForProcess(VOID);
VOID KexInitializeVkd3d(VOID);
PCSTR KexLookupVkd3dDll(IN PCSTR Name, IN ULONG Length);
VOID KexNoteVkd3dDllNeeded(IN PCSTR Alias);
PCSTR KexNextNeededVkd3dDll(IN OUT PULONG Index);
VOID KexRemoveVulkanSync2FromChildEnvironment(IN OUT PVOID *Environment);

//
// hook.c
//

PVOID KexHkGetJumpDestination(
	IN	CONST BYTE	*Code);

NTSTATUS KexHkHookSyscall(
	IN	PVOID	SyscallStub,
	IN	PVOID	Detour,
	OUT	PVOID	*Original);

NTSTATUS KexHkHookFunction(
	IN	PVOID		Function,
	IN	PVOID		Detour,
	IN	CONST BYTE	*Prologue,
	IN	ULONG		PrologueLength,
	OUT	PVOID		*Original);

//
// elevate.c
//

VOID KexElevationOnDllLoaded(
	IN	PVOID				DllBase,
	IN	PCUNICODE_STRING	BaseDllName);

VOID KexElevationRequired(
	IN	PCWSTR	ApplicationName OPTIONAL,
	IN	PCWSTR	CommandLine OPTIONAL);

VOID KexElevationStarted(
	VOID);

//
// mapview.c
//

NTSTATUS KexInstallMapViewHook(
	VOID);

//
// rewrite.c
//

BOOLEAN KexIsExtendedDllName(
	IN	PCUNICODE_STRING	BaseName);

NTSTATUS KexRewriteImageImports(
	IN	PVOID				ImageBase,
	IN	PCUNICODE_STRING	ImageName OPTIONAL,
	IN	BOOLEAN				SecurityImportsOnly);

BOOLEAN KexIsSecurityRewrittenWindowsDll(
	IN	PCUNICODE_STRING	BaseName);

//
// The extended DLLs which dynimp.c keeps loaded for the GetProcAddress fallback.
// rewrite.c checks at build time that its tables do not name more.
//
#define KEX_EXTENDED_DLL_CACHE_SIZE		36

PCSTR KexLookupFallbackDll(
	IN	PCSTR	Name,
	IN	ULONG	Length);

BOOLEAN KexIsD3D12RuntimeName(
	IN	PCUNICODE_STRING	BaseName);

NTSTATUS KexRewriteD3D12RuntimeImports(
	IN	PVOID				ImageBase,
	IN	PCUNICODE_STRING	ImageName OPTIONAL);

BOOLEAN KexLookupApiSetHost(
	IN	PCSTR	Name,
	IN	ULONG	Length,
	OUT	PCHAR	Host,
	IN	ULONG	HostCch);

PCSTR KexLookupAlwaysRedirectedDll(
	IN	PCSTR	Name,
	IN	ULONG	Length);

PCSTR KexLookupExtendedDllName(
	IN	PCSTR	Name,
	IN	ULONG	Length);

PCSTR KexNextNeededExtendedDll(
	IN OUT	PULONG	Index);

//
// apiset.c
//

BOOLEAN KexApiSetExists(
	IN	PCSTR	Name,
	IN	ULONG	NameLength);

//
// dynimp.c
//

NTSTATUS KexInstallDynamicImportSupport(
	VOID);

BOOLEAN KexRedirectImport(
	IN	PBYTE	Base,
	IN	PCSTR	DllName,
	IN	PCSTR	FunctionName,
	IN	PVOID	NewAddress,
	OUT	PVOID	*OldAddress OPTIONAL);

//
// msi.c
//

VOID KexMsiInitialize(
	VOID);

VOID KexMsiOnProcessCreating(
	IN	PCWSTR	ApplicationName OPTIONAL,
	IN	PCWSTR	CommandLine OPTIONAL);

BOOLEAN KexRedirectImportByAddress(
	IN	PBYTE	Base,
	IN	PCSTR	DllName,
	IN	PVOID	OldAddress,
	IN	PVOID	NewAddress);

VOID KexMsiOnDllLoaded(
	IN	PVOID				DllBase,
	IN	PCUNICODE_STRING	BaseDllName);

//
// propagte.c
//

NTSTATUS KexInstallPropagation(
	VOID);

VOID KexInstallCrashLog(
	VOID);

BOOLEAN KexRemovePropagationHook(
	OUT	KEX8_INHERITED	*Inherited);

VOID NTAPI KexPropagateIntoChild(
	IN	LPPROCESS_INFORMATION	ProcessInformation,
	IN	BOOLEAN					ForcedSuspension);

BOOLEAN NTAPI KexRememberJobList(
	IN	PVOID			AttributeList,
	IN	CONST HANDLE	*Jobs,
	IN	ULONG			Count);

VOID NTAPI KexForgetJobList(
	IN	PVOID	AttributeList);

VOID KexPropagationOnKernelDllLoaded(
	IN	PCUNICODE_STRING	BaseDllName);

VOID KexPropagationCheckHooks(
	VOID);
