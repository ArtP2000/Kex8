///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     childprep.c
//
// Abstract:
//
//     Making a suspended child process load KxDll (see the top of propagte.c).
//
//     Bitness is what makes this interesting:
//
//       - A parent of the same bitness as the child finds ntdll at its own
//         address, because ntdll is at the same place in every such process.
//       - A 64-bit parent can reach all of a 32-bit child. It has to look for the
//         32-bit ntdll, and write the 32-bit form of everything.
//       - A 32-bit parent cannot unprotect the 64-bit ntdll of a 64-bit child,
//         which is above 4 GB. It starts KexPrep64, a small 64-bit program made
//         of this file, to do it.
//
///////////////////////////////////////////////////////////////////////////////

#ifdef KEX_PREP_HELPER
#  include <Kex8Nt.h>
#  include <Kex8.h>
#  include "childprep.h"
#  define KexLogVerbose(...) do { } while (0)
#else
#  include "kxdllp.h"
#endif

//
// The three x86 layouts: WOW64, native, and a stub already replaced by the
// sandbox of Chromium (see hook.c). All can be copied byte for byte.
//
STATIC ULONG KexpGetX86StubLength(
	IN	CONST BYTE	*Stub)
{
	if (Stub[0] != 0xB8) {
		return 0;
	}

	if (Stub[5] == 0x64 && Stub[6] == 0xFF && Stub[7] == 0x15 &&
		Stub[8] == 0xC0 && Stub[9] == 0x00 && Stub[10] == 0x00 && Stub[11] == 0x00 &&
		Stub[12] == 0xC2) {

		// WOW64
		return 15;
	}

	if (Stub[5] == 0xE8 && Stub[6] == 0x03 && Stub[7] == 0x00 && Stub[8] == 0x00 && Stub[9] == 0x00 &&
		Stub[10] == 0xC2 &&
		Stub[13] == 0x8B && Stub[14] == 0xD4 &&
		Stub[15] == 0x0F && Stub[16] == 0x34 &&
		Stub[17] == 0xC3) {

		// native x86
		return 18;
	}

	if (Stub[5] == 0xBA && Stub[10] == 0xFF && Stub[11] == 0xE2) {
		return 12;
	}

	return 0;
}

//
// Windows Installer keeps the custom actions of packages in Windows\Installer. They
// come with the package and are no part of Windows. The name starts with WinDirNt.
//
BOOLEAN KexIsInstallerCacheName(
	IN	PCUNICODE_STRING	ImageName,
	IN	PCUNICODE_STRING	WinDirNt)
{
	UNICODE_STRING Installer = RTL_CONSTANT_STRING(L"Installer\\");
	UNICODE_STRING Rest;

	if (ImageName->Length <= WinDirNt->Length) {
		return FALSE;
	}

	Rest.Buffer = ImageName->Buffer + WinDirNt->Length / sizeof(WCHAR);
	Rest.Length = (USHORT) (ImageName->Length - WinDirNt->Length);
	Rest.MaximumLength = Rest.Length;

	return RtlPrefixUnicodeString(&Installer, &Rest, TRUE);
}

//
// Returns the length of the system call stub, or 0 if the code at the given
// address is not a recognized Windows 8.1 system call stub.
//
ULONG KexHkGetSyscallStubLength(
	IN	CONST BYTE	*Stub)
{
#ifdef _M_X64
	if (Stub[0] == 0x4C && Stub[1] == 0x8B && Stub[2] == 0xD1 &&
		Stub[3] == 0xB8 &&
		Stub[8] == 0x0F && Stub[9] == 0x05 &&
		Stub[10] == 0xC3) {

		return 11;
	}

	if (Stub[0] == 0x48 && Stub[1] == 0xB8 && Stub[10] == 0xFF && Stub[11] == 0xE0) {
		return 12;
	}

	return 0;
#else
	return KexpGetX86StubLength(Stub);
#endif
}

//
// Write an absolute jump to Destination into Jump (KEX_JUMP_SIZE bytes).
//
VOID KexHkBuildJump(
	IN	PVOID	Destination,
	OUT	PBYTE	Jump)
{
#ifdef _M_X64
	// FF 25 00 00 00 00    jmp qword ptr [rip+0]
	// xx xx xx xx xx xx xx xx (absolute address)
	memset(Jump, 0, KEX_JUMP_SIZE);
	Jump[0] = 0xFF;
	Jump[1] = 0x25;
	*(PVOID UNALIGNED *) &Jump[6] = Destination;
#else
	// 68 xx xx xx xx    push <address>
	// C3                ret
	Jump[0] = 0x68;
	*(PVOID UNALIGNED *) &Jump[1] = Destination;
	Jump[5] = 0xC3;
#endif
}

//
// The code in front of the copied system call stub. In C:
//
//   if (!Rewritten && ObjectAttributes->RootDirectory != NULL) {
//       Rewritten = TRUE;
//       ObjectAttributes->ObjectName = &KeyName;
//   }
//
// The address fields are filled in below. Every register used here is free at
// the entry of a system call stub.
//

