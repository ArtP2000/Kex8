///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     elevate.c
//
// Abstract:
//
//     Programs which a Kex8 program starts elevated (see Kex8Elevation.h).
//
//     An elevation is about to happen in two places:
//
//       - ShellExecuteEx with the verb "runas". Every ShellExecute function of
//         shell32 goes through ShellExecuteExW, so that one is hooked when
//         shell32 is loaded. Installers made with NSIS start themselves again
//         like this (the UAC plug-in), Firefox for one.
//
//       - CreateProcess failing with ERROR_ELEVATION_REQUIRED: a program whose
//         manifest asks for administrator rights. ShellExecute tries that first
//         and then elevates; a program may do the same.
//
//     Either way the program is asked to get Kex8 from Kex8Svc before it starts.
//     A program which then is not started at all leaves an entry which the
//     service removes after a minute.
//
//     The process started elevated tells the service when it has found its
//     entry (KexElevationStarted), so that the entry is not there longer than
//     necessary.
//
//     The service is reached through its pipe, with a time limit on each step:
//     the program waits in ShellExecute for it.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define KEX_SERVICE_TIMEOUT_MS		3000
#define KEX_SERVICE_BUSY_RETRIES	50
#define KEX_SERVICE_BUSY_DELAY_MS	20
#define KEX_SHARED_SYSTEM_ROOT		((PCWSTR) (ULONG_PTR) 0x7FFE0030)	// KUSER_SHARED_DATA.NtSystemRoot

typedef BOOL (WINAPI *PSHELL_EXECUTE_EX_W) (
	IN OUT	PVOID	ExecuteInfo);

//
// The start of SHELLEXECUTEINFOW, which is all that is read.
//
typedef struct _KEX_SHELL_EXECUTE_INFO {
	ULONG	cbSize;
	ULONG	fMask;
	HANDLE	hwnd;
	PCWSTR	lpVerb;
	PCWSTR	lpFile;
	PCWSTR	lpParameters;
	PCWSTR	lpDirectory;
} KEX_SHELL_EXECUTE_INFO;

STATIC PSHELL_EXECUTE_EX_W OriginalShellExecuteExW = NULL;

STATIC ULONG KexpWideLength(
	IN	PCWSTR	String)
{
	ULONG Length = 0;

	while (String[Length] != '\0') {
		++Length;
	}

	return Length;
}

//
// Whether this process hands Kex8 on to what it starts.
//
STATIC BOOLEAN KexpPassesKex8On(
	VOID)
{
	return (KexData.Initialized &&
			KexFeature(KEX8_FEATURE_ELEVATED_CHILDREN) &&
			KexData.DisableForChild == 0 &&
			(KexData.LimitedMode == 0 || KexData.Relay));
}

//
// Appends Text to the null-terminated string in Buffer, which has room for
// BufferCch characters. Returns FALSE if it does not fit.
//
STATIC BOOLEAN KexpAppend(
	IN OUT	PWSTR	Buffer,
	IN		ULONG	BufferCch,
	IN		PCWSTR	Text,
	IN		ULONG	TextCch)
{
	ULONG Length = KexpWideLength(Buffer);

	if (TextCch >= BufferCch - Length) {
		return FALSE;
	}

	memcpy(Buffer + Length, Text, TextCch * sizeof(WCHAR));
	Buffer[Length + TextCch] = '\0';
	return TRUE;
}

STATIC BOOLEAN KexpEndsWithNoCase(
	IN	PCWSTR	String,
	IN	PCWSTR	End)
{
	ULONG Length = KexpWideLength(String);
	ULONG EndLength = KexpWideLength(End);

	return (Length >= EndLength && KexEqualNoCaseW(String + Length - EndLength, End));
}

