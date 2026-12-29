///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dynimp.c
//
// Abstract:
//
//     Support for dynamic imports (LoadLibrary / GetProcAddress) of functions
//     and DLLs which Windows 8.1 does not have.
//
//     The approach is "fallback on failure": nothing that works on Windows 8.1
//     is changed. Only when the system cannot find something, the extended
//     DLLs are tried:
//
//       - GetProcAddress(kernel32 or kernelbase, "Name") fails with "procedure
//         not found": if the extended DLL for that module (kxbase) implements
//         "Name" itself, its address is returned. Functions which kxbase only
//         forwards are never returned this way, so e.g.
//         GetProcAddress(kernelbase, "WinExec") still fails, as on Windows.
//         Module handles stay the real ones: GetModuleHandle("kernel32")
//         returns kernel32, not kxbase (unlike VxKex NEXT).
//
//       - LoadLibrary("api-ms-win-core-...") or another DLL from the
//         redirection table fails with "DLL not found": the extended DLL is
//         loaded instead.
//
//       - LoadLibrary fails with "DLL not found" because a restricted search
//         order cannot reach an extended DLL which a rewritten import names:
//         the extended DLL is loaded and the LoadLibrary repeated.
//
//     kernel32 and kernelbase call ntdll's LdrLoadDll, LdrGetProcedureAddress
//     and (for GetProcAddress) LdrGetProcedureAddressForCaller through their
//     import tables. Those three entries are redirected to the wrappers below
//     as soon as kernel32/kernelbase are loaded (they are loaded after KxDll
//     is initialized, so this is done from a loader DLL notification).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define MODULE_NAME_MAX_CCH			64

//
// The Windows 8.1 loader reports an export that does not exist with
// STATUS_ENTRYPOINT_NOT_FOUND (both by name and by ordinal);
// STATUS_PROCEDURE_NOT_FOUND is accepted too for completeness.
//

//
// An API set which the schema of Windows 8.1 names, but without a DLL behind it,
// does not count as "not found": it has a status of its own.
//

#ifndef STATUS_APISET_NOT_HOSTED
#  define STATUS_APISET_NOT_HOSTED		((NTSTATUS) 0xC0000481L)
#endif

#define IS_DLL_NOT_FOUND(Status) \
	((Status) == STATUS_DLL_NOT_FOUND || (Status) == STATUS_APISET_NOT_HOSTED)

#define IS_PROCEDURE_NOT_FOUND(Status) \
	((Status) == STATUS_ENTRYPOINT_NOT_FOUND || (Status) == STATUS_PROCEDURE_NOT_FOUND)

typedef struct _KEX_EXTENDED_DLL {
	PCSTR	volatile	Name;		// pointer into the redirection table
	PVOID	volatile	Base;
	ULONG	volatile	Size;
	LONG	volatile	Claimed;	// set by the thread which fills this slot
} KEX_EXTENDED_DLL;

STATIC KEX_EXTENDED_DLL ExtendedDllCache[KEX_EXTENDED_DLL_CACHE_SIZE];

//
// The same extended DLL is named by several entries of the tables, and the
// compiler does not have to merge equal strings, so names are compared by text.
//
STATIC BOOLEAN KexpIsCachedName(
	IN	PCSTR	CachedName,
	IN	PCSTR	Name)
{
	return CachedName != NULL && (CachedName == Name || KexEqualNoCaseA(CachedName, Name));
}

//
// Build the full path of an extended DLL: <Kex3264Dir>\<Name>.dll
//
STATIC NTSTATUS KexpGetExtendedDllPath(
	IN	PCSTR			Name,
	OUT	PUNICODE_STRING	Path,
	IN	PWCHAR			Buffer,
	IN	USHORT			BufferCb)
{
	NTSTATUS Status;
	WCHAR WideName[MODULE_NAME_MAX_CCH];
	ULONG Index;

	for (Index = 0; Name[Index] != '\0' && Index < ARRAYSIZE(WideName) - 1; ++Index) {
		WideName[Index] = (WCHAR) Name[Index];
	}

	WideName[Index] = '\0';

	Path->Buffer = Buffer;
	Path->Length = 0;
	Path->MaximumLength = BufferCb;

	Status = RtlAppendUnicodeStringToString(Path, &KexData.Kex3264Dir);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(Path, L"\\");
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(Path, WideName);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(Path, L".dll");

	return Status;
}

//
// The threads which are loading an extended DLL in KexpGetExtendedDll. Programs
// hook LdrLoadDll (the overlay of Steam, injected into every game, does) and
// look functions up in their hook. A lookup which needs the same extended DLL
// would load it again, and so on until the stack runs out. Such a nested lookup
// is answered without the extended DLL instead, as Windows 8.1 would answer it;
// once the outer load is done, the DLL is in the cache for all later lookups.
//
#define KEX_LOADING_THREADS		16

STATIC ULONG volatile LoadingThreads[KEX_LOADING_THREADS];

STATIC BOOLEAN KexpIsLoadingExtendedDll(
	VOID)
{
	ULONG ThreadId = KEX_CURRENT_THREAD_ID();
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(LoadingThreads); ++Index) {
		if (LoadingThreads[Index] == ThreadId) {
			return TRUE;
		}
	}

	return FALSE;
}

//
// Returns the slot to give back to KexpEndLoadingExtendedDll, or NULL when all
// are taken (the load goes on unguarded then).
//
STATIC ULONG volatile *KexpBeginLoadingExtendedDll(
	VOID)
{
	ULONG ThreadId = KEX_CURRENT_THREAD_ID();
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(LoadingThreads); ++Index) {
		if (InterlockedCompareExchange((LONG volatile *) &LoadingThreads[Index], (LONG) ThreadId, 0) == 0) {
			return &LoadingThreads[Index];
		}
	}

	return NULL;
}

STATIC VOID KexpEndLoadingExtendedDll(
	IN	ULONG volatile	*Slot OPTIONAL)
{
	if (Slot != NULL) {
		InterlockedExchange((LONG volatile *) Slot, 0);
	}
}

