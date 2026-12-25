///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     hook.c
//
// Abstract:
//
//     Hooking of ntdll system call stubs.
//
//     Windows 8.1 is not updated with new ntdll stub layouts anymore, so we can
//     recognize the exact stub code and copy it into a trampoline, which is
//     then used to call the original system service. No system call numbers
//     have to be looked up (VxKex NEXT reads them from ntdll.dll on disk at
//     every process start), and no hand-written syscall code is needed.
//
//     Known Windows 8.1 stub layouts:
//
//       x64 (16-byte aligned, 16-byte slots):
//         4C 8B D1          mov r10, rcx
//         B8 xx xx xx xx    mov eax, <service number>
//         0F 05             syscall
//         C3                ret
//
//       x86 under WOW64:
//         B8 xx xx xx xx    mov eax, <service number>
//         64 FF 15 C0 00 00 00    call dword ptr fs:[0C0h]
//         C2 xx xx          ret <n>
//
//       native x86 (32-bit Windows 8.1):
//         B8 xx xx xx xx    mov eax, <service number>
//         E8 03 00 00 00    call +3 (the sysenter thunk below)
//         C2 xx xx          ret <n>
//         8B D4             mov edx, esp
//         0F 34             sysenter
//         C3                ret
//
//     An x64 stub can also have been replaced before this process started, by
//     the parent. The sandbox of Chromium does that for NtMapViewOfSection:
//
//         48 B8 xx xx xx xx xx xx xx xx    mov rax, <address of its handler>
//         FF E0                            jmp rax
//
//     and on native x86:
//
//         B8 xx xx xx xx    mov eax, <service number>
//         BA xx xx xx xx    mov edx, <address of its handler>
//         FF E2             jmp edx
//
//     Hooking that stub simply puts Kex8 in front of the existing hook.
//
//     Other programs, antivirus software above all, put a jump of their own at
//     the start of a stub:
//
//         E9 xx xx xx xx                   jmp <rel32>
//         FF 25 00 00 00 00 <address>      jmp qword ptr [rip+0]   (x64)
//
//     The code behind a relative jump usually comes back into the stub right
//     after those five bytes, so Kex8 must not write past them either. On x64
//     its own jump is then a relative one as well, to a relay near ntdll which
//     jumps on to the hook. The trampoline jumps to the other program's code,
//     which still does what it did. An absolute jump takes as much room as the
//     one of Kex8 and is copied as it is.
//
//     All of them are position independent (the native x86 call is relative to
//     code that is copied along with it), so a byte-for-byte copy works.
//
//     These routines are meant for use during process initialization only
//     (from the verifier provider callback), when there is only one thread.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define TRAMPOLINE_AREA_SIZE	0x1000
#define TRAMPOLINE_SLOT_SIZE	32

STATIC PBYTE TrampolineArea = NULL;
STATIC ULONG TrampolineAreaUsed = 0;

#ifdef _M_X64
#  define NEAR_AREA_SIZE		0x1000
#  define NEAR_SLOT_SIZE		32

STATIC PBYTE NearArea = NULL;
STATIC ULONG NearAreaUsed = 0;
#endif

//
// Returns the destination of a jump written by KexHkBuildJump, or NULL if the
// code is something else.
//
PVOID KexHkGetJumpDestination(
	IN	CONST BYTE	*Code)
{
#ifdef _M_X64
	if (Code[0] == 0xFF && Code[1] == 0x25 && *(ULONG UNALIGNED *) &Code[2] == 0) {
		return *(PVOID UNALIGNED *) &Code[6];
	}
#else
	if (Code[0] == 0x68 && Code[5] == 0xC3) {
		return *(PVOID UNALIGNED *) &Code[1];
	}
#endif

	return NULL;
}

