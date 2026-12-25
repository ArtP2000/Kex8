///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     check.c
//
// Abstract:
//
//     Tells in advance what a program needs and neither Windows 8.1 nor Kex8
//     provides. Reads the imports of the EXE and of the DLLs in its directory
//     (and two levels below it) from the files, and looks up each one the way
//     KxDll would redirect it. Nothing of the program is run.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <delayimp.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>
#include <intrin.h>
#include <Kex8ApiSet.h>
#include <stdarg.h>

#ifndef STATIC
#  define STATIC static
#endif

#define MAX_CACHED_IMAGES	256
#define MAX_SCANNED_FILES	3000
#define MAX_SCAN_DEPTH		2
#define MAX_FOLDER_DEPTH	12		// /CHECKDIR: programs keep helpers deep in their trees
#define SEEN_TABLE_SIZE		8192
#define KEX_DLL_NAME_CCH	64

#define API_SET_CORE_PREFIX		"api-ms-win-core-"
#define API_SET_VERSION_PREFIX	"api-ms-win-core-version-"

typedef struct _KEX_REDIRECT {
	PCSTR	From;
	PCSTR	To;
	BOOLEAN	StaticOnly;
	PCSTR	OnlyIfImports;
	BOOLEAN	AlwaysForLoad;
} KEX_REDIRECT;

STATIC CONST KEX_REDIRECT Redirects[] = {
#include <Kex8Redirects.inc>
};

typedef struct _PE_IMAGE {
	HANDLE					File;
	HANDLE					Mapping;
	PBYTE					Base;
	ULONG					Size;
	BOOL					Is64Bit;
	WORD					Machine;
	PIMAGE_SECTION_HEADER	Sections;
	WORD					SectionCount;
	ULONG					SizeOfHeaders;
	ULONG					ExportRva;
	ULONG					ImportRva;
	ULONG					DelayRva;
} PE_IMAGE;

typedef struct _TEXT_BUFFER {
	PWSTR	Text;
	SIZE_T	Length;
	SIZE_T	Capacity;
} TEXT_BUFFER;

typedef struct _CACHED_IMAGE {
	WCHAR		Path[MAX_PATH];
	PE_IMAGE	Image;
	BOOL		Valid;
} CACHED_IMAGE;

typedef struct _CHECK_STATE {
	WORD			Machine;
	WCHAR			RootDir[MAX_PATH];
	WCHAR			SystemDir[MAX_PATH];
	WCHAR			ExtendedDir[MAX_PATH];
	TEXT_BUFFER		MissingFunctions;
	TEXT_BUFFER		MissingDlls;
	ULONG			MissingCount;
	ULONG			ScannedFiles;
	ULONG			CachedCount;
	ULONG			Seen[SEEN_TABLE_SIZE];
	CACHED_IMAGE	Cache[MAX_CACHED_IMAGES];
} CHECK_STATE;

// ------------------------------------------------------------------ text

STATIC VOID AppendText(
	IN OUT	TEXT_BUFFER	*Buffer,
	IN		PCWSTR		Text)
{
	SIZE_T Length = wcslen(Text);

	if (Buffer->Length + Length + 1 > Buffer->Capacity) {
		SIZE_T Capacity = max(Buffer->Capacity * 2, Buffer->Length + Length + 4096);
		PWSTR NewText;

		NewText = (PWSTR) (Buffer->Text
			? LocalReAlloc(Buffer->Text, Capacity * sizeof(WCHAR), LMEM_MOVEABLE)
			: LocalAlloc(LMEM_FIXED, Capacity * sizeof(WCHAR)));

		if (NewText == NULL) {
			return;
		}

		Buffer->Text = NewText;
		Buffer->Capacity = Capacity;
	}

	CopyMemory(Buffer->Text + Buffer->Length, Text, (Length + 1) * sizeof(WCHAR));
	Buffer->Length += Length;
}

STATIC VOID __cdecl Append(
	IN OUT	TEXT_BUFFER	*Buffer,
	IN		PCWSTR		Format,
	IN		...)
{
	WCHAR Line[1024];
	va_list Arguments;

	va_start(Arguments, Format);
	_vsnwprintf_s(Line, ARRAYSIZE(Line), _TRUNCATE, Format, Arguments);
	va_end(Arguments);

	AppendText(Buffer, Line);
}

// ------------------------------------------------------------------ PE files

STATIC VOID PeClose(
	IN OUT	PE_IMAGE	*Image)
{
	if (Image->Base != NULL) UnmapViewOfFile(Image->Base);
	if (Image->Mapping != NULL) CloseHandle(Image->Mapping);
	if (Image->File != NULL && Image->File != INVALID_HANDLE_VALUE) CloseHandle(Image->File);
	ZeroMemory(Image, sizeof(*Image));
}

