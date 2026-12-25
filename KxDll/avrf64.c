///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     avrf64.c
//
// Abstract:
//
//     Removal of the Application Verifier interception in the 64-bit half of
//     a WOW64 process (32-bit KxDll only).
//
//     A 32-bit process on 64-bit Windows also contains 64-bit modules: the
//     64-bit ntdll and the WOW64 layer (wow64.dll, wow64win.dll and
//     wow64cpu.dll), through which every system call of the program goes.
//     The IFEO key is shared between the 32-bit and 64-bit registry views, so
//     the 64-bit ntdll also sees GlobalFlag = FLG_APPLICATION_VERIFIER and
//     loads the 64-bit verifier.dll, which redirects about 100 imports of the
//     WOW64 modules (measured on Windows 8.1 x64: wow64.dll 92, wow64cpu.dll
//     5, wow64win.dll 4). The 64-bit KxDll is not loaded there.
//
//     On Windows 8.1 the 64-bit verifier.dll and the WOW64 modules are mapped
//     below 4 GB in a WOW64 process (only the 64-bit ntdll is above), so the
//     32-bit KxDll can do the same as avrf.c does for its own half:
//
//       - find the 64-bit modules through the 64-bit PEB, using
//         NtWow64QueryInformationProcess64 / NtWow64ReadVirtualMemory64;
//       - empty the DLL names in the 64-bit verifier.dll's provider descriptor
//         (64-bit structure layout);
//       - restore the original addresses in the import tables of the 64-bit
//         modules which lie below 4 GB.
//
//     If any of the 64-bit modules involved is above 4 GB (not the case on
//     Windows 8.1), nothing is changed.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#ifndef _M_X64

typedef NTSTATUS (NTAPI *PNT_WOW64_QUERY_INFORMATION_PROCESS64) (
	IN	HANDLE	ProcessHandle,
	IN	ULONG	ProcessInformationClass,
	OUT	PVOID	ProcessInformation,
	IN	ULONG	ProcessInformationLength,
	OUT	PULONG	ReturnLength OPTIONAL);

typedef NTSTATUS (NTAPI *PNT_WOW64_READ_VIRTUAL_MEMORY64) (
	IN	HANDLE		ProcessHandle,
	IN	ULONGLONG	BaseAddress,
	OUT	PVOID		Buffer,
	IN	ULONGLONG	BufferSize,
	OUT	PULONGLONG	NumberOfBytesRead OPTIONAL);

#define FOUR_GB				0x100000000ULL
#define MAX_MODULES64		64

typedef struct _KEX_MODULE64 {
	ULONGLONG	Base;
	ULONG		Size;
	BOOLEAN		IsVerifier;
} KEX_MODULE64;

//
// Empty DLL name for the 64-bit verifier.dll DLL descriptors. It is read by
// 64-bit code, which is fine since KxDll is mapped below 4 GB.
//

STATIC WCHAR NoDllName64[] = L"";

STATIC PNT_WOW64_READ_VIRTUAL_MEMORY64 pNtWow64ReadVirtualMemory64 = NULL;

STATIC NTSTATUS KexpRead64(
	IN	ULONGLONG	Address,
	OUT	PVOID		Buffer,
	IN	ULONG		Size)
{
	NTSTATUS Status;
	ULONGLONG BytesRead;

	Status = pNtWow64ReadVirtualMemory64(NtCurrentProcess(), Address, Buffer, Size, &BytesRead);

	if (NT_SUCCESS(Status) && BytesRead != Size) {
		Status = STATUS_PARTIAL_COPY;
	}

	return Status;
}

STATIC BOOLEAN KexpIsBelow4GB(
	IN	ULONGLONG	Base,
	IN	ULONGLONG	Size)
{
	return (Base != 0 && Base + Size > Base && Base + Size <= FOUR_GB);
}

#define InRange64(Address, Size, Base, RangeSize) \
	KexIsInRange((ULONG_PTR) (Address), (Size), (ULONG_PTR) (Base), (RangeSize))

