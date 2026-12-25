///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     harderr.c
//
// Abstract:
//
//     Writes the failures of the loader to the log in a readable form.
//
//     When the static imports of a program cannot be resolved, the loader
//     raises a hard error and the process ends. The message box may never be
//     seen (error mode of the process, no desktop), leaving nothing but an
//     exit code. On top of that, the box does not tell which DLL lacks the
//     function. The Windows 8.1 loader passes these parameters:
//
//       STATUS_DLL_NOT_FOUND         [0] name of the DLL
//       STATUS_ENTRYPOINT_NOT_FOUND  [0] name of the function
//                                    [1] full path of the IMPORTING module
//                                    [2] the status again
//       STATUS_ORDINAL_NOT_FOUND     [0] the ordinal, minus the ordinal base
//                                        of the DLL (almost always 1)
//                                    [1] full path of the IMPORTING module
//                                    [2] the status again
//
//     So the DLL is looked up in the import directory of the importing module.
//
//     The handler only reports. The original system service is always called,
//     and the system still shows its usual message.
//
//     The parameters can come from any program which calls NtRaiseHardError,
//     and KxDll has no exception handling, so they are read with
//     NtReadVirtualMemory, which simply fails on a bad address.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define HARD_ERROR_MAX_PARAMETERS	4
#define HARD_ERROR_STRING_CCH		300
#define HARD_ERROR_OVERRIDE_MODE	0x10000000

typedef NTSTATUS (NTAPI *PNT_RAISE_HARD_ERROR) (
	IN	NTSTATUS	ErrorStatus,
	IN	ULONG		NumberOfParameters,
	IN	ULONG		UnicodeStringParameterMask,
	IN	PULONG_PTR	Parameters,
	IN	ULONG		ValidResponseOptions,
	OUT	PULONG		Response);

STATIC PNT_RAISE_HARD_ERROR OriginalNtRaiseHardError = NULL;

STATIC BOOLEAN KexpReadMemory(
	IN	PVOID	Address,
	OUT	PVOID	Buffer,
	IN	SIZE_T	Size)
{
	SIZE_T BytesRead;

	return NT_SUCCESS(NtReadVirtualMemory(NtCurrentProcess(), Address, Buffer, Size, &BytesRead));
}

STATIC VOID KexpReadStringParameter(
	IN	ULONG_PTR	Parameter,
	OUT	PWSTR		Buffer,
	IN	ULONG		BufferCch)
{
	UNICODE_STRING String;
	ULONG Cch;

	Buffer[0] = '\0';

	if (!KexpReadMemory((PVOID) Parameter, &String, sizeof(String))) {
		return;
	}

	Cch = String.Length / sizeof(WCHAR);

	if (Cch >= BufferCch) {
		Cch = BufferCch - 1;
	}

	if (KexpReadMemory(String.Buffer, Buffer, Cch * sizeof(WCHAR))) {
		Buffer[Cch] = '\0';
	}
}

STATIC BOOLEAN KexpNameIs(
	IN	PCSTR	Name,
	IN	PCWSTR	Expected)
{
	ULONG Index;

	for (Index = 0; Expected[Index] != '\0'; ++Index) {
		if ((WCHAR) (UCHAR) Name[Index] != Expected[Index]) {
			return FALSE;
		}
	}

	return (Name[Index] == '\0');
}

//
// The string at Rva of the image, if all of it can be read, else NULL.
//
STATIC PCSTR KexpImageString(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG					Rva)
{
	ULONG Readable = KexImageReadableBytes(View, Rva);
	ULONG Index;

	for (Index = 0; Index < Readable; ++Index) {
		if (View->Base[Rva + Index] == '\0') {
			return (PCSTR) View->Base + Rva;
		}
	}

	return NULL;
}

