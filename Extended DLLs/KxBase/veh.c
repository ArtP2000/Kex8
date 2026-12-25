///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     veh.c
//
// Abstract:
//
//     Vectored exception handlers of programs.
//
//     While it activates COM objects, the RPC runtime of Windows 8.1 raises
//     exceptions such as 0x800706B5 (RPC_S_UNKNOWN_IF) and handles them itself. A
//     vectored handler sees them first. The one of the faulthandler module of
//     Python takes any exception with the error bit for a fatal one and walks the
//     stacks of all Python threads while they are running, which crashes it now
//     and then, in the middle of a program which would have gone on working.
//
//     So what such a handler is given leaves out these exceptions. Handlers of
//     Windows DLLs do not come through here. The exception is recognized by its
//     code and by being raised in a Windows DLL (which is RaiseException for a
//     program as well, so a program which raises such a code itself would not see
//     it in its own handler either).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

#define KEX_VEH_SLOTS		16

#define KEX_RPC_ERROR_FIRST	1700
#define KEX_RPC_ERROR_LAST	1830

STATIC PVECTORED_EXCEPTION_HANDLER volatile g_Handlers[KEX_VEH_SLOTS];
STATIC PVOID volatile g_Registrations[KEX_VEH_SLOTS];
STATIC LONG volatile g_SlotUsed[KEX_VEH_SLOTS];

STATIC BOOL IsRpcFailureOfWindows(
	IN	CONST EXCEPTION_RECORD	*Record)
{
	DWORD Code = Record->ExceptionCode;

	return ((Code & 0xFFFF0000) == 0x80070000 &&
			(Code & 0xFFFF) >= KEX_RPC_ERROR_FIRST &&
			(Code & 0xFFFF) <= KEX_RPC_ERROR_LAST &&
			AshModuleIsWindowsModule(Record->ExceptionAddress));
}

STATIC LONG CallHandler(
	IN	ULONG				Slot,
	IN	PEXCEPTION_POINTERS	Pointers)
{
	PVECTORED_EXCEPTION_HANDLER Handler = g_Handlers[Slot];

	if (Handler == NULL || IsRpcFailureOfWindows(Pointers->ExceptionRecord)) {
		return EXCEPTION_CONTINUE_SEARCH;
	}

	return Handler(Pointers);
}

#define VEH_WRAPPER(Index) \
	STATIC LONG NTAPI Wrapper##Index(PEXCEPTION_POINTERS Pointers) { return CallHandler(Index, Pointers); }

VEH_WRAPPER(0)  VEH_WRAPPER(1)  VEH_WRAPPER(2)  VEH_WRAPPER(3)
VEH_WRAPPER(4)  VEH_WRAPPER(5)  VEH_WRAPPER(6)  VEH_WRAPPER(7)
VEH_WRAPPER(8)  VEH_WRAPPER(9)  VEH_WRAPPER(10) VEH_WRAPPER(11)
VEH_WRAPPER(12) VEH_WRAPPER(13) VEH_WRAPPER(14) VEH_WRAPPER(15)

STATIC CONST PVECTORED_EXCEPTION_HANDLER Wrappers[KEX_VEH_SLOTS] = {
	Wrapper0,  Wrapper1,  Wrapper2,  Wrapper3,
	Wrapper4,  Wrapper5,  Wrapper6,  Wrapper7,
	Wrapper8,  Wrapper9,  Wrapper10, Wrapper11,
	Wrapper12, Wrapper13, Wrapper14, Wrapper15,
};

//
// With no slot free, a handler is simply registered as it is.
//
PVOID WINAPI Ext_AddVectoredExceptionHandler(
	IN	ULONG						First,
	IN	PVECTORED_EXCEPTION_HANDLER	Handler)
{
	ULONG Slot;

	for (Slot = 0; Slot < KEX_VEH_SLOTS; ++Slot) {
		if (InterlockedCompareExchange(&g_SlotUsed[Slot], 1, 0) == 0) {
			PVOID Registration;

			g_Handlers[Slot] = Handler;
			Registration = AddVectoredExceptionHandler(First, Wrappers[Slot]);

			if (Registration == NULL) {
				g_Handlers[Slot] = NULL;
				InterlockedExchange(&g_SlotUsed[Slot], 0);
				return NULL;
			}

			g_Registrations[Slot] = Registration;
			return Registration;
		}
	}

	return AddVectoredExceptionHandler(First, Handler);
}
KEX_REPLACEMENT(Ext_AddVectoredExceptionHandler, 8)

ULONG WINAPI Ext_RemoveVectoredExceptionHandler(
	IN	PVOID	Registration)
{
	ULONG Result = RemoveVectoredExceptionHandler(Registration);
	ULONG Slot;

	if (Result != 0 && Registration != NULL) {
		for (Slot = 0; Slot < KEX_VEH_SLOTS; ++Slot) {
			if (g_Registrations[Slot] == Registration) {
				g_Registrations[Slot] = NULL;
				g_Handlers[Slot] = NULL;
				InterlockedExchange(&g_SlotUsed[Slot], 0);
				break;
			}
		}
	}

	return Result;
}
KEX_REPLACEMENT(Ext_RemoveVectoredExceptionHandler, 4)
