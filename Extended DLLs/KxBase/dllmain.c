///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dllmain.c
//
// Abstract:
//
//     Entry point of KxBase.dll.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

VOID KexConsoleProcessAttach(
	VOID);

BOOL WINAPI DllMain(
	IN	PVOID	DllBase,
	IN	ULONG	Reason,
	IN	PVOID	Reserved)
{
	UNREFERENCED_PARAMETER(Reserved);

	if (Reason == DLL_PROCESS_ATTACH) {
		LdrDisableThreadCalloutsForDll(DllBase);
		KexConsoleProcessAttach();
	}

	return TRUE;
}
