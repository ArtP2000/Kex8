///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     propagte.c
//
// Abstract:
//
//     Propagation of Kex8 to child processes.
//
//     A child must get KxDll the same way as a program with an IFEO entry: as
//     a verifier provider, before the loader resolves any import. Only then
//     are the DLLs which the EXE imports rewritten too, and only then does the
//     process start on its own main thread, with nothing having run before the
//     caller resumes it.
//
//     So the child is made to read the IFEO subkey KEX8_IFEO_PROPAGATION_KEY
//     instead of its own. While it is suspended, the parent
//
//       1. clears RTL_USER_PROCESS_PARAMETERS_IMAGE_KEY_MISSING, or the loader
//          would not look for an IFEO key at all;
//       2. redirects ntdll!NtOpenKey in the child to a small piece of code in
//          the child, which replaces the name of the first key opened relative
//          to another one (the IFEO key of the EXE) and then performs the
//          system call with a copy of the original stub.
//
//     The redirection is made while the child is suspended, but not necessarily
//     at once. A caller which creates a suspended process with a token of its own
//     is setting up a sandbox, and may install its own hooks on the system call
//     stubs of the child, which it does only on stubs it recognizes. Such a child
//     is prepared when the caller resumes it (Ext_NtResumeThread), with the
//     redirection in front of whatever the caller has put on NtOpenKey by then.
//
//     The loader of the child then loads KxDll, which removes the redirection
//     as the first thing it does (KexRemovePropagationHook) and goes on as in
//     any other Kex8 program: it adds the extended DLLs to the search path,
//     rewrites imports and propagates to its own children.
//
//     The redirection also carries the settings of the parent (KEX8_INHERITED):
//     a child without an entry of its own sees the same Windows version and
//     the rest, as the installer which a setup program unpacks and starts has
//     to. A shell of Windows (cmd, PowerShell) does not get Kex8 itself, but is
//     told to pass it on to what it starts, settings included.
//
//     Processes are intercepted in front of the real engine. On Windows 8.1
//     every way of creating a process ends up in
//     kernelbase!CreateProcessInternalW. The kernel32 functions are thin
//     wrappers around their kernelbase namesakes, and kernelbase calls the
//     engine directly, so the engine itself stays unpatched and the functions
//     in front of it are redirected to our hooks:
//
//       kernelbase!CreateProcessW         also serves kernel32!CreateProcessW
//       kernelbase!CreateProcessAsUserW   also serves the kernel32 and
//                                         advapi32 functions of that name
//       kernelbase!CreateProcessInternalA also serves CreateProcessA,
//                                         advapi32!CreateProcessAsUserA,
//                                         WinExec and LoadModule
//       kernel32!CreateProcessInternalW   the exported wrapper of the engine
//
//     Only a direct import of kernelbase!CreateProcessInternalW is not covered.
//     CreateProcessWithTokenW and CreateProcessWithLogonW do not pass through
//     the engine in this process; KxAdvapi handles those.
//
//     Children of the other bitness get Kex8 as well, see childprep.c.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

//
// kernelbase!CreateProcessInternalW - the undocumented chokepoint behind every
// CreateProcess* variant. We call it (unpatched) as the engine; we do not
// patch it, so there is no recursion.
//
typedef BOOL (WINAPI *PCREATE_PROCESS_INTERNAL_W) (
	IN	HANDLE					hToken,
	IN	PCWSTR					lpApplicationName OPTIONAL,
	IN	PWSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCWSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOW			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation,
	OUT	PHANDLE					hNewToken OPTIONAL);

STATIC PCREATE_PROCESS_INTERNAL_W CreateProcessInternalWEngine = NULL;
STATIC BOOLEAN PropagationInstalled = FALSE;

//
// Called in a child process, before anything else. Undo what KexpPrepareChild
// did to NtOpenKey, and return what the parent passed on. The process has a
// single thread at this point. Returns FALSE if this is no child of a program
// with Kex8.
//
BOOLEAN KexRemovePropagationHook(
	OUT	KEX8_INHERITED	*Inherited)
{
	NTSTATUS Status;
	KEX_OPEN_KEY_HOOK *Hook;
	MEMORY_BASIC_INFORMATION BasicInformation;
	PVOID BaseAddress;
	SIZE_T RegionSize;

	RtlZeroMemory(Inherited, sizeof(*Inherited));
	Hook = (KEX_OPEN_KEY_HOOK *) KexHkGetJumpDestination((CONST BYTE *) NtOpenKey);

	if (Hook == NULL) {
		return FALSE;
	}

	//
	// The jump may belong to someone else.
	//

	Status = NtQueryVirtualMemory(
		NtCurrentProcess(),
		Hook,
		MemoryBasicInformation,
		&BasicInformation,
		sizeof(BasicInformation),
		NULL);

	if (!NT_SUCCESS(Status) ||
		BasicInformation.State != MEM_COMMIT ||
		BasicInformation.Protect != PAGE_EXECUTE_READWRITE ||
		BasicInformation.RegionSize < sizeof(*Hook) ||
		Hook->Magic != OPEN_KEY_HOOK_MAGIC) {

		return FALSE;
	}

	// A parent of an older version has written zeros here.
	*Inherited = Hook->Inherited;

	Status = KexWriteCode((PVOID) NtOpenKey, Hook->SavedBytes, sizeof(Hook->SavedBytes));

	if (!NT_SUCCESS(Status)) {
		// The hook keeps working: it simply stays in place.
		return TRUE;
	}

	BaseAddress = Hook;
	RegionSize = 0;
	NtFreeVirtualMemory(NtCurrentProcess(), &BaseAddress, &RegionSize, MEM_RELEASE);
	return TRUE;
}