//
// Load an extended DLL once and keep it loaded. Used by the GetProcAddress
// fallback, which needs the DLL but must not change reference counts that
// the program can observe.
//
STATIC KEX_EXTENDED_DLL *KexpGetExtendedDll(
	IN	PCSTR	Name)
{
	NTSTATUS Status;
	ULONG Index;
	UNICODE_STRING Path;
	WCHAR PathBuffer[KEX8_PATH_CCH];
	PVOID Base;
	PIMAGE_NT_HEADERS NtHeaders;
	ULONG volatile *LoadingSlot;

	for (Index = 0; Index < ARRAYSIZE(ExtendedDllCache); ++Index) {
		if (KexpIsCachedName(ExtendedDllCache[Index].Name, Name)) {
			return &ExtendedDllCache[Index];
		}
	}

	if (KexpIsLoadingExtendedDll()) {
		return NULL;
	}

	Status = KexpGetExtendedDllPath(Name, &Path, PathBuffer, sizeof(PathBuffer));

	if (!NT_SUCCESS(Status)) {
		return NULL;
	}

	LoadingSlot = KexpBeginLoadingExtendedDll();
	Status = LdrLoadDll(NULL, NULL, &Path, &Base);
	KexpEndLoadingExtendedDll(LoadingSlot);

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not load %wZ (0x%08lx)\n", &Path, Status);
		return NULL;
	}

	NtHeaders = RtlImageNtHeader(Base);

	if (!NtHeaders) {
		// LdrLoadDll succeeded but the result is not a valid image. Roll the
		// reference count back so we do not leak the mapping.
		LdrUnloadDll(Base);
		return NULL;
	}

	//
	// Fill an empty slot. A slot is claimed atomically, so only one thread
	// ever writes to it. Base and Size are written before Name, and Name is
	// volatile, so a concurrent reader that observes Name != NULL is
	// guaranteed to see the matching Base/Size (release/acquire ordering on
	// x86/x64 with /volatile:ms).
	//

	for (Index = 0; Index < ARRAYSIZE(ExtendedDllCache); ++Index) {
		if (KexpIsCachedName(ExtendedDllCache[Index].Name, Name)) {
			// Another thread got there first: drop our extra reference.
			LdrUnloadDll(Base);
			return &ExtendedDllCache[Index];
		}

		if (InterlockedCompareExchange(&ExtendedDllCache[Index].Claimed, 1, 0) == 0) {
			ExtendedDllCache[Index].Base = Base;
			ExtendedDllCache[Index].Size = NtHeaders->OptionalHeader.SizeOfImage;
			ExtendedDllCache[Index].Name = Name;
			return &ExtendedDllCache[Index];
		}
	}

	// No free slot (rewrite.c makes sure at build time that there is always one):
	// do not keep the just-loaded DLL around with an extra reference that the
	// program cannot observe.
	KexLog("No room to keep %hs loaded\n", Name);
	LdrUnloadDll(Base);
	return NULL;
}

//
// The rewritten import of a DLL names an extended DLL, which the loader finds
// through %PATH% or the directory added by LdrAddDllDirectory. A program which
// restricts the search (SetDefaultDllDirectories, LOAD_LIBRARY_SEARCH_*) rules
// out both, so the load fails although the original system DLL would have been
// found. The search order of the program must stay as it is, but the loader
// resolves imports to a loaded module of that name wherever it came from. So
// load the extended DLLs which are needed but not loaded yet, by full path.
//
// Returns TRUE if at least one was loaded, i.e. if another attempt makes sense.
// Each attempt reports only the first missing DLL, and it may be an import of
// an image which the previous attempt did not get to.
//
STATIC BOOLEAN KexpLoadNeededExtendedDlls(
	VOID)
{
	ULONG Index;
	PCSTR Name;
	BOOLEAN Loaded;

	Index = 0;
	Loaded = FALSE;

	while ((Name = KexNextNeededExtendedDll(&Index)) != NULL) {
		UNICODE_STRING Path;
		UNICODE_STRING BaseName;
		WCHAR PathBuffer[KEX8_PATH_CCH];
		PVOID Handle;

		if (!NT_SUCCESS(KexpGetExtendedDllPath(Name, &Path, PathBuffer, sizeof(PathBuffer)))) {
			continue;
		}

		//
		// Loading by full path would map a second copy of a DLL which was found
		// somewhere else, e.g. next to the EXE.
		//

		BaseName.Buffer = Path.Buffer + (KexData.Kex3264Dir.Length / sizeof(WCHAR)) + 1;
		BaseName.Length = Path.Length - KexData.Kex3264Dir.Length - sizeof(WCHAR);
		BaseName.MaximumLength = BaseName.Length;

		if (NT_SUCCESS(LdrGetDllHandle(NULL, NULL, &BaseName, &Handle))) {
			continue;
		}

		if (KexpGetExtendedDll(Name)) {
			Loaded = TRUE;
		}
	}

	return Loaded;
}

//
// Get the internal name of a loaded module from its export directory, e.g.
// "KERNEL32.dll". The module must be a valid, loaded image.
//
STATIC PCSTR KexpGetModuleExportName(
	IN	PVOID	DllHandle,
	OUT	PULONG	Length)
{
	PIMAGE_NT_HEADERS NtHeaders;
	PIMAGE_EXPORT_DIRECTORY ExportDirectory;
	PIMAGE_DATA_DIRECTORY DataDirectory;
	ULONG SizeOfImage;
	PCSTR Name;
	ULONG Cch;

	// Data file and image resource mappings have the low bits set.
	if (DllHandle == NULL || ((ULONG_PTR) DllHandle & 3) != 0) {
		return NULL;
	}

	NtHeaders = RtlImageNtHeader(DllHandle);

	if (!NtHeaders || NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXPORT) {
		return NULL;
	}

	SizeOfImage = NtHeaders->OptionalHeader.SizeOfImage;
	DataDirectory = &NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];

	if (DataDirectory->VirtualAddress == 0 ||
		!KexIsInRange(
			(ULONG_PTR) DllHandle + DataDirectory->VirtualAddress,
			sizeof(IMAGE_EXPORT_DIRECTORY),
			(ULONG_PTR) DllHandle,
			SizeOfImage)) {

		return NULL;
	}

	ExportDirectory = (PIMAGE_EXPORT_DIRECTORY) ((PBYTE) DllHandle + DataDirectory->VirtualAddress);

	if (ExportDirectory->Name == 0 || ExportDirectory->Name >= SizeOfImage) {
		return NULL;
	}

	Name = (PCSTR) DllHandle + ExportDirectory->Name;

	for (Cch = 0; Cch < MODULE_NAME_MAX_CCH && ExportDirectory->Name + Cch < SizeOfImage; ++Cch) {
		if (Name[Cch] == '\0') {
			*Length = Cch;
			return Name;
		}
	}

	return NULL;
}

