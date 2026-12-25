///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     cpiwbypa.c
//
// Abstract:
//
//     CreateProcess refuses a program whose headers ask for a newer subsystem
//     version than Windows has ("is not a valid Win32 application"). Chromium
//     and Firefox are marked as subsystem 10.0, so without this, they cannot
//     start their own child processes.
//
//     CreateProcessInternalW compares those headers with
//     SharedUserData->NtMajorVersion and NtMinorVersion, which it reads through
//     their absolute addresses. In the kernel32 and kernelbase of Windows 8.1,
//     x64 and x86 alike, each of the two addresses occurs exactly once in .text.
//     Replacing them with the address of NumberOfPhysicalPages, which is larger
//     than any version number, makes the check pass. This only affects the
//     current process.
//
//     The idea comes from VxKex NEXT.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define KEX_USER_NT_MAJOR_VERSION		0x7FFE026C
#define KEX_USER_NT_MINOR_VERSION		0x7FFE0270
#define KEX_USER_NUMBER_OF_PAGES		0x7FFE02E8

STATIC VOID KexpPatchSubsystemCheckIn(
	IN	PCWSTR	ModuleName)
{
	PLDR_DATA_TABLE_ENTRY Module;
	PIMAGE_NT_HEADERS NtHeaders;
	PIMAGE_SECTION_HEADER Section;
	USHORT Index;
	ULONG Patched;

	Module = KexFindLoadedModule(ModuleName);

	if (Module == NULL) {
		return;
	}

	NtHeaders = RtlImageNtHeader(Module->DllBase);

	if (NtHeaders == NULL) {
		return;
	}

	Section = IMAGE_FIRST_SECTION(NtHeaders);
	Patched = 0;

	for (Index = 0; Index < NtHeaders->FileHeader.NumberOfSections; ++Index, ++Section) {
		PBYTE Current;
		PBYTE End;

		if (!KexEqualA((PCSTR) Section->Name, ".text")) {
			continue;
		}

		Current = (PBYTE) Module->DllBase + Section->VirtualAddress;
		End = Current + min(Section->Misc.VirtualSize, Section->SizeOfRawData) - sizeof(ULONG);

		for (; Current <= End; ++Current) {
			ULONG Value;

			Value = *(ULONG UNALIGNED *) Current;

			if (Value != KEX_USER_NT_MAJOR_VERSION && Value != KEX_USER_NT_MINOR_VERSION) {
				continue;
			}

			Value = KEX_USER_NUMBER_OF_PAGES;

			if (!NT_SUCCESS(KexWriteCode(Current, &Value, sizeof(Value)))) {
				continue;
			}

			++Patched;
			Current += sizeof(ULONG) - 1;
		}

		break;
	}

	if (Patched != 2) {
		KexLog("Subsystem version check in %ws: %lu locations instead of 2\n", ModuleName, Patched);
	}
}

VOID KexPatchSubsystemVersionCheck(
	VOID)
{
	KexpPatchSubsystemCheckIn(L"kernelbase.dll");
	KexpPatchSubsystemCheckIn(L"kernel32.dll");
}
