///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     avrf.c
//
// Abstract:
//
//     Removal of the Application Verifier interception.
//
//     KxDll is loaded as an Application Verifier provider. That makes ntdll
//     load the standard provider, verifier.dll, first. verifier.dll registers
//     a provider descriptor with thunk tables for about 255 functions of
//     ntdll, kernel32, advapi32, msvcrt, ole32, user32, setupapi and oleaut32
//     (RtlAllocateHeap, RtlFreeHeap, critical sections, TLS, handles, ...),
//     and the verifier engine in ntdll redirects the import tables of every
//     module - including system DLLs - to those thunks. Measured on Windows
//     8.1: more than 100 imports of kernel32 and kernelbase each, plus the
//     heap/lock/TLS imports of every program and DLL.
//
//     The checks behind those thunks are not enabled (VerifierFlags =
//     0x80000000), so they are pure overhead. KxDll is initialized right after
//     verifier.dll, so at that point we:
//
//       1. locate verifier.dll's RTL_VERIFIER_PROVIDER_DESCRIPTOR in its
//          writable data, and give every one of its DLL descriptors an empty
//          DLL name. The engine matches those names against the names of the
//          loaded DLLs and of the DLLs they import, so from now on its thunks
//          are neither resolved nor applied to any module.
//
//          Note that changing the descriptor itself (e.g. its ProviderDlls
//          pointer or the load/unload callbacks) has no effect: the engine
//          copies those fields when the provider is registered. The DLL and
//          thunk tables are not copied, they are read in place.
//
//       2. restore the original addresses in the import tables of the modules
//          which are already loaded, in case they were redirected already.
//
//     verifier.dll itself stays loaded (unloading it is not supported by the
//     engine), but none of its code is on the call path of the program.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

//
// Replacement DLL name for the verifier.dll DLL descriptors. No module has an
// empty name, so the descriptors never match anything.
//

STATIC WCHAR NoDllName[] = L"";

#define KexpIsInRange(Pointer, Size, Base, RangeSize) \
	KexIsInRange((ULONG_PTR) (Pointer), (Size), (ULONG_PTR) (Base), (RangeSize))

//
// Find the provider descriptor of verifier.dll by scanning its writable
// sections. The descriptor is recognized by its Length field and by its
// first DLL descriptor, which is the one for ntdll.dll.
//
STATIC PRTL_VERIFIER_PROVIDER_DESCRIPTOR KexpFindVerifierProviderDescriptor(
	IN	PVOID	VerifierBase,
	IN	ULONG	VerifierSize)
{
	PIMAGE_NT_HEADERS NtHeaders;
	PIMAGE_SECTION_HEADER Section;
	ULONG Index;

	NtHeaders = RtlImageNtHeader(VerifierBase);

	if (!NtHeaders) {
		return NULL;
	}

	Section = IMAGE_FIRST_SECTION(NtHeaders);

	for (Index = 0; Index < NtHeaders->FileHeader.NumberOfSections; ++Index, ++Section) {
		PBYTE Start;
		PBYTE End;
		PBYTE Pointer;

		if (!(Section->Characteristics & IMAGE_SCN_MEM_WRITE) ||
			!KexpIsInRange(
				(PBYTE) VerifierBase + Section->VirtualAddress,
				Section->Misc.VirtualSize,
				VerifierBase,
				VerifierSize)) {

			continue;
		}

		Start = (PBYTE) VerifierBase + Section->VirtualAddress;
		End = Start + Section->Misc.VirtualSize;

		for (Pointer = Start;
			 Pointer + sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR) <= End;
			 Pointer += sizeof(PVOID)) {

			PRTL_VERIFIER_PROVIDER_DESCRIPTOR Descriptor;
			PRTL_VERIFIER_DLL_DESCRIPTOR FirstDll;
			PCWSTR DllName;

			Descriptor = (PRTL_VERIFIER_PROVIDER_DESCRIPTOR) Pointer;

			if (Descriptor->Length != sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR)) {
				continue;
			}

			FirstDll = Descriptor->ProviderDlls;

			if (!KexpIsInRange(FirstDll, sizeof(*FirstDll), VerifierBase, VerifierSize)) {
				continue;
			}

			DllName = FirstDll->DllName;

			if (!KexpIsInRange(DllName, sizeof(L"ntdll.dll"), VerifierBase, VerifierSize)) {
				continue;
			}

			if (KexEqualNoCaseW(DllName, L"ntdll.dll")) {
				return Descriptor;
			}
		}
	}

	return NULL;
}

//
// Look up the original function for a verifier thunk address.
//
STATIC PVOID KexpFindOriginalForThunk(
	IN	PRTL_VERIFIER_DLL_DESCRIPTOR	ProviderDlls,
	IN	PVOID							VerifierBase,
	IN	ULONG							VerifierSize,
	IN	PVOID							ThunkAddress)
{
	PRTL_VERIFIER_DLL_DESCRIPTOR Dll;

	//
	// The DLL and thunk descriptor arrays are NULL-terminated, but bound the
	// iteration to verifier.dll as well so a malformed descriptor cannot
	// cause out-of-bounds reads.
	//

	for (Dll = ProviderDlls;
		 KexpIsInRange(Dll, sizeof(*Dll), VerifierBase, VerifierSize) &&
		 Dll->DllName != NULL;
		 ++Dll) {

		PRTL_VERIFIER_THUNK_DESCRIPTOR Thunk;

		if (Dll->DllThunks == NULL) {
			continue;
		}

		for (Thunk = Dll->DllThunks;
			 KexpIsInRange(Thunk, sizeof(*Thunk), VerifierBase, VerifierSize) &&
			 Thunk->ThunkName != NULL;
			 ++Thunk) {

			if (Thunk->ThunkNewAddress == ThunkAddress) {
				return Thunk->ThunkOldAddress;
			}
		}
	}

	return NULL;
}

