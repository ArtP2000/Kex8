///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     childprep.h
//
// Abstract:
//
//     Making a suspended child process load KxDll. Shared between KxDll and
//     KexPrep64, the helper which does it for a 32-bit parent (see childprep.c).
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#ifdef _M_X64
#  define KEX_JUMP_SIZE 14
#else
#  define KEX_JUMP_SIZE 6
#endif

#define KEX_JUMP_SIZE_X86			6
#define KEX8_PATH_CCH				512

#define OPEN_KEY_HOOK_MAGIC			0x4B38484B		// "KH8K"
#define OPEN_KEY_HOOK_CODE_SIZE		64
#define OPEN_KEY_HOOK_NAME_CCH		64
#define OPEN_KEY_STUB_READ_SIZE		32

//
// The settings a child gets from the program which starts it, unless it has an
// entry of its own. The same layout for both bitnesses.
//
#define KEX8_INHERIT_PRESENT		0x00000001
#define KEX8_INHERIT_RELAY			0x00000002		// a shell of Windows: passes Kex8 on, has none itself
#define KEX8_INHERIT_NO_SHELL_RELAY	0x00000004		// the switch ShellRelay is off: shells get nothing

typedef struct _KEX8_INHERITED {
	ULONG	Flags;
	ULONG	WinVerSpoof;
	ULONG	Verbose;
	ULONG	DisableTls13;
	ULONG	EnableD3D12;
	ULONG	DWriteMode;		// KEX8_DWMODE_*
} KEX8_INHERITED;

#define KEX8_DWMODE_NONE			0
#define KEX8_DWMODE_AUTO			1
#define KEX8_DWMODE_NATIVE			2
#define KEX8_DWMODE_CORE			3

//
// What the parent writes into the child. KxDll in the child removes it again.
//
typedef struct _KEX_OPEN_KEY_HOOK {
	BYTE			Code[OPEN_KEY_HOOK_CODE_SIZE];
	BYTE			SavedBytes[KEX_JUMP_SIZE];		// what the jump in NtOpenKey replaced
	ULONG			Magic;
	BOOLEAN			Rewritten;						// the key name was replaced
	UNICODE_STRING	KeyName;
	WCHAR			KeyNameBuffer[OPEN_KEY_HOOK_NAME_CCH];
	KEX8_INHERITED	Inherited;
} KEX_OPEN_KEY_HOOK;

ULONG KexHkGetSyscallStubLength(
	IN	CONST BYTE	*Stub);

VOID KexHkBuildJump(
	IN	PVOID	Destination,
	OUT	PBYTE	Jump);

BOOLEAN KexIsInstallerCacheName(
	IN	PCUNICODE_STRING	ImageName,
	IN	PCUNICODE_STRING	WinDirNt);

//
// Prepare a suspended child. A 64-bit caller can do this for a child of either
// bitness; a 32-bit caller only for a 32-bit child.
//
NTSTATUS KexPrepareChildProcess(
	IN	HANDLE					ProcessHandle,
	IN	PCUNICODE_STRING		WinDirNt,
	IN	PCUNICODE_STRING		WinTempDirNt,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL);
