///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     Kex8Elevation.h
//
// Abstract:
//
//     Kex8 for programs which a Kex8 program starts with elevation ("Run as
//     administrator", or a program which asks for it in its manifest). Such a
//     process is created by the Application Information service, not by the
//     program, so the propagation of KxDll\propagte.c never sees it, and the
//     program cannot prepare it either: the handle it gets does not allow that.
//
//     So the program asks Kex8Svc, just before the elevation, to give the file
//     an entry of its own for a short while: the same IFEO entry Kex8Cfg makes,
//     marked with KEX_Temporary, with the settings the program would hand to a
//     child of its own. The elevated process finds it like any other entry, and
//     says so (Consumed); Kex8Svc then removes it. An entry nobody used goes
//     away after KEX8_ELEVATION_LIFETIME_MS, and when the service starts or stops.
//
//     A file which has an entry of its own keeps it: what the user chose wins,
//     as it does for a child.
//
//     The pipe is \\.\pipe\Kex8Svc. A request is one KEX8_ELEVATION_REQUEST, the
//     answer one ULONG, a Win32 error code.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#define KEX8_ELEVATION_PIPE_NT		L"\\Device\\NamedPipe\\Kex8Svc"
#define KEX8_ELEVATION_PIPE_WIN32	L"\\\\.\\pipe\\Kex8Svc"

#define KEX8_ELEVATION_MAGIC		0x4C45384BUL	// "K8EL"
#define KEX8_ELEVATION_VERSION		1

#define KEX8_ELEVATION_REGISTER		1		// Path is about to be started elevated
#define KEX8_ELEVATION_CONSUMED		2		// Path has started with its temporary entry

#define KEX8_ELEVATION_PATH_CCH		512
#define KEX8_ELEVATION_LIFETIME_MS	60000

// The marker of a temporary entry, a REG_DWORD in the subkey of the file.
#define KEX8_IFEO_TEMPORARY			L"KEX_Temporary"

typedef struct _KEX8_ELEVATION_REQUEST {
	ULONG	Magic;
	ULONG	Version;
	ULONG	Command;
	ULONG	Reserved;

	// What a child gets (KEX8_INHERITED), for KEX8_ELEVATION_REGISTER.
	ULONG	WinVerSpoof;	// KEX8_WINVER_*
	ULONG	Verbose;
	ULONG	DisableTls13;
	ULONG	EnableD3D12;
	ULONG	DWriteMode;		// KEX8_DWMODE_*
	ULONG	Spare;

	// Full DOS path of the EXE, null-terminated.
	WCHAR	Path[KEX8_ELEVATION_PATH_CCH];
} KEX8_ELEVATION_REQUEST;
