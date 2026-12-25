///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     verspoof.c
//
// Abstract:
//
//     The Windows version a program asked to see (IFEO KEX_WinVerSpoof).
//
//     Unlike VxKex NEXT, Kex8 does not change the PEB and does not hook the
//     version functions of ntdll. Only the imports of non-Windows modules are
//     rewritten, so replacing the functions in KxBase and KxNt leaves every
//     Windows DLL with the real version. NEXT has to patch the system and then
//     undo the effect for the Windows DLLs which break with a wrong version.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

typedef struct _KEX8_SPOOFED_VERSION {
	ULONG	Major;
	ULONG	Minor;
	ULONG	Build;
	USHORT	ServicePack;
} KEX8_SPOOFED_VERSION;

//
// Indexed by the value of KEX_WinVerSpoof (KEX8_WINVER_*).
//
STATIC CONST KEX8_SPOOFED_VERSION SpoofedVersions[] = {
	{ 0,	0,	0,		0 },	// none
	{ 6,	1,	7601,	1 },	// Windows 7 SP1
	{ 6,	2,	9200,	0 },	// Windows 8
	{ 6,	3,	9600,	0 },	// Windows 8.1
	{ 10,	0,	19045,	0 },	// Windows 10 22H2
	{ 10,	0,	26200,	0 },	// Windows 11 25H2
};

//
// Returns FALSE, leaving the output parameters alone, if the program sees the
// real version.
//
BOOLEAN KexQueryVersionOf(
	IN	ULONG	WinVer,
	OUT	PULONG	Major OPTIONAL,
	OUT	PULONG	Minor OPTIONAL,
	OUT	PULONG	Build OPTIONAL,
	OUT	PUSHORT	ServicePack OPTIONAL)
{
	CONST KEX8_SPOOFED_VERSION *Version;

	if (WinVer == 0 || WinVer >= ARRAYSIZE(SpoofedVersions)) {
		return FALSE;
	}

	Version = &SpoofedVersions[WinVer];

	if (Major) *Major = Version->Major;
	if (Minor) *Minor = Version->Minor;
	if (Build) *Build = Version->Build;
	if (ServicePack) *ServicePack = Version->ServicePack;

	return TRUE;
}

BOOLEAN NTAPI KexQuerySpoofedVersion(
	OUT	PULONG	Major OPTIONAL,
	OUT	PULONG	Minor OPTIONAL,
	OUT	PULONG	Build OPTIONAL,
	OUT	PUSHORT	ServicePack OPTIONAL)
{
	return KexQueryVersionOf(KexData.WinVerSpoof, Major, Minor, Build, ServicePack);
}

//
// Minor versions are compared as decimal text, so 6.3 is more than 6.10. The
// text is that of a signed number, which only matters for absurd values.
// Returns a negative, zero or positive value.
//
STATIC LONG KexpCompareAsDecimalText(
	IN	ULONG	Actual,
	IN	ULONG	Requested)
{
	CHAR ActualText[12];
	CHAR RequestedText[12];
	ULONG Index;
	ULONG Divisor;
	ULONG Length;

	for (Index = 0; Index < 2; ++Index) {
		PCHAR Text;
		ULONG Value;

		Text = (Index == 0) ? ActualText : RequestedText;
		Value = (Index == 0) ? Actual : Requested;
		Length = 0;

		if ((LONG) Value < 0) {
			Text[Length++] = '-';
			Value = 0 - Value;
		}

		for (Divisor = 1000000000; Divisor != 0; Divisor /= 10) {
			if (Value >= Divisor || Divisor == 1 || (Length != 0 && Text[0] != '-') || Length > 1) {
				Text[Length++] = (CHAR) ('0' + (Value / Divisor) % 10);
			}
		}

		Text[Length] = '\0';
	}

	for (Index = 0; ActualText[Index] == RequestedText[Index]; ++Index) {
		if (ActualText[Index] == '\0') {
			return 0;
		}
	}

	return ((UCHAR) ActualText[Index] < (UCHAR) RequestedText[Index]) ? -1 : 1;
}

STATIC BOOLEAN KexpCompareVersionPart(
	IN	ULONG		Condition,
	IN	ULONG		RequestedValue,
	IN	ULONG		ActualValue,
	OUT	PBOOLEAN	Equal,
	IN	BOOLEAN		AsDecimalText)
{
	LONG Actual;
	LONG Requested;

	if (AsDecimalText) {
		Actual = KexpCompareAsDecimalText(ActualValue, RequestedValue);
		Requested = 0;
	} else {
		Actual = (LONG) ActualValue;
		Requested = (LONG) RequestedValue;
	}

	*Equal = (Actual == Requested);

	switch (Condition) {
	case VER_EQUAL:			return (Actual == Requested);
	case VER_GREATER:		return (Actual > Requested);
	case VER_GREATER_EQUAL:	return (Actual >= Requested);
	case VER_LESS:			return (Actual < Requested);
	case VER_LESS_EQUAL:	return (Actual <= Requested);
	default:				return FALSE;
	}
}

