#pragma once

#define IDD_ADVANCED_OPTIONS	200
#define IDC_ADVANCED_D3D12	201
#define IDC_ADVANCED_SYNC2	202
#define IDC_ADVANCED_VKD3D	203

#ifndef RC_INVOKED
#include <windows.h>

typedef struct _KEX_ADVANCED_OPTIONS {
	BOOL EnableD3D12;
	BOOL EnableVulkanSync2;
	BOOL EnableVkd3d;
} KEX_ADVANCED_OPTIONS;

VOID KexReadAdvancedOptions(
	IN	PCWSTR					Program,
	OUT	KEX_ADVANCED_OPTIONS	*Options);

// Returns TRUE when the dialog changed the pending options.
BOOL KexEditAdvancedOptions(
	IN		HINSTANCE				Instance,
	IN		HWND					Parent,
	IN		PCWSTR					Program,
	IN OUT	KEX_ADVANCED_OPTIONS	*Options);
#endif
