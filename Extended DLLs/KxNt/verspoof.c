///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     verspoof.c
//
// Abstract:
//
//     Windows version spoofing for the ntdll version functions, for programs
//     which go straight to them. When the program has no KEX_WinVerSpoof, these
//     call the real functions and nothing changes. See KxDll\verspoof.c.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxntp.h"

KXNTAPI NTSTATUS NTAPI Ext_RtlGetVersion(
	IN OUT	PRTL_OSVERSIONINFOEXW	Information)
{
	NTSTATUS Status;
	ULONG Major;
	ULONG Minor;
	ULONG Build;
	USHORT ServicePack;

	Status = RtlGetVersion((PRTL_OSVERSIONINFOW) Information);

	if (NT_SUCCESS(Status) && KexQuerySpoofedVersion(&Major, &Minor, &Build, &ServicePack)) {
		STATIC CONST WCHAR ServicePack1[] = L"Service Pack 1";

		Information->dwMajorVersion = Major;
		Information->dwMinorVersion = Minor;
		Information->dwBuildNumber = Build;

		if (ServicePack != 0) {
			memcpy(Information->szCSDVersion, ServicePack1, sizeof(ServicePack1));
		} else {
			Information->szCSDVersion[0] = '\0';
		}

		if (Information->dwOSVersionInfoSize == sizeof(RTL_OSVERSIONINFOEXW)) {
			Information->wServicePackMajor = ServicePack;
			Information->wServicePackMinor = 0;
		}
	}

	return Status;
}
KEX_REPLACEMENT(Ext_RtlGetVersion, 4)

KXNTAPI VOID NTAPI Ext_RtlGetNtVersionNumbers(
	OUT	PULONG	MajorVersion OPTIONAL,
	OUT	PULONG	MinorVersion OPTIONAL,
	OUT	PULONG	BuildNumber OPTIONAL)
{
	ULONG Major;
	ULONG Minor;
	ULONG Build;

	if (!KexQuerySpoofedVersion(&Major, &Minor, &Build, NULL)) {
		RtlGetNtVersionNumbers(MajorVersion, MinorVersion, BuildNumber);
		return;
	}

	if (MajorVersion) *MajorVersion = Major;
	if (MinorVersion) *MinorVersion = Minor;

	// The top four bits say that this is a free build, as in the real function.
	if (BuildNumber) *BuildNumber = Build | 0xF0000000;
}
KEX_REPLACEMENT(Ext_RtlGetNtVersionNumbers, 12)

KXNTAPI NTSTATUS NTAPI Ext_RtlVerifyVersionInfo(
	IN	PRTL_OSVERSIONINFOEXW	Information,
	IN	ULONG					TypeMask,
	IN	ULONGLONG				ConditionMask)
{
	return KexVerifyVersionInfo(Information, TypeMask, ConditionMask);
}
KEX_REPLACEMENT(Ext_RtlVerifyVersionInfo, 16)
