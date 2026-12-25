///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     ntobj.c
//
// Abstract:
//
//     NtCompareObjects (Windows 10 1511). Exported by KxDll and used by the
//     extended DLLs (see KxBase\handle.c).
//
//     There is no NtCompareObjects system call on Windows 8.1. The answer comes
//     from the system handle table, which holds the kernel address of the
//     object of every handle. If that table cannot be read, a heuristic based
//     on NtQueryObject is used, which cannot tell every pair of objects apart.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define HANDLE_TABLE_INITIAL_SIZE	(1024 * 1024)
#define HANDLE_TABLE_MAXIMUM_SIZE	(256 * 1024 * 1024)

STATIC NTSTATUS KexQueryObjectInfo(
	IN	HANDLE						Handle,
	IN	OBJECT_INFORMATION_CLASS	InformationClass,
	OUT	PVOID						*Information,
	OUT	PULONG						InformationSize)
{
	NTSTATUS Status;
	ULONG RequiredSize;
	PVOID Buffer;

	RequiredSize = 0;

	Status = NtQueryObject(Handle, InformationClass, NULL, 0, &RequiredSize);

	if (Status != STATUS_INFO_LENGTH_MISMATCH) {
		return Status;
	}

	if (RequiredSize == 0) {
		return STATUS_INFO_LENGTH_MISMATCH;
	}

	Buffer = RtlAllocateHeap(RtlProcessHeap(), 0, RequiredSize);

	if (Buffer == NULL) {
		return STATUS_NO_MEMORY;
	}

	Status = NtQueryObject(Handle, InformationClass, Buffer, RequiredSize, NULL);

	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(RtlProcessHeap(), 0, Buffer);
		return Status;
	}

	*Information = Buffer;
	*InformationSize = RequiredSize;
	return STATUS_SUCCESS;
}

//
// Compare two handles of this process through the system handle table. Fails
// if the table cannot be read, or if a handle is not in it.
//
STATIC NTSTATUS KexpCompareThroughHandleTable(
	IN	HANDLE	FirstObjectHandle,
	IN	HANDLE	SecondObjectHandle)
{
	NTSTATUS Status;
	PROCESS_BASIC_INFORMATION BasicInformation;
	PSYSTEM_HANDLE_INFORMATION_EX Table;
	ULONG TableSize;
	ULONG RequiredSize;
	ULONG_PTR Index;
	PVOID FirstObject;
	PVOID SecondObject;

	Status = NtQueryInformationProcess(
		NtCurrentProcess(),
		ProcessBasicInformation,
		&BasicInformation,
		sizeof(BasicInformation),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	TableSize = HANDLE_TABLE_INITIAL_SIZE;

	for (;;) {
		Table = (PSYSTEM_HANDLE_INFORMATION_EX) RtlAllocateHeap(RtlProcessHeap(), 0, TableSize);

		if (Table == NULL) {
			return STATUS_NO_MEMORY;
		}

		RequiredSize = 0;

		Status = NtQuerySystemInformation(
			SystemExtendedHandleInformation,
			Table,
			TableSize,
			&RequiredSize);

		if (Status != STATUS_INFO_LENGTH_MISMATCH) {
			break;
		}

		RtlFreeHeap(RtlProcessHeap(), 0, Table);

		//
		// The table can grow between two calls, so leave some room.
		//

		TableSize = max(TableSize * 2, RequiredSize + HANDLE_TABLE_INITIAL_SIZE);

		if (TableSize > HANDLE_TABLE_MAXIMUM_SIZE) {
			return STATUS_INSUFFICIENT_RESOURCES;
		}
	}

	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(RtlProcessHeap(), 0, Table);
		return Status;
	}

	FirstObject = NULL;
	SecondObject = NULL;

	for (Index = 0; Index < Table->NumberOfHandles; ++Index) {
		PSYSTEM_HANDLE_TABLE_ENTRY_INFO_EX Entry;

		Entry = &Table->Handles[Index];

		if (Entry->UniqueProcessId != BasicInformation.UniqueProcessId) {
			continue;
		}

		if (Entry->HandleValue == (ULONG_PTR) FirstObjectHandle) {
			FirstObject = Entry->Object;
		} else if (Entry->HandleValue == (ULONG_PTR) SecondObjectHandle) {
			SecondObject = Entry->Object;
		}
	}

	RtlFreeHeap(RtlProcessHeap(), 0, Table);

	if (FirstObject == NULL || SecondObject == NULL) {
		return STATUS_NOT_FOUND;
	}

	return (FirstObject == SecondObject) ? STATUS_SUCCESS : STATUS_NOT_SAME_OBJECT;
}