STATIC BOOL PeOpen(
	IN	PCWSTR		Path,
	OUT	PE_IMAGE	*Image)
{
	PIMAGE_DOS_HEADER Dos;
	PIMAGE_NT_HEADERS32 Nt;
	PIMAGE_DATA_DIRECTORY Directories;
	DWORD DirectoryCount;
	DWORD HighSize = 0;

	ZeroMemory(Image, sizeof(*Image));

	Image->File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
							  NULL, OPEN_EXISTING, 0, NULL);

	if (Image->File == INVALID_HANDLE_VALUE) {
		return FALSE;
	}

	Image->Size = GetFileSize(Image->File, &HighSize);

	if (Image->Size == INVALID_FILE_SIZE || HighSize != 0 || Image->Size < sizeof(IMAGE_DOS_HEADER)) {
		goto Fail;
	}

	Image->Mapping = CreateFileMappingW(Image->File, NULL, PAGE_READONLY, 0, 0, NULL);

	if (Image->Mapping == NULL) {
		goto Fail;
	}

	Image->Base = (PBYTE) MapViewOfFile(Image->Mapping, FILE_MAP_READ, 0, 0, 0);

	if (Image->Base == NULL) {
		goto Fail;
	}

	Dos = (PIMAGE_DOS_HEADER) Image->Base;

	if (Dos->e_magic != IMAGE_DOS_SIGNATURE ||
		Dos->e_lfanew < 0 ||
		(ULONG) Dos->e_lfanew > Image->Size - sizeof(IMAGE_NT_HEADERS32) ||
		Image->Size < sizeof(IMAGE_NT_HEADERS32)) {

		goto Fail;
	}

	Nt = (PIMAGE_NT_HEADERS32) (Image->Base + Dos->e_lfanew);

	if (Nt->Signature != IMAGE_NT_SIGNATURE) {
		goto Fail;
	}

	Image->Machine = Nt->FileHeader.Machine;

	if (Nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
		PIMAGE_NT_HEADERS64 Nt64 = (PIMAGE_NT_HEADERS64) Nt;

		if ((ULONG) Dos->e_lfanew > Image->Size - sizeof(IMAGE_NT_HEADERS64)) {
			goto Fail;
		}

		Image->Is64Bit = TRUE;
		Image->SizeOfHeaders = Nt64->OptionalHeader.SizeOfHeaders;
		Directories = Nt64->OptionalHeader.DataDirectory;
		DirectoryCount = Nt64->OptionalHeader.NumberOfRvaAndSizes;
	} else if (Nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
		Image->SizeOfHeaders = Nt->OptionalHeader.SizeOfHeaders;
		Directories = Nt->OptionalHeader.DataDirectory;
		DirectoryCount = Nt->OptionalHeader.NumberOfRvaAndSizes;
	} else {
		goto Fail;
	}

	Image->Sections = IMAGE_FIRST_SECTION(Nt);
	Image->SectionCount = Nt->FileHeader.NumberOfSections;

	if ((PBYTE) (Image->Sections + Image->SectionCount) > Image->Base + Image->Size ||
		(PBYTE) Image->Sections < Image->Base) {

		goto Fail;
	}

	if (DirectoryCount > IMAGE_DIRECTORY_ENTRY_EXPORT) Image->ExportRva = Directories[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
	if (DirectoryCount > IMAGE_DIRECTORY_ENTRY_IMPORT) Image->ImportRva = Directories[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
	if (DirectoryCount > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT) Image->DelayRva = Directories[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress;

	return TRUE;

Fail:
	PeClose(Image);
	return FALSE;
}

STATIC PVOID PeRva(
	IN	PE_IMAGE	*Image,
	IN	ULONG		Rva,
	IN	ULONG		Bytes)
{
	ULONG Offset;
	WORD Index;

	if (Rva < Image->SizeOfHeaders) {
		Offset = Rva;
	} else {
		for (Index = 0; Index < Image->SectionCount; ++Index) {
			PIMAGE_SECTION_HEADER Section = &Image->Sections[Index];

			if (Rva >= Section->VirtualAddress &&
				Rva - Section->VirtualAddress < max(Section->Misc.VirtualSize, Section->SizeOfRawData)) {

				Offset = Section->PointerToRawData + (Rva - Section->VirtualAddress);
				goto Found;
			}
		}

		return NULL;
	}

Found:
	if (Offset >= Image->Size || Bytes > Image->Size - Offset) {
		return NULL;
	}

	return Image->Base + Offset;
}

STATIC PCSTR PeString(
	IN	PE_IMAGE	*Image,
	IN	ULONG		Rva)
{
	PCSTR String = (PCSTR) PeRva(Image, Rva, 1);

	if (String == NULL || memchr(String, 0, (Image->Base + Image->Size) - (PBYTE) String) == NULL) {
		return NULL;
	}

	return String;
}

STATIC BOOL PeExportsName(
	IN	PE_IMAGE	*Image,
	IN	PCSTR		Name)
{
	PIMAGE_EXPORT_DIRECTORY Directory;
	PULONG Names;
	LONG Low;
	LONG High;

	Directory = (PIMAGE_EXPORT_DIRECTORY) PeRva(Image, Image->ExportRva, sizeof(*Directory));

	if (Image->ExportRva == 0 || Directory == NULL || Directory->NumberOfNames == 0 ||
		Directory->NumberOfNames > Image->Size / sizeof(ULONG)) {

		return FALSE;
	}

	Names = (PULONG) PeRva(Image, Directory->AddressOfNames, Directory->NumberOfNames * sizeof(ULONG));

	if (Names == NULL) {
		return FALSE;
	}

	Low = 0;
	High = (LONG) Directory->NumberOfNames - 1;

	while (Low <= High) {
		LONG Middle = Low + (High - Low) / 2;
		PCSTR Candidate = PeString(Image, Names[Middle]);
		int Order;

		if (Candidate == NULL) {
			return FALSE;
		}

		Order = strcmp(Name, Candidate);

		if (Order == 0) {
			return TRUE;
		}

		if (Order < 0) {
			High = Middle - 1;
		} else {
			Low = Middle + 1;
		}
	}

	return FALSE;
}

STATIC BOOL PeExportsOrdinal(
	IN	PE_IMAGE	*Image,
	IN	ULONG		Ordinal)
{
	PIMAGE_EXPORT_DIRECTORY Directory;
	PULONG Functions;
	ULONG Index;

	Directory = (PIMAGE_EXPORT_DIRECTORY) PeRva(Image, Image->ExportRva, sizeof(*Directory));

	if (Image->ExportRva == 0 || Directory == NULL || Ordinal < Directory->Base) {
		return FALSE;
	}

	Index = Ordinal - Directory->Base;

	if (Index >= Directory->NumberOfFunctions) {
		return FALSE;
	}

	Functions = (PULONG) PeRva(Image, Directory->AddressOfFunctions + Index * sizeof(ULONG), sizeof(ULONG));
	return (Functions != NULL && *Functions != 0);
}

// ------------------------------------------------------------------ finding DLLs

STATIC BOOL FileExists(
	IN	PCWSTR	Path)
{
	DWORD Attributes = GetFileAttributesW(Path);

	return (Attributes != INVALID_FILE_ATTRIBUTES && !(Attributes & FILE_ATTRIBUTE_DIRECTORY));
}

STATIC PE_IMAGE *GetCachedImage(
	IN OUT	CHECK_STATE	*State,
	IN		PCWSTR		Path)
{
	ULONG Index;
	CACHED_IMAGE *Entry;

	for (Index = 0; Index < State->CachedCount; ++Index) {
		if (_wcsicmp(State->Cache[Index].Path, Path) == 0) {
			return State->Cache[Index].Valid ? &State->Cache[Index].Image : NULL;
		}
	}

	if (State->CachedCount == MAX_CACHED_IMAGES) {
		return NULL;
	}

	Entry = &State->Cache[State->CachedCount++];
	lstrcpynW(Entry->Path, Path, ARRAYSIZE(Entry->Path));
	Entry->Valid = PeOpen(Path, &Entry->Image);

	return Entry->Valid ? &Entry->Image : NULL;
}

STATIC BOOL HasPrefixNoCase(
	IN	PCSTR	String,
	IN	PCSTR	Prefix)
{
	return (_strnicmp(String, Prefix, strlen(Prefix)) == 0);
}

//
// Windows resolves an API set to a real DLL. Asking the loader gives the name
// of that DLL, the same for both bitnesses. Nothing in it is run.
//
STATIC BOOL GetApiSetHost(
	IN	PCWSTR	Name,
	OUT	PWSTR	Host,
	IN	DWORD	HostCch)
{
	WCHAR Path[MAX_PATH];
	WCHAR System[MAX_PATH];
	HMODULE Module;
	PCWSTR Separator;

	Module = LoadLibraryExW(Name, NULL, DONT_RESOLVE_DLL_REFERENCES);

	if (Module == NULL) {
		return FALSE;
	}

	if (GetModuleFileNameW(Module, Path, ARRAYSIZE(Path)) == 0) {
		FreeLibrary(Module);
		return FALSE;
	}

	FreeLibrary(Module);

	//
	// The loader also finds a real file of that name through %PATH%. Some programs
	// ship such files, and they have nothing to do with the API sets of Windows.
	//

	if (GetSystemDirectoryW(System, ARRAYSIZE(System)) == 0 ||
		_wcsnicmp(Path, System, wcslen(System)) != 0) {

		return FALSE;
	}

	Separator = wcsrchr(Path, L'\\');
	lstrcpynW(Host, Separator ? Separator + 1 : Path, (int) HostCch);
	return TRUE;
}

//
// The switch ApiSetContracts in HKLM\SOFTWARE\Kex8, as KxDll reads it
// (KexpReadFeatures): on unless it is 0.
//
STATIC BOOL ApiSetContractsEnabled(
	VOID)
{
	DWORD Value = 1;
	DWORD Size = sizeof(Value);
	DWORD Type = 0;
	HKEY Key;

	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Kex8", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &Key) == ERROR_SUCCESS) {
		if (RegQueryValueExW(Key, L"ApiSetContracts", NULL, &Type, (PBYTE) &Value, &Size) != ERROR_SUCCESS ||
			Type != REG_DWORD || Size != sizeof(Value)) {

			Value = 1;
		}

		RegCloseKey(Key);
	}

	return Value != 0;
}

STATIC CONST VOID *GetApiSetSchema(
	VOID)
{
#ifdef _M_X64
	return *(CONST VOID **) ((PBYTE) __readgsqword(0x60) + 0x68);
#else
	return *(CONST VOID **) ((PBYTE) (ULONG_PTR) __readfsdword(0x30) + 0x38);
#endif
}

//
// As KexpExtendedDllForHost in KxDll\rewrite.c.
//
STATIC PCSTR ExtendedDllForHost(
	IN	PCSTR	Name,
	IN	PCSTR	Host)
{
	ULONG Index;

	if (_stricmp(Host, "kernel32") == 0 || _stricmp(Host, "kernelbase") == 0) {
		return HasPrefixNoCase(Name, API_SET_VERSION_PREFIX) ? "kxver" : "kxbase";
	}

	for (Index = 0; Index < ARRAYSIZE(Redirects); ++Index) {
		if (!Redirects[Index].StaticOnly && Redirects[Index].OnlyIfImports == NULL &&
			_stricmp(Redirects[Index].From, Host) == 0) {

			return Redirects[Index].To;
		}
	}

	return NULL;
}

STATIC PE_IMAGE *OpenIn(
	IN OUT	CHECK_STATE	*State,
	IN		PCWSTR		Directory,
	IN		PCWSTR		Name)
{
	WCHAR Path[MAX_PATH];

	if (_snwprintf_s(Path, ARRAYSIZE(Path), _TRUNCATE, L"%s\\%s", Directory, Name) < 0 || !FileExists(Path)) {
		return NULL;
	}

	return GetCachedImage(State, Path);
}

//
// A program can keep its DLLs in a subdirectory and load them from there, as
// Chromium does with the directory named after its version.
//
STATIC BOOL FindInTree(
	IN	PCWSTR	Directory,
	IN	PCWSTR	Name,
	IN	ULONG	Depth,
	OUT	PWSTR	Found,
	IN	DWORD	FoundCch)
{
	WCHAR Pattern[MAX_PATH];
	WIN32_FIND_DATAW Data;
	HANDLE Find;
	BOOL Result = FALSE;

	if (_snwprintf_s(Found, FoundCch, _TRUNCATE, L"%s\\%s", Directory, Name) >= 0 && FileExists(Found)) {
		return TRUE;
	}

	if (Depth >= MAX_SCAN_DEPTH || _snwprintf_s(Pattern, ARRAYSIZE(Pattern), _TRUNCATE, L"%s\\*", Directory) < 0) {
		return FALSE;
	}

	Find = FindFirstFileW(Pattern, &Data);

	if (Find == INVALID_HANDLE_VALUE) {
		return FALSE;
	}

	do {
		WCHAR Subdirectory[MAX_PATH];

		if ((Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
			!(Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
			wcscmp(Data.cFileName, L".") != 0 && wcscmp(Data.cFileName, L"..") != 0 &&
			_snwprintf_s(Subdirectory, ARRAYSIZE(Subdirectory), _TRUNCATE, L"%s\\%s", Directory, Data.cFileName) >= 0) {

			Result = FindInTree(Subdirectory, Name, Depth + 1, Found, FoundCch);
		}
	} while (!Result && FindNextFileW(Find, &Data));

	FindClose(Find);
	return Result;
}

//
// Which file would provide the imports of this DLL. The same decisions as in
// KexpGetImportNameRewrite of KxDll.
//
STATIC PE_IMAGE *ResolveDll(
	IN OUT	CHECK_STATE	*State,
	IN		PCSTR		DllName,
	IN		PCWSTR		ImporterDir)
{
	WCHAR Name[KEX_DLL_NAME_CCH];
	WCHAR Host[KEX_DLL_NAME_CCH];
	WCHAR Extended[KEX_DLL_NAME_CCH];
	WCHAR Found[MAX_PATH];
	CHAR Base[KEX_DLL_NAME_CCH];
	PE_IMAGE *Image;
	size_t Length;
	ULONG Index;
	BOOL IsApiSet;

	Length = strlen(DllName);

	if (Length == 0 || Length >= ARRAYSIZE(Base)) {
		return NULL;
	}

	if (Length > 4 && _stricmp(DllName + Length - 4, ".dll") == 0) {
		Length -= 4;
	}

	CopyMemory(Base, DllName, Length);
	Base[Length] = '\0';

	if (MultiByteToWideChar(CP_ACP, 0, DllName, -1, Name, ARRAYSIZE(Name)) == 0) {
		return NULL;
	}

	if (wcschr(Name, L'.') == NULL) {
		wcscat_s(Name, ARRAYSIZE(Name), L".dll");
	}

	for (Index = 0; Index < ARRAYSIZE(Redirects); ++Index) {
		if (_stricmp(Base, Redirects[Index].From) == 0) {
			_snwprintf_s(Extended, ARRAYSIZE(Extended), _TRUNCATE, L"%hs.dll", Redirects[Index].To);
			return OpenIn(State, State->ExtendedDir, Extended);
		}
	}

	IsApiSet = (HasPrefixNoCase(Base, "api-ms-") || HasPrefixNoCase(Base, "ext-ms-"));

	if (IsApiSet) {
		if (GetApiSetHost(Name, Host, ARRAYSIZE(Host))) {
			return OpenIn(State, State->SystemDir, Host);
		}

		// Not in this Windows: Kex8 sends it where the contract is (KxDll\rewrite.c).
		{
			CHAR ContractHost[KEX_DLL_NAME_CCH];

			if (ApiSetContractsEnabled() &&
				Kex8FindContractHost(GetApiSetSchema(), Base, (unsigned long) Length, ContractHost, sizeof(ContractHost))) {
				PCSTR To = ExtendedDllForHost(Base, ContractHost);

				if (To != NULL) {
					_snwprintf_s(Extended, ARRAYSIZE(Extended), _TRUNCATE, L"%hs.dll", To);
					return OpenIn(State, State->ExtendedDir, Extended);
				}

				_snwprintf_s(Host, ARRAYSIZE(Host), _TRUNCATE, L"%hs.dll", ContractHost);
				return OpenIn(State, State->SystemDir, Host);
			}
		}

		if (HasPrefixNoCase(Base, API_SET_CORE_PREFIX)) {
			return OpenIn(State, State->ExtendedDir, HasPrefixNoCase(Base, API_SET_VERSION_PREFIX) ? L"kxver.dll" : L"kxbase.dll");
		}

		// No version in this Windows at all (Kex8ApiSet.h).
		{
			CHAR WithoutContract[KEX_DLL_NAME_CCH];

			if (ApiSetContractsEnabled() &&
				Kex8FindHostWithoutContract(Base, (unsigned long) Length, WithoutContract, sizeof(WithoutContract))) {

				_snwprintf_s(Host, ARRAYSIZE(Host), _TRUNCATE, L"%hs.dll", WithoutContract);
				return OpenIn(State, State->SystemDir, Host);
			}
		}
	}

	if ((Image = OpenIn(State, ImporterDir, Name)) != NULL) return Image;
	if ((Image = OpenIn(State, State->RootDir, Name)) != NULL) return Image;
	if ((Image = OpenIn(State, State->SystemDir, Name)) != NULL) return Image;

	return FindInTree(State->RootDir, Name, 0, Found, ARRAYSIZE(Found)) ? GetCachedImage(State, Found) : NULL;
}

// ------------------------------------------------------------------ reporting

//
// Each missing thing is listed once. A table of hashes is enough for a report.
//
STATIC BOOL IsFirstReport(
	IN OUT	CHECK_STATE	*State,
	IN		PCSTR		Dll,
	IN		PCSTR		Function OPTIONAL,
	IN		ULONG		Ordinal)
{
	ULONG Hash = 2166136261UL;
	PCSTR Text;
	ULONG Slot;
	ULONG Probe;

	for (Text = Dll; *Text != '\0'; ++Text) {
		Hash = (Hash ^ (BYTE) ((*Text >= 'A' && *Text <= 'Z') ? *Text + 32 : *Text)) * 16777619UL;
	}

	if (Function != NULL) {
		for (Text = Function; *Text != '\0'; ++Text) {
			Hash = (Hash ^ (BYTE) *Text) * 16777619UL;
		}
	}

	Hash = (Hash ^ Ordinal) * 16777619UL;

	if (Hash == 0) {
		Hash = 1;
	}

	Slot = Hash % SEEN_TABLE_SIZE;

	for (Probe = 0; Probe < SEEN_TABLE_SIZE; ++Probe) {
		ULONG *Entry = &State->Seen[(Slot + Probe) % SEEN_TABLE_SIZE];

		if (*Entry == Hash) {
			return FALSE;
		}

		if (*Entry == 0) {
			*Entry = Hash;
			return TRUE;
		}
	}

	return FALSE;
}

STATIC PCWSTR RelativeTo(
	IN	CHECK_STATE	*State,
	IN	PCWSTR		Path)
{
	size_t Length = wcslen(State->RootDir);

	if (_wcsnicmp(Path, State->RootDir, Length) == 0 && Path[Length] == L'\\') {
		return Path + Length + 1;
	}

	return Path;
}

STATIC VOID CheckImportList(
	IN OUT	CHECK_STATE	*State,
	IN		PE_IMAGE	*Image,
	IN		PCSTR		DllName,
	IN		ULONG		NamesRva,
	IN		PCWSTR		FilePath,
	IN		PCWSTR		Directory,
	IN		BOOL		Delayed)
{
	ULONG EntrySize = Image->Is64Bit ? 8 : 4;
	PCWSTR Tag = Delayed ? L" [optional: delay-loaded]" : L"";
	PE_IMAGE *Target;
	ULONG Count;

	Target = ResolveDll(State, DllName, Directory);

	if (Target == NULL) {
		if (IsFirstReport(State, DllName, NULL, 0)) {
			Append(&State->MissingDlls, L"  %hs  (used by %s)%s\r\n", DllName, RelativeTo(State, FilePath), Tag);
			++State->MissingCount;
		}

		return;
	}

	for (Count = 0; Count < 65536; ++Count) {
		PVOID Entry = PeRva(Image, NamesRva + Count * EntrySize, EntrySize);
		ULONGLONG Value;
		BOOL ByOrdinal;

		if (Entry == NULL) {
			return;
		}

		Value = Image->Is64Bit ? *(ULONGLONG UNALIGNED *) Entry : *(ULONG UNALIGNED *) Entry;

		if (Value == 0) {
			return;
		}

		ByOrdinal = Image->Is64Bit ? IMAGE_SNAP_BY_ORDINAL64(Value) : IMAGE_SNAP_BY_ORDINAL32((ULONG) Value);

		if (ByOrdinal) {
			ULONG Ordinal = (ULONG) (Value & 0xFFFF);

			if (!PeExportsOrdinal(Target, Ordinal) && IsFirstReport(State, DllName, NULL, Ordinal)) {
				Append(&State->MissingFunctions, L"  %hs!#%lu  (used by %s)%s\r\n", DllName, Ordinal, RelativeTo(State, FilePath), Tag);
				++State->MissingCount;
			}
		} else {
			PCSTR Function = PeString(Image, (ULONG) Value + FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name));

			if (Function != NULL && !PeExportsName(Target, Function) && IsFirstReport(State, DllName, Function, 0)) {
				Append(&State->MissingFunctions, L"  %hs!%hs  (used by %s)%s\r\n", DllName, Function, RelativeTo(State, FilePath), Tag);
				++State->MissingCount;
			}
		}
	}
}

STATIC VOID CheckFile(
	IN OUT	CHECK_STATE	*State,
	IN		PCWSTR		FilePath,
	IN		PCWSTR		Directory)
{
	PE_IMAGE Image;
	ULONG Index;

	if (State->ScannedFiles >= MAX_SCANNED_FILES || !PeOpen(FilePath, &Image)) {
		return;
	}

	if (Image.Machine != State->Machine) {
		PeClose(&Image);
		return;
	}

	++State->ScannedFiles;

	for (Index = 0; Image.ImportRva != 0 && Index < 4096; ++Index) {
		PIMAGE_IMPORT_DESCRIPTOR Descriptor;
		PCSTR DllName;

		Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) PeRva(&Image, Image.ImportRva + Index * sizeof(*Descriptor), sizeof(*Descriptor));

		if (Descriptor == NULL || Descriptor->Name == 0) {
			break;
		}

		DllName = PeString(&Image, Descriptor->Name);

		if (DllName != NULL) {
			CheckImportList(State, &Image, DllName,
							Descriptor->OriginalFirstThunk ? Descriptor->OriginalFirstThunk : Descriptor->FirstThunk,
							FilePath, Directory, FALSE);
		}
	}

	for (Index = 0; Image.DelayRva != 0 && Index < 4096; ++Index) {
		PCImgDelayDescr Descriptor;
		PCSTR DllName;

		Descriptor = (PCImgDelayDescr) PeRva(&Image, Image.DelayRva + Index * sizeof(*Descriptor), sizeof(*Descriptor));

		// The attribute tells apart the old form, which holds addresses.
		if (Descriptor == NULL || Descriptor->rvaDLLName == 0 || !(Descriptor->grAttrs & dlattrRva)) {
			break;
		}

		DllName = PeString(&Image, Descriptor->rvaDLLName);

		if (DllName != NULL) {
			CheckImportList(State, &Image, DllName, Descriptor->rvaINT, FilePath, Directory, TRUE);
		}
	}

	PeClose(&Image);
}

STATIC VOID ScanDirectory(
	IN OUT	CHECK_STATE	*State,
	IN		PCWSTR		Directory,
	IN		ULONG		Depth)
{
	WCHAR Pattern[MAX_PATH];
	WIN32_FIND_DATAW Data;
	HANDLE Find;

	if (_snwprintf_s(Pattern, ARRAYSIZE(Pattern), _TRUNCATE, L"%s\\*", Directory) < 0) {
		return;
	}

	Find = FindFirstFileW(Pattern, &Data);

	if (Find == INVALID_HANDLE_VALUE) {
		return;
	}

	do {
		WCHAR Path[MAX_PATH];

		if (wcscmp(Data.cFileName, L".") == 0 || wcscmp(Data.cFileName, L"..") == 0 ||
			_snwprintf_s(Path, ARRAYSIZE(Path), _TRUNCATE, L"%s\\%s", Directory, Data.cFileName) < 0) {

			continue;
		}

		if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (Depth < MAX_SCAN_DEPTH && !(Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
				ScanDirectory(State, Path, Depth + 1);
			}
		} else {
			size_t Length = wcslen(Data.cFileName);

			if (Length > 4 && _wcsicmp(Data.cFileName + Length - 4, L".dll") == 0) {
				CheckFile(State, Path, Directory);
			}
		}
	} while (FindNextFileW(Find, &Data));

	FindClose(Find);
}

//
// Every program file in a tree: EXEs, DLLs and the native modules of Node and
// Electron (.node), each for the state of its bitness.
//
STATIC VOID ScanFolder(
	IN OUT	CHECK_STATE	*States[2],
	IN		PCWSTR		Directory,
	IN		ULONG		Depth)
{
	WCHAR Pattern[MAX_PATH];
	WIN32_FIND_DATAW Data;
	HANDLE Find;

	if (_snwprintf_s(Pattern, MAX_PATH, _TRUNCATE, L"%s\\*", Directory) < 0) {
		return;
	}

	Find = FindFirstFileW(Pattern, &Data);

	if (Find == INVALID_HANDLE_VALUE) {
		return;
	}

	do {
		WCHAR Path[MAX_PATH];

		if (wcscmp(Data.cFileName, L".") == 0 || wcscmp(Data.cFileName, L"..") == 0 ||
			_snwprintf_s(Path, MAX_PATH, _TRUNCATE, L"%s\\%s", Directory, Data.cFileName) < 0) {

			continue;
		}

		if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (Depth < MAX_FOLDER_DEPTH && !(Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
				ScanFolder(States, Path, Depth + 1);
			}
		} else {
			size_t Length = wcslen(Data.cFileName);

			if ((Length > 4 && (_wcsicmp(Data.cFileName + Length - 4, L".dll") == 0 ||
								_wcsicmp(Data.cFileName + Length - 4, L".exe") == 0)) ||
				(Length > 5 && _wcsicmp(Data.cFileName + Length - 5, L".node") == 0)) {

				// CheckFile leaves a file of the other bitness alone.
				CheckFile(States[0], Path, Directory);
				CheckFile(States[1], Path, Directory);
			}
		}
	} while (FindNextFileW(Find, &Data));

	FindClose(Find);
}

STATIC CHECK_STATE *CreateState(
	IN	WORD	Machine,
	IN	PCWSTR	RootDir)
{
	CHECK_STATE *State = (CHECK_STATE *) LocalAlloc(LPTR, sizeof(CHECK_STATE));
	WCHAR KexDir[MAX_PATH];
	DWORD Size = sizeof(KexDir);
	HKEY Key;

	if (State == NULL) {
		return NULL;
	}

	State->Machine = Machine;
	lstrcpynW(State->RootDir, RootDir, ARRAYSIZE(State->RootDir));

	if (Machine == IMAGE_FILE_MACHINE_I386) {
		if (GetSystemWow64DirectoryW(State->SystemDir, ARRAYSIZE(State->SystemDir)) == 0) {
			GetSystemDirectoryW(State->SystemDir, ARRAYSIZE(State->SystemDir));
		}
	} else {
		GetSystemDirectoryW(State->SystemDir, ARRAYSIZE(State->SystemDir));
	}

	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Kex8", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &Key) == ERROR_SUCCESS) {
		if (RegGetValueW(Key, NULL, L"KexDir", RRF_RT_REG_SZ, NULL, KexDir, &Size) == ERROR_SUCCESS) {
			_snwprintf_s(State->ExtendedDir, ARRAYSIZE(State->ExtendedDir), _TRUNCATE, L"%s\\%s",
						 KexDir, Machine == IMAGE_FILE_MACHINE_I386 ? L"Kex32" : L"Kex64");
		}

		RegCloseKey(Key);
	}

	return State;
}