STATIC CONST BYTE OpenKeyHookCode32[] = {
	0x80, 0x3D, 0, 0, 0, 0, 0x00,		// 00  cmp  byte ptr [Rewritten], 0
	0x75, 24,							// 07  jne  Stub
	0x8B, 0x44, 0x24, 0x0C,				// 09  mov  eax, [esp+0Ch] (ObjectAttributes)
	0x83, 0x78, 0x04, 0x00,				// 0D  cmp  dword ptr [eax+4], 0
	0x74, 14,							// 11  je   Stub
	0xC6, 0x05, 0, 0, 0, 0, 0x01,		// 13  mov  byte ptr [Rewritten], 1
	0xC7, 0x40, 0x08, 0, 0, 0, 0		// 1A  mov  dword ptr [eax+8], offset KeyName
};										// 21  Stub:

#ifdef _M_X64

C_ASSERT(FIELD_OFFSET(OBJECT_ATTRIBUTES, RootDirectory) == 0x08);
C_ASSERT(FIELD_OFFSET(OBJECT_ATTRIBUTES, ObjectName) == 0x10);

STATIC CONST BYTE OpenKeyHookCode[] = {
	0x80, 0x3D, 0, 0, 0, 0, 0x00,		// 00  cmp  byte ptr [rip+Rewritten], 0
	0x75, 25,							// 07  jne  Stub
	0x49, 0x83, 0x78, 0x08, 0x00,		// 09  cmp  qword ptr [r8+8], 0
	0x74, 18,							// 0E  je   Stub
	0xC6, 0x05, 0, 0, 0, 0, 0x01,		// 10  mov  byte ptr [rip+Rewritten], 1
	0x48, 0x8D, 0x05, 0, 0, 0, 0,		// 17  lea  rax, [rip+KeyName]
	0x49, 0x89, 0x40, 0x10				// 1E  mov  [r8+10h], rax
};										// 22  Stub:

#else

C_ASSERT(FIELD_OFFSET(OBJECT_ATTRIBUTES, RootDirectory) == 0x04);
C_ASSERT(FIELD_OFFSET(OBJECT_ATTRIBUTES, ObjectName) == 0x08);

#endif

C_ASSERT(KEX_JUMP_SIZE <= OPEN_KEY_STUB_READ_SIZE);

//
// Fill in Hook, which will live at RemoteBase in the child. ChildStub is what
// is at NtOpenKey in the child now, OPEN_KEY_STUB_READ_SIZE bytes.
//
STATIC NTSTATUS KexpBuildOpenKeyHook(
	OUT	KEX_OPEN_KEY_HOOK	*Hook,
	IN	ULONG_PTR			RemoteBase,
	IN	CONST BYTE			*ChildStub)
{
	NTSTATUS Status;
	ULONG StubLength;
	UNICODE_STRING Name;
	PBYTE Code;

	StubLength = KexHkGetSyscallStubLength(ChildStub);

#ifdef _M_X64
	if (StubLength == 0 || sizeof(OpenKeyHookCode) + StubLength > OPEN_KEY_HOOK_CODE_SIZE) {
		return STATUS_NOT_SUPPORTED;
	}
#else
	if (StubLength == 0 || sizeof(OpenKeyHookCode32) + StubLength > OPEN_KEY_HOOK_CODE_SIZE) {
		return STATUS_NOT_SUPPORTED;
	}
#endif

	RtlZeroMemory(Hook, sizeof(*Hook));
	Hook->Magic = OPEN_KEY_HOOK_MAGIC;

	Code = Hook->Code;
	memcpy(Hook->SavedBytes, ChildStub, sizeof(Hook->SavedBytes));

#ifdef _M_X64
	memcpy(Code, OpenKeyHookCode, sizeof(OpenKeyHookCode));
	memcpy(Code + sizeof(OpenKeyHookCode), ChildStub, StubLength);
	*(LONG UNALIGNED *) &Code[0x02] = FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Rewritten) - 0x07;
	*(LONG UNALIGNED *) &Code[0x12] = FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Rewritten) - 0x17;
	*(LONG UNALIGNED *) &Code[0x1A] = FIELD_OFFSET(KEX_OPEN_KEY_HOOK, KeyName) - 0x1E;
#else
	memcpy(Code, OpenKeyHookCode32, sizeof(OpenKeyHookCode32));
	memcpy(Code + sizeof(OpenKeyHookCode32), ChildStub, StubLength);
	*(ULONG UNALIGNED *) &Code[0x02] = RemoteBase + FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Rewritten);
	*(ULONG UNALIGNED *) &Code[0x15] = RemoteBase + FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Rewritten);
	*(ULONG UNALIGNED *) &Code[0x1D] = RemoteBase + FIELD_OFFSET(KEX_OPEN_KEY_HOOK, KeyName);
#endif

	RtlInitUnicodeString(&Name, KEX8_IFEO_PROPAGATION_KEY);

	Hook->KeyName.Buffer = Hook->KeyNameBuffer;
	Hook->KeyName.MaximumLength = sizeof(Hook->KeyNameBuffer);

	Status = RtlAppendUnicodeStringToString(&Hook->KeyName, &Name);

	// The buffer pointer has to make sense in the child.
	Hook->KeyName.Buffer = (PWSTR) (RemoteBase + FIELD_OFFSET(KEX_OPEN_KEY_HOOK, KeyNameBuffer));
	return Status;
}

