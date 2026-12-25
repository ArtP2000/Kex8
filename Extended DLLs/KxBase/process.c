///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     process.c
//
// Abstract:
//
//     Process default CPU-set functions (Windows 10).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

KXBASEAPI BOOL WINAPI SetProcessDefaultCpuSets(
	IN	HANDLE	ProcessHandle,
	IN	PULONG	CpuSetIds,
	IN	ULONG	NumberOfCpuSetIds)
{
	UNREFERENCED_PARAMETER(ProcessHandle);

	if (CpuSetIds == NULL && NumberOfCpuSetIds != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI SetProcessDefaultCpuSetMasks(
	IN	HANDLE			ProcessHandle,
	IN	PGROUP_AFFINITY	CpuSetMasks,
	IN	ULONG			NumberOfCpuSetMasks)
{
	UNREFERENCED_PARAMETER(ProcessHandle);

	if (CpuSetMasks == NULL && NumberOfCpuSetMasks != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI GetProcessDefaultCpuSets(
	IN	HANDLE	ProcessHandle,
	OUT	PULONG	CpuSetIds,
	IN	ULONG	CpuSetIdArraySize,
	OUT	PULONG	ReturnCount)
{
	UNREFERENCED_PARAMETER(ProcessHandle);

	*ReturnCount = 0;

	if (CpuSetIds == NULL && CpuSetIdArraySize != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

KXBASEAPI BOOL WINAPI GetProcessDefaultCpuSetMasks(
	IN	HANDLE			ProcessHandle,
	OUT	PGROUP_AFFINITY	CpuSetMasks,
	IN	ULONG			CpuSetMaskArraySize,
	OUT	PULONG			ReturnCount)
{
	UNREFERENCED_PARAMETER(ProcessHandle);

	*ReturnCount = 0;

	if (CpuSetMasks == NULL && CpuSetMaskArraySize != 0) {
		KxBaseSetLastNTError(STATUS_INVALID_PARAMETER);
		return FALSE;
	}

	return TRUE;
}

//
// Process attributes of later versions of Windows.
//
// The mitigation policy bits are checked late: UpdateProcThreadAttribute accepts
// bits which Windows 8.1 does not know, and CreateProcess then fails with
// ERROR_INVALID_PARAMETER. KEX_MITIGATION_VALID_MASK has exactly the bits which
// CreateProcess accepts on Windows 8.1. The second QWORD of a 16-byte policy
// only has bits from Windows 10 on.
//
// The attribute list keeps a pointer to the value, which must stay valid until
// the list is destroyed. There is no way to know when that is, so the filtered
// copy (8 bytes, per call with a value which needs filtering) is never freed.
//
#define KEX_MITIGATION_VALID_MASK		0x0000333333333307ull

#define KEX_ATTRIBUTE_MITIGATION_POLICY	0x00020007
#define KEX_ATTRIBUTE_CHILD_PROCESS		0x0002000E
#define KEX_ATTRIBUTE_DESKTOP_APP		0x00020012
#define KEX_ATTRIBUTE_JOB_LIST			0x0002000D
#define KEX_ATTRIBUTE_ALL_APP_PACKAGES	0x0002000F
#define KEX_ATTRIBUTE_WIN32K_FILTER		0x00020010
#define KEX_ATTRIBUTE_COMPONENT_FILTER	0x0002001A

KXBASEAPI BOOL WINAPI Ext_UpdateProcThreadAttribute(
	IN OUT	LPPROC_THREAD_ATTRIBUTE_LIST	AttributeList,
	IN		ULONG							Flags,
	IN		ULONG_PTR						Attribute,
	IN		PVOID							Value,
	IN		SIZE_T							Size,
	OUT		PVOID							PreviousValue OPTIONAL,
	IN		PSIZE_T							ReturnSize OPTIONAL)
{
	if (Attribute == KEX_ATTRIBUTE_MITIGATION_POLICY && Value != NULL &&
		(Size == sizeof(ULONGLONG) || Size == 2 * sizeof(ULONGLONG))) {

		ULONGLONG Policy;

		Policy = *(PULONGLONG) Value;

		if (Size != sizeof(ULONGLONG) || (Policy & ~KEX_MITIGATION_VALID_MASK) != 0) {
			PULONGLONG Filtered;

			Filtered = (PULONGLONG) HeapAlloc(GetProcessHeap(), 0, sizeof(ULONGLONG));

			if (Filtered != NULL) {
				*Filtered = Policy & KEX_MITIGATION_VALID_MASK;
				Value = Filtered;
				Size = sizeof(ULONGLONG);
			}
		}
	} else if (Attribute == KEX_ATTRIBUTE_CHILD_PROCESS || Attribute == KEX_ATTRIBUTE_DESKTOP_APP ||
			   Attribute == KEX_ATTRIBUTE_ALL_APP_PACKAGES || Attribute == KEX_ATTRIBUTE_WIN32K_FILTER ||
			   Attribute == KEX_ATTRIBUTE_COMPONENT_FILTER) {
		//
		// These only restrict the child, and Windows 8.1 cannot do that.
		//

		return TRUE;
	} else if (Attribute == KEX_ATTRIBUTE_JOB_LIST && Value != NULL && Size % sizeof(HANDLE) == 0 && Size != 0) {
		//
		// KxDll assigns the jobs when the child is created.
		//

		if (KexRememberJobList(AttributeList, (CONST HANDLE *) Value, (ULONG) (Size / sizeof(HANDLE)))) {
			return TRUE;
		}
	}

	{
		BOOL Success;

		Success = UpdateProcThreadAttribute(AttributeList, Flags, Attribute, Value, Size, PreviousValue, ReturnSize);

		if (!Success) {
			ULONG Error = GetLastError();
			KexLogEvent(L"KxBase", L"UpdateProcThreadAttribute(0x%IX, %Iu bytes) failed: %lu", Attribute, Size, Error);
			SetLastError(Error);
		}

		return Success;
	}
}
KEX_REPLACEMENT(Ext_UpdateProcThreadAttribute, 28)

KXBASEAPI VOID WINAPI Ext_DeleteProcThreadAttributeList(
	IN OUT	LPPROC_THREAD_ATTRIBUTE_LIST	AttributeList)
{
	KexForgetJobList(AttributeList);
	DeleteProcThreadAttributeList(AttributeList);
}
KEX_REPLACEMENT(Ext_DeleteProcThreadAttributeList, 4)

//
// Mitigation policies of Windows 10 (ProcessControlFlowGuardPolicy and later,
// 7 and up). Windows 8.1 refuses them with ERROR_INVALID_PARAMETER. A program
// which takes Windows for Windows 10 sets them as a matter of course, and the
// sandbox of Chromium fails when it cannot: Steam does not start. These are
// reported as set, which is what Windows 8.1 can do (it has no such mitigation),
// and logged once. The policies which Windows 8.1 knows are applied for real,
// failures included.
//
#define KEX_FIRST_WINDOWS10_MITIGATION_POLICY	7

STATIC BOOLEAN KexpIsUnknownMitigationPolicy(
	IN	PROCESS_MITIGATION_POLICY	Policy)
{
	return ((ULONG) Policy >= KEX_FIRST_WINDOWS10_MITIGATION_POLICY && GetLastError() == ERROR_INVALID_PARAMETER);
}

BOOL WINAPI Ext_SetProcessMitigationPolicy(
	IN	PROCESS_MITIGATION_POLICY	Policy,
	IN	PVOID						Buffer,
	IN	SIZE_T						BufferCb)
{
	STATIC LONG volatile Logged = 0;

	if (SetProcessMitigationPolicy(Policy, Buffer, BufferCb)) {
		return TRUE;
	}

	if (!KexpIsUnknownMitigationPolicy(Policy)) {
		return FALSE;
	}

	if (InterlockedExchange(&Logged, 1) == 0) {
		KexLogEvent(L"KxBase", L"SetProcessMitigationPolicy(%lu): a policy of Windows 10, taken as set", (ULONG) Policy);
	}

	SetLastError(ERROR_SUCCESS);
	return TRUE;
}
KEX_REPLACEMENT(Ext_SetProcessMitigationPolicy, 12)

//
// For the same policies: not in effect.
//
BOOL WINAPI Ext_GetProcessMitigationPolicy(
	IN	HANDLE						Process,
	IN	PROCESS_MITIGATION_POLICY	Policy,
	OUT	PVOID						Buffer,
	IN	SIZE_T						BufferCb)
{
	if (GetProcessMitigationPolicy(Process, Policy, Buffer, BufferCb)) {
		return TRUE;
	}

	// Windows 8.1 only accepts one QWORD for the options mask.
	if (Policy == ProcessMitigationOptionsMask && Buffer != NULL &&
		BufferCb == 2 * sizeof(ULONGLONG) && GetLastError() == ERROR_INVALID_PARAMETER) {
		ULONGLONG OptionsMask[2] = {0, 0};

		if (!GetProcessMitigationPolicy(Process, Policy, &OptionsMask[0], sizeof(OptionsMask[0]))) {
			return FALSE;
		}

		RtlCopyMemory(Buffer, OptionsMask, sizeof(OptionsMask));
		return TRUE;
	}

	if (!KexpIsUnknownMitigationPolicy(Policy) || Buffer == NULL || BufferCb == 0 || BufferCb > 64) {
		return FALSE;
	}

	RtlZeroMemory(Buffer, BufferCb);
	SetLastError(ERROR_SUCCESS);
	return TRUE;
}
KEX_REPLACEMENT(Ext_GetProcessMitigationPolicy, 16)
