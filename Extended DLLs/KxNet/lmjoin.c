///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     lmjoin.c
//
// Abstract:
//
//     Azure AD join information (netapi32), which programs look up. Windows 8.1
//     cannot be joined, so there is nothing to report.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxnetp.h"

HRESULT WINAPI NetGetAadJoinInformation(
	IN	PCWSTR	TenantId OPTIONAL,
	OUT	PVOID	*JoinInfo)
{
	UNREFERENCED_PARAMETER(TenantId);

	if (JoinInfo == NULL) {
		return E_INVALIDARG;
	}

	*JoinInfo = NULL;
	return S_OK;
}

VOID WINAPI NetFreeAadJoinInformation(
	IN	PVOID	JoinInfo OPTIONAL)
{
	UNREFERENCED_PARAMETER(JoinInfo);
}
