///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     process.c
//
// Abstract:
//
//     Propagation of Kex8 to child processes which are created by the Secondary
//     Logon service on behalf of the program. Those do not pass through
//     CreateProcessInternalW in this process, so the hooks in KxDll\propagte.c
//     do not see them. The service returns handles to the suspended child, and
//     the rest works as for any other child.
//
//     Only callers whose imports are rewritten end up here. That is every
//     program which imports these functions statically, but not GetProcAddress
//     on advapi32 or calls from Windows components.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxadvapip.h"

BOOL WINAPI Ext_CreateProcessWithTokenW(
	IN		HANDLE					hToken,
	IN		DWORD					dwLogonFlags,
	IN		LPCWSTR					lpApplicationName OPTIONAL,
	IN OUT	LPWSTR					lpCommandLine OPTIONAL,
	IN		DWORD					dwCreationFlags,
	IN		LPVOID					lpEnvironment OPTIONAL,
	IN		LPCWSTR					lpCurrentDirectory OPTIONAL,
	IN		LPSTARTUPINFOW			lpStartupInfo,
	OUT		LPPROCESS_INFORMATION	lpProcessInformation)
{
	BOOL Success;

	Success = CreateProcessWithTokenW(
		hToken,
		dwLogonFlags,
		lpApplicationName,
		lpCommandLine,
		dwCreationFlags | CREATE_SUSPENDED,
		lpEnvironment,
		lpCurrentDirectory,
		lpStartupInfo,
		lpProcessInformation);

	if (Success) {
		KexPropagateIntoChild(lpProcessInformation, (dwCreationFlags & CREATE_SUSPENDED) == 0);
	}

	return Success;
}

KEX_REPLACEMENT(Ext_CreateProcessWithTokenW, 36)

BOOL WINAPI Ext_CreateProcessWithLogonW(
	IN		LPCWSTR					lpUsername,
	IN		LPCWSTR					lpDomain OPTIONAL,
	IN		LPCWSTR					lpPassword,
	IN		DWORD					dwLogonFlags,
	IN		LPCWSTR					lpApplicationName OPTIONAL,
	IN OUT	LPWSTR					lpCommandLine OPTIONAL,
	IN		DWORD					dwCreationFlags,
	IN		LPVOID					lpEnvironment OPTIONAL,
	IN		LPCWSTR					lpCurrentDirectory OPTIONAL,
	IN		LPSTARTUPINFOW			lpStartupInfo,
	OUT		LPPROCESS_INFORMATION	lpProcessInformation)
{
	BOOL Success;

	Success = CreateProcessWithLogonW(
		lpUsername,
		lpDomain,
		lpPassword,
		dwLogonFlags,
		lpApplicationName,
		lpCommandLine,
		dwCreationFlags | CREATE_SUSPENDED,
		lpEnvironment,
		lpCurrentDirectory,
		lpStartupInfo,
		lpProcessInformation);

	if (Success) {
		KexPropagateIntoChild(lpProcessInformation, (dwCreationFlags & CREATE_SUSPENDED) == 0);
	}

	return Success;
}

KEX_REPLACEMENT(Ext_CreateProcessWithLogonW, 44)
