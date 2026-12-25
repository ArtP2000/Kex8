///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     Kex8Nt.h
//
// Abstract:
//
//     Minimal Native API declarations used by Kex8.
//
//     Kex8 targets Windows 8.1 only. Only the declarations which are actually
//     used are present here. Structure layouts are only declared up to the
//     last member that we access, so never use sizeof() on the partial
//     structures (PEB, RTL_USER_PROCESS_PARAMETERS).
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#define WIN32_NO_STATUS
#include <Windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <stdarg.h>
#include <intrin.h>

//
// Basic types
//

#ifndef STATIC
#  define STATIC static
#endif

typedef LONG NTSTATUS;
typedef NTSTATUS *PNTSTATUS;

#define NT_SUCCESS(Status)		(((NTSTATUS) (Status)) >= 0)
#define NtCurrentProcess()		((HANDLE) (LONG_PTR) -1)
#define NtCurrentThread()		((HANDLE) (LONG_PTR) -2)

typedef struct _UNICODE_STRING {
	USHORT	Length;
	USHORT	MaximumLength;
	PWSTR	Buffer;
} UNICODE_STRING, *PUNICODE_STRING;

typedef CONST UNICODE_STRING *PCUNICODE_STRING;

typedef struct _STRING {
	USHORT	Length;
	USHORT	MaximumLength;
	PCHAR	Buffer;
} STRING, ANSI_STRING, *PSTRING, *PANSI_STRING;

#define RTL_CONSTANT_STRING(s) { sizeof(s) - sizeof((s)[0]), sizeof(s), (s) }

typedef struct _OBJECT_ATTRIBUTES {
	ULONG			Length;
	HANDLE			RootDirectory;
	PUNICODE_STRING	ObjectName;
	ULONG			Attributes;
	PVOID			SecurityDescriptor;
	PVOID			SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

#define OBJ_CASE_INSENSITIVE	0x00000040L

#define InitializeObjectAttributes(p, n, a, r, s) do { \
	(p)->Length = sizeof(OBJECT_ATTRIBUTES); \
	(p)->RootDirectory = (r); \
	(p)->Attributes = (a); \
	(p)->ObjectName = (n); \
	(p)->SecurityDescriptor = (s); \
	(p)->SecurityQualityOfService = NULL; \
} while (0)

//
// Process environment (partial layouts - see note at the top of this file)
//

typedef struct _CURDIR {
	UNICODE_STRING	DosPath;
	HANDLE			Handle;
} CURDIR, *PCURDIR;

typedef struct _RTL_USER_PROCESS_PARAMETERS {
	ULONG			MaximumLength;
	ULONG			Length;
	ULONG			Flags;						// RTL_USER_PROCESS_PARAMETERS_*
	ULONG			DebugFlags;
	HANDLE			ConsoleHandle;
	ULONG			ConsoleFlags;
	HANDLE			StandardInput;
	HANDLE			StandardOutput;
	HANDLE			StandardError;
	CURDIR			CurrentDirectory;
	UNICODE_STRING	DllPath;
	UNICODE_STRING	ImagePathName;
	UNICODE_STRING	CommandLine;
	PVOID			Environment;
} RTL_USER_PROCESS_PARAMETERS, *PRTL_USER_PROCESS_PARAMETERS;

// Set by the kernel when the image has no IFEO key. The loader then skips it.
#define RTL_USER_PROCESS_PARAMETERS_IMAGE_KEY_MISSING	0x00004000

typedef struct _PEB_LDR_DATA {
	ULONG		Length;
	BOOLEAN		Initialized;
	HANDLE		SsHandle;
	LIST_ENTRY	InLoadOrderModuleList;
	LIST_ENTRY	InMemoryOrderModuleList;
	LIST_ENTRY	InInitializationOrderModuleList;
} PEB_LDR_DATA, *PPEB_LDR_DATA;

typedef struct _LDR_DATA_TABLE_ENTRY {
	LIST_ENTRY		InLoadOrderLinks;
	LIST_ENTRY		InMemoryOrderLinks;
	LIST_ENTRY		InInitializationOrderLinks;
	PVOID			DllBase;
	PVOID			EntryPoint;
	ULONG			SizeOfImage;
	UNICODE_STRING	FullDllName;
	UNICODE_STRING	BaseDllName;
} LDR_DATA_TABLE_ENTRY, *PLDR_DATA_TABLE_ENTRY;

//
// Partial PEB layout - members we need, plus padding up to ApiSetMap.
// The offset of ApiSetMap from PEB base is 0x68 on x64 Windows 8.1 and
// 0x38 on x86 Windows 8.1 (ntdll!RtlpApiSetMap).
//

typedef struct _PEB {
	BOOLEAN							InheritedAddressSpace;
	BOOLEAN							ReadImageFileExecOptions;
	BOOLEAN							BeingDebugged;
	UCHAR							BitField;
#ifdef _M_X64
	UCHAR							Padding0[4];
#endif
	HANDLE							Mutant;
	PVOID							ImageBaseAddress;
	PPEB_LDR_DATA					Ldr;
	PRTL_USER_PROCESS_PARAMETERS	ProcessParameters;
	PVOID							SubSystemData;
	PVOID							ProcessHeap;
	PVOID							FastPebLock;
	PVOID							AtlThunkSListPtr;
	PVOID							IFEOKey;
	ULONG							CrossProcessFlags;
#ifdef _M_X64
	UCHAR							Padding1[4];
#endif
	PVOID							KernelCallbackTable;
	ULONG							SystemReserved;
	ULONG							AtlThunkSListPtr32;
	PVOID							ApiSetMap;
} PEB, *PPEB;

#ifdef _M_X64
C_ASSERT(FIELD_OFFSET(PEB, ApiSetMap) == 0x68);
#else
C_ASSERT(FIELD_OFFSET(PEB, ApiSetMap) == 0x38);
#endif

//
// API set schema version 4 (Windows 8 / 8.1).
//
// Header + array of API_SET_NAMESPACE_ENTRY_V4; each entry has a name and
// points to an array of API_SET_VALUE_ENTRY_V4 (host DLL names). All offsets
// are byte offsets from the start of the API set map.
//

