///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     elevate.c
//
// Abstract:
//
//     The temporary IFEO entries for programs which a Kex8 program starts
//     elevated (see Kex8Elevation.h and KxDll\elevate.c).
//
//     The entry is the one Kex8Cfg makes for a file (Common\IfeoConfig.c):
//
//       ...\<program.exe>                UseFilter       1
//       ...\<program.exe>\Kex8-<hash>    FilterFullPath  the file
//                                        VerifierDlls, GlobalFlag, VerifierFlags,
//                                        the settings, KEX_Temporary = 1
//
//     with the same name of the subkey, so that Kex8Cfg turns a temporary entry
//     into a lasting one if the user enables the file meanwhile (it then removes
//     KEX_Temporary, and this file leaves the entry alone).
//
//     What a request may do is narrow: the EXE must exist, lie outside the
//     Windows folder (its Temp and Installer folders aside) and have no entry
//     of its own; the values written are those of Kex8 only, each checked. The
//     client must have KxDll loaded. The pipe takes no clients from other PCs
//     and none below medium integrity.
//
//     One thread serves the pipe, one client at a time, and also removes the
//     entries which have outlived KEX8_ELEVATION_LIFETIME_MS. Only it touches
//     the table and the entries, apart from the cleanup when the service starts
//     and stops, when the thread is not running.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <sddl.h>
#include <Psapi.h>
#include <Kex8.h>
#include <Kex8Elevation.h>

#define STATIC static

#define IFEO_KEY				L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options"
#define IFEO_ENTRY_PREFIX		L"Kex8-"
#define IFEO_ENTRY_PREFIX_CCH	5
#define KEX_KEY_CCH				(ARRAYSIZE(IFEO_KEY) + MAX_PATH + 32)
#define KEX_MAX_ENTRIES			32
#define KEX_IO_TIMEOUT_MS		3000
#define KEX_SWEEP_INTERVAL_MS	1000
#define KEX_MAX_MODULES			1024

typedef struct _KEX_TEMPORARY_ENTRY {
	BOOL		InUse;
	ULONG		Group;					// the entries of one request
	ULONGLONG	Expiry;					// GetTickCount64
	WCHAR		Path[KEX8_ELEVATION_PATH_CCH];
} KEX_TEMPORARY_ENTRY;

STATIC KEX_TEMPORARY_ENTRY g_Entries[KEX_MAX_ENTRIES];
STATIC ULONG g_NextGroup = 1;
STATIC HANDLE g_Thread = NULL;
STATIC HANDLE g_Stop = NULL;

STATIC CONST REGSAM g_Views[2] = { KEY_WOW64_64KEY, KEY_WOW64_32KEY };

//
// Little string helpers: this program has no C runtime.
//

STATIC ULONG WideLength(
	IN	PCWSTR	String)
{
	ULONG Length = 0;

	while (String[Length] != L'\0') {
		++Length;
	}

	return Length;
}

STATIC BOOL Append(
	IN OUT	PWSTR	Buffer,
	IN		ULONG	BufferCch,
	IN		PCWSTR	Text)
{
	ULONG Length = WideLength(Buffer);
	ULONG TextLength = WideLength(Text);

	if (TextLength >= BufferCch - Length) {
		return FALSE;
	}

	CopyMemory(Buffer + Length, Text, (TextLength + 1) * sizeof(WCHAR));
	return TRUE;
}

STATIC BOOL EqualNoCase(
	IN	PCWSTR	First,
	IN	PCWSTR	Second)
{
	return CompareStringOrdinal(First, -1, Second, -1, TRUE) == CSTR_EQUAL;
}

STATIC BOOL StartsWithNoCase(
	IN	PCWSTR	String,
	IN	PCWSTR	Prefix)
{
	ULONG Length = WideLength(Prefix);

	return WideLength(String) >= Length &&
		   CompareStringOrdinal(String, (int) Length, Prefix, (int) Length, TRUE) == CSTR_EQUAL;
}

STATIC BOOL EndsWithNoCase(
	IN	PCWSTR	String,
	IN	PCWSTR	End)
{
	ULONG Length = WideLength(String);
	ULONG EndLength = WideLength(End);

	return Length >= EndLength && EqualNoCase(String + Length - EndLength, End);
}

