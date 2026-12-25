///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     geo.c
//
// Abstract:
//
//     GetUserDefaultGeoName (Windows 10).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

KXBASEAPI INT WINAPI GetUserDefaultGeoName(
	OUT	PWSTR	Buffer,
	IN	INT		BufferCch)
{
	GEOID GeoId;

	if (Buffer == NULL && BufferCch != 0) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return 0;
	}

	GeoId = GetUserGeoID(GEOCLASS_NATION);

	if (GeoId == GEOID_NOT_AVAILABLE) {
		GeoId = GetUserGeoID(GEOCLASS_REGION);
	}

	if (GeoId == GEOID_NOT_AVAILABLE) {
		RtlSetLastWin32Error(ERROR_BADDB);
		return 0;
	}

	return GetGeoInfo(GeoId, GEO_ISO2, Buffer, BufferCch, 0);
}