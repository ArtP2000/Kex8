///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     misc.c
//
// Abstract:
//
//     Small functions of later versions of Windows, ported from VxKex NEXT by
//     YuZhouRen86, which continues VxKex by vxiiduu.
//     Most answer the way Windows does for an ordinary desktop program.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

NTSYSAPI_K8 NTSTATUS NTAPI NtQueryInformationToken(
	IN	HANDLE					TokenHandle,
	IN	TOKEN_INFORMATION_CLASS	TokenInformationClass,
	OUT	PVOID					TokenInformation,
	IN	ULONG					TokenInformationLength,
	OUT	PULONG					ReturnLength);

NTSYSAPI_K8 BOOLEAN NTAPI RtlEqualSid(
	IN	PSID	Sid1,
	IN	PSID	Sid2);

// The current process token pseudo-handle is available on Windows 8.1.
#define KEX_CURRENT_PROCESS_TOKEN	((HANDLE) (LONG_PTR) -4)

STATIC BOOL KxBaseQueryLocalSystem(OUT PBOOLEAN IsLocalSystem)
{
	STATIC CONST SID LocalSystemSid = {
		SID_REVISION, 1, SECURITY_NT_AUTHORITY, {SECURITY_LOCAL_SYSTEM_RID}
	};
	union {
		TOKEN_USER User;
		UCHAR Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
	} TokenInfo;
	ULONG Length;
	NTSTATUS Status;

	Status = NtQueryInformationToken(KEX_CURRENT_PROCESS_TOKEN, TokenUser,
		&TokenInfo, sizeof(TokenInfo), &Length);
	if (!NT_SUCCESS(Status)) {
		KxBaseSetLastNTError(Status);
		return FALSE;
	}

	*IsLocalSystem = RtlEqualSid(TokenInfo.User.User.Sid, (PSID) &LocalSystemSid);
	return TRUE;
}

// Like GetTempPath2, this resolves a path without creating the directory.
STATIC ULONG KxBaseGetSystemTempPath(OUT WCHAR Path[MAX_PATH + 1])
{
	STATIC CONST WCHAR DefaultSuffix[] = L"\\SystemTemp";
	WCHAR Input[MAX_PATH + 1];
	ULONG Length;

	SetLastError(ERROR_SUCCESS);
	Length = GetEnvironmentVariableW(L"SystemTemp", Input, ARRAYSIZE(Input));
	if (Length == 0) {
		ULONG Error = GetLastError();
		if (Error != ERROR_SUCCESS && Error != ERROR_ENVVAR_NOT_FOUND) {
			return 0;
		}

		SetLastError(ERROR_SUCCESS);
		Length = GetSystemWindowsDirectoryW(Input, ARRAYSIZE(Input));
		if (Length == 0) {
			return 0;
		}
		if (Length >= ARRAYSIZE(Input)) {
			SetLastError(ERROR_FILENAME_EXCED_RANGE);
			return 0;
		}
		if (Input[Length - 1] == L'\\') {
			--Length;
		}
		if (Length + ARRAYSIZE(DefaultSuffix) > ARRAYSIZE(Input)) {
			SetLastError(ERROR_FILENAME_EXCED_RANGE);
			return 0;
		}
		RtlCopyMemory(Input + Length, DefaultSuffix, sizeof(DefaultSuffix));
	} else if (Length >= ARRAYSIZE(Input)) {
		SetLastError(ERROR_FILENAME_EXCED_RANGE);
		return 0;
	}

	Length = GetFullPathNameW(Input, MAX_PATH + 1, Path, NULL);
	if (Length == 0) {
		return 0;
	}
	if (Length > MAX_PATH || (Length == MAX_PATH && Path[Length - 1] != L'\\')) {
		SetLastError(ERROR_FILENAME_EXCED_RANGE);
		return 0;
	}
	if (Path[Length - 1] != L'\\') {
		Path[Length++] = L'\\';
		Path[Length] = L'\0';
	}
	return Length;
}