STATIC PCWSTR BaseNameOf(
	IN	PCWSTR	Path)
{
	PCWSTR Base = Path;

	for (; *Path != L'\0'; ++Path) {
		if (*Path == L'\\') {
			Base = Path + 1;
		}
	}

	return Base;
}

//
// The name of the subkey of a file, as FormatPathEntryName in IfeoConfig.c.
//
STATIC VOID FormatEntryName(
	IN	PCWSTR	Path,
	OUT	PWSTR	Buffer)
{
	ULONG Hash = 2166136261UL;
	ULONG Index;

	for (; *Path != L'\0'; ++Path) {
		WCHAR Upper = *Path;

		CharUpperBuffW(&Upper, 1);
		Hash = (Hash ^ Upper) * 16777619UL;
	}

	CopyMemory(Buffer, IFEO_ENTRY_PREFIX, IFEO_ENTRY_PREFIX_CCH * sizeof(WCHAR));

	for (Index = 0; Index < 8; ++Index) {
		Buffer[IFEO_ENTRY_PREFIX_CCH + Index] = L"0123456789ABCDEF"[(Hash >> (28 - Index * 4)) & 15];
	}

	Buffer[IFEO_ENTRY_PREFIX_CCH + 8] = L'\0';
}

STATIC BOOL ProgramKeyName(
	IN	PCWSTR	Path,
	OUT	PWSTR	Buffer)
{
	Buffer[0] = L'\0';
	return Append(Buffer, KEX_KEY_CCH, IFEO_KEY L"\\") && Append(Buffer, KEX_KEY_CCH, BaseNameOf(Path));
}

STATIC BOOL ReadDword(
	IN	HKEY	Key,
	IN	PCWSTR	Name,
	OUT	DWORD	*Value)
{
	DWORD Type = 0;
	DWORD Size = sizeof(*Value);

	return RegQueryValueExW(Key, Name, NULL, &Type, (LPBYTE) Value, &Size) == ERROR_SUCCESS && Type == REG_DWORD;
}

STATIC BOOL HasKxDll(
	IN	HKEY	Key)
{
	WCHAR Value[16];
	DWORD Type = 0;
	DWORD Size = sizeof(Value) - sizeof(WCHAR);

	ZeroMemory(Value, sizeof(Value));

	return RegQueryValueExW(Key, L"VerifierDlls", NULL, &Type, (LPBYTE) Value, &Size) == ERROR_SUCCESS &&
		   Type == REG_SZ && EqualNoCase(Value, L"kxdll.dll");
}

//
// Whether the file has Kex8 from an entry which is not one of ours: an entry of
// the file itself, or of its name, as older versions made them.
//
STATIC BOOL HasEntryOfItsOwn(
	IN	PCWSTR	Path)
{
	WCHAR KeyName[KEX_KEY_CCH];
	WCHAR Entry[32];
	ULONG View;

	if (!ProgramKeyName(Path, KeyName)) {
		return FALSE;
	}

	FormatEntryName(Path, Entry);

	for (View = 0; View < ARRAYSIZE(g_Views); ++View) {
		HKEY ProgramKey;
		HKEY EntryKey;
		DWORD Temporary;
		BOOL Own = FALSE;

		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, KEY_READ | g_Views[View], &ProgramKey) != ERROR_SUCCESS) {
			continue;
		}

		if (HasKxDll(ProgramKey)) {
			Own = TRUE;
		} else if (RegOpenKeyExW(ProgramKey, Entry, 0, KEY_READ, &EntryKey) == ERROR_SUCCESS) {
			Own = HasKxDll(EntryKey) && !(ReadDword(EntryKey, KEX8_IFEO_TEMPORARY, &Temporary) && Temporary != 0);
			RegCloseKey(EntryKey);
		}

		RegCloseKey(ProgramKey);

		if (Own) {
			return TRUE;
		}
	}

	return FALSE;
}

STATIC BOOL SetDword(
	IN	HKEY	Key,
	IN	PCWSTR	Name,
	IN	DWORD	Value)
{
	return RegSetValueExW(Key, Name, 0, REG_DWORD, (CONST BYTE *) &Value, sizeof(Value)) == ERROR_SUCCESS;
}

