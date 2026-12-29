///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     rewrite.c
//
// Abstract:
//
//     Rewriting of imported DLL names in mapped images, e.g.
//     "KERNEL32.dll" -> "kxbase.dll", so that the loader resolves the imports
//     from our extended DLL. Extended DLLs export everything that the original
//     Windows 8.1 DLL exports (as forwarders) plus the missing functions.
//
//     The names are rewritten in place, so a replacement name can never be
//     longer than the original one.
//
//     Everything read is checked to lie in the image, in a part which can be
//     read (KexpReadableBytes), so malformed images are skipped instead of
//     crashing the process (no SEH is needed).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"
#include <Kex8ApiSet.h>

typedef struct _KEX8_DLL_REDIRECT {
	PCSTR	From;		// lower case, without ".dll"
	PCSTR	To;			// lower case, without ".dll"; never longer than From
	BOOLEAN	StaticOnly;	// not used by the "fallback on failure" paths of dynimp.c
	PCSTR	OnlyIfImports;	// a delay-load import only in a module which imports this function
	BOOLEAN	AlwaysForLoad;	// LoadLibrary gets the extended DLL even if the original exists
} KEX8_DLL_REDIRECT;

//
// The DLL redirection table. Entries are added there as extended DLLs are added
// to Kex8.
//

STATIC CONST KEX8_DLL_REDIRECT DllRedirects[] = {
#include <Kex8Redirects.inc>
};

//
// Additional entries which are only used by the "fallback on failure" paths
// of the dynamic import support (dynimp.c): when GetProcAddress cannot find a
// function in one of these DLLs, or when LoadLibrary cannot find one of these
// DLLs, the extended DLL is tried. They must not be used for rewriting static
// imports: kxbase keeps the ordinals of kernel32, not those of kernelbase.
//

STATIC CONST KEX8_DLL_REDIRECT FallbackRedirects[] = {
	{ "kernelbase",		"kxbase" },
	{ "combase",		"kxcom" },
	{ "netapi32",		"kxnet" },
	// kernel.appcore.dll, by the name in its export directory. The C runtime looks
	// for the AppPolicy functions of Windows 10 there, through the API set
	// api-ms-win-appmodel-runtime-l1-1-2, which goes to that DLL (see
	// KexpResolveMissingApiSet). KxBase has those functions, not the others of
	// kernel.appcore, so this is no redirection of the whole DLL.
	{ "appcore",		"kxbase" },
};

//
// API sets of this family which do not exist on Windows 8.1 (i.e. LoadLibrary
// fails for them) are served by kxbase, the extended kernel32/kernelbase.
//

#define API_SET_CORE_PREFIX			"api-ms-win-core-"
#define API_SET_CORE_EXTENDED_DLL	"kxbase"
#define API_SET_VERSION_PREFIX		"api-ms-win-core-version-"
#define API_SET_VERSION_EXTENDED_DLL	"kxver"

#define IMPORT_NAME_MAX_CCH 256
#define API_SET_HOST_CCH	32

//
// The extended DLLs which images mapped so far import, one bit per entry of
// DllRedirects. Bits are never cleared. See KexpLoadNeededExtendedDlls.
//

STATIC LONG volatile NeededExtendedDlls = 0;

C_ASSERT(ARRAYSIZE(DllRedirects) <= 32);

//
// Every extended DLL which dynimp.c loads is named by an entry of the tables
// above or by one of the API set families, so this many slots are always enough.
//
C_ASSERT(ARRAYSIZE(DllRedirects) + ARRAYSIZE(FallbackRedirects) + 2 + 3 <= KEX_EXTENDED_DLL_CACHE_SIZE);

//
// What of a mapped image may be read. The kernel maps a section without any of
// IMAGE_SCN_MEM_READ, _WRITE and _EXECUTE as PAGE_NOACCESS. Compilers make such
// sections for their own purposes (.retplne, .voltbl), packers for theirs, and
// the loader never reads them. Kex8 must not either: it reads the imports before
// the loader has looked at them, and without an exception handler (KxDll is
// built without the C runtime, which SEH on x86 would need).
//
// The kernel maps an image only if its sections follow each other in order of
// address, each one reaching to the next, so the section table tells what can
// be read without asking the memory manager.
//
STATIC BOOLEAN KexpIsReadable(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG					Rva,
	IN	ULONG					Size)
{
	return Size <= KexImageReadableBytes(View, Rva);
}