//
// Write Size bytes over read-only memory of the child.
//
STATIC NTSTATUS KexpPatchChild(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	Address,
	IN	PVOID	Buffer,
	IN	SIZE_T	Size)
{
	NTSTATUS Status;
	PVOID ProtectBase;
	SIZE_T ProtectSize;
	ULONG OldProtect;

	ProtectBase = Address;
	ProtectSize = Size;

	Status = NtProtectVirtualMemory(
		ProcessHandle,
		&ProtectBase,
		&ProtectSize,
		PAGE_EXECUTE_READWRITE,
		&OldProtect);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = NtWriteVirtualMemory(ProcessHandle, Address, Buffer, Size, NULL);

	NtProtectVirtualMemory(ProcessHandle, &ProtectBase, &ProtectSize, OldProtect, &OldProtect);
	NtFlushInstructionCache(ProcessHandle, Address, Size);

	return Status;
}

//
// The IFEO key of a program, as an NT object name. Checked to see whether a
// child already has a verifier of its own (see KexpChildHasOwnVerifier).
//
#define KEX8_IFEO_ROOT_NT		L"\\Registry\\Machine\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options"

//
// TRUE if the key already has a non-empty VerifierDlls value.
//
STATIC BOOLEAN KexpHasVerifierDlls(
	IN	HANDLE	Key)
{
	UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"VerifierDlls");
	BYTE Buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 64 * sizeof(WCHAR)];
	PKEY_VALUE_PARTIAL_INFORMATION Information = (PKEY_VALUE_PARTIAL_INFORMATION) Buffer;
	ULONG ResultLength = 0;
	NTSTATUS Status;

	Status = NtQueryValueKey(
		Key,
		&ValueName,
		KeyValuePartialInformation,
		Buffer,
		sizeof(Buffer),
		&ResultLength);

	return NT_SUCCESS(Status) &&
		Information->DataLength >= sizeof(WCHAR) &&
		*(PWSTR) Information->Data != L'\0';
}

//
// TRUE if the key has UseFilter set to a value other than zero.
//
STATIC BOOLEAN KexpUsesFilter(
	IN	HANDLE	Key)
{
	UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"UseFilter");
	BYTE Buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
	PKEY_VALUE_PARTIAL_INFORMATION Information = (PKEY_VALUE_PARTIAL_INFORMATION) Buffer;
	ULONG ResultLength = 0;
	ULONG Value;
	NTSTATUS Status;

	Status = NtQueryValueKey(
		Key,
		&ValueName,
		KeyValuePartialInformation,
		Buffer,
		sizeof(Buffer),
		&ResultLength);

	if (!NT_SUCCESS(Status) || Information->Type != REG_DWORD || Information->DataLength < sizeof(ULONG)) {
		return FALSE;
	}

	Value = *(ULONG UNALIGNED *) (Buffer + FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data));
	return Value != 0;
}

//
// TRUE if FilterFullPath, a Win32 path as the loader compares it with the Win32
// path of the image, names the file whose NT name is ImageNtName. The file is
// opened and its NT name compared, so that drive letters, subst drives, mapped
// network drives and junctions come out the same way as the mapped name of the
// image does.
//
// Not inlined, like KexpFilterSubkeyMatches: together with the buffers of
// KexpChildHasOwnVerifier the frame would pass a page and need __chkstk, which
// KexPrep64 (no C runtime) does not have.
//
STATIC DECLSPEC_NOINLINE BOOLEAN KexpFilterPathIsImage(
	IN	PCWSTR				FilterFullPath,
	IN	PCUNICODE_STRING	ImageNtName)
{
	NTSTATUS Status;
	UNICODE_STRING NtPath;
	OBJECT_ATTRIBUTES ObjectAttributes;
	IO_STATUS_BLOCK IoStatus;
	HANDLE File = NULL;

	struct {
		OBJECT_NAME_INFORMATION	Information;
		WCHAR					Buffer[KEX8_PATH_CCH];
	} FileName;

	if (!RtlDosPathNameToNtPathName_U(FilterFullPath, &NtPath, NULL, NULL)) {
		return FALSE;
	}

	InitializeObjectAttributes(&ObjectAttributes, &NtPath, OBJ_CASE_INSENSITIVE, NULL, NULL);

	Status = NtOpenFile(
		&File,
		FILE_READ_ATTRIBUTES | SYNCHRONIZE,
		&ObjectAttributes,
		&IoStatus,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);

	RtlFreeUnicodeString(&NtPath);

	if (!NT_SUCCESS(Status)) {
		return FALSE;
	}

	Status = NtQueryObject(
		File,
		ObjectNameInformation,
		&FileName,
		sizeof(FileName),
		NULL);

	NtClose(File);

	return NT_SUCCESS(Status) &&
		RtlEqualUnicodeString(&FileName.Information.Name, ImageNtName, TRUE);
}

