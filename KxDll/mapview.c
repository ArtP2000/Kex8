///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     mapview.c
//
// Abstract:
//
//     Hook of NtMapViewOfSection, which gives us control right after a DLL has
//     been mapped into the process and before the loader resolves its imports.
//
//     On Windows 8.1 the LdrRegisterDllNotification callback is only called
//     after the imports of a DLL have already been resolved, which is too late
//     for rewriting them. VxKex NEXT therefore hooks NtMapViewOfSection on
//     Windows 8/8.1 too; this is the same mechanism, but it is the only one
//     here, and it is cheaper:
//
//       - the image is classified by comparing its NT path (as returned by
//         MemoryMappedFilenameInformation) with the NT path of the Windows
//         directory, which was computed once at startup. NEXT converts every
//         path to a DOS path by opening the symbolic link of every drive
//         letter A-Z for each mapped image.
//       - no heap allocations are made.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

typedef NTSTATUS (NTAPI *PNT_MAP_VIEW_OF_SECTION) (
	IN		HANDLE			SectionHandle,
	IN		HANDLE			ProcessHandle,
	IN OUT	PVOID			*BaseAddress,
	IN		ULONG_PTR		ZeroBits,
	IN		SIZE_T			CommitSize,
	IN OUT	PLARGE_INTEGER	SectionOffset OPTIONAL,
	IN OUT	PSIZE_T			ViewSize,
	IN		SECTION_INHERIT	InheritDisposition,
	IN		ULONG			AllocationType,
	IN		ULONG			Win32Protect);

STATIC PNT_MAP_VIEW_OF_SECTION OriginalNtMapViewOfSection = NULL;

//
// Decide whether the image which was just mapped at ImageBase should have its
// imports rewritten, and do it if so.
//
STATIC VOID KexpProcessMappedView(
	IN	PVOID	ImageBase,
	IN	SIZE_T	ViewSize)
{
	NTSTATUS Status;
	KEX8_IMAGE_NAME MappedName;
	UNICODE_STRING BaseName;
	PIMAGE_NT_HEADERS NtHeaders;

	//
	// Only image mappings (LoadLibrary, static imports) are interesting.
	// Data mappings of PE files must not be touched.
	//

	Status = KexQueryImageName(ImageBase, &MappedName);

	if (!NT_SUCCESS(Status)) {
		if (Status != STATUS_INVALID_IMAGE_FORMAT) {
			KexLogVerbose("Could not get the file name of the image at %p (0x%08lx)\n", ImageBase, Status);
		}

		return;
	}

	//
	// A view of only the start of an image, which is how the shell reads the
	// headers of a program. The import table is not even mapped.
	//

	NtHeaders = RtlImageNtHeader(ImageBase);

	if (NtHeaders == NULL || ViewSize < NtHeaders->OptionalHeader.SizeOfImage) {
		return;
	}

	if (KexIsWindowsImageName(&MappedName.Name)) {
		//
		// WinHTTP does TLS in webio.dll. Its SSPI imports are the one thing
		// redirected in a Windows DLL, for TLS 1.3 (see KxSspi).
		//

		KexGetBaseName(&MappedName.Name, &BaseName);

		if (KexIsSecurityRewrittenWindowsDll(&BaseName)) {
			KexRewriteImageImports(ImageBase, &MappedName.Name, TRUE);
		}

		return;
	}

	//
	// Our own extended DLLs are not touched either.
	//

	KexGetBaseName(&MappedName.Name, &BaseName);

	if (KexData.LimitedMode != 0 || KexIsExtendedDllName(&BaseName)) {
		return;
	}

	if (KexIsD3D12RuntimeName(&BaseName)) {
		Status = KexRewriteD3D12RuntimeImports(ImageBase, &MappedName.Name);

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not prepare %wZ (0x%08lx)\n", &MappedName.Name, Status);
		}

		return;
	}

	KexRewriteImageImports(ImageBase, &MappedName.Name, FALSE);
}

STATIC NTSTATUS NTAPI Ext_NtMapViewOfSection(
	IN		HANDLE			SectionHandle,
	IN		HANDLE			ProcessHandle,
	IN OUT	PVOID			*BaseAddress,
	IN		ULONG_PTR		ZeroBits,
	IN		SIZE_T			CommitSize,
	IN OUT	PLARGE_INTEGER	SectionOffset OPTIONAL,
	IN OUT	PSIZE_T			ViewSize,
	IN		SECTION_INHERIT	InheritDisposition,
	IN		ULONG			AllocationType,
	IN		ULONG			Win32Protect)
{
	NTSTATUS Status;

	Status = OriginalNtMapViewOfSection(
		SectionHandle,
		ProcessHandle,
		BaseAddress,
		ZeroBits,
		CommitSize,
		SectionOffset,
		ViewSize,
		InheritDisposition,
		AllocationType,
		Win32Protect);

	//
	// Note: for images, success codes include STATUS_IMAGE_NOT_AT_BASE and
	// STATUS_IMAGE_MACHINE_TYPE_MISMATCH.
	//

	//
	// The loader maps images so that they can be written to (and relocated). A view
	// only for reading is someone looking at the file, and could not be changed.
	//

	if (NT_SUCCESS(Status) &&
		(Win32Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0 &&
		ProcessHandle == NtCurrentProcess() &&
		BaseAddress != NULL &&
		*BaseAddress != NULL &&
		ViewSize != NULL) {

		KexpProcessMappedView(*BaseAddress, *ViewSize);
	}

	return Status;
}

NTSTATUS KexInstallMapViewHook(
	VOID)
{
	return KexHkHookSyscall(
		(PVOID) NtMapViewOfSection,
		(PVOID) Ext_NtMapViewOfSection,
		(PVOID *) &OriginalNtMapViewOfSection);
}