STATIC BOOLEAN KexpNameIsInList(
	IN	PANSI_STRING		Name,
	IN	CONST ANSI_STRING	*List,
	IN	ULONG				Count)
{
	ULONG Index;

	for (Index = 0; Index < Count; ++Index) {
		if (Name->Length == List[Index].Length &&
			memcmp(Name->Buffer, List[Index].Buffer, List[Index].Length) == 0) {

			return TRUE;
		}
	}

	return FALSE;
}

//
// Functions which the extended DLLs have for static imports, but whose real
// feature Windows 8.1 cannot provide. Programs look these up to find out whether
// the feature exists: V8 takes the presence of VirtualAlloc2 and MapViewOfFile3
// to mean that placeholder reservations work, and crashes when they do not.
// Not finding them sends such programs to their code for older systems. Pseudo
// consoles are the same: the functions are stubs, and a terminal which looks them
// up goes on to its fallback.
//
STATIC BOOLEAN KexpIsHiddenFromLookups(
	IN	PANSI_STRING	ProcedureName)
{
	STATIC CONST ANSI_STRING Names[] = {
		RTL_CONSTANT_STRING("VirtualAlloc2"),
		RTL_CONSTANT_STRING("VirtualAlloc2FromApp"),
		RTL_CONSTANT_STRING("MapViewOfFile3"),
		RTL_CONSTANT_STRING("MapViewOfFile3FromApp"),
		RTL_CONSTANT_STRING("CreatePseudoConsole"),
		RTL_CONSTANT_STRING("ResizePseudoConsole"),
		RTL_CONSTANT_STRING("ClosePseudoConsole"),
	};

	return KexpNameIsInList(ProcedureName, Names, ARRAYSIZE(Names));
}

//
// Whether Address is in kernelbase and the lookup was in kernel32: a function
// which kernelbase of Windows 8.1 has and its kernel32 does not export, such as
// DiscardVirtualMemory. Kernel32 of Windows 10 exports them, forwarded to
// kernelbase, and so does KxBase.
//
STATIC BOOLEAN KexpIsKernel32FunctionInKernelBase(
	IN	PCSTR	ModuleName,
	IN	ULONG	ModuleNameLength,
	IN	PVOID	Address)
{
	STATIC UNICODE_STRING KernelBaseName = RTL_CONSTANT_STRING(L"kernelbase.dll");
	PVOID KernelBase;
	PIMAGE_NT_HEADERS NtHeaders;

	if (ModuleNameLength != 12 || !KexEqualNoCaseA_N(ModuleName, "KERNEL32.dll", 12) ||
		!NT_SUCCESS(LdrGetDllHandle(NULL, NULL, &KernelBaseName, &KernelBase)) ||
		(NtHeaders = RtlImageNtHeader(KernelBase)) == NULL) {

		return FALSE;
	}

	return KexIsInRange((ULONG_PTR) Address, 1, (ULONG_PTR) KernelBase, NtHeaders->OptionalHeader.SizeOfImage);
}

//
// GetProcAddress fallback: look the procedure up in the extended DLL of the
// module, and accept it if the extended DLL implements it itself. What it
// forwards is accepted only in the case above: anything else would give a module
// a function which it does not have on Windows 10 either, such as WinExec (of
// kernel32, forwarded by KxBase) looked up in kernelbase.
//
STATIC NTSTATUS KexpGetProcedureFromExtendedDll(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName,
	OUT	PVOID			*ProcedureAddress)
{
	NTSTATUS Status;
	PCSTR ModuleName;
	ULONG ModuleNameLength;
	PCSTR ExtendedName;
	KEX_EXTENDED_DLL *Extended;
	PVOID Address;

	if (ProcedureName == NULL) {
		// Import by ordinal: ordinals of extended DLLs have no relation to the
		// ordinals of the original DLL.
		return STATUS_PROCEDURE_NOT_FOUND;
	}

	if (KexpIsHiddenFromLookups(ProcedureName)) {
		return STATUS_PROCEDURE_NOT_FOUND;
	}

	ModuleName = KexpGetModuleExportName(DllHandle, &ModuleNameLength);

	if (!ModuleName) {
		return STATUS_PROCEDURE_NOT_FOUND;
	}

	ExtendedName = KexLookupFallbackDll(ModuleName, ModuleNameLength);

	if (!ExtendedName) {
		return STATUS_PROCEDURE_NOT_FOUND;
	}

	Extended = KexpGetExtendedDll(ExtendedName);

	if (!Extended || Extended->Base == DllHandle) {
		return STATUS_PROCEDURE_NOT_FOUND;
	}

	Status = LdrGetProcedureAddress(Extended->Base, ProcedureName, 0, &Address);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	if (!KexIsInRange((ULONG_PTR) Address, 1, (ULONG_PTR) Extended->Base, Extended->Size) &&
		!(KexFeature(KEX8_FEATURE_FORWARDED_LOOKUPS) &&
		  KexpIsKernel32FunctionInKernelBase(ModuleName, ModuleNameLength, Address))) {

		return STATUS_PROCEDURE_NOT_FOUND;
	}

	KexLogVerbose("GetProcAddress fallback: %hs!%hZ -> %hs\n", ModuleName, ProcedureName, ExtendedName);

	*ProcedureAddress = Address;
	return STATUS_SUCCESS;
}

//
// The replacements are for programs. Windows DLLs keep what they asked for, and
// so do the extended DLLs: KxSspi looking up InitSecurityInterface in schannex
// (whose export directory calls it schannel.dll) must not be given itself.
//
STATIC DECLSPEC_NOINLINE BOOLEAN KexpCallerGetsReplacements(
	IN	PVOID	CallerAddress)
{
	KEX8_IMAGE_NAME ImageName;
	UNICODE_STRING BaseName;

	if (!NT_SUCCESS(KexQueryImageName(CallerAddress, &ImageName))) {
		return TRUE;
	}

	KexGetBaseName(&ImageName.Name, &BaseName);

	return (!KexIsWindowsImageName(&ImageName.Name) && !KexIsExtendedDllName(&BaseName));
}