STATIC VOID AppendFindings(
	IN OUT	TEXT_BUFFER	*Text,
	IN		CHECK_STATE	*State)
{
	if (State->MissingFunctions.Text != NULL) {
		Append(Text, L"Functions which neither Windows 8.1 nor Kex8 has:\r\n");
		AppendText(Text, State->MissingFunctions.Text);
		AppendText(Text, L"\r\n");
	}

	if (State->MissingDlls.Text != NULL) {
		Append(Text, L"DLLs which were not found:\r\n");
		AppendText(Text, State->MissingDlls.Text);
		AppendText(Text, L"\r\n");
	}
}

STATIC VOID FreeState(
	IN	CHECK_STATE	*State)
{
	ULONG Index;

	for (Index = 0; Index < State->CachedCount; ++Index) {
		if (State->Cache[Index].Valid) {
			PeClose(&State->Cache[Index].Image);
		}
	}

	if (State->MissingFunctions.Text != NULL) LocalFree(State->MissingFunctions.Text);
	if (State->MissingDlls.Text != NULL) LocalFree(State->MissingDlls.Text);
	LocalFree(State);
}

//
// Like Kex8CfgCheckProgram, for every program file in a folder and its
// subfolders, 64-bit and 32-bit ones apart. Returns the number of things which
// are missing, or (ULONG) -1 if the folder cannot be read.
//
ULONG Kex8CfgCheckFolder(
	IN	PCWSTR	Folder,
	OUT	PWSTR	*Report)
{
	CHECK_STATE *States[2];
	TEXT_BUFFER Text;
	WCHAR Root[MAX_PATH];
	DWORD Attributes;
	ULONG Missing;
	ULONG Index;
	size_t Length;

	*Report = NULL;
	lstrcpynW(Root, Folder, ARRAYSIZE(Root));
	Length = wcslen(Root);

	while (Length > 3 && Root[Length - 1] == L'\\') {
		Root[--Length] = L'\0';
	}

	Attributes = GetFileAttributesW(Root);

	if (Attributes == INVALID_FILE_ATTRIBUTES || !(Attributes & FILE_ATTRIBUTE_DIRECTORY)) {
		return (ULONG) -1;
	}

	States[0] = CreateState(IMAGE_FILE_MACHINE_AMD64, Root);
	States[1] = CreateState(IMAGE_FILE_MACHINE_I386, Root);

	if (States[0] == NULL || States[1] == NULL) {
		if (States[0] != NULL) FreeState(States[0]);
		if (States[1] != NULL) FreeState(States[1]);
		return (ULONG) -1;
	}

	ScanFolder(States, Root, 0);

	ZeroMemory(&Text, sizeof(Text));
	Append(&Text, L"Folder: %s\r\nFiles checked: %lu 64-bit, %lu 32-bit\r\n\r\n",
		   Root, States[0]->ScannedFiles, States[1]->ScannedFiles);

	Missing = States[0]->MissingCount + States[1]->MissingCount;

	if (Missing == 0) {
		Append(&Text, L"Nothing is missing. Everything these files import exists in Windows 8.1, in Kex8 or in the folder.\r\n");
	} else {
		for (Index = 0; Index < 2; ++Index) {
			if (States[Index]->MissingCount != 0) {
				Append(&Text, L"%s files:\r\n\r\n", Index == 0 ? L"64-bit" : L"32-bit");
				AppendFindings(&Text, States[Index]);
			}
		}

		Append(&Text, L"A DLL which comes from WinSxS or another directory can be listed as not found although it is present. Functions marked optional are often only used on newer versions of Windows, and a file may be one the program never loads on Windows 8.1.\r\n");
	}

	FreeState(States[0]);
	FreeState(States[1]);

	*Report = Text.Text;
	return Missing;
}

