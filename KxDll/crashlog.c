///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     crashlog.c
//
// Abstract:
//
//     Writes to the log where a program crashed, and the calls which led there.
//
//     A vectored handler sees every exception, also the many which the program
//     handles itself, so it only remembers the last few serious ones, with the
//     thread each came from. When a thread then ends the process with the code
//     of its last one, that was not handled, and it is logged. Programs with a
//     JIT compiler handle exceptions in other threads all the time, which must
//     neither replace nor push out the one which ends the process. Processes which cannot open the log, such as sandboxed
//     renderers, still report through the debug output.
//
//     The call stack is only walked then, from a copy of the registers: walking
//     it in the handler would be paid for by every exception a program handles.
//     The walk stays between the limits of the stack in the TIB where it reads
//     the memory itself. The unwinder of the system can be led elsewhere by a
//     broken stack, so it runs under an exception handler.
//
//     After a stack overflow there is no room left for the log, which takes
//     several KB, so a thread of its own writes the report.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define KEX_BREAKPOINT_CODE		0x80000003UL
#define KEX_CRASH_FRAMES		24

typedef NTSTATUS (NTAPI *PNT_TERMINATE_PROCESS) (
	IN	HANDLE		ProcessHandle OPTIONAL,
	IN	NTSTATUS	ExitStatus);

STATIC PNT_TERMINATE_PROCESS OriginalNtTerminateProcess = NULL;

#define KEX_SAVED_EXCEPTIONS	8

typedef struct _KEX_SAVED_EXCEPTION {
	CONTEXT			Context;
	LONG volatile	Busy;			// being written
	ULONG volatile	Sequence;		// 0 while empty or being written
	ULONG			Code;
	ULONG volatile	ThreadId;		// the thread which wrote the slot last
	PVOID			Address;
	ULONG			ParameterCount;
	ULONG_PTR		Parameters[2];
} KEX_SAVED_EXCEPTION;

STATIC KEX_SAVED_EXCEPTION SavedExceptions[KEX_SAVED_EXCEPTIONS];
STATIC LONG volatile ExceptionSequence = 0;
STATIC LONG volatile Reporting = 0;

STATIC LONG volatile Reported = 0;

//
// What the report needs, taken from the saved exception before it is written. It
// may be written by another thread than the one which got the exception.
//
STATIC struct {
	PVOID		Address;
	ULONG		ParameterCount;
	ULONG_PTR	Parameters[2];
} LastException;

STATIC CONTEXT SavedContext;
STATIC ULONG CrashCode;
STATIC ULONG_PTR CrashStackLow;
STATIC ULONG_PTR CrashStackHigh;

STATIC BOOLEAN KexpIsSeriousCode(
	IN	ULONG	Code)
{
	return (Code >= 0xC0000000UL || Code == KEX_BREAKPOINT_CODE);
}

STATIC LONG NTAPI KexpVectoredHandler(
	IN	PEXCEPTION_POINTERS	Info)
{
	PEXCEPTION_RECORD Record = Info->ExceptionRecord;
	KEX_SAVED_EXCEPTION *Slot = NULL;
	ULONG ThreadId;
	ULONG Sequence;
	ULONG Index;

	if (!KexpIsSeriousCode(Record->ExceptionCode) || Reporting != 0) {
		return EXCEPTION_CONTINUE_SEARCH;
	}

	Sequence = (ULONG) InterlockedIncrement(&ExceptionSequence);

	if (Sequence == 0) {
		return EXCEPTION_CONTINUE_SEARCH;
	}

	//
	// A thread which has a slot uses it again. Programs handle exceptions of
	// their own all the time (Chromium, managed code), and a thread doing so in
	// a loop would otherwise go round all the slots and push out the exception
	// of a thread which is on its way to the end of the process.
	//

	ThreadId = KEX_CURRENT_THREAD_ID();

	for (Index = 0; Index < KEX_SAVED_EXCEPTIONS; ++Index) {
		KEX_SAVED_EXCEPTION *Candidate = &SavedExceptions[Index];

		if (Candidate->ThreadId == ThreadId && InterlockedExchange(&Candidate->Busy, 1) == 0) {
			if (Candidate->ThreadId == ThreadId) {
				Slot = Candidate;
				break;
			}

			InterlockedExchange(&Candidate->Busy, 0);
		}
	}

	if (Slot == NULL) {
		Slot = &SavedExceptions[Sequence % KEX_SAVED_EXCEPTIONS];

		// Another thread is writing this slot right now: leave it to that one.
		if (InterlockedExchange(&Slot->Busy, 1) != 0) {
			return EXCEPTION_CONTINUE_SEARCH;
		}
	}

	Slot->Sequence = 0;
	Slot->Code = Record->ExceptionCode;
	Slot->ThreadId = ThreadId;
	Slot->Address = Record->ExceptionAddress;
	Slot->ParameterCount = Record->NumberParameters;

	if (Record->NumberParameters >= 2) {
		Slot->Parameters[0] = Record->ExceptionInformation[0];
		Slot->Parameters[1] = Record->ExceptionInformation[1];
	}

	RtlCopyMemory(&Slot->Context, Info->ContextRecord, sizeof(Slot->Context));
	Slot->Sequence = Sequence;
	InterlockedExchange(&Slot->Busy, 0);
	return EXCEPTION_CONTINUE_SEARCH;
}

