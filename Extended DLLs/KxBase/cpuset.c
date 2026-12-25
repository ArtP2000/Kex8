///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     cpuset.c
//
// Abstract:
//
//     GetSystemCpuSetInformation (Windows 10), from the processors of the system.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

typedef enum _CPU_SET_INFORMATION_TYPE {
	CpuSetInformation
} CPU_SET_INFORMATION_TYPE, *PCPU_SET_INFORMATION_TYPE;

typedef struct _SYSTEM_CPU_SET_INFORMATION {
	DWORD					Size;
	CPU_SET_INFORMATION_TYPE Type;
	union {
		struct {
			DWORD	Id;
			WORD	Group;
			BYTE	LogicalProcessorIndex;
			BYTE	CoreIndex;
			BYTE	LastLevelCacheIndex;
			BYTE	NumaNodeIndex;
			BYTE	EfficiencyClass;
			union {
				BYTE AllFlags;
				struct {
					BYTE Parked : 1;
					BYTE Allocated : 1;
					BYTE AllocatedToTargetProcess : 1;
					BYTE RealTime : 1;
					BYTE ReservedFlags : 4;
				} DUMMYSTRUCTNAME;
			} DUMMYUNIONNAME2;
			union {
				DWORD	Reserved;
				BYTE	SchedulingClass;
			};
			DWORD64 AllocationTag;
		} CpuSet;
	} DUMMYUNIONNAME;
} SYSTEM_CPU_SET_INFORMATION, *PSYSTEM_CPU_SET_INFORMATION;

#define KEX_MAX_GROUPS			16
#define KEX_PROCESSORS_PER_GROUP	(sizeof(KAFFINITY) * 8)
#define KEX_FIRST_CPU_SET_ID	0x100

typedef struct _KEX_PROCESSOR_PLACE {
	BYTE	Core;
	BYTE	Cache;
	BYTE	CacheLevel;
	BYTE	Node;
} KEX_PROCESSOR_PLACE;

STATIC BYTE LowestProcessor(
	IN	KAFFINITY	Mask)
{
	BYTE Index = 0;

	while (Mask != 0 && (Mask & 1) == 0) {
		Mask >>= 1;
		++Index;
	}

	return Index;
}

//
// Calls Visit for what one record of the system says about the processors in
// Mask. Only the records for cores, caches and NUMA nodes matter.
//
STATIC VOID NoteRecord(
	IN		PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX	Record,
	IN OUT	KEX_PROCESSOR_PLACE							(*Places)[KEX_PROCESSORS_PER_GROUP])
{
	GROUP_AFFINITY Single;
	PGROUP_AFFINITY Groups = &Single;
	WORD GroupCount = 1;
	WORD GroupIndex;
	ULONG Processor;

	switch (Record->Relationship) {
	case RelationProcessorCore:
		Groups = Record->Processor.GroupMask;
		GroupCount = Record->Processor.GroupCount;
		break;
	case RelationNumaNode:
		Single = Record->NumaNode.GroupMask;
		break;
	case RelationCache:
		// The last level is the highest one which holds data.
		if (Record->Cache.Type == CacheInstruction) {
			return;
		}

		Single = Record->Cache.GroupMask;
		break;
	default:
		return;
	}

	for (GroupIndex = 0; GroupIndex < GroupCount; ++GroupIndex) {
		WORD Group = Groups[GroupIndex].Group;
		KAFFINITY Mask = Groups[GroupIndex].Mask;
		BYTE Lowest = LowestProcessor(Mask);

		if (Group >= KEX_MAX_GROUPS) {
			continue;
		}

		for (Processor = 0; Processor < KEX_PROCESSORS_PER_GROUP; ++Processor) {
			KEX_PROCESSOR_PLACE *Place = &Places[Group][Processor];

			if ((Mask & ((KAFFINITY) 1 << Processor)) == 0) {
				continue;
			}

			if (Record->Relationship == RelationProcessorCore) {
				Place->Core = Lowest;
			} else if (Record->Relationship == RelationNumaNode) {
				Place->Node = (BYTE) Record->NumaNode.NodeNumber;
			} else if (Record->Cache.Level >= Place->CacheLevel) {
				Place->Cache = Lowest;
				Place->CacheLevel = Record->Cache.Level;
			}
		}
	}
}