#ifndef _M_X64

//
// Append Value in hexadecimal.
//
STATIC NTSTATUS KexpAppendHex(
	IN OUT	PUNICODE_STRING	String,
	IN		ULONG			Value)
{
	WCHAR Text[9];
	ULONG Index;

	for (Index = 0; Index < 8; ++Index) {
		Text[Index] = L"0123456789abcdef"[(Value >> (28 - Index * 4)) & 15];
	}

	Text[8] = L'\0';
	return RtlAppendUnicodeToString(String, Text);
}

//
// A 64-bit child of this 32-bit process: see childprep.c.
//
STATIC NTSTATUS KexpPrepareChildWithHelper(
	IN	HANDLE					ChildProcess,
	IN	CONST KEX8_INHERITED	*Inherited)
{
	NTSTATUS Status;
	WCHAR ProgramBuffer[300];		// together under one page: this DLL has no __chkstk
	WCHAR CommandBuffer[900];
	UNICODE_STRING Program;
	UNICODE_STRING Command;
	PROCESS_BASIC_INFORMATION Self;
	PROCESS_BASIC_INFORMATION Helper;
	STARTUPINFOW StartupInfo;
	PROCESS_INFORMATION ProcessInfo;
	LARGE_INTEGER Timeout;

	if (CreateProcessInternalWEngine == NULL) {
		return STATUS_NOT_SUPPORTED;
	}

	Status = NtQueryInformationProcess(NtCurrentProcess(), ProcessBasicInformation, &Self, sizeof(Self), NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Program.Buffer = ProgramBuffer;
	Program.Length = 0;
	Program.MaximumLength = sizeof(ProgramBuffer);

	Status = RtlAppendUnicodeStringToString(&Program, &KexData.KexDir);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Program, L"\\Kex64\\KexPrep64.exe");

	Command.Buffer = CommandBuffer;
	Command.Length = 0;
	Command.MaximumLength = sizeof(CommandBuffer);

	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Command, L"\"");
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeStringToString(&Command, &Program);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Command, L"\" ");
	if (NT_SUCCESS(Status)) Status = KexpAppendHex(&Command, (ULONG) Self.UniqueProcessId);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Command, L"|");
	if (NT_SUCCESS(Status)) Status = KexpAppendHex(&Command, (ULONG) (ULONG_PTR) ChildProcess);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Command, L"|");
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeStringToString(&Command, &KexData.WinDirNt);
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeToString(&Command, L"|");
	if (NT_SUCCESS(Status)) Status = RtlAppendUnicodeStringToString(&Command, &KexData.WinTempDirNt);

	{
		CONST ULONG Values[] = {
			Inherited->Flags, Inherited->WinVerSpoof, Inherited->Verbose,
			Inherited->DisableTls13, Inherited->EnableD3D12, Inherited->DWriteMode
		};

		ULONG Index;

		for (Index = 0; Index < ARRAYSIZE(Values) && NT_SUCCESS(Status); ++Index) {
			Status = RtlAppendUnicodeToString(&Command, L"|");

			if (NT_SUCCESS(Status)) {
				Status = KexpAppendHex(&Command, Values[Index]);
			}
		}
	}

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	RtlZeroMemory(&StartupInfo, sizeof(StartupInfo));
	StartupInfo.cb = sizeof(StartupInfo);

	if (!CreateProcessInternalWEngine(
			NULL, ProgramBuffer, CommandBuffer, NULL, NULL, FALSE, CREATE_NO_WINDOW,
			NULL, NULL, &StartupInfo, &ProcessInfo, NULL)) {

		return STATUS_DLL_NOT_FOUND;
	}

	// 10 seconds: it has nothing to wait for itself.
	Timeout.QuadPart = -100000000LL;
	Status = NtWaitForSingleObject(ProcessInfo.hProcess, FALSE, &Timeout);

	if (Status == STATUS_WAIT_0) {
		Status = NtQueryInformationProcess(ProcessInfo.hProcess, ProcessBasicInformation, &Helper, sizeof(Helper), NULL);

		if (NT_SUCCESS(Status)) {
			Status = Helper.ExitStatus;
		}
	} else {
		NtTerminateProcess(ProcessInfo.hProcess, STATUS_TIMEOUT);
		Status = STATUS_TIMEOUT;
	}

	NtClose(ProcessInfo.hThread);
	NtClose(ProcessInfo.hProcess);
	return Status;
}

#endif

STATIC VOID KexpPrepareChild(
	IN	LPPROCESS_INFORMATION	ProcessInformation)
{
	NTSTATUS Status;
	KEX8_INHERITED Inherited;

	KexBuildInheritance(&Inherited);

#ifdef _M_X64
	Status = KexPrepareChildProcess(ProcessInformation->hProcess, &KexData.WinDirNt, &KexData.WinTempDirNt, &Inherited);
#else
	{
		ULONG_PTR ChildPeb32 = 0;
		ULONG_PTR SelfPeb32 = 0;

		NtQueryInformationProcess(ProcessInformation->hProcess, ProcessWow64Information,
								  &ChildPeb32, sizeof(ChildPeb32), NULL);
		NtQueryInformationProcess(NtCurrentProcess(), ProcessWow64Information,
								  &SelfPeb32, sizeof(SelfPeb32), NULL);

		if (SelfPeb32 != 0 && ChildPeb32 == 0) {
			Status = KexpPrepareChildWithHelper(ProcessInformation->hProcess, &Inherited);
		} else {
			Status = KexPrepareChildProcess(ProcessInformation->hProcess, &KexData.WinDirNt, &KexData.WinTempDirNt, &Inherited);
		}
	}
#endif

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not propagate Kex8 into child (0x%08lx)\n", Status);
	}
}