//
// The name of an import by name at the RVA in the thunk, if all of it lies in
// the image, else NULL. Length is that of the name looked for: the bytes which
// a comparison with it can read.
//
STATIC PSTR KexpGetImportByName(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	PIMAGE_THUNK_DATA	Thunk,
	IN	ULONG				Length)
{
	ULONG Rva;

	// On x64 the field has 64 bits, of which an RVA uses 32.
	if (IMAGE_SNAP_BY_ORDINAL(Thunk->u1.Ordinal) || Thunk->u1.AddressOfData > 0xFFFFFFFF) {
		return NULL;
	}

	Rva = (ULONG) Thunk->u1.AddressOfData;

	if (!KexpIsReadable(View, Rva, FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name) + Length + 1)) {
		return NULL;
	}

	return (PSTR) ((PIMAGE_IMPORT_BY_NAME) (View->Base + Rva))->Name;
}

STATIC BOOLEAN KexpBaseNameMatchesTo(
	IN	PCUNICODE_STRING	BaseName,
	IN	PCSTR				To)
{
	ULONG Cch;
	ULONG ToLength;
	ULONG CharIndex;

	Cch = BaseName->Length / sizeof(WCHAR);
	ToLength = KexStringLengthA(To);

	if (Cch != ToLength && Cch != ToLength + 4) {
		return FALSE;
	}

	for (CharIndex = 0; CharIndex < Cch; ++CharIndex) {
		WCHAR Expected;
		WCHAR Actual;

		Expected = (CharIndex < ToLength) ? To[CharIndex] : ".dll"[CharIndex - ToLength];
		Actual = BaseName->Buffer[CharIndex];

		if (Actual >= 'A' && Actual <= 'Z') {
			Actual = Actual - 'A' + 'a';
		}

		if (Actual != Expected) {
			return FALSE;
		}
	}

	return TRUE;
}

//
// Returns TRUE if BaseName (e.g. "KxBase.dll") is the name of one of our
// extended DLLs. Those must never have their own imports rewritten, otherwise
// they would end up importing from themselves.
//
BOOLEAN KexIsExtendedDllName(
	IN	PCUNICODE_STRING	BaseName)
{
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if (KexpBaseNameMatchesTo(BaseName, DllRedirects[Index].To)) {
			return TRUE;
		}
	}

	//
	// Fallback-only targets (e.g. kernelbase -> kxbase) are also extended DLLs
	// and must be protected too, even though they are never used for static
	// import rewriting. The API-set extended DLL is covered as well.
	//

	for (Index = 0; Index < ARRAYSIZE(FallbackRedirects); ++Index) {
		if (KexpBaseNameMatchesTo(BaseName, FallbackRedirects[Index].To)) {
			return TRUE;
		}
	}

	if (KexpBaseNameMatchesTo(BaseName, API_SET_CORE_EXTENDED_DLL)) {
		return TRUE;
	}

	// Vulkan imports keep their original DLL name. KxVulkan is a separate
	// extended DLL that callers can load explicitly.
	return KexpBaseNameMatchesTo(BaseName, "kxvulkan");
}

//
// The extended DLL which serves an API set Windows 8.1 does not have. The
// functions of the version API sets are in version.dll, not in kernel32.
//
STATIC PCSTR KexpExtendedDllForApiSet(
	IN	PCSTR	Name,
	IN	ULONG	Length)
{
	ULONG PrefixLength;

	PrefixLength = KexStringLengthA(API_SET_VERSION_PREFIX);

	if (Length > PrefixLength && KexEqualNoCaseA_N(Name, API_SET_VERSION_PREFIX, PrefixLength)) {
		return API_SET_VERSION_EXTENDED_DLL;
	}

	return API_SET_CORE_EXTENDED_DLL;
}

STATIC BOOLEAN KexpIsApiSetName(
	IN	PCSTR	Name,
	IN	ULONG	Length)
{
	return (Length > 4 && (KexEqualNoCaseA_N(Name, "api-", 4) || KexEqualNoCaseA_N(Name, "ext-", 4)));
}

