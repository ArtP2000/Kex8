#include "kxdllp.h"
#include <string.h>

STATIC UNICODE_STRING LayerListName = RTL_CONSTANT_STRING(L"VK_INSTANCE_LAYERS");
STATIC CONST UNICODE_STRING LayerName = RTL_CONSTANT_STRING(L"VK_LAYER_KHRONOS_synchronization2");
STATIC BOOLEAN LayerAdded;
STATIC BOOLEAN LayerListWasPresent;

STATIC BOOLEAN KexpSync2ManifestRegistered(VOID)
{
	STATIC UNICODE_STRING RegistryPath = RTL_CONSTANT_STRING(L"\\Registry\\Machine\\SOFTWARE\\Khronos\\Vulkan\\ExplicitLayers");
	WCHAR Buffer[KEX8_PATH_CCH];
	UNICODE_STRING Manifest = { 0, sizeof(Buffer), Buffer };
	OBJECT_ATTRIBUTES Attributes;
	HANDLE Key;
	ULONG ResultLength;
	NTSTATUS Status;
	struct {
		KEY_VALUE_PARTIAL_INFORMATION Information;
		ULONG Spare;
	} Value;

	Status = RtlAppendUnicodeStringToString(&Manifest, &KexData.Kex3264Dir);
	if (NT_SUCCESS(Status)) {
		Status = RtlAppendUnicodeToString(&Manifest, L"\\Synchronization2\\VkLayer_khronos_synchronization2.json");
	}

	if (!NT_SUCCESS(Status)) {
		return FALSE;
	}

	InitializeObjectAttributes(&Attributes, &RegistryPath, OBJ_CASE_INSENSITIVE, NULL, NULL);
#ifdef _M_X64
	Status = NtOpenKey(&Key, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &Attributes);
#else
	Status = NtOpenKey(&Key, KEY_QUERY_VALUE | KEY_WOW64_32KEY, &Attributes);
#endif
	if (!NT_SUCCESS(Status)) {
		return FALSE;
	}

	Status = NtQueryValueKey(Key, &Manifest, KeyValuePartialInformation, &Value, sizeof(Value), &ResultLength);
	NtClose(Key);
	return NT_SUCCESS(Status) && Value.Information.Type == REG_DWORD &&
		Value.Information.DataLength == sizeof(ULONG) && *(ULONG UNALIGNED *) Value.Information.Data == 0;
}

STATIC NTSTATUS KexpReadVulkanLayerList(
	IN	PVOID			Environment OPTIONAL,
	OUT	PUNICODE_STRING	List)
{
	NTSTATUS Status;

	RtlZeroMemory(List, sizeof(*List));
	Status = RtlQueryEnvironmentVariable_U(Environment, &LayerListName, List);
	if (Status != STATUS_BUFFER_TOO_SMALL) {
		return Status;
	}

	if (List->Length > 0xFFFF - sizeof(WCHAR)) {
		return STATUS_BUFFER_TOO_SMALL;
	}

	List->MaximumLength = List->Length + sizeof(WCHAR);
	List->Buffer = RtlAllocateHeap(RtlProcessHeap(), 0, List->MaximumLength);
	if (List->Buffer == NULL) {
		return STATUS_NO_MEMORY;
	}

	Status = RtlQueryEnvironmentVariable_U(Environment, &LayerListName, List);
	if (!NT_SUCCESS(Status)) {
		RtlFreeHeap(RtlProcessHeap(), 0, List->Buffer);
		RtlZeroMemory(List, sizeof(*List));
	}

	return Status;
}

STATIC BOOLEAN KexpFindSync2Layer(
	IN	PCUNICODE_STRING	List,
	OUT	PULONG				First,
	OUT	PULONG				End)
{
	ULONG Length = List->Length / sizeof(WCHAR);
	ULONG Start = 0;
	ULONG Index;

	for (Index = 0; Index <= Length; ++Index) {
		if (Index == Length || List->Buffer[Index] == L';') {
			if ((Index - Start) * sizeof(WCHAR) == LayerName.Length &&
				memcmp(List->Buffer + Start, LayerName.Buffer, LayerName.Length) == 0) {
				*First = Start;
				*End = Index;
				return TRUE;
			}

			Start = Index + 1;
		}
	}

	return FALSE;
}

