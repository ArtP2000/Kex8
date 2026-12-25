///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     KexDllMain.c
//
// Abstract:
//
//     Shared entry point for the extended DLLs (KxBase, KxNt, KxUser,
//     KxTheme, ...). It only disables thread attach/detach callouts; the
//     extended DLLs have no per-thread state.
//
//     KxDll.dll has its own DllMain (it is a verifier provider) and does not
//     use this file.
//
///////////////////////////////////////////////////////////////////////////////

#include <Kex8Nt.h>

BOOL WINAPI DllMain(
	IN	PVOID	DllBase,
	IN	ULONG	Reason,
	IN	PVOID	Reserved)
{
	UNREFERENCED_PARAMETER(Reserved);

	if (Reason == DLL_PROCESS_ATTACH) {
		LdrDisableThreadCalloutsForDll(DllBase);
	}

	return TRUE;
}