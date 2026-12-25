///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     vmem.c
//
// Abstract:
//
//     Virtual memory functions (Windows 10) implemented on top of the
//     Windows 8.1 kernel32 / ntdll.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

//
// PAGE_TARGETS_INVALID / PAGE_TARGETS_NO_UPDATE (the same bit) are the Control
// Flow Guard options of executable memory. Windows 8.1 rejects them with
// ERROR_INVALID_PARAMETER. Without the bit, the memory is simply not restricted
// as a CFG call target.
//
#define KEX_PAGE_TARGETS 0x40000000

KXBASEAPI PVOID WINAPI Ext_VirtualAlloc(
	IN	PVOID	Address OPTIONAL,
	IN	SIZE_T	Size,
	IN	ULONG	AllocationType,
	IN	ULONG	PageProtection)
{
	return VirtualAlloc(Address, Size, AllocationType, PageProtection & ~KEX_PAGE_TARGETS);
}
KEX_REPLACEMENT(Ext_VirtualAlloc, 16)

KXBASEAPI PVOID WINAPI Ext_VirtualAllocEx(
	IN	HANDLE	Process,
	IN	PVOID	Address OPTIONAL,
	IN	SIZE_T	Size,
	IN	ULONG	AllocationType,
	IN	ULONG	PageProtection)
{
	return VirtualAllocEx(Process, Address, Size, AllocationType, PageProtection & ~KEX_PAGE_TARGETS);
}
KEX_REPLACEMENT(Ext_VirtualAllocEx, 20)

KXBASEAPI BOOL WINAPI Ext_VirtualProtect(
	IN	PVOID	Address,
	IN	SIZE_T	Size,
	IN	ULONG	NewPageProtection,
	OUT	PULONG	OldProtect)
{
	return VirtualProtect(Address, Size, NewPageProtection & ~KEX_PAGE_TARGETS, OldProtect);
}
KEX_REPLACEMENT(Ext_VirtualProtect, 16)

KXBASEAPI BOOL WINAPI Ext_VirtualProtectEx(
	IN	HANDLE	Process,
	IN	PVOID	Address,
	IN	SIZE_T	Size,
	IN	ULONG	NewPageProtection,
	OUT	PULONG	OldProtect)
{
	return VirtualProtectEx(Process, Address, Size, NewPageProtection & ~KEX_PAGE_TARGETS, OldProtect);
}
KEX_REPLACEMENT(Ext_VirtualProtectEx, 20)

