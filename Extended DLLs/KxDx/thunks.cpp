#include "d2ex.h"

//
// A proxy starts with { vtable, native object }. The forwarding thunk for slot N
// loads the native object into `this` and jumps to slot N of the native vtable.
// The stack is not touched, so on x86 the native (stdcall) method cleans it up.
//

#define THUNK_SIZE 32

static BYTE* ThunkMemory;
static INIT_ONCE ThunkOnce = INIT_ONCE_STATIC_INIT;

static void WriteThunk(BYTE* Thunk, UINT Slot)
{
	DWORD Displacement = Slot * sizeof(void*);

#ifdef _WIN64
	static const BYTE Code[] = {
		0x48, 0x8B, 0x49, 0x08,			// mov rcx, [rcx+8]		; this = proxy->Native
		0x48, 0x8B, 0x01,				// mov rax, [rcx]		; native vtable
		0xFF, 0xA0						// jmp [rax+disp32]
	};
#else
	static const BYTE Code[] = {
		0x8B, 0x44, 0x24, 0x04,			// mov eax, [esp+4]		; proxy
		0x8B, 0x40, 0x04,				// mov eax, [eax+4]		; proxy->Native
		0x89, 0x44, 0x24, 0x04,			// mov [esp+4], eax		; this = proxy->Native
		0x8B, 0x08,						// mov ecx, [eax]		; native vtable
		0xFF, 0xA1						// jmp [ecx+disp32]
	};
#endif

	memcpy(Thunk, Code, sizeof(Code));
	memcpy(Thunk + sizeof(Code), &Displacement, sizeof(Displacement));
}

static BOOL CALLBACK CreateThunks(PINIT_ONCE Once, PVOID Parameter, PVOID* Context)
{
	SIZE_T Size = DC2_SLOT_COUNT * THUNK_SIZE;
	DWORD OldProtect;
	BYTE* Memory;
	UINT Slot;

	Memory = (BYTE*)VirtualAlloc(NULL, Size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	if (!Memory)
		return FALSE;

	for (Slot = 0; Slot < DC2_SLOT_COUNT; Slot++)
		WriteThunk(Memory + Slot * THUNK_SIZE, Slot);

	VirtualProtect(Memory, Size, PAGE_EXECUTE_READ, &OldProtect);
	FlushInstructionCache(GetCurrentProcess(), Memory, Size);

	ThunkMemory = Memory;
	return TRUE;
}

void* GetForwardThunk(UINT Slot)
{
	if (Slot >= DC2_SLOT_COUNT || !InitOnceExecuteOnce(&ThunkOnce, CreateThunks, NULL, NULL))
		return NULL;

	return ThunkMemory + Slot * THUNK_SIZE;
}