//
// Best-effort comparison for when the handle table cannot be used. It can
// report two different objects with the same type, name and handle count as
// the same object.
//
STATIC NTSTATUS KexpCompareHeuristically(
	IN	HANDLE						FirstObjectHandle,
	IN	HANDLE						SecondObjectHandle,
	IN	POBJECT_BASIC_INFORMATION	Basic1,
	IN	POBJECT_BASIC_INFORMATION	Basic2)
{
	NTSTATUS Status;
	POBJECT_TYPE_INFORMATION Type1;
	POBJECT_TYPE_INFORMATION Type2;
	POBJECT_NAME_INFORMATION Name1;
	POBJECT_NAME_INFORMATION Name2;
	ULONG Size1;
	ULONG Size2;
	BOOLEAN Equal;
	UNICODE_STRING FileType = RTL_CONSTANT_STRING(L"File");

	//
	// Compare the object types.
	//

	Type1 = NULL;
	Status = KexQueryObjectInfo(FirstObjectHandle, ObjectTypeInformation, (PVOID *) &Type1, &Size1);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Type2 = NULL;
	Status = KexQueryObjectInfo(SecondObjectHandle, ObjectTypeInformation, (PVOID *) &Type2, &Size2);

	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(RtlProcessHeap(), 0, Type1);
		return Status;
	}

	Equal = RtlEqualUnicodeString(&Type1->TypeName, &Type2->TypeName, FALSE);

	//
	// Asking for the name of a file can hang for good, if it is a pipe with a
	// read pending on it. Better to take two handles to be different objects.
	//

	if (Equal && RtlEqualUnicodeString(&Type1->TypeName, &FileType, TRUE)) {
		Equal = FALSE;
	}

	RtlFreeHeap(RtlProcessHeap(), 0, Type1);
	RtlFreeHeap(RtlProcessHeap(), 0, Type2);

	if (!Equal) {
		return STATUS_NOT_SAME_OBJECT;
	}

	//
	// Compare the object names. Unnamed objects have an empty name, which
	// RtlEqualUnicodeString handles correctly (a named object never equals an
	// unnamed one).
	//

	Name1 = NULL;
	Status = KexQueryObjectInfo(FirstObjectHandle, ObjectNameInformation, (PVOID *) &Name1, &Size1);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Name2 = NULL;
	Status = KexQueryObjectInfo(SecondObjectHandle, ObjectNameInformation, (PVOID *) &Name2, &Size2);

	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(RtlProcessHeap(), 0, Name1);
		return Status;
	}

	Equal = RtlEqualUnicodeString(&Name1->Name, &Name2->Name, FALSE);

	RtlFreeHeap(RtlProcessHeap(), 0, Name1);
	RtlFreeHeap(RtlProcessHeap(), 0, Name2);

	if (!Equal) {
		return STATUS_NOT_SAME_OBJECT;
	}

	if ((Basic1->Attributes & OBJ_EXCLUSIVE) || (Basic2->Attributes & OBJ_EXCLUSIVE)) {
		return STATUS_NOT_SAME_OBJECT;
	}

	//
	// NOTE: Unlike VxKex we deliberately do NOT compare PointerCount here.
	// PointerCount is not stable between two consecutive NtQueryObject calls
	// on the very same object (it changes under the hood as the object manager
	// takes and releases transient references), which produces false
	// "not the same object" results. HandleCount and SecurityDescriptorSize are
	// stable and are what we rely on instead.
	//

	if (Basic1->HandleCount != Basic2->HandleCount) {
		return STATUS_NOT_SAME_OBJECT;
	}

	//
	// SecurityDescriptorSize is zero for a handle without READ_CONTROL, even if
	// another handle to the same object reports the real size.
	//

	if (Basic1->SecurityDescriptorSize != 0 &&
		Basic2->SecurityDescriptorSize != 0 &&
		Basic1->SecurityDescriptorSize != Basic2->SecurityDescriptorSize) {

		return STATUS_NOT_SAME_OBJECT;
	}

	return STATUS_SUCCESS;
}