//
// The extended DLL which serves the contract of an API set, given the DLL of
// Windows 8.1 which hosts the contract, or NULL if Windows serves it itself.
// kxbase serves kernel32 and with it the core API sets, most of which kernelbase
// hosts. The other API sets of kernelbase (security, for one) are not in kernel32.
//
STATIC PCSTR KexpExtendedDllForHost(
	IN	PCSTR	Name,
	IN	ULONG	Length,
	IN	PCSTR	Host)
{
	ULONG Index;

	//
	// KxBase forwards every function of kernel32 and kernelbase, so it serves
	// every API set they host (api-ms-win-security-base-* of kernelbase too) and
	// has what Windows 10 added to them.
	//

	if (KexEqualA(Host, "kernel32") || KexEqualA(Host, "kernelbase")) {
		return KexpExtendedDllForApiSet(Name, Length);
	}

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if (!DllRedirects[Index].StaticOnly && DllRedirects[Index].OnlyIfImports == NULL &&
			KexEqualA(DllRedirects[Index].From, Host)) {

			return DllRedirects[Index].To;
		}
	}

	return NULL;
}

//
// Where an import from an API set which this Windows does not have goes: the host
// of a lower version of the same contract (api-ms-win-core-com-l1-1-2 to combase,
// where l1-1-1 is), or the extended DLL which stands in for that host. Returns the
// extended DLL, or NULL with the DLL of Windows in Host, or NULL with Host empty.
// A core API set with no contract here at all is left to kxbase, as always.
//
STATIC PCSTR KexpResolveMissingApiSet(
	IN	PCSTR	Name,
	IN	ULONG	Length,
	OUT	PCHAR	Host,
	IN	ULONG	HostCch)
{
	ULONG CorePrefix = KexStringLengthA(API_SET_CORE_PREFIX);

	Host[0] = '\0';

	if (KexFeature(KEX8_FEATURE_APISET_CONTRACTS) &&
		Kex8FindContractHost(NtCurrentPeb()->ApiSetMap, Name, Length, Host, HostCch)) {
		PCSTR Extended = KexpExtendedDllForHost(Name, Length, Host);

		if (Extended != NULL) {
			Host[0] = '\0';
		}

		return Extended;
	}

	Host[0] = '\0';

	if (Length > CorePrefix && KexEqualNoCaseA_N(Name, API_SET_CORE_PREFIX, CorePrefix)) {
		return KexpExtendedDllForApiSet(Name, Length);
	}

	// No version in this Windows at all, but a DLL which has the functions.
	if (KexFeature(KEX8_FEATURE_APISET_CONTRACTS) && !Kex8FindHostWithoutContract(Name, Length, Host, HostCch)) {
		Host[0] = '\0';
	}

	return NULL;
}

//
// Whether the import name table at NameTableRva has an import by ordinal.
//
STATIC BOOLEAN KexpImportsByOrdinal(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG					NameTableRva)
{
	while (KexpIsReadable(View, NameTableRva, sizeof(IMAGE_THUNK_DATA))) {
		PIMAGE_THUNK_DATA Thunk = (PIMAGE_THUNK_DATA) (View->Base + NameTableRva);

		if (Thunk->u1.AddressOfData == 0) {
			break;
		}

		if (IMAGE_SNAP_BY_ORDINAL(Thunk->u1.Ordinal)) {
			return TRUE;
		}

		NameTableRva += sizeof(IMAGE_THUNK_DATA);
	}

	return FALSE;
}

