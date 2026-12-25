///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     ntinfo.c
//
// Abstract:
//
//     Information classes of the process and thread functions which only newer
//     versions of Windows know, for programs which go straight to ntdll. The
//     real function always goes first: only what it refuses is answered here.
//
//     Only what is true is reported. A mitigation policy which Windows 8.1 does
//     not have is off, so a query says so, but a request to turn one on keeps
//     failing: the program must not believe it is protected when it is not.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxntp.h"

#define KEX_PROCESS_MITIGATION_POLICY		52
#define KEX_PROCESS_SUBSYSTEM_INFORMATION	75
#define KEX_PROCESS_POWER_THROTTLING_STATE	77
#define KEX_THREAD_POWER_THROTTLING_STATE	49

#define KEX_SUBSYSTEM_INFORMATION_TYPE_WIN32	0

//
// The first policy which the Windows 8.1 kernel does not know. It answers
// STATUS_NOT_SUPPORTED for those, and for the DEP policy of a 64-bit process too,
// which it does know, so only the number tells them apart.
//
#define KEX_FIRST_POLICY_ABOVE_8_1				9

KXNTAPI NTSTATUS NTAPI Ext_NtQueryInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	OUT	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL)
{
	NTSTATUS Status;

	Status = NtQueryInformationProcess(
		ProcessHandle,
		ProcessInformationClass,
		ProcessInformation,
		ProcessInformationLength,
		ReturnLength);

	if (NT_SUCCESS(Status)) {
		return Status;
	}

	if (ProcessInformationClass == KEX_PROCESS_SUBSYSTEM_INFORMATION &&
		Status == STATUS_INVALID_INFO_CLASS &&
		ProcessInformationLength >= sizeof(ULONG)) {

		*(PULONG) ProcessInformation = KEX_SUBSYSTEM_INFORMATION_TYPE_WIN32;

		if (ReturnLength != NULL) {
			*ReturnLength = sizeof(ULONG);
		}

		return STATUS_SUCCESS;
	}

	// { Policy, Flags }
	if (ProcessInformationClass == KEX_PROCESS_MITIGATION_POLICY &&
		Status == STATUS_NOT_SUPPORTED &&
		ProcessInformationLength == 2 * sizeof(ULONG) &&
		((PULONG) ProcessInformation)[0] >= KEX_FIRST_POLICY_ABOVE_8_1) {

		((PULONG) ProcessInformation)[1] = 0;

		if (ReturnLength != NULL) {
			*ReturnLength = 2 * sizeof(ULONG);
		}

		return STATUS_SUCCESS;
	}

	return Status;
}

KEX_REPLACEMENT(Ext_NtQueryInformationProcess, 20)

KXNTAPI NTSTATUS NTAPI Ext_ZwQueryInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	OUT	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL)
{
	return Ext_NtQueryInformationProcess(ProcessHandle, ProcessInformationClass, ProcessInformation, ProcessInformationLength, ReturnLength);
}

KEX_REPLACEMENT(Ext_ZwQueryInformationProcess, 20)

//
// A hint for the scheduler, which Windows 8.1 has no use for.
//
KXNTAPI NTSTATUS NTAPI Ext_NtSetInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	IN	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength)
{
	NTSTATUS Status;

	Status = NtSetInformationProcess(ProcessHandle, ProcessInformationClass, ProcessInformation, ProcessInformationLength);

	if (Status == STATUS_INVALID_INFO_CLASS && ProcessInformationClass == KEX_PROCESS_POWER_THROTTLING_STATE) {
		return STATUS_SUCCESS;
	}

	return Status;
}

KEX_REPLACEMENT(Ext_NtSetInformationProcess, 16)

KXNTAPI NTSTATUS NTAPI Ext_ZwSetInformationProcess(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	IN	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength)
{
	return Ext_NtSetInformationProcess(ProcessHandle, ProcessInformationClass, ProcessInformation, ProcessInformationLength);
}

KEX_REPLACEMENT(Ext_ZwSetInformationProcess, 16)

//
// The Windows 8.1 kernel cannot keep a name for a thread, see SetThreadDescription
// in KxBase. Asked for one, a thread has an empty name, as if none was ever set.
//
KXNTAPI NTSTATUS NTAPI Ext_NtQueryInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	OUT	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL)
{
	NTSTATUS Status;

	Status = NtQueryInformationThread(
		ThreadHandle,
		ThreadInformationClass,
		ThreadInformation,
		ThreadInformationLength,
		ReturnLength);

	if (Status == STATUS_INVALID_INFO_CLASS && ThreadInformationClass == ThreadNameInformation) {
		if (ReturnLength != NULL) {
			*ReturnLength = sizeof(UNICODE_STRING);
		}

		if (ThreadInformationLength < sizeof(UNICODE_STRING)) {
			return STATUS_INFO_LENGTH_MISMATCH;
		}

		RtlZeroMemory(ThreadInformation, sizeof(UNICODE_STRING));
		return STATUS_SUCCESS;
	}

	return Status;
}

KEX_REPLACEMENT(Ext_NtQueryInformationThread, 20)

KXNTAPI NTSTATUS NTAPI Ext_ZwQueryInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	OUT	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL)
{
	return Ext_NtQueryInformationThread(ThreadHandle, ThreadInformationClass, ThreadInformation, ThreadInformationLength, ReturnLength);
}

KEX_REPLACEMENT(Ext_ZwQueryInformationThread, 20)

KXNTAPI NTSTATUS NTAPI Ext_NtSetInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	IN	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength)
{
	NTSTATUS Status;

	Status = NtSetInformationThread(ThreadHandle, ThreadInformationClass, ThreadInformation, ThreadInformationLength);

	if (Status == STATUS_INVALID_INFO_CLASS &&
		(ThreadInformationClass == ThreadNameInformation || ThreadInformationClass == KEX_THREAD_POWER_THROTTLING_STATE)) {

		return STATUS_SUCCESS;
	}

	return Status;
}

KEX_REPLACEMENT(Ext_NtSetInformationThread, 16)

KXNTAPI NTSTATUS NTAPI Ext_ZwSetInformationThread(
	IN	HANDLE	ThreadHandle,
	IN	ULONG	ThreadInformationClass,
	IN	PVOID	ThreadInformation,
	IN	ULONG	ThreadInformationLength)
{
	return Ext_NtSetInformationThread(ThreadHandle, ThreadInformationClass, ThreadInformation, ThreadInformationLength);
}

KEX_REPLACEMENT(Ext_ZwSetInformationThread, 16)