typedef struct _API_SET_NAMESPACE_HEADER_V4 {
	ULONG	Version;
	ULONG	Size;
	ULONG	Flags;
	ULONG	Count;
} API_SET_NAMESPACE_HEADER_V4, *PAPI_SET_NAMESPACE_HEADER_V4;

typedef struct _API_SET_NAMESPACE_ENTRY_V4 {
	ULONG	Flags;
	ULONG	NameOffset;			// offset to WCHAR name (not null terminated)
	ULONG	NameLength;			// bytes
	ULONG	AliasOffset;
	ULONG	AliasLength;
	ULONG	DataOffset;			// offset to API_SET_VALUE_ARRAY_V4
} API_SET_NAMESPACE_ENTRY_V4, *PAPI_SET_NAMESPACE_ENTRY_V4;

typedef struct _API_SET_VALUE_ARRAY_V4 {
	ULONG	Flags;
	ULONG	Count;
	// followed by Count API_SET_VALUE_ENTRY_V4
} API_SET_VALUE_ARRAY_V4, *PAPI_SET_VALUE_ARRAY_V4;

typedef struct _API_SET_VALUE_ENTRY_V4 {
	ULONG	Flags;
	ULONG	NameOffset;			// offset to importing DLL name (may be 0)
	ULONG	NameLength;
	ULONG	ValueOffset;		// offset to host DLL name
	ULONG	ValueLength;
} API_SET_VALUE_ENTRY_V4, *PAPI_SET_VALUE_ENTRY_V4;

#ifdef _M_X64
#  define NtCurrentPeb() ((PPEB) __readgsqword(0x60))
#else
#  define NtCurrentPeb() ((PPEB) __readfsdword(0x30))
#endif

#define RtlProcessHeap() (NtCurrentPeb()->ProcessHeap)

//
// SharedUserData (user-mode copy of KUSER_SHARED_DATA) lives at a fixed address.
// We only use NtSystemRoot from it.
//

typedef struct _KUSER_SHARED_DATA {
	UCHAR			Reserved[0x30];
	WCHAR			NtSystemRoot[260];
} KUSER_SHARED_DATA, *PKUSER_SHARED_DATA;

#define SharedUserData ((PKUSER_SHARED_DATA) 0x7FFE0000)

C_ASSERT(FIELD_OFFSET(KUSER_SHARED_DATA, NtSystemRoot) == 0x30);

//
// Application Verifier provider interface
//

#define DLL_PROCESS_VERIFIER 4

typedef VOID (NTAPI *RTL_VERIFIER_DLL_LOAD_CALLBACK) (
	PWSTR	DllName,
	PVOID	DllBase,
	SIZE_T	DllSize,
	PVOID	Reserved);

typedef VOID (NTAPI *RTL_VERIFIER_DLL_UNLOAD_CALLBACK) (
	PWSTR	DllName,
	PVOID	DllBase,
	SIZE_T	DllSize,
	PVOID	Reserved);

typedef VOID (NTAPI *RTL_VERIFIER_NTDLLHEAPFREE_CALLBACK) (
	PVOID	AllocationBase,
	SIZE_T	AllocationSize);

typedef struct _RTL_VERIFIER_THUNK_DESCRIPTOR {
	PCHAR	ThunkName;
	PVOID	ThunkOldAddress;
	PVOID	ThunkNewAddress;
} RTL_VERIFIER_THUNK_DESCRIPTOR, *PRTL_VERIFIER_THUNK_DESCRIPTOR;

typedef struct _RTL_VERIFIER_DLL_DESCRIPTOR {
	PWCHAR							DllName;
	DWORD							DllFlags;
	PVOID							DllAddress;
	PRTL_VERIFIER_THUNK_DESCRIPTOR	DllThunks;
} RTL_VERIFIER_DLL_DESCRIPTOR, *PRTL_VERIFIER_DLL_DESCRIPTOR;

typedef struct _RTL_VERIFIER_PROVIDER_DESCRIPTOR {
	// Filled by verifier provider DLL
	DWORD								Length;
	PRTL_VERIFIER_DLL_DESCRIPTOR		ProviderDlls;
	RTL_VERIFIER_DLL_LOAD_CALLBACK		ProviderDllLoadCallback;
	RTL_VERIFIER_DLL_UNLOAD_CALLBACK	ProviderDllUnloadCallback;

	// Filled by verifier engine
	PWSTR								VerifierImage;
	DWORD								VerifierFlags;
	DWORD								VerifierDebug;

	PVOID								RtlpGetStackTraceAddress;
	PVOID								RtlpDebugPageHeapCreate;
	PVOID								RtlpDebugPageHeapDestroy;

	// Filled by verifier provider DLL
	RTL_VERIFIER_NTDLLHEAPFREE_CALLBACK	ProviderNtdllHeapFreeCallback;
} RTL_VERIFIER_PROVIDER_DESCRIPTOR, *PRTL_VERIFIER_PROVIDER_DESCRIPTOR;

//
// 64-bit layouts of the structures above, for 32-bit code running under WOW64
// which inspects the 64-bit half of its own process. Pointers are ULONGLONG.
// Structure alignment is the default (8), so these match the x64 layouts.
//

typedef struct _RTL_VERIFIER_THUNK_DESCRIPTOR64 {
	ULONGLONG	ThunkName;
	ULONGLONG	ThunkOldAddress;
	ULONGLONG	ThunkNewAddress;
} RTL_VERIFIER_THUNK_DESCRIPTOR64, *PRTL_VERIFIER_THUNK_DESCRIPTOR64;

typedef struct _RTL_VERIFIER_DLL_DESCRIPTOR64 {
	ULONGLONG	DllName;
	ULONG		DllFlags;
	ULONGLONG	DllAddress;
	ULONGLONG	DllThunks;
} RTL_VERIFIER_DLL_DESCRIPTOR64, *PRTL_VERIFIER_DLL_DESCRIPTOR64;

typedef struct _RTL_VERIFIER_PROVIDER_DESCRIPTOR64 {
	ULONG		Length;
	ULONGLONG	ProviderDlls;
	ULONGLONG	ProviderDllLoadCallback;
	ULONGLONG	ProviderDllUnloadCallback;
	ULONGLONG	VerifierImage;
	ULONG		VerifierFlags;
	ULONG		VerifierDebug;
	ULONGLONG	RtlpGetStackTraceAddress;
	ULONGLONG	RtlpDebugPageHeapCreate;
	ULONGLONG	RtlpDebugPageHeapDestroy;
	ULONGLONG	ProviderNtdllHeapFreeCallback;
} RTL_VERIFIER_PROVIDER_DESCRIPTOR64, *PRTL_VERIFIER_PROVIDER_DESCRIPTOR64;