STATIC BOOL SetString(
	IN	HKEY	Key,
	IN	PCWSTR	Name,
	IN	PCWSTR	Value)
{
	return RegSetValueExW(Key, Name, 0, REG_SZ, (CONST BYTE *) Value, (WideLength(Value) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}

STATIC DWORD WriteTemporaryEntry(
	IN	PCWSTR							Path,
	IN	CONST KEX8_ELEVATION_REQUEST	*Request)
{
	STATIC CONST PCWSTR DWriteModes[] = { NULL, L"auto", L"native", L"core" };
	WCHAR KeyName[KEX_KEY_CCH];
	WCHAR Entry[32];
	ULONG View;

	if (!ProgramKeyName(Path, KeyName)) {
		return ERROR_FILENAME_EXCED_RANGE;
	}

	FormatEntryName(Path, Entry);

	for (View = 0; View < ARRAYSIZE(g_Views); ++View) {
		HKEY ProgramKey;
		HKEY EntryKey;
		LONG Status;
		BOOL Success;

		Status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, NULL, 0, KEY_READ | KEY_WRITE | g_Views[View], NULL, &ProgramKey, NULL);

		if (Status != ERROR_SUCCESS) {
			return (DWORD) Status;
		}

		Status = RegCreateKeyExW(ProgramKey, Entry, 0, NULL, 0, KEY_READ | KEY_WRITE | g_Views[View], NULL, &EntryKey, NULL);

		if (Status != ERROR_SUCCESS) {
			RegCloseKey(ProgramKey);
			return (DWORD) Status;
		}

		// The marker first: an entry which is cut short is still known as ours.
		Success = SetDword(EntryKey, KEX8_IFEO_TEMPORARY, 1) &&
				  SetString(EntryKey, L"FilterFullPath", Path) &&
				  SetString(EntryKey, L"VerifierDlls", L"kxdll.dll") &&
				  SetDword(EntryKey, L"GlobalFlag", 0x100) &&
				  SetDword(EntryKey, L"VerifierFlags", 0x80000000) &&
				  (Request->Verbose == 0 || SetDword(EntryKey, KEX8_IFEO_VERBOSE, 1)) &&
				  (Request->WinVerSpoof == 0 || SetDword(EntryKey, KEX8_IFEO_WINVER_SPOOF, Request->WinVerSpoof)) &&
				  (Request->DisableTls13 == 0 || SetDword(EntryKey, KEX8_IFEO_DISABLE_TLS13, 1)) &&
				  (Request->EnableD3D12 == 0 || SetDword(EntryKey, KEX8_IFEO_ENABLE_D3D12, 1)) &&
				  (Request->DWriteMode == 0 || SetString(EntryKey, L"KEX_DWriteMode", DWriteModes[Request->DWriteMode])) &&
				  SetDword(ProgramKey, L"UseFilter", 1);

		RegCloseKey(EntryKey);
		RegCloseKey(ProgramKey);

		if (!Success) {
			return ERROR_CANTWRITE;
		}
	}

	return ERROR_SUCCESS;
}

//
// Removes the temporary entry of a file, and what only it needed, as
// DeletePathEntry in IfeoConfig.c. An entry without the marker is left alone.
//
STATIC VOID DeleteTemporaryEntry(
	IN	PCWSTR	Path)
{
	WCHAR KeyName[KEX_KEY_CCH];
	WCHAR Entry[32];
	ULONG View;

	if (!ProgramKeyName(Path, KeyName)) {
		return;
	}

	FormatEntryName(Path, Entry);

	for (View = 0; View < ARRAYSIZE(g_Views); ++View) {
		HKEY ProgramKey;
		HKEY EntryKey;
		DWORD Temporary = 0;
		DWORD SubKeys = 1;
		DWORD Values = 1;

		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, KEY_READ | KEY_WRITE | g_Views[View], &ProgramKey) != ERROR_SUCCESS) {
			continue;
		}

		if (RegOpenKeyExW(ProgramKey, Entry, 0, KEY_READ | g_Views[View], &EntryKey) == ERROR_SUCCESS) {
			ReadDword(EntryKey, KEX8_IFEO_TEMPORARY, &Temporary);
			RegCloseKey(EntryKey);

			if (Temporary != 0) {
				RegDeleteKeyExW(ProgramKey, Entry, g_Views[View], 0);
			}
		}

		if (RegQueryInfoKeyW(ProgramKey, NULL, NULL, NULL, &SubKeys, NULL, NULL, NULL, NULL, NULL, NULL, NULL) == ERROR_SUCCESS &&
			SubKeys == 0) {

			RegDeleteValueW(ProgramKey, L"UseFilter");
			RegQueryInfoKeyW(ProgramKey, NULL, NULL, NULL, NULL, NULL, NULL, &Values, NULL, NULL, NULL, NULL);
		}

		RegCloseKey(ProgramKey);

		if (SubKeys == 0 && Values == 0) {
			RegDeleteKeyExW(HKEY_LOCAL_MACHINE, KeyName, g_Views[View], 0);
		}
	}
}

