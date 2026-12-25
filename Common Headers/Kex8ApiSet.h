///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     Kex8ApiSet.h
//
// Abstract:
//
//     Where Windows 8.1 has the contract of an API set which it does not have.
//
//     Programs for Windows 10 import from API sets of later versions, e.g.
//     api-ms-win-core-com-l1-1-2, which the schema of Windows 8.1 does not
//     list. Its l1-1-1 is there, hosted by combase.dll, and that DLL has most
//     of the functions. So the host of the highest version of the same contract
//     is where such an import is best sent.
//
//     Used by KxDll and by Kex8Cfg, which has to reach the same verdicts. Plain
//     C without the CRT or any library: the schema (PEB->ApiSetMap) is read
//     where it is mapped, version 4 only, every offset checked against its size.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

typedef struct _KEX8_APISET_HEADER {
	unsigned long	Version;
	unsigned long	Size;
	unsigned long	Flags;
	unsigned long	Count;
} KEX8_APISET_HEADER;

typedef struct _KEX8_APISET_ENTRY {
	unsigned long	Flags;
	unsigned long	NameOffset;
	unsigned long	NameLength;
	unsigned long	AliasOffset;
	unsigned long	AliasLength;
	unsigned long	DataOffset;
} KEX8_APISET_ENTRY;

typedef struct _KEX8_APISET_VALUES {
	unsigned long	Flags;
	unsigned long	Count;
} KEX8_APISET_VALUES;

typedef struct _KEX8_APISET_VALUE {
	unsigned long	Flags;
	unsigned long	NameOffset;
	unsigned long	NameLength;
	unsigned long	ValueOffset;
	unsigned long	ValueLength;
} KEX8_APISET_VALUE;

static char Kex8ApiSetLower(char Character)
{
	return (Character >= 'A' && Character <= 'Z') ? (char) (Character - 'A' + 'a') : Character;
}

//
// "ms-win-core-com-l1-1-2" -> the length of "ms-win-core-com-l1-", or 0 if the
// name does not end in two version numbers.
//
static unsigned long Kex8ApiSetStemLength(const char *Name, unsigned long Length)
{
	unsigned long Index = Length;
	unsigned long Dashes = 0;

	while (Index > 0) {
		char Character = Name[Index - 1];

		if (Character == '-') {
			if (++Dashes == 2) {
				return Index;
			}
		} else if (Character < '0' || Character > '9') {
			return 0;
		}

		--Index;
	}

	return 0;
}

