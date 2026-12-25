///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     main.c
//
// Abstract:
//
//     Entry point of KxDx.dll, the extended d3d11/d3d12/d2d1 for Windows 8.1.
//
//     Programs get their "d3d11.dll", "d3d12.dll" and "d2d1.dll" imports
//     rewritten to "kxdx.dll" by KxDll.dll. KxDx forwards the d3d11 exports
//     back to d3d11 (forwards.c), implements the missing D3D12 stubs and the
//     Direct2D 1.3 layer on top of 8.1's Direct2D 1.2.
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