//
// Should a function of a system DLL, which exists there, be replaced by the one
// of the extended DLL when it is looked up by name?
//
//   - WinRT activation: C++/WinRT (and with it Qt 6) does not import
//     RoGetActivationFactory, it loads combase.dll and looks the function up.
//     With the real one, Qt gets the UISettings of Windows 8.1, which has no
//     IUISettings3, and crashes on start.
//
//   - Version spoofing: a program looking up a version function has to get the
//     replacement as well, or it would see the real version.
//
STATIC BOOLEAN KexpShouldReplaceLookedUpProcedure(
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	PVOID			CallerAddress)
{
	STATIC CONST ANSI_STRING WinRtNames[] = {
		RTL_CONSTANT_STRING("RoGetActivationFactory"),
		RTL_CONSTANT_STRING("RoActivateInstance"),
	};

	//
	// All of them have to be replaced together: the handles of schannex cannot
	// be given to the functions of the system (see KxSspi). curl, for one, loads
	// secur32.dll and looks up InitSecurityInterface.
	//

	STATIC CONST ANSI_STRING SspiNames[] = {
		RTL_CONSTANT_STRING("AcquireCredentialsHandleA"),
		RTL_CONSTANT_STRING("AcquireCredentialsHandleW"),
		RTL_CONSTANT_STRING("AddCredentialsA"),
		RTL_CONSTANT_STRING("AddCredentialsW"),
		RTL_CONSTANT_STRING("ApplyControlToken"),
		RTL_CONSTANT_STRING("CompleteAuthToken"),
		RTL_CONSTANT_STRING("DecryptMessage"),
		RTL_CONSTANT_STRING("DeleteSecurityContext"),
		RTL_CONSTANT_STRING("EncryptMessage"),
		RTL_CONSTANT_STRING("ExportSecurityContext"),
		RTL_CONSTANT_STRING("FreeCredentialsHandle"),
		RTL_CONSTANT_STRING("ImpersonateSecurityContext"),
		RTL_CONSTANT_STRING("InitSecurityInterfaceA"),
		RTL_CONSTANT_STRING("InitSecurityInterfaceW"),
		RTL_CONSTANT_STRING("InitializeSecurityContextA"),
		RTL_CONSTANT_STRING("InitializeSecurityContextW"),
		RTL_CONSTANT_STRING("MakeSignature"),
		RTL_CONSTANT_STRING("QueryContextAttributesA"),
		RTL_CONSTANT_STRING("QueryContextAttributesW"),
		RTL_CONSTANT_STRING("QueryCredentialsAttributesA"),
		RTL_CONSTANT_STRING("QueryCredentialsAttributesW"),
		RTL_CONSTANT_STRING("QuerySecurityContextToken"),
		RTL_CONSTANT_STRING("RevertSecurityContext"),
		RTL_CONSTANT_STRING("SetContextAttributesA"),
		RTL_CONSTANT_STRING("SetContextAttributesW"),
		RTL_CONSTANT_STRING("VerifySignature"),
	};

	//
	// They hand Kex8 on to the child processes which the Secondary Logon service
	// creates, see KxAdvapi. The information classes are in KxNt.
	//

	STATIC CONST ANSI_STRING ProcessNames[] = {
		RTL_CONSTANT_STRING("CreateProcessWithTokenW"),
		RTL_CONSTANT_STRING("CreateProcessWithLogonW"),
		RTL_CONSTANT_STRING("NtQueryInformationProcess"),
		RTL_CONSTANT_STRING("ZwQueryInformationProcess"),
		RTL_CONSTANT_STRING("NtSetInformationProcess"),
		RTL_CONSTANT_STRING("ZwSetInformationProcess"),
		RTL_CONSTANT_STRING("NtQueryInformationThread"),
		RTL_CONSTANT_STRING("ZwQueryInformationThread"),
		RTL_CONSTANT_STRING("NtSetInformationThread"),
		RTL_CONSTANT_STRING("ZwSetInformationThread"),
		// The sandbox of Chromium looks them up (see KxBase\process.c).
		RTL_CONSTANT_STRING("SetProcessMitigationPolicy"),
		RTL_CONSTANT_STRING("GetProcessMitigationPolicy"),
	};

	//
	// They understand the pseudo-handles of Windows 10 for algorithms, which
	// bcrypt.dll of Windows 8.1 takes for pointers (see KxCryp). Steam delay-loads
	// bcrypt.dll for BCryptGenRandom with BCRYPT_RNG_ALG_HANDLE.
	//

	STATIC CONST ANSI_STRING CryptNames[] = {
		RTL_CONSTANT_STRING("BCryptGenRandom"),
		RTL_CONSTANT_STRING("BCryptCreateHash"),
		RTL_CONSTANT_STRING("BCryptGenerateSymmetricKey"),
		RTL_CONSTANT_STRING("BCryptGenerateKeyPair"),
		RTL_CONSTANT_STRING("BCryptImportKey"),
		RTL_CONSTANT_STRING("BCryptImportKeyPair"),
		RTL_CONSTANT_STRING("BCryptDeriveKeyPBKDF2"),
		RTL_CONSTANT_STRING("BCryptGetProperty"),
		RTL_CONSTANT_STRING("BCryptSetProperty"),
		RTL_CONSTANT_STRING("BCryptCloseAlgorithmProvider"),
	};

	STATIC CONST ANSI_STRING VersionNames[] = {
		RTL_CONSTANT_STRING("GetVersion"),
		RTL_CONSTANT_STRING("GetVersionExA"),
		RTL_CONSTANT_STRING("GetVersionExW"),
		RTL_CONSTANT_STRING("VerifyVersionInfoA"),
		RTL_CONSTANT_STRING("VerifyVersionInfoW"),
		RTL_CONSTANT_STRING("RtlGetVersion"),
		RTL_CONSTANT_STRING("RtlGetNtVersionNumbers"),
		RTL_CONSTANT_STRING("RtlVerifyVersionInfo"),
	};

	if (ProcedureName == NULL || CallerAddress == NULL) {
		return FALSE;
	}

	if (!KexpNameIsInList(ProcedureName, WinRtNames, ARRAYSIZE(WinRtNames)) &&
		!KexpNameIsInList(ProcedureName, SspiNames, ARRAYSIZE(SspiNames)) &&
		!KexpNameIsInList(ProcedureName, ProcessNames, ARRAYSIZE(ProcessNames)) &&
		!KexpNameIsInList(ProcedureName, CryptNames, ARRAYSIZE(CryptNames)) &&
		!(KexQuerySpoofedVersion(NULL, NULL, NULL, NULL) &&
		  KexpNameIsInList(ProcedureName, VersionNames, ARRAYSIZE(VersionNames)))) {

		return FALSE;
	}

	return KexpCallerGetsReplacements(CallerAddress);
}

