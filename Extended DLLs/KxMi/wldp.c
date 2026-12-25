///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     wldp.c
//
// Abstract:
//
//     WldpQueryWindowsLockdownMode, which Windows 8.1's wldp.dll does not have
//     (it was added in Windows 10 1607). Programs call it to detect S mode; on
//     Windows 8.1 there is no such lockdown, so we report UNLOCKED. Everything
//     else wldp.dll exports is forwarded by forwards.c.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxmip.h"

HRESULT WINAPI WldpQueryWindowsLockdownMode(
	OUT	WLDP_WINDOWS_LOCKDOWN_MODE *LockdownMode)
{
	if (LockdownMode == NULL) {
		return E_POINTER;
	}

	*LockdownMode = WLDP_WINDOWS_LOCKDOWN_MODE_UNLOCKED;
	return S_OK;
}