//
// Shared post-creation logic: prepare the suspended child, and resume it if we
// forced the suspension. Exported for KxAdvapi, which handles the children
// that do not pass through the hooks below.
//
VOID NTAPI KexPropagateIntoChild(
	IN	LPPROCESS_INFORMATION	ProcessInformation,
	IN	BOOLEAN					ForcedSuspension)
{
	if (KexData.DisableForChild == 0) {
		KexpPrepareChild(ProcessInformation);
	}

	if (ForcedSuspension) {
		NtResumeThread(ProcessInformation->hThread, NULL);
	}
}

//
// Children to prepare when their main thread is resumed. An entry whose process
// has ended without ever being resumed is dropped when a slot is looked for.
// With no slot free, the child is prepared at once, as any other.
//
#define KEX_PENDING_CHILDREN	32

typedef struct _KEX8_PENDING_CHILD {
	HANDLE		Process;		// our own handle
	ULONG_PTR	ProcessId;		// with the thread ID: IDs of ended threads are used again
	ULONG_PTR	ThreadId;
} KEX8_PENDING_CHILD;

STATIC KEX8_PENDING_CHILD PendingChildren[KEX_PENDING_CHILDREN];
STATIC LONG volatile PendingChildCount = 0;
STATIC RTL_SRWLOCK PendingChildLock = RTL_SRWLOCK_INIT;

typedef NTSTATUS (NTAPI *PNT_RESUME_THREAD) (
	IN	HANDLE	ThreadHandle,
	OUT	PULONG	PreviousSuspendCount OPTIONAL);

STATIC PNT_RESUME_THREAD OriginalNtResumeThread = NULL;

STATIC BOOLEAN KexpDeferPropagation(
	IN	LPPROCESS_INFORMATION	ProcessInformation)
{
	HANDLE Process;
	ULONG Index;
	BOOLEAN Deferred;
	LARGE_INTEGER NoWait;

	if (OriginalNtResumeThread == NULL) {
		return FALSE;
	}

	if (!NT_SUCCESS(NtDuplicateObject(
			NtCurrentProcess(),
			ProcessInformation->hProcess,
			NtCurrentProcess(),
			&Process,
			0,
			0,
			DUPLICATE_SAME_ACCESS))) {

		return FALSE;
	}

	Deferred = FALSE;
	NoWait.QuadPart = 0;

	RtlAcquireSRWLockExclusive(&PendingChildLock);

	for (Index = 0; Index < KEX_PENDING_CHILDREN; ++Index) {
		KEX8_PENDING_CHILD *Entry = &PendingChildren[Index];

		if (Entry->Process != NULL && NtWaitForSingleObject(Entry->Process, FALSE, &NoWait) == STATUS_WAIT_0) {
			NtClose(Entry->Process);
			Entry->Process = NULL;
			InterlockedDecrement(&PendingChildCount);
		}

		if (Entry->Process == NULL && !Deferred) {
			Entry->Process = Process;
			Entry->ProcessId = ProcessInformation->dwProcessId;
			Entry->ThreadId = ProcessInformation->dwThreadId;
			InterlockedIncrement(&PendingChildCount);
			Deferred = TRUE;
		}
	}

	RtlReleaseSRWLockExclusive(&PendingChildLock);

	if (!Deferred) {
		NtClose(Process);
	}

	return Deferred;
}

//
// A handle which is good for resuming the thread need not be good for asking
// about it, so another one is opened for that if necessary.
//
STATIC BOOLEAN KexpQueryThreadBasics(
	IN	HANDLE						ThreadHandle,
	OUT	THREAD_BASIC_INFORMATION	*BasicInformation)
{
	HANDLE Duplicate;
	BOOLEAN Success;

	if (NT_SUCCESS(NtQueryInformationThread(
			ThreadHandle, ThreadBasicInformation, BasicInformation, sizeof(*BasicInformation), NULL))) {

		return TRUE;
	}

	if (!NT_SUCCESS(NtDuplicateObject(
			NtCurrentProcess(), ThreadHandle, NtCurrentProcess(), &Duplicate,
			THREAD_QUERY_LIMITED_INFORMATION, 0, 0))) {

		return FALSE;
	}

	Success = NT_SUCCESS(NtQueryInformationThread(
		Duplicate, ThreadBasicInformation, BasicInformation, sizeof(*BasicInformation), NULL));

	NtClose(Duplicate);
	return Success;
}

STATIC NTSTATUS NTAPI Ext_NtResumeThread(
	IN	HANDLE	ThreadHandle,
	OUT	PULONG	PreviousSuspendCount OPTIONAL)
{
	// A quick look without the lock, which is taken if there are children at all.
#pragma warning(suppress: 28112)
	if (PendingChildCount != 0) {
		THREAD_BASIC_INFORMATION BasicInformation;

		if (KexpQueryThreadBasics(ThreadHandle, &BasicInformation)) {
			ULONG Index;
			HANDLE Process;

			Process = NULL;

			RtlAcquireSRWLockExclusive(&PendingChildLock);

			for (Index = 0; Index < KEX_PENDING_CHILDREN; ++Index) {
				KEX8_PENDING_CHILD *Entry = &PendingChildren[Index];

				if (Entry->Process != NULL &&
					Entry->ThreadId == (ULONG_PTR) BasicInformation.UniqueThread &&
					Entry->ProcessId == (ULONG_PTR) BasicInformation.UniqueProcess) {
					Process = Entry->Process;
					Entry->Process = NULL;
					InterlockedDecrement(&PendingChildCount);
					break;
				}
			}

			RtlReleaseSRWLockExclusive(&PendingChildLock);

			if (Process != NULL) {
				PROCESS_INFORMATION Child;

				RtlZeroMemory(&Child, sizeof(Child));
				Child.hProcess = Process;

				KexPropagateIntoChild(&Child, FALSE);
				NtClose(Process);
			}
		}
	}

	return OriginalNtResumeThread(ThreadHandle, PreviousSuspendCount);
}

