///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     handle.c
//
// Abstract:
//
//     CompareObjectHandles (Windows 10 1607).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

KXBASEAPI BOOL WINAPI CompareObjectHandles(
	IN	HANDLE	FirstObjectHandle,
	IN	HANDLE	SecondObjectHandle)
{
	NTSTATUS Status;

	Status = NtCompareObjects(FirstObjectHandle, SecondObjectHandle);

	if (NT_SUCCESS(Status)) {
		return TRUE;
	}

	if (Status == STATUS_NOT_SAME_OBJECT) {
		// RtlNtStatusToDosError does not recognize STATUS_NOT_SAME_OBJECT (it
		// was added in Windows 10), so set the Win32 error directly.
		RtlSetLastWin32Error(ERROR_NOT_SAME_OBJECT);
	} else {
		RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
	}

	return FALSE;
}