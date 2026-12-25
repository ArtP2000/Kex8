///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxadvapip.h
//
// Abstract:
//
//     Private header of KxAdvapi.dll, the extended advapi32 for Windows 8.1.
//
//     Programs get their "advapi32.dll" imports rewritten to "kxadvapi.dll" by
//     KxDll.dll. KxAdvapi forwards every Windows 8.1 advapi32 export back to
//     advapi32 (forwards.c) and replaces or adds functions as needed.
//
//     A function which also exists in advapi32 is called Ext_<name> here and
//     is exported by forwards.c with the ordinal of the original. A function
//     which does not exist in advapi32 goes into kxadvapi.def.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Kex8Nt.h>
#include <Kex8.h>

//
// Goes after an Ext_ function. The /export directive in forwards.c names it
// without the __stdcall decoration of x86, which the linker only resolves in
// .def files. ArgumentBytes is the size of the parameters of the function.
//

#ifdef _M_X64
#  define KEX_REPLACEMENT(Name, ArgumentBytes)
#else
#  define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#endif

//
// KxDll.dll exports used by the extended DLLs.
//

__declspec(dllimport) VOID NTAPI KexPropagateIntoChild(
	IN	LPPROCESS_INFORMATION	ProcessInformation,
	IN	BOOLEAN					ForcedSuspension);
