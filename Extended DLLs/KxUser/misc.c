#include "kxuserp.h"

DECLARE_HANDLE(HSYNTHETICPOINTERDEVICE);

// Windows SDK 10.0.17763 (RS5) and newer declare these in winuser.h.
#ifndef NTDDI_WIN10_RS5
typedef enum {
	POINTER_FEEDBACK_DEFAULT = 1,
	POINTER_FEEDBACK_INDIRECT = 2,
	POINTER_FEEDBACK_NONE = 3
} POINTER_FEEDBACK_MODE;

typedef struct tagPOINTER_TYPE_INFO {
	POINTER_INPUT_TYPE type;
	union {
		POINTER_TOUCH_INFO touchInfo;
		POINTER_PEN_INFO penInfo;
	} DUMMYUNIONNAME;
} POINTER_TYPE_INFO, *PPOINTER_TYPE_INFO;
#endif

BOOL WINAPI GetProcessUIContextInformation(
	IN	HANDLE							ProcessHandle,
	OUT	PPROCESS_UICONTEXT_INFORMATION	UIContextInformation)
{
	if (!UIContextInformation) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	UIContextInformation->UIContext = PROCESS_UICONTEXT_DESKTOP;
	UIContextInformation->Flags = PROCESS_UIF_NONE;

	return TRUE;
}

//
static BOOL WindowCoordinateDiffers(LONG First, LONG Second)
{
	LONGLONG Difference = (LONGLONG) First - Second;
	return Difference < -1 || Difference > 1;
}

// A window which the system has snapped (Windows 7 and later) stays in the normal
// state, but keeps the position it had before as the one it will be restored to.
// Every other way of moving a normal window changes that position too, so the two
// differ exactly when the window is arranged, which is what Windows 10 keeps a flag
// for. The position in the placement is in workspace coordinates, unless the window
// is a tool window. One pixel is allowed for the rounding of scaled coordinates.
//
BOOL WINAPI IsWindowArranged(
	IN	HWND	Window)
{
	WINDOWPLACEMENT Placement;
	RECT Current;
	RECT Normal;

	if (!GetWindowRect(Window, &Current)) {
		return FALSE;
	}

	if ((GetWindowLongW(Window, GWL_STYLE) & WS_CHILD) || IsZoomed(Window) || IsIconic(Window)) {
		return FALSE;
	}

	Placement.length = sizeof(Placement);

	if (!GetWindowPlacement(Window, &Placement)) {
		return FALSE;
	}

	Normal = Placement.rcNormalPosition;

	if (!(GetWindowLongW(Window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
		MONITORINFO MonitorInfo;

		MonitorInfo.cbSize = sizeof(MonitorInfo);

		if (!GetMonitorInfoW(MonitorFromWindow(Window, MONITOR_DEFAULTTONEAREST), &MonitorInfo)) {
			return FALSE;
		}

		OffsetRect(&Normal,
				   MonitorInfo.rcWork.left - MonitorInfo.rcMonitor.left,
				   MonitorInfo.rcWork.top - MonitorInfo.rcMonitor.top);
	}

	return WindowCoordinateDiffers(Current.left, Normal.left) || WindowCoordinateDiffers(Current.top, Normal.top) ||
		WindowCoordinateDiffers(Current.right, Normal.right) || WindowCoordinateDiffers(Current.bottom, Normal.bottom);
}

//
// Synthetic pointer input is not supported on Windows 8.1.
//

HSYNTHETICPOINTERDEVICE WINAPI CreateSyntheticPointerDevice(
	IN	POINTER_INPUT_TYPE		PointerType,
	IN	ULONG					MaxCount,
	IN	POINTER_FEEDBACK_MODE	Mode)
{
	SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
	return NULL;
}

BOOL WINAPI InjectSyntheticPointerInput(
	IN	HSYNTHETICPOINTERDEVICE		Device,
	IN	const POINTER_TYPE_INFO*	PointerInfo,
	IN	UINT32						Count)
{
	SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
	return FALSE;
}

VOID WINAPI DestroySyntheticPointerDevice(
	IN	HSYNTHETICPOINTERDEVICE	Device)
{
	SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
}
