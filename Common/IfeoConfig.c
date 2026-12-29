///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     IfeoConfig.c
//
// Abstract:
//
//     Reads/writes the Kex8 IFEO configuration:
//
//       HKLM\...\Image File Execution Options\<program.exe>
//         VerifierDlls   REG_SZ     "kxdll.dll"
//         GlobalFlag     REG_DWORD  0x100
//         VerifierFlags  REG_DWORD  0x80000000
//         KEX_Verbose    REG_DWORD  optional
//
//     Kex8 is enabled for one file, in a subkey of the key of its name:
//
//       ...\<program.exe>                UseFilter       REG_DWORD  1
//       ...\<program.exe>\Kex8-<hash>    FilterFullPath  REG_SZ     full path
//                                        and the values above
//
//     The loader opens the subkey whose FilterFullPath is the program being
//     started. Older versions wrote the values into the key of the name, which
//     reaches every file of that name; such entries still work, and Enable.cmd
//     still writes them for tests. Both registry views are updated.
//
///////////////////////////////////////////////////////////////////////////////

#include "IfeoConfig.h"
#include "Kex8.h"
#include "Kex8Elevation.h"

#include <wchar.h>
#include <string.h>

#define IFEO_KEY				L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options"
#define IFEO_VERIFIERDLLS		L"VerifierDlls"
#define IFEO_GLOBALFLAG			L"GlobalFlag"
#define IFEO_VERIFIERFLAGS		L"VerifierFlags"
#define IFEO_VERBOSE			L"KEX_Verbose"
#define IFEO_DWMODE				L"KEX_DWriteMode"
#define IFEO_WINVER_SPOOF		L"KEX_WinVerSpoof"
#define IFEO_DISABLE_TLS13		L"KEX_DisableTls13"
#define IFEO_DISABLE_FOR_CHILD	L"KEX_DisableForChild"
#define IFEO_ENABLE_D3D12		L"KEX_EnableD3D12"
#define IFEO_LIMITED_MODE		L"KEX_LimitedMode"
#define IFEO_USEFILTER			L"UseFilter"
#define IFEO_FILTERFULLPATH		L"FilterFullPath"
#define IFEO_PATH_ENTRY_PREFIX	L"Kex8-"
#define IFEO_PATH_ENTRY_PREFIX_CCH	5

#define VERIFIERDLLS_VALUE		L"kxdll.dll"
#define GLOBALFLAG_VALUE		0x100
#define VERIFIERFLAGS_VALUE		0x80000000

#ifndef STATIC
#  define STATIC static
#endif

STATIC PCWSTR BaseNameOf(
	IN	PCWSTR	Program)
{
	PCWSTR Separator = wcsrchr(Program, L'\\');

	return Separator ? Separator + 1 : Program;
}

STATIC BOOL IsFullPath(
	IN	PCWSTR	Program)
{
	return (wcschr(Program, L'\\') != NULL);
}

//
// The subkey of a file: named after its path, which is not usable as a key name
// itself, and independent of how the path happens to be capitalized.
//
STATIC VOID FormatPathEntryName(
	IN	PCWSTR	FullPath,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	ULONG Hash = 2166136261UL;

	for (; *FullPath != L'\0'; ++FullPath) {
		WCHAR Upper = *FullPath;

		CharUpperBuffW(&Upper, 1);
		Hash = (Hash ^ Upper) * 16777619UL;
	}

	_snwprintf_s(Buffer, BufferCch, _TRUNCATE, L"%s%08lX", IFEO_PATH_ENTRY_PREFIX, Hash);
}