//
// The last exception which the current thread saved, if it has Code.
//
STATIC BOOLEAN KexpTakeSavedException(
	IN	ULONG	Code)
{
	ULONG ThreadId = KEX_CURRENT_THREAD_ID();
	KEX_SAVED_EXCEPTION *Best = NULL;
	ULONG Index;

	for (Index = 0; Index < KEX_SAVED_EXCEPTIONS; ++Index) {
		KEX_SAVED_EXCEPTION *Slot = &SavedExceptions[Index];

		if (Slot->Busy == 0 && Slot->Sequence != 0 && Slot->ThreadId == ThreadId &&
			(Best == NULL || (LONG) (Slot->Sequence - Best->Sequence) > 0)) {

			Best = Slot;
		}
	}

	if (Best == NULL || Best->Code != Code) {
		return FALSE;
	}

	LastException.Address = Best->Address;
	LastException.ParameterCount = Best->ParameterCount;
	LastException.Parameters[0] = Best->Parameters[0];
	LastException.Parameters[1] = Best->Parameters[1];
	RtlCopyMemory(&SavedContext, &Best->Context, sizeof(SavedContext));
	return TRUE;
}

#ifdef _M_X64
#  define KEX_CONTEXT_SP(Context)	((Context)->Rsp)
#else
#  define KEX_CONTEXT_SP(Context)	((Context)->Esp)
#endif

#ifdef _M_X64

//
// What __try needs, and ntdll exports without its import library knowing. Found
// at startup, since a crash is no time to walk the list of modules.
//
typedef EXCEPTION_DISPOSITION (__cdecl *PKEX_C_SPECIFIC_HANDLER) (
	struct _EXCEPTION_RECORD	*ExceptionRecord,
	void						*EstablisherFrame,
	struct _CONTEXT				*ContextRecord,
	struct _DISPATCHER_CONTEXT	*DispatcherContext);

STATIC PKEX_C_SPECIFIC_HANDLER KexpCSpecificHandler = NULL;

// The analyzer wants the annotations of excpt.h repeated.
#pragma warning(suppress: 28251)
EXCEPTION_DISPOSITION __cdecl __C_specific_handler(
	struct _EXCEPTION_RECORD	*ExceptionRecord,
	void						*EstablisherFrame,
	struct _CONTEXT				*ContextRecord,
	struct _DISPATCHER_CONTEXT	*DispatcherContext)
{
	if (KexpCSpecificHandler == NULL) {
		return ExceptionContinueSearch;
	}

	return KexpCSpecificHandler(ExceptionRecord, EstablisherFrame, ContextRecord, DispatcherContext);
}

#endif

