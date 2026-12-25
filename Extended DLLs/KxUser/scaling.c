#include "kxuserp.h"

STATIC DPI_AWARENESS_CONTEXT ContextFromProcessAwareness(
	IN	PROCESS_DPI_AWARENESS	DpiAwareness)
{
	switch (DpiAwareness) {
	case PROCESS_DPI_UNAWARE:
		return DPI_AWARENESS_CONTEXT_UNAWARE;
	case PROCESS_SYSTEM_DPI_AWARE:
		return DPI_AWARENESS_CONTEXT_SYSTEM_AWARE;
	case PROCESS_PER_MONITOR_DPI_AWARE:
		return DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE;
	default:
		return NULL;
	}
}

// DPI awareness of a process (NULL: the current one). Unaware if it cannot be queried.
STATIC PROCESS_DPI_AWARENESS GetProcessAwareness(
	IN	HANDLE	Process)
{
	PROCESS_DPI_AWARENESS DpiAwareness = PROCESS_DPI_UNAWARE;

	if (FAILED(GetProcessDpiAwareness(Process, &DpiAwareness))) {
		return PROCESS_DPI_UNAWARE;
	}

	return DpiAwareness;
}

// DPI awareness of the process that owns a process ID; Windows 8.1 can query other processes too.
STATIC PROCESS_DPI_AWARENESS GetProcessIdAwareness(
	IN	DWORD	ProcessId)
{
	PROCESS_DPI_AWARENESS DpiAwareness;
	HANDLE Process;

	if (ProcessId == GetCurrentProcessId()) {
		return GetProcessAwareness(NULL);
	}

	Process = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, ProcessId);
	if (!Process) {
		Process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, ProcessId);
	}

	if (!Process) {
		return PROCESS_DPI_UNAWARE;
	}

	DpiAwareness = GetProcessAwareness(Process);
	CloseHandle(Process);
	return DpiAwareness;
}

BOOL WINAPI AreDpiAwarenessContextsEqual(
	IN	DPI_AWARENESS_CONTEXT	Value1,
	IN	DPI_AWARENESS_CONTEXT	Value2)
{
	return (Value1 == Value2);
}

BOOL WINAPI IsValidDpiAwarenessContext(
	IN	DPI_AWARENESS_CONTEXT	Value)
{
	switch (DPI_CTX(Value)) {
	case DPI_CTX_UNAWARE:
	case DPI_CTX_UNAWARE_GDISCALED:
	case DPI_CTX_SYSTEM_AWARE:
	case DPI_CTX_PER_MONITOR_AWARE:
	case DPI_CTX_PER_MONITOR_AWARE_V2:
		return TRUE;
	default:
		return FALSE;
	}
}

DPI_AWARENESS WINAPI GetAwarenessFromDpiAwarenessContext(
	IN	DPI_AWARENESS_CONTEXT	Value)
{
	switch (DPI_CTX(Value)) {
	case DPI_CTX_UNAWARE:
	case DPI_CTX_UNAWARE_GDISCALED:
		return DPI_AWARENESS_UNAWARE;
	case DPI_CTX_SYSTEM_AWARE:
		return DPI_AWARENESS_SYSTEM_AWARE;
	case DPI_CTX_PER_MONITOR_AWARE:
	case DPI_CTX_PER_MONITOR_AWARE_V2:
		return DPI_AWARENESS_PER_MONITOR_AWARE;
	default:
		return DPI_AWARENESS_INVALID;
	}
}

UINT WINAPI GetDpiFromDpiAwarenessContext(
	IN	DPI_AWARENESS_CONTEXT	Value)
{
	switch (DPI_CTX(Value)) {
	case DPI_CTX_SYSTEM_AWARE:
		return GetDpiForSystem();
	case DPI_CTX_PER_MONITOR_AWARE:
	case DPI_CTX_PER_MONITOR_AWARE_V2:
		// Per-monitor contexts are not tied to a single DPI value.
		return 0;
	default:
		return USER_DEFAULT_SCREEN_DPI;
	}
}