//
// Decide the replacement *base* name (without ".dll") for an imported DLL
// name, or NULL if the import should be left alone. CompareLength is the
// length of Name with any trailing ".dll" already stripped.
//
//   1. A DLL in the static redirect table (kernel32 -> kxbase).
//   2. An API set which the running Windows 8.1 does not have in its schema.
//      It would otherwise fail to resolve (STATUS_APISET_NOT_PRESENT at
//      import-binding time). See KexpResolveMissingApiSet; the result may be
//      a DLL of Windows, which is then written to Host.
//
STATIC PCSTR KexpGetImportNameRewrite(
	IN	PCSTR	Name,
	IN	ULONG	CompareLength,
	OUT	PCSTR	*OnlyIfImports,
	OUT	PCHAR	Host,
	IN	ULONG	HostCch)
{
	ULONG Index;

	*OnlyIfImports = NULL;
	Host[0] = '\0';

	{
		PCSTR Vkd3d = KexLookupVkd3dDll(Name, CompareLength);
		if (Vkd3d != NULL) {
			return Vkd3d;
		}
	}

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if (KexStringLengthA(DllRedirects[Index].From) == CompareLength &&
			KexEqualNoCaseA_N(Name, DllRedirects[Index].From, CompareLength)) {

			*OnlyIfImports = DllRedirects[Index].OnlyIfImports;
			return DllRedirects[Index].To;
		}
	}

	if (KexpIsApiSetName(Name, CompareLength) && !KexApiSetExists(Name, CompareLength)) {
		PCSTR Extended = KexpResolveMissingApiSet(Name, CompareLength, Host, HostCch);

		if (Extended != NULL) {
			return Extended;
		}

		if (Host[0] != '\0') {
			return Host;
		}
	}

	return NULL;
}

STATIC VOID KexpNoteExtendedDllNeeded(
	IN	PCSTR	ExtendedName)
{
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if (KexEqualA(DllRedirects[Index].To, ExtendedName)) {
			InterlockedOr(&NeededExtendedDlls, 1L << Index);
			return;
		}
	}

	if (KexData.EnableVkd3d) {
		KexNoteVkd3dDllNeeded(ExtendedName);
	}
}

//
// Enumerate the extended DLLs which images mapped so far import. Start with
// *Index = 0; returns the extended DLL base name, or NULL at the end.
//
PCSTR KexNextNeededExtendedDll(
	IN OUT	PULONG	Index)
{
	ULONG Vkd3dIndex;
	PCSTR Vkd3d;

	while (*Index < ARRAYSIZE(DllRedirects)) {
		ULONG Current;

		Current = (*Index)++;

		if (NeededExtendedDlls & (1L << Current)) {
			return DllRedirects[Current].To;
		}
	}

	Vkd3dIndex = *Index - ARRAYSIZE(DllRedirects);
	Vkd3d = KexNextNeededVkd3dDll(&Vkd3dIndex);
	*Index = ARRAYSIZE(DllRedirects) + Vkd3dIndex;
	return Vkd3d;
}

//
// Does the import name table at NameTableRva name this function?
//
STATIC BOOLEAN KexpImportsFunction(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG	NameTableRva,
	IN	PCSTR	Function)
{
	while (KexpIsReadable(View, NameTableRva, sizeof(IMAGE_THUNK_DATA))) {
		PIMAGE_THUNK_DATA Thunk = (PIMAGE_THUNK_DATA) (View->Base + NameTableRva);

		if (Thunk->u1.AddressOfData == 0) {
			break;
		}

		{
			PCSTR Name = KexpGetImportByName(View, Thunk, KexStringLengthA(Function));

			if (Name != NULL && KexEqualA(Name, Function)) {
				return TRUE;
			}
		}

		NameTableRva += sizeof(IMAGE_THUNK_DATA);
	}

	return FALSE;
}