//
// The return addresses above the place of the exception. Only for the thread
// which got the exception: the limits of another stack are not known here.
//
STATIC ULONG KexpWalkStack(
	OUT	PVOID	*Frames,
	IN	ULONG	MaximumFrames)
{
	ULONG_PTR Low = CrashStackLow;
	ULONG_PTR High = CrashStackHigh;
	ULONG Count = 0;

	if (KEX_CONTEXT_SP(&SavedContext) < Low || KEX_CONTEXT_SP(&SavedContext) >= High) {
		return 0;
	}

#ifdef _M_X64
	while (Count < MaximumFrames) {
		DWORD64 ImageBase = 0;
		DWORD64 EstablisherFrame = 0;
		PVOID HandlerData = NULL;
		PRUNTIME_FUNCTION Function;
		ULONG_PTR PreviousSp = SavedContext.Rsp;

		if (SavedContext.Rip == 0 || SavedContext.Rsp < Low || SavedContext.Rsp > High - sizeof(ULONG_PTR)) {
			break;
		}

		Frames[Count++] = (PVOID) SavedContext.Rip;
		Function = RtlLookupFunctionEntry(SavedContext.Rip, &ImageBase, NULL);

		if (Function != NULL) {
			__try {
				RtlVirtualUnwind(UNW_FLAG_NHANDLER, ImageBase, SavedContext.Rip, Function, &SavedContext,
								 &HandlerData, &EstablisherFrame, NULL);
			}
#pragma warning(suppress: 6320)		// any fault while unwinding a damaged stack ends the walk
			__except (EXCEPTION_EXECUTE_HANDLER) {
				break;
			}
		} else if (Count == 1) {
			// Without unwind data, only the place of the exception can be a leaf
			// function, or a jump to nowhere.
			SavedContext.Rip = *(PDWORD64) SavedContext.Rsp;
			SavedContext.Rsp += sizeof(DWORD64);
		} else {
			break;
		}

		if (SavedContext.Rsp <= PreviousSp) {
			break;
		}
	}
#else
	{
		ULONG_PTR Frame = SavedContext.Ebp;

		Frames[Count++] = (PVOID) SavedContext.Eip;

		while (Count < MaximumFrames && (Frame & 3) == 0 && Frame >= Low && Frame <= High - 2 * sizeof(ULONG_PTR)) {
			ULONG_PTR Next = ((PULONG_PTR) Frame)[0];
			ULONG_PTR ReturnAddress = ((PULONG_PTR) Frame)[1];

			if (ReturnAddress == 0) {
				break;
			}

			Frames[Count++] = (PVOID) ReturnAddress;

			if (Next <= Frame) {
				break;
			}

			Frame = Next;
		}
	}
#endif

	return Count;
}

STATIC DECLSPEC_NOINLINE VOID KexpLogFrame(
	IN	ULONG	Number,
	IN	PVOID	Address)
{
	MEMORY_BASIC_INFORMATION Region;
	KEX8_IMAGE_NAME ImageName;
	UNICODE_STRING BaseName;

	if (NT_SUCCESS(NtQueryVirtualMemory(
			NtCurrentProcess(), Address, MemoryBasicInformation, &Region, sizeof(Region), NULL)) &&
		NT_SUCCESS(KexQueryImageName(Address, &ImageName))) {

		KexGetBaseName(&ImageName.Name, &BaseName);
		KexLog("  #%lu %wZ+0x%Ix\n", Number, &BaseName, (ULONG_PTR) Address - (ULONG_PTR) Region.AllocationBase);
	} else {
		KexLog("  #%lu %p\n", Number, Address);
	}
}

STATIC VOID KexpLogCrash(
	IN	ULONG	Code)
{
	PVOID Address = LastException.Address;
	MEMORY_BASIC_INFORMATION Region;
	KEX8_IMAGE_NAME ImageName;
	UNICODE_STRING BaseName;
	ULONG_PTR Offset;

	if (NT_SUCCESS(NtQueryVirtualMemory(
			NtCurrentProcess(), Address, MemoryBasicInformation, &Region, sizeof(Region), NULL)) &&
		NT_SUCCESS(KexQueryImageName(Address, &ImageName))) {

		KexGetBaseName(&ImageName.Name, &BaseName);
		Offset = (ULONG_PTR) Address - (ULONG_PTR) Region.AllocationBase;

		if (Code == 0xC0000005UL && LastException.ParameterCount >= 2) {
			KexLog("Unhandled exception 0x%08lx at %wZ+0x%Ix (%hs of %p)\n", Code, &BaseName, Offset,
				   LastException.Parameters[0] == 0 ? "read" : LastException.Parameters[0] == 8 ? "execution" : "write",
				   (PVOID) LastException.Parameters[1]);
		} else {
			KexLog("Unhandled exception 0x%08lx at %wZ+0x%Ix\n", Code, &BaseName, Offset);
		}
	} else {
		KexLog("Unhandled exception 0x%08lx at %p\n", Code, Address);
	}
}