//
// TRUE if the IFEO subkey Key (of a program key with UseFilter) is the one the
// loader opens for the file whose NT name is ImageNtName.
//
STATIC DECLSPEC_NOINLINE BOOLEAN KexpFilterSubkeyMatches(
	IN	HANDLE				Key,
	IN	PCUNICODE_STRING	ImageNtName)
{
	UNICODE_STRING ValueName = RTL_CONSTANT_STRING(L"FilterFullPath");
	PWSTR FilterFullPath;
	ULONG ResultLength = 0;
	ULONG Cch;
	NTSTATUS Status;

	struct {
		KEY_VALUE_PARTIAL_INFORMATION	Information;
		WCHAR							Buffer[KEX8_PATH_CCH];
	} Value;

	Status = NtQueryValueKey(
		Key,
		&ValueName,
		KeyValuePartialInformation,
		&Value,
		sizeof(Value),
		&ResultLength);

	if (!NT_SUCCESS(Status) ||
		(Value.Information.Type != REG_SZ && Value.Information.Type != REG_EXPAND_SZ)) {

		return FALSE;
	}

	//
	// Terminate the string in place with a null of our own: registry strings
	// need not be terminated. The data starts inside Information and goes on
	// into Buffer, so it is addressed from the start of the whole structure,
	// and there must be room for the null after it.
	//
	Cch = Value.Information.DataLength / sizeof(WCHAR);

	if (Value.Information.DataLength >
		sizeof(Value) - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) - sizeof(WCHAR)) {

		return FALSE;
	}

	FilterFullPath = (PWSTR) ((PBYTE) &Value + FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data));
	FilterFullPath[Cch] = L'\0';

	if (FilterFullPath[0] == L'\0') {
		return FALSE;
	}

	return KexpFilterPathIsImage(FilterFullPath, ImageNtName);
}

//
// The most subkeys of one program key which are looked at. Kex8 and the other
// engines write one per file of that name.
//
#define KEX8_MAX_FILTER_SUBKEYS		256

//
// TRUE if the child already has its own IFEO entry with a VerifierDlls value
// (Kex8's own, or another engine's such as SecondIFEO). Such a program is left
// alone: it loads whatever verifier its own entry specifies, so two IFEO engines
// on one machine do not fight over it. Propagation only fills in programs that
// have no entry of their own.
//
// The key looked at is the one the loader reads (ntdll!RtlpProcessIFEOKeyFilter):
// if the program key IFEO\<base> has UseFilter, the subkey whose FilterFullPath
// is the file being started, as Kex8 itself and SecondIFEO write their entries;
// if there is no such subkey, or no UseFilter, the program key itself.
//
STATIC BOOLEAN KexpChildHasOwnVerifier(
	IN	PCUNICODE_STRING	ImageNtName)
{
	WCHAR Path[KEX8_PATH_CCH];
	UNICODE_STRING KeyName;
	OBJECT_ATTRIBUTES ObjectAttributes;
	HANDLE Key = NULL;
	PCWSTR Root = KEX8_IFEO_ROOT_NT;
	SIZE_T RootCch = 0;
	SIZE_T BaseCch = 0;
	SIZE_T Start = 0;
	SIZE_T Index;
	BOOLEAN Result;

	//
	// Base name = text after the last backslash of the NT image path.
	//
	for (Index = 0; Index < ImageNtName->Length / sizeof(WCHAR); ++Index) {
		if (ImageNtName->Buffer[Index] == L'\\') {
			Start = Index + 1;
		}
	}

	BaseCch = ImageNtName->Length / sizeof(WCHAR) - Start;

	if (BaseCch == 0 || BaseCch > 255) {
		return FALSE;
	}

	//
	// Path = KEX8_IFEO_ROOT_NT "\" <base>.
	//
	while (Root[RootCch]) {
		Path[RootCch] = Root[RootCch];
		++RootCch;
	}

	Path[RootCch++] = L'\\';

	for (Index = 0; Index < BaseCch; ++Index) {
		Path[RootCch + Index] = ImageNtName->Buffer[Start + Index];
	}

	Path[RootCch + BaseCch] = L'\0';

	RtlInitUnicodeString(&KeyName, Path);
	InitializeObjectAttributes(&ObjectAttributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);

	if (!NT_SUCCESS(NtOpenKey(&Key, KEY_QUERY_VALUE | KEY_ENUMERATE_SUB_KEYS | KEY_WOW64_64KEY, &ObjectAttributes))) {
		return FALSE;
	}

	if (KexpUsesFilter(Key)) {
		ULONG SubkeyIndex;

		for (SubkeyIndex = 0; SubkeyIndex < KEX8_MAX_FILTER_SUBKEYS; ++SubkeyIndex) {
			NTSTATUS Status;
			ULONG ResultLength = 0;
			UNICODE_STRING SubkeyName;
			OBJECT_ATTRIBUTES SubkeyAttributes;
			HANDLE Subkey = NULL;
			BOOLEAN Matches;

			struct {
				KEY_BASIC_INFORMATION	Information;
				WCHAR					Buffer[256];	// key names have at most 255 characters
			} Basic;

			Status = NtEnumerateKey(
				Key,
				SubkeyIndex,
				KeyBasicInformation,
				&Basic,
				sizeof(Basic),
				&ResultLength);

			if (Status == STATUS_NO_MORE_ENTRIES) {
				break;
			}

			if (!NT_SUCCESS(Status) ||
				Basic.Information.NameLength == 0 ||
				Basic.Information.NameLength > sizeof(Basic.Buffer)) {

				continue;
			}

			SubkeyName.Buffer = Basic.Information.Name;
			SubkeyName.Length = (USHORT) Basic.Information.NameLength;
			SubkeyName.MaximumLength = SubkeyName.Length;

			InitializeObjectAttributes(&SubkeyAttributes, &SubkeyName, OBJ_CASE_INSENSITIVE, Key, NULL);

			if (!NT_SUCCESS(NtOpenKey(&Subkey, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &SubkeyAttributes))) {
				continue;
			}

			Matches = KexpFilterSubkeyMatches(Subkey, ImageNtName);

			if (Matches) {
				//
				// The loader reads this subkey instead of the program key,
				// whatever the program key itself holds.
				//
				Result = KexpHasVerifierDlls(Subkey);
				NtClose(Subkey);
				NtClose(Key);
				return Result;
			}

			NtClose(Subkey);
		}
	}

	// No filter, or no subkey for this file: the loader reads IFEO\<base> itself.
	Result = KexpHasVerifierDlls(Key);
	NtClose(Key);
	return Result;
}