ULONG WINAPI GetTempPath2A(
	IN	ULONG	BufferCch,
	OUT	PSTR	Buffer)
{
	BOOLEAN IsLocalSystem;
	WCHAR Path[MAX_PATH + 1];
	UINT CodePage;
	int Required;

	if (!KxBaseQueryLocalSystem(&IsLocalSystem)) {
		return 0;
	}
	if (!IsLocalSystem) {
		return GetTempPathA(BufferCch, Buffer);
	}
	if (KxBaseGetSystemTempPath(Path) == 0) {
		return 0;
	}

	CodePage = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
	Required = WideCharToMultiByte(CodePage, 0, Path, -1, NULL, 0, NULL, NULL);
	if (Required == 0) {
		return 0;
	}
	if (BufferCch < (ULONG) Required) {
		return (ULONG) Required;
	}
	if (Buffer == NULL) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return 0;
	}
	if (!WideCharToMultiByte(CodePage, 0, Path, -1, Buffer, Required, NULL, NULL)) {
		return 0;
	}
	return (ULONG) Required - 1;
}

ULONG WINAPI GetTempPath2W(
	IN	ULONG	BufferCch,
	OUT	PWSTR	Buffer)
{
	BOOLEAN IsLocalSystem;
	WCHAR Path[MAX_PATH + 1];
	ULONG Length;

	if (!KxBaseQueryLocalSystem(&IsLocalSystem)) {
		return 0;
	}
	if (!IsLocalSystem) {
		return GetTempPathW(BufferCch, Buffer);
	}
	Length = KxBaseGetSystemTempPath(Path);
	if (Length == 0) {
		return 0;
	}
	if (BufferCch <= Length) {
		return Length + 1;
	}
	if (Buffer == NULL) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return 0;
	}
	RtlCopyMemory(Buffer, Path, (Length + 1) * sizeof(WCHAR));
	return Length;
}

// AppPolicyProcessTerminationMethod_ExitProcess
LONG WINAPI AppPolicyGetProcessTerminationMethod(
	IN	HANDLE	ProcessToken,
	OUT	PULONG	Policy)
{
	if (ProcessToken == NULL || Policy == NULL) {
		return ERROR_INVALID_PARAMETER;
	}

	*Policy = 0;
	return ERROR_SUCCESS;
}

// AppPolicyWindowingModel_ClassicDesktop
LONG WINAPI AppPolicyGetWindowingModel(
	IN	HANDLE	ProcessToken,
	OUT	PULONG	WindowingModel)
{
	if (ProcessToken == NULL || WindowingModel == NULL) {
		return ERROR_INVALID_PARAMETER;
	}

	*WindowingModel = 2;
	return ERROR_SUCCESS;
}

// AppPolicyThreadInitializationType_None
LONG WINAPI AppPolicyGetThreadInitializationType(
	IN	HANDLE	ProcessToken,
	OUT	PULONG	InitializationType)
{
	if (ProcessToken == NULL || InitializationType == NULL) {
		return ERROR_INVALID_PARAMETER;
	}

	*InitializationType = 0;
	return ERROR_SUCCESS;
}

//
// Whether this Windows has an API set (Windows 10). The schema of Windows 8.1
// answers; an API set which Kex8 serves in its place is not counted, so that a
// program which asks takes the way which works on Windows 8.1 by itself.
//
typedef NTSTATUS (NTAPI *PAPISET_QUERY_APISET_PRESENCE) (
	IN	PCUNICODE_STRING	Namespace,
	OUT	PBOOLEAN			Present);

