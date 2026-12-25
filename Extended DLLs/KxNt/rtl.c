///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     rtl.c
//
// Abstract:
//
//     Rtl functions missing from the Windows 8.1 ntdll.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxntp.h"

//
// RtlIsProcessorFeaturePresent (Windows 10)
//
// Reports whether a PF_* processor feature is present. The information lives
// in KUSER_SHARED_DATA.ProcessorFeatures[], a byte per feature, which is
// exactly what kernel32!IsProcessorFeaturePresent reads on Windows 8.1.
//
KXNTAPI BOOLEAN NTAPI RtlIsProcessorFeaturePresent(
	IN	ULONG	ProcessorFeature)
{
	CONST BYTE *Features;

	if (ProcessorFeature >= KEX_PROCESSOR_FEATURE_MAX) {
		return FALSE;
	}

	Features = (CONST BYTE *) SharedUserData + KEX_KUSER_PROCESSOR_FEATURES_OFFSET;
	return (BOOLEAN) (Features[ProcessorFeature] != 0);
}

//
// RtlGetDeviceFamilyInfoEnum (Windows 10)
//
// Reports the device family / form factor. Windows 8.1 is a regular desktop
// edition, so we report DESKTOP / UNKNOWN form. Programs call this to decide
// whether they run on a phone, Xbox, IoT device, etc.; "desktop" is the only
// correct answer here. Any of the three output pointers may be NULL.
//
#define KEX_DEVICEFAMILYINFOENUM_DESKTOP		0x00000003
#define KEX_DEVICEFAMILYDEVICEFORM_UNKNOWN		0x00000000

KXNTAPI VOID NTAPI RtlGetDeviceFamilyInfoEnum(
	OUT	PULONGLONG	UAPInfo OPTIONAL,
	OUT	PULONG		DeviceFamily OPTIONAL,
	OUT	PULONG		DeviceForm OPTIONAL)
{
	if (UAPInfo) {
		*UAPInfo = 0;
	}

	if (DeviceFamily) {
		*DeviceFamily = KEX_DEVICEFAMILYINFOENUM_DESKTOP;
	}

	if (DeviceForm) {
		*DeviceForm = KEX_DEVICEFAMILYDEVICEFORM_UNKNOWN;
	}
}

//
// RtlWow64GetProcessMachines (Windows 10 1511)
//
// Backs kernel32!IsWow64Process2. Returns the machine the process runs as
// (IMAGE_FILE_MACHINE_UNKNOWN when it is the native machine, i.e. not under
// WOW64) and the native machine of the system. The only emulated case is 32-bit
// (i386) WOW64 processes.
//
KXNTAPI NTSTATUS NTAPI RtlWow64GetProcessMachines(
	IN	HANDLE	ProcessHandle,
	OUT	USHORT	*ProcessMachine OPTIONAL,
	OUT	USHORT	*NativeMachine OPTIONAL)
{
	NTSTATUS Status;
	ULONG_PTR Wow64Peb;

	Wow64Peb = 0;

	Status = NtQueryInformationProcess(
		ProcessHandle,
		ProcessWow64Information,
		&Wow64Peb,
		sizeof(Wow64Peb),
		NULL);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	if (ProcessMachine) {
		*ProcessMachine = (USHORT) (Wow64Peb != 0 ? IMAGE_FILE_MACHINE_I386 : IMAGE_FILE_MACHINE_UNKNOWN);
	}

	if (NativeMachine) {
#ifdef _M_X64
		*NativeMachine = IMAGE_FILE_MACHINE_AMD64;
#else
		ULONG_PTR SelfWow64Peb = 0;

		// A 32-bit process knows the machine only by whether it runs under WOW64.
		Status = NtQueryInformationProcess(
			NtCurrentProcess(),
			ProcessWow64Information,
			&SelfWow64Peb,
			sizeof(SelfWow64Peb),
			NULL);

		if (!NT_SUCCESS(Status)) {
			return Status;
		}

		*NativeMachine = (USHORT) (SelfWow64Peb != 0 ? IMAGE_FILE_MACHINE_AMD64 : IMAGE_FILE_MACHINE_I386);
#endif
	}

	return STATUS_SUCCESS;
}

//
// Windows 11 can move registry keys and files which belong to a service, through
// a map which Windows 8.1 does not have: everything stays where it is.
//
NTSTATUS NTAPI RtlGetPersistedStateLocation(
	IN	PCWSTR	SourceId,
	IN	PCWSTR	CustomValue OPTIONAL,
	IN	PCWSTR	DefaultPath OPTIONAL,
	IN	ULONG	StateLocationType,
	OUT	PWCHAR	TargetPath,
	IN	ULONG	BufferCbIn,
	OUT	PULONG	BufferCbOut OPTIONAL)
{
	ULONG Cb;

	UNREFERENCED_PARAMETER(SourceId);
	UNREFERENCED_PARAMETER(CustomValue);

	if (StateLocationType > 1) {
		return STATUS_INVALID_PARAMETER_4;
	}

	if (DefaultPath == NULL) {
		return STATUS_NOT_FOUND;
	}

	for (Cb = 0; DefaultPath[Cb / sizeof(WCHAR)] != L'\0'; Cb += sizeof(WCHAR)) {
	}

	Cb += sizeof(WCHAR);

	if (BufferCbOut != NULL) {
		*BufferCbOut = Cb;
	}

	if (Cb > BufferCbIn) {
		return STATUS_BUFFER_OVERFLOW;
	}

	memcpy(TargetPath, DefaultPath, Cb);
	return STATUS_SUCCESS;
}