//
// Finds the DLL which the module with the given full path imports the function
// (or, with Function == NULL, the ordinal) from. The loader is still working
// on the module, so all it is safe to assume is that the image is mapped:
// everything read is checked to lie in a part of the image which can be read
// (sections without access, damaged tables).
//
STATIC PCSTR KexpFindImportedFrom(
	IN	PCWSTR	ImporterPath,
	IN	PCWSTR	Function OPTIONAL,
	IN	ULONG	Ordinal)
{
	PLIST_ENTRY Head;
	PLIST_ENTRY Entry;
	PLDR_DATA_TABLE_ENTRY Module;
	UNICODE_STRING Path;
	PIMAGE_NT_HEADERS NtHeaders;
	PIMAGE_DATA_DIRECTORY Directory;
	KEX_IMAGE_VIEW View;
	ULONG DescriptorRva;

	RtlInitUnicodeString(&Path, ImporterPath);

	Head = &NtCurrentPeb()->Ldr->InLoadOrderModuleList;
	Module = NULL;

	for (Entry = Head->Flink; Entry != Head; Entry = Entry->Flink) {
		PLDR_DATA_TABLE_ENTRY Candidate;

		Candidate = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);

		if (RtlEqualUnicodeString(&Candidate->FullDllName, &Path, TRUE)) {
			Module = Candidate;
			break;
		}
	}

	if (Module == NULL) {
		return NULL;
	}

	NtHeaders = RtlImageNtHeader(Module->DllBase);

	if (NtHeaders == NULL || NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {
		return NULL;
	}

	KexInitializeImageView(&View, Module->DllBase, NtHeaders);
	Directory = &NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

	for (DescriptorRva = Directory->VirtualAddress;
		 KexImageReadableBytes(&View, DescriptorRva) >= sizeof(IMAGE_IMPORT_DESCRIPTOR);
		 DescriptorRva += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {

		PIMAGE_IMPORT_DESCRIPTOR Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (View.Base + DescriptorRva);
		PCSTR DllName;
		ULONG ThunkRva;

		if (Descriptor->Name == 0) {
			break;
		}

		DllName = KexpImageString(&View, Descriptor->Name);

		if (DllName == NULL) {
			continue;
		}

		// The first thunks have been overwritten if the import was already bound.
		ThunkRva = Descriptor->OriginalFirstThunk ? Descriptor->OriginalFirstThunk : Descriptor->FirstThunk;

		for (; KexImageReadableBytes(&View, ThunkRva) >= sizeof(IMAGE_THUNK_DATA); ThunkRva += sizeof(IMAGE_THUNK_DATA)) {
			PIMAGE_THUNK_DATA Thunk = (PIMAGE_THUNK_DATA) (View.Base + ThunkRva);

			if (Thunk->u1.AddressOfData == 0) {
				break;
			}

			if (IMAGE_SNAP_BY_ORDINAL(Thunk->u1.Ordinal)) {
				// The ordinal base of the DLL is not known here.
				if (Function == NULL &&
					(IMAGE_ORDINAL(Thunk->u1.Ordinal) == Ordinal + 1 || IMAGE_ORDINAL(Thunk->u1.Ordinal) == Ordinal)) {
					return DllName;
				}
			} else if (Function != NULL && Thunk->u1.AddressOfData <= 0xFFFFFFFF) {
				PCSTR Name = KexpImageString(&View, (ULONG) Thunk->u1.AddressOfData + FIELD_OFFSET(IMAGE_IMPORT_BY_NAME, Name));

				if (Name != NULL && KexpNameIs(Name, Function)) {
					return DllName;
				}
			}
		}
	}

	return NULL;
}

//
// A remark for the log if the DLL is one of our own, since the rewritten
// import name would otherwise be confusing.
//
STATIC PCSTR KexpExtendedDllRemark(
	IN	PCSTR	DllName OPTIONAL)
{
	WCHAR Buffer[64];
	UNICODE_STRING Wide;
	ULONG Index;

	if (DllName == NULL) {
		return "";
	}

	for (Index = 0; DllName[Index] != '\0'; ++Index) {
		if (Index == ARRAYSIZE(Buffer)) {
			return "";
		}

		Buffer[Index] = (WCHAR) (UCHAR) DllName[Index];
	}

	Wide.Buffer = Buffer;
	Wide.Length = (USHORT) (Index * sizeof(WCHAR));
	Wide.MaximumLength = Wide.Length;

	return KexIsExtendedDllName(&Wide) ? " (a Kex8 extended DLL: Kex8 does not provide this yet)" : "";
}

STATIC VOID KexpReportHardError(
	IN	NTSTATUS	ErrorStatus,
	IN	ULONG		NumberOfParameters,
	IN	ULONG		UnicodeStringParameterMask,
	IN	PULONG_PTR	Parameters)
{
	ULONG_PTR Copy[HARD_ERROR_MAX_PARAMETERS];
	WCHAR First[HARD_ERROR_STRING_CCH];
	WCHAR Second[HARD_ERROR_STRING_CCH];
	NTSTATUS Status;
	ULONG Count;
	PCSTR DllName;

	Status = ErrorStatus & ~HARD_ERROR_OVERRIDE_MODE;

	if (Status == STATUS_SERVICE_NOTIFICATION) {
		// A message box, not an error.
		return;
	}

	Count = min(NumberOfParameters, HARD_ERROR_MAX_PARAMETERS);
	First[0] = '\0';
	Second[0] = '\0';
	Copy[0] = 0;
	Copy[1] = 0;

	if (Count != 0 && !KexpReadMemory(Parameters, Copy, Count * sizeof(ULONG_PTR))) {
		Count = 0;
	}

	if (Count >= 1 && (UnicodeStringParameterMask & 1)) {
		KexpReadStringParameter(Copy[0], First, ARRAYSIZE(First));
	}

	if (Count >= 2 && (UnicodeStringParameterMask & 2)) {
		KexpReadStringParameter(Copy[1], Second, ARRAYSIZE(Second));
	}

	if (Status == STATUS_DLL_NOT_FOUND && Count >= 1) {
		KexLog("Loader error: the DLL %ws was not found\n", First);

	} else if (Status == STATUS_ENTRYPOINT_NOT_FOUND && Count >= 2) {
		DllName = KexpFindImportedFrom(Second, First, 0);

		KexLog("Loader error: the function %ws was not found in %hs%hs, imported by %ws\n",
			   First, DllName ? DllName : "(unknown DLL)", KexpExtendedDllRemark(DllName), Second);

	} else if (Status == STATUS_ORDINAL_NOT_FOUND && Count >= 2) {
		DllName = KexpFindImportedFrom(Second, NULL, (ULONG) Copy[0]);

		KexLog("Loader error: the ordinal %lu was not found in %hs%hs, imported by %ws\n",
			   (ULONG) Copy[0] + 1, DllName ? DllName : "(unknown DLL)", KexpExtendedDllRemark(DllName), Second);

	} else {
		KexLog("Hard error 0x%08lx (%lu parameters): \"%ws\" \"%ws\"\n",
			   Status, NumberOfParameters, First, Second);
	}
}

STATIC NTSTATUS NTAPI Ext_NtRaiseHardError(
	IN	NTSTATUS	ErrorStatus,
	IN	ULONG		NumberOfParameters,
	IN	ULONG		UnicodeStringParameterMask,
	IN	PULONG_PTR	Parameters,
	IN	ULONG		ValidResponseOptions,
	OUT	PULONG		Response)
{
	KexpReportHardError(ErrorStatus, NumberOfParameters, UnicodeStringParameterMask, Parameters);

	return OriginalNtRaiseHardError(
		ErrorStatus,
		NumberOfParameters,
		UnicodeStringParameterMask,
		Parameters,
		ValidResponseOptions,
		Response);
}

NTSTATUS KexInstallHardErrorHandler(
	VOID)
{
	return KexHkHookSyscall(
		(PVOID) NtRaiseHardError,
		(PVOID) Ext_NtRaiseHardError,
		(PVOID *) &OriginalNtRaiseHardError);
}