//
// What the child is. A Windows component lives under the Windows directory,
// except under %SystemRoot%\Temp and Windows\Installer, and Kex8 is not forced
// onto it, as in the in-process NtMapViewOfSection hook (mapview.c). The shells
// of Windows are told to pass Kex8 on to what they start, without getting it
// themselves: a program which runs its tools through cmd /c or PowerShell would
// lose Kex8 for them otherwise.
//
typedef enum _KEX_CHILD_KIND {
	KexChildProgram,
	KexChildWindows,
	KexChildShell
} KEX_CHILD_KIND;

STATIC KEX_CHILD_KIND KexpClassifyChild(
	IN	HANDLE				ProcessHandle,
	IN	PVOID				ImageBase,
	IN	PCUNICODE_STRING	WinDirNt,
	IN	PCUNICODE_STRING	WinTempDirNt)
{
	STATIC CONST UNICODE_STRING Shells[] = {
		RTL_CONSTANT_STRING(L"cmd.exe"),
		RTL_CONSTANT_STRING(L"powershell.exe"),
	};

	NTSTATUS Status;
	UNICODE_STRING BaseName;
	USHORT Index;
	ULONG Shell;

	struct {
		UNICODE_STRING	Name;
		WCHAR			Buffer[KEX8_PATH_CCH];
	} MappedName;

	Status = NtQueryVirtualMemory(
		ProcessHandle,
		ImageBase,
		MemoryMappedFilenameInformation,
		&MappedName,
		sizeof(MappedName),
		NULL);

	if (!NT_SUCCESS(Status)) {
		//
		// If we cannot tell, leave the child alone (fail closed). This mirrors
		// the in-process NtMapViewOfSection hook, which skips an image when its
		// name cannot be determined.
		//
		KexLogVerbose("Could not get the child's image name (0x%08lx); Kex8 not propagated\n", Status);
		return KexChildWindows;
	}

	if (!RtlPrefixUnicodeString(WinDirNt, &MappedName.Name, TRUE) ||
		RtlPrefixUnicodeString(WinTempDirNt, &MappedName.Name, TRUE) ||
		KexIsInstallerCacheName(&MappedName.Name, WinDirNt)) {

		//
		// A program we would propagate into -- unless it already has its own
		// IFEO verifier entry, in which case we defer to that (coexistence
		// with another IFEO engine, e.g. SecondIFEO).
		//
		if (KexpChildHasOwnVerifier(&MappedName.Name)) {
			KexLogVerbose("Child has its own IFEO verifier; Kex8 not propagated\n");
			return KexChildWindows;
		}

		return KexChildProgram;
	}

	for (Index = MappedName.Name.Length / sizeof(WCHAR); Index > 0; --Index) {
		if (MappedName.Name.Buffer[Index - 1] == L'\\') {
			break;
		}
	}

	BaseName.Buffer = MappedName.Name.Buffer + Index;
	BaseName.Length = MappedName.Name.Length - Index * sizeof(WCHAR);
	BaseName.MaximumLength = BaseName.Length;

	for (Shell = 0; Shell < ARRAYSIZE(Shells); ++Shell) {
		if (RtlEqualUnicodeString(&BaseName, &Shells[Shell], TRUE)) {
			return KexChildShell;
		}
	}

	return KexChildWindows;
}

STATIC VOID KexpSetInherited(
	OUT	KEX8_INHERITED			*Target,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL,
	IN	KEX_CHILD_KIND			Kind)
{
	if (Inherited != NULL) {
		*Target = *Inherited;
	} else {
		RtlZeroMemory(Target, sizeof(*Target));
	}

	Target->Flags |= KEX8_INHERIT_PRESENT;
	Target->Flags &= ~KEX8_INHERIT_RELAY;

	if (Kind == KexChildShell) {
		Target->Flags |= KEX8_INHERIT_RELAY;
	}
}

//
// Clear RTL_USER_PROCESS_PARAMETERS_IMAGE_KEY_MISSING, or the loader would not
// look for an IFEO key at all.
//
STATIC NTSTATUS KexpClearImageKeyMissing(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	FlagsAddress)
{
	NTSTATUS Status;
	ULONG Flags;

	Status = NtReadVirtualMemory(ProcessHandle, FlagsAddress, &Flags, sizeof(Flags), NULL);

	if (!NT_SUCCESS(Status) || !(Flags & RTL_USER_PROCESS_PARAMETERS_IMAGE_KEY_MISSING)) {
		return Status;
	}

	Flags &= ~RTL_USER_PROCESS_PARAMETERS_IMAGE_KEY_MISSING;
	return NtWriteVirtualMemory(ProcessHandle, FlagsAddress, &Flags, sizeof(Flags), NULL);
}

