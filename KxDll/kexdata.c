///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kexdata.c
//
// Abstract:
//
//     Initialization of the KEX8_DATA structure (configuration and paths).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

KEX8_DATA KexData;

//
// What the parent passed on, if this is a child of a Kex8 program.
//
STATIC KEX8_INHERITED Received;

STATIC VOID KexpInitEmptyString(
	OUT	PUNICODE_STRING	String,
	IN	PWCHAR			Buffer)
{
	String->Buffer = Buffer;
	String->Length = 0;
	String->MaximumLength = KEX8_PATH_CCH * sizeof(WCHAR);
	Buffer[0] = '\0';
}

//
// Determine the NT path of the Windows directory from the name of the file
// that ntdll.dll is mapped from, e.g.
//
//   \Device\HarddiskVolume2\Windows\System32\ntdll.dll   (native process)
//   \Device\HarddiskVolume2\Windows\SysWOW64\ntdll.dll   (WOW64 process)
//
// becomes "\Device\HarddiskVolume2\Windows\".
//
STATIC NTSTATUS KexpInitializeWinDirNt(
	VOID)
{
	NTSTATUS Status;
	USHORT Index;
	ULONG Separators;

	struct {
		UNICODE_STRING	Name;
		WCHAR			Buffer[KEX8_PATH_CCH];
	} MappedName;

	Status = NtQueryVirtualMemory(
		NtCurrentProcess(),
		(PVOID) NtClose,
		MemoryMappedFilenameInformation,
		&MappedName,
		sizeof(MappedName),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// Strip the last two path components ("System32\ntdll.dll"), keeping the
	// backslash which precedes them.
	//

	Separators = 0;

	for (Index = MappedName.Name.Length / sizeof(WCHAR); Index > 0; --Index) {
		if (MappedName.Name.Buffer[Index - 1] == '\\') {
			if (++Separators == 2) {
				break;
			}
		}
	}

	if (Separators != 2) {
		return STATUS_OBJECT_PATH_INVALID;
	}

	MappedName.Name.Length = Index * sizeof(WCHAR);

	KexpInitEmptyString(&KexData.WinDirNt, KexData.WinDirNtBuffer);
	Status = RtlAppendUnicodeStringToString(&KexData.WinDirNt, &MappedName.Name);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	KexpInitEmptyString(&KexData.WinTempDirNt, KexData.WinTempDirNtBuffer);
	RtlAppendUnicodeStringToString(&KexData.WinTempDirNt, &KexData.WinDirNt);
	return RtlAppendUnicodeToString(&KexData.WinTempDirNt, L"Temp\\");
}

//
// Read KexDir from HKLM\SOFTWARE\Kex8 (64-bit registry view) and build the
// path of the extended DLL directory for the current bitness.
//
STATIC NTSTATUS KexpInitializeKexDir(
	VOID)
{
	NTSTATUS Status;
	HANDLE KeyHandle;
	OBJECT_ATTRIBUTES ObjectAttributes;
	UNICODE_STRING KeyName = RTL_CONSTANT_STRING(KEX8_REGKEY_NT);
	UNICODE_STRING ValueName = RTL_CONSTANT_STRING(KEX8_REGVALUE_KEXDIR);
	UNICODE_STRING Value;
	ULONG ResultLength;
	USHORT Cch;

	struct {
		KEY_VALUE_PARTIAL_INFORMATION	Information;
		WCHAR							Buffer[KEX8_PATH_CCH];
	} ValueInformation;

	InitializeObjectAttributes(&ObjectAttributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);

	Status = NtOpenKey(&KeyHandle, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &ObjectAttributes);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = NtQueryValueKey(
		KeyHandle,
		&ValueName,
		KeyValuePartialInformation,
		&ValueInformation,
		sizeof(ValueInformation),
		&ResultLength);

	NtClose(KeyHandle);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	if (ValueInformation.Information.Type != REG_SZ) {
		return STATUS_OBJECT_TYPE_MISMATCH;
	}

	//
	// Remove the null terminator(s) and trailing backslashes.
	//

	Value.Buffer = (PWSTR) ValueInformation.Information.Data;
	Cch = (USHORT) (ValueInformation.Information.DataLength / sizeof(WCHAR));

	while (Cch > 0 && (Value.Buffer[Cch - 1] == '\0' || Value.Buffer[Cch - 1] == '\\')) {
		--Cch;
	}

	if (Cch == 0) {
		return STATUS_OBJECT_PATH_INVALID;
	}

	Value.Length = Cch * sizeof(WCHAR);
	Value.MaximumLength = Value.Length;

	KexpInitEmptyString(&KexData.KexDir, KexData.KexDirBuffer);
	Status = RtlAppendUnicodeStringToString(&KexData.KexDir, &Value);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	KexpInitEmptyString(&KexData.Kex3264Dir, KexData.Kex3264DirBuffer);
	RtlAppendUnicodeStringToString(&KexData.Kex3264Dir, &KexData.KexDir);

#ifdef _M_X64
	return RtlAppendUnicodeToString(&KexData.Kex3264Dir, KEX8_SUBDIR_64);
#else
	return RtlAppendUnicodeToString(&KexData.Kex3264Dir, KEX8_SUBDIR_32);
#endif
}

//
// The switches in HKLM\SOFTWARE\Kex8 (see Kex8.h).
//
STATIC VOID KexpReadFeatures(
	VOID)
{
	STATIC CONST struct {
		PCWSTR	Name;
		ULONG	Feature;
	} Switches[] = {
		{ KEX8_REGVALUE_INHERIT_SETTINGS,	KEX8_FEATURE_INHERIT_SETTINGS },
		{ KEX8_REGVALUE_SHELL_RELAY,		KEX8_FEATURE_SHELL_RELAY },
		{ KEX8_REGVALUE_APISET_CONTRACTS,	KEX8_FEATURE_APISET_CONTRACTS },
		{ KEX8_REGVALUE_FOREIGN_HOOKS,		KEX8_FEATURE_FOREIGN_HOOKS },
		{ KEX8_REGVALUE_FORWARDED_LOOKUPS,	KEX8_FEATURE_FORWARDED_LOOKUPS },
		{ KEX8_REGVALUE_ELEVATED_CHILDREN,	KEX8_FEATURE_ELEVATED_CHILDREN },
	};

	UNICODE_STRING KeyName = RTL_CONSTANT_STRING(KEX8_REGKEY_NT);
	OBJECT_ATTRIBUTES ObjectAttributes;
	HANDLE KeyHandle;
	ULONG Index;

	KexData.Features = KEX8_FEATURES_DEFAULT;

	InitializeObjectAttributes(&ObjectAttributes, &KeyName, OBJ_CASE_INSENSITIVE, NULL, NULL);

	if (!NT_SUCCESS(NtOpenKey(&KeyHandle, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &ObjectAttributes))) {
		return;
	}

	for (Index = 0; Index < ARRAYSIZE(Switches); ++Index) {
		UNICODE_STRING ValueName;
		ULONG ResultLength;

		struct {
			KEY_VALUE_PARTIAL_INFORMATION	Information;
			ULONG							Spare;
		} Value;

		RtlInitUnicodeString(&ValueName, Switches[Index].Name);

		if (NT_SUCCESS(NtQueryValueKey(KeyHandle, &ValueName, KeyValuePartialInformation, &Value, sizeof(Value), &ResultLength)) &&
			Value.Information.Type == REG_DWORD &&
			Value.Information.DataLength == sizeof(ULONG)) {

			if (*(ULONG UNALIGNED *) Value.Information.Data != 0) {
				KexData.Features |= Switches[Index].Feature;
			} else {
				KexData.Features &= ~Switches[Index].Feature;
			}
		}
	}

	NtClose(KeyHandle);
}

STATIC ULONG KexpParseDWriteMode(
	IN	PCWSTR	Text)
{
	if (KexEqualNoCaseW(Text, L"auto")) return KEX8_DWMODE_AUTO;
	if (KexEqualNoCaseW(Text, L"native")) return KEX8_DWMODE_NATIVE;
	if (KexEqualNoCaseW(Text, L"core")) return KEX8_DWMODE_CORE;
	return KEX8_DWMODE_NONE;
}

STATIC VOID KexpApplyInherited(
	VOID)
{
	KexData.WinVerSpoof = Received.WinVerSpoof;
	KexData.Verbose = Received.Verbose;
	KexData.DisableTls13 = Received.DisableTls13;
	KexData.DWriteMode = Received.DWriteMode;

#ifdef _M_X64
	// The runtime exists only for x64.
	KexData.EnableD3D12 = Received.EnableD3D12;
#endif
}

//
// Read the per-program options from the IFEO key of the current EXE.
// All options are optional; missing values keep their defaults (zero).
//
// A child of a Kex8 program takes the settings of its parent, unless it has an
// entry of its own: then those are the settings the user chose for it.
//
STATIC VOID KexpReadIfeoOptions(
	VOID)
{
	NTSTATUS Status;
	HANDLE KeyHandle;
	WCHAR Text[16];
	BOOLEAN OwnEntry;

	Status = LdrOpenImageFileOptionsKey(
		&NtCurrentPeb()->ProcessParameters->ImagePathName,
		FALSE,
		&KeyHandle);

	if (!NT_SUCCESS(Status)) {
		if ((Received.Flags & KEX8_INHERIT_PRESENT) && KexFeature(KEX8_FEATURE_INHERIT_SETTINGS)) {
			KexpApplyInherited();
		}

		return;
	}

	OwnEntry = NT_SUCCESS(LdrQueryImageFileKeyOption(KeyHandle, L"VerifierDlls", REG_SZ, Text, sizeof(Text), NULL)) &&
			   KexEqualNoCaseW(Text, L"kxdll.dll");

	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_LIMITED_MODE,
		REG_DWORD,
		&KexData.LimitedMode,
		sizeof(KexData.LimitedMode),
		NULL);

	if (!OwnEntry && (Received.Flags & KEX8_INHERIT_PRESENT)) {
		if (KexFeature(KEX8_FEATURE_INHERIT_SETTINGS)) {
			KexpApplyInherited();
		}

		NtClose(KeyHandle);
		return;
	}

	if (NT_SUCCESS(LdrQueryImageFileKeyOption(KeyHandle, L"KEX_DWriteMode", REG_SZ, Text, sizeof(Text), NULL))) {
		KexData.DWriteMode = KexpParseDWriteMode(Text);
	}

	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_VERBOSE,
		REG_DWORD,
		&KexData.Verbose,
		sizeof(KexData.Verbose),
		NULL);

	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_WINVER_SPOOF,
		REG_DWORD,
		&KexData.WinVerSpoof,
		sizeof(KexData.WinVerSpoof),
		NULL);

	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_DISABLE_TLS13,
		REG_DWORD,
		&KexData.DisableTls13,
		sizeof(KexData.DisableTls13),
		NULL);

	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_DISABLE_FOR_CHILD,
		REG_DWORD,
		&KexData.DisableForChild,
		sizeof(KexData.DisableForChild),
		NULL);

	if (OwnEntry) {
		LdrQueryImageFileKeyOption(
			KeyHandle,
			KEX8_IFEO_ENABLE_VULKAN_SYNC2,
			REG_DWORD,
			&KexData.EnableVulkanSync2,
			sizeof(KexData.EnableVulkanSync2),
			NULL);
		LdrQueryImageFileKeyOption(
			KeyHandle,
			KEX8_IFEO_ENABLE_VKD3D,
			REG_DWORD,
			&KexData.EnableVkd3d,
			sizeof(KexData.EnableVkd3d),
			NULL);
	}

	// The entry which Kex8Svc made for a program started elevated (elevate.c).
	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_TEMPORARY,
		REG_DWORD,
		&KexData.TemporaryEntry,
		sizeof(KexData.TemporaryEntry),
		NULL);