//
// Under %SystemRoot%, but not in its Temp or Installer folder: a program of
// Windows, which does not get Kex8 from its parent either (childprep.c).
//
STATIC BOOLEAN KexpIsWindowsProgram(
	IN	PCWSTR	Path)
{
	STATIC CONST UNICODE_STRING Temp = RTL_CONSTANT_STRING(L"Temp\\");
	STATIC CONST UNICODE_STRING Installer = RTL_CONSTANT_STRING(L"Installer\\");
	UNICODE_STRING Root;
	UNICODE_STRING Full;
	UNICODE_STRING Rest;

	RtlInitUnicodeString(&Root, KEX_SHARED_SYSTEM_ROOT);
	RtlInitUnicodeString(&Full, Path);

	if (Root.Length == 0 || Full.Length <= Root.Length ||
		!RtlPrefixUnicodeString(&Root, &Full, TRUE) ||
		Full.Buffer[Root.Length / sizeof(WCHAR)] != '\\') {

		return FALSE;
	}

	Rest.Buffer = Full.Buffer + Root.Length / sizeof(WCHAR) + 1;
	Rest.Length = Full.Length - Root.Length - sizeof(WCHAR);
	Rest.MaximumLength = Rest.Length;

	return !RtlPrefixUnicodeString(&Temp, &Rest, TRUE) && !RtlPrefixUnicodeString(&Installer, &Rest, TRUE);
}

//
// Where a program named without a folder is looked for: Directory, the folder
// of this program, the current one, those of Windows and %PATH%. On the heap;
// free with RtlFreeHeap.
//
STATIC PWSTR KexpBuildSearchPath(
	IN	PCWSTR	Directory OPTIONAL)
{
	STATIC UNICODE_STRING PathName = RTL_CONSTANT_STRING(L"Path");
	UNICODE_STRING ImagePath = NtCurrentPeb()->ProcessParameters->ImagePathName;
	UNICODE_STRING Path;
	PCWSTR Root = KEX_SHARED_SYSTEM_ROOT;
	ULONG RootCch = KexpWideLength(Root);
	ULONG Cch;
	PWSTR Buffer;
	USHORT Index;

	RtlZeroMemory(&Path, sizeof(Path));
	RtlQueryEnvironmentVariable_U(NULL, &PathName, &Path);

	Cch = (Directory ? KexpWideLength(Directory) : 0) + ImagePath.Length / sizeof(WCHAR) +
		  3 * RootCch + Path.Length / sizeof(WCHAR) + 64;

	Buffer = (PWSTR) RtlAllocateHeap(RtlProcessHeap(), 0, Cch * sizeof(WCHAR));

	if (Buffer == NULL) {
		return NULL;
	}

	Buffer[0] = '\0';

	if (Directory != NULL && Directory[0] != '\0') {
		KexpAppend(Buffer, Cch, Directory, KexpWideLength(Directory));
		KexpAppend(Buffer, Cch, L";", 1);
	}

	for (Index = ImagePath.Length / sizeof(WCHAR); Index > 0; --Index) {
		if (ImagePath.Buffer[Index - 1] == '\\') {
			KexpAppend(Buffer, Cch, ImagePath.Buffer, Index - 1);
			KexpAppend(Buffer, Cch, L";", 1);
			break;
		}
	}

	KexpAppend(Buffer, Cch, L".;", 2);
	KexpAppend(Buffer, Cch, Root, RootCch);
	KexpAppend(Buffer, Cch, L"\\System32;", 10);
	KexpAppend(Buffer, Cch, Root, RootCch);
	KexpAppend(Buffer, Cch, L"\\System;", 8);
	KexpAppend(Buffer, Cch, Root, RootCch);

	if (Path.Length != 0) {
		PWSTR Rest;

		KexpAppend(Buffer, Cch, L";", 1);
		Rest = Buffer + KexpWideLength(Buffer);

		Path.Buffer = Rest;
		Path.Length = 0;
		Path.MaximumLength = (USHORT) min((Cch - (ULONG) (Rest - Buffer) - 1) * sizeof(WCHAR), 0xFFFE);

		if (NT_SUCCESS(RtlQueryEnvironmentVariable_U(NULL, &PathName, &Path))) {
			Rest[Path.Length / sizeof(WCHAR)] = '\0';
		} else {
			Rest[0] = '\0';
		}
	}

	return Buffer;
}

