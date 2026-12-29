///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     KexShlEx.h
//
// Abstract:
//
//     Shared declarations for KexShlEx, the Kex8 shell extension. It adds a
//     "Kex8" tab to the property sheet of .exe, .msi and .lnk files, so a user
//     can enable/disable Kex8 for a program by editing its IFEO key.
//
//     Unlike VxKex NEXT's KexShlEx, this one is self-contained: no MLS, no
//     KexComm/KexGui/KxCfgHlp infrastructure. It talks to the registry layout
//     that the Kex8 core (KxDll) actually reads.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <prsht.h>
#include <wchar.h>
#include <string.h>

#include "IfeoConfig.h"

#ifndef STATIC
#  define STATIC static
#endif

// {26316A17-69AF-4878-A8CD-4F0C7DFF0576}
#define CLSID_KEXSHLEX_STR L"{26316A17-69AF-4878-A8CD-4F0C7DFF0576}"

//
// Object implementing both IShellExtInit and IShellPropSheetExt. The first
// vtable pointer is the IShellExtInit interface; the second is the
// IShellPropSheetExt interface (offset sizeof(PVOID)).
//
typedef struct KEXSHLEX {
	IShellExtInitVtbl		*pShellExtInitVtbl;
	IShellPropSheetExtVtbl	*pShellPropSheetExtVtbl;
	LONG					RefCount;
	WCHAR					ExeFullPath[MAX_PATH];
	WCHAR					ExeBaseName[MAX_PATH];
} KEXSHLEX;

extern HMODULE g_hModule;
extern LONG g_DllRefCount;

//
// shlext.c
//

HRESULT ShlExCreateInstance(
	IN	REFIID	RefIID,
	OUT	void	**ObjectOut);

ULONG ShlExObjectAddRef(
	IN	KEXSHLEX	*This);

ULONG ShlExObjectRelease(
	IN	KEXSHLEX	*This);

//
// config.c
//

BOOL ShlExReadKexDir(
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch);

BOOL ShlExIsFileAllowed(
	IN	PCWSTR	ExeFullPath);

BOOL ShlExApplyEnabledState(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	BOOL	DisableForChild,
	IN	BOOL	EnableD3D12,
	IN	BOOL	EnableVulkanSync2,
	IN	BOOL	EnableVkd3d);

HRESULT ShlExRegisterServer(
	VOID);

HRESULT ShlExUnregisterServer(
	VOID);

//
// propsheet.c
//

INT_PTR CALLBACK ShlExDialogProc(
	IN	HWND	Window,
	IN	UINT	Message,
	IN	WPARAM	WParam,
	IN	LPARAM	LParam);

UINT CALLBACK ShlExPropSheetCallback(
	IN		HWND				Window,
	IN		UINT				Message,
	IN OUT	LPPROPSHEETPAGE		PropSheetPage);
