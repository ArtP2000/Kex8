///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxverp.h
//
// Abstract:
//
//     Private header of KxVer.dll, the extended version.dll for Windows 8.1.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Windows.h>
#include <winver.h>

//
// Goes after a replacement function. The /export directive in forwards.c names
// it without the __stdcall decoration of x86, which the linker only resolves
// in .def files.
//
#ifdef _M_X64
#  define KEX_REPLACEMENT(Name, ArgumentBytes)
#else
#  define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#endif

//
// Mirrors the VS_VERSION_INFO structure returned by GetFileVersionInfoW. The
// resource starts with the three WORDs, the "VS_VERSION_INFO" key and then the
// fixed file info (DWORD-aligned), which is the part we rewrite.
//
typedef struct _VERHEAD {
	WORD				wTotLen;
	WORD				wValLen;
	WORD				wType;
	WCHAR				szKey[(sizeof("VS_VERSION_INFO") + 3) & ~3];
	VS_FIXEDFILEINFO	vsf;
} VERHEAD;