//
// VerSetConditionMask sets the top bit of the mask and stores 3 bits per type,
// ordered by the position of the type's bit. A mask without the top bit is in
// an older format, in which only some of the types have a condition at all.
// (Only the low 32 bits are used: a variable shift of a 64-bit value would need
// a CRT helper on x86.)
//
#define VERSION_MASK_NEW_FORMAT(Mask)	(((ULONG) ((Mask) >> 32) & 0x80000000) != 0)

#define VERSION_CONDITION(Mask, Position, OldFormatValue) \
	(VERSION_MASK_NEW_FORMAT(Mask) ? (((ULONG) (Mask) >> ((Position) * 3)) & 7) : (OldFormatValue))

#define OLD_MAJOR(Mask)		(((ULONG) (Mask) >> 4) & 0xFF)
#define OLD_MINOR(Mask)		(((ULONG) (Mask) >> 2) & 0xFF)
#define OLD_BUILD(Mask)		(((ULONG) (Mask) >> 16) & 0xFF)

//
// The same logic as RtlVerifyVersionInfo of Windows 8.1, but against the spoofed
// version. Major, minor and the two service pack numbers are checked in that
// order under a single condition: the first of theirs which is not VER_EQUAL. A
// part which differs decides the result; a part which is equal moves on to the
// next one, whatever the condition says, except for the service pack minor,
// which is the last one. Build numbers are compared on their own.
//
NTSTATUS NTAPI KexVerifyVersionInfo(
	IN	PRTL_OSVERSIONINFOEXW	Information,
	IN	ULONG					TypeMask,
	IN	ULONGLONG				ConditionMask)
{
	CONST ULONG Numeric = VER_MAJORVERSION | VER_MINORVERSION | VER_BUILDNUMBER |
						  VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR;
	NTSTATUS Status;
	ULONG Major;
	ULONG Minor;
	ULONG Build;
	USHORT ServicePack;
	ULONG Condition;
	BOOLEAN Equal;
	BOOLEAN Satisfied;

	if (!KexQuerySpoofedVersion(&Major, &Minor, &Build, &ServicePack)) {
		return RtlVerifyVersionInfo(Information, TypeMask, ConditionMask);
	}

	if (TypeMask == 0) {
		return STATUS_INVALID_PARAMETER;
	}

	//
	// Suite, product type and platform do not depend on the version.
	//

	if (TypeMask & ~Numeric) {
		Status = RtlVerifyVersionInfo(Information, TypeMask & ~Numeric, ConditionMask);

		if (!NT_SUCCESS(Status)) {
			return Status;
		}
	}

	Condition = VER_EQUAL;
	Equal = TRUE;

	if (TypeMask & VER_MAJORVERSION) {
		Condition = VERSION_CONDITION(ConditionMask, 1, OLD_MAJOR(ConditionMask));
		Satisfied = KexpCompareVersionPart(Condition, Information->dwMajorVersion, Major, &Equal, FALSE);

		if (!Satisfied && !Equal) {
			return STATUS_REVISION_MISMATCH;
		}
	}

	if (Equal && (TypeMask & VER_MINORVERSION)) {
		if (Condition == VER_EQUAL) {
			Condition = VERSION_CONDITION(ConditionMask, 0, OLD_MINOR(ConditionMask));
		}

		Satisfied = KexpCompareVersionPart(Condition, Information->dwMinorVersion, Minor, &Equal, TRUE);

		if (!Satisfied && !Equal) {
			return STATUS_REVISION_MISMATCH;
		}
	}

	if (Equal && (TypeMask & VER_SERVICEPACKMAJOR)) {
		if (Condition == VER_EQUAL) {
			Condition = VERSION_CONDITION(ConditionMask, 5, 0);
		}

		Satisfied = KexpCompareVersionPart(Condition, Information->wServicePackMajor, ServicePack, &Equal, FALSE);

		if (!Satisfied && !Equal) {
			return STATUS_REVISION_MISMATCH;
		}
	}

	if (Equal && (TypeMask & VER_SERVICEPACKMINOR)) {
		if (Condition == VER_EQUAL) {
			Condition = VERSION_CONDITION(ConditionMask, 4, 0);
		}

		if (!KexpCompareVersionPart(Condition, Information->wServicePackMinor, 0, &Equal, TRUE)) {
			return STATUS_REVISION_MISMATCH;
		}
	}

	if (TypeMask & VER_BUILDNUMBER) {
		Condition = VERSION_CONDITION(ConditionMask, 2, OLD_BUILD(ConditionMask));

		if (!KexpCompareVersionPart(Condition, Information->dwBuildNumber, Build, &Equal, FALSE)) {
			return STATUS_REVISION_MISMATCH;
		}
	}

	return STATUS_SUCCESS;
}