//
// CPU Sets do not exist before Windows 10, so each logical processor is presented
// as one. A program sizes its thread pools from this, so the number has to be real.
//
KXBASEAPI BOOL WINAPI GetSystemCpuSetInformation(
	IN	PSYSTEM_CPU_SET_INFORMATION	Information,
	IN	ULONG						BufferLength,
	OUT	PULONG						ReturnedLength,
	IN	HANDLE						Process,
	IN	ULONG						Flags)
{
	STATIC KEX_PROCESSOR_PLACE Places[KEX_MAX_GROUPS][KEX_PROCESSORS_PER_GROUP];
	STATIC SRWLOCK PlacesLock = SRWLOCK_INIT;
	PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX Buffer;
	PBYTE Current;
	PBYTE End;
	DWORD Size;
	WORD GroupCount;
	WORD Group;
	ULONG Total;
	ULONG Written;
	BOOL Success;

	UNREFERENCED_PARAMETER(Process);
	UNREFERENCED_PARAMETER(Flags);

	GroupCount = GetActiveProcessorGroupCount();
	GroupCount = min(GroupCount, KEX_MAX_GROUPS);
	Total = 0;

	for (Group = 0; Group < GroupCount; ++Group) {
		Total += GetActiveProcessorCount(Group);
	}

	if (ReturnedLength) {
		*ReturnedLength = Total * sizeof(SYSTEM_CPU_SET_INFORMATION);
	}

	if (BufferLength < Total * sizeof(SYSTEM_CPU_SET_INFORMATION)) {
		RtlSetLastWin32Error(ERROR_INSUFFICIENT_BUFFER);
		return FALSE;
	}

	if (Information == NULL) {
		RtlSetLastWin32Error(ERROR_INVALID_PARAMETER);
		return FALSE;
	}

	Size = 0;
	GetLogicalProcessorInformationEx(RelationAll, NULL, &Size);
	Buffer = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) RtlAllocateHeap(RtlProcessHeap(), 0, Size);

	if (Buffer == NULL) {
		RtlSetLastWin32Error(ERROR_NOT_ENOUGH_MEMORY);
		return FALSE;
	}

	Success = GetLogicalProcessorInformationEx(RelationAll, Buffer, &Size);

	if (!Success) {
		RtlFreeHeap(RtlProcessHeap(), 0, Buffer);
		return FALSE;
	}

	AcquireSRWLockExclusive(&PlacesLock);
	RtlZeroMemory(Places, sizeof(Places));

	End = (PBYTE) Buffer + Size;

	for (Current = (PBYTE) Buffer; Current < End; Current += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) Current)->Size) {
		NoteRecord((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) Current, Places);
	}

	RtlFreeHeap(RtlProcessHeap(), 0, Buffer);
	RtlZeroMemory(Information, Total * sizeof(SYSTEM_CPU_SET_INFORMATION));
	Written = 0;

	for (Group = 0; Group < GroupCount; ++Group) {
		ULONG Count = GetActiveProcessorCount(Group);
		ULONG Processor;

		for (Processor = 0; Processor < Count && Written < Total; ++Processor, ++Written) {
			SYSTEM_CPU_SET_INFORMATION *Entry = &Information[Written];

			Entry->Size = sizeof(SYSTEM_CPU_SET_INFORMATION);
			Entry->Type = CpuSetInformation;
			Entry->CpuSet.Id = KEX_FIRST_CPU_SET_ID + Written;
			Entry->CpuSet.Group = Group;
			Entry->CpuSet.LogicalProcessorIndex = (BYTE) Processor;
			Entry->CpuSet.CoreIndex = Places[Group][Processor].Core;
			Entry->CpuSet.LastLevelCacheIndex = Places[Group][Processor].Cache;
			Entry->CpuSet.NumaNodeIndex = Places[Group][Processor].Node;
		}
	}

	ReleaseSRWLockExclusive(&PlacesLock);
	return TRUE;
}