KXBASEAPI PVOID WINAPI VirtualAllocFromApp(
	IN	PVOID	Address OPTIONAL,
	IN	SIZE_T	Size,
	IN	ULONG	AllocationType,
	IN	ULONG	PageProtection)
{
	if (PageProtection & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	return Ext_VirtualAlloc(Address, Size, AllocationType, PageProtection);
}

KXBASEAPI BOOL WINAPI VirtualProtectFromApp(
	IN	PVOID	Address,
	IN	SIZE_T	Size,
	IN	ULONG	NewPageProtection,
	OUT	PULONG	OldProtect)
{
	return Ext_VirtualProtect(Address, Size, NewPageProtection, OldProtect);
}

KXBASEAPI HANDLE WINAPI OpenFileMappingFromApp(
	IN	ULONG	DesiredAccess,
	IN	BOOL	InheritableHandle,
	IN	PCWSTR	Name)
{
	if (InheritableHandle != TRUE && InheritableHandle != FALSE) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	return OpenFileMapping(DesiredAccess, InheritableHandle, Name);
}

KXBASEAPI PVOID WINAPI MapViewOfFileNuma2(
	IN	HANDLE		SectionHandle,
	IN	HANDLE		ProcessHandle,
	IN	ULONGLONG	Offset,
	IN	PVOID		BaseAddress OPTIONAL,
	IN	SIZE_T		ViewSize,
	IN	ULONG		AllocationType,
	IN	ULONG		PageProtection,
	IN	ULONG		PreferredNumaNode)
{
	NTSTATUS Status;

	if (AllocationType & ~(MEM_LARGE_PAGES | MEM_TOP_DOWN | MEM_RESERVE | MEM_ROTATE)) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	if (PreferredNumaNode != NUMA_NO_PREFERRED_NODE && PreferredNumaNode >= 64) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	Status = NtMapViewOfSection(
		SectionHandle,
		ProcessHandle,
		&BaseAddress,
		0,
		0,
		(PLARGE_INTEGER) &Offset,
		&ViewSize,
		ViewShare,
		AllocationType | (PreferredNumaNode + 1),
		PageProtection);

	if (!NT_SUCCESS(Status)) {
		KxBaseSetLastNTError(Status);
		return NULL;
	}

	return BaseAddress;
}

KXBASEAPI BOOL WINAPI UnmapViewOfFile2(
	IN	HANDLE	ProcessHandle,
	IN	PVOID	BaseAddress,
	IN	ULONG	UnmapFlags)
{
	NTSTATUS Status;

	UNREFERENCED_PARAMETER(UnmapFlags);

	Status = NtUnmapViewOfSection(ProcessHandle, BaseAddress);

	if (!NT_SUCCESS(Status)) {
		KxBaseSetLastNTError(Status);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI PVOID WINAPI MapViewOfFile3(
	IN		HANDLE					SectionHandle,
	IN		HANDLE					ProcessHandle OPTIONAL,
	IN		PVOID					BaseAddress OPTIONAL,
	IN		ULONGLONG				Offset,
	IN		SIZE_T					ViewSize,
	IN		ULONG					AllocationType,
	IN		ULONG					PageProtection,
	IN OUT	PMEM_EXTENDED_PARAMETER	ExtendedParameters OPTIONAL,
	IN		ULONG					ParameterCount)
{
	NTSTATUS Status;
	ULONG PreferredNumaNode;

	PreferredNumaNode = NUMA_NO_PREFERRED_NODE;

	if (AllocationType & ~(MEM_REPLACE_PLACEHOLDER | MEM_LARGE_PAGES | MEM_TOP_DOWN | MEM_RESERVE | MEM_ROTATE)) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return NULL;
	}

	if (ExtendedParameters != NULL) {
		ULONG Index;

		for (Index = 0; Index < ParameterCount; ++Index) {
			switch (ExtendedParameters[Index].Type) {
			case MemExtendedParameterNumaNode:
				PreferredNumaNode = ExtendedParameters[Index].ULong;
				break;
			default:
				// MemExtendedParameterAddressRequirements and the other types
				// are not supported on Windows 8.1.
				KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
				return NULL;
			}
		}
	}

	if (ProcessHandle == NULL) {
		ProcessHandle = GetCurrentProcess();
	}

	PageProtection &= ~KEX_PAGE_TARGETS;

	Status = NtMapViewOfSection(
		SectionHandle,
		ProcessHandle,
		&BaseAddress,
		0,
		0,
		(PLARGE_INTEGER) &Offset,
		&ViewSize,
		ViewShare,
		AllocationType | (PreferredNumaNode + 1),
		PageProtection);

	if (!NT_SUCCESS(Status)) {
		KxBaseSetLastNTError(Status);
		return NULL;
	}

	return BaseAddress;
}

KXBASEAPI PVOID WINAPI MapViewOfFile3FromApp(
	IN		HANDLE					SectionHandle,
	IN		HANDLE					ProcessHandle OPTIONAL,
	IN		PVOID					BaseAddress OPTIONAL,
	IN		ULONGLONG				Offset,
	IN		SIZE_T					ViewSize,
	IN		ULONG					AllocationType,
	IN		ULONG					PageProtection,
	IN OUT	PMEM_EXTENDED_PARAMETER	ExtendedParameters OPTIONAL,
	IN		ULONG					ParameterCount)
{
	if (PageProtection & (PAGE_EXECUTE_WRITECOPY | PAGE_EXECUTE_READWRITE)) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	if (BaseAddress != NULL && (AllocationType & MEM_REPLACE_PLACEHOLDER)) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return NULL;
	}

	return MapViewOfFile3(
		SectionHandle,
		ProcessHandle,
		BaseAddress,
		Offset,
		ViewSize,
		AllocationType,
		PageProtection,
		ExtendedParameters,
		ParameterCount);
}

KXBASEAPI PVOID WINAPI VirtualAlloc2(
	IN		HANDLE					Process OPTIONAL,
	IN		PVOID					BaseAddress OPTIONAL,
	IN		SIZE_T					Size,
	IN		ULONG					AllocationType,
	IN		ULONG					PageProtection,
	IN OUT	PMEM_EXTENDED_PARAMETER	ExtendedParameters OPTIONAL,
	IN		ULONG					ParameterCount)
{
	if (Process == NULL) {
		Process = GetCurrentProcess();
	}

	// MEM_64K_PAGES is two bits, each of which also means something by itself.
	if ((AllocationType & (MEM_REPLACE_PLACEHOLDER | MEM_RESERVE_PLACEHOLDER)) != 0 ||
		(AllocationType & MEM_64K_PAGES) == MEM_64K_PAGES) {

		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return NULL;
	}

	PageProtection &= ~KEX_PAGE_TARGETS;

	if (ExtendedParameters != NULL) {
		ULONG Index;

		for (Index = 0; Index < ParameterCount; ++Index) {
			switch (ExtendedParameters[Index].Type) {
			case MemExtendedParameterNumaNode:
				return VirtualAllocExNuma(Process, BaseAddress, Size, AllocationType, PageProtection, ExtendedParameters[Index].ULong);
			default:
				KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
				return NULL;
			}
		}
	}

	return VirtualAllocEx(Process, BaseAddress, Size, AllocationType, PageProtection);
}