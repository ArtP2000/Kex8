///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     ash.c
//
// Abstract:
//
//     Tells whether an address belongs to a Windows module. Exported for the
//     extended DLLs; the name is the one of VxKex NEXT.
//
//     Modules are identified by the file their memory is mapped from, not by
//     the loader's module list. That works under any loader state, needs no
//     lock, and an address inside a module which is being unloaded by another
//     thread simply yields no name.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

//
// The last path component of Path, sharing its buffer.
//
VOID KexGetBaseName(
	IN	PCUNICODE_STRING	Path,
	OUT	PUNICODE_STRING		BaseName)
{
	USHORT Index;

	for (Index = Path->Length / sizeof(WCHAR); Index > 0; --Index) {
		if (Path->Buffer[Index - 1] == '\\' || Path->Buffer[Index - 1] == '/') {
			break;
		}
	}

	BaseName->Buffer = &Path->Buffer[Index];
	BaseName->Length = Path->Length - (Index * sizeof(WCHAR));
	BaseName->MaximumLength = BaseName->Length;
}

//
// Gets the NT path of the image containing Address. Fails if the address is
// not inside an image, which includes files mapped as data.
//
NTSTATUS KexQueryImageName(
	IN	LPCVOID				Address,
	OUT	PKEX8_IMAGE_NAME	ImageName)
{
	NTSTATUS Status;
	MEMORY_BASIC_INFORMATION BasicInformation;

	Status = NtQueryVirtualMemory(
		NtCurrentProcess(),
		(PVOID) Address,
		MemoryBasicInformation,
		&BasicInformation,
		sizeof(BasicInformation),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	if (BasicInformation.Type != MEM_IMAGE) {
		return STATUS_INVALID_IMAGE_FORMAT;
	}

	return NtQueryVirtualMemory(
		NtCurrentProcess(),
		(PVOID) Address,
		MemoryMappedFilenameInformation,
		ImageName,
		sizeof(*ImageName),
		NULL);
}

//
// Windows components are the images under %SystemRoot%, except for the ones
// in %SystemRoot%\Temp (installers often copy themselves there).
//
BOOLEAN KexIsWindowsImageName(
	IN	PCUNICODE_STRING	ImageName)
{
	// With no Windows directory, the empty prefix would match everything.
	if (KexData.WinDirNt.Length == 0) {
		return FALSE;
	}

	return (RtlPrefixUnicodeString(&KexData.WinDirNt, ImageName, TRUE) &&
			!RtlPrefixUnicodeString(&KexData.WinTempDirNt, ImageName, TRUE) &&
			!KexIsInstallerCacheName(ImageName, &KexData.WinDirNt));
}

BOOLEAN NTAPI AshModuleIsWindowsModule(
	IN	LPCVOID	AddressInsideModule)
{
	KEX8_IMAGE_NAME ImageName;

	if (!NT_SUCCESS(KexQueryImageName(AddressInsideModule, &ImageName))) {
		return FALSE;
	}

	return KexIsWindowsImageName(&ImageName.Name);
}