//
// Rewrite one imported DLL name in place, if there is a redirect entry for it.
// MaximumCch is the number of bytes from Name on which can be read.
//
STATIC BOOLEAN KexpRewriteDllName(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG				NameTableRva,
	IN	PSTR				Name,
	IN	ULONG				MaximumCch,
	IN	PCUNICODE_STRING	ImageName OPTIONAL,
	IN	BOOLEAN				SecurityImportsOnly,
	IN	BOOLEAN				Delayed)
{
	NTSTATUS Status;
	ULONG Length;
	ULONG CompareLength;

	//
	// Bounded strlen.
	//

	for (Length = 0; Length < MaximumCch && Length < IMPORT_NAME_MAX_CCH; ++Length) {
		if (Name[Length] == '\0') {
			break;
		}
	}

	if (Length == 0 || Length >= MaximumCch || Length >= IMPORT_NAME_MAX_CCH) {
		return FALSE;
	}

	CompareLength = Length;

	if (CompareLength > 4 && KexEqualNoCaseA_N(&Name[CompareLength - 4], ".dll", 4)) {
		CompareLength -= 4;
	}

	{
		PCSTR NewBaseName;
		PCSTR OnlyIfImports;
		CHAR Host[API_SET_HOST_CCH];

		NewBaseName = KexpGetImportNameRewrite(Name, CompareLength, &OnlyIfImports, Host, sizeof(Host));

		if (NewBaseName == NULL) {
			return FALSE;
		}

		//
		// An API set sent to the DLL of Windows which has its functions: the
		// ordinals are those of another DLL, so only imports by name may go there.
		//

		if (NewBaseName == Host && KexpImportsByOrdinal(View, NameTableRva)) {
			KexLog("%wZ: %hs is left as it is, since something is imported from it by ordinal\n", ImageName, Name);
			return FALSE;
		}

		//
		// A static import is resolved when the module is loaded, which for a
		// sandboxed process of a browser is still before it is locked down; a
		// delay-loaded one only later, when it could not open the extended DLL.
		//

		if (OnlyIfImports != NULL && Delayed && !KexpImportsFunction(View, NameTableRva, OnlyIfImports)) {
			return FALSE;
		}

		if (SecurityImportsOnly && !KexEqualA(NewBaseName, "kxsspi")) {
			return FALSE;
		}

		{
			CHAR NewName[IMPORT_NAME_MAX_CCH];
			ULONG ToLength;
			ULONG NewLength;
			ULONG OldProtect;

			ToLength = KexStringLengthA(NewBaseName);

			if (ToLength > Length) {
				KexLog("Cannot rewrite %hs -> %hs: new name is longer than old one\n", Name, NewBaseName);
				return FALSE;
			}

			memcpy(NewName, NewBaseName, ToLength);
			NewLength = ToLength;

			if (NewLength + 4 <= Length) {
				memcpy(&NewName[NewLength], ".dll", 4);
				NewLength += 4;
			}

			NewName[NewLength] = '\0';

			Status = KexProtectMemory(Name, NewLength + 1, PAGE_READWRITE, &OldProtect);

			if (!NT_SUCCESS(Status)) {
				KexLog("Could not make the import name %hs writable (0x%08lx)\n", Name, Status);
				return FALSE;
			}

			KexLogVerbose("%wZ: %hs -> %hs\n", ImageName, Name, NewName);

			memcpy(Name, NewName, NewLength + 1);
			KexProtectMemory(Name, NewLength + 1, OldProtect, &OldProtect);
			KexpNoteExtendedDllNeeded(NewBaseName);
			return TRUE;
		}
	}
}