//
// Open the IFEO key for a program. On 32-bit Windows the WOW64 flags are
// ignored, so the loop in the read/write helpers simply touches the same key
// twice - harmless. On failure the last error is the reason.
//
STATIC HKEY OpenIfeoKey(
	IN	PCWSTR	Program,
	IN	REGSAM	Wow64Flag,
	IN	REGSAM	Access,
	IN	BOOL	Create)
{
	WCHAR KeyName[2 * MAX_PATH];
	WCHAR Entry[32];
	HKEY Key;
	LONG Status;
	int Length;

	// swprintf_s would end the whole process on a name which does not fit.
	if (IsFullPath(Program)) {
		FormatPathEntryName(Program, Entry, ARRAYSIZE(Entry));
		Length = _snwprintf_s(KeyName, ARRAYSIZE(KeyName), _TRUNCATE, L"%s\\%s\\%s", IFEO_KEY, BaseNameOf(Program), Entry);
	} else {
		Length = _snwprintf_s(KeyName, ARRAYSIZE(KeyName), _TRUNCATE, L"%s\\%s", IFEO_KEY, Program);
	}

	if (Length < 0) {
		SetLastError(ERROR_BUFFER_OVERFLOW);
		return NULL;
	}

	if (Create) {
		Status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, NULL, 0, Access | Wow64Flag, NULL, &Key, NULL);
	} else {
		Status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, Access | Wow64Flag, &Key);
	}

	if (Status != ERROR_SUCCESS) {
		SetLastError((DWORD) Status);
		return NULL;
	}

	return Key;
}

STATIC BOOL ReadDwordValue(
	IN	HKEY	Key,
	IN	PCWSTR	Name,
	OUT	DWORD	*Value)
{
	DWORD Type;
	DWORD Size;

	Type = 0;
	Size = sizeof(DWORD);

	return (RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE) Value, &Size) == ERROR_SUCCESS &&
			Type == REG_DWORD);
}

STATIC BOOL ReadStringValue(
	IN	HKEY	Key,
	IN	PCWSTR	Name,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	DWORD Type;
	DWORD Size;

	Type = 0;
	Size = BufferCch * sizeof(WCHAR);

	return (RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE) Buffer, &Size) == ERROR_SUCCESS &&
			Type == REG_SZ);
}

//
// The key of a program of Windows which has a limited mode. Such a key is no setting
// of a user: it does not mean that Kex8 is enabled, and it is not theirs to remove.
//
STATIC BOOL IsLimitedModeKey(
	IN	HKEY	Key)
{
	return (RegQueryValueExW(Key, IFEO_LIMITED_MODE, NULL, NULL, NULL, NULL) == ERROR_SUCCESS);
}

//
// An entry which Kex8Svc made for a moment, for a program which a Kex8 program
// starts elevated (Kex8Svc\elevate.c). It is not a setting of the user.
//
STATIC BOOL IsTemporaryKey(
	IN	HKEY	Key)
{
	DWORD Value;

	return (ReadDwordValue(Key, KEX8_IFEO_TEMPORARY, &Value) && Value != 0);
}

BOOL IfeoReadEnabledState(
	IN	PCWSTR	Program,
	OUT	BOOL	*Enabled,
	OUT	BOOL	*Verbose)
{
	WCHAR Buffer[64];
	DWORD Value;
	REGSAM Views[2];
	ULONG Index;
	BOOL IsEnabled;
	BOOL IsVerbose;

	IsEnabled = FALSE;
	IsVerbose = FALSE;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);

		if (!Key) {
			continue;
		}

		if (IsLimitedModeKey(Key) || IsTemporaryKey(Key)) {
			RegCloseKey(Key);
			continue;
		}

		if (ReadStringValue(Key, IFEO_VERIFIERDLLS, Buffer, ARRAYSIZE(Buffer)) &&
			_wcsicmp(Buffer, VERIFIERDLLS_VALUE) == 0) {

			IsEnabled = TRUE;
		}

		if (ReadDwordValue(Key, IFEO_VERBOSE, &Value) && Value != 0) {
			IsVerbose = TRUE;
		}

		RegCloseKey(Key);
	}

	if (Enabled) {
		*Enabled = IsEnabled;
	}

	if (Verbose) {
		*Verbose = IsVerbose;
	}

	return TRUE;
}

//
// Reads the KEX_DWriteMode value ("auto", "native" or "core"). Always returns
// a valid mode; "auto" is the default.
//
void IfeoReadDWriteMode(
	IN	PCWSTR	Program,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	REGSAM Views[2];
	ULONG Index;

	if (Buffer == NULL || BufferCch == 0) {
		return;
	}

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);

		if (!Key) {
			continue;
		}

		if (ReadStringValue(Key, IFEO_DWMODE, Buffer, BufferCch) && Buffer[0] != L'\0') {
			RegCloseKey(Key);
			return;
		}

		RegCloseKey(Key);
	}

	lstrcpynW(Buffer, L"auto", (int) BufferCch);
}