//
// Windows 8.1 only has per-process DPI awareness, so the thread-level
// functions below operate on the whole process.
//

DPI_AWARENESS_CONTEXT WINAPI GetThreadDpiAwarenessContext(
	VOID)
{
	return ContextFromProcessAwareness(GetProcessAwareness(NULL));
}

// Applies a DPI awareness context to the process. E_INVALIDARG for an unknown context;
// E_ACCESSDENIED if the awareness is already set (by the manifest or an earlier call).
STATIC HRESULT SetProcessAwarenessFromContext(
	IN	DPI_AWARENESS_CONTEXT	DpiContext)
{
	PROCESS_DPI_AWARENESS DpiAwareness;

	switch (DPI_CTX(DpiContext)) {
	case DPI_CTX_UNAWARE:
	case DPI_CTX_UNAWARE_GDISCALED:
		DpiAwareness = PROCESS_DPI_UNAWARE;
		break;
	case DPI_CTX_SYSTEM_AWARE:
		DpiAwareness = PROCESS_SYSTEM_DPI_AWARE;
		break;
	case DPI_CTX_PER_MONITOR_AWARE:
	case DPI_CTX_PER_MONITOR_AWARE_V2:
		DpiAwareness = PROCESS_PER_MONITOR_DPI_AWARE;
		break;
	default:
		return E_INVALIDARG;
	}

	return SetProcessDpiAwareness(DpiAwareness);
}

// As in Windows 10, fails once the process awareness has been set, including to the same value.
BOOL WINAPI SetProcessDpiAwarenessContext(
	IN	DPI_AWARENESS_CONTEXT	DpiContext)
{
	HRESULT Result;

	Result = SetProcessAwarenessFromContext(DpiContext);
	if (FAILED(Result)) {
		SetLastError((Result == E_INVALIDARG) ? ERROR_INVALID_PARAMETER :
					 (Result == E_ACCESSDENIED) ? ERROR_ACCESS_DENIED : HRESULT_CODE(Result));
		return FALSE;
	}

	return TRUE;
}

// In Windows 10 this changes only the calling thread and never fails because of the
// process setting. Here it can only change the process awareness, and keeps reporting
// success when that is already fixed.
DPI_AWARENESS_CONTEXT WINAPI SetThreadDpiAwarenessContext(
	IN	DPI_AWARENESS_CONTEXT	DpiContext)
{
	DPI_AWARENESS_CONTEXT OldContext;

	OldContext = GetThreadDpiAwarenessContext();

	if (SetProcessAwarenessFromContext(DpiContext) == E_INVALIDARG) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	return OldContext;
}

DPI_AWARENESS_CONTEXT WINAPI GetWindowDpiAwarenessContext(
	IN	HWND	Window)
{
	DWORD WindowProcessId;

	if (!GetWindowThreadProcessId(Window, &WindowProcessId)) {
		return NULL;
	}

	return ContextFromProcessAwareness(GetProcessIdAwareness(WindowProcessId));
}

UINT WINAPI GetDpiForSystem(
	VOID)
{
	PROCESS_DPI_AWARENESS DpiAwareness = PROCESS_DPI_UNAWARE;
	HDC DeviceContext;
	INT LogPixelsX;

	GetProcessDpiAwareness(NULL, &DpiAwareness);
	if (DpiAwareness == PROCESS_DPI_UNAWARE) {
		return USER_DEFAULT_SCREEN_DPI;
	}

	DeviceContext = GetDC(NULL);
	if (!DeviceContext) {
		return USER_DEFAULT_SCREEN_DPI;
	}

	LogPixelsX = GetDeviceCaps(DeviceContext, LOGPIXELSX);
	ReleaseDC(NULL, DeviceContext);

	// Callers divide by this value, so never return 0.
	return (LogPixelsX > 0) ? LogPixelsX : USER_DEFAULT_SCREEN_DPI;
}