//
// Copy a system call stub into executable memory, so that it can be used to
// call the original system service after the stub itself has been hooked.
//
STATIC NTSTATUS KexpCreateSyscallTrampoline(
	IN	PVOID	SyscallStub,
	IN	ULONG	StubLength,
	OUT	PVOID	*Trampoline)
{
	NTSTATUS Status;
	ULONG OldProtect;
	PBYTE Slot;

	if (TrampolineArea == NULL) {
		PVOID BaseAddress;
		SIZE_T RegionSize;

		BaseAddress = NULL;
		RegionSize = TRAMPOLINE_AREA_SIZE;

		Status = NtAllocateVirtualMemory(
			NtCurrentProcess(),
			&BaseAddress,
			0,
			&RegionSize,
			MEM_RESERVE | MEM_COMMIT,
			PAGE_EXECUTE_READ);

		if (!NT_SUCCESS(Status)) {
			return Status;
		}

		TrampolineArea = (PBYTE) BaseAddress;
	}

	if (TrampolineAreaUsed + TRAMPOLINE_SLOT_SIZE > TRAMPOLINE_AREA_SIZE) {
		return STATUS_NO_MEMORY;
	}

	Slot = TrampolineArea + TrampolineAreaUsed;

	Status = KexProtectMemory(TrampolineArea, TRAMPOLINE_AREA_SIZE, PAGE_READWRITE, &OldProtect);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	memset(Slot, 0xCC, TRAMPOLINE_SLOT_SIZE);
	memcpy(Slot, SyscallStub, StubLength);

	Status = KexProtectMemory(TrampolineArea, TRAMPOLINE_AREA_SIZE, PAGE_EXECUTE_READ, &OldProtect);

	if (!NT_SUCCESS(Status)) {
		//
		// The stub is already in the slot, but handing it out while the page
		// might not be executable is unsafe. Make a best-effort attempt to
		// restore execute permission and do not advance the slot counter, so
		// the next caller simply reuses this slot.
		//

		ULONG IgnoredProtect;
		KexProtectMemory(TrampolineArea, TRAMPOLINE_AREA_SIZE, PAGE_EXECUTE_READ, &IgnoredProtect);
		return Status;
	}

	NtFlushInstructionCache(NtCurrentProcess(), Slot, TRAMPOLINE_SLOT_SIZE);

	TrampolineAreaUsed += TRAMPOLINE_SLOT_SIZE;
	*Trampoline = Slot;
	return STATUS_SUCCESS;
}

#ifdef _M_X64

//
// A slot which a relative jump at Near, in ntdll, can reach. It is taken above
// ntdll: the DLLs of Windows lie below it, at the same addresses in every
// process, and one of them which has not been loaded yet would find its place
// taken. The area is looked for once.
//
STATIC NTSTATUS KexpGetNearSlot(
	IN	PVOID	Near,
	OUT	PBYTE	*Slot)
{
	if (NearArea == NULL) {
		MEMORY_BASIC_INFORMATION Info;
		PIMAGE_NT_HEADERS Headers;
		ULONG_PTR Try;
		ULONG_PTR Highest = (ULONG_PTR) Near + 0x7FF00000;

		if (!NT_SUCCESS(NtQueryVirtualMemory(NtCurrentProcess(), Near, MemoryBasicInformation, &Info, sizeof(Info), NULL)) ||
			(Headers = RtlImageNtHeader(Info.AllocationBase)) == NULL) {

			return STATUS_NO_MEMORY;
		}

		Try = ((ULONG_PTR) Info.AllocationBase + Headers->OptionalHeader.SizeOfImage + 0xFFFF) & ~(ULONG_PTR) 0xFFFF;

		if (Highest > 0x7FFFFFFE0000 - NEAR_AREA_SIZE) {
			Highest = 0x7FFFFFFE0000 - NEAR_AREA_SIZE;
		}

		for (; Try <= Highest; Try += 0x10000) {
			PVOID BaseAddress = (PVOID) Try;
			SIZE_T RegionSize = NEAR_AREA_SIZE;

			if (NT_SUCCESS(NtAllocateVirtualMemory(
					NtCurrentProcess(), &BaseAddress, 0, &RegionSize,
					MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READ))) {

				NearArea = (PBYTE) BaseAddress;
				break;
			}
		}

		if (NearArea == NULL) {
			return STATUS_NO_MEMORY;
		}
	}

	if (NearAreaUsed + NEAR_SLOT_SIZE > NEAR_AREA_SIZE) {
		return STATUS_NO_MEMORY;
	}

	*Slot = NearArea + NearAreaUsed;
	NearAreaUsed += NEAR_SLOT_SIZE;
	return STATUS_SUCCESS;
}