//
// One pass over the IFEO key. Returns TRUE if it removed something: the keys
// after it have moved up, and one of them may have been skipped.
//
STATIC BOOL DeleteTemporaryEntriesPass(
	VOID)
{
	BOOL Deleted = FALSE;
	ULONG View;

	for (View = 0; View < ARRAYSIZE(g_Views); ++View) {
		HKEY Root;
		DWORD Index;

		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, IFEO_KEY, 0, KEY_READ | g_Views[View], &Root) != ERROR_SUCCESS) {
			continue;
		}

		for (Index = 0; ; ++Index) {
			WCHAR Program[MAX_PATH];
			DWORD ProgramCch = ARRAYSIZE(Program);
			HKEY ProgramKey;
			DWORD SubIndex;
			LONG Status;

			Status = RegEnumKeyExW(Root, Index, Program, &ProgramCch, NULL, NULL, NULL, NULL);

			if (Status == ERROR_MORE_DATA) {
				continue;
			}

			if (Status != ERROR_SUCCESS) {
				break;
			}

			if (RegOpenKeyExW(Root, Program, 0, KEY_READ, &ProgramKey) != ERROR_SUCCESS) {
				continue;
			}

			for (SubIndex = 0; ; ++SubIndex) {
				WCHAR Entry[64];
				DWORD EntryCch = ARRAYSIZE(Entry);
				WCHAR Path[KEX8_ELEVATION_PATH_CCH];
				DWORD PathSize = sizeof(Path) - sizeof(WCHAR);
				DWORD Type = 0;
				DWORD Temporary = 0;
				HKEY EntryKey;

				Status = RegEnumKeyExW(ProgramKey, SubIndex, Entry, &EntryCch, NULL, NULL, NULL, NULL);

				if (Status == ERROR_MORE_DATA) {
					continue;
				}

				if (Status != ERROR_SUCCESS) {
					break;
				}

				if (!StartsWithNoCase(Entry, IFEO_ENTRY_PREFIX) ||
					RegOpenKeyExW(ProgramKey, Entry, 0, KEY_READ, &EntryKey) != ERROR_SUCCESS) {

					continue;
				}

				ZeroMemory(Path, sizeof(Path));

				if (ReadDword(EntryKey, KEX8_IFEO_TEMPORARY, &Temporary) && Temporary != 0 &&
					RegQueryValueExW(EntryKey, L"FilterFullPath", NULL, &Type, (LPBYTE) Path, &PathSize) == ERROR_SUCCESS &&
					Type == REG_SZ) {

					RegCloseKey(EntryKey);
					DeleteTemporaryEntry(Path);
					Deleted = TRUE;
					break;
				}

				RegCloseKey(EntryKey);
			}

			RegCloseKey(ProgramKey);
		}

		RegCloseKey(Root);
	}

	return Deleted;
}

//
// Every temporary entry, whoever left it: at the start and end of the service.
//
STATIC VOID DeleteAllTemporaryEntries(
	VOID)
{
	ULONG Pass;

	for (Pass = 0; Pass < 64 && DeleteTemporaryEntriesPass(); ++Pass);
}

//
// Whether the process has KxDll loaded: only Kex8 programs ask.
//
STATIC BOOL ClientHasKex8(
	IN	ULONG	ProcessId)
{
	HANDLE Process;
	HMODULE *Modules;
	DWORD Needed = 0;
	DWORD Index;
	BOOL Found = FALSE;

	Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, ProcessId);

	if (Process == NULL) {
		return FALSE;
	}

	Modules = (HMODULE *) HeapAlloc(GetProcessHeap(), 0, KEX_MAX_MODULES * sizeof(HMODULE));

	if (Modules != NULL && K32EnumProcessModulesEx(Process, Modules, KEX_MAX_MODULES * sizeof(HMODULE), &Needed, LIST_MODULES_ALL)) {
		for (Index = 0; Index < min(Needed / sizeof(HMODULE), KEX_MAX_MODULES) && !Found; ++Index) {
			WCHAR Name[MAX_PATH];

			if (K32GetModuleBaseNameW(Process, Modules[Index], Name, ARRAYSIZE(Name)) && EqualNoCase(Name, L"kxdll.dll")) {
				Found = TRUE;
			}
		}
	}

	if (Modules != NULL) {
		HeapFree(GetProcessHeap(), 0, Modules);
	}

	CloseHandle(Process);
	return Found;
}