//
// Rewrite the static and delay-load import directories of a mapped image.
// The image must be mapped as an image (SEC_IMAGE), and its imports must not
// have been resolved yet.
//
NTSTATUS KexRewriteImageImports(
	IN	PVOID				ImageBase,
	IN	PCUNICODE_STRING	ImageName OPTIONAL,
	IN	BOOLEAN				SecurityImportsOnly)
{
	NTSTATUS Status;
	PIMAGE_NT_HEADERS NtHeaders;
	PIMAGE_DATA_DIRECTORY DataDirectory;
	KEX_IMAGE_VIEW ImageView;
	CONST KEX_IMAGE_VIEW *View = &ImageView;
	ULONG NumberOfDirectories;
	ULONG RewriteCount;

	RewriteCount = 0;
	NtHeaders = RtlImageNtHeader(ImageBase);

	if (NtHeaders == NULL) {
		return STATUS_INVALID_IMAGE_FORMAT;
	}

#ifdef _M_X64
	if (NtHeaders->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
		NtHeaders->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
#else
	if (NtHeaders->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
		NtHeaders->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
#endif
		//
		// Image for another architecture (e.g. a resource-only or IL-only DLL).
		// It has no native imports to rewrite.
		//

		return STATUS_IMAGE_MACHINE_TYPE_MISMATCH;
	}

	KexInitializeImageView(&ImageView, ImageBase, NtHeaders);
	NumberOfDirectories = NtHeaders->OptionalHeader.NumberOfRvaAndSizes;
	DataDirectory = NtHeaders->OptionalHeader.DataDirectory;

	//
	// Static imports.
	//

	if (NumberOfDirectories > IMAGE_DIRECTORY_ENTRY_IMPORT) {
		ULONG Rva;

		Rva = DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

		while (KexpIsReadable(View, Rva, sizeof(IMAGE_IMPORT_DESCRIPTOR))) {
			PIMAGE_IMPORT_DESCRIPTOR Descriptor;

			Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) ((PBYTE) ImageBase + Rva);

			if (Descriptor->Name == 0) {
				break;
			}

			if (KexpIsReadable(View, Descriptor->Name, 1)) {
				if (KexpRewriteDllName(
						View,
						Descriptor->OriginalFirstThunk ? Descriptor->OriginalFirstThunk : Descriptor->FirstThunk,
						(PSTR) ImageBase + Descriptor->Name,
						KexImageReadableBytes(View, Descriptor->Name),
						ImageName,
						SecurityImportsOnly,
						FALSE)) {

					++RewriteCount;
				}
			}

			Rva += sizeof(IMAGE_IMPORT_DESCRIPTOR);
		}
	}

	//
	// Delay-load imports (only the RVA-based format, which is what every
	// linker since Visual C++ 7.0 produces).
	//

	if (NumberOfDirectories > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT) {
		ULONG Rva;

		Rva = DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress;

		while (KexpIsReadable(View, Rva, sizeof(IMAGE_DELAYLOAD_DESCRIPTOR))) {
			PIMAGE_DELAYLOAD_DESCRIPTOR Descriptor;

			Descriptor = (PIMAGE_DELAYLOAD_DESCRIPTOR) ((PBYTE) ImageBase + Rva);

			if (Descriptor->DllNameRVA == 0) {
				break;
			}

			if (Descriptor->Attributes.RvaBased &&
				KexpIsReadable(View, Descriptor->DllNameRVA, 1)) {

				if (KexpRewriteDllName(
						View,
						Descriptor->ImportNameTableRVA,
						(PSTR) ImageBase + Descriptor->DllNameRVA,
						KexImageReadableBytes(View, Descriptor->DllNameRVA),
						ImageName,
						SecurityImportsOnly,
						TRUE)) {

					++RewriteCount;
				}
			}

			Rva += sizeof(IMAGE_DELAYLOAD_DESCRIPTOR);
		}
	}

	//
	// If anything was rewritten, the bound import directory (pre-calculated
	// addresses of the original DLLs) is no longer valid and would make the
	// loader fail, so remove it.
	//

	if (RewriteCount != 0 && NumberOfDirectories > IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT) {
		PIMAGE_DATA_DIRECTORY BoundImportDirectory;
		ULONG OldProtect;

		BoundImportDirectory = &DataDirectory[IMAGE_DIRECTORY_ENTRY_BOUND_IMPORT];

		if (BoundImportDirectory->VirtualAddress != 0) {
			Status = KexProtectMemory(BoundImportDirectory, sizeof(*BoundImportDirectory), PAGE_READWRITE, &OldProtect);

			if (NT_SUCCESS(Status)) {
				BoundImportDirectory->VirtualAddress = 0;
				BoundImportDirectory->Size = 0;
				KexProtectMemory(BoundImportDirectory, sizeof(*BoundImportDirectory), OldProtect, &OldProtect);
			} else {
				KexLog("%wZ: could not remove the bound import directory (0x%08lx)\n", ImageName, Status);
			}
		}
	}

	return STATUS_SUCCESS;
}

//
// WinHTTP does its TLS in webio.dll and WinINet in wininet.dll, and through them
// have to reach KxSspi for their connections to get TLS 1.3.
//
BOOLEAN KexIsSecurityRewrittenWindowsDll(
	IN	PCUNICODE_STRING	BaseName)
{
	STATIC CONST UNICODE_STRING WebIo = RTL_CONSTANT_STRING(L"webio.dll");

	STATIC CONST UNICODE_STRING WinInet = RTL_CONSTANT_STRING(L"wininet.dll");

	return RtlEqualUnicodeString(BaseName, &WebIo, TRUE) ||
		   RtlEqualUnicodeString(BaseName, &WinInet, TRUE);
}