BOOL WINAPI IsApiSetImplemented(
	IN	PCSTR	Contract)
{
	STATIC PAPISET_QUERY_APISET_PRESENCE QueryPresence = NULL;
	WCHAR Buffer[128];
	UNICODE_STRING Name;
	BOOLEAN Present;
	ULONG Index;

	if (Contract == NULL) {
		return FALSE;
	}

	if (QueryPresence == NULL) {
		QueryPresence = (PAPISET_QUERY_APISET_PRESENCE) GetProcAddress(
			GetModuleHandleW(L"ntdll.dll"), "ApiSetQueryApiSetPresence");

		if (QueryPresence == NULL) {
			return FALSE;
		}
	}

	// Names of API sets are plain ASCII.
	for (Index = 0; Contract[Index] != '\0'; ++Index) {
		if (Index == ARRAYSIZE(Buffer) || (UCHAR) Contract[Index] >= 0x80) {
			return FALSE;
		}

		Buffer[Index] = (WCHAR) Contract[Index];
	}

	Name.Buffer = Buffer;
	Name.Length = (USHORT) (Index * sizeof(WCHAR));
	Name.MaximumLength = Name.Length;
	Present = FALSE;

	return NT_SUCCESS(QueryPresence(&Name, &Present)) && Present;
}

//
// Whether user-mode CET (shadow stacks, Windows 10 2004) can be used. Windows 8.1
// has no such thing, for any environment.
//
BOOL WINAPI IsUserCetAvailableInEnvironment(
	IN	ULONG	UserCetEnvironment)
{
	UNREFERENCED_PARAMETER(UserCetEnvironment);
	return FALSE;
}

BOOL WINAPI IsEnclaveTypeSupported(
	IN	ULONG	EnclaveType)
{
	UNREFERENCED_PARAMETER(EnclaveType);

	SetLastError(ERROR_NOT_SUPPORTED);
	return FALSE;
}

//
// The state of a desktop program does not change, so nothing is ever delivered.
//
ULONG WINAPI RegisterAppStateChangeNotification(
	IN	PVOID	Routine,
	IN	PVOID	Context OPTIONAL,
	OUT	PVOID	*Registration)
{
	UNREFERENCED_PARAMETER(Routine);
	UNREFERENCED_PARAMETER(Context);

	*Registration = (PVOID) (ULONG_PTR) 0x81918198;
	return ERROR_SUCCESS;
}

VOID WINAPI UnregisterAppStateChangeNotification(
	IN	PVOID	Registration)
{
	UNREFERENCED_PARAMETER(Registration);
}

BOOL WINAPI GetFileInformationByName(
	IN	PCWSTR	FileName,
	IN	ULONG	FileInformationClass,
	OUT	PVOID	FileInformationBuffer,
	IN	ULONG	BufferCb)
{
	UNREFERENCED_PARAMETER(FileName);
	UNREFERENCED_PARAMETER(FileInformationClass);
	UNREFERENCED_PARAMETER(FileInformationBuffer);
	UNREFERENCED_PARAMETER(BufferCb);

	SetLastError(ERROR_NOT_SUPPORTED);
	return FALSE;
}

//
// Only for d12o7.dll, whose import of VerifyVersionInfoW KxDll renames to this. D3D12
// On 7 refuses to run on anything newer than Windows 7, and that is the one thing it
// asks for with a version of at least 6.2.
//
BOOL WINAPI KxD12VerifyVersion(
	IN OUT	POSVERSIONINFOEXW	VersionInformation,
	IN		DWORD				TypeMask,
	IN		DWORDLONG			ConditionMask)
{
	if ((TypeMask & VER_MINORVERSION) &&
		VersionInformation->dwMajorVersion == 6 &&
		VersionInformation->dwMinorVersion >= 2) {

		SetLastError(ERROR_OLD_WIN_VERSION);
		return FALSE;
	}

	return VerifyVersionInfoW(VersionInformation, TypeMask, ConditionMask);
}

//
// Functions of advapi32 which kernelbase of Windows 10 has as well, and programs
// import from api-ms-win-core-registry-l1-1-1, which goes to KxBase. Kernelbase of
// Windows 8.1 does not have them.
//
#pragma comment(linker, "/export:RegSetKeyValueA=advapi32.RegSetKeyValueA")
#pragma comment(linker, "/export:RegSetKeyValueW=advapi32.RegSetKeyValueW")
#pragma comment(linker, "/export:RegDeleteKeyValueA=advapi32.RegDeleteKeyValueA")
#pragma comment(linker, "/export:RegDeleteKeyValueW=advapi32.RegDeleteKeyValueW")