//
// As in Windows 10, the result depends on the DPI awareness of the window:
// 96 for unaware windows, the system DPI for system-aware ones, and the DPI of
// the monitor the window is on for per-monitor-aware ones.
//
UINT WINAPI GetDpiForWindow(
	IN	HWND	Window)
{
	DWORD WindowProcessId;
	UINT DpiX;
	UINT DpiY;

	if (!GetWindowThreadProcessId(Window, &WindowProcessId)) {
		SetLastError(ERROR_INVALID_WINDOW_HANDLE);
		return 0;
	}

	switch (GetProcessIdAwareness(WindowProcessId)) {
	case PROCESS_PER_MONITOR_DPI_AWARE:
		if (SUCCEEDED(GetDpiForMonitor(MonitorFromWindow(Window, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &DpiX, &DpiY)) && DpiX) {
			return DpiX;
		}
		return GetDpiForSystem();
	case PROCESS_SYSTEM_DPI_AWARE:
		return GetDpiForSystem();
	default:
		return USER_DEFAULT_SCREEN_DPI;
	}
}

//
// Exported by shcore.dll on Windows 10, but missing from the Windows 8.1 one.
// The taskbar and notification area always use the system DPI on 8.1.
//
UINT WINAPI GetDpiForShellUIComponent(
	IN	SHELL_UI_COMPONENT	Component)
{
	switch (Component) {
	case SHELL_UI_COMPONENT_TASKBARS:
	case SHELL_UI_COMPONENT_NOTIFICATIONAREA:
	case SHELL_UI_COMPONENT_DESKBAND:
		return GetDpiForSystem();
	default:
		return 0;
	}
}

// The system DPI as the given process sees it: DPI-unaware processes are virtualized to 96.
ULONG WINAPI GetSystemDpiForProcess(
	IN	HANDLE	Process)
{
	PROCESS_DPI_AWARENESS DpiAwareness = PROCESS_DPI_UNAWARE;

	if (!Process || Process == GetCurrentProcess()) {
		return GetDpiForSystem();
	}

	if (FAILED(GetProcessDpiAwareness(Process, &DpiAwareness))) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return 0;
	}

	return (DpiAwareness == PROCESS_DPI_UNAWARE) ? USER_DEFAULT_SCREEN_DPI : GetDpiForSystem();
}

BOOL WINAPI AdjustWindowRectExForDpi(
	IN OUT	LPRECT	Rect,
	IN		DWORD	WindowStyle,
	IN		BOOL	HasMenu,
	IN		DWORD	WindowExStyle,
	IN		UINT	Dpi)
{
	RECT Frame = { 0 };
	UINT SystemDpi;

	if (!Rect) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	// Measure the non-client frame at system DPI, then scale it to the
	// requested DPI. The client rectangle itself is already in that DPI.
	if (!AdjustWindowRectEx(&Frame, WindowStyle, HasMenu, WindowExStyle)) {
		return FALSE;
	}

	SystemDpi = GetDpiForSystem();

	Rect->left += MulDiv(Frame.left, Dpi, SystemDpi);
	Rect->top += MulDiv(Frame.top, Dpi, SystemDpi);
	Rect->right += MulDiv(Frame.right, Dpi, SystemDpi);
	Rect->bottom += MulDiv(Frame.bottom, Dpi, SystemDpi);

	return TRUE;
}

BOOL WINAPI EnableNonClientDpiScaling(
	IN	HWND	Window)
{
	return TRUE;
}

DPI_HOSTING_BEHAVIOR WINAPI GetThreadDpiHostingBehavior(
	VOID)
{
	return DPI_HOSTING_BEHAVIOR_DEFAULT;
}

DPI_HOSTING_BEHAVIOR WINAPI GetWindowDpiHostingBehavior(
	IN	HWND	Window)
{
	return DPI_HOSTING_BEHAVIOR_DEFAULT;
}

DPI_HOSTING_BEHAVIOR WINAPI SetThreadDpiHostingBehavior(
	IN	DPI_HOSTING_BEHAVIOR	Value)
{
	return DPI_HOSTING_BEHAVIOR_DEFAULT;
}