//
// Returns the number of things which are missing, or (ULONG) -1 if the program
// cannot be read. Report is the text to show, to be freed with LocalFree.
//
ULONG Kex8CfgCheckProgram(
	IN	PCWSTR	ExePath,
	OUT	PWSTR	*Report)
{
	CHECK_STATE *State;
	PE_IMAGE Exe;
	TEXT_BUFFER Text;
	WCHAR RootDir[MAX_PATH];
	PWSTR Separator;
	ULONG Missing;

	*Report = NULL;

	if (!PeOpen(ExePath, &Exe)) {
		return (ULONG) -1;
	}

	lstrcpynW(RootDir, ExePath, ARRAYSIZE(RootDir));
	Separator = wcsrchr(RootDir, L'\\');

	if (Separator != NULL) {
		*Separator = L'\0';
	}

	State = CreateState(Exe.Machine, RootDir);
	PeClose(&Exe);

	if (State == NULL) {
		return (ULONG) -1;
	}

	CheckFile(State, ExePath, State->RootDir);
	ScanDirectory(State, State->RootDir, 0);

	ZeroMemory(&Text, sizeof(Text));
	Append(&Text, L"Program: %s (%s)\r\nFiles checked: %lu\r\n\r\n", ExePath,
		   State->Machine == IMAGE_FILE_MACHINE_I386 ? L"32-bit" : L"64-bit", State->ScannedFiles);

	if (State->MissingCount == 0) {
		Append(&Text, L"Nothing is missing. Everything these files import exists in Windows 8.1, in Kex8 or next to the program.\r\n");
	} else {
		AppendFindings(&Text, State);
		Append(&Text, L"A DLL which comes from WinSxS or another directory can be listed as not found although it is present. Functions marked optional are often only used on newer versions of Windows.\r\n");
	}

	Missing = State->MissingCount;
	FreeState(State);

	*Report = Text.Text;
	return Missing;
}