STATIC VOID KexpWriteCrashReport(
	VOID)
{
	PVOID Frames[KEX_CRASH_FRAMES];
	ULONG Count;
	ULONG Index;

	KexpLogCrash(CrashCode);

	// The first one is the place of the exception, which is logged already.
	Count = KexpWalkStack(Frames, ARRAYSIZE(Frames));

	for (Index = 1; Index < Count; ++Index) {
		KexpLogFrame(Index, Frames[Index]);
	}
}

STATIC NTSTATUS NTAPI KexpCrashReportThread(
	IN	PVOID	Parameter)
{
	UNREFERENCED_PARAMETER(Parameter);

	KexpWriteCrashReport();
	return STATUS_SUCCESS;
}

//
// The thread can be held up by the loader lock, if that is what the crash left
// behind, and the process must end anyway.
//
STATIC VOID KexpWriteCrashReportOnNewThread(
	VOID)
{
	HANDLE Thread = NULL;
	LARGE_INTEGER Timeout;

	if (NT_SUCCESS(RtlCreateUserThread(
			NtCurrentProcess(), NULL, FALSE, 0, 0, 0,
			(PVOID) KexpCrashReportThread, NULL, &Thread, NULL))) {

		Timeout.QuadPart = -30000000LL;
		NtWaitForSingleObject(Thread, FALSE, &Timeout);
		NtClose(Thread);
	}
}

STATIC NTSTATUS NTAPI Ext_NtTerminateProcess(
	IN	HANDLE		ProcessHandle OPTIONAL,
	IN	NTSTATUS	ExitStatus)
{
	//
	// Only the last exception of the thread which ends the process is the reason
	// it ends, and only if it has the code the process ends with. Exceptions in
	// the walk of the stack are not saved any more.
	//

	if ((ProcessHandle == NULL || ProcessHandle == NtCurrentProcess()) &&
		KexpIsSeriousCode((ULONG) ExitStatus) &&
		InterlockedExchange(&Reported, 1) == 0) {

		PNT_TIB Tib = (PNT_TIB) NtCurrentTeb();

		InterlockedExchange(&Reporting, 1);

		if (!KexpTakeSavedException((ULONG) ExitStatus)) {
			return OriginalNtTerminateProcess(ProcessHandle, ExitStatus);
		}

		CrashCode = (ULONG) ExitStatus;
		CrashStackLow = (ULONG_PTR) Tib->StackLimit;
		CrashStackHigh = (ULONG_PTR) Tib->StackBase;

		if (CrashCode == (ULONG) STATUS_STACK_OVERFLOW) {
			KexpWriteCrashReportOnNewThread();
		} else {
			KexpWriteCrashReport();
		}
	}

	return OriginalNtTerminateProcess(ProcessHandle, ExitStatus);
}

VOID KexInstallCrashLog(
	VOID)
{
	NTSTATUS Status;

#ifdef _M_X64
	{
		ANSI_STRING Name = RTL_CONSTANT_STRING("__C_specific_handler");
		PLDR_DATA_TABLE_ENTRY Ntdll = KexFindLoadedModule(L"ntdll.dll");

		if (Ntdll != NULL) {
			LdrGetProcedureAddress(Ntdll->DllBase, &Name, 0, (PVOID *) &KexpCSpecificHandler);
		}
	}
#endif

	Status = KexHkHookSyscall(
		(PVOID) NtTerminateProcess,
		(PVOID) Ext_NtTerminateProcess,
		(PVOID *) &OriginalNtTerminateProcess);

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not hook NtTerminateProcess (0x%08lx)\n", Status);
		return;
	}

	RtlAddVectoredExceptionHandler(1, KexpVectoredHandler);
}