//
// The full path of the program File (Cch characters, which may be in quotes) as
// it is started, if it is an EXE that exists. A name without a folder is looked
// for as CreateProcess and ShellExecute do; one with a folder is relative to
// Directory, or to the current folder.
//
STATIC BOOLEAN KexpResolveProgram(
	IN	PCWSTR	File,
	IN	ULONG	Cch,
	IN	PCWSTR	Directory OPTIONAL,
	OUT	PWSTR	Buffer)
{
	WCHAR Name[KEX8_ELEVATION_PATH_CCH];
	WCHAR Combined[KEX8_ELEVATION_PATH_CCH * 2];
	CONST ULONG BufferBytes = KEX8_ELEVATION_PATH_CCH * sizeof(WCHAR);
	BOOLEAN HasFolder;
	ULONG Length;
	ULONG Index;

	Buffer[0] = '\0';

	while (Cch > 0 && *File == ' ') {
		++File;
		--Cch;
	}

	if (Cch > 0 && *File == '"') {
		++File;
		--Cch;

		for (Index = 0; Index < Cch && File[Index] != '"'; ++Index);
		Cch = Index;
	}

	while (Cch > 0 && File[Cch - 1] == ' ') {
		--Cch;
	}

	if (Cch == 0 || Cch >= ARRAYSIZE(Name)) {
		return FALSE;
	}

	HasFolder = FALSE;

	for (Index = 0; Index < Cch && Index < ARRAYSIZE(Name) - 1; ++Index) {
		Name[Index] = File[Index];

		if (File[Index] == '\\' || File[Index] == '/' || File[Index] == ':') {
			HasFolder = TRUE;
		}
	}

	Name[Index] = '\0';

	if (HasFolder) {
		BOOLEAN Absolute = (Name[0] == '\\' || Name[0] == '/' || (Cch > 1 && Name[1] == ':'));

		Combined[0] = '\0';

		if (!Absolute && Directory != NULL && Directory[0] != '\0') {
			KexpAppend(Combined, ARRAYSIZE(Combined), Directory, KexpWideLength(Directory));
			KexpAppend(Combined, ARRAYSIZE(Combined), L"\\", 1);
		}

		if (!KexpAppend(Combined, ARRAYSIZE(Combined), Name, Cch)) {
			return FALSE;
		}

		Length = RtlGetFullPathName_U(Combined, BufferBytes - 4 * sizeof(WCHAR), Buffer, NULL);

		if (Length == 0 || Length >= BufferBytes - 4 * sizeof(WCHAR)) {
			return FALSE;
		}

		// ShellExecute adds the extension of a program, as CreateProcess does.
		if (!RtlDoesFileExists_U(Buffer) && !KexpEndsWithNoCase(Buffer, L".exe")) {
			KexpAppend(Buffer, KEX8_ELEVATION_PATH_CCH, L".exe", 4);
		}
	} else {
		PWSTR SearchPath = KexpBuildSearchPath(Directory);

		if (SearchPath == NULL) {
			return FALSE;
		}

		Length = RtlDosSearchPath_U(SearchPath, Name, L".exe", BufferBytes, Buffer, NULL);
		RtlFreeHeap(RtlProcessHeap(), 0, SearchPath);

		if (Length == 0 || Length >= BufferBytes) {
			Buffer[0] = '\0';
			return FALSE;
		}
	}

	return KexpEndsWithNoCase(Buffer, L".exe") && RtlDoesFileExists_U(Buffer);
}