//
// An EXE which exists, by its full path on a drive, outside the Windows folder
// (its Temp and Installer folders aside).
//
STATIC BOOL IsAcceptableProgram(
	IN	PCWSTR	Path)
{
	WCHAR Full[KEX8_ELEVATION_PATH_CCH];
	WCHAR Windows[MAX_PATH];
	WCHAR Allowed[MAX_PATH + 16];
	DWORD Attributes;
	ULONG Length;

	if (WideLength(Path) < 8 || Path[1] != L':' || Path[2] != L'\\' || !EndsWithNoCase(Path, L".exe")) {
		return FALSE;
	}

	// Nothing like "..\" in it.
	Length = GetFullPathNameW(Path, ARRAYSIZE(Full), Full, NULL);

	if (Length == 0 || Length >= ARRAYSIZE(Full) || !EqualNoCase(Full, Path)) {
		return FALSE;
	}

	Attributes = GetFileAttributesW(Path);

	if (Attributes == INVALID_FILE_ATTRIBUTES || (Attributes & FILE_ATTRIBUTE_DIRECTORY)) {
		return FALSE;
	}

	Length = GetWindowsDirectoryW(Windows, ARRAYSIZE(Windows));

	if (Length == 0 || Length >= ARRAYSIZE(Windows) || !Append(Windows, ARRAYSIZE(Windows), L"\\")) {
		return FALSE;
	}

	if (!StartsWithNoCase(Path, Windows)) {
		return TRUE;
	}

	Allowed[0] = L'\0';
	Append(Allowed, ARRAYSIZE(Allowed), Windows);
	Append(Allowed, ARRAYSIZE(Allowed), L"Temp\\");

	if (StartsWithNoCase(Path, Allowed)) {
		return TRUE;
	}

	Allowed[0] = L'\0';
	Append(Allowed, ARRAYSIZE(Allowed), Windows);
	Append(Allowed, ARRAYSIZE(Allowed), L"Installer\\");

	return StartsWithNoCase(Path, Allowed);
}

STATIC VOID ForgetGroup(
	IN	ULONG	Group)
{
	ULONG Index;

	for (Index = 0; Index < KEX_MAX_ENTRIES; ++Index) {
		if (g_Entries[Index].InUse && g_Entries[Index].Group == Group) {
			DeleteTemporaryEntry(g_Entries[Index].Path);
			g_Entries[Index].InUse = FALSE;
		}
	}
}

STATIC VOID SweepExpired(
	VOID)
{
	ULONGLONG Now = GetTickCount64();
	ULONG Index;

	for (Index = 0; Index < KEX_MAX_ENTRIES; ++Index) {
		if (g_Entries[Index].InUse && Now >= g_Entries[Index].Expiry) {
			ForgetGroup(g_Entries[Index].Group);
		}
	}
}

//
// One path of a request. An entry for it which is still there gets the new
// settings and lifetime.
//
STATIC DWORD AddEntry(
	IN	PCWSTR							Path,
	IN	ULONG							Group,
	IN	CONST KEX8_ELEVATION_REQUEST	*Request)
{
	KEX_TEMPORARY_ENTRY *Free = NULL;
	ULONG Index;
	DWORD Error;

	for (Index = 0; Index < KEX_MAX_ENTRIES; ++Index) {
		if (g_Entries[Index].InUse && EqualNoCase(g_Entries[Index].Path, Path)) {
			Free = &g_Entries[Index];
			break;
		}

		if (!g_Entries[Index].InUse && Free == NULL) {
			Free = &g_Entries[Index];
		}
	}

	if (Free == NULL) {
		return ERROR_TOO_MANY_OPEN_FILES;
	}

	Error = WriteTemporaryEntry(Path, Request);

	if (Error != ERROR_SUCCESS) {
		DeleteTemporaryEntry(Path);
		return Error;
	}

	CopyMemory(Free->Path, Path, (WideLength(Path) + 1) * sizeof(WCHAR));
	Free->Group = Group;
	Free->Expiry = GetTickCount64() + KEX8_ELEVATION_LIFETIME_MS;
	Free->InUse = TRUE;
	return ERROR_SUCCESS;
}