//
// PROC_THREAD_ATTRIBUTE_JOB_LIST, which CreateProcess only knows on Windows 10:
// KxBase hands the jobs over here, and they are assigned to the child before
// its first instruction, which is what the attribute means.
//
// An entry is never pushed out by another: a child must not end up outside the
// job it was meant for, which is how a sandbox holds it. With all entries taken
// (attribute lists which were never deleted), the attribute is refused, and
// UpdateProcThreadAttribute fails as it does on Windows 8.1 for an unknown one.
//
#define KEX_JOB_LIST_ENTRIES	64
#define KEX_JOB_LIST_MAX_JOBS	8

typedef struct _KEX8_JOB_LIST {
	PVOID	AttributeList;
	ULONG	Count;
	HANDLE	Jobs[KEX_JOB_LIST_MAX_JOBS];
} KEX8_JOB_LIST;

STATIC KEX8_JOB_LIST JobLists[KEX_JOB_LIST_ENTRIES];
STATIC RTL_SRWLOCK JobListLock = RTL_SRWLOCK_INIT;

STATIC KEX8_JOB_LIST *KexpFindJobList(
	IN	PVOID	AttributeList)
{
	ULONG Index;

	for (Index = 0; Index < KEX_JOB_LIST_ENTRIES; ++Index) {
		if (JobLists[Index].AttributeList == AttributeList) {
			return &JobLists[Index];
		}
	}

	return NULL;
}

BOOLEAN NTAPI KexRememberJobList(
	IN	PVOID	AttributeList,
	IN	CONST HANDLE	*Jobs,
	IN	ULONG	Count)
{
	KEX8_JOB_LIST *Entry;

	if (Count > KEX_JOB_LIST_MAX_JOBS) {
		return FALSE;
	}

	RtlAcquireSRWLockExclusive(&JobListLock);

	Entry = KexpFindJobList(AttributeList);

	if (Entry == NULL) {
		Entry = KexpFindJobList(NULL);
	}

	if (Entry == NULL || AttributeList == NULL) {
		RtlReleaseSRWLockExclusive(&JobListLock);
		KexLog("Too many lists of jobs for child processes at once; the attribute is refused\n");
		return FALSE;
	}

	Entry->AttributeList = AttributeList;
	Entry->Count = Count;
	memcpy(Entry->Jobs, Jobs, Count * sizeof(HANDLE));

	RtlReleaseSRWLockExclusive(&JobListLock);
	return TRUE;
}

VOID NTAPI KexForgetJobList(
	IN	PVOID	AttributeList)
{
	KEX8_JOB_LIST *Entry;

	RtlAcquireSRWLockExclusive(&JobListLock);

	Entry = KexpFindJobList(AttributeList);

	if (Entry != NULL) {
		RtlZeroMemory(Entry, sizeof(*Entry));
	}

	RtlReleaseSRWLockExclusive(&JobListLock);
}

//
// Failing here fails CreateProcess, as it would on Windows 10: a program which
// asked for a job relies on the child being inside it.
//
STATIC NTSTATUS KexpAssignChildToJobs(
	IN	PVOID	AttributeList,
	IN	HANDLE	Process)
{
	KEX8_JOB_LIST Copy;
	KEX8_JOB_LIST *Entry;
	NTSTATUS Status;
	ULONG Index;

	RtlAcquireSRWLockShared(&JobListLock);

	Entry = KexpFindJobList(AttributeList);
	Copy.Count = 0;

	if (Entry != NULL) {
		Copy = *Entry;
	}

	RtlReleaseSRWLockShared(&JobListLock);

	for (Index = 0; Index < Copy.Count; ++Index) {
		Status = NtAssignProcessToJobObject(Copy.Jobs[Index], Process);

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not assign the child process to a job (0x%08lx)\n", Status);
			return Status;
		}
	}

	return STATUS_SUCCESS;
}

//
// If Path starts with <KexDir>\<Subdirectory>, take it off.
//
STATIC BOOLEAN KexpRemoveKexDirFromPath(
	IN OUT	PUNICODE_STRING	Path,
	IN		PCWSTR			Subdirectory)
{
	WCHAR Buffer[KEX8_PATH_CCH];
	UNICODE_STRING Directory;
	UNICODE_STRING Head;

	Directory.Buffer = Buffer;
	Directory.Length = 0;
	Directory.MaximumLength = sizeof(Buffer);

	if (!NT_SUCCESS(RtlAppendUnicodeStringToString(&Directory, &KexData.KexDir)) ||
		!NT_SUCCESS(RtlAppendUnicodeToString(&Directory, Subdirectory)) ||
		Path->Length < Directory.Length) {

		return FALSE;
	}

	Head = *Path;
	Head.Length = Directory.Length;

	if (!RtlEqualUnicodeString(&Head, &Directory, TRUE)) {
		return FALSE;
	}

	if (Path->Length == Directory.Length) {
		Path->Length = 0;
		return TRUE;
	}

	if (Path->Buffer[Directory.Length / sizeof(WCHAR)] != L';') {
		return FALSE;
	}

	Path->Buffer += Directory.Length / sizeof(WCHAR) + 1;
	Path->Length -= Directory.Length + sizeof(WCHAR);
	Path->MaximumLength = Path->Length;
	return TRUE;
}