//
// Restore the import table entries of one module which point into
// verifier.dll. Returns the number of restored entries.
//
STATIC ULONG KexpRestoreModuleImports(
	IN	PLDR_DATA_TABLE_ENTRY			Module,
	IN	PVOID							VerifierBase,
	IN	ULONG							VerifierSize,
	IN	PRTL_VERIFIER_DLL_DESCRIPTOR	ProviderDlls)
{
	PBYTE Base;
	PIMAGE_NT_HEADERS NtHeaders;
	ULONG ImportRva;
	ULONG SizeOfImage;
	ULONG Restored;

	Restored = 0;
	Base = (PBYTE) Module->DllBase;
	NtHeaders = RtlImageNtHeader(Base);

	if (!NtHeaders ||
		NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {

		return 0;
	}

	SizeOfImage = NtHeaders->OptionalHeader.SizeOfImage;
	ImportRva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

	while (ImportRva != 0 &&
		   KexpIsInRange(Base + ImportRva, sizeof(IMAGE_IMPORT_DESCRIPTOR), Base, SizeOfImage)) {

		PIMAGE_IMPORT_DESCRIPTOR Descriptor;
		PULONG_PTR Iat;
		PULONG_PTR Entry;

		Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (Base + ImportRva);

		if (Descriptor->Name == 0) {
			break;
		}

		Iat = (PULONG_PTR) (Base + Descriptor->FirstThunk);

		for (Entry = Iat;
			 Descriptor->FirstThunk != 0 &&
			 KexpIsInRange(Entry, sizeof(*Entry), Base, SizeOfImage) &&
			 *Entry != 0;
			 ++Entry) {

			PVOID Original;
			PVOID BaseAddress;
			SIZE_T RegionSize;
			ULONG OldProtect;

			if (!KexpIsInRange((PVOID) *Entry, 1, VerifierBase, VerifierSize)) {
				continue;
			}

			Original = KexpFindOriginalForThunk(ProviderDlls, VerifierBase, VerifierSize, (PVOID) *Entry);

			if (Original == NULL) {
				continue;
			}

			BaseAddress = Entry;
			RegionSize = sizeof(*Entry);

			if (NT_SUCCESS(NtProtectVirtualMemory(
					NtCurrentProcess(),
					&BaseAddress,
					&RegionSize,
					PAGE_READWRITE,
					&OldProtect))) {

				*Entry = (ULONG_PTR) Original;
				++Restored;

				NtProtectVirtualMemory(
					NtCurrentProcess(),
					&BaseAddress,
					&RegionSize,
					OldProtect,
					&OldProtect);
			}
		}

		ImportRva += sizeof(IMAGE_IMPORT_DESCRIPTOR);
	}

	return Restored;
}

NTSTATUS KexDisableVerifierInterception(
	VOID)
{
	PLDR_DATA_TABLE_ENTRY Verifier;
	PRTL_VERIFIER_PROVIDER_DESCRIPTOR Descriptor;
	PRTL_VERIFIER_DLL_DESCRIPTOR ProviderDlls;
	PRTL_VERIFIER_DLL_DESCRIPTOR Dll;
	PLIST_ENTRY Head;
	PLIST_ENTRY Entry;
	ULONG Restored;
	ULONG Disabled;

	Verifier = KexFindLoadedModule(L"verifier.dll");

	if (Verifier == NULL) {
		// No standard verifier provider in this process: nothing to do.
		return STATUS_SUCCESS;
	}

	Descriptor = KexpFindVerifierProviderDescriptor(Verifier->DllBase, Verifier->SizeOfImage);

	if (Descriptor == NULL) {
		return STATUS_NOT_FOUND;
	}

	//
	// 1. Make the DLL descriptors match nothing from now on.
	//

	ProviderDlls = Descriptor->ProviderDlls;
	Disabled = 0;

	for (Dll = ProviderDlls;
		 KexpIsInRange(Dll, sizeof(*Dll), Verifier->DllBase, Verifier->SizeOfImage) &&
		 Dll->DllName != NULL;
		 ++Dll) {

		Dll->DllName = NoDllName;
		++Disabled;
	}

	//
	// 2. Undo the redirection in modules which are already loaded.
	//

	Restored = 0;
	Head = &NtCurrentPeb()->Ldr->InLoadOrderModuleList;

	for (Entry = Head->Flink; Entry != Head; Entry = Entry->Flink) {
		PLDR_DATA_TABLE_ENTRY Module;

		Module = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);

		if (Module == Verifier) {
			continue;
		}

		Restored += KexpRestoreModuleImports(
			Module,
			Verifier->DllBase,
			Verifier->SizeOfImage,
			ProviderDlls);
	}

	KexLogVerbose("Application Verifier interception disabled "
				  "(%lu DLL thunk tables, %lu imports restored)\n",
				  Disabled, Restored);

#ifndef _M_X64
	//
	// In a WOW64 process, the 64-bit half (wow64.dll, wow64cpu.dll, ...) has
	// its own, 64-bit verifier.dll. Every system call of the program goes
	// through those modules.
	//

	{
		NTSTATUS Status;

		Status = KexDisableVerifierInterception64();

		if (!NT_SUCCESS(Status)) {
			KexLog("Could not disable the Application Verifier interception "
				   "in the 64-bit half of the process (0x%08lx)\n", Status);
		}
	}
#endif

	return STATUS_SUCCESS;
}