C_ASSERT(sizeof(RTL_VERIFIER_DLL_DESCRIPTOR64) == 32);
C_ASSERT(sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR64) == 80);

typedef struct _UNICODE_STRING64 {
	USHORT		Length;
	USHORT		MaximumLength;
	ULONGLONG	Buffer;
} UNICODE_STRING64;

typedef struct _LIST_ENTRY64_K8 {
	ULONGLONG	Flink;
	ULONGLONG	Blink;
} LIST_ENTRY64_K8;

typedef struct _LDR_DATA_TABLE_ENTRY64 {
	LIST_ENTRY64_K8		InLoadOrderLinks;
	LIST_ENTRY64_K8		InMemoryOrderLinks;
	LIST_ENTRY64_K8		InInitializationOrderLinks;
	ULONGLONG			DllBase;
	ULONGLONG			EntryPoint;
	ULONG				SizeOfImage;
	UNICODE_STRING64	FullDllName;
	UNICODE_STRING64	BaseDllName;
} LDR_DATA_TABLE_ENTRY64, *PLDR_DATA_TABLE_ENTRY64;

C_ASSERT(FIELD_OFFSET(LDR_DATA_TABLE_ENTRY64, DllBase) == 0x30);
C_ASSERT(FIELD_OFFSET(LDR_DATA_TABLE_ENTRY64, BaseDllName) == 0x58);

#define PEB64_LDR_OFFSET						0x18	// PEB64.Ldr
#define PEB_LDR_DATA64_INLOADORDER_OFFSET		0x10	// PEB_LDR_DATA64.InLoadOrderModuleList

typedef struct _PROCESS_BASIC_INFORMATION64 {
	NTSTATUS	ExitStatus;
	ULONGLONG	PebBaseAddress;
	ULONGLONG	AffinityMask;
	LONG		BasePriority;
	ULONGLONG	UniqueProcessId;
	ULONGLONG	InheritedFromUniqueProcessId;
} PROCESS_BASIC_INFORMATION64;

#define ProcessBasicInformation		0
#define ProcessWow64Information		26

//
// Native-width PROCESS_BASIC_INFORMATION (matches the caller's bitness, so it
// is valid for querying a same-bitness process). The compiler lays out
// PebBaseAddress at the correct native offset after ExitStatus.
//

typedef struct _PROCESS_BASIC_INFORMATION {
	NTSTATUS	ExitStatus;
	PVOID		PebBaseAddress;
	ULONG_PTR	AffinityMask;
	LONG		BasePriority;
	ULONG_PTR	UniqueProcessId;
	ULONG_PTR	InheritedFromUniqueProcessId;
} PROCESS_BASIC_INFORMATION, *PPROCESS_BASIC_INFORMATION;

//
// NtCreateUserProcess - the kernel-side process creation call on Vista+.
// kernel32!CreateProcessInternalW ultimately calls this.
//

#define THREAD_CREATE_FLAGS_CREATE_SUSPENDED	0x00000001

typedef enum _PS_CREATE_STATE {
	PsCreateInitialState,
	PsCreateFailOnFileOpen,
	PsCreateFailOnSectionCreate,
	PsCreateFailExeFormat,
	PsCreateFailMachineMismatch,
	PsCreateFailExeName,
	PsCreateSuccess,
	PsCreateMaximumStates
} PS_CREATE_STATE;

typedef struct _PS_CREATE_INFO {
	SIZE_T				Size;
	PS_CREATE_STATE		State;
	union {
		struct {
			ULONG		InitFlags;
			ACCESS_MASK	AdditionalFileAccess;
		} InitState;
		struct {
			HANDLE		FileHandle;
		} FailSection;
		struct {
			USHORT		DllCharacteristics;
		} ExeFormat;
		struct {
			HANDLE		IFEOKey;
		} ExeName;
		struct {
			ULONG		OutputFlags;
			HANDLE		FileHandle;
			HANDLE		SectionHandle;
			ULONGLONG	UserProcessParametersNative;
			ULONG		UserProcessParametersWow64;
			ULONG		CurrentParameterFlags;
			ULONGLONG	PebAddressNative;
			ULONG		PebAddressWow64;
			ULONGLONG	ManifestAddress;
			ULONG		ManifestSize;
		} SuccessState;
	};
} PS_CREATE_INFO, *PPS_CREATE_INFO;

typedef struct _PS_ATTRIBUTE_LIST *PPS_ATTRIBUTE_LIST;

typedef NTSTATUS (NTAPI *PNT_CREATE_USER_PROCESS) (
	OUT		PHANDLE							ProcessHandle,
	OUT		PHANDLE							ThreadHandle,
	IN		ACCESS_MASK						ProcessDesiredAccess,
	IN		ACCESS_MASK						ThreadDesiredAccess,
	IN		POBJECT_ATTRIBUTES				ProcessObjectAttributes OPTIONAL,
	IN		POBJECT_ATTRIBUTES				ThreadObjectAttributes OPTIONAL,
	IN		ULONG							ProcessFlags,
	IN		ULONG							ThreadFlags,
	IN		PRTL_USER_PROCESS_PARAMETERS	ProcessParameters OPTIONAL,
	IN OUT	PPS_CREATE_INFO					CreateInfo,
	IN		PPS_ATTRIBUTE_LIST				AttributeList OPTIONAL);

//
// Memory, sections, registry, threads
//

typedef enum _MEMORY_INFORMATION_CLASS {
	MemoryBasicInformation			= 0,
	MemoryMappedFilenameInformation	= 2
} MEMORY_INFORMATION_CLASS;

typedef enum _SECTION_INHERIT {
	ViewShare = 1,
	ViewUnmap = 2
} SECTION_INHERIT;

typedef enum _KEY_VALUE_INFORMATION_CLASS {
	KeyValuePartialInformation = 2
} KEY_VALUE_INFORMATION_CLASS;

