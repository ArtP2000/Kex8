///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     util.c
//
// Abstract:
//
//     Small helper routines shared by the KxDll modules.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

//
// Case-insensitive (ASCII letters only) comparison of two null-terminated
// wide strings. Used for DLL names.
//
BOOLEAN KexEqualNoCaseW(
	IN	PCWSTR	String1,
	IN	PCWSTR	String2)
{
	while (TRUE) {
		WCHAR Character1;
		WCHAR Character2;

		Character1 = *String1++;
		Character2 = *String2++;

		if (Character1 >= 'A' && Character1 <= 'Z') Character1 += 'a' - 'A';
		if (Character2 >= 'A' && Character2 <= 'Z') Character2 += 'a' - 'A';

		if (Character1 != Character2) {
			return FALSE;
		}

		if (Character1 == '\0') {
			return TRUE;
		}
	}
}

//
// Case-sensitive / case-insensitive (ASCII) comparison of null-terminated
// ANSI strings. Used for import and export names.
//
BOOLEAN KexEqualA(
	IN	PCSTR	String1,
	IN	PCSTR	String2)
{
	while (*String1 == *String2) {
		if (*String1 == '\0') {
			return TRUE;
		}

		++String1;
		++String2;
	}

	return FALSE;
}

BOOLEAN KexEqualNoCaseA(
	IN	PCSTR	String1,
	IN	PCSTR	String2)
{
	while (TRUE) {
		CHAR Character1;
		CHAR Character2;

		Character1 = *String1++;
		Character2 = *String2++;

		if (Character1 >= 'A' && Character1 <= 'Z') Character1 += 'a' - 'A';
		if (Character2 >= 'A' && Character2 <= 'Z') Character2 += 'a' - 'A';

		if (Character1 != Character2) {
			return FALSE;
		}

		if (Character1 == '\0') {
			return TRUE;
		}
	}
}

BOOLEAN KexEqualNoCaseA_N(
	IN	PCSTR	String1,
	IN	PCSTR	String2,
	IN	ULONG	Length)
{
	ULONG Index;

	for (Index = 0; Index < Length; ++Index) {
		CHAR Character1 = String1[Index];
		CHAR Character2 = String2[Index];

		if (Character1 >= 'A' && Character1 <= 'Z') Character1 += 'a' - 'A';
		if (Character2 >= 'A' && Character2 <= 'Z') Character2 += 'a' - 'A';

		if (Character1 != Character2) {
			return FALSE;
		}
	}

	return TRUE;
}

ULONG KexStringLengthA(
	IN	PCSTR	String)
{
	ULONG Length = 0;

	while (String[Length] != '\0') {
		++Length;
	}

	return Length;
}

NTSTATUS KexProtectMemory(
	IN	PVOID	Address,
	IN	SIZE_T	Size,
	IN	ULONG	NewProtect,
	OUT	PULONG	OldProtect)
{
	PVOID BaseAddress = Address;
	SIZE_T RegionSize = Size;

	return NtProtectVirtualMemory(NtCurrentProcess(), &BaseAddress, &RegionSize, NewProtect, OldProtect);
}

//
// Write over code of this process, e.g. the start of a function.
//
NTSTATUS KexWriteCode(
	IN	PVOID		Address,
	IN	CONST VOID	*Code,
	IN	SIZE_T		Length)
{
	NTSTATUS Status;
	ULONG OldProtect;

	//
	// PAGE_EXECUTE_READWRITE (rather than PAGE_READWRITE) keeps the page
	// executable at all times, because other code on the same page - such as
	// the stub of NtProtectVirtualMemory itself - may be executing.
	//

	Status = KexProtectMemory(Address, Length, PAGE_EXECUTE_READWRITE, &OldProtect);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	memcpy(Address, Code, Length);

	KexProtectMemory(Address, Length, OldProtect, &OldProtect);
	NtFlushInstructionCache(NtCurrentProcess(), Address, Length);
	return STATUS_SUCCESS;
}

//
// Returns TRUE if [Address, Address + Size) lies entirely inside
// [Base, Base + RangeSize). Overflow-safe.
//
BOOLEAN KexIsInRange(
	IN	ULONG_PTR	Address,
	IN	SIZE_T		Size,
	IN	ULONG_PTR	Base,
	IN	SIZE_T		RangeSize)
{
	return (Address >= Base &&
			Size <= RangeSize &&
			Address - Base <= RangeSize - Size);
}

//
// Find a loaded module (of the current bitness) by its base name.
// Must be called with the loader lock held, or during process initialization.
//
PLDR_DATA_TABLE_ENTRY KexFindLoadedModule(
	IN	PCWSTR	BaseName)
{
	PLIST_ENTRY Head;
	PLIST_ENTRY Entry;

	Head = &NtCurrentPeb()->Ldr->InLoadOrderModuleList;

	for (Entry = Head->Flink; Entry != Head; Entry = Entry->Flink) {
		PLDR_DATA_TABLE_ENTRY Module;
		WCHAR Name[64];
		ULONG Cch;

		Module = CONTAINING_RECORD(Entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
		Cch = Module->BaseDllName.Length / sizeof(WCHAR);

		if (Cch == 0 || Cch >= ARRAYSIZE(Name)) {
			continue;
		}

		memcpy(Name, Module->BaseDllName.Buffer, Cch * sizeof(WCHAR));
		Name[Cch] = '\0';

		if (KexEqualNoCaseW(Name, BaseName)) {
			return Module;
		}
	}

	return NULL;
}

//
// What of a mapped image may be read (see rewrite.c, KEX_IMAGE_VIEW in kxdllp.h).
//
VOID KexInitializeImageView(
	OUT	KEX_IMAGE_VIEW		*View,
	IN	PVOID				ImageBase,
	IN	PIMAGE_NT_HEADERS	NtHeaders)
{
	View->Base = (PBYTE) ImageBase;
	View->SizeOfImage = NtHeaders->OptionalHeader.SizeOfImage;
	View->NumberOfSections = NtHeaders->FileHeader.NumberOfSections;
	View->Sections = IMAGE_FIRST_SECTION(NtHeaders);
	View->AllReadable = (NtHeaders->OptionalHeader.SectionAlignment < 0x1000);
}

//
// How many bytes can be read from Rva on, to the end of the headers or of the
// section it lies in. 0 if none: an RVA of 0, one outside the image, or one in
// a section mapped PAGE_NOACCESS.
//
ULONG KexImageReadableBytes(
	IN	CONST KEX_IMAGE_VIEW	*View,
	IN	ULONG					Rva)
{
	ULONG End = View->SizeOfImage;
	ULONG Index;

	if (Rva == 0 || Rva >= View->SizeOfImage) {
		return 0;
	}

	if (View->AllReadable) {
		return View->SizeOfImage - Rva;
	}

	for (Index = View->NumberOfSections; Index > 0; --Index) {
		CONST IMAGE_SECTION_HEADER *Section = &View->Sections[Index - 1];

		if (Rva >= Section->VirtualAddress) {
			if ((Section->Characteristics & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) == 0 ||
				End <= Rva) {

				return 0;
			}

			return End - Rva;
		}

		End = Section->VirtualAddress;
	}

	// The headers, up to the first section.
	return (End > Rva) ? End - Rva : 0;
}