ULONG IfeoReadWinVerSpoof(
	IN	PCWSTR	Program)
{
	REGSAM Views[2];
	ULONG Index;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);
		DWORD Value = 0;
		BOOL Found;

		if (!Key) {
			continue;
		}

		Found = ReadDwordValue(Key, IFEO_WINVER_SPOOF, &Value);
		RegCloseKey(Key);

		if (Found) {
			return Value;
		}
	}

	return 0;
}

BOOL IfeoReadDisableForChild(
	IN	PCWSTR	Program)
{
	REGSAM Views[2];
	ULONG Index;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);
		DWORD Value = 0;
		BOOL Found;

		if (!Key) {
			continue;
		}

		Found = ReadDwordValue(Key, IFEO_DISABLE_FOR_CHILD, &Value);
		RegCloseKey(Key);

		if (Found) {
			return (Value != 0);
		}
	}

	return FALSE;
}

BOOL IfeoReadEnableD3D12(
	IN	PCWSTR	Program)
{
	REGSAM Views[2];
	ULONG Index;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);
		DWORD Value = 0;
		BOOL Found;

		if (!Key) {
			continue;
		}

		Found = ReadDwordValue(Key, IFEO_ENABLE_D3D12, &Value);
		RegCloseKey(Key);

		if (Found) {
			return (Value != 0);
		}
	}

	return FALSE;
}

BOOL IfeoProgramCanUseD3D12(
	IN	PCWSTR	Program)
{
	DWORD Type;

	if (!IsFullPath(Program)) {
		return TRUE;
	}

	return (!GetBinaryTypeW(Program, &Type) || Type == SCS_64BIT_BINARY);
}

STATIC BOOL ReadIfeoSwitch(
	IN	PCWSTR	Program,
	IN	PCWSTR	ValueName)
{
	CONST REGSAM Views[] = { KEY_WOW64_64KEY, KEY_WOW64_32KEY };
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(Program, Views[Index], KEY_READ, FALSE);
		DWORD Value;
		BOOL Found;

		if (!Key) {
			continue;
		}

		Found = ReadDwordValue(Key, ValueName, &Value);
		RegCloseKey(Key);
		if (Found) {
			return Value != 0;
		}
	}

	return FALSE;
}

BOOL IfeoReadEnableVulkanSync2(IN PCWSTR Program)
{
	return ReadIfeoSwitch(Program, KEX8_IFEO_ENABLE_VULKAN_SYNC2);
}

BOOL IfeoReadEnableVkd3d(IN PCWSTR Program)
{
	return ReadIfeoSwitch(Program, KEX8_IFEO_ENABLE_VKD3D);
}

BOOL IfeoProgramCanUseVulkanSync2(
	IN	PCWSTR	Program)
{
	PCWSTR Extension = wcsrchr(BaseNameOf(Program), L'.');
	HKEY Key;
	DWORD Value;
	BOOL Found;

	if (Extension == NULL || _wcsicmp(Extension, L".exe") != 0 ||
		RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Kex8", 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &Key) != ERROR_SUCCESS) {
		return FALSE;
	}

	Found = ReadDwordValue(Key, KEX8_REGVALUE_VULKAN_SYNC2, &Value);
	RegCloseKey(Key);
	return Found && Value != 0;
}

//
// The Wanted-th file of this program which has Kex8 enabled by its full path.
//
STATIC BOOL GetEnabledPathEntry(
	IN	HKEY	ProgramKey,
	IN	ULONG	Wanted,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	ULONG SubIndex = 0;
	ULONG Match = 0;

	for (;;) {
		WCHAR Name[64];
		WCHAR VerifierDlls[64];
		DWORD NameCch = ARRAYSIZE(Name);
		HKEY Key;
		BOOL Found;
		LONG Status;

		Status = RegEnumKeyExW(ProgramKey, SubIndex++, Name, &NameCch, NULL, NULL, NULL, NULL);

		if (Status == ERROR_MORE_DATA) {
			continue;
		}

		if (Status != ERROR_SUCCESS) {
			return FALSE;
		}

		if (_wcsnicmp(Name, IFEO_PATH_ENTRY_PREFIX, IFEO_PATH_ENTRY_PREFIX_CCH) != 0 ||
			RegOpenKeyExW(ProgramKey, Name, 0, KEY_READ, &Key) != ERROR_SUCCESS) {

			continue;
		}

		Found = ReadStringValue(Key, IFEO_VERIFIERDLLS, VerifierDlls, ARRAYSIZE(VerifierDlls)) &&
				_wcsicmp(VerifierDlls, VERIFIERDLLS_VALUE) == 0 &&
				!IsTemporaryKey(Key) &&
				ReadStringValue(Key, IFEO_FILTERFULLPATH, Buffer, BufferCch);

		RegCloseKey(Key);

		if (Found && Match++ == Wanted) {
			return TRUE;
		}
	}
}

