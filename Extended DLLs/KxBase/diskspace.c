///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     diskspace.c
//
// Abstract:
//
//     GetDiskSpaceInformationW / GetDiskSpaceInformationA (Windows 10 1607).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

typedef struct DISK_SPACE_INFORMATION {
	ULONGLONG	ActualTotalAllocationUnits;
	ULONGLONG	ActualAvailableAllocationUnits;
	ULONGLONG	ActualPoolUnavailableAllocationUnits;
	ULONGLONG	CallerTotalAllocationUnits;
	ULONGLONG	CallerAvailableAllocationUnits;
	ULONGLONG	CallerPoolUnavailableAllocationUnits;
	ULONGLONG	UsedAllocationUnits;
	ULONGLONG	TotalReservedAllocationUnits;
	ULONGLONG	VolumeStorageReserveAllocationUnits;
	ULONGLONG	AvailableCommittedAllocationUnits;
	ULONGLONG	PoolAvailableAllocationUnits;
	DWORD		SectorsPerAllocationUnit;
	DWORD		BytesPerSector;
} DISK_SPACE_INFORMATION;

KXBASEAPI HRESULT WINAPI GetDiskSpaceInformationW(
	IN	LPCWSTR					Root,
	OUT	DISK_SPACE_INFORMATION	*Info)
{
	ULARGE_INTEGER CallerAvailable;
	ULARGE_INTEGER CallerTotal;
	ULARGE_INTEGER TotalAvailable;
	DWORD SectorsPerCluster;
	DWORD BytesPerSector;
	DWORD FreeClusters;
	DWORD TotalClusters;
	ULONG UnitBytes;
	ULONG Shift;

	if (Info == NULL) {
		return E_POINTER;
	}

	// GetDiskFreeSpace is limited to 2 TB, but only in the counts, not used here.
	if (!GetDiskFreeSpaceW(Root, &SectorsPerCluster, &BytesPerSector, &FreeClusters, &TotalClusters) ||
		!GetDiskFreeSpaceExW(Root, &CallerAvailable, &CallerTotal, &TotalAvailable)) {

		return HRESULT_FROM_WIN32(GetLastError());
	}

	//
	// An allocation unit is always a power of two, and a shift needs no helper of
	// the C runtime on x86, which a division of 64-bit numbers would.
	//

	UnitBytes = SectorsPerCluster * BytesPerSector;

	if (UnitBytes == 0 || (UnitBytes & (UnitBytes - 1)) != 0 || !_BitScanForward(&Shift, UnitBytes)) {
		return HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
	}

	RtlZeroMemory(Info, sizeof(*Info));

	//
	// Windows 8.1 knows of no storage pools or reserves. Without quotas, what the
	// caller sees and what the volume has are the same.
	//

	Info->SectorsPerAllocationUnit = SectorsPerCluster;
	Info->BytesPerSector = BytesPerSector;
	Info->CallerTotalAllocationUnits = Int64ShrlMod32(CallerTotal.QuadPart, Shift);
	Info->CallerAvailableAllocationUnits = Int64ShrlMod32(CallerAvailable.QuadPart, Shift);
	Info->ActualTotalAllocationUnits = Info->CallerTotalAllocationUnits;
	Info->ActualAvailableAllocationUnits = Int64ShrlMod32(TotalAvailable.QuadPart, Shift);
	Info->UsedAllocationUnits = Info->ActualTotalAllocationUnits - min(Info->ActualTotalAllocationUnits, Info->ActualAvailableAllocationUnits);

	return S_OK;
}

KXBASEAPI HRESULT WINAPI GetDiskSpaceInformationA(
	IN	LPCSTR					Root,
	OUT	DISK_SPACE_INFORMATION	*Info)
{
	PWSTR RootW;
	HRESULT Result;

	RootW = (Root != NULL) ? KxBaseFileNameAtoW(Root) : NULL;

	if (Root != NULL && RootW == NULL) {
		return E_OUTOFMEMORY;
	}

	Result = GetDiskSpaceInformationW(RootW, Info);

	if (RootW != NULL) {
		RtlFreeHeap(RtlProcessHeap(), 0, RootW);
	}

	return Result;
}