//
// The environment for a child which gets the one of this process: the same,
// only without the folders of the extended DLLs at the start of %PATH%
// (dllpath.c). They are there for this process. A child with Kex8 puts its own
// there; one without, a program of Windows or one of the other bitness, has no
// use for them. NULL if nothing has to change. Free with RtlDestroyEnvironment.
//
STATIC PVOID KexpEnvironmentForChild(
	VOID)
{
	STATIC UNICODE_STRING PathName = RTL_CONSTANT_STRING(L"Path");
	UNICODE_STRING Path;
	UNICODE_STRING Rest;
	PVOID Environment = NULL;
	BOOLEAN Removed = FALSE;

	if (KexData.KexDir.Length == 0) {
		return NULL;
	}

	RtlZeroMemory(&Path, sizeof(Path));

	if (RtlQueryEnvironmentVariable_U(NULL, &PathName, &Path) != STATUS_BUFFER_TOO_SMALL) {
		return NULL;
	}

	Path.MaximumLength = Path.Length + sizeof(WCHAR);
	Path.Buffer = (PWSTR) RtlAllocateHeap(RtlProcessHeap(), 0, Path.MaximumLength);

	if (Path.Buffer == NULL) {
		return NULL;
	}

	if (NT_SUCCESS(RtlQueryEnvironmentVariable_U(NULL, &PathName, &Path))) {
		Rest = Path;

		while (KexpRemoveKexDirFromPath(&Rest, KEX8_SUBDIR_64) || KexpRemoveKexDirFromPath(&Rest, KEX8_SUBDIR_32)) {
			Removed = TRUE;
		}

		if (Removed && NT_SUCCESS(RtlCreateEnvironment(TRUE, &Environment)) &&
			!NT_SUCCESS(RtlSetEnvironmentVariable(&Environment, &PathName, (Rest.Length != 0) ? &Rest : NULL))) {

			RtlDestroyEnvironment(Environment);
			Environment = NULL;
		}
	}

	RtlFreeHeap(RtlProcessHeap(), 0, Path.Buffer);
	return Environment;
}

//
// The engine call shared by every hook. The child is always created suspended,
// so that it can be prepared before its first instruction, and resumed
// afterwards unless the caller asked for a suspended process.
//
STATIC BOOL KexpCreateProcessCommonW(
	IN	HANDLE					hToken OPTIONAL,
	IN	PCWSTR					lpApplicationName OPTIONAL,
	IN	PWSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCWSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOW			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation,
	OUT	PHANDLE					hNewToken OPTIONAL)
{
	BOOL Success;
	PVOID ChildEnvironment = NULL;

	KexMsiOnProcessCreating(lpApplicationName, lpCommandLine);

	if (lpEnvironment == NULL) {
		ChildEnvironment = KexpEnvironmentForChild();
		KexRemoveVulkanSync2FromChildEnvironment(&ChildEnvironment);
	}

	Success = CreateProcessInternalWEngine(
		hToken,
		lpApplicationName,
		lpCommandLine,
		lpProcessAttributes,
		lpThreadAttributes,
		bInheritHandles,
		dwCreationFlags | CREATE_SUSPENDED | (ChildEnvironment != NULL ? CREATE_UNICODE_ENVIRONMENT : 0),
		(ChildEnvironment != NULL) ? ChildEnvironment : lpEnvironment,
		lpCurrentDirectory,
		lpStartupInfo,
		lpProcessInformation,
		hNewToken);

	if (ChildEnvironment != NULL) {
		ULONG Error = RtlGetLastWin32Error();

		RtlDestroyEnvironment(ChildEnvironment);
		RtlSetLastWin32Error(Error);
	}

	//
	// A program which asks for administrator rights: the caller (ShellExecute,
	// for one) is about to start it elevated, which this hook does not see.
	//

	if (!Success && RtlGetLastWin32Error() == ERROR_ELEVATION_REQUIRED) {
		KexElevationRequired(lpApplicationName, lpCommandLine);
		RtlSetLastWin32Error(ERROR_ELEVATION_REQUIRED);
	}

	if (Success) {
		if ((dwCreationFlags & EXTENDED_STARTUPINFO_PRESENT) && lpStartupInfo != NULL &&
			((LPSTARTUPINFOEXW) lpStartupInfo)->lpAttributeList != NULL) {

			NTSTATUS Status;

			Status = KexpAssignChildToJobs(
				((LPSTARTUPINFOEXW) lpStartupInfo)->lpAttributeList,
				lpProcessInformation->hProcess);

			if (!NT_SUCCESS(Status)) {
				NtTerminateProcess(lpProcessInformation->hProcess, Status);
				NtClose(lpProcessInformation->hProcess);
				NtClose(lpProcessInformation->hThread);
				RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
				return FALSE;
			}
		}

		if (hToken == NULL ||
			(dwCreationFlags & CREATE_SUSPENDED) == 0 ||
			!KexpDeferPropagation(lpProcessInformation)) {

			KexPropagateIntoChild(lpProcessInformation, (dwCreationFlags & CREATE_SUSPENDED) == 0);
		}
	}

	return Success;
}

//
// Convert a NUL-terminated ANSI string to an allocated UNICODE_STRING (using
// the system ANSI code page, as the ANSI CreateProcess* functions do). A NULL
// input yields an empty string with a NULL buffer. Free with RtlFreeUnicodeString.
//
STATIC NTSTATUS KexpAnsiToWide(
	IN	PCSTR			Ansi OPTIONAL,
	OUT	PUNICODE_STRING	Wide)
{
	ANSI_STRING AnsiString;

	Wide->Buffer = NULL;
	Wide->Length = 0;
	Wide->MaximumLength = 0;

	if (Ansi == NULL) {
		return STATUS_SUCCESS;
	}

	RtlInitAnsiString(&AnsiString, Ansi);
	return RtlAnsiStringToUnicodeString(Wide, &AnsiString, TRUE);
}

