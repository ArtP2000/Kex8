///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     wow64.c
//
// Abstract:
//
//     IsWow64Process2 (Windows 10 1511).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

KXBASEAPI BOOL WINAPI IsWow64Process2(
	IN	HANDLE	ProcessHandle,
	OUT	PUSHORT	ProcessMachine,
	OUT	PUSHORT	NativeMachine)
{
	BOOL Wow64Process;

	if (ProcessMachine == NULL) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	if (!IsWow64Process(ProcessHandle, &Wow64Process)) {
		return FALSE;
	}

	*ProcessMachine = Wow64Process ? IMAGE_FILE_MACHINE_I386 : IMAGE_FILE_MACHINE_UNKNOWN;

	if (NativeMachine != NULL) {
#ifdef _M_X64
		*NativeMachine = IMAGE_FILE_MACHINE_AMD64;
#else
		BOOL SelfWow64;

		// A 32-bit process knows the machine only by whether it runs under WOW64.
		if (IsWow64Process(GetCurrentProcess(), &SelfWow64)) {
			*NativeMachine = SelfWow64 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386;
		} else {
			*NativeMachine = IMAGE_FILE_MACHINE_UNKNOWN;
		}
#endif
	}

	return TRUE;
}