STATIC DWORD HandleRequest(
	IN	KEX8_ELEVATION_REQUEST	*Request,
	IN	ULONG					ClientProcessId)
{
	ULONG Index;

	if (Request->Magic != KEX8_ELEVATION_MAGIC || Request->Version != KEX8_ELEVATION_VERSION) {
		return ERROR_INVALID_PARAMETER;
	}

	Request->Path[ARRAYSIZE(Request->Path) - 1] = L'\0';

	if (!ClientHasKex8(ClientProcessId)) {
		return ERROR_ACCESS_DENIED;
	}

	if (Request->Command == KEX8_ELEVATION_CONSUMED) {
		for (Index = 0; Index < KEX_MAX_ENTRIES; ++Index) {
			if (g_Entries[Index].InUse && EqualNoCase(g_Entries[Index].Path, Request->Path)) {
				ForgetGroup(g_Entries[Index].Group);
			}
		}

		return ERROR_SUCCESS;
	}

	if (Request->Command != KEX8_ELEVATION_REGISTER ||
		Request->WinVerSpoof > KEX8_WINVER_11 ||
		Request->Verbose > 1 ||
		Request->DisableTls13 > 1 ||
		Request->EnableD3D12 > 1 ||
		Request->DWriteMode > 3 ||
		!IsAcceptableProgram(Request->Path)) {

		return ERROR_INVALID_PARAMETER;
	}

	if (HasEntryOfItsOwn(Request->Path)) {
		return ERROR_ALREADY_EXISTS;
	}

	{
		WCHAR LongPath[KEX8_ELEVATION_PATH_CCH];
		ULONG Group = g_NextGroup++;
		DWORD Error;
		ULONG Length;

		Error = AddEntry(Request->Path, Group, Request);

		// The elevated process gets the path the way the shell wrote it, which
		// may be the short form of a folder (C:\Users\USER~1\...).
		Length = GetLongPathNameW(Request->Path, LongPath, ARRAYSIZE(LongPath));

		if (Error == ERROR_SUCCESS && Length != 0 && Length < ARRAYSIZE(LongPath) &&
			!EqualNoCase(LongPath, Request->Path) && !HasEntryOfItsOwn(LongPath)) {

			Error = AddEntry(LongPath, Group, Request);
		}

		if (Error != ERROR_SUCCESS) {
			ForgetGroup(Group);
		}

		return Error;
	}
}

//
// Waits for an overlapped operation, the end of the service or the time limit.
//
STATIC BOOL WaitForIo(
	IN	HANDLE			Pipe,
	IN	OVERLAPPED		*Overlapped,
	IN	BOOL			Started,
	OUT	DWORD			*Transferred)
{
	HANDLE Handles[2];

	if (!Started && GetLastError() != ERROR_IO_PENDING) {
		return FALSE;
	}

	Handles[0] = Overlapped->hEvent;
	Handles[1] = g_Stop;

	if (WaitForMultipleObjects(2, Handles, FALSE, KEX_IO_TIMEOUT_MS) != WAIT_OBJECT_0) {
		CancelIo(Pipe);
		GetOverlappedResult(Pipe, Overlapped, Transferred, TRUE);
		return FALSE;
	}

	return GetOverlappedResult(Pipe, Overlapped, Transferred, FALSE);
}

STATIC VOID ServeClient(
	IN	HANDLE	Pipe,
	IN	HANDLE	Event)
{
	KEX8_ELEVATION_REQUEST Request;
	OVERLAPPED Overlapped;
	ULONG ClientProcessId = 0;
	DWORD Transferred;
	DWORD Received = 0;
	DWORD Answer;
	BYTE Rest;

	while (Received < sizeof(Request)) {
		ZeroMemory(&Overlapped, sizeof(Overlapped));
		Overlapped.hEvent = Event;

		if (!WaitForIo(Pipe, &Overlapped,
					   ReadFile(Pipe, (PBYTE) &Request + Received, sizeof(Request) - Received, NULL, &Overlapped),
					   &Transferred) || Transferred == 0) {

			return;
		}

		Received += Transferred;
	}

	if (!GetNamedPipeClientProcessId(Pipe, &ClientProcessId)) {
		return;
	}

	Answer = HandleRequest(&Request, ClientProcessId);

	ZeroMemory(&Overlapped, sizeof(Overlapped));
	Overlapped.hEvent = Event;

	if (!WaitForIo(Pipe, &Overlapped, WriteFile(Pipe, &Answer, sizeof(Answer), NULL, &Overlapped), &Transferred)) {
		return;
	}

	// Disconnecting throws away what the client has not read: wait for it to close.
	ZeroMemory(&Overlapped, sizeof(Overlapped));
	Overlapped.hEvent = Event;
	WaitForIo(Pipe, &Overlapped, ReadFile(Pipe, &Rest, sizeof(Rest), NULL, &Overlapped), &Transferred);
}