//
// One read or write on the pipe, within the time limit.
//
STATIC NTSTATUS KexpPipeTransfer(
	IN	HANDLE	Pipe,
	IN	HANDLE	Event,
	IN	BOOLEAN	Write,
	IN	PVOID	Buffer,
	IN	ULONG	Length)
{
	IO_STATUS_BLOCK IoStatus;
	LARGE_INTEGER Offset;
	LARGE_INTEGER Timeout;
	NTSTATUS Status;

	Offset.QuadPart = 0;
	Timeout.QuadPart = -10000LL * KEX_SERVICE_TIMEOUT_MS;
	IoStatus.Status = STATUS_PENDING;
	IoStatus.Information = 0;

	if (Write) {
		Status = NtWriteFile(Pipe, Event, NULL, NULL, &IoStatus, Buffer, Length, &Offset, NULL);
	} else {
		Status = NtReadFile(Pipe, Event, NULL, NULL, &IoStatus, Buffer, Length, &Offset, NULL);
	}

	if (Status == STATUS_PENDING) {
		if (NtWaitForSingleObject(Event, FALSE, &Timeout) != STATUS_WAIT_0) {
			IO_STATUS_BLOCK CancelStatus;

			NtCancelIoFile(Pipe, &CancelStatus);
			NtWaitForSingleObject(Event, FALSE, NULL);
			return STATUS_IO_TIMEOUT;
		}

		Status = IoStatus.Status;
	}

	if (NT_SUCCESS(Status) && IoStatus.Information != Length) {
		Status = STATUS_PIPE_BROKEN;
	}

	return Status;
}

//
// Sends Request to Kex8Svc and returns its answer, a Win32 error code.
//
STATIC NTSTATUS KexpCallService(
	IN	KEX8_ELEVATION_REQUEST	*Request,
	OUT	PULONG					Answer)
{
	UNICODE_STRING Name = RTL_CONSTANT_STRING(KEX8_ELEVATION_PIPE_NT);
	SECURITY_QUALITY_OF_SERVICE Qos;
	OBJECT_ATTRIBUTES ObjectAttributes;
	IO_STATUS_BLOCK IoStatus;
	LARGE_INTEGER Delay;
	HANDLE Pipe = NULL;
	HANDLE Event = NULL;
	NTSTATUS Status;
	ULONG Attempt;

	//
	// Whoever is behind the pipe may only identify this process, not act as
	// it: an elevated program talks to it too.
	//

	Qos.Length = sizeof(Qos);
	Qos.ImpersonationLevel = SecurityIdentification;
	Qos.ContextTrackingMode = SECURITY_STATIC_TRACKING;
	Qos.EffectiveOnly = TRUE;

	InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
	ObjectAttributes.SecurityQualityOfService = &Qos;

	for (Attempt = 0; ; ++Attempt) {
		Status = NtCreateFile(
			&Pipe,
			FILE_GENERIC_READ | FILE_GENERIC_WRITE,
			&ObjectAttributes,
			&IoStatus,
			NULL,
			0,
			0,
			FILE_OPEN,
			FILE_NON_DIRECTORY_FILE,
			NULL,
			0);

		// The one instance of the pipe is serving another program.
		if ((Status != STATUS_PIPE_NOT_AVAILABLE && Status != STATUS_INSTANCE_NOT_AVAILABLE && Status != STATUS_PIPE_BUSY) ||
			Attempt == KEX_SERVICE_BUSY_RETRIES) {

			break;
		}

		Delay.QuadPart = -10000LL * KEX_SERVICE_BUSY_DELAY_MS;
		NtDelayExecution(FALSE, &Delay);
	}

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = NtCreateEvent(&Event, EVENT_ALL_ACCESS, NULL, NotificationEvent, FALSE);

	if (NT_SUCCESS(Status)) {
		Status = KexpPipeTransfer(Pipe, Event, TRUE, Request, sizeof(*Request));
	}

	if (NT_SUCCESS(Status)) {
		Status = KexpPipeTransfer(Pipe, Event, FALSE, Answer, sizeof(*Answer));
	}

	if (Event != NULL) {
		NtClose(Event);
	}

	NtClose(Pipe);
	return Status;
}