// ------------------------------------------------------------------ what a program looked for

#define MAX_LOG_SIZE		(32 * 1024 * 1024)
#define MAX_MISSING_NAMES	4000

typedef struct {
	PCSTR	Module;
	PCSTR	Function;
	PCSTR	Caller;
} MISSING_NAME;

STATIC int __cdecl CompareMissingNames(
	IN	const void	*First,
	IN	const void	*Second)
{
	const MISSING_NAME *A = (const MISSING_NAME *) First;
	const MISSING_NAME *B = (const MISSING_NAME *) Second;
	int Result = _stricmp(A->Module, B->Module);

	return (Result != 0) ? Result : _stricmp(A->Function, B->Function);
}

//
// The log of a program names what it looked up and did not find, one line for each
// function and run. This puts the runs together. Returns the number of functions,
// or (ULONG) -1 if the program has no log yet.
//
ULONG Kex8CfgSummarizeMissing(
	IN	PCWSTR	Program,
	OUT	PWSTR	*Report)
{
	WCHAR Path[MAX_PATH * 2];
	WCHAR Name[MAX_PATH];
	PCWSTR Base = wcsrchr(Program, L'\\');
	PWSTR Dot;
	HANDLE File;
	DWORD Size;
	DWORD Read = 0;
	PSTR Data;
	PSTR Current;
	MISSING_NAME *Names;
	ULONG Count = 0;
	ULONG Index;
	TEXT_BUFFER Text = { 0 };
	PCSTR LastModule = NULL;

	static const char Marker[] = "Function not found: ";
	static const char By[] = ", looked up by ";

	*Report = NULL;

	lstrcpynW(Name, Base ? Base + 1 : Program, ARRAYSIZE(Name));
	Dot = wcsrchr(Name, L'.');

	if (Dot != NULL) {
		*Dot = L'\0';
	}

	ExpandEnvironmentStringsW(L"%APPDATA%\\Kex8\\", Path, MAX_PATH);
	wcsncat_s(Path, ARRAYSIZE(Path), Name, _TRUNCATE);
	wcsncat_s(Path, ARRAYSIZE(Path), L".log", _TRUNCATE);

	File = CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);

	if (File == INVALID_HANDLE_VALUE) {
		Append(&Text, L"%s has no log yet.\r\n\r\nKex8 writes one when the program runs: %s\r\n", Name, Path);
		*Report = Text.Text;
		return (ULONG) -1;
	}

	Size = GetFileSize(File, NULL);

	if (Size > MAX_LOG_SIZE) {
		SetFilePointer(File, -(LONG) MAX_LOG_SIZE, NULL, FILE_END);
		Size = MAX_LOG_SIZE;
	}

	Data = (PSTR) LocalAlloc(LMEM_FIXED, Size + 1);
	Names = (MISSING_NAME *) LocalAlloc(LMEM_FIXED, MAX_MISSING_NAMES * sizeof(MISSING_NAME));

	if (Data == NULL || Names == NULL) {
		CloseHandle(File);
		if (Data != NULL) LocalFree(Data);
		if (Names != NULL) LocalFree(Names);
		return (ULONG) -1;
	}

	ReadFile(File, Data, Size, &Read, NULL);
	CloseHandle(File);
	Data[Read] = '\0';

	for (Current = strstr(Data, Marker); Current != NULL && Count < MAX_MISSING_NAMES; Current = strstr(Current, Marker)) {
		PSTR Module = Current + sizeof(Marker) - 1;
		PSTR End = Module + strcspn(Module, "\r\n");
		PSTR Bang = strchr(Module, '!');
		PSTR Caller;
		BOOL Known = FALSE;
		BOOL AtEnd = (*End == '\0');

		*End = '\0';
		Current = AtEnd ? End : End + 1;

		if (Bang == NULL || Bang > End) {
			continue;
		}

		*Bang = '\0';
		Caller = strstr(Bang + 1, By);

		if (Caller != NULL) {
			*Caller = '\0';
			Caller += sizeof(By) - 1;
		}

		for (Index = 0; Index < Count && !Known; ++Index) {
			Known = (_stricmp(Names[Index].Module, Module) == 0 && _stricmp(Names[Index].Function, Bang + 1) == 0);
		}

		if (!Known) {
			Names[Count].Module = Module;
			Names[Count].Function = Bang + 1;
			Names[Count].Caller = Caller;
			++Count;
		}
	}

	qsort(Names, Count, sizeof(MISSING_NAME), CompareMissingNames);

	if (Count == 0) {
		Append(&Text, L"%s has not looked for anything that neither Windows 8.1 nor Kex8 has.\r\n", Name);
	} else {
		Append(&Text, L"%s looked for %lu functions which neither Windows 8.1 nor Kex8 has, in all its runs so far:\r\n\r\n", Name, Count);

		for (Index = 0; Index < Count; ++Index) {
			if (LastModule == NULL || _stricmp(LastModule, Names[Index].Module) != 0) {
				LastModule = Names[Index].Module;
				Append(&Text, L"%s%hs\r\n", (Index != 0) ? L"\r\n" : L"", LastModule);
			}

			if (Names[Index].Caller != NULL) {
				Append(&Text, L"    %hs   (looked up by %hs)\r\n", Names[Index].Function, Names[Index].Caller);
			} else {
				Append(&Text, L"    %hs\r\n", Names[Index].Function);
			}
		}

		Append(&Text, L"\r\nA program usually goes on without such a function, and many only check whether it exists. It matters if the program misbehaves in what the function is for.\r\n");
	}

	LocalFree(Names);
	LocalFree(Data);

	*Report = Text.Text;
	return Count;
}
