///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxthemep.h
//
// Abstract:
//
//     Private header of KxTheme.dll, the extended uxtheme for Windows 8.1.
//
//     Programs get their "uxtheme.dll" imports rewritten to "kxtheme.dll" by
//     KxDll.dll. KxTheme forwards every Windows 8.1 uxtheme export back to
//     uxtheme (forwards.c) and implements the functions which only exist in
//     later versions of Windows (exported through kxtheme.def).
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Kex8Nt.h>
#include <Kex8.h>
#include <Uxtheme.h>

// Exports are declared in kxtheme.def.
#define KXTHEMEAPI