VOID KexEnableVulkanSync2ForProcess(VOID)
{
	STATIC UNICODE_STRING LayerPathName = RTL_CONSTANT_STRING(L"VK_LAYER_PATH");
	UNICODE_STRING LayerPath = { 0 };
	UNICODE_STRING OldList;
	UNICODE_STRING NewList;
	NTSTATUS Status;
	ULONG First;
	ULONG End;
	SIZE_T Required;

	if (!KexData.EnableVulkanSync2 || KexData.LimitedMode != 0 || LayerAdded) {
		return;
	}

	// An application-supplied search path can hide the registered layer.
	Status = RtlQueryEnvironmentVariable_U(NULL, &LayerPathName, &LayerPath);
	if (Status == STATUS_BUFFER_TOO_SMALL && LayerPath.Length != 0) {
		KexLog("Vulkan Synchronization2 skipped because VK_LAYER_PATH is set.\n");
		return;
	}

	if (!KexpSync2ManifestRegistered()) {
		KexLog("The Kex8 Vulkan Synchronization2 layer is not registered for this architecture.\n");
		return;
	}

	Status = KexpReadVulkanLayerList(NULL, &OldList);
	if (!NT_SUCCESS(Status) && Status != STATUS_VARIABLE_NOT_FOUND) {
		return;
	}

	LayerListWasPresent = NT_SUCCESS(Status);
	if (KexpFindSync2Layer(&OldList, &First, &End)) {
		goto FreeOldList;
	}

	Required = (SIZE_T) LayerName.Length + OldList.Length + 2 * sizeof(WCHAR);
	if (Required > 0xFFFF) {
		goto FreeOldList;
	}

	NewList.Length = 0;
	NewList.MaximumLength = (USHORT) Required;
	NewList.Buffer = RtlAllocateHeap(RtlProcessHeap(), 0, Required);
	if (NewList.Buffer == NULL) {
		goto FreeOldList;
	}

	RtlAppendUnicodeStringToString(&NewList, &LayerName);
	if (OldList.Length != 0) {
		RtlAppendUnicodeToString(&NewList, L";");
		RtlAppendUnicodeStringToString(&NewList, &OldList);
	}

	Status = RtlSetEnvironmentVariable(NULL, &LayerListName, &NewList);
	LayerAdded = NT_SUCCESS(Status);
	if (LayerAdded) {
		KexLogVerbose("Requested VK_LAYER_KHRONOS_synchronization2.\n");
	} else {
		KexLog("Could not set VK_INSTANCE_LAYERS (0x%08lx).\n", Status);
	}
	RtlFreeHeap(RtlProcessHeap(), 0, NewList.Buffer);

FreeOldList:
	if (OldList.Buffer != NULL) {
		RtlFreeHeap(RtlProcessHeap(), 0, OldList.Buffer);
	}
}

VOID KexRemoveVulkanSync2FromChildEnvironment(
	IN OUT	PVOID	*Environment)
{
	BOOLEAN OwnEnvironment;
	BOOLEAN Removed = FALSE;
	UNICODE_STRING List;
	ULONG First;
	ULONG End;

	if (!LayerAdded) {
		return;
	}

	OwnEnvironment = *Environment == NULL;
	if (OwnEnvironment && !NT_SUCCESS(RtlCreateEnvironment(TRUE, Environment))) {
		*Environment = NULL;
		return;
	}

	if (NT_SUCCESS(KexpReadVulkanLayerList(*Environment, &List))) {
		if (KexpFindSync2Layer(&List, &First, &End)) {
			ULONG Length = List.Length / sizeof(WCHAR);
			if (End < Length) {
				++End;
			} else if (First != 0) {
				--First;
			}

			memmove(List.Buffer + First, List.Buffer + End, (Length - End) * sizeof(WCHAR));
			List.Length -= (USHORT) ((End - First) * sizeof(WCHAR));
			Removed = NT_SUCCESS(RtlSetEnvironmentVariable(Environment, &LayerListName,
				(List.Length != 0 || LayerListWasPresent) ? &List : NULL));
		}

		if (List.Buffer != NULL) {
			RtlFreeHeap(RtlProcessHeap(), 0, List.Buffer);
		}
	}

	if (OwnEnvironment && !Removed) {
		RtlDestroyEnvironment(*Environment);
		*Environment = NULL;
	}
}
