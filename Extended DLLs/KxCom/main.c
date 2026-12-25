///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     main.c
//
// Abstract:
//
//     Entry point of KxCom.dll, the extended combase for Windows 8.1.
//
//     Programs get their "combase.dll" imports rewritten to "kxcom.dll" by
//     KxDll.dll. KxCom forwards every Windows 8.1 combase export back to
//     combase (forwards.c) and implements the missing Windows 10 runtime
//     classes plus the RoGetActivationFactory/RoActivateInstance hooks.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>

BOOL WINAPI DllMain(
	IN	HINSTANCE	InstanceHandle,
	IN	DWORD		Reason,
	IN	LPVOID		Reserved)
{
	UNREFERENCED_PARAMETER(Reserved);

	if (Reason == DLL_PROCESS_ATTACH) {
		DisableThreadLibraryCalls(InstanceHandle);
	}

	return TRUE;
}
