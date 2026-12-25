///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dllpath.c
//
// Abstract:
//
//     Makes the extended DLLs (%KexDir%\Kex32 or Kex64) findable by the loader.
//
//     On Windows 8.1 a process normally starts with an empty
//     ProcessParameters->DllPath; the loader then computes the default search
//     path itself, and that path includes the directories listed in %PATH%.
//     So, like VxKex NEXT does on Windows 8+, we:
//
//       1. add Kex3264Dir with LdrAddDllDirectory, which covers loads that use
//          LOAD_LIBRARY_SEARCH_USER_DIRS / LOAD_LIBRARY_SEARCH_DEFAULT_DIRS;
//       2. prepend Kex3264Dir to %PATH%, which covers the default search order
//          (static imports and plain LoadLibrary).
//
//     The Windows 7 code path which shrinks and rewrites a non-empty DllPath
//     is intentionally not present.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

NTSTATUS KexAddKex3264DirToSearchPath(
	IN	BOOLEAN	SkipEnvironment)
{
	NTSTATUS Status;
	PVOID Cookie;
	UNICODE_STRING PathName = RTL_CONSTANT_STRING(L"Path");
	UNICODE_STRING OldPath;
	UNICODE_STRING NewPath;
	UNICODE_STRING Prefix;
	PVOID Heap;

	Heap = RtlProcessHeap();

	if (NtCurrentPeb()->ProcessParameters->DllPath.Length != 0) {
		KexLog("Warning: the process was created with a custom DllPath. "
			   "Extended DLLs may not be found by the loader.\n");
	}

	//
	// 1. LdrAddDllDirectory.
	//
	//    Do not call LdrSetDefaultDllDirectories here. It would switch the
	//    whole process to the LOAD_LIBRARY_SEARCH_* search order, which leaves
	//    out %PATH% and the current directory, so programs that load DLLs from
	//    those places would stop working under Kex8.
	//

	Status = LdrAddDllDirectory(&KexData.Kex3264Dir, &Cookie);

	if (!NT_SUCCESS(Status)) {
		KexLog("LdrAddDllDirectory(%wZ) failed (0x%08lx)\n", &KexData.Kex3264Dir, Status);
	}

	if (SkipEnvironment) {
		return STATUS_SUCCESS;
	}

	//
	// 2. Prepend Kex3264Dir to %PATH%.
	//

	OldPath.Buffer = NULL;
	OldPath.Length = 0;
	OldPath.MaximumLength = 0;

	Status = RtlQueryEnvironmentVariable_U(NULL, &PathName, &OldPath);

	if (Status == STATUS_BUFFER_TOO_SMALL) {
		OldPath.MaximumLength = OldPath.Length + sizeof(WCHAR);
		OldPath.Buffer = (PWSTR) RtlAllocateHeap(Heap, 0, OldPath.MaximumLength);

		if (!OldPath.Buffer) {
			return STATUS_NO_MEMORY;
		}

		Status = RtlQueryEnvironmentVariable_U(NULL, &PathName, &OldPath);

		if (!NT_SUCCESS(Status)) {
			RtlFreeHeap(Heap, 0, OldPath.Buffer);
			return Status;
		}
	} else if (Status != STATUS_VARIABLE_NOT_FOUND && !NT_SUCCESS(Status)) {
		return Status;
	}

	//
	// If %PATH% already starts with "Kex3264Dir;" (inherited from a parent
	// process which also runs with Kex8), don't add it again.
	//

	Prefix = OldPath;

	if (Prefix.Length > KexData.Kex3264Dir.Length) {
		Prefix.Length = KexData.Kex3264Dir.Length;

		if (RtlEqualUnicodeString(&Prefix, &KexData.Kex3264Dir, TRUE) &&
			OldPath.Buffer[Prefix.Length / sizeof(WCHAR)] == ';') {

			RtlFreeHeap(Heap, 0, OldPath.Buffer);
			return STATUS_SUCCESS;
		}
	}

	NewPath.Length = 0;
	NewPath.MaximumLength = 0;

	//
	// Compute the required size in a wider type first: MaximumLength is a
	// USHORT, and a huge %PATH% (near 32 KB) would otherwise overflow it and
	// leave the environment variable truncated.
	//

	{
		SIZE_T Required;

		Required = (SIZE_T) KexData.Kex3264Dir.Length + sizeof(WCHAR) + OldPath.Length + sizeof(WCHAR);

		if (Required > 0xFFFF) {
			if (OldPath.Buffer) {
				RtlFreeHeap(Heap, 0, OldPath.Buffer);
			}

			return STATUS_BUFFER_TOO_SMALL;
		}

		NewPath.MaximumLength = (USHORT) Required;
	}

	NewPath.Buffer = (PWSTR) RtlAllocateHeap(Heap, 0, NewPath.MaximumLength);

	if (!NewPath.Buffer) {
		if (OldPath.Buffer) {
			RtlFreeHeap(Heap, 0, OldPath.Buffer);
		}

		return STATUS_NO_MEMORY;
	}

	Status = RtlAppendUnicodeStringToString(&NewPath, &KexData.Kex3264Dir);

	if (NT_SUCCESS(Status) && OldPath.Length != 0) {
		Status = RtlAppendUnicodeToString(&NewPath, L";");

		if (NT_SUCCESS(Status)) {
			Status = RtlAppendUnicodeStringToString(&NewPath, &OldPath);
		}
	}

	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(Heap, 0, NewPath.Buffer);

		if (OldPath.Buffer) {
			RtlFreeHeap(Heap, 0, OldPath.Buffer);
		}

		return Status;
	}

	Status = RtlSetEnvironmentVariable(NULL, &PathName, &NewPath);

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not update %%PATH%% (0x%08lx)\n", Status);
	}

	RtlFreeHeap(Heap, 0, NewPath.Buffer);

	if (OldPath.Buffer) {
		RtlFreeHeap(Heap, 0, OldPath.Buffer);
	}

	return Status;
}
