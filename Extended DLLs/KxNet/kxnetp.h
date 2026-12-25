///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxnetp.h
//
// Abstract:
//
//     Private header of KxNet.dll, the extended dnsapi for Windows 8.1.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Windows.h>

typedef LONG DNS_STATUS;

//
// DNS Service Discovery (DNS-SD) types, added in Windows 10 (1709) and absent
// from the Windows 8.1 SDK.
//

typedef struct DNS_SERVICE_CANCEL {
	PVOID	Reserved;
} DNS_SERVICE_CANCEL, *PDNS_SERVICE_CANCEL;

typedef struct DNS_SERVICE_BROWSE_REQUEST {
	ULONG	Version;
	ULONG	InterfaceIndex;
	PCWSTR	QueryName;
	PVOID	BrowseCallback;
	PVOID	QueryContext;
} DNS_SERVICE_BROWSE_REQUEST, *PDNS_SERVICE_BROWSE_REQUEST;
