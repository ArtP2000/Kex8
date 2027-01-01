#include "kxdllp.h"

STATIC BOOLEAN KexpIsVkd3dDllUsable(IN PCWSTR FileName)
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
		!NT_SUCCESS(RtlAppendUnicodeToString(&Path, FileName)) ||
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
    if (!KexData.EnableVkd3d || KexData.LimitedMode != 0) {
        KexData.EnableVkd3d = 0;
        return;
    }

    KexData.EnableD3D12 = 0;
    KexData.EnableVkd3d = KexpIsVkd3dDllUsable(L"\\libvkd3d.dll");
    if (!KexData.EnableVkd3d) {
        KexLog("VKD3D is unavailable. Check libvkd3d.dll for this architecture.\n");
    }
}

BOOLEAN NTAPI KexIsVkd3dEnabled(VOID)
{
    return KexData.EnableVkd3d != 0;
}