//
// The ANSI hook: convert the ANSI strings to Unicode and hand off to
// KexpCreateProcessCommonW, then free the temporaries. The environment block
// needs no conversion: without CREATE_UNICODE_ENVIRONMENT it is ANSI for
// CreateProcessInternalW as well.
//
STATIC BOOL WINAPI Ext_CreateProcessInternalA(
	IN	HANDLE					hToken OPTIONAL,
	IN	PCSTR					lpApplicationName OPTIONAL,
	IN	PSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOA			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation,
	OUT	PHANDLE					hNewToken OPTIONAL)
{
	BOOL Success;
	UNICODE_STRING AppName;
	UNICODE_STRING CommandLine;
	UNICODE_STRING CurrentDirectory;
	UNICODE_STRING Desktop;
	UNICODE_STRING Title;
	BOOLEAN Extended;
	STARTUPINFOEXW StartupInfo;

	RtlZeroMemory(&AppName, sizeof(AppName));
	RtlZeroMemory(&CommandLine, sizeof(CommandLine));
	RtlZeroMemory(&CurrentDirectory, sizeof(CurrentDirectory));
	RtlZeroMemory(&Desktop, sizeof(Desktop));
	RtlZeroMemory(&Title, sizeof(Title));
	RtlZeroMemory(&StartupInfo, sizeof(StartupInfo));

	//
	// Any conversion failure means we cannot safely forward the call; fail it
	// the way CreateProcess would on bad parameters rather than guess.
	//

	if (!NT_SUCCESS(KexpAnsiToWide(lpApplicationName, &AppName)) ||
		!NT_SUCCESS(KexpAnsiToWide(lpCommandLine, &CommandLine)) ||
		!NT_SUCCESS(KexpAnsiToWide(lpCurrentDirectory, &CurrentDirectory))) {

		Success = FALSE;
		RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
		goto Cleanup;
	}

	//
	// STARTUPINFOA -> STARTUPINFOW (preserving STARTUPINFOEX attribute lists).
	//

	Extended = (dwCreationFlags & EXTENDED_STARTUPINFO_PRESENT) != 0;

	if (lpStartupInfo != NULL) {
		StartupInfo.StartupInfo.cb = Extended ? sizeof(STARTUPINFOEXW) : sizeof(STARTUPINFOW);
		StartupInfo.StartupInfo.dwX = lpStartupInfo->dwX;
		StartupInfo.StartupInfo.dwY = lpStartupInfo->dwY;
		StartupInfo.StartupInfo.dwXSize = lpStartupInfo->dwXSize;
		StartupInfo.StartupInfo.dwYSize = lpStartupInfo->dwYSize;
		StartupInfo.StartupInfo.dwXCountChars = lpStartupInfo->dwXCountChars;
		StartupInfo.StartupInfo.dwYCountChars = lpStartupInfo->dwYCountChars;
		StartupInfo.StartupInfo.dwFillAttribute = lpStartupInfo->dwFillAttribute;
		StartupInfo.StartupInfo.dwFlags = lpStartupInfo->dwFlags;
		StartupInfo.StartupInfo.wShowWindow = lpStartupInfo->wShowWindow;
		StartupInfo.StartupInfo.cbReserved2 = lpStartupInfo->cbReserved2;
		StartupInfo.StartupInfo.lpReserved2 = lpStartupInfo->lpReserved2;
		StartupInfo.StartupInfo.hStdInput = lpStartupInfo->hStdInput;
		StartupInfo.StartupInfo.hStdOutput = lpStartupInfo->hStdOutput;
		StartupInfo.StartupInfo.hStdError = lpStartupInfo->hStdError;

		// lpReserved must be NULL per the API contract; leave it zeroed.
		if (!NT_SUCCESS(KexpAnsiToWide(lpStartupInfo->lpDesktop, &Desktop)) ||
			!NT_SUCCESS(KexpAnsiToWide(lpStartupInfo->lpTitle, &Title))) {

			Success = FALSE;
			RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
			goto Cleanup;
		}

		StartupInfo.StartupInfo.lpDesktop = Desktop.Buffer;
		StartupInfo.StartupInfo.lpTitle = Title.Buffer;

		if (Extended) {
			StartupInfo.lpAttributeList = ((LPSTARTUPINFOEXA) lpStartupInfo)->lpAttributeList;
		}
	} else {
		StartupInfo.StartupInfo.cb = sizeof(STARTUPINFOW);
	}

	Success = KexpCreateProcessCommonW(
		hToken,
		AppName.Buffer,
		CommandLine.Buffer,
		lpProcessAttributes,
		lpThreadAttributes,
		bInheritHandles,
		dwCreationFlags,
		lpEnvironment,
		CurrentDirectory.Buffer,
		&StartupInfo.StartupInfo,
		lpProcessInformation,
		hNewToken);

Cleanup:
	RtlFreeUnicodeString(&AppName);
	RtlFreeUnicodeString(&CommandLine);
	RtlFreeUnicodeString(&CurrentDirectory);
	RtlFreeUnicodeString(&Desktop);
	RtlFreeUnicodeString(&Title);

	return Success;
}