BOOL IfeoHasPathEntry(
	IN	PCWSTR	FullPath)
{
	REGSAM Views[2];
	ULONG Index;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key = OpenIfeoKey(FullPath, Views[Index], KEY_READ, FALSE);

		if (Key) {
			BOOL Temporary = IsTemporaryKey(Key);

			RegCloseKey(Key);

			if (!Temporary) {
				return TRUE;
			}
		}
	}

	return FALSE;
}

BOOL IfeoEnumerateKex8App(
	IN	ULONG	Index,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	REGSAM Views[2];
	ULONG View;
	ULONG Match;
	ULONG SubIndex;
	HKEY Root;

	if (Buffer == NULL || BufferCch == 0) {
		return FALSE;
	}

	Match = 0;
	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (View = 0; View < ARRAYSIZE(Views); ++View) {
		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, IFEO_KEY, 0, KEY_READ | Views[View], &Root) != ERROR_SUCCESS) {
			continue;
		}

		SubIndex = 0;

		for (;;) {
			WCHAR Name[MAX_PATH];
			WCHAR Path[MAX_PATH];
			DWORD NameCch = ARRAYSIZE(Name);
			HKEY Key;
			WCHAR VerifierDlls[64];
			ULONG Entry;

			if (RegEnumKeyExW(Root, SubIndex, Name, &NameCch, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
				break;
			}

			++SubIndex;

			// Not a program: the key which child processes read.
			if (_wcsicmp(Name, KEX8_IFEO_PROPAGATION_KEY) == 0) {
				continue;
			}

			if (RegOpenKeyExW(Root, Name, 0, KEY_READ, &Key) != ERROR_SUCCESS) {
				continue;
			}

			// A program of Windows which only gets the limited mode is not on the list.
			if (ReadStringValue(Key, IFEO_VERIFIERDLLS, VerifierDlls, ARRAYSIZE(VerifierDlls)) &&
				_wcsicmp(VerifierDlls, VERIFIERDLLS_VALUE) == 0 &&
				RegQueryValueExW(Key, IFEO_LIMITED_MODE, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {

				if (Match == Index) {
					lstrcpynW(Buffer, Name, (int) BufferCch);
					RegCloseKey(Key);
					RegCloseKey(Root);
					return TRUE;
				}

				++Match;
			}

			Entry = 0;

			while (GetEnabledPathEntry(Key, Entry, Path, ARRAYSIZE(Path))) {
				if (Match == Index) {
					lstrcpynW(Buffer, Path, (int) BufferCch);
					RegCloseKey(Key);
					RegCloseKey(Root);
					return TRUE;
				}

				++Match;
				++Entry;
			}

			RegCloseKey(Key);
		}

		RegCloseKey(Root);
	}

	return FALSE;
}

//
// Removes the entry of a file, and what only that entry needed.
//
STATIC BOOL DeletePathEntry(
	IN	PCWSTR	FullPath,
	IN	REGSAM	Wow64Flag)
{
	WCHAR Entry[32];
	WCHAR KeyName[2 * MAX_PATH];
	PCWSTR BaseName = BaseNameOf(FullPath);
	HKEY Key;
	LONG Status;
	DWORD SubKeys = 1;
	DWORD Values = 1;

	Key = OpenIfeoKey(BaseName, Wow64Flag, KEY_READ | KEY_WRITE, FALSE);

	if (!Key) {
		return (GetLastError() == ERROR_FILE_NOT_FOUND);
	}

	FormatPathEntryName(FullPath, Entry, ARRAYSIZE(Entry));
	Status = RegDeleteKeyExW(Key, Entry, Wow64Flag, 0);

	if (Status != ERROR_SUCCESS && Status != ERROR_FILE_NOT_FOUND) {
		RegCloseKey(Key);
		return FALSE;
	}

	if (RegQueryInfoKeyW(Key, NULL, NULL, NULL, &SubKeys, NULL, NULL, NULL, NULL, NULL, NULL, NULL) == ERROR_SUCCESS &&
		SubKeys == 0) {

		RegDeleteValueW(Key, IFEO_USEFILTER);
		RegQueryInfoKeyW(Key, NULL, NULL, NULL, NULL, NULL, NULL, &Values, NULL, NULL, NULL, NULL);
	}

	RegCloseKey(Key);

	if (SubKeys == 0 && Values == 0 &&
		_snwprintf_s(KeyName, ARRAYSIZE(KeyName), _TRUNCATE, L"%s\\%s", IFEO_KEY, BaseName) >= 0) {

		RegDeleteKeyExW(HKEY_LOCAL_MACHINE, KeyName, Wow64Flag, 0);
	}

	return TRUE;
}

BOOL IfeoWriteEnabledState(
	IN	PCWSTR	Program,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	LONG	DisableForChild,
	IN	LONG	EnableD3D12,
	IN	LONG	EnableVulkanSync2,
	IN	LONG	EnableVkd3d)
{
	REGSAM Views[2];
	ULONG Index;
	BOOL Success;

	Success = TRUE;

	Views[0] = KEY_WOW64_64KEY;
	Views[1] = KEY_WOW64_32KEY;

	for (Index = 0; Index < ARRAYSIZE(Views); ++Index) {
		HKEY Key;

		if (!Enabled && IsFullPath(Program)) {
			if (!DeletePathEntry(Program, Views[Index])) {
				Success = FALSE;
			}

			continue;
		}

		// What is to be turned off and does not exist is off already.
		Key = OpenIfeoKey(Program, Views[Index], KEY_READ | KEY_WRITE, Enabled);

		if (!Key) {
			if (Enabled || GetLastError() != ERROR_FILE_NOT_FOUND) {
				Success = FALSE;
			}

			continue;
		}

		if (!Enabled && IsLimitedModeKey(Key)) {
			RegCloseKey(Key);
			continue;
		}

		if (Enabled) {
			DWORD Value;

			if (IsFullPath(Program)) {
				HKEY ProgramKey = OpenIfeoKey(BaseNameOf(Program), Views[Index], KEY_READ | KEY_WRITE, FALSE);

				Value = 1;

				if (ProgramKey == NULL ||
					RegSetValueExW(ProgramKey, IFEO_USEFILTER, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS ||
					RegSetValueExW(Key, IFEO_FILTERFULLPATH, 0, REG_SZ, (const BYTE *) Program,
								   (DWORD) ((wcslen(Program) + 1) * sizeof(WCHAR))) != ERROR_SUCCESS) {

					Success = FALSE;
				}

				if (ProgramKey != NULL) {
					RegCloseKey(ProgramKey);
				}
			}

			// The user's own now: Kex8Svc leaves it alone.
			RegDeleteValueW(Key, KEX8_IFEO_TEMPORARY);

			if (RegSetValueExW(Key, IFEO_VERIFIERDLLS, 0, REG_SZ,
					(const BYTE *) VERIFIERDLLS_VALUE,
					(DWORD) sizeof(VERIFIERDLLS_VALUE)) != ERROR_SUCCESS) {

				Success = FALSE;
			}

			Value = GLOBALFLAG_VALUE;
			if (RegSetValueExW(Key, IFEO_GLOBALFLAG, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
				Success = FALSE;
			}

			Value = VERIFIERFLAGS_VALUE;
			if (RegSetValueExW(Key, IFEO_VERIFIERFLAGS, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
				Success = FALSE;
			}

			if (Verbose) {
				Value = 1;
				if (RegSetValueExW(Key, IFEO_VERBOSE, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			} else {
				RegDeleteValueW(Key, IFEO_VERBOSE);
			}

			if (WinVerSpoof == 0) {
				RegDeleteValueW(Key, IFEO_WINVER_SPOOF);
			} else if (WinVerSpoof > 0) {
				Value = (DWORD) WinVerSpoof;
				if (RegSetValueExW(Key, IFEO_WINVER_SPOOF, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			}

			if (DisableForChild == 0) {
				RegDeleteValueW(Key, IFEO_DISABLE_FOR_CHILD);
			} else if (DisableForChild > 0) {
				Value = 1;
				if (RegSetValueExW(Key, IFEO_DISABLE_FOR_CHILD, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			}

			if (EnableD3D12 == 0 || EnableVkd3d > 0) {
				RegDeleteValueW(Key, IFEO_ENABLE_D3D12);
			} else if (EnableD3D12 > 0) {
				Value = 1;
				if (RegSetValueExW(Key, IFEO_ENABLE_D3D12, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			}

			if (EnableVulkanSync2 == 0) {
				RegDeleteValueW(Key, KEX8_IFEO_ENABLE_VULKAN_SYNC2);
			} else if (EnableVulkanSync2 > 0) {
				Value = 1;
				if (RegSetValueExW(Key, KEX8_IFEO_ENABLE_VULKAN_SYNC2, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			}

			if (EnableVkd3d == 0 || (EnableVkd3d < 0 && EnableD3D12 > 0)) {
				RegDeleteValueW(Key, KEX8_IFEO_ENABLE_VKD3D);
			} else if (EnableVkd3d > 0) {
				Value = 1;
				if (RegSetValueExW(Key, KEX8_IFEO_ENABLE_VKD3D, 0, REG_DWORD, (const BYTE *) &Value, sizeof(Value)) != ERROR_SUCCESS) {
					Success = FALSE;
				}
			}

			if (DWriteMode != NULL) {
				if (DWriteMode[0] == L'\0') {
					RegDeleteValueW(Key, IFEO_DWMODE);
				} else if (RegSetValueExW(Key, IFEO_DWMODE, 0, REG_SZ,
						(const BYTE *) DWriteMode,
						(DWORD) ((wcslen(DWriteMode) + 1) * sizeof(WCHAR))) != ERROR_SUCCESS) {

					Success = FALSE;
				}
			}
		} else {
			//
			// Only remove the verifier values when this key really belongs to
			// Kex8, so we never clobber another verifier's configuration.
			//

			WCHAR Buffer[64];

			if (ReadStringValue(Key, IFEO_VERIFIERDLLS, Buffer, ARRAYSIZE(Buffer)) &&
				_wcsicmp(Buffer, VERIFIERDLLS_VALUE) == 0) {

				RegDeleteValueW(Key, IFEO_VERIFIERDLLS);
				RegDeleteValueW(Key, IFEO_GLOBALFLAG);
				RegDeleteValueW(Key, IFEO_VERIFIERFLAGS);
			}

			RegDeleteValueW(Key, IFEO_VERBOSE);
			RegDeleteValueW(Key, IFEO_DWMODE);
			RegDeleteValueW(Key, IFEO_WINVER_SPOOF);
			RegDeleteValueW(Key, IFEO_DISABLE_TLS13);
			RegDeleteValueW(Key, IFEO_DISABLE_FOR_CHILD);
			RegDeleteValueW(Key, IFEO_ENABLE_D3D12);
			RegDeleteValueW(Key, KEX8_IFEO_ENABLE_VULKAN_SYNC2);
			RegDeleteValueW(Key, KEX8_IFEO_ENABLE_VKD3D);
		}

		RegCloseKey(Key);
	}

	return Success;
}

BOOL IfeoApplyToFile(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	LONG	DisableForChild,
	IN	LONG	EnableD3D12,
	IN	LONG	EnableVulkanSync2,
	IN	LONG	EnableVkd3d)
{
	BOOL Success = IfeoWriteEnabledState(FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d);

	return IfeoWriteEnabledState(BaseNameOf(FullPath), FALSE, FALSE, NULL, -1, -1, -1, -1, -1) && Success;
}

BOOL IfeoElevationRequired(
	VOID)
{
	HKEY Key;
	LONG Status;

	//
	// Try to open the IFEO root key for write. If we get ACCESS_DENIED we know
	// the current (filtered) token cannot write there and we need to delegate
	// to an elevated helper.
	//

	Status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, IFEO_KEY, 0, KEY_READ | KEY_WRITE, &Key);

	if (Status == ERROR_SUCCESS) {
		RegCloseKey(Key);
		return FALSE;
	}

	return (Status == ERROR_ACCESS_DENIED);
}