STATIC NTSTATUS KexpPrepareSameBitness(
	IN	HANDLE					ProcessHandle,
	IN	PCUNICODE_STRING		WinDirNt,
	IN	PCUNICODE_STRING		WinTempDirNt,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL)
{
	NTSTATUS Status;
	KEX_CHILD_KIND Kind;
	PROCESS_BASIC_INFORMATION BasicInformation;
	PBYTE Peb;
	PVOID ImageBase;
	PBYTE ProcessParameters;
	PVOID RemoteHook;
	SIZE_T RemoteHookSize;
	KEX_OPEN_KEY_HOOK Hook;
	BYTE Jump[KEX_JUMP_SIZE];
	BYTE ChildStub[OPEN_KEY_STUB_READ_SIZE];

	Status = NtQueryInformationProcess(
		ProcessHandle,
		ProcessBasicInformation,
		&BasicInformation,
		sizeof(BasicInformation),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// The kernel fills these in at process creation, so they are valid even
	// though the loader of the child has not run yet.
	//

	Peb = (PBYTE) BasicInformation.PebBaseAddress;

	Status = NtReadVirtualMemory(
		ProcessHandle,
		Peb + FIELD_OFFSET(PEB, ImageBaseAddress),
		&ImageBase,
		sizeof(ImageBase),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Kind = KexpClassifyChild(ProcessHandle, ImageBase, WinDirNt, WinTempDirNt);

	if (Kind == KexChildShell && Inherited != NULL && (Inherited->Flags & KEX8_INHERIT_NO_SHELL_RELAY)) {
		Kind = KexChildWindows;
	}

	if (Kind == KexChildWindows) {
		KexLogVerbose("Child is a Windows component; Kex8 not propagated\n");
		return STATUS_SUCCESS;
	}

	Status = NtReadVirtualMemory(
		ProcessHandle,
		Peb + FIELD_OFFSET(PEB, ProcessParameters),
		&ProcessParameters,
		sizeof(ProcessParameters),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = KexpClearImageKeyMissing(
		ProcessHandle,
		ProcessParameters + FIELD_OFFSET(RTL_USER_PROCESS_PARAMETERS, Flags));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// ntdll is at the same address in every process of the same bitness.
	//

	Status = NtReadVirtualMemory(ProcessHandle, (PVOID) NtOpenKey, ChildStub, sizeof(ChildStub), NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// The hook holds code and data, which are written while it runs.
	//

	RemoteHook = NULL;
	RemoteHookSize = sizeof(Hook);

	Status = NtAllocateVirtualMemory(
		ProcessHandle,
		&RemoteHook,
		0,
		&RemoteHookSize,
		MEM_COMMIT | MEM_RESERVE,
		PAGE_EXECUTE_READWRITE);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = KexpBuildOpenKeyHook(&Hook, (ULONG_PTR) RemoteHook, ChildStub);
	KexpSetInherited(&Hook.Inherited, Inherited, Kind);

	if (NT_SUCCESS(Status)) {
		Status = NtWriteVirtualMemory(ProcessHandle, RemoteHook, &Hook, sizeof(Hook), NULL);
	}

	if (NT_SUCCESS(Status)) {
		KexHkBuildJump(RemoteHook, Jump);
		Status = KexpPatchChild(ProcessHandle, (PVOID) NtOpenKey, Jump, sizeof(Jump));
	}

	if (!NT_SUCCESS(Status)) {
		SIZE_T FreeSize = 0;
		NtFreeVirtualMemory(ProcessHandle, &RemoteHook, &FreeSize, MEM_RELEASE);
		return Status;
	}

	KexLogVerbose("Kex8 propagated into child process\n");
	return STATUS_SUCCESS;
}

#ifdef _M_X64

//
// KEX_OPEN_KEY_HOOK as a 32-bit process has it.
//
typedef struct {
	USHORT	Length;
	USHORT	MaximumLength;
	ULONG	Buffer;
} KEX_UNICODE_STRING32;

typedef struct {
	BYTE					Code[OPEN_KEY_HOOK_CODE_SIZE];
	BYTE					SavedBytes[KEX_JUMP_SIZE_X86];
	ULONG					Magic;
	BOOLEAN					Rewritten;
	KEX_UNICODE_STRING32	KeyName;
	WCHAR					KeyNameBuffer[OPEN_KEY_HOOK_NAME_CCH];
	KEX8_INHERITED			Inherited;
} KEX_OPEN_KEY_HOOK32;

C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, Magic) == 72);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, KeyName) == 80);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, KeyNameBuffer) == 88);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, Inherited) == 216);

#define PEB32_IMAGE_BASE			0x08
#define PEB32_PROCESS_PARAMETERS	0x10
#define PARAMETERS32_FLAGS			0x08