#endif

//
// The stub starts with a relative jump of another program (see the top of this
// file). The same five bytes are replaced, and nothing after them.
//
STATIC NTSTATUS KexpHookOverRelativeJump(
	IN	PBYTE	SyscallStub,
	IN	PVOID	Detour,
	OUT	PVOID	*Original)
{
	NTSTATUS Status;
	PBYTE Target = SyscallStub + 5 + *(LONG UNALIGNED *) &SyscallStub[1];
	BYTE Patch[5];

#ifdef _M_X64
	PBYTE Slot;
	BYTE Code[NEAR_SLOT_SIZE];

	Status = KexpGetNearSlot(SyscallStub, &Slot);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	// The trampoline goes where the stub went, the relay to the hook.
	memset(Code, 0xCC, sizeof(Code));
	KexHkBuildJump(Target, Code);
	KexHkBuildJump(Detour, Code + 16);

	Status = KexWriteCode(Slot, Code, sizeof(Code));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	*Original = Slot;
	Patch[0] = 0xE9;
	*(LONG UNALIGNED *) &Patch[1] = (LONG) ((Slot + 16) - (SyscallStub + 5));
#else
	BYTE Jump[5];
	PBYTE Trampoline;

	//
	// The trampoline is the same jump, which has to be computed from where it
	// ends up: put in place first, then corrected.
	//

	Jump[0] = 0xE9;
	*(LONG UNALIGNED *) &Jump[1] = 0;
	Status = KexpCreateSyscallTrampoline(Jump, sizeof(Jump), (PVOID *) &Trampoline);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	*(LONG UNALIGNED *) &Jump[1] = (LONG) (Target - (Trampoline + 5));
	Status = KexWriteCode(Trampoline, Jump, sizeof(Jump));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	*Original = Trampoline;
	Patch[0] = 0xE9;
	*(LONG UNALIGNED *) &Patch[1] = (LONG) ((PBYTE) Detour - (SyscallStub + 5));
#endif

	return KexWriteCode(SyscallStub, Patch, sizeof(Patch));
}