#ifdef _M_X64
	// The runtime exists only for x64.
	LdrQueryImageFileKeyOption(
		KeyHandle,
		KEX8_IFEO_ENABLE_D3D12,
		REG_DWORD,
		&KexData.EnableD3D12,
		sizeof(KexData.EnableD3D12),
		NULL);
#endif

	NtClose(KeyHandle);
}

BOOLEAN NTAPI KexIsD3D12On7Enabled(
	VOID)
{
	return (KexData.EnableD3D12 != 0);
}

BOOLEAN NTAPI KexIsTls13Disabled(
	VOID)
{
	return (KexData.DisableTls13 != 0);
}

//
// For KxDw, which reads KEX_DWriteMode itself, but cannot know what was inherited.
//
ULONG NTAPI KexQueryDWriteMode(
	VOID)
{
	return KexData.DWriteMode;
}

//
// What a child of this process gets. A shell which only passes Kex8 on hands on
// what it got.
//
VOID KexBuildInheritance(
	OUT	KEX8_INHERITED	*Inherited)
{
	if (KexData.Relay) {
		*Inherited = Received;
		return;
	}

	RtlZeroMemory(Inherited, sizeof(*Inherited));
	Inherited->Flags = KEX8_INHERIT_PRESENT;

	if (!KexFeature(KEX8_FEATURE_SHELL_RELAY)) {
		Inherited->Flags |= KEX8_INHERIT_NO_SHELL_RELAY;
	}
	Inherited->WinVerSpoof = KexData.WinVerSpoof;
	Inherited->Verbose = KexData.Verbose;
	Inherited->DisableTls13 = KexData.DisableTls13;
	Inherited->EnableD3D12 = KexData.EnableD3D12;
	Inherited->DWriteMode = KexData.DWriteMode;
}

NTSTATUS KexDataInitialize(
	IN	PVOID					DllBase,
	IN	CONST KEX8_INHERITED	*Inherited OPTIONAL)
{
	NTSTATUS Status;

	KexData.DllBase = DllBase;
	KexpReadFeatures();

	if (Inherited != NULL && (Inherited->Flags & KEX8_INHERIT_PRESENT)) {
		Received = *Inherited;
		KexData.Relay = (Inherited->Flags & KEX8_INHERIT_RELAY) != 0 && KexFeature(KEX8_FEATURE_SHELL_RELAY);
	}

	KexpReadIfeoOptions();

	Status = KexpInitializeWinDirNt();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not determine the NT path of the Windows directory (0x%08lx)\n", Status);
		return Status;
	}

	Status = KexpInitializeKexDir();

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not read KexDir from " "HKLM\\SOFTWARE\\Kex8" " (0x%08lx). Is Kex8 installed?\n", Status);
		return Status;
	}

	KexData.Initialized = TRUE;
	return STATUS_SUCCESS;
}
