///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     verspoof.c
//
// Abstract:
//
//     Windows version spoofing for the Win32 version functions. When the
//     program has no KEX_WinVerSpoof, these call the real functions and nothing
//     changes. See KxDll\verspoof.c.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbasep.h"

// GetVersion and GetVersionEx are deprecated in the SDK.
#pragma warning(disable:4996)

KXBASEAPI DWORD WINAPI Ext_GetVersion(
	VOID)
{
	ULONG Major;
	ULONG Minor;
	ULONG Build;

	if (!KexQuerySpoofedVersion(&Major, &Minor, &Build, NULL)) {
		return GetVersion();
	}

	return (Build << 16) | (Minor << 8) | Major;
}
KEX_REPLACEMENT(Ext_GetVersion, 0)

KXBASEAPI BOOL WINAPI Ext_GetVersionExW(
	IN OUT	POSVERSIONINFOW	Information)
{
	ULONG Major;
	ULONG Minor;
	ULONG Build;
	USHORT ServicePack;

	if (!GetVersionExW(Information)) {
		return FALSE;
	}

	if (KexQuerySpoofedVersion(&Major, &Minor, &Build, &ServicePack)) {
		Information->dwMajorVersion = Major;
		Information->dwMinorVersion = Minor;
		Information->dwBuildNumber = Build;

		if (ServicePack != 0) {
			lstrcpyW(Information->szCSDVersion, L"Service Pack 1");
		} else {
			Information->szCSDVersion[0] = '\0';
		}

		if (Information->dwOSVersionInfoSize == sizeof(OSVERSIONINFOEXW)) {
			((POSVERSIONINFOEXW) Information)->wServicePackMajor = ServicePack;
			((POSVERSIONINFOEXW) Information)->wServicePackMinor = 0;
		}
	}

	return TRUE;
}
KEX_REPLACEMENT(Ext_GetVersionExW, 4)

KXBASEAPI BOOL WINAPI Ext_GetVersionExA(
	IN OUT	POSVERSIONINFOA	Information)
{
	ULONG Major;
	ULONG Minor;
	ULONG Build;
	USHORT ServicePack;

	if (!GetVersionExA(Information)) {
		return FALSE;
	}

	if (KexQuerySpoofedVersion(&Major, &Minor, &Build, &ServicePack)) {
		Information->dwMajorVersion = Major;
		Information->dwMinorVersion = Minor;
		Information->dwBuildNumber = Build;

		if (ServicePack != 0) {
			lstrcpyA(Information->szCSDVersion, "Service Pack 1");
		} else {
			Information->szCSDVersion[0] = '\0';
		}

		if (Information->dwOSVersionInfoSize == sizeof(OSVERSIONINFOEXA)) {
			((POSVERSIONINFOEXA) Information)->wServicePackMajor = ServicePack;
			((POSVERSIONINFOEXA) Information)->wServicePackMinor = 0;
		}
	}

	return TRUE;
}
KEX_REPLACEMENT(Ext_GetVersionExA, 4)

STATIC BOOL KexpFinishVerify(
	IN	NTSTATUS	Status)
{
	if (NT_SUCCESS(Status)) {
		return TRUE;
	}

	// The same errors as the real functions.
	RtlSetLastWin32Error((Status == STATUS_REVISION_MISMATCH) ? ERROR_OLD_WIN_VERSION :
						 (Status == STATUS_INVALID_PARAMETER) ? ERROR_BAD_ARGUMENTS :
						 RtlNtStatusToDosError(Status));

	return FALSE;
}

KXBASEAPI BOOL WINAPI Ext_VerifyVersionInfoW(
	IN	LPOSVERSIONINFOEXW	Information,
	IN	DWORD				TypeMask,
	IN	DWORDLONG			ConditionMask)
{
	if (!KexQuerySpoofedVersion(NULL, NULL, NULL, NULL)) {
		return VerifyVersionInfoW(Information, TypeMask, ConditionMask);
	}

	return KexpFinishVerify(KexVerifyVersionInfo(Information, TypeMask, ConditionMask));
}
KEX_REPLACEMENT(Ext_VerifyVersionInfoW, 16)

KXBASEAPI BOOL WINAPI Ext_VerifyVersionInfoA(
	IN	LPOSVERSIONINFOEXA	Information,
	IN	DWORD				TypeMask,
	IN	DWORDLONG			ConditionMask)
{
	RTL_OSVERSIONINFOEXW Wide;

	if (!KexQuerySpoofedVersion(NULL, NULL, NULL, NULL)) {
		return VerifyVersionInfoA(Information, TypeMask, ConditionMask);
	}

	//
	// The service pack string does not take part in the comparison.
	//

	RtlZeroMemory(&Wide, sizeof(Wide));
	Wide.dwOSVersionInfoSize = sizeof(Wide);
	Wide.dwMajorVersion = Information->dwMajorVersion;
	Wide.dwMinorVersion = Information->dwMinorVersion;
	Wide.dwBuildNumber = Information->dwBuildNumber;
	Wide.dwPlatformId = Information->dwPlatformId;
	Wide.wServicePackMajor = Information->wServicePackMajor;
	Wide.wServicePackMinor = Information->wServicePackMinor;
	Wide.wSuiteMask = Information->wSuiteMask;
	Wide.wProductType = Information->wProductType;

	return KexpFinishVerify(KexVerifyVersionInfo(&Wide, TypeMask, ConditionMask));
}
KEX_REPLACEMENT(Ext_VerifyVersionInfoA, 16)
