///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxuiap.h
//
// Abstract:
//
//     Private header of KxUia.dll, the extended UIAutomationCore for Windows 8.1.
//
//     Programs get their "uiautomationcore.dll" imports rewritten to "kxuia.dll"
//     by KxDll.dll. KxUia forwards every Windows 8.1 uiautomationcore export back
//     to uiautomationcore (forwards.c) and stubs the Windows 10 functions that
//     Windows 8.1 does not have.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Windows.h>
#include <oleauto.h>
#include <unknwn.h>

//
// Windows 10 (1709) UI Automation types, absent from the Windows 8.1 SDK.
//

typedef enum NotificationKind {
	NotificationKind_ItemAdded,
	NotificationKind_ItemRemoved,
	NotificationKind_ActionCompleted,
	NotificationKind_ActionAborted,
	NotificationKind_Other
} NotificationKind;

typedef enum NotificationProcessing {
	NotificationProcessing_ImportantAll,
	NotificationProcessing_ImportantMostRecent,
	NotificationProcessing_All,
	NotificationProcessing_MostRecent,
	NotificationProcessing_CurrentThenMostRecent
} NotificationProcessing;

typedef struct UiaChangeInfo {
	int		uiaId;
	VARIANT	payload;
	VARIANT	extraInfo;
} UiaChangeInfo;