STATIC DWORD WINAPI PipeThread(
	IN	LPVOID	Parameter)
{
	PSECURITY_DESCRIPTOR Descriptor = NULL;
	SECURITY_ATTRIBUTES Attributes;
	HANDLE Pipe;
	HANDLE Event;

	UNREFERENCED_PARAMETER(Parameter);

	//
	// SYSTEM and administrators, and any user who is logged on for reading and
	// writing. Without a label of its own the pipe has medium integrity, so the
	// sandboxed processes of browsers and the like cannot write to it.
	//

	if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
			L"D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;AU)", SDDL_REVISION_1, &Descriptor, NULL)) {

		return 1;
	}

	Attributes.nLength = sizeof(Attributes);
	Attributes.lpSecurityDescriptor = Descriptor;
	Attributes.bInheritHandle = FALSE;

	// One instance, which stays: no other program can take the name meanwhile.
	Pipe = CreateNamedPipeW(
		KEX8_ELEVATION_PIPE_WIN32,
		PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
		1,
		sizeof(DWORD),
		sizeof(KEX8_ELEVATION_REQUEST),
		0,
		&Attributes);

	LocalFree(Descriptor);

	if (Pipe == INVALID_HANDLE_VALUE) {
		return 1;
	}

	Event = CreateEventW(NULL, TRUE, FALSE, NULL);

	while (Event != NULL) {
		OVERLAPPED Overlapped;
		HANDLE Handles[2];
		BOOL Connected;
		DWORD Wait;

		ZeroMemory(&Overlapped, sizeof(Overlapped));
		Overlapped.hEvent = Event;
		ResetEvent(Event);

		Connected = ConnectNamedPipe(Pipe, &Overlapped);

		if (!Connected && GetLastError() == ERROR_PIPE_CONNECTED) {
			Connected = TRUE;
		} else if (!Connected && GetLastError() == ERROR_IO_PENDING) {
			Handles[0] = Event;
			Handles[1] = g_Stop;

			for (;;) {
				Wait = WaitForMultipleObjects(2, Handles, FALSE, KEX_SWEEP_INTERVAL_MS);

				if (Wait != WAIT_TIMEOUT) {
					break;
				}

				SweepExpired();
			}

			if (Wait != WAIT_OBJECT_0) {
				DWORD Ignored;

				CancelIo(Pipe);
				GetOverlappedResult(Pipe, &Overlapped, &Ignored, TRUE);
				break;
			}

			Connected = TRUE;
		}

		if (Connected) {
			ServeClient(Pipe, Event);
		}

		DisconnectNamedPipe(Pipe);
		SweepExpired();

		if (WaitForSingleObject(g_Stop, 0) == WAIT_OBJECT_0) {
			break;
		}

		if (!Connected) {
			// Something is wrong with the pipe: do not spin.
			Sleep(KEX_SWEEP_INTERVAL_MS);
		}
	}

	if (Event != NULL) {
		CloseHandle(Event);
	}

	CloseHandle(Pipe);
	return 0;
}

VOID KexSvcStartElevation(
	IN	HANDLE	StopEvent)
{
	g_Stop = StopEvent;
	DeleteAllTemporaryEntries();
	g_Thread = CreateThread(NULL, 0, PipeThread, NULL, 0, NULL);
}

VOID KexSvcStopElevation(
	VOID)
{
	if (g_Thread != NULL) {
		WaitForSingleObject(g_Thread, INFINITE);
		CloseHandle(g_Thread);
		g_Thread = NULL;
	}

	DeleteAllTemporaryEntries();
}