STATIC VOID KexpRequestKex8For(
	IN	PCWSTR	Path)
{
	KEX8_ELEVATION_REQUEST Request;
	KEX8_INHERITED Inherited;
	NTSTATUS Status;
	ULONG Answer;
	ULONG Length;

	Length = KexpWideLength(Path);

	if (Length == 0 || Length >= ARRAYSIZE(Request.Path) || KexpIsWindowsProgram(Path)) {
		return;
	}

	KexBuildInheritance(&Inherited);
	RtlZeroMemory(&Request, sizeof(Request));

	Request.Magic = KEX8_ELEVATION_MAGIC;
	Request.Version = KEX8_ELEVATION_VERSION;
	Request.Command = KEX8_ELEVATION_REGISTER;
	Request.WinVerSpoof = Inherited.WinVerSpoof;
	Request.Verbose = Inherited.Verbose;
	Request.DisableTls13 = Inherited.DisableTls13;
	Request.EnableD3D12 = Inherited.EnableD3D12;
	Request.DWriteMode = Inherited.DWriteMode;
	memcpy(Request.Path, Path, (Length + 1) * sizeof(WCHAR));

	Answer = ERROR_GEN_FAILURE;
	Status = KexpCallService(&Request, &Answer);

	if (!NT_SUCCESS(Status)) {
		KexLog("Kex8Svc could not be reached (0x%08lx): %ws, started elevated, runs without Kex8\n", Status, Path);
	} else if (Answer == ERROR_SUCCESS) {
		KexLog("Started elevated, gets Kex8 through Kex8Svc: %ws\n", Path);
	} else if (Answer == ERROR_ALREADY_EXISTS) {
		KexLogVerbose("Started elevated, has an entry of its own: %ws\n", Path);
	} else {
		KexLog("Kex8Svc refused Kex8 for %ws, started elevated (%lu)\n", Path, Answer);
	}
}

STATIC BOOL WINAPI Ext_ShellExecuteExW(
	IN OUT	PVOID	ExecuteInfo)
{
	KEX_SHELL_EXECUTE_INFO *Info = (KEX_SHELL_EXECUTE_INFO *) ExecuteInfo;

	if (Info != NULL &&
		Info->cbSize >= sizeof(KEX_SHELL_EXECUTE_INFO) &&
		Info->lpVerb != NULL &&
		Info->lpFile != NULL &&
		KexEqualNoCaseW(Info->lpVerb, L"runas") &&
		KexpPassesKex8On()) {

		WCHAR Path[KEX8_ELEVATION_PATH_CCH];
		ULONG Error = RtlGetLastWin32Error();

		if (KexpResolveProgram(Info->lpFile, KexpWideLength(Info->lpFile), Info->lpDirectory, Path)) {
			KexpRequestKex8For(Path);
		}

		RtlSetLastWin32Error(Error);
	}

	return OriginalShellExecuteExW(ExecuteInfo);
}