//
// The base address of the 32-bit ntdll in a WOW64 process.
//
//
// Whether the 32-bit ntdll starts at Address in the process. Region gets what
// is there.
//
STATIC BOOLEAN KexpIsWow64NtdllAt(
	IN	HANDLE						ProcessHandle,
	IN	ULONG_PTR					Address,
	OUT	PMEMORY_BASIC_INFORMATION	Region)
{
	STATIC CONST UNICODE_STRING Suffix = RTL_CONSTANT_STRING(L"\\SysWOW64\\ntdll.dll");
	UNICODE_STRING End;

	struct {
		UNICODE_STRING	Name;
		WCHAR			Buffer[KEX8_PATH_CCH];
	} MappedName;

	if (!NT_SUCCESS(NtQueryVirtualMemory(
			ProcessHandle, (PVOID) Address, MemoryBasicInformation, Region, sizeof(*Region), NULL))) {

		Region->RegionSize = 0;
		return FALSE;
	}

	if (Region->Type != MEM_IMAGE || Region->BaseAddress != Region->AllocationBase ||
		!NT_SUCCESS(NtQueryVirtualMemory(
			ProcessHandle, (PVOID) Address, MemoryMappedFilenameInformation, &MappedName, sizeof(MappedName), NULL)) ||
		MappedName.Name.Length < Suffix.Length) {

		return FALSE;
	}

	End.Buffer = (PWSTR) ((PBYTE) MappedName.Name.Buffer + MappedName.Name.Length - Suffix.Length);
	End.Length = Suffix.Length;
	End.MaximumLength = Suffix.Length;

	return RtlEqualUnicodeString(&End, &Suffix, TRUE);
}

//
// The 32-bit ntdll is at the same address in every WOW64 process until Windows
// is restarted, so the place where it was found last time is looked at first,
// and the whole address space only if it is not there.
//
STATIC ULONG KexpFindWow64Ntdll(
	IN	HANDLE	ProcessHandle)
{
	STATIC ULONG volatile LastFound = 0;
	MEMORY_BASIC_INFORMATION Region;
	ULONG_PTR Address;

	if (LastFound != 0 && KexpIsWow64NtdllAt(ProcessHandle, LastFound, &Region)) {
		return LastFound;
	}

	for (Address = 0x10000; Address < 0xFFFF0000; ) {
		if (KexpIsWow64NtdllAt(ProcessHandle, Address, &Region)) {
			LastFound = (ULONG) Address;
			return (ULONG) Address;
		}

		if (Region.RegionSize == 0) {
			break;
		}

		Address = (ULONG_PTR) Region.BaseAddress + Region.RegionSize;
	}

	return 0;
}

//
// The address of NtOpenKey in the 32-bit ntdll at Ntdll in the child.
//
STATIC NTSTATUS KexpFindWow64NtOpenKey(
	IN	HANDLE	ProcessHandle,
	IN	ULONG	Ntdll,
	OUT	PULONG	Function)
{
	NTSTATUS Status;
	IMAGE_DOS_HEADER DosHeader;
	IMAGE_NT_HEADERS32 Headers;
	ULONG DirectoryRva;
	ULONG DirectorySize;
	PBYTE Table;
	SIZE_T TableSize;
	PIMAGE_EXPORT_DIRECTORY Directory;
	PULONG Names;
	PUSHORT Ordinals;
	PULONG Functions;
	ULONG Index;

	Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (ULONG_PTR) Ntdll, &DosHeader, sizeof(DosHeader), NULL);

	if (NT_SUCCESS(Status)) {
		Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (ULONG_PTR) (Ntdll + DosHeader.e_lfanew), &Headers, sizeof(Headers), NULL);
	}

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	DirectoryRva = Headers.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
	DirectorySize = Headers.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;

	Table = NULL;
	TableSize = DirectorySize;

	Status = NtAllocateVirtualMemory(NtCurrentProcess(), (PVOID *) &Table, 0, &TableSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (ULONG_PTR) (Ntdll + DirectoryRva), Table, DirectorySize, NULL);

	if (NT_SUCCESS(Status)) {
		Directory = (PIMAGE_EXPORT_DIRECTORY) Table;
		Names = (PULONG) (Table + Directory->AddressOfNames - DirectoryRva);
		Ordinals = (PUSHORT) (Table + Directory->AddressOfNameOrdinals - DirectoryRva);
		Functions = (PULONG) (Table + Directory->AddressOfFunctions - DirectoryRva);
		Status = STATUS_ENTRYPOINT_NOT_FOUND;

		for (Index = 0; Index < Directory->NumberOfNames; ++Index) {
			if (memcmp(Table + Names[Index] - DirectoryRva, "NtOpenKey", sizeof("NtOpenKey")) == 0) {
				*Function = Ntdll + Functions[Ordinals[Index]];
				Status = STATUS_SUCCESS;
				break;
			}
		}
	}

	TableSize = 0;
	NtFreeVirtualMemory(NtCurrentProcess(), (PVOID *) &Table, &TableSize, MEM_RELEASE);
	return Status;
}