//
// Look up the extended DLL to fall back to for a DLL name (e.g. "KERNEL32.dll",
// "kernelbase", "api-ms-win-core-foo-l1-1-0.dll"), for the "fallback on
// failure" paths of the dynamic import support. Name does not have to be null
// terminated. Returns the extended DLL base name without extension (e.g.
// "kxbase"), or NULL.
//
PCSTR KexLookupFallbackDll(
	IN	PCSTR	Name,
	IN	ULONG	Length)
{
	ULONG Index;
	ULONG PrefixLength;

	if (KexLookupVkd3dDll(Name, Length) != NULL) {
		return NULL;
	}

	if (Length > 4 && KexEqualNoCaseA_N(&Name[Length - 4], ".dll", 4)) {
		Length -= 4;
	}

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if ((!DllRedirects[Index].StaticOnly || KexData.EnableD3D12) &&
			KexStringLengthA(DllRedirects[Index].From) == Length &&
			KexEqualNoCaseA_N(Name, DllRedirects[Index].From, Length)) {

			return DllRedirects[Index].To;
		}
	}

	for (Index = 0; Index < ARRAYSIZE(FallbackRedirects); ++Index) {
		if (KexStringLengthA(FallbackRedirects[Index].From) == Length &&
			KexEqualNoCaseA_N(Name, FallbackRedirects[Index].From, Length)) {

			return FallbackRedirects[Index].To;
		}
	}

	UNREFERENCED_PARAMETER(PrefixLength);

	if (KexpIsApiSetName(Name, Length)) {
		CHAR Host[API_SET_HOST_CCH];

		return KexpResolveMissingApiSet(Name, Length, Host, sizeof(Host));
	}

	return NULL;
}

//
// The DLL of Windows which LoadLibrary gets for an API set which this Windows
// does not have, if no extended DLL serves its contract (see above).
//
BOOLEAN KexLookupApiSetHost(
	IN	PCSTR	Name,
	IN	ULONG	Length,
	OUT	PCHAR	Host,
	IN	ULONG	HostCch)
{
	if (Length > 4 && KexEqualNoCaseA_N(&Name[Length - 4], ".dll", 4)) {
		Length -= 4;
	}

	if (!KexpIsApiSetName(Name, Length)) {
		return FALSE;
	}

	return (KexpResolveMissingApiSet(Name, Length, Host, HostCch) == NULL && Host[0] != '\0');
}

//
// D3D12 On 7 refuses to load on Windows 8 and later. Its DllMain asks
// VerifyVersionInfoW whether the system is at least 6.2, so that one import of the
// file is sent to kxbase, under another name of the same length. Its other imports
// stay as they are: it has to reach the real dxgi.dll, not the wrapper of KxDx.
//

#define D3D12_RUNTIME_BASE_NAME		"d12o7"
#define D3D12_VERSION_CHECK_IMPORT	"VerifyVersionInfoW"
#define D3D12_VERSION_CHECK_NEW		"KxD12VerifyVersion"

C_ASSERT(sizeof(D3D12_VERSION_CHECK_IMPORT) == sizeof(D3D12_VERSION_CHECK_NEW));

BOOLEAN KexIsD3D12RuntimeName(
	IN	PCUNICODE_STRING	BaseName)
{
	return KexpBaseNameMatchesTo(BaseName, D3D12_RUNTIME_BASE_NAME);
}

STATIC BOOLEAN KexpRenameImportedFunction(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG	NameTableRva,
	IN	PCSTR	OldName,
	IN	PCSTR	NewName,
	IN	ULONG	NameBytes)
{
	while (KexpIsReadable(View, NameTableRva, sizeof(IMAGE_THUNK_DATA))) {
		PIMAGE_THUNK_DATA Thunk = (PIMAGE_THUNK_DATA) (View->Base + NameTableRva);

		if (Thunk->u1.AddressOfData == 0) {
			break;
		}

		{
			PSTR Name = KexpGetImportByName(View, Thunk, NameBytes);

			if (Name != NULL && KexEqualA(Name, OldName)) {
				ULONG OldProtect;

				if (!NT_SUCCESS(KexProtectMemory(Name, NameBytes, PAGE_READWRITE, &OldProtect))) {
					return FALSE;
				}

				memcpy(Name, NewName, NameBytes);
				KexProtectMemory(Name, NameBytes, OldProtect, &OldProtect);
				return TRUE;
			}
		}

		NameTableRva += sizeof(IMAGE_THUNK_DATA);
	}

	return FALSE;
}