//
// One line per function and process is what makes the log useful: programs look
// up the same function over and over. The table is filled in lock-free, and
// when it is full the rest is left out, with a note.
//
#define KEX_MISSING_REPORTS		512

//
// Graphics applications probe DLL exports before asking the graphics API's own
// command resolver. Missing exports in those loaders need no diagnostic.
//
STATIC CONST PCSTR UnchangedModules[] = {
	"opengl32.dll",
	"glu32.dll",
	"vulkan-1.dll",
};

STATIC BOOLEAN KexpIsUnchangedModule(
	IN	PCSTR	ModuleName)
{
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(UnchangedModules); ++Index) {
		if (KexEqualNoCaseA(ModuleName, UnchangedModules[Index])) {
			return TRUE;
		}
	}

	return FALSE;
}

STATIC LONG volatile MissingReports[KEX_MISSING_REPORTS];

STATIC BOOLEAN KexpIsFirstMissingReport(
	IN	PCSTR			ModuleName,
	IN	PANSI_STRING	ProcedureName)
{
	ULONG Hash = 2166136261UL;
	ULONG Index;
	PCSTR Character;

	for (Character = ModuleName; *Character != '\0'; ++Character) {
		Hash = (Hash ^ (UCHAR) *Character) * 16777619UL;
	}

	for (Index = 0; Index < ProcedureName->Length; ++Index) {
		Hash = (Hash ^ (UCHAR) ProcedureName->Buffer[Index]) * 16777619UL;
	}

	if (Hash == 0) {
		Hash = 1;
	}

	for (Index = 0; Index < KEX_MISSING_REPORTS; ++Index) {
		LONG Seen = InterlockedCompareExchange(&MissingReports[Index], (LONG) Hash, 0);

		if (Seen == 0) {
			if (Index == KEX_MISSING_REPORTS - 1) {
				KexLog("Further functions which are not found are not logged\n");
			}

			return TRUE;
		}

		if (Seen == (LONG) Hash) {
			return FALSE;
		}
	}

	return FALSE;
}

//
// A program looked for a function of Windows and neither Windows 8.1 nor Kex8
// has it. It often goes on with less, and this is the only trace of that.
//
STATIC DECLSPEC_NOINLINE VOID KexpReportMissingProcedure(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	PVOID			CallerAddress OPTIONAL)
{
	KEX8_IMAGE_NAME ImageName;
	UNICODE_STRING BaseName;
	PCSTR ModuleName;
	ULONG ModuleNameLength;

	if (ProcedureName == NULL || CallerAddress == NULL || KexpIsHiddenFromLookups(ProcedureName)) {
		return;
	}

	ModuleName = KexpGetModuleExportName(DllHandle, &ModuleNameLength);

	if (ModuleName == NULL ||
		KexpIsUnchangedModule(ModuleName) ||
		!AshModuleIsWindowsModule(DllHandle) ||
		!KexpCallerGetsReplacements(CallerAddress) ||
		!KexpIsFirstMissingReport(ModuleName, ProcedureName)) {

		return;
	}

	if (NT_SUCCESS(KexQueryImageName(CallerAddress, &ImageName))) {
		KexGetBaseName(&ImageName.Name, &BaseName);
		KexLog("Function not found: %hs!%hZ, looked up by %wZ\n", ModuleName, ProcedureName, &BaseName);
	} else {
		KexLog("Function not found: %hs!%hZ\n", ModuleName, ProcedureName);
	}
}

STATIC NTSTATUS NTAPI KexLdrGetProcedureAddressForCaller(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	ULONG			ProcedureNumber OPTIONAL,
	OUT	PVOID			*ProcedureAddress,
	IN	ULONG			Flags,
	IN	PVOID			CallerAddress)
{
	NTSTATUS Status;

	if (KexData.LimitedMode != 0) {
		return LdrGetProcedureAddressForCaller(DllHandle, ProcedureName, ProcedureNumber, ProcedureAddress, Flags, CallerAddress);
	}

	if (KexpShouldReplaceLookedUpProcedure(ProcedureName, CallerAddress) &&
		NT_SUCCESS(KexpGetProcedureFromExtendedDll(DllHandle, ProcedureName, ProcedureAddress))) {

		return STATUS_SUCCESS;
	}

	Status = LdrGetProcedureAddressForCaller(
		DllHandle,
		ProcedureName,
		ProcedureNumber,
		ProcedureAddress,
		Flags,
		CallerAddress);

	if (IS_PROCEDURE_NOT_FOUND(Status)) {
		NTSTATUS FallbackStatus;

		FallbackStatus = KexpGetProcedureFromExtendedDll(DllHandle, ProcedureName, ProcedureAddress);

		if (NT_SUCCESS(FallbackStatus)) {
			Status = FallbackStatus;
		} else {
			KexpReportMissingProcedure(DllHandle, ProcedureName, CallerAddress);
		}
	}

	return Status;
}

STATIC NTSTATUS NTAPI KexLdrGetProcedureAddress(
	IN	PVOID			DllHandle,
	IN	PANSI_STRING	ProcedureName OPTIONAL,
	IN	ULONG			ProcedureNumber OPTIONAL,
	OUT	PVOID			*ProcedureAddress)
{
	NTSTATUS Status;

	Status = LdrGetProcedureAddress(DllHandle, ProcedureName, ProcedureNumber, ProcedureAddress);

	if (KexData.LimitedMode == 0 && IS_PROCEDURE_NOT_FOUND(Status)) {
		NTSTATUS FallbackStatus;

		FallbackStatus = KexpGetProcedureFromExtendedDll(DllHandle, ProcedureName, ProcedureAddress);

		if (NT_SUCCESS(FallbackStatus)) {
			Status = FallbackStatus;
		}
	}

	return Status;
}

//
// Copies a plain DLL name to narrow characters. Paths are refused.
//
STATIC BOOLEAN KexpGetPlainDllName(
	IN	PUNICODE_STRING	DllName,
	OUT	PCHAR			Name,
	OUT	PULONG			Length)
{
	ULONG Cch;
	ULONG Index;

	if (DllName == NULL || DllName->Buffer == NULL) {
		return FALSE;
	}

	Cch = DllName->Length / sizeof(WCHAR);

	if (Cch == 0 || Cch >= MODULE_NAME_MAX_CCH) {
		return FALSE;
	}

	for (Index = 0; Index < Cch; ++Index) {
		WCHAR Character;

		Character = DllName->Buffer[Index];

		if (Character == '\\' || Character == '/' || Character == ':' || Character > 0x7F) {
			return FALSE;
		}

		Name[Index] = (CHAR) Character;
	}

	*Length = Cch;
	return TRUE;
}