//
// CreateProcess failed with ERROR_ELEVATION_REQUIRED (propagte.c).
//
VOID KexElevationRequired(
	IN	PCWSTR	ApplicationName OPTIONAL,
	IN	PCWSTR	CommandLine OPTIONAL)
{
	WCHAR Path[KEX8_ELEVATION_PATH_CCH];
	BOOLEAN Resolved;

	if (!KexpPassesKex8On()) {
		return;
	}

	if (ApplicationName != NULL) {
		// Relative to the current folder, never searched for.
		ULONG Length = RtlGetFullPathName_U(ApplicationName, sizeof(Path), Path, NULL);

		Resolved = (Length != 0 && Length < sizeof(Path) && RtlDoesFileExists_U(Path) && KexpEndsWithNoCase(Path, L".exe"));
	} else if (CommandLine != NULL) {
		ULONG Cch;

		// The program is the first word, or what is in quotes.
		while (*CommandLine == ' ' || *CommandLine == '\t') {
			++CommandLine;
		}

		if (*CommandLine == '"') {
			for (Cch = 1; CommandLine[Cch] != '\0' && CommandLine[Cch] != '"'; ++Cch);

			if (CommandLine[Cch] == '"') {
				++Cch;
			}
		} else {
			for (Cch = 0; CommandLine[Cch] != '\0' && CommandLine[Cch] != ' ' && CommandLine[Cch] != '\t'; ++Cch);
		}

		Resolved = KexpResolveProgram(CommandLine, Cch, NULL, Path);
	} else {
		Resolved = FALSE;
	}

	if (Resolved) {
		KexpRequestKex8For(Path);
	}
}

//
// In the process started elevated, with an entry from Kex8Svc: it is no longer
// needed.
//
VOID KexElevationStarted(
	VOID)
{
	PUNICODE_STRING ImagePath = &NtCurrentPeb()->ProcessParameters->ImagePathName;
	KEX8_ELEVATION_REQUEST Request;
	ULONG Answer;
	NTSTATUS Status;

	if (KexData.TemporaryEntry == 0 || ImagePath->Length >= sizeof(Request.Path)) {
		return;
	}

	KexLog("Kex8 came from the program which started this one elevated\n");

	RtlZeroMemory(&Request, sizeof(Request));
	Request.Magic = KEX8_ELEVATION_MAGIC;
	Request.Version = KEX8_ELEVATION_VERSION;
	Request.Command = KEX8_ELEVATION_CONSUMED;
	memcpy(Request.Path, ImagePath->Buffer, ImagePath->Length);

	Status = KexpCallService(&Request, &Answer);

	if (!NT_SUCCESS(Status)) {
		KexLogVerbose("Could not tell Kex8Svc that the entry has been used (0x%08lx)\n", Status);
	}
}

//
// shell32 has been mapped: hook ShellExecuteExW before anything can call it.
//
VOID KexElevationOnDllLoaded(
	IN	PVOID				DllBase,
	IN	PCUNICODE_STRING	BaseDllName)
{
	STATIC CONST UNICODE_STRING Shell32 = RTL_CONSTANT_STRING(L"shell32.dll");
	ANSI_STRING FunctionName = RTL_CONSTANT_STRING("ShellExecuteExW");
	NTSTATUS Status;
	PVOID Function;

#ifdef _M_X64
	// mov [rsp+8], rbx / mov [rsp+10h], rbp / mov [rsp+18h], rsi
	STATIC CONST BYTE Prologue[] = {
		0x48, 0x89, 0x5C, 0x24, 0x08,
		0x48, 0x89, 0x6C, 0x24, 0x10,
		0x48, 0x89, 0x74, 0x24, 0x18
	};
#else
	// mov edi, edi (the hot-patch form)
	STATIC CONST BYTE Prologue[] = { 0x8B, 0xFF };
#endif

	if (OriginalShellExecuteExW != NULL ||
		!RtlEqualUnicodeString(BaseDllName, &Shell32, TRUE) ||
		!KexpPassesKex8On()) {

		return;
	}

	Status = LdrGetProcedureAddress(DllBase, &FunctionName, 0, &Function);

	if (NT_SUCCESS(Status)) {
		Status = KexHkHookFunction(Function, (PVOID) Ext_ShellExecuteExW, Prologue, sizeof(Prologue),
								   (PVOID *) &OriginalShellExecuteExW);
	}

	if (!NT_SUCCESS(Status)) {
		OriginalShellExecuteExW = NULL;
		KexLog("Could not hook ShellExecuteExW (0x%08lx): programs started with \"Run as administrator\" "
			   "from here do not get Kex8\n", Status);
	}
}