//
// Put Detour in front of an exported function of a DLL of Windows, which can then
// be called through *Original. Only a start which is known to be safe is touched:
//
//   x86  the hot-patch form of the DLLs of Windows: "mov edi, edi" with five
//        bytes of padding in front. The padding gets a jump to Detour and the
//        "mov edi, edi" a short jump to it; the original goes on after it.
//   x64  Prologue: the instructions the caller knows the function to start
//        with (PrologueLength bytes, at least KEX_JUMP_SIZE, none of them
//        relative to the instruction pointer). They are copied in front of a
//        jump back, and replaced with the jump to Detour.
//
// Meant for a DLL which has just been mapped, before anything can call it.
//
NTSTATUS KexHkHookFunction(
	IN	PVOID		Function,
	IN	PVOID		Detour,
	IN	CONST BYTE	*Prologue,
	IN	ULONG		PrologueLength,
	OUT	PVOID		*Original)
{
	PBYTE Code = (PBYTE) Function;

#ifdef _M_X64
	NTSTATUS Status;
	BYTE Trampoline[TRAMPOLINE_SLOT_SIZE];
	BYTE Patch[TRAMPOLINE_SLOT_SIZE];

	if (PrologueLength < KEX_JUMP_SIZE || PrologueLength + KEX_JUMP_SIZE > TRAMPOLINE_SLOT_SIZE ||
		memcmp(Code, Prologue, PrologueLength) != 0) {

		return STATUS_NOT_SUPPORTED;
	}

	memset(Trampoline, 0xCC, sizeof(Trampoline));
	memcpy(Trampoline, Code, PrologueLength);
	KexHkBuildJump(Code + PrologueLength, Trampoline + PrologueLength);

	Status = KexpCreateSyscallTrampoline(Trampoline, PrologueLength + KEX_JUMP_SIZE, Original);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	// What is left of the copied instructions is never reached: int 3.
	memset(Patch, 0xCC, sizeof(Patch));
	KexHkBuildJump(Detour, Patch);
	return KexWriteCode(Code, Patch, PrologueLength);
#else
	NTSTATUS Status;
	BYTE Jump[5];
	CONST BYTE ShortJump[2] = { 0xEB, 0xF9 };		// jmp $-5
	ULONG Index;

	UNREFERENCED_PARAMETER(Prologue);
	UNREFERENCED_PARAMETER(PrologueLength);

	if (Code[0] != 0x8B || Code[1] != 0xFF) {
		return STATUS_NOT_SUPPORTED;
	}

	for (Index = 1; Index <= 5; ++Index) {
		if (Code[-(LONG) Index] != 0x90 && Code[-(LONG) Index] != 0xCC) {
			return STATUS_NOT_SUPPORTED;
		}
	}

	Jump[0] = 0xE9;
	*(LONG UNALIGNED *) &Jump[1] = (LONG) ((PBYTE) Detour - Code);
	Status = KexWriteCode(Code - 5, Jump, sizeof(Jump));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	*Original = Code + 2;
	return KexWriteCode(Code, ShortJump, sizeof(ShortJump));
#endif
}

//
// Redirect an ntdll system call stub to Detour. On success, *Original receives
// a pointer which can be called (with the same signature) to perform the
// original system call.
//
NTSTATUS KexHkHookSyscall(
	IN	PVOID	SyscallStub,
	IN	PVOID	Detour,
	OUT	PVOID	*Original)
{
	NTSTATUS Status;
	ULONG StubLength;
	BYTE Patch[KEX_JUMP_SIZE];
	CONST BYTE *Code = (CONST BYTE *) SyscallStub;

	if (Code[0] == 0xE9 && KexFeature(KEX8_FEATURE_FOREIGN_HOOKS)) {
		Status = KexpHookOverRelativeJump((PBYTE) SyscallStub, Detour, Original);

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not hook a system call stub behind another program's jump (0x%08lx)\n", Status);
		}

		return Status;
	}

	KexHkBuildJump(Detour, Patch);

	StubLength = KexHkGetSyscallStubLength(Code);

#ifdef _M_X64
	if (StubLength == 0 && KexFeature(KEX8_FEATURE_FOREIGN_HOOKS) && KexHkGetJumpDestination(Code) != NULL) {
		StubLength = KEX_JUMP_SIZE;
	}
#endif

	if (StubLength == 0) {
		KexLog("Unrecognized system call stub: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
			   Code[0], Code[1], Code[2], Code[3], Code[4], Code[5], Code[6], Code[7],
			   Code[8], Code[9], Code[10], Code[11], Code[12], Code[13], Code[14], Code[15]);

		return STATUS_NOT_SUPPORTED;
	}

#ifdef _M_X64
	//
	// The x64 patch (14 bytes) is longer than the stub itself (11 bytes) and
	// overwrites the alignment padding after it. That is only safe if the stub
	// occupies a full 16-byte slot.
	//

	if (((ULONG_PTR) SyscallStub & 15) != 0) {
		return STATUS_NOT_SUPPORTED;
	}
#endif

	Status = KexpCreateSyscallTrampoline(SyscallStub, StubLength, Original);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	return KexWriteCode(SyscallStub, Patch, sizeof(Patch));
}