//
// A full path into the system directory, as C:\Windows\System32\secur32.dll, is
// the same DLL as the plain name. A DLL of that name anywhere else belongs to the
// program, such as a wrapper of dxgi.dll next to it, and is left alone.
//
#define KEX_SHARED_SYSTEM_ROOT	((PCWSTR) (ULONG_PTR) 0x7FFE0030)	// KUSER_SHARED_DATA.NtSystemRoot

STATIC BOOLEAN KexpGetSystemDllName(
	IN	PUNICODE_STRING	DllName,
	OUT	PCHAR			Name,
	OUT	PULONG			Length)
{
	STATIC CONST UNICODE_STRING Directories[] = {
		RTL_CONSTANT_STRING(L"\\System32\\"),
		RTL_CONSTANT_STRING(L"\\SysWOW64\\"),
	};

	UNICODE_STRING Root;
	UNICODE_STRING Rest;
	ULONG Index;

	if (DllName == NULL || DllName->Buffer == NULL) {
		return FALSE;
	}

	RtlInitUnicodeString(&Root, KEX_SHARED_SYSTEM_ROOT);

	if (Root.Length == 0 || !RtlPrefixUnicodeString(&Root, DllName, TRUE)) {
		return FALSE;
	}

	Rest.Buffer = DllName->Buffer + Root.Length / sizeof(WCHAR);
	Rest.Length = DllName->Length - Root.Length;
	Rest.MaximumLength = Rest.Length;

	for (Index = 0; Index < ARRAYSIZE(Directories); ++Index) {
		if (RtlPrefixUnicodeString(&Directories[Index], &Rest, TRUE)) {
			UNICODE_STRING File;

			File.Buffer = Rest.Buffer + Directories[Index].Length / sizeof(WCHAR);
			File.Length = Rest.Length - Directories[Index].Length;
			File.MaximumLength = File.Length;

			// Refuses what is in a subdirectory.
			return KexpGetPlainDllName(&File, Name, Length);
		}
	}

	return FALSE;
}

// A VKD3D loader can find d3d12core.dll relative to its own loader path.
// The private imports make that path point to the Kex32 or Kex64 directory.
STATIC PCSTR KexpGetVkd3dForLoad(
	IN	PUNICODE_STRING	DllName,
	IN	PCSTR			PlainName OPTIONAL,
	IN	ULONG			Length)
{
	STATIC CONST UNICODE_STRING CoreRelativePath = RTL_CONSTANT_STRING(L"\\d3d12core.dll");
	UNICODE_STRING Rest;

	if (!KexData.EnableVkd3d || KexData.LimitedMode != 0) {
		return NULL;
	}

	if (PlainName != NULL) {
		return KexLookupVkd3dDll(PlainName, Length);
	}

	if (DllName == NULL || DllName->Buffer == NULL ||
		!RtlPrefixUnicodeString(&KexData.Kex3264Dir, DllName, TRUE)) {
		return NULL;
	}

	Rest.Buffer = DllName->Buffer + KexData.Kex3264Dir.Length / sizeof(WCHAR);
	Rest.Length = DllName->Length - KexData.Kex3264Dir.Length;
	Rest.MaximumLength = Rest.Length;
	return RtlEqualUnicodeString(&Rest, &CoreRelativePath, TRUE) ?
		KexLookupVkd3dDll("d3d12core", sizeof("d3d12core") - 1) : NULL;
}

STATIC NTSTATUS KexpLoadWithExtendedDlls(
	IN	PWSTR			SearchPath OPTIONAL,
	IN	PULONG			DllCharacteristics OPTIONAL,
	IN	PUNICODE_STRING	DllName,
	OUT	PVOID			*DllHandle)
{
	ULONG Attempt;
	NTSTATUS Status = LdrLoadDll(SearchPath, DllCharacteristics, DllName, DllHandle);

	if (KexData.LimitedMode == 0) {
		// Each retry must have found another missing dependency.
		for (Attempt = 0; Status == STATUS_DLL_NOT_FOUND &&
			Attempt < KEX_EXTENDED_DLL_CACHE_SIZE && KexpLoadNeededExtendedDlls(); ++Attempt) {
			Status = LdrLoadDll(SearchPath, DllCharacteristics, DllName, DllHandle);
		}
	}

	return Status;
}