NTSTATUS KexRewriteD3D12RuntimeImports(
	IN	PVOID				ImageBase,
	IN	PCUNICODE_STRING	ImageName OPTIONAL)
{
	PIMAGE_NT_HEADERS NtHeaders;
	KEX_IMAGE_VIEW ImageView;
	CONST KEX_IMAGE_VIEW *View = &ImageView;
	ULONG Rva;

	NtHeaders = RtlImageNtHeader(ImageBase);

	if (NtHeaders == NULL ||
		NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {

		return STATUS_INVALID_IMAGE_FORMAT;
	}

	KexInitializeImageView(&ImageView, ImageBase, NtHeaders);
	Rva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

	while (KexpIsReadable(View, Rva, sizeof(IMAGE_IMPORT_DESCRIPTOR))) {
		PIMAGE_IMPORT_DESCRIPTOR Descriptor;

		Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) ((PBYTE) ImageBase + Rva);

		if (Descriptor->Name == 0) {
			break;
		}

		if (KexpIsReadable(View, Descriptor->Name, sizeof("KERNEL32.dll")) &&
			KexEqualNoCaseA_N((PCSTR) ImageBase + Descriptor->Name, "KERNEL32.dll", sizeof("KERNEL32.dll"))) {

			ULONG NameTable = Descriptor->OriginalFirstThunk ? Descriptor->OriginalFirstThunk : Descriptor->FirstThunk;

			if (!KexpRenameImportedFunction(
					View, NameTable,
					D3D12_VERSION_CHECK_IMPORT, D3D12_VERSION_CHECK_NEW, sizeof(D3D12_VERSION_CHECK_NEW))) {

				// Another version of the file, which has no such check.
				return STATUS_NOT_FOUND;
			}

			KexLogVerbose("%wZ: its version check goes to kxbase\n", ImageName);

			return KexpRewriteDllName(
					View, NameTable, (PSTR) ImageBase + Descriptor->Name,
					KexImageReadableBytes(View, Descriptor->Name), ImageName, FALSE, FALSE) ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
		}

		Rva += sizeof(IMAGE_IMPORT_DESCRIPTOR);
	}

	return STATUS_NOT_FOUND;
}

//
// The extended DLL which LoadLibrary has to return for Name in any case, even
// if a DLL of that name can be found, or NULL.
//
PCSTR KexLookupAlwaysRedirectedDll(
	IN	PCSTR	Name,
	IN	ULONG	Length)
{
	ULONG Index;

	if (Length > 4 && KexEqualNoCaseA_N(&Name[Length - 4], ".dll", 4)) {
		Length -= 4;
	}

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		// With D3D12On7 a d3d12.dll found anywhere on the path must not be used either.
		if ((DllRedirects[Index].AlwaysForLoad || (DllRedirects[Index].StaticOnly && KexData.EnableD3D12)) &&
			KexStringLengthA(DllRedirects[Index].From) == Length &&
			KexEqualNoCaseA_N(Name, DllRedirects[Index].From, Length)) {

			return DllRedirects[Index].To;
		}
	}

	return NULL;
}

//
// If Name (e.g. "kxtheme.dll", not necessarily null terminated) is the name of
// an extended DLL, return its base name without extension, otherwise NULL.
//
PCSTR KexLookupExtendedDllName(
	IN	PCSTR	Name,
	IN	ULONG	Length)
{
	ULONG Index;

	if (Length > 4 && KexEqualNoCaseA_N(&Name[Length - 4], ".dll", 4)) {
		Length -= 4;
	}

	if (Length == sizeof("kxvulkan") - 1 && KexEqualNoCaseA_N(Name, "kxvulkan", Length)) {
		return "kxvulkan";
	}

	for (Index = 0; Index < ARRAYSIZE(DllRedirects); ++Index) {
		if (KexStringLengthA(DllRedirects[Index].To) == Length &&
			KexEqualNoCaseA_N(Name, DllRedirects[Index].To, Length)) {

			return DllRedirects[Index].To;
		}
	}

	return NULL;
}