typedef struct _KEY_VALUE_PARTIAL_INFORMATION {
	ULONG	TitleIndex;
	ULONG	Type;
	ULONG	DataLength;
	UCHAR	Data[1];
} KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;

// Thread information classes used by Kex8 components.
#define ThreadNameInformation 38	// Windows 10 1607+, not present on 8.1

//
// Loader DLL notifications (LdrRegisterDllNotification is exported by the
// Windows 8.1 ntdll but is not in the SDK ntdll.lib; resolve it at run time).
//
// On Windows 8.1 the LOADED notification is sent after the imports of the DLL
// have been resolved.
//

#define LDR_DLL_NOTIFICATION_REASON_LOADED		1
#define LDR_DLL_NOTIFICATION_REASON_UNLOADED	2

typedef struct _LDR_DLL_NOTIFICATION_DATA {
	ULONG				Flags;
	PCUNICODE_STRING	FullDllName;
	PCUNICODE_STRING	BaseDllName;
	PVOID				DllBase;
	ULONG				SizeOfImage;
} LDR_DLL_NOTIFICATION_DATA, *PLDR_DLL_NOTIFICATION_DATA;

typedef CONST LDR_DLL_NOTIFICATION_DATA *PCLDR_DLL_NOTIFICATION_DATA;

typedef VOID (NTAPI *PLDR_DLL_NOTIFICATION_FUNCTION) (
	IN	ULONG						NotificationReason,
	IN	PCLDR_DLL_NOTIFICATION_DATA	NotificationData,
	IN	PVOID						Context OPTIONAL);

typedef NTSTATUS (NTAPI *PLDR_REGISTER_DLL_NOTIFICATION) (
	IN	ULONG							Flags,
	IN	PLDR_DLL_NOTIFICATION_FUNCTION	NotificationFunction,
	IN	PVOID							Context OPTIONAL,
	OUT	PVOID							*Cookie);

//
// Debug output
//

#define DPFLTR_IHVDRIVER_ID		77
#define DPFLTR_ERROR_LEVEL		0

//
// Native API functions (all exported by the Windows 8.1 ntdll.dll and
// present in the Windows 8.1 SDK ntdll.lib).
//

#define NTSYSAPI_K8 __declspec(dllimport)