//
// LoadLibrary fallback: if a DLL from the redirection table (or an API set
// which Windows 8.1 does not have) cannot be found, load the extended DLL, or
// the DLL of Windows which hosts the contract of that API set.
// Only plain DLL names are considered, not paths.
//
// A few DLLs get the extended one in any case (AlwaysForLoad in the table),
// also by their full path in the system directory.
//
STATIC NTSTATUS NTAPI KexLdrLoadDll(
	IN	PWSTR			SearchPath OPTIONAL,
	IN	PULONG			DllCharacteristics OPTIONAL,
	IN	PUNICODE_STRING	DllName,
	OUT	PVOID			*DllHandle)
{
	NTSTATUS Status;
	NTSTATUS FallbackStatus;
	CHAR Name[MODULE_NAME_MAX_CCH];
	ULONG Cch;
	BOOLEAN HasPlainName;
	PCSTR Vkd3d;
	PCSTR ExtendedName;
	UNICODE_STRING Path;
	WCHAR PathBuffer[KEX8_PATH_CCH];

	Cch = 0;
	HasPlainName = KexpGetPlainDllName(DllName, Name, &Cch) || KexpGetSystemDllName(DllName, Name, &Cch);
	Vkd3d = KexpGetVkd3dForLoad(DllName, HasPlainName ? Name : NULL, Cch);
	if (Vkd3d != NULL) {
		Status = KexpGetExtendedDllPath(Vkd3d, &Path, PathBuffer, sizeof(PathBuffer));
		if (!NT_SUCCESS(Status)) {
			return Status;
		}

		Status = KexpLoadWithExtendedDlls(NULL, DllCharacteristics, &Path, DllHandle);

		if (NT_SUCCESS(Status)) {
			KexLogVerbose("LoadLibrary redirected to VKD3D: %wZ -> %wZ\n", DllName, &Path);
		} else {
			KexLog("Could not load VKD3D module %wZ (0x%08lx)\n", &Path, Status);
		}
		return Status;
	}

	if (HasPlainName) {
		ExtendedName = KexLookupAlwaysRedirectedDll(Name, Cch);

		// PowerShell and the like (KEX8_LIMITED_TLS) are there for TLS 1.3 only.
		if (ExtendedName != NULL && KexData.LimitedMode != 0 &&
			!(KexData.LimitedMode == KEX8_LIMITED_TLS && KexEqualA(ExtendedName, "kxsspi"))) {

			ExtendedName = NULL;
		}

		if (ExtendedName != NULL &&
			NT_SUCCESS(KexpGetExtendedDllPath(ExtendedName, &Path, PathBuffer, sizeof(PathBuffer))) &&
			NT_SUCCESS(LdrLoadDll(NULL, DllCharacteristics, &Path, DllHandle))) {

			KexLogVerbose("LoadLibrary redirected: %wZ -> %wZ\n", DllName, &Path);
			return STATUS_SUCCESS;
		}
	}

	Status = KexpLoadWithExtendedDlls(SearchPath, DllCharacteristics, DllName, DllHandle);

	if (KexData.LimitedMode != 0) {
		return Status;
	}

	if (!IS_DLL_NOT_FOUND(Status) || !KexpGetPlainDllName(DllName, Name, &Cch)) {
		return Status;
	}

	ExtendedName = KexLookupFallbackDll(Name, Cch);

	if (!ExtendedName) {
		//
		// Also the rewritten name of a delay-load import, e.g. "kxtheme.dll".
		//

		ExtendedName = KexLookupExtendedDllName(Name, Cch);
	}

	if (!ExtendedName) {
		CHAR Host[32];

		if (KexLookupApiSetHost(Name, Cch, Host, sizeof(Host))) {
			WCHAR HostBuffer[40];
			UNICODE_STRING HostName;
			ULONG Index;

			for (Index = 0; Host[Index] != '\0' && Index < ARRAYSIZE(HostBuffer) - 5; ++Index) {
				HostBuffer[Index] = (WCHAR) Host[Index];
			}

			HostBuffer[Index] = '\0';
			HostName.Buffer = HostBuffer;
			HostName.Length = (USHORT) (Index * sizeof(WCHAR));
			HostName.MaximumLength = sizeof(HostBuffer);

			if (NT_SUCCESS(RtlAppendUnicodeToString(&HostName, L".dll")) &&
				NT_SUCCESS(FallbackStatus = LdrLoadDll(NULL, DllCharacteristics, &HostName, DllHandle))) {

				KexLogVerbose("LoadLibrary fallback: %wZ -> %wZ\n", DllName, &HostName);
				return FallbackStatus;
			}
		}

		return Status;
	}

	if (!NT_SUCCESS(KexpGetExtendedDllPath(ExtendedName, &Path, PathBuffer, sizeof(PathBuffer)))) {
		return Status;
	}

	//
	// Load it through LdrLoadDll (rather than returning a cached handle), so
	// that the reference count is correct for the FreeLibrary the program
	// will eventually call.
	//

	FallbackStatus = LdrLoadDll(NULL, DllCharacteristics, &Path, DllHandle);

	if (!NT_SUCCESS(FallbackStatus)) {
		return Status;
	}

	KexLogVerbose("LoadLibrary fallback: %wZ -> %wZ\n", DllName, &Path);
	return FallbackStatus;
}

//
// Redirect one import of a module (looked up by name through the import name
// table). Returns TRUE if the entry was found and changed.
//
BOOLEAN KexRedirectImport(
	IN	PBYTE	Base,
	IN	PCSTR	DllName,
	IN	PCSTR	FunctionName,
	IN	PVOID	NewAddress,
	OUT	PVOID	*OldAddress OPTIONAL)
{
	PIMAGE_NT_HEADERS NtHeaders;
	ULONG SizeOfImage;
	ULONG ImportRva;

	NtHeaders = RtlImageNtHeader(Base);

	if (!NtHeaders || NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
		return FALSE;
	}

	SizeOfImage = NtHeaders->OptionalHeader.SizeOfImage;
	ImportRva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

	while (ImportRva != 0 &&
		   KexIsInRange((ULONG_PTR) Base + ImportRva, sizeof(IMAGE_IMPORT_DESCRIPTOR), (ULONG_PTR) Base, SizeOfImage)) {

		PIMAGE_IMPORT_DESCRIPTOR Descriptor;
		PIMAGE_THUNK_DATA Names;
		PIMAGE_THUNK_DATA Addresses;

		Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (Base + ImportRva);

		if (Descriptor->Name == 0) {
			break;
		}

		ImportRva += sizeof(IMAGE_IMPORT_DESCRIPTOR);

		if (Descriptor->OriginalFirstThunk == 0 ||
			Descriptor->Name >= SizeOfImage ||
			!KexEqualNoCaseA((PCSTR) Base + Descriptor->Name, DllName)) {

			continue;
		}

		Names = (PIMAGE_THUNK_DATA) (Base + Descriptor->OriginalFirstThunk);
		Addresses = (PIMAGE_THUNK_DATA) (Base + Descriptor->FirstThunk);

		for (; KexIsInRange((ULONG_PTR) Names, sizeof(*Names), (ULONG_PTR) Base, SizeOfImage) &&
			   KexIsInRange((ULONG_PTR) Addresses, sizeof(*Addresses), (ULONG_PTR) Base, SizeOfImage) &&
			   Names->u1.AddressOfData != 0;
			 ++Names, ++Addresses) {

			PIMAGE_IMPORT_BY_NAME ImportByName;
			PVOID BaseAddress;
			SIZE_T RegionSize;
			ULONG OldProtect;

			if (IMAGE_SNAP_BY_ORDINAL(Names->u1.Ordinal) ||
				Names->u1.AddressOfData >= SizeOfImage) {

				continue;
			}

			ImportByName = (PIMAGE_IMPORT_BY_NAME) (Base + Names->u1.AddressOfData);

			if (!KexEqualA((PCSTR) ImportByName->Name, FunctionName)) {
				continue;
			}

			BaseAddress = &Addresses->u1.Function;
			RegionSize = sizeof(Addresses->u1.Function);

			if (!NT_SUCCESS(NtProtectVirtualMemory(
					NtCurrentProcess(),
					&BaseAddress,
					&RegionSize,
					PAGE_READWRITE,
					&OldProtect))) {

				return FALSE;
			}

			{
				PVOID Previous = InterlockedExchangePointer((PVOID volatile *) &Addresses->u1.Function, NewAddress);

				if (OldAddress != NULL) {
					*OldAddress = Previous;
				}
			}

			NtProtectVirtualMemory(
				NtCurrentProcess(),
				&BaseAddress,
				&RegionSize,
				OldProtect,
				&OldProtect);

			return TRUE;
		}
	}

	return FALSE;
}

