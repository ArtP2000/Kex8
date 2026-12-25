///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dns.c
//
// Abstract:
//
//     DNS Service Discovery (DNS-SD) functions which Windows 8.1's dnsapi.dll
//     does not have (they were added in Windows 10 1709). They are exported by
//     kxnet.def; everything else dnsapi.dll exports is forwarded by forwards.c.
//
//     The stubs report success but never invoke the browse callback, so a
//     program simply finds no services (which is acceptable: Windows 8.1 has no
//     native DNS-SD discovery to fall back on).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxnetp.h"

DNS_STATUS WINAPI DnsServiceBrowse(
	IN	PDNS_SERVICE_BROWSE_REQUEST	pRequest,
	IN	PDNS_SERVICE_CANCEL			pCancelHandle)
{
	UNREFERENCED_PARAMETER(pRequest);
	UNREFERENCED_PARAMETER(pCancelHandle);

	return ERROR_SUCCESS;
}

DNS_STATUS WINAPI DnsServiceBrowseCancel(
	IN	PDNS_SERVICE_CANCEL	pCancelHandle)
{
	UNREFERENCED_PARAMETER(pCancelHandle);

	return ERROR_SUCCESS;
}