//
// A 32-bit child of a 64-bit process. The loader which reads the IFEO key is
// the one of the 32-bit ntdll.
//
STATIC NTSTATUS KexpPrepareWow64Child(
	IN	HANDLE					ProcessHandle,
	IN	ULONG_PTR				Peb32,
	IN	PCUNICODE_STRING		WinDirNt,
	IN	PCUNICODE_STRING		WinTempDirNt,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL)
{
	NTSTATUS Status;
	KEX_CHILD_KIND Kind;
	ULONG ImageBase;
	ULONG ProcessParameters;
	ULONG Ntdll;
	ULONG Function;
	ULONG StubLength;
	PVOID RemoteHook;
	SIZE_T RemoteHookSize;
	ULONG Remote;
	KEX_OPEN_KEY_HOOK32 Hook;
	BYTE ChildStub[OPEN_KEY_STUB_READ_SIZE];
	BYTE Jump[KEX_JUMP_SIZE_X86];
	UNICODE_STRING Name;

	Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (Peb32 + PEB32_IMAGE_BASE), &ImageBase, sizeof(ImageBase), NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Kind = KexpClassifyChild(ProcessHandle, (PVOID) (ULONG_PTR) ImageBase, WinDirNt, WinTempDirNt);

	if (Kind == KexChildShell && Inherited != NULL && (Inherited->Flags & KEX8_INHERIT_NO_SHELL_RELAY)) {
		Kind = KexChildWindows;
	}

	if (Kind == KexChildWindows) {
		KexLogVerbose("Child is a Windows component; Kex8 not propagated\n");
		return STATUS_SUCCESS;
	}

	Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (Peb32 + PEB32_PROCESS_PARAMETERS), &ProcessParameters, sizeof(ProcessParameters), NULL);

	if (NT_SUCCESS(Status)) {
		Status = KexpClearImageKeyMissing(ProcessHandle, (PVOID) (ULONG_PTR) (ProcessParameters + PARAMETERS32_FLAGS));
	}

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Ntdll = KexpFindWow64Ntdll(ProcessHandle);

	if (Ntdll == 0) {
		return STATUS_DLL_NOT_FOUND;
	}

	Status = KexpFindWow64NtOpenKey(ProcessHandle, Ntdll, &Function);

	if (NT_SUCCESS(Status)) {
		Status = NtReadVirtualMemory(ProcessHandle, (PVOID) (ULONG_PTR) Function, ChildStub, sizeof(ChildStub), NULL);
	}

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	StubLength = KexpGetX86StubLength(ChildStub);

	if (StubLength == 0 || sizeof(OpenKeyHookCode32) + StubLength > OPEN_KEY_HOOK_CODE_SIZE) {
		return STATUS_NOT_SUPPORTED;
	}

	//
	// A ZeroBits value above 32 is a mask: the address has to be one which the
	// 32-bit code can hold.
	//

	RemoteHook = NULL;
	RemoteHookSize = sizeof(Hook);

	Status = NtAllocateVirtualMemory(
		ProcessHandle,
		&RemoteHook,
		0x7FFFFFFF,
		&RemoteHookSize,
		MEM_COMMIT | MEM_RESERVE,
		PAGE_EXECUTE_READWRITE);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Remote = (ULONG) (ULONG_PTR) RemoteHook;

	RtlZeroMemory(&Hook, sizeof(Hook));
	Hook.Magic = OPEN_KEY_HOOK_MAGIC;
	KexpSetInherited(&Hook.Inherited, Inherited, Kind);
	memcpy(Hook.Code, OpenKeyHookCode32, sizeof(OpenKeyHookCode32));
	memcpy(Hook.Code + sizeof(OpenKeyHookCode32), ChildStub, StubLength);
	memcpy(Hook.SavedBytes, ChildStub, sizeof(Hook.SavedBytes));

	*(ULONG UNALIGNED *) &Hook.Code[0x02] = Remote + FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, Rewritten);
	*(ULONG UNALIGNED *) &Hook.Code[0x15] = Remote + FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, Rewritten);
	*(ULONG UNALIGNED *) &Hook.Code[0x1D] = Remote + FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, KeyName);

	RtlInitUnicodeString(&Name, KEX8_IFEO_PROPAGATION_KEY);
	memcpy(Hook.KeyNameBuffer, Name.Buffer, Name.Length);
	Hook.KeyName.Length = Name.Length;
	Hook.KeyName.MaximumLength = sizeof(Hook.KeyNameBuffer);
	Hook.KeyName.Buffer = Remote + FIELD_OFFSET(KEX_OPEN_KEY_HOOK32, KeyNameBuffer);

	Status = NtWriteVirtualMemory(ProcessHandle, RemoteHook, &Hook, sizeof(Hook), NULL);

	if (NT_SUCCESS(Status)) {
		// push <hook>; ret
		Jump[0] = 0x68;
		*(ULONG UNALIGNED *) &Jump[1] = Remote;
		Jump[5] = 0xC3;
		Status = KexpPatchChild(ProcessHandle, (PVOID) (ULONG_PTR) Function, Jump, sizeof(Jump));
	}

	if (!NT_SUCCESS(Status)) {
		SIZE_T FreeSize = 0;
		NtFreeVirtualMemory(ProcessHandle, &RemoteHook, &FreeSize, MEM_RELEASE);
		return Status;
	}

	KexLogVerbose("Kex8 propagated into 32-bit child process\n");
	return STATUS_SUCCESS;
}

#else

C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Magic) == 72);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK, KeyName) == 80);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK, KeyNameBuffer) == 88);
C_ASSERT(FIELD_OFFSET(KEX_OPEN_KEY_HOOK, Inherited) == 216);

#endif

NTSTATUS KexPrepareChildProcess(
	IN	HANDLE					ProcessHandle,
	IN	PCUNICODE_STRING		WinDirNt,
	IN	PCUNICODE_STRING		WinTempDirNt,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL)
{
#ifdef _M_X64
	ULONG_PTR Peb32 = 0;

	NtQueryInformationProcess(ProcessHandle, ProcessWow64Information, &Peb32, sizeof(Peb32), NULL);

	if (Peb32 != 0) {
		return KexpPrepareWow64Child(ProcessHandle, Peb32, WinDirNt, WinTempDirNt, Inherited);
	}
#endif

	return KexpPrepareSameBitness(ProcessHandle, WinDirNt, WinTempDirNt, Inherited);
}