STATIC BOOL WINAPI Ext_CreateProcessW(
	IN	PCWSTR					lpApplicationName OPTIONAL,
	IN	PWSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCWSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOW			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation)
{
	return KexpCreateProcessCommonW(
		NULL, lpApplicationName, lpCommandLine, lpProcessAttributes, lpThreadAttributes,
		bInheritHandles, dwCreationFlags, lpEnvironment, lpCurrentDirectory,
		lpStartupInfo, lpProcessInformation, NULL);
}

STATIC BOOL WINAPI Ext_CreateProcessAsUserW(
	IN	HANDLE					hToken,
	IN	PCWSTR					lpApplicationName OPTIONAL,
	IN	PWSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCWSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOW			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation)
{
	return KexpCreateProcessCommonW(
		hToken, lpApplicationName, lpCommandLine, lpProcessAttributes, lpThreadAttributes,
		bInheritHandles, dwCreationFlags, lpEnvironment, lpCurrentDirectory,
		lpStartupInfo, lpProcessInformation, NULL);
}

STATIC BOOL WINAPI Ext_CreateProcessInternalW(
	IN	HANDLE					hToken OPTIONAL,
	IN	PCWSTR					lpApplicationName OPTIONAL,
	IN	PWSTR					lpCommandLine OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpProcessAttributes OPTIONAL,
	IN	PSECURITY_ATTRIBUTES	lpThreadAttributes OPTIONAL,
	IN	BOOL					bInheritHandles,
	IN	DWORD					dwCreationFlags,
	IN	PVOID					lpEnvironment OPTIONAL,
	IN	PCWSTR					lpCurrentDirectory OPTIONAL,
	IN	LPSTARTUPINFOW			lpStartupInfo,
	OUT	LPPROCESS_INFORMATION	lpProcessInformation,
	OUT	PHANDLE					hNewToken OPTIONAL)
{
	return KexpCreateProcessCommonW(
		hToken, lpApplicationName, lpCommandLine, lpProcessAttributes, lpThreadAttributes,
		bInheritHandles, dwCreationFlags, lpEnvironment, lpCurrentDirectory,
		lpStartupInfo, lpProcessInformation, hNewToken);
}

//
// The functions with a jump of Kex8 on them, which another program can hook
// over later (KexPropagationCheckHooks).
//
#define KEX_PATCH_SITE_COUNT	4

typedef struct _KEX_PATCH_SITE {
	PCSTR		Name;
	PBYTE		Target;
	BYTE		Jump[KEX_JUMP_SIZE];
	BOOLEAN		Reported;
} KEX_PATCH_SITE;

STATIC KEX_PATCH_SITE PatchSites[KEX_PATCH_SITE_COUNT];
STATIC ULONG PatchSiteCount = 0;

//
// Where code which starts with a jump leads, for the jumps hooking code writes;
// NULL for anything else.
//
STATIC PVOID KexpFollowJump(
	IN	CONST BYTE	*Code)
{
	// A short jump, as on a hot-patchable function, to a long jump in front of it.
	if (Code[0] == 0xEB) {
		Code += 2 + (CHAR) Code[1];

		if (Code[0] != 0xE9) {
			return (PVOID) Code;
		}
	}

	if (Code[0] == 0xE9) {
		return (PVOID) (Code + 5 + *(LONG UNALIGNED *) &Code[1]);
	}

	if (Code[0] == 0xFF && Code[1] == 0x25) {
#ifdef _M_X64
		return *(PVOID UNALIGNED *) (Code + 6 + *(LONG UNALIGNED *) &Code[2]);
#else
		return **(PVOID UNALIGNED * UNALIGNED *) &Code[2];
#endif
	}

#ifdef _M_X64
	// mov rax, <address> / jmp rax
	if (Code[0] == 0x48 && Code[1] == 0xB8 && Code[10] == 0xFF && Code[11] == 0xE0) {
		return *(PVOID UNALIGNED *) &Code[2];
	}
#else
	// push <address> / ret
	if (Code[0] == 0x68 && Code[5] == 0xC3) {
		return *(PVOID UNALIGNED *) &Code[1];
	}
#endif

	return NULL;
}

//
// Says in the log where the jump at Code leads, if it is the hook of another
// program: not one of Windows itself, such as the jump of a kernel32 function
// to its kernelbase namesake.
//
STATIC VOID KexpLogForeignJump(
	IN	CONST BYTE	*Code,
	IN	PCSTR		Name,
	IN	BOOLEAN		Before)
{
	PVOID Destination = KexpFollowJump(Code);
	KEX8_IMAGE_NAME ImageName;
	MEMORY_BASIC_INFORMATION Region;
	UNICODE_STRING BaseName;
	ULONG_PTR Offset;

	if (Destination == NULL || AshModuleIsWindowsModule(Destination)) {
		return;
	}

	if (NT_SUCCESS(KexQueryImageName(Destination, &ImageName)) &&
		NT_SUCCESS(NtQueryVirtualMemory(
			NtCurrentProcess(), Destination, MemoryBasicInformation, &Region, sizeof(Region), NULL))) {

		KexGetBaseName(&ImageName.Name, &BaseName);
		Offset = (ULONG_PTR) Destination - (ULONG_PTR) Region.AllocationBase;
	} else {
		RtlInitUnicodeString(&BaseName, L"memory of no file");
		Offset = (ULONG_PTR) Destination;
	}

	if (Before) {
		KexLog("%hs was hooked by another program (a jump to %wZ+0x%Ix). The hook of Kex8 "
			   "takes its place, so that program does not see the processes started here\n",
			   Name, &BaseName, Offset);
	} else {
		KexLog("%hs has been hooked over by another program (a jump to %wZ+0x%Ix). Child "
			   "processes get Kex8 only if its hook passes the call on\n",
			   Name, &BaseName, Offset);
	}
}

