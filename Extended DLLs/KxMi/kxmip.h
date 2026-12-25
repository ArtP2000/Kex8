///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxmip.h
//
// Abstract:
//
//     Private header of KxMi.dll, the extended Windows Lockdown Policy (wldp)
//     DLL for Windows 8.1.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Windows.h>

//
// Windows 10 (1607) lockdown mode enumeration, absent from the Windows 8.1 SDK.
//
typedef enum WLDP_WINDOWS_LOCKDOWN_MODE {
	WLDP_WINDOWS_LOCKDOWN_MODE_UNLOCKED = 0,
	WLDP_WINDOWS_LOCKDOWN_MODE_TRIAL = 1,
	WLDP_WINDOWS_LOCKDOWN_MODE_LOCKED = 2,
	WLDP_WINDOWS_LOCKDOWN_MODE_MAX = 3
} WLDP_WINDOWS_LOCKDOWN_MODE;
