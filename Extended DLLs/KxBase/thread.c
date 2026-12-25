///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     thread.c
//
// Abstract:
//
//     Thread-related functions missing from the Windows 8.1 kernel32.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

//
// SetThreadDescription (Windows 10 1607)
//
// The Windows 8.1 kernel has no thread names (ThreadNameInformation), so the
// description cannot be stored. It is purely informational (it is used by
// debuggers and profilers), so we report success instead of failing; many
// programs (Chromium, Rust, Qt...) call it on every thread they create and
// some treat a failure as an error.
//
KXBASEAPI HRESULT WINAPI SetThreadDescription(
	IN	HANDLE	ThreadHandle,
	IN	PCWSTR	ThreadDescription)
{
	NTSTATUS Status;
	UNICODE_STRING Description;

	RtlInitUnicodeString(&Description, ThreadDescription);

	Status = NtSetInformationThread(
		ThreadHandle,
		ThreadNameInformation,
		&Description,
		sizeof(Description));

	if (Status == STATUS_INVALID_INFO_CLASS) {
		return S_OK;
	}

	return HRESULT_FROM_NT(Status);
}

//
// GetThreadDescription (Windows 10 1607)
//
// Since thread names cannot be stored on Windows 8.1, every thread has an
// empty description. The caller frees the returned string with LocalFree.
//
// The string is allocated from the process heap: that is exactly what
// LocalAlloc(LMEM_FIXED) does on Windows 8.1, and LocalFree accepts it.
// (KxBase must not link kernel32.lib - see KxBase.vcxproj.)
//
KXBASEAPI HRESULT WINAPI GetThreadDescription(
	IN	HANDLE	ThreadHandle,
	OUT	PWSTR	*ThreadDescription)
{
	PWSTR Description;

	UNREFERENCED_PARAMETER(ThreadHandle);

	*ThreadDescription = NULL;

	Description = (PWSTR) RtlAllocateHeap(RtlProcessHeap(), 0, sizeof(WCHAR));

	if (!Description) {
		return E_OUTOFMEMORY;
	}

	Description[0] = '\0';
	*ThreadDescription = Description;
	return S_OK;
}

//
// CPU-set functions (Windows 10). CPU Sets do not exist prior to Windows 10,
// so the "selected CPU sets" are always empty.
//

KXBASEAPI BOOL WINAPI SetThreadSelectedCpuSets(
	IN	HANDLE	ThreadHandle,
	IN	PULONG	CpuSetIds,
	IN	ULONG	NumberOfCpuSetIds)
{
	UNREFERENCED_PARAMETER(ThreadHandle);

	if (CpuSetIds == NULL && NumberOfCpuSetIds != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI SetThreadSelectedCpuSetMasks(
	IN	HANDLE			ThreadHandle,
	IN	PGROUP_AFFINITY	CpuSetMasks,
	IN	ULONG			NumberOfCpuSetMasks)
{
	UNREFERENCED_PARAMETER(ThreadHandle);

	if (CpuSetMasks == NULL && NumberOfCpuSetMasks != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI GetThreadSelectedCpuSets(
	IN	HANDLE	ThreadHandle,
	OUT	PULONG	CpuSetIds,
	IN	ULONG	CpuSetIdArraySize,
	OUT	PULONG	ReturnCount)
{
	UNREFERENCED_PARAMETER(ThreadHandle);

	*ReturnCount = 0;

	if (CpuSetIds == NULL && CpuSetIdArraySize != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI GetThreadSelectedCpuSetMasks(
	IN	HANDLE			ThreadHandle,
	OUT	PGROUP_AFFINITY	CpuSetMasks,
	IN	ULONG			CpuSetMaskArraySize,
	OUT	PULONG			ReturnCount)
{
	UNREFERENCED_PARAMETER(ThreadHandle);

	*ReturnCount = 0;

	if (CpuSetMasks == NULL && CpuSetMaskArraySize != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

#define KEX_THREAD_POWER_THROTTLING		3

//
// ThreadPowerThrottling arrived with Windows 10. There is nothing to throttle on
// Windows 8.1, and programs such as llama.cpp print warnings when it fails.
//
BOOL WINAPI Ext_SetThreadInformation(
	IN	HANDLE	Thread,
	IN	INT		InformationClass,
	IN	PVOID	Information,
	IN	DWORD	Size)
{
	if (InformationClass == KEX_THREAD_POWER_THROTTLING) {
		return TRUE;
	}

	return SetThreadInformation(Thread, (THREAD_INFORMATION_CLASS) InformationClass, Information, Size);
}
KEX_REPLACEMENT(Ext_SetThreadInformation, 16)

//
// QueueUserAPC2 (Windows 11). A special user-mode APC, which interrupts a thread
// that is not waiting, needs the kernel of Windows 10. Refusing the flag is how a
// program finds that out: the .NET runtime tries one and goes on without.
//
KXBASEAPI BOOL WINAPI QueueUserAPC2(
	IN	PAPCFUNC	ApcRoutine,
	IN	HANDLE		Thread,
	IN	ULONG_PTR	Data,
	IN	DWORD		Flags)
{
	if (Flags != 0) {
		RtlSetLastWin32Error(ERROR_NOT_SUPPORTED);
		return FALSE;
	}

	return QueueUserAPC(ApcRoutine, Thread, Data);
}
