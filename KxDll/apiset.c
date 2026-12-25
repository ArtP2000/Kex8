///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     apiset.c
//
// Abstract:
//
//     Check whether a given API set name exists in the Windows 8.1 API set
//     schema (PEB->ApiSetMap).
//
//     This is used by the static import rewriter: when a program imports from
//     e.g. "api-ms-win-core-synch-l1-2-1" (which only exists on Windows 10),
//     the loader fails because the name is not in 8.1's schema. The rewriter
//     then replaces the import with "kxbase.dll" so the extended DLL serves
//     the imports.
//
//     The schema is read-only and lives in a mapped page: we never modify it.
//
//     Schema layout: see API_SET_NAMESPACE_HEADER_V4 etc. in Kex8Nt.h. The
//     comparison is case-insensitive ASCII over the FULL name including the
//     "-l1-x-y" version suffix. This is deliberate: the rewriter must treat
//     e.g. "...-l1-2-1" (Windows 10) as absent on 8.1 even though 8.1 has
//     "...-l1-2-0", so that it gets redirected to kxbase. (A prefix match
//     that ignored the suffix would wrongly report it present.)
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define API_PREFIX_LEN			4		// "api-" or "ext-"

//
// Compare a full API set name (minus the "api-" or "ext-" prefix) against a
// v4 schema entry. Entry names are stored as e.g. "ms-win-core-synch-l1-1-0"
// in UTF-16LE (ASCII subset) without null terminator.
//
STATIC BOOLEAN KexpEntryMatches(
	IN	const BYTE *						Base,
	IN	const API_SET_NAMESPACE_ENTRY_V4 *	Entry,
	IN	PCSTR								Name,
	IN	ULONG								NameLength)
{
	PCWSTR EntryName;
	ULONG Index;

	if (Entry->NameLength != NameLength * sizeof(WCHAR)) {
		return FALSE;
	}

	EntryName = (PCWSTR) (Base + Entry->NameOffset);

	for (Index = 0; Index < NameLength; ++Index) {
		WCHAR EntryChar = EntryName[Index];
		CHAR NameChar = Name[Index];

		if (EntryChar >= 'A' && EntryChar <= 'Z') EntryChar += 'a' - 'A';
		if (NameChar >= 'A' && NameChar <= 'Z') NameChar += 'a' - 'A';

		if ((WCHAR) NameChar != EntryChar) {
			return FALSE;
		}
	}

	return TRUE;
}

//
// Returns TRUE if the full API set name (e.g. "api-ms-win-core-synch-l1-2-1")
// is in the running system's API set schema. Compares the full name including
// the "-l1-x-y" suffix: entries for l1-2-1 and l1-2-0 are treated as
// different, matching what the loader does on Windows 8.1.
//
BOOLEAN KexApiSetExists(
	IN	PCSTR	Name,
	IN	ULONG	NameLength)
{
	const BYTE *Base;
	const API_SET_NAMESPACE_HEADER_V4 *Header;
	const API_SET_NAMESPACE_ENTRY_V4 *Entries;
	ULONG Index;

	//
	// Must start with "api-" or "ext-" and be at least "api-x-l1-0-0" long.
	//

	if (NameLength <= API_PREFIX_LEN + 7) {
		return FALSE;
	}

	if (!KexEqualNoCaseA_N(Name, "api-", API_PREFIX_LEN) &&
		!KexEqualNoCaseA_N(Name, "ext-", API_PREFIX_LEN)) {

		return FALSE;
	}

	Base = (const BYTE *) NtCurrentPeb()->ApiSetMap;

	if (!Base) {
		return FALSE;
	}

	Header = (const API_SET_NAMESPACE_HEADER_V4 *) Base;

	if (Header->Version != 4 || Header->Count == 0 || Header->Count > 0x10000) {
		return FALSE;
	}

	Entries = (const API_SET_NAMESPACE_ENTRY_V4 *) (Base + sizeof(API_SET_NAMESPACE_HEADER_V4));

	//
	// Header->Size is the size of the whole mapped schema. Bound every read by
	// it so that a malformed map cannot cause out-of-bounds accesses.
	//

	if (Header->Size < sizeof(API_SET_NAMESPACE_HEADER_V4) ||
		Header->Count > (Header->Size - sizeof(API_SET_NAMESPACE_HEADER_V4)) / sizeof(API_SET_NAMESPACE_ENTRY_V4)) {

		return FALSE;
	}

	for (Index = 0; Index < Header->Count; ++Index) {
		const API_SET_NAMESPACE_ENTRY_V4 *Entry = &Entries[Index];

		if (Entry->NameOffset >= Header->Size ||
			Entry->NameLength > Header->Size - Entry->NameOffset) {

			continue;
		}

		if (KexpEntryMatches(Base, Entry, Name + API_PREFIX_LEN, NameLength - API_PREFIX_LEN)) {
			return TRUE;
		}
	}

	return FALSE;
}