STATIC PIMAGE_NT_HEADERS64 KexpImageNtHeader64(
	IN	PBYTE	Base,
	IN	ULONG	Size)
{
	PIMAGE_DOS_HEADER DosHeader;
	PIMAGE_NT_HEADERS64 NtHeaders;

	DosHeader = (PIMAGE_DOS_HEADER) Base;

	if (Size < sizeof(IMAGE_DOS_HEADER) || DosHeader->e_magic != IMAGE_DOS_SIGNATURE) {
		return NULL;
	}

	NtHeaders = (PIMAGE_NT_HEADERS64) (Base + DosHeader->e_lfanew);

	if (!InRange64(NtHeaders, sizeof(IMAGE_NT_HEADERS64), Base, Size) ||
		NtHeaders->Signature != IMAGE_NT_SIGNATURE ||
		NtHeaders->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {

		return NULL;
	}

	return NtHeaders;
}

//
// Enumerate the 64-bit modules of the current (WOW64) process.
//
STATIC NTSTATUS KexpEnumerateModules64(
	OUT	KEX_MODULE64	*Modules,
	OUT	PULONG			Count)
{
	NTSTATUS Status;
	PNT_WOW64_QUERY_INFORMATION_PROCESS64 pNtWow64QueryInformationProcess64;
	PROCESS_BASIC_INFORMATION64 BasicInformation;
	ANSI_STRING QueryName = RTL_CONSTANT_STRING("NtWow64QueryInformationProcess64");
	ANSI_STRING ReadName = RTL_CONSTANT_STRING("NtWow64ReadVirtualMemory64");
	PLDR_DATA_TABLE_ENTRY Ntdll;
	ULONGLONG Ldr;
	ULONGLONG Head;
	ULONGLONG Link;

	*Count = 0;

	Ntdll = KexFindLoadedModule(L"ntdll.dll");

	if (!Ntdll) {
		return STATUS_DLL_NOT_FOUND;
	}

	Status = LdrGetProcedureAddress(Ntdll->DllBase, &QueryName, 0, (PVOID *) &pNtWow64QueryInformationProcess64);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = LdrGetProcedureAddress(Ntdll->DllBase, &ReadName, 0, (PVOID *) &pNtWow64ReadVirtualMemory64);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = pNtWow64QueryInformationProcess64(
		NtCurrentProcess(),
		ProcessBasicInformation,
		&BasicInformation,
		sizeof(BasicInformation),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = KexpRead64(BasicInformation.PebBaseAddress + PEB64_LDR_OFFSET, &Ldr, sizeof(Ldr));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Head = Ldr + PEB_LDR_DATA64_INLOADORDER_OFFSET;
	Status = KexpRead64(Head, &Link, sizeof(Link));

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	while (Link != Head && *Count < MAX_MODULES64) {
		LDR_DATA_TABLE_ENTRY64 Entry;
		WCHAR Name[64];
		ULONG Cch;

		Status = KexpRead64(Link, &Entry, sizeof(Entry));

		if (!NT_SUCCESS(Status)) {
			return Status;
		}

		Cch = Entry.BaseDllName.Length / sizeof(WCHAR);
		Name[0] = '\0';

		if (Cch > 0 && Cch < ARRAYSIZE(Name) &&
			NT_SUCCESS(KexpRead64(Entry.BaseDllName.Buffer, Name, Cch * sizeof(WCHAR)))) {

			Name[Cch] = '\0';
		}

		Modules[*Count].Base = Entry.DllBase;
		Modules[*Count].Size = Entry.SizeOfImage;
		Modules[*Count].IsVerifier = KexEqualNoCaseW(Name, L"verifier.dll");
		++*Count;

		Link = Entry.InLoadOrderLinks.Flink;
	}

	return STATUS_SUCCESS;
}

//
// Find the 64-bit RTL_VERIFIER_PROVIDER_DESCRIPTOR of the 64-bit verifier.dll
// (see KexpFindVerifierProviderDescriptor in avrf.c).
//
STATIC PRTL_VERIFIER_PROVIDER_DESCRIPTOR64 KexpFindVerifierProviderDescriptor64(
	IN	PBYTE	VerifierBase,
	IN	ULONG	VerifierSize)
{
	PIMAGE_NT_HEADERS64 NtHeaders;
	PIMAGE_SECTION_HEADER Section;
	ULONG Index;

	NtHeaders = KexpImageNtHeader64(VerifierBase, VerifierSize);

	if (!NtHeaders) {
		return NULL;
	}

	Section = IMAGE_FIRST_SECTION(NtHeaders);

	for (Index = 0; Index < NtHeaders->FileHeader.NumberOfSections; ++Index, ++Section) {
		PBYTE Start;
		PBYTE End;
		PBYTE Pointer;

		if (!(Section->Characteristics & IMAGE_SCN_MEM_WRITE) ||
			!InRange64(VerifierBase + Section->VirtualAddress, Section->Misc.VirtualSize,
					   VerifierBase, VerifierSize)) {

			continue;
		}

		Start = VerifierBase + Section->VirtualAddress;
		End = Start + Section->Misc.VirtualSize;

		for (Pointer = Start;
			 Pointer + sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR64) <= End;
			 Pointer += sizeof(ULONGLONG)) {

			PRTL_VERIFIER_PROVIDER_DESCRIPTOR64 Descriptor;
			PRTL_VERIFIER_DLL_DESCRIPTOR64 FirstDll;

			Descriptor = (PRTL_VERIFIER_PROVIDER_DESCRIPTOR64) Pointer;

			if (Descriptor->Length != sizeof(RTL_VERIFIER_PROVIDER_DESCRIPTOR64) ||
				!InRange64(Descriptor->ProviderDlls, sizeof(*FirstDll), VerifierBase, VerifierSize)) {

				continue;
			}

			FirstDll = (PRTL_VERIFIER_DLL_DESCRIPTOR64) (ULONG_PTR) Descriptor->ProviderDlls;

			if (InRange64(FirstDll->DllName, sizeof(L"ntdll.dll"), VerifierBase, VerifierSize) &&
				KexEqualNoCaseW((PCWSTR) (ULONG_PTR) FirstDll->DllName, L"ntdll.dll")) {

				return Descriptor;
			}
		}
	}

	return NULL;
}

STATIC ULONGLONG KexpFindOriginalForThunk64(
	IN	PRTL_VERIFIER_DLL_DESCRIPTOR64	ProviderDlls,
	IN	PBYTE							VerifierBase,
	IN	ULONG							VerifierSize,
	IN	ULONGLONG						ThunkAddress)
{
	PRTL_VERIFIER_DLL_DESCRIPTOR64 Dll;

	for (Dll = ProviderDlls;
		 InRange64(Dll, sizeof(*Dll), VerifierBase, VerifierSize) && Dll->DllName != 0;
		 ++Dll) {

		PRTL_VERIFIER_THUNK_DESCRIPTOR64 Thunk;

		if (!InRange64(Dll->DllThunks, sizeof(*Thunk), VerifierBase, VerifierSize)) {
			continue;
		}

		for (Thunk = (PRTL_VERIFIER_THUNK_DESCRIPTOR64) (ULONG_PTR) Dll->DllThunks;
			 InRange64(Thunk, sizeof(*Thunk), VerifierBase, VerifierSize) && Thunk->ThunkName != 0;
			 ++Thunk) {

			if (Thunk->ThunkNewAddress == ThunkAddress) {
				return Thunk->ThunkOldAddress;
			}
		}
	}

	return 0;
}

STATIC ULONG KexpRestoreModuleImports64(
	IN	PBYTE							Base,
	IN	ULONG							Size,
	IN	PBYTE							VerifierBase,
	IN	ULONG							VerifierSize,
	IN	PRTL_VERIFIER_DLL_DESCRIPTOR64	ProviderDlls)
{
	PIMAGE_NT_HEADERS64 NtHeaders;
	ULONG ImportRva;
	ULONG Restored;

	Restored = 0;
	NtHeaders = KexpImageNtHeader64(Base, Size);

	if (!NtHeaders ||
		NtHeaders->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_IMPORT) {

		return 0;
	}

	ImportRva = NtHeaders->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

	while (ImportRva != 0 && InRange64(Base + ImportRva, sizeof(IMAGE_IMPORT_DESCRIPTOR), Base, Size)) {
		PIMAGE_IMPORT_DESCRIPTOR Descriptor;
		PULONGLONG Entry;

		Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (Base + ImportRva);

		if (Descriptor->Name == 0) {
			break;
		}

		for (Entry = (PULONGLONG) (Base + Descriptor->FirstThunk);
			 Descriptor->FirstThunk != 0 && InRange64(Entry, sizeof(*Entry), Base, Size) && *Entry != 0;
			 ++Entry) {

			ULONGLONG Original;
			PVOID BaseAddress;
			SIZE_T RegionSize;
			ULONG OldProtect;

			if (*Entry < (ULONG_PTR) VerifierBase || *Entry - (ULONG_PTR) VerifierBase >= VerifierSize) {
				continue;
			}

			Original = KexpFindOriginalForThunk64(ProviderDlls, VerifierBase, VerifierSize, *Entry);

			if (Original == 0) {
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

				// A 64-bit store from 32-bit code must be atomic.
				InterlockedExchange64((volatile LONGLONG *) Entry, (LONGLONG) Original);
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

NTSTATUS KexDisableVerifierInterception64(
	VOID)
{
	NTSTATUS Status;
	ULONG_PTR Peb32;
	KEX_MODULE64 Modules[MAX_MODULES64];
	ULONG ModuleCount;
	ULONG Index;
	KEX_MODULE64 *Verifier;
	PBYTE VerifierBase;
	PRTL_VERIFIER_PROVIDER_DESCRIPTOR64 Descriptor;
	PRTL_VERIFIER_DLL_DESCRIPTOR64 ProviderDlls;
	PRTL_VERIFIER_DLL_DESCRIPTOR64 Dll;
	ULONG Disabled;
	ULONG Restored;

	//
	// Nothing to do in a native 32-bit process.
	//

	Peb32 = 0;
	Status = NtQueryInformationProcess(NtCurrentProcess(), ProcessWow64Information, &Peb32, sizeof(Peb32), NULL);

	if (!NT_SUCCESS(Status) || Peb32 == 0) {
		return STATUS_SUCCESS;
	}

	Status = KexpEnumerateModules64(Modules, &ModuleCount);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Verifier = NULL;

	for (Index = 0; Index < ModuleCount; ++Index) {
		if (Modules[Index].IsVerifier) {
			Verifier = &Modules[Index];
			break;
		}
	}

	if (Verifier == NULL) {
		// No 64-bit verifier.dll: nothing to do.
		return STATUS_SUCCESS;
	}

	if (!KexpIsBelow4GB(Verifier->Base, Verifier->Size)) {
		return STATUS_NOT_SUPPORTED;
	}

	VerifierBase = (PBYTE) (ULONG_PTR) Verifier->Base;
	Descriptor = KexpFindVerifierProviderDescriptor64(VerifierBase, Verifier->Size);

	if (Descriptor == NULL) {
		return STATUS_NOT_FOUND;
	}

	//
	// 1. Make the DLL descriptors match nothing from now on.
	//

	ProviderDlls = (PRTL_VERIFIER_DLL_DESCRIPTOR64) (ULONG_PTR) Descriptor->ProviderDlls;
	Disabled = 0;

	for (Dll = ProviderDlls;
		 InRange64(Dll, sizeof(*Dll), VerifierBase, Verifier->Size) && Dll->DllName != 0;
		 ++Dll) {

		InterlockedExchange64((volatile LONGLONG *) &Dll->DllName, (LONGLONG) (ULONG_PTR) NoDllName64);
		++Disabled;
	}

	//
	// 2. Undo the redirection in the 64-bit modules below 4 GB.
	//

	Restored = 0;

	for (Index = 0; Index < ModuleCount; ++Index) {
		if (Modules[Index].IsVerifier || !KexpIsBelow4GB(Modules[Index].Base, Modules[Index].Size)) {
			continue;
		}

		Restored += KexpRestoreModuleImports64(
			(PBYTE) (ULONG_PTR) Modules[Index].Base,
			Modules[Index].Size,
			VerifierBase,
			Verifier->Size,
			ProviderDlls);
	}

	KexLogVerbose("Application Verifier interception disabled in the 64-bit half "
				  "(%lu DLL thunk tables, %lu imports restored)\n",
				  Disabled, Restored);

	return STATUS_SUCCESS;
}

#endif // ifndef _M_X64