//
// GetCurrentProcess() and the like have no entry in the handle table and no
// handle count of their own, so they are replaced by a real handle.
//
STATIC NTSTATUS KexpResolvePseudoHandle(
	IN	HANDLE	Handle,
	OUT	PHANDLE	RealHandle,
	OUT	PHANDLE	HandleToClose)
{
	NTSTATUS Status;

	*RealHandle = Handle;
	*HandleToClose = NULL;

	if ((LONG_PTR) Handle >= 0) {
		return STATUS_SUCCESS;
	}

	Status = NtDuplicateObject(
		NtCurrentProcess(),
		Handle,
		NtCurrentProcess(),
		RealHandle,
		0,
		0,
		DUPLICATE_SAME_ACCESS);

	if (NT_SUCCESS(Status)) {
		*HandleToClose = *RealHandle;
	}

	return Status;
}

NTSTATUS NTAPI NtCompareObjects(
	IN	HANDLE	FirstObjectHandle,
	IN	HANDLE	SecondObjectHandle)
{
	NTSTATUS Status;
	OBJECT_BASIC_INFORMATION Basic1;
	OBJECT_BASIC_INFORMATION Basic2;
	HANDLE Handle1;
	HANDLE Handle2;
	HANDLE ToClose1;
	HANDLE ToClose2;

	ToClose1 = NULL;
	ToClose2 = NULL;
	Handle1 = NULL;
	Handle2 = NULL;
	RtlZeroMemory(&Basic1, sizeof(Basic1));
	RtlZeroMemory(&Basic2, sizeof(Basic2));

	Status = KexpResolvePseudoHandle(FirstObjectHandle, &Handle1, &ToClose1);

	if (NT_SUCCESS(Status)) {
		Status = KexpResolvePseudoHandle(SecondObjectHandle, &Handle2, &ToClose2);
	}

	//
	// Querying the objects also validates the handles.
	//

	if (NT_SUCCESS(Status)) {
		Status = NtQueryObject(Handle1, ObjectBasicInformation, &Basic1, sizeof(Basic1), NULL);
	}

	if (NT_SUCCESS(Status)) {
		Status = NtQueryObject(Handle2, ObjectBasicInformation, &Basic2, sizeof(Basic2), NULL);
	}

	if (NT_SUCCESS(Status) && FirstObjectHandle != SecondObjectHandle) {
		if (Basic1.HandleCount < 2 || Basic2.HandleCount < 2) {
			//
			// Two handles to one object would count as two.
			//

			Status = STATUS_NOT_SAME_OBJECT;
		} else {
			Status = KexpCompareThroughHandleTable(Handle1, Handle2);

			if (Status != STATUS_SUCCESS && Status != STATUS_NOT_SAME_OBJECT) {
				Status = KexpCompareHeuristically(Handle1, Handle2, &Basic1, &Basic2);
			}
		}
	}

	if (ToClose1) {
		NtClose(ToClose1);
	}

	if (ToClose2) {
		NtClose(ToClose2);
	}

	return Status;
}
