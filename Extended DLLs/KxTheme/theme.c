///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     theme.c
//
// Abstract:
//
//     Theme-related functions missing from the Windows 8.1 uxtheme.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxthemep.h"

//
// OpenThemeDataForDpi (Windows 10 1607)
//
// Windows 8.1 has no per-DPI theme data, so the DPI parameter is ignored and
// the call is simply forwarded to OpenThemeData.
//
KXTHEMEAPI HTHEME WINAPI OpenThemeDataForDpi(
	IN	HWND	Window,
	IN	PCWSTR	ClassList,
	IN	UINT	Dpi)
{
	UNREFERENCED_PARAMETER(Dpi);

	return OpenThemeData(Window, ClassList);
}