//
// Called on every DLL load: whether a jump of Kex8 has been overwritten since.
// Each one is reported once.
//
VOID KexPropagationCheckHooks(
	VOID)
{
	ULONG Index;

	for (Index = 0; Index < PatchSiteCount; ++Index) {
		KEX_PATCH_SITE *Site = &PatchSites[Index];

		if (!Site->Reported && memcmp(Site->Target, Site->Jump, sizeof(Site->Jump)) != 0) {
			Site->Reported = TRUE;
			KexpLogForeignJump(Site->Target, Site->Name, FALSE);
		}
	}
}

//
// Overwrite the start of a function with a jump to Detour. We never call the
// originals (the hooks replicate them on top of the unpatched engine), so no
// trampoline / prologue preservation is needed.
//
STATIC NTSTATUS KexpPatchJump(
	IN	PVOID	Target,
	IN	PVOID	Detour)
{
	BYTE Jump[KEX_JUMP_SIZE];

	KexHkBuildJump(Detour, Jump);
	return KexWriteCode(Target, Jump, sizeof(Jump));
}

STATIC NTSTATUS KexpPatchExport(
	IN	PVOID	DllBase,
	IN	PCSTR	Name,
	IN	PVOID	Detour)
{
	NTSTATUS Status;
	ANSI_STRING FunctionName;
	PVOID Target;

	RtlInitAnsiString(&FunctionName, Name);
	Status = LdrGetProcedureAddress(DllBase, &FunctionName, 0, &Target);

	if (NT_SUCCESS(Status)) {
		KexpLogForeignJump((CONST BYTE *) Target, Name, TRUE);
		Status = KexpPatchJump(Target, Detour);
	}

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not hook %hs (0x%08lx)\n", Name, Status);
	} else if (PatchSiteCount < KEX_PATCH_SITE_COUNT) {
		KEX_PATCH_SITE *Site = &PatchSites[PatchSiteCount];

		Site->Name = Name;
		Site->Target = (PBYTE) Target;
		KexHkBuildJump(Detour, Site->Jump);
		Site->Reported = FALSE;
		++PatchSiteCount;
	}

	return Status;
}

//
// Install the propagation hooks. Must be called after kernel32 is loaded.
//
STATIC NTSTATUS KexpInstallHook(
	VOID)
{
	NTSTATUS Status;
	PLDR_DATA_TABLE_ENTRY Kernel32;
	PLDR_DATA_TABLE_ENTRY KernelBase;
	ANSI_STRING EngineName = RTL_CONSTANT_STRING("CreateProcessInternalW");

	Kernel32 = KexFindLoadedModule(L"kernel32.dll");
	KernelBase = KexFindLoadedModule(L"kernelbase.dll");

	if (!Kernel32 || !KernelBase) {
		return STATUS_DLL_NOT_FOUND;
	}

	Status = LdrGetProcedureAddress(KernelBase->DllBase, &EngineName, 0,
									(PVOID *) &CreateProcessInternalWEngine);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// CreateProcessW is mandatory. See the top of this file for what each hook
	// covers. kernelbase!CreateProcessInternalW is never patched.
	//

	Status = KexpPatchExport(KernelBase->DllBase, "CreateProcessW", (PVOID) Ext_CreateProcessW);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	KexpPatchExport(KernelBase->DllBase, "CreateProcessAsUserW", (PVOID) Ext_CreateProcessAsUserW);
	KexpPatchExport(KernelBase->DllBase, "CreateProcessInternalA", (PVOID) Ext_CreateProcessInternalA);
	KexpPatchExport(Kernel32->DllBase, "CreateProcessInternalW", (PVOID) Ext_CreateProcessInternalW);

	KexLogVerbose("Propagation hooks installed\n");

	PropagationInstalled = TRUE;
	KexEnableVulkanSync2ForProcess();
	return STATUS_SUCCESS;
}

//
// Called from the DLL load notification registered by dynimp.c when kernel32
// (or kernelbase) finishes loading.
//
VOID KexPropagationOnKernelDllLoaded(
	IN	PCUNICODE_STRING	BaseDllName)
{
	UNICODE_STRING Kernel32 = RTL_CONSTANT_STRING(L"kernel32.dll");

	if (PropagationInstalled || !RtlEqualUnicodeString(BaseDllName, &Kernel32, TRUE)) {
		return;
	}

	KexPatchSubsystemVersionCheck();

	if (KexData.LimitedMode != 0 && !KexData.Relay) {
		return;
	}

	{
		NTSTATUS Status = KexpInstallHook();

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not install CreateProcess hook (0x%08lx)\n", Status);
		}
	}
}

NTSTATUS KexInstallPropagation(
	VOID)
{
	NTSTATUS ResumeStatus;

	//
	// Without this hook every child is simply prepared at once.
	//

	ResumeStatus = KexHkHookSyscall(
		(PVOID) NtResumeThread,
		(PVOID) Ext_NtResumeThread,
		(PVOID *) &OriginalNtResumeThread);

	if (!NT_SUCCESS(ResumeStatus)) {
		OriginalNtResumeThread = NULL;
		KexLog("Could not hook NtResumeThread (0x%08lx)\n", ResumeStatus);
	}

	//
	// As a verifier provider, KxDll starts before kernel32 is loaded, so the
	// hook is installed from the DLL load notification when kernel32 arrives
	// (KexPropagationOnKernelDllLoaded). If KxDll was loaded in some other way,
	// kernel32 is already there and that notification will never come.
	//

	if (KexFindLoadedModule(L"kernel32.dll") != NULL) {
		KexPatchSubsystemVersionCheck();
		return KexpInstallHook();
	}

	return STATUS_SUCCESS;
}
