///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     window.c
//
// Abstract:
//
//     Creating windows.
//
//     WS_EX_TOPMOST means nothing for a child window, but a child window
//     created with it keeps the bit for good (SetWindowPos with
//     HWND_NOTOPMOST does not clear it), and DXGI of Windows 8.1 refuses any
//     swap chain for such a window with DXGI_ERROR_INVALID_CALL. Chromium sets
//     the bit on every widget which floats (menus, popups) even when the
//     widget is a child, as in programs which embed CEF: Steam puts its menus
//     into windows of its own. On Windows 10 Chromium draws through
//     DirectComposition and never needs such a swap chain; here it does, the
//     swap chain fails, and the browser process can wait for the frame of
//     that window forever (Steam hangs and restarts its steamwebhelper).
//
//     So a child window is created without the bit.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxuserp.h"

STATIC DWORD KexpChildExStyle(
	IN	DWORD	ExStyle,
	IN	DWORD	Style)
{
	if ((Style & WS_CHILD) && (ExStyle & WS_EX_TOPMOST)) {
		ExStyle &= ~WS_EX_TOPMOST;
	}

	return ExStyle;
}

HWND WINAPI Ext_CreateWindowExW(
	IN	DWORD		ExStyle,
	IN	PCWSTR		ClassName,
	IN	PCWSTR		WindowName,
	IN	DWORD		Style,
	IN	INT			X,
	IN	INT			Y,
	IN	INT			Width,
	IN	INT			Height,
	IN	HWND		Parent,
	IN	HMENU		Menu,
	IN	HINSTANCE	Instance,
	IN	PVOID		Parameter)
{
	return CreateWindowExW(
		KexpChildExStyle(ExStyle, Style), ClassName, WindowName, Style,
		X, Y, Width, Height, Parent, Menu, Instance, Parameter);
}
KEX_REPLACEMENT(Ext_CreateWindowExW, 48)

HWND WINAPI Ext_CreateWindowExA(
	IN	DWORD		ExStyle,
	IN	PCSTR		ClassName,
	IN	PCSTR		WindowName,
	IN	DWORD		Style,
	IN	INT			X,
	IN	INT			Y,
	IN	INT			Width,
	IN	INT			Height,
	IN	HWND		Parent,
	IN	HMENU		Menu,
	IN	HINSTANCE	Instance,
	IN	PVOID		Parameter)
{
	return CreateWindowExA(
		KexpChildExStyle(ExStyle, Style), ClassName, WindowName, Style,
		X, Y, Width, Height, Parent, Menu, Instance, Parameter);
}
KEX_REPLACEMENT(Ext_CreateWindowExA, 48)
