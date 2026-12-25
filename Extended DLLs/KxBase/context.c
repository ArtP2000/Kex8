///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     context.c
//
// Abstract:
//
//     InitializeContext2 (Windows 10 1709).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

KXBASEAPI BOOL WINAPI InitializeContext2(
	IN	PVOID		Buffer,
	IN	DWORD		ContextFlags,
	OUT	PCONTEXT	*Context,
	OUT	PDWORD		Length,
	IN	ULONG64		CompactionMask)
{
	NTSTATUS Status;
	ULONG OriginalLength;
	PCONTEXT_EX ContextEx;

	UNREFERENCED_PARAMETER(CompactionMask);

	OriginalLength = *Length;

	//
	// CONTEXT_XSTATE works as it is on Windows 8.1. Only a compacted XSTATE area
	// is new, and that is what the mask asks for: without it the area simply
	// has the standard layout, which any reader of the context can handle.
	//

	Status = RtlGetExtendedContextLength(ContextFlags, Length);

	if (!NT_SUCCESS(Status)) {
		RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
		return FALSE;
	}

	if (Buffer == NULL || OriginalLength < *Length) {
		RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
		return FALSE;
	}

	Status = RtlInitializeExtendedContext(Buffer, ContextFlags, &ContextEx);

	if (!NT_SUCCESS(Status)) {
		RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
		return FALSE;
	}

	*Context = (PCONTEXT) ((PBYTE) ContextEx + ContextEx->Legacy.Offset);
	return TRUE;
}