//
// Redirect the import of a module whose slot holds OldAddress, an import from
// DllName by name or by ordinal. Returns TRUE if one was changed. The import
// table must have been filled in already.
//
BOOLEAN KexRedirectImportByAddress(
	IN	PBYTE	Base,
	IN	PCSTR	DllName,
	IN	PVOID	OldAddress,
	IN	PVOID	NewAddress)
{
	PIMAGE_NT_HEADERS NtHeaders;
	ULONG SizeOfImage;
	ULONG ImportRva;

	NtHeaders = RtlImageNtHeader(Base);

	if (!NtHeaders || OldAddress == NULL || NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
		return FALSE;
	}

	SizeOfImage = NtHeaders->OptionalHeader.SizeOfImage;
	ImportRva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

	while (ImportRva != 0 &&
		   KexIsInRange((ULONG_PTR) Base + ImportRva, sizeof(IMAGE_IMPORT_DESCRIPTOR), (ULONG_PTR) Base, SizeOfImage)) {

		PIMAGE_IMPORT_DESCRIPTOR Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (Base + ImportRva);
		PIMAGE_THUNK_DATA Addresses;

		if (Descriptor->Name == 0) {
			break;
		}

		ImportRva += sizeof(IMAGE_IMPORT_DESCRIPTOR);

		if (Descriptor->Name >= SizeOfImage || !KexEqualNoCaseA((PCSTR) Base + Descriptor->Name, DllName)) {
			continue;
		}

		for (Addresses = (PIMAGE_THUNK_DATA) (Base + Descriptor->FirstThunk);
			 KexIsInRange((ULONG_PTR) Addresses, sizeof(*Addresses), (ULONG_PTR) Base, SizeOfImage) &&
			 Addresses->u1.Function != 0;
			 ++Addresses) {

			if ((PVOID) Addresses->u1.Function == OldAddress) {
				ULONG OldProtect;

				if (!NT_SUCCESS(KexProtectMemory(&Addresses->u1.Function, sizeof(Addresses->u1.Function), PAGE_READWRITE, &OldProtect))) {
					return FALSE;
				}

				InterlockedExchangePointer((PVOID volatile *) &Addresses->u1.Function, NewAddress);
				KexProtectMemory(&Addresses->u1.Function, sizeof(Addresses->u1.Function), OldProtect, &OldProtect);
				return TRUE;
			}
		}
	}

	return FALSE;
}

STATIC VOID KexpRedirectLoaderImports(
	IN	PVOID				DllBase,
	IN	PCUNICODE_STRING	DllName)
{
	ULONG Redirected;

	Redirected = 0;
	Redirected += KexRedirectImport((PBYTE) DllBase, "ntdll.dll", "LdrLoadDll", (PVOID) KexLdrLoadDll, NULL);
	Redirected += KexRedirectImport((PBYTE) DllBase, "ntdll.dll", "LdrGetProcedureAddress", (PVOID) KexLdrGetProcedureAddress, NULL);
	Redirected += KexRedirectImport((PBYTE) DllBase, "ntdll.dll", "LdrGetProcedureAddressForCaller", (PVOID) KexLdrGetProcedureAddressForCaller, NULL);

	KexLogVerbose("%wZ: %lu loader imports redirected\n", DllName, Redirected);
}

STATIC BOOLEAN KexpIsKernelDll(
	IN	PCUNICODE_STRING	BaseDllName)
{
	UNICODE_STRING Kernel32 = RTL_CONSTANT_STRING(L"kernel32.dll");
	UNICODE_STRING KernelBase = RTL_CONSTANT_STRING(L"kernelbase.dll");

	return (RtlEqualUnicodeString(BaseDllName, &Kernel32, TRUE) ||
			RtlEqualUnicodeString(BaseDllName, &KernelBase, TRUE));
}

STATIC VOID NTAPI KexpDllNotification(
	IN	ULONG						NotificationReason,
	IN	PCLDR_DLL_NOTIFICATION_DATA	NotificationData,
	IN	PVOID						Context OPTIONAL)
{
	UNREFERENCED_PARAMETER(Context);

	if (NotificationReason != LDR_DLL_NOTIFICATION_REASON_LOADED) {
		return;
	}

	// Whatever the DLLs loaded before this one did in their initialization.
	KexPropagationCheckHooks();

	if (KexpIsKernelDll(NotificationData->BaseDllName)) {
		if (KexData.LimitedMode == 0 || KexData.LimitedMode == KEX8_LIMITED_TLS) {
			KexpRedirectLoaderImports(NotificationData->DllBase, NotificationData->BaseDllName);
		}

		KexPropagationOnKernelDllLoaded(NotificationData->BaseDllName);
	} else {
		KexMsiOnDllLoaded(NotificationData->DllBase, NotificationData->BaseDllName);
		KexElevationOnDllLoaded(NotificationData->DllBase, NotificationData->BaseDllName);
	}
}

NTSTATUS KexInstallDynamicImportSupport(
	VOID)
{
	NTSTATUS Status;
	PLDR_DATA_TABLE_ENTRY Ntdll;
	PLDR_DATA_TABLE_ENTRY Module;
	PLDR_REGISTER_DLL_NOTIFICATION pLdrRegisterDllNotification;
	ANSI_STRING FunctionName = RTL_CONSTANT_STRING("LdrRegisterDllNotification");
	PVOID Cookie;

	//
	// kernel32/kernelbase which are already loaded (normally none, they are
	// loaded after KxDll).
	//

	Module = KexFindLoadedModule(L"kernel32.dll");
	if (Module) KexpRedirectLoaderImports(Module->DllBase, &Module->BaseDllName);

	Module = KexFindLoadedModule(L"kernelbase.dll");
	if (Module) KexpRedirectLoaderImports(Module->DllBase, &Module->BaseDllName);

	//
	// kernel32/kernelbase which will be loaded.
	//

	Ntdll = KexFindLoadedModule(L"ntdll.dll");

	if (!Ntdll) {
		return STATUS_DLL_NOT_FOUND;
	}

	Status = LdrGetProcedureAddress(Ntdll->DllBase, &FunctionName, 0, (PVOID *) &pLdrRegisterDllNotification);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	return pLdrRegisterDllNotification(0, KexpDllNotification, NULL, &Cookie);
}
