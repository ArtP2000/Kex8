#include "kxdllp.h"

// Setup links these private names to the original files in VKD3D. The names
// fit the space occupied by the original import names in the image.
STATIC CONST struct {
	PCSTR Name;
	PCSTR Alias;
	PCWSTR AliasFile;
} Vkd3dDlls[] = {
	{ "d3d12", "vkd3d", L"\\vkd3d.dll" },
	{ "dxgi", "vkgi", L"\\vkgi.dll" },
	{ "d3d12core", "vkd3dcore", L"\\vkd3dcore.dll" },
};

STATIC BOOLEAN Vkd3dCoreAvailable;
STATIC LONG volatile NeededVkd3dDlls;

STATIC BOOLEAN KexpIsVkd3dDllUsable(IN PCWSTR AliasFile)
{
	struct {
		ULONG Signature;
		IMAGE_FILE_HEADER Header;
		USHORT Magic;
	} Pe;
	IMAGE_DOS_HEADER Dos;
	WCHAR Buffer[KEX8_PATH_CCH];
	UNICODE_STRING Path = { 0, sizeof(Buffer), Buffer };
	UNICODE_STRING NtPath;
	OBJECT_ATTRIBUTES Attributes;
	IO_STATUS_BLOCK IoStatus;
	LARGE_INTEGER Offset;
	HANDLE File;
	NTSTATUS Status;

	if (!NT_SUCCESS(RtlAppendUnicodeStringToString(&Path, &KexData.Kex3264Dir)) ||
		!NT_SUCCESS(RtlAppendUnicodeToString(&Path, AliasFile)) ||
		!RtlDosPathNameToNtPathName_U(Path.Buffer, &NtPath, NULL, NULL)) {
		return FALSE;
	}

	InitializeObjectAttributes(&Attributes, &NtPath, OBJ_CASE_INSENSITIVE, NULL, NULL);
	Status = NtOpenFile(&File, FILE_READ_DATA | SYNCHRONIZE, &Attributes, &IoStatus,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT);
	RtlFreeUnicodeString(&NtPath);
	if (!NT_SUCCESS(Status)) {
		return FALSE;
	}

	Offset.QuadPart = 0;
	Status = NtReadFile(File, NULL, NULL, NULL, &IoStatus, &Dos, sizeof(Dos), &Offset, NULL);
	if (!NT_SUCCESS(Status) || IoStatus.Information != sizeof(Dos) ||
		Dos.e_magic != IMAGE_DOS_SIGNATURE || Dos.e_lfanew < (LONG) sizeof(Dos)) {
		NtClose(File);
		return FALSE;
	}

	Offset.QuadPart = Dos.e_lfanew;
	Status = NtReadFile(File, NULL, NULL, NULL, &IoStatus, &Pe, sizeof(Pe), &Offset, NULL);
	NtClose(File);
	return NT_SUCCESS(Status) && IoStatus.Information >= sizeof(ULONG) + sizeof(IMAGE_FILE_HEADER) + sizeof(USHORT) &&
		Pe.Signature == IMAGE_NT_SIGNATURE && (Pe.Header.Characteristics & IMAGE_FILE_DLL) != 0 &&
		Pe.Header.SizeOfOptionalHeader >= sizeof(Pe.Magic) &&
#ifdef _M_X64
		Pe.Header.Machine == IMAGE_FILE_MACHINE_AMD64 && Pe.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
#else
		Pe.Header.Machine == IMAGE_FILE_MACHINE_I386 && Pe.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC;
#endif
}

VOID KexInitializeVkd3d(VOID)
{
	if (!KexData.EnableVkd3d) {
		return;
	}

	KexData.EnableD3D12 = 0;
	KexData.EnableVkd3d = KexpIsVkd3dDllUsable(Vkd3dDlls[0].AliasFile) &&
		KexpIsVkd3dDllUsable(Vkd3dDlls[1].AliasFile);
	if (!KexData.EnableVkd3d) {
		KexLog("VKD3D + DXVK is unavailable. Check d3d12.dll and dxgi.dll in the VKD3D folder for this architecture.\n");
		return;
	}

	Vkd3dCoreAvailable = KexpIsVkd3dDllUsable(Vkd3dDlls[2].AliasFile);
}

PCSTR KexLookupVkd3dDll(IN PCSTR Name, IN ULONG Length)
{
	ULONG Index;
	ULONG Count;

	if (!KexData.EnableVkd3d) {
		return NULL;
	}

	if (Length > 4 && KexEqualNoCaseA_N(Name + Length - 4, ".dll", 4)) {
		Length -= 4;
	}

	Count = Vkd3dCoreAvailable ? ARRAYSIZE(Vkd3dDlls) : ARRAYSIZE(Vkd3dDlls) - 1;
	for (Index = 0; Index < Count; ++Index) {
		PCSTR Alias = Vkd3dDlls[Index].Alias;
		PCSTR Original = Vkd3dDlls[Index].Name;

		if ((Length == KexStringLengthA(Original) && KexEqualNoCaseA_N(Name, Original, Length)) ||
			(Length == KexStringLengthA(Alias) && KexEqualNoCaseA_N(Name, Alias, Length))) {
			return Alias;
		}
	}

	return NULL;
}

VOID KexNoteVkd3dDllNeeded(IN PCSTR Alias)
{
	ULONG Index;

	for (Index = 0; Index < ARRAYSIZE(Vkd3dDlls); ++Index) {
		if (KexEqualA(Alias, Vkd3dDlls[Index].Alias)) {
			InterlockedOr(&NeededVkd3dDlls, 1L << Index);
			return;
		}
	}
}

PCSTR KexNextNeededVkd3dDll(IN OUT PULONG Index)
{
	while (*Index < ARRAYSIZE(Vkd3dDlls)) {
		ULONG Current = (*Index)++;
		if (NeededVkd3dDlls & (1L << Current)) {
			return Vkd3dDlls[Current].Alias;
		}
	}

	return NULL;
}
