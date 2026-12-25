///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     kxbase_ext.h
//
// Abstract:
//
//     Shared declarations for the extended KxBase functions: Windows 10
//     kernel32 functions implemented on top of Windows 8.1.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <Kex8Nt.h>
#include <Kex8.h>
#include <KexApi.h>

#define KXBASEAPI

#ifndef ERROR_NOT_SAME_OBJECT
#  define ERROR_NOT_SAME_OBJECT	1276L
#endif

//
// KxDll.dll exports used by the extended DLLs.
//

__declspec(dllimport) NTSTATUS NTAPI NtCompareObjects(
	IN	HANDLE	FirstObjectHandle,
	IN	HANDLE	SecondObjectHandle);

//
// CONTEXT_EX layout for RtlInitializeExtendedContext / InitializeContext2.
// (The Windows 8.1 SDK does not declare it.)
//

typedef struct _CONTEXT_CHUNK {
	LONG	Offset;
	ULONG	Length;
} CONTEXT_CHUNK, *PCONTEXT_CHUNK;

typedef struct _CONTEXT_EX {
	CONTEXT_CHUNK	All;
	CONTEXT_CHUNK	Legacy;
	CONTEXT_CHUNK	XState;
#ifdef _M_X64
	ULONG64			Align;
#endif
} CONTEXT_EX, *PCONTEXT_EX;

//
// MEM_EXTENDED_PARAMETER for VirtualAlloc2 / MapViewOfFile3.
// (The Windows 8.1 SDK does not declare it.)
//

#define MEM_REPLACE_PLACEHOLDER	0x4000
#define MEM_RESERVE_PLACEHOLDER	0x00040000
#define MEM_64K_PAGES			0x20400000

typedef enum _MEM_EXTENDED_PARAMETER_TYPE {
	MemExtendedParameterInvalidType = 0,
	MemExtendedParameterAddressRequirements,
	MemExtendedParameterNumaNode,
	MemExtendedParameterPartitionHandle,
	MemExtendedParameterUserPhysicalHandle,
	MemExtendedParameterAttributeFlags,
	MemExtendedParameterMax
} MEM_EXTENDED_PARAMETER_TYPE, *PMEM_EXTENDED_PARAMETER_TYPE;

typedef struct MEM_EXTENDED_PARAMETER {
	struct {
		DWORD64	Type : 8;
		DWORD64	Reserved : 56;
	} DUMMYSTRUCTNAME;
	union {
		DWORD64	ULong64;
		PVOID	Pointer;
		SIZE_T	Size;
		HANDLE	Handle;
		DWORD	ULong;
	} DUMMYUNIONNAME;
} MEM_EXTENDED_PARAMETER, *PMEM_EXTENDED_PARAMETER;

//
// NT functions used by the extended functions but not declared in Kex8Nt.h.
//

NTSYSAPI_K8 NTSTATUS NTAPI RtlInitializeExtendedContext(
	IN	PVOID		Context,
	IN	ULONG		ContextFlags,
	OUT	PCONTEXT_EX	*ContextEx);

//
// Helpers.
//

STATIC ULONG KxBaseSetLastNTError(
	IN	NTSTATUS	Status)
{
	ULONG Error = RtlNtStatusToDosError(Status);

	RtlSetLastWin32Error(Error);
	return Error;
}

STATIC BOOL KxBaseSetNtStatus(
	IN	NTSTATUS	Status)
{
	if (!NT_SUCCESS(Status)) {
		RtlSetLastWin32Error(RtlNtStatusToDosError(Status));
		return FALSE;
	}

	return TRUE;
}

//
// file.c
//

PWSTR KxBaseFileNameAtoW(
	IN	PCSTR	Name);