#ifdef __cplusplus
extern "C" {
#endif

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryVirtualMemory(
	IN	HANDLE						ProcessHandle,
	IN	PVOID						BaseAddress OPTIONAL,
	IN	MEMORY_INFORMATION_CLASS	MemoryInformationClass,
	OUT	PVOID						MemoryInformation,
	IN	SIZE_T						MemoryInformationLength,
	OUT	PSIZE_T						ReturnLength OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtProtectVirtualMemory(
	IN		HANDLE	ProcessHandle,
	IN OUT	PVOID	*BaseAddress,
	IN OUT	PSIZE_T	RegionSize,
	IN		ULONG	NewProtect,
	OUT		PULONG	OldProtect);

NTSYSAPI_K8 NTSTATUS NTAPI NtAllocateVirtualMemory(
	IN		HANDLE		ProcessHandle,
	IN OUT	PVOID		*BaseAddress,
	IN		ULONG_PTR	ZeroBits,
	IN OUT	PSIZE_T		RegionSize,
	IN		ULONG		AllocationType,
	IN		ULONG		Protect);

NTSYSAPI_K8 NTSTATUS NTAPI NtFreeVirtualMemory(
	IN		HANDLE		ProcessHandle,
	IN OUT	PVOID		*BaseAddress,
	IN OUT	PSIZE_T		RegionSize,
	IN		ULONG		FreeType);

NTSYSAPI_K8 NTSTATUS NTAPI NtCreateUserProcess(
	OUT		PHANDLE							ProcessHandle,
	OUT		PHANDLE							ThreadHandle,
	IN		ACCESS_MASK						ProcessDesiredAccess,
	IN		ACCESS_MASK						ThreadDesiredAccess,
	IN		POBJECT_ATTRIBUTES				ProcessObjectAttributes OPTIONAL,
	IN		POBJECT_ATTRIBUTES				ThreadObjectAttributes OPTIONAL,
	IN		ULONG							ProcessFlags,
	IN		ULONG							ThreadFlags,
	IN		PRTL_USER_PROCESS_PARAMETERS	ProcessParameters OPTIONAL,
	IN OUT	PPS_CREATE_INFO					CreateInfo,
	IN		PPS_ATTRIBUTE_LIST				AttributeList OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtWriteVirtualMemory(
	IN	HANDLE		ProcessHandle,
	IN	PVOID		BaseAddress,
	IN	PVOID		Buffer,
	IN	SIZE_T		Size,
	OUT	PSIZE_T		NumberOfBytesWritten OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtReadVirtualMemory(
	IN	HANDLE		ProcessHandle,
	IN	PVOID		BaseAddress,
	OUT	PVOID		Buffer,
	IN	SIZE_T		Size,
	OUT	PSIZE_T		NumberOfBytesRead OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtResumeThread(
	IN	HANDLE	ThreadHandle,
	OUT	PULONG	PreviousSuspendCount OPTIONAL);

#ifndef PROCESS_DUP_HANDLE
#  define PROCESS_DUP_HANDLE 0x0040
#endif

typedef struct _CLIENT_ID {
	HANDLE	UniqueProcess;
	HANDLE	UniqueThread;
} CLIENT_ID, *PCLIENT_ID;

NTSYSAPI_K8 NTSTATUS NTAPI NtOpenProcess(
	OUT	PHANDLE				ProcessHandle,
	IN	ACCESS_MASK			DesiredAccess,
	IN	POBJECT_ATTRIBUTES	ObjectAttributes,
	IN	PCLIENT_ID			ClientId OPTIONAL);

#define ThreadBasicInformation 0

typedef struct _THREAD_BASIC_INFORMATION {
	NTSTATUS	ExitStatus;
	PVOID		TebBaseAddress;
	HANDLE		UniqueProcess;
	HANDLE		UniqueThread;
	ULONG_PTR	AffinityMask;
	LONG		Priority;
	LONG		BasePriority;
} THREAD_BASIC_INFORMATION, *PTHREAD_BASIC_INFORMATION;

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	OUT	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtTerminateProcess(
	IN	HANDLE		ProcessHandle,
	IN	NTSTATUS	ExitStatus);

NTSYSAPI_K8 NTSTATUS NTAPI NtWaitForSingleObject(
	IN	HANDLE			Handle,
	IN	BOOLEAN			Alertable,
	IN	PLARGE_INTEGER	Timeout OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtMapViewOfSection(
	IN		HANDLE			SectionHandle,
	IN		HANDLE			ProcessHandle,
	IN OUT	PVOID			*BaseAddress,
	IN		ULONG_PTR		ZeroBits,
	IN		SIZE_T			CommitSize,
	IN OUT	PLARGE_INTEGER	SectionOffset OPTIONAL,
	IN OUT	PSIZE_T			ViewSize,
	IN		SECTION_INHERIT	InheritDisposition,
	IN		ULONG			AllocationType,
	IN		ULONG			Win32Protect);

NTSYSAPI_K8 NTSTATUS NTAPI NtFlushInstructionCache(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	BaseAddress OPTIONAL,
	IN	SIZE_T	Length);

NTSYSAPI_K8 NTSTATUS NTAPI NtOpenKey(
	OUT	PHANDLE				KeyHandle,
	IN	ACCESS_MASK			DesiredAccess,
	IN	POBJECT_ATTRIBUTES	ObjectAttributes);

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryValueKey(
	IN	HANDLE						KeyHandle,
	IN	PUNICODE_STRING				ValueName,
	IN	KEY_VALUE_INFORMATION_CLASS	KeyValueInformationClass,
	OUT	PVOID						KeyValueInformation,
	IN	ULONG						Length,
	OUT	PULONG						ResultLength);

NTSYSAPI_K8 NTSTATUS NTAPI NtClose(
	IN	HANDLE	Handle);

NTSYSAPI_K8 NTSTATUS NTAPI NtSetInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	IN	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength);

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryKey(
	IN	HANDLE	KeyHandle,
	IN	ULONG	KeyInformationClass,
	OUT	PVOID	KeyInformation,
	IN	ULONG	Length,
	OUT	PULONG	ResultLength);

// Key information class used by Kex8 components (NtEnumerateKey).
#define KeyBasicInformation 0

typedef struct _KEY_BASIC_INFORMATION {
	LARGE_INTEGER	LastWriteTime;
	ULONG			TitleIndex;
	ULONG			NameLength;		// in bytes
	WCHAR			Name[1];
} KEY_BASIC_INFORMATION, *PKEY_BASIC_INFORMATION;

NTSYSAPI_K8 NTSTATUS NTAPI NtEnumerateKey(
	IN	HANDLE	KeyHandle,
	IN	ULONG	Index,
	IN	ULONG	KeyInformationClass,
	OUT	PVOID	KeyInformation,
	IN	ULONG	Length,
	OUT	PULONG	ResultLength);

NTSYSAPI_K8 NTSTATUS NTAPI RtlOpenCurrentUser(
	IN	ACCESS_MASK	DesiredAccess,
	OUT	PHANDLE		CurrentUserKey);

typedef enum _KEX_EVENT_TYPE {
	NotificationEvent,
	SynchronizationEvent
} KEX_EVENT_TYPE;

NTSYSAPI_K8 NTSTATUS NTAPI NtCreateEvent(
	OUT	PHANDLE				EventHandle,
	IN	ACCESS_MASK			DesiredAccess,
	IN	POBJECT_ATTRIBUTES	ObjectAttributes OPTIONAL,
	IN	KEX_EVENT_TYPE		EventType,
	IN	BOOLEAN				InitialState);

NTSYSAPI_K8 NTSTATUS NTAPI NtOpenEvent(
	OUT	PHANDLE				EventHandle,
	IN	ACCESS_MASK			DesiredAccess,
	IN	POBJECT_ATTRIBUTES	ObjectAttributes);

NTSYSAPI_K8 ULONG NTAPI RtlGetFullPathName_U(
	IN	PCWSTR	FileName,
	IN	ULONG	BufferLength,
	OUT	PWSTR	Buffer,
	OUT	PWSTR	*FilePart OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI LdrOpenImageFileOptionsKey(
	IN	PUNICODE_STRING	SubKey,
	IN	BOOLEAN			Wow64,
	OUT	PHANDLE			NewKeyHandle);

NTSYSAPI_K8 NTSTATUS NTAPI LdrQueryImageFileKeyOption(
	IN	HANDLE	KeyHandle,
	IN	PCWSTR	ValueName,
	IN	ULONG	Type,
	OUT	PVOID	Buffer,
	IN	ULONG	BufferSize,
	OUT	PULONG	ReturnedLength OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI LdrAddDllDirectory(
	IN	PUNICODE_STRING	FullPath,
	OUT	PVOID			*Cookie);

NTSYSAPI_K8 NTSTATUS NTAPI LdrSetDefaultDllDirectories(
	IN	ULONG	DirectoryFlags);

NTSYSAPI_K8 NTSTATUS NTAPI LdrLoadDll(
	IN	PWSTR			SearchPath OPTIONAL,
	IN	PULONG			DllCharacteristics OPTIONAL,
	IN	PUNICODE_STRING	DllName,
	OUT	PVOID			*DllHandle);

NTSYSAPI_K8 NTSTATUS NTAPI LdrUnloadDll(
	IN	PVOID	DllHandle);

NTSYSAPI_K8 NTSTATUS NTAPI LdrGetDllHandle(
	IN	PWSTR			DllPath OPTIONAL,
	IN	PULONG			DllCharacteristics OPTIONAL,
	IN	PUNICODE_STRING	DllName,
	OUT	PVOID			*DllHandle);

//
// Used by kernelbase!GetProcAddress on Windows 8.1 (6 parameters).
//
NTSYSAPI_K8 NTSTATUS NTAPI LdrGetProcedureAddressForCaller(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	ULONG			ProcedureNumber OPTIONAL,
	OUT	PVOID			*ProcedureAddress,
	IN	ULONG			Flags,
	IN	PVOID			CallerAddress);

NTSYSAPI_K8 NTSTATUS NTAPI LdrGetProcedureAddress(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	ULONG			ProcedureNumber OPTIONAL,
	OUT	PVOID			*ProcedureAddress);

NTSYSAPI_K8 NTSTATUS NTAPI RtlCreateUserThread(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	ThreadSecurityDescriptor OPTIONAL,
	IN	BOOLEAN	CreateSuspended,
	IN	ULONG	ZeroBits,
	IN	SIZE_T	MaximumStackSize,
	IN	SIZE_T	CommittedStackSize,
	IN	PVOID	StartAddress,
	IN	PVOID	Parameter OPTIONAL,
	OUT	PHANDLE	ThreadHandle OPTIONAL,
	OUT	PVOID	ClientId OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtSetInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	IN	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength);

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	OUT	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI LdrDisableThreadCalloutsForDll(
	IN	PVOID	DllBase);

NTSYSAPI_K8 NTSTATUS NTAPI RtlQueryEnvironmentVariable_U(
	IN		PVOID			Environment OPTIONAL,
	IN		PUNICODE_STRING	Name,
	IN OUT	PUNICODE_STRING	Value);

NTSYSAPI_K8 NTSTATUS NTAPI RtlSetEnvironmentVariable(
	IN OUT	PVOID			*Environment OPTIONAL,
	IN		PUNICODE_STRING	Name,
	IN		PUNICODE_STRING	Value OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI RtlCreateEnvironment(
	IN	BOOLEAN	CloneCurrentEnvironment,
	OUT	PVOID	*Environment);

NTSYSAPI_K8 NTSTATUS NTAPI RtlDestroyEnvironment(
	IN	PVOID	Environment);

NTSYSAPI_K8 VOID NTAPI RtlSetLastWin32Error(
	IN	LONG	Win32Error);

NTSYSAPI_K8 ULONG NTAPI RtlGetLastWin32Error(
	VOID);

NTSYSAPI_K8 ULONG NTAPI RtlNtStatusToDosError(
	IN	NTSTATUS	Status);

NTSYSAPI_K8 NTSTATUS NTAPI NtUnmapViewOfSection(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	BaseAddress);

NTSYSAPI_K8 NTSTATUS NTAPI RtlGetExtendedContextLength(
	IN	ULONG	ContextFlags,
	OUT	PULONG	ContextLength);

//
// Object manager (used by KxDll's NtCompareObjects).
//

#ifndef STATUS_NOT_SAME_OBJECT
#  define STATUS_NOT_SAME_OBJECT	((NTSTATUS) 0xC0000264L)
#endif

#ifndef OBJ_EXCLUSIVE
#  define OBJ_EXCLUSIVE			0x00000020L
#endif

typedef enum _OBJECT_INFORMATION_CLASS {
	ObjectBasicInformation = 0,
	ObjectNameInformation = 1,
	ObjectTypeInformation = 2
} OBJECT_INFORMATION_CLASS;

typedef struct _OBJECT_BASIC_INFORMATION {
	ULONG			Attributes;
	ACCESS_MASK		GrantedAccess;
	ULONG			HandleCount;
	ULONG			PointerCount;
	ULONG			PagedPoolCharge;
	ULONG			NonPagedPoolCharge;
	ULONG			Reserved[3];
	ULONG			NameInfoSize;
	ULONG			TypeInfoSize;
	ULONG			SecurityDescriptorSize;
	LARGE_INTEGER	CreationTime;
} OBJECT_BASIC_INFORMATION, *POBJECT_BASIC_INFORMATION;

typedef struct _OBJECT_NAME_INFORMATION {
	UNICODE_STRING	Name;
} OBJECT_NAME_INFORMATION, *POBJECT_NAME_INFORMATION;

typedef struct _OBJECT_TYPE_INFORMATION {
	UNICODE_STRING	TypeName;
	// The full structure is larger; Kex8 only needs TypeName.
} OBJECT_TYPE_INFORMATION, *POBJECT_TYPE_INFORMATION;

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryObject(
	IN	HANDLE						Handle,
	IN	OBJECT_INFORMATION_CLASS	ObjectInformationClass,
	OUT	PVOID						ObjectInformation,
	IN	ULONG						ObjectInformationLength,
	OUT	PULONG						ReturnLength OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtDuplicateObject(
	IN	HANDLE		SourceProcessHandle,
	IN	HANDLE		SourceHandle,
	IN	HANDLE		TargetProcessHandle OPTIONAL,
	OUT	PHANDLE		TargetHandle OPTIONAL,
	IN	ACCESS_MASK	DesiredAccess,
	IN	ULONG		HandleAttributes,
	IN	ULONG		Options);

#define SystemExtendedHandleInformation		64

typedef struct _SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX {
	PVOID		Object;
	ULONG_PTR	UniqueProcessId;
	ULONG_PTR	HandleValue;
	ULONG		GrantedAccess;
	USHORT		CreatorBackTraceIndex;
	USHORT		ObjectTypeIndex;
	ULONG		HandleAttributes;
	ULONG		Reserved;
} SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX, *PSYSTEM_HANDLE_TABLE_ENTRY_INFO_EX;

typedef struct _SYSTEM_HANDLE_INFORMATION_EX {
	ULONG_PTR							NumberOfHandles;
	ULONG_PTR							Reserved;
	SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX	Handles[1];
} SYSTEM_HANDLE_INFORMATION_EX, *PSYSTEM_HANDLE_INFORMATION_EX;

NTSYSAPI_K8 NTSTATUS NTAPI NtQuerySystemInformation(
	IN	ULONG	SystemInformationClass,
	OUT	PVOID	SystemInformation,
	IN	ULONG	SystemInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL);

NTSYSAPI_K8 PIMAGE_NT_HEADERS NTAPI RtlImageNtHeader(
	IN	PVOID	ImageBase);

NTSYSAPI_K8 VOID NTAPI RtlInitUnicodeString(
	OUT	PUNICODE_STRING	DestinationString,
	IN	PCWSTR			SourceString OPTIONAL);

NTSYSAPI_K8 BOOLEAN NTAPI RtlPrefixUnicodeString(
	IN	PCUNICODE_STRING	String1,
	IN	PCUNICODE_STRING	String2,
	IN	BOOLEAN				CaseInsensitive);

NTSYSAPI_K8 BOOLEAN NTAPI RtlEqualUnicodeString(
	IN	PCUNICODE_STRING	String1,
	IN	PCUNICODE_STRING	String2,
	IN	BOOLEAN				CaseInsensitive);

NTSYSAPI_K8 NTSTATUS NTAPI RtlAppendUnicodeToString(
	IN OUT	PUNICODE_STRING	Destination,
	IN		PCWSTR			Source OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI RtlAppendUnicodeStringToString(
	IN OUT	PUNICODE_STRING		Destination,
	IN		PCUNICODE_STRING	Source);

NTSYSAPI_K8 VOID NTAPI RtlInitAnsiString(
	OUT	PANSI_STRING	DestinationString,
	IN	PCSTR			SourceString OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI RtlAnsiStringToUnicodeString(
	IN OUT	PUNICODE_STRING	DestinationString,
	IN		PANSI_STRING	SourceString,
	IN		BOOLEAN			AllocateDestinationString);

NTSYSAPI_K8 ULONG NTAPI RtlLengthRequiredSid(
	IN	ULONG	SubAuthorityCount);

NTSYSAPI_K8 NTSTATUS NTAPI RtlInitializeSid(
	OUT	PSID						Sid,
	IN	PSID_IDENTIFIER_AUTHORITY	IdentifierAuthority,
	IN	UCHAR						SubAuthorityCount);

NTSYSAPI_K8 PULONG NTAPI RtlSubAuthoritySid(
	IN	PSID	Sid,
	IN	ULONG	SubAuthority);

NTSYSAPI_K8 NTSTATUS NTAPI RtlUpcaseUnicodeString(
	IN OUT	PUNICODE_STRING		DestinationString,
	IN		PCUNICODE_STRING	SourceString,
	IN		BOOLEAN				AllocateDestinationString);

//
// Files (the log)
//

typedef struct _IO_STATUS_BLOCK {
	union {
		NTSTATUS	Status;
		PVOID		Pointer;
	};
	ULONG_PTR		Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

typedef struct _FILE_STANDARD_INFORMATION {
	LARGE_INTEGER	AllocationSize;
	LARGE_INTEGER	EndOfFile;
	ULONG			NumberOfLinks;
	BOOLEAN			DeletePending;
	BOOLEAN			Directory;
} FILE_STANDARD_INFORMATION, *PFILE_STANDARD_INFORMATION;

typedef struct _TIME_FIELDS {
	SHORT	Year;
	SHORT	Month;
	SHORT	Day;
	SHORT	Hour;
	SHORT	Minute;
	SHORT	Second;
	SHORT	Milliseconds;
	SHORT	Weekday;
} TIME_FIELDS, *PTIME_FIELDS;

#define FileStandardInformation			5
#define FileEndOfFileInformation		20
#define FileAttributeTagInformation		35
#define FILE_OPEN						0x00000001
#define FILE_OPEN_REPARSE_POINT			0x00200000

typedef struct _FILE_END_OF_FILE_INFORMATION {
	LARGE_INTEGER	EndOfFile;
} FILE_END_OF_FILE_INFORMATION, *PFILE_END_OF_FILE_INFORMATION;

typedef struct _FILE_ATTRIBUTE_TAG_INFORMATION {
	ULONG	FileAttributes;
	ULONG	ReparseTag;
} FILE_ATTRIBUTE_TAG_INFORMATION, *PFILE_ATTRIBUTE_TAG_INFORMATION;

NTSYSAPI_K8 NTSTATUS NTAPI NtSetInformationFile(
	IN	HANDLE				FileHandle,
	OUT	PIO_STATUS_BLOCK	IoStatusBlock,
	IN	PVOID				FileInformation,
	IN	ULONG				Length,
	IN	ULONG				FileInformationClass);
#define FILE_OPEN_IF					0x00000003
#define FILE_OVERWRITE_IF				0x00000005
#define FILE_DIRECTORY_FILE				0x00000001
#define FILE_SYNCHRONOUS_IO_NONALERT	0x00000020
#define FILE_NON_DIRECTORY_FILE			0x00000040
#define FILE_CREATED					0x00000002
#define FILE_OVERWRITTEN				0x00000003
#define FILE_WRITE_TO_END_OF_FILE		0xFFFFFFFF

NTSYSAPI_K8 NTSTATUS NTAPI NtCreateFile(
	OUT		PHANDLE				FileHandle,
	IN		ACCESS_MASK			DesiredAccess,
	IN		POBJECT_ATTRIBUTES	ObjectAttributes,
	OUT		PIO_STATUS_BLOCK	IoStatusBlock,
	IN		PLARGE_INTEGER		AllocationSize OPTIONAL,
	IN		ULONG				FileAttributes,
	IN		ULONG				ShareAccess,
	IN		ULONG				CreateDisposition,
	IN		ULONG				CreateOptions,
	IN		PVOID				EaBuffer OPTIONAL,
	IN		ULONG				EaLength);

NTSYSAPI_K8 NTSTATUS NTAPI NtOpenFile(
	OUT		PHANDLE				FileHandle,
	IN		ACCESS_MASK			DesiredAccess,
	IN		POBJECT_ATTRIBUTES	ObjectAttributes,
	OUT		PIO_STATUS_BLOCK	IoStatusBlock,
	IN		ULONG				ShareAccess,
	IN		ULONG				OpenOptions);

NTSYSAPI_K8 NTSTATUS NTAPI NtReadFile(
	IN		HANDLE				FileHandle,
	IN		HANDLE				Event OPTIONAL,
	IN		PVOID				ApcRoutine OPTIONAL,
	IN		PVOID				ApcContext OPTIONAL,
	OUT		PIO_STATUS_BLOCK	IoStatusBlock,
	OUT		PVOID				Buffer,
	IN		ULONG				Length,
	IN		PLARGE_INTEGER		ByteOffset OPTIONAL,
	IN		PULONG				Key OPTIONAL);

NTSYSAPI_K8 PVOID NTAPI RtlAddVectoredExceptionHandler(
	IN	ULONG						First,
	IN	PVECTORED_EXCEPTION_HANDLER	Handler);

NTSYSAPI_K8 NTSTATUS NTAPI NtWriteFile(
	IN		HANDLE				FileHandle,
	IN		HANDLE				Event OPTIONAL,
	IN		PVOID				ApcRoutine OPTIONAL,
	IN		PVOID				ApcContext OPTIONAL,
	OUT		PIO_STATUS_BLOCK	IoStatusBlock,
	IN		PVOID				Buffer,
	IN		ULONG				Length,
	IN		PLARGE_INTEGER		ByteOffset OPTIONAL,
	IN		PULONG				Key OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryInformationFile(
	IN		HANDLE				FileHandle,
	OUT		PIO_STATUS_BLOCK	IoStatusBlock,
	OUT		PVOID				FileInformation,
	IN		ULONG				Length,
	IN		ULONG				FileInformationClass);

NTSYSAPI_K8 BOOLEAN NTAPI RtlDosPathNameToNtPathName_U(
	IN		PCWSTR				DosFileName,
	OUT		PUNICODE_STRING		NtFileName,
	OUT		PWSTR				*FilePart OPTIONAL,
	OUT		PVOID				RelativeName OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI RtlUnicodeToUTF8N(
	OUT		PCHAR				Utf8String,
	IN		ULONG				MaxBytesInUtf8String,
	OUT		PULONG				BytesInUtf8String OPTIONAL,
	IN		PCWCH				UnicodeString,
	IN		ULONG				BytesInUnicodeString);

NTSYSAPI_K8 NTSTATUS NTAPI NtQuerySystemTime(
	OUT		PLARGE_INTEGER		SystemTime);

NTSYSAPI_K8 NTSTATUS NTAPI RtlSystemTimeToLocalTime(
	IN		PLARGE_INTEGER		SystemTime,
	OUT		PLARGE_INTEGER		LocalTime);

NTSYSAPI_K8 VOID NTAPI RtlTimeToTimeFields(
	IN		PLARGE_INTEGER		Time,
	OUT		PTIME_FIELDS		TimeFields);

//
// Hard errors and the Windows version
//

NTSYSAPI_K8 VOID NTAPI RtlAcquireSRWLockExclusive(
	IN OUT	PRTL_SRWLOCK		SrwLock);

NTSYSAPI_K8 VOID NTAPI RtlReleaseSRWLockExclusive(
	IN OUT	PRTL_SRWLOCK		SrwLock);

NTSYSAPI_K8 VOID NTAPI RtlAcquireSRWLockShared(
	IN OUT	PRTL_SRWLOCK		SrwLock);

NTSYSAPI_K8 VOID NTAPI RtlReleaseSRWLockShared(
	IN OUT	PRTL_SRWLOCK		SrwLock);

NTSYSAPI_K8 NTSTATUS NTAPI NtAssignProcessToJobObject(
	IN		HANDLE				JobHandle,
	IN		HANDLE				ProcessHandle);

NTSYSAPI_K8 NTSTATUS NTAPI NtRaiseHardError(
	IN		NTSTATUS			ErrorStatus,
	IN		ULONG				NumberOfParameters,
	IN		ULONG				UnicodeStringParameterMask,
	IN		PULONG_PTR			Parameters,
	IN		ULONG				ValidResponseOptions,
	OUT		PULONG				Response);

NTSYSAPI_K8 NTSTATUS NTAPI RtlGetVersion(
	IN OUT	PRTL_OSVERSIONINFOW	Version);

NTSYSAPI_K8 VOID NTAPI RtlGetNtVersionNumbers(
	OUT		PULONG				MajorVersion OPTIONAL,
	OUT		PULONG				MinorVersion OPTIONAL,
	OUT		PULONG				BuildNumber OPTIONAL);

NTSYSAPI_K8 NTSTATUS NTAPI RtlVerifyVersionInfo(
	IN		PRTL_OSVERSIONINFOEXW	Information,
	IN		ULONG					TypeMask,
	IN		ULONGLONG				ConditionMask);

NTSYSAPI_K8 VOID NTAPI RtlFreeUnicodeString(
	IN OUT	PUNICODE_STRING	UnicodeString);

NTSYSAPI_K8 NTSTATUS NTAPI RtlMultiByteToUnicodeN(
	OUT		PWCH	UnicodeString,
	IN		ULONG	MaxBytesInUnicodeString,
	OUT		PULONG	BytesInUnicodeString OPTIONAL,
	IN		PCSTR	MultiByteString,
	IN		ULONG	BytesInMultiByteString);

NTSYSAPI_K8 NTSTATUS NTAPI RtlMultiByteToUnicodeSize(
	OUT	PULONG	BytesInUnicodeString,
	IN	PCSTR	MultiByteString,
	IN	ULONG	BytesInMultiByteString);

NTSYSAPI_K8 PVOID NTAPI RtlAllocateHeap(
	IN	PVOID	HeapHandle,
	IN	ULONG	Flags OPTIONAL,
	IN	SIZE_T	Size);

NTSYSAPI_K8 BOOLEAN NTAPI RtlFreeHeap(
	IN	PVOID	HeapHandle,
	IN	ULONG	Flags OPTIONAL,
	IN	PVOID	BaseAddress);

NTSYSAPI_K8 NTSTATUS NTAPI NtDelayExecution(
	IN	BOOLEAN			Alertable,
	IN	PLARGE_INTEGER	DelayInterval);

NTSYSAPI_K8 NTSTATUS NTAPI NtCancelIoFile(
	IN	HANDLE				FileHandle,
	OUT	PIO_STATUS_BLOCK	IoStatusBlock);

NTSYSAPI_K8 ULONG NTAPI RtlDosSearchPath_U(
	IN	PCWSTR	Path,
	IN	PCWSTR	FileName,
	IN	PCWSTR	Extension OPTIONAL,
	IN	ULONG	BufferLength,
	OUT	PWSTR	Buffer,
	OUT	PWSTR	*FilePart OPTIONAL);

NTSYSAPI_K8 BOOLEAN NTAPI RtlDoesFileExists_U(
	IN	PCWSTR	FileName);

NTSYSAPI_K8 ULONG __cdecl DbgPrintEx(
	IN	ULONG	ComponentId,
	IN	ULONG	Level,
	IN	PCSTR	Format,
	...);

NTSYSAPI_K8 ULONG NTAPI vDbgPrintExWithPrefix(
	IN	PCSTR	Prefix,
	IN	ULONG	ComponentId,
	IN	ULONG	Level,
	IN	PCSTR	Format,
	IN	va_list	Arguments);

#ifdef __cplusplus
}
#endif