#define IMAGE_FILE_MACHINES_X86			0x01
#define IMAGE_FILE_MACHINES_AMD64		0x02
#define IMAGE_FILE_MACHINES_ARM			0x04
#define IMAGE_FILE_MACHINES_ARM64		0x08
#define IMAGE_FILE_MACHINES_ARM64EC		0x10

//
// Which architectures the code of an executable file is for. Windows 11, and
// Cubase 15 asks it when it scans for plugins. Before ARM64X there is one answer
// per file, and that is all Windows 8.1 has.
//
NTSTATUS NTAPI RtlGetImageFileMachines(
	IN	PCWSTR	FileName,
	OUT	PULONG	MachineTypeFlags)
{
	NTSTATUS Status;
	UNICODE_STRING NtName;
	OBJECT_ATTRIBUTES Attributes;
	IO_STATUS_BLOCK Io;
	HANDLE File;
	IMAGE_DOS_HEADER Dos;
	LARGE_INTEGER Offset;
	struct {
		ULONG	Signature;
		USHORT	Machine;
	} Nt;

	if (FileName == NULL || MachineTypeFlags == NULL) {
		return STATUS_INVALID_PARAMETER;
	}

	*MachineTypeFlags = 0;

	if (!RtlDosPathNameToNtPathName_U(FileName, &NtName, NULL, NULL)) {
		return STATUS_OBJECT_NAME_INVALID;
	}

	InitializeObjectAttributes(&Attributes, &NtName, OBJ_CASE_INSENSITIVE, NULL, NULL);

	Status = NtOpenFile(
		&File,
		FILE_READ_DATA | SYNCHRONIZE,
		&Attributes,
		&Io,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);

	RtlFreeUnicodeString(&NtName);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Offset.QuadPart = 0;
	Status = NtReadFile(File, NULL, NULL, NULL, &Io, &Dos, sizeof(Dos), &Offset, NULL);

	if (NT_SUCCESS(Status) && (Io.Information < sizeof(Dos) || Dos.e_magic != IMAGE_DOS_SIGNATURE)) {
		Status = STATUS_INVALID_IMAGE_FORMAT;
	}

	if (NT_SUCCESS(Status)) {
		Offset.QuadPart = Dos.e_lfanew;
		Status = NtReadFile(File, NULL, NULL, NULL, &Io, &Nt, sizeof(Nt), &Offset, NULL);

		if (NT_SUCCESS(Status) && (Io.Information < sizeof(Nt) || Nt.Signature != IMAGE_NT_SIGNATURE)) {
			Status = STATUS_INVALID_IMAGE_FORMAT;
		}
	}

	NtClose(File);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	switch (Nt.Machine) {
	case IMAGE_FILE_MACHINE_I386:	*MachineTypeFlags = IMAGE_FILE_MACHINES_X86; break;
	case IMAGE_FILE_MACHINE_AMD64:	*MachineTypeFlags = IMAGE_FILE_MACHINES_AMD64; break;
	case 0x01C0:
	case 0x01C4:					*MachineTypeFlags = IMAGE_FILE_MACHINES_ARM; break;
	case 0xAA64:					*MachineTypeFlags = IMAGE_FILE_MACHINES_ARM64; break;
	case 0xA641:					*MachineTypeFlags = IMAGE_FILE_MACHINES_ARM64EC; break;
	case 0xA64E:					*MachineTypeFlags = IMAGE_FILE_MACHINES_ARM64 | IMAGE_FILE_MACHINES_ARM64EC; break;
	default:						return STATUS_INVALID_IMAGE_FORMAT;
	}

	return STATUS_SUCCESS;
}

//
// Placeholders are the files of cloud storage which are not on the disk yet
// (OneDrive, Windows 10 1803). Windows 8.1 has none, so every mode works the
// same; the mode of the process is only kept, to be told back. Git for Windows
// (msys-2.0.dll) sets it.
//
#define PHCM_APPLICATION_DEFAULT		0
#define PHCM_EXPOSE_PLACEHOLDERS		2
#define PHCM_ERROR_INVALID_PARAMETER	(-1)

static CHAR volatile ProcessPlaceholderMode = PHCM_APPLICATION_DEFAULT;

CHAR NTAPI RtlQueryProcessPlaceholderCompatibilityMode(
	VOID)
{
	return ProcessPlaceholderMode;
}

CHAR NTAPI RtlSetProcessPlaceholderCompatibilityMode(
	IN	CHAR	Mode)
{
	if (Mode < PHCM_APPLICATION_DEFAULT || Mode > PHCM_EXPOSE_PLACEHOLDERS) {
		return PHCM_ERROR_INVALID_PARAMETER;
	}

	return _InterlockedExchange8(&ProcessPlaceholderMode, Mode);
}