//
// Name is the API set (e.g. "api-ms-win-core-com-l1-1-2"), without ".dll".
// Host gets the default host of the highest version of the contract which the
// schema lists, in lower case and without ".dll". Returns 0 if there is none.
//
static int Kex8FindContractHost(
	const void		*Schema,
	const char		*Name,
	unsigned long	Length,
	char			*Host,
	unsigned long	HostCch)
{
	const unsigned char *Base = (const unsigned char *) Schema;
	const KEX8_APISET_HEADER *Header = (const KEX8_APISET_HEADER *) Schema;
	const KEX8_APISET_ENTRY *Entries;
	const KEX8_APISET_ENTRY *Best = 0;
	unsigned long BestMajor = 0;
	unsigned long BestMinor = 0;
	unsigned long Stem;
	unsigned long Index;

	if (Base == 0 || Length <= 4 || HostCch < 2) {
		return 0;
	}

	if ((Kex8ApiSetLower(Name[0]) != 'a' || Kex8ApiSetLower(Name[1]) != 'p' || Kex8ApiSetLower(Name[2]) != 'i') &&
		(Kex8ApiSetLower(Name[0]) != 'e' || Kex8ApiSetLower(Name[1]) != 'x' || Kex8ApiSetLower(Name[2]) != 't')) {

		return 0;
	}

	if (Name[3] != '-') {
		return 0;
	}

	// The schema of Windows 8.1 has the names without "api-" or "ext-".
	Name += 4;
	Length -= 4;
	Stem = Kex8ApiSetStemLength(Name, Length);

	if (Stem == 0 || Header->Version != 4 || Header->Size < sizeof(KEX8_APISET_HEADER) ||
		Header->Count > (Header->Size - sizeof(KEX8_APISET_HEADER)) / sizeof(KEX8_APISET_ENTRY)) {

		return 0;
	}

	Entries = (const KEX8_APISET_ENTRY *) (Base + sizeof(KEX8_APISET_HEADER));

	for (Index = 0; Index < Header->Count; ++Index) {
		const KEX8_APISET_ENTRY *Entry = &Entries[Index];
		const unsigned short *EntryName;
		unsigned long EntryLength;
		unsigned long Position;
		unsigned long Major = 0;
		unsigned long Minor = 0;
		int Dashes = 0;
		int Matches = 1;

		if (Entry->NameOffset >= Header->Size || Entry->NameLength > Header->Size - Entry->NameOffset) {
			continue;
		}

		EntryName = (const unsigned short *) (Base + Entry->NameOffset);
		EntryLength = Entry->NameLength / 2;

		if (EntryLength <= Stem) {
			continue;
		}

		for (Position = 0; Position < Stem && Matches; ++Position) {
			Matches = (EntryName[Position] < 0x80 &&
					   Kex8ApiSetLower((char) EntryName[Position]) == Kex8ApiSetLower(Name[Position]));
		}

		// What follows the stem has to be "<major>-<minor>" and nothing else.
		for (Position = Stem; Position < EntryLength && Matches; ++Position) {
			unsigned short Character = EntryName[Position];

			if (Character == '-') {
				Matches = (++Dashes == 1 && Position != Stem);
			} else if (Character >= '0' && Character <= '9') {
				if (Dashes == 0) {
					Major = Major * 10 + (Character - '0');
				} else {
					Minor = Minor * 10 + (Character - '0');
				}
			} else {
				Matches = 0;
			}
		}

		if (!Matches || Dashes != 1 || EntryName[EntryLength - 1] == '-') {
			continue;
		}

		if (Best == 0 || Major > BestMajor || (Major == BestMajor && Minor > BestMinor)) {
			Best = Entry;
			BestMajor = Major;
			BestMinor = Minor;
		}
	}

	if (Best == 0 || Best->DataOffset >= Header->Size ||
		sizeof(KEX8_APISET_VALUES) > Header->Size - Best->DataOffset) {

		return 0;
	}

	{
		const KEX8_APISET_VALUES *Values = (const KEX8_APISET_VALUES *) (Base + Best->DataOffset);
		const KEX8_APISET_VALUE *Value = (const KEX8_APISET_VALUE *) (Values + 1);
		const KEX8_APISET_VALUE *Default = 0;
		const unsigned short *HostName;
		unsigned long HostLength;

		if (Values->Count == 0 ||
			Values->Count > (Header->Size - Best->DataOffset - sizeof(KEX8_APISET_VALUES)) / sizeof(KEX8_APISET_VALUE)) {

			return 0;
		}

		// The value for all importers has no name; the others are exceptions.
		for (Index = 0; Index < Values->Count && Default == 0; ++Index) {
			if (Value[Index].NameLength == 0) {
				Default = &Value[Index];
			}
		}

		if (Default == 0) {
			Default = &Value[0];
		}

		if (Default->ValueLength == 0 || Default->ValueOffset >= Header->Size ||
			Default->ValueLength > Header->Size - Default->ValueOffset) {

			return 0;
		}

		HostName = (const unsigned short *) (Base + Default->ValueOffset);
		HostLength = Default->ValueLength / 2;

		if (HostLength > 4 && HostName[HostLength - 4] == '.' &&
			Kex8ApiSetLower((char) HostName[HostLength - 3]) == 'd' &&
			Kex8ApiSetLower((char) HostName[HostLength - 2]) == 'l' &&
			Kex8ApiSetLower((char) HostName[HostLength - 1]) == 'l') {

			HostLength -= 4;
		}

		if (HostLength == 0 || HostLength >= HostCch) {
			return 0;
		}

		for (Index = 0; Index < HostLength; ++Index) {
			if (HostName[Index] >= 0x80) {
				return 0;
			}

			Host[Index] = Kex8ApiSetLower((char) HostName[Index]);
		}

		Host[HostLength] = '\0';
		return 1;
	}
}

//
// API sets which Windows 8.1 has in no version at all, and the DLL of Windows 8.1
// which has their functions. Only imports by name are sent there: the ordinals of
// a DLL of Windows 10 mean nothing in another DLL.
//
static const struct {
	const char	*Prefix;
	const char	*Host;
} Kex8ApiSetsWithoutContract[] = {
	{ "api-ms-win-shell-namespace-",	"shell32" },	// on Windows 10 windows.storage.dll
};

static int Kex8FindHostWithoutContract(
	const char		*Name,
	unsigned long	Length,
	char			*Host,
	unsigned long	HostCch)
{
	unsigned long Index;

	for (Index = 0; Index < sizeof(Kex8ApiSetsWithoutContract) / sizeof(Kex8ApiSetsWithoutContract[0]); ++Index) {
		const char *Prefix = Kex8ApiSetsWithoutContract[Index].Prefix;
		const char *Source = Kex8ApiSetsWithoutContract[Index].Host;
		unsigned long Position;

		for (Position = 0; Prefix[Position] != '\0' && Position < Length; ++Position) {
			if (Kex8ApiSetLower(Name[Position]) != Prefix[Position]) {
				break;
			}
		}

		if (Prefix[Position] != '\0') {
			continue;
		}

		for (Position = 0; Source[Position] != '\0'; ++Position) {
			if (Position + 1 >= HostCch) {
				return 0;
			}

			Host[Position] = Source[Position];
		}

		Host[Position] = '\0';
		return 1;
	}

	return 0;
}
