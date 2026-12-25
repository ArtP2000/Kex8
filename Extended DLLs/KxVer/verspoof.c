///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     verspoof.c
//
// Abstract:
//
//     Spoofs the version of kernel32.dll / kernelbase.dll returned by
//     GetFileVersionInfo.
//
//     Chromium (and thus Qt WebEngine) checks the OS version by calling
//     GetFileVersionInfo on kernel32. The fixed file info says the version chosen
//     for the program (KEX_WinVerSpoof), and if none was, 10.0.10240.0 (Windows 10
//     1507), which such programs need. Everything else version.dll exports is
//     forwarded by forwards.c.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxverp.h"

#define DEFAULT_MAJOR_VERSION	10
#define DEFAULT_MINOR_VERSION	0
#define DEFAULT_BUILD_NUMBER	10240

typedef BOOLEAN (NTAPI *PKEX_QUERY_SPOOFED_VERSION) (PULONG, PULONG, PULONG, PUSHORT);

//
// Returns TRUE if FileName (which may be a full path) is kernel32.dll or
// kernelbase.dll.
//
static BOOLEAN IsKernelVersionDllW(
	IN	PCWSTR	FileName)
{
	PCWSTR Base;
	PCWSTR p;

	if (FileName == NULL) {
		return FALSE;
	}

	Base = FileName;

	for (p = FileName; *p != L'\0'; ++p) {
		if (*p == L'\\' || *p == L'/') {
			Base = p + 1;
		}
	}

	return (lstrcmpiW(Base, L"kernel32.dll") == 0 ||
			lstrcmpiW(Base, L"kernelbase.dll") == 0);
}

static BOOLEAN IsKernelVersionDllA(
	IN	PCSTR	FileName)
{
	PCSTR Base;
	PCSTR p;

	if (FileName == NULL) {
		return FALSE;
	}

	Base = FileName;

	for (p = FileName; *p != '\0'; ++p) {
		if (*p == '\\' || *p == '/') {
			Base = p + 1;
		}
	}

	return (lstrcmpiA(Base, "kernel32.dll") == 0 ||
			lstrcmpiA(Base, "kernelbase.dll") == 0);
}

static VOID SpoofVersion(
	IN		ULONG	BufferCb,
	IN OUT	PVOID	VersionInfo)
{
	VERHEAD *VerHead;
	HMODULE KxDll;
	PKEX_QUERY_SPOOFED_VERSION QuerySpoofedVersion;
	ULONG Major = DEFAULT_MAJOR_VERSION;
	ULONG Minor = DEFAULT_MINOR_VERSION;
	ULONG Build = DEFAULT_BUILD_NUMBER;
	DWORD VersionMs;
	DWORD VersionLs;

	if (BufferCb < sizeof(VERHEAD)) {
		return;
	}

	VerHead = (VERHEAD *) VersionInfo;

	if (VerHead->vsf.dwSignature != VS_FFI_SIGNATURE) {
		return;
	}

	// It leaves the numbers alone if the program has no version of its own.
	KxDll = GetModuleHandleW(L"kxdll.dll");
	QuerySpoofedVersion = KxDll ? (PKEX_QUERY_SPOOFED_VERSION) GetProcAddress(KxDll, "KexQuerySpoofedVersion") : NULL;

	if (QuerySpoofedVersion != NULL) {
		QuerySpoofedVersion(&Major, &Minor, &Build, NULL);
	}

	VersionMs = (Major << 16) | Minor;
	VersionLs = Build << 16;

	VerHead->vsf.dwFileVersionMS = VersionMs;
	VerHead->vsf.dwFileVersionLS = VersionLs;
	VerHead->vsf.dwProductVersionMS = VersionMs;
	VerHead->vsf.dwProductVersionLS = VersionLs;
}

BOOL WINAPI Ext_GetFileVersionInfoW(
	IN	PCWSTR	FileName,
	IN	ULONG	Unused,
	IN	ULONG	BufferCb,
	OUT	PVOID	VersionInfo)
{
	if (!GetFileVersionInfoW(FileName, Unused, BufferCb, VersionInfo)) {
		return FALSE;
	}

	if (IsKernelVersionDllW(FileName)) {
		SpoofVersion(BufferCb, VersionInfo);
	}

	return TRUE;
}

KEX_REPLACEMENT(Ext_GetFileVersionInfoW, 16)

BOOL WINAPI Ext_GetFileVersionInfoA(
	IN	PCSTR	FileName,
	IN	ULONG	Unused,
	IN	ULONG	BufferCb,
	OUT	PVOID	VersionInfo)
{
	if (!GetFileVersionInfoA(FileName, Unused, BufferCb, VersionInfo)) {
		return FALSE;
	}

	if (IsKernelVersionDllA(FileName)) {
		SpoofVersion(BufferCb, VersionInfo);
	}

	return TRUE;
}

KEX_REPLACEMENT(Ext_GetFileVersionInfoA, 16)

BOOL WINAPI Ext_GetFileVersionInfoExW(
	IN	ULONG	Flags,
	IN	PCWSTR	FileName,
	IN	ULONG	Handle,
	IN	ULONG	BufferCb,
	OUT	PVOID	VersionInfo)
{
	if (!GetFileVersionInfoExW(Flags, FileName, Handle, BufferCb, VersionInfo)) {
		return FALSE;
	}

	if (IsKernelVersionDllW(FileName)) {
		SpoofVersion(BufferCb, VersionInfo);
	}

	return TRUE;
}

KEX_REPLACEMENT(Ext_GetFileVersionInfoExW, 20)

//
// version.lib of the Windows 8.1 SDK does not have this one, although
// version.dll exports it.
//
typedef BOOL (WINAPI *PGET_FILE_VERSION_INFO_EX_A) (ULONG, PCSTR, ULONG, ULONG, PVOID);

BOOL WINAPI Ext_GetFileVersionInfoExA(
	IN	ULONG	Flags,
	IN	PCSTR	FileName,
	IN	ULONG	Handle,
	IN	ULONG	BufferCb,
	OUT	PVOID	VersionInfo)
{
	PGET_FILE_VERSION_INFO_EX_A RealFunction;

	RealFunction = (PGET_FILE_VERSION_INFO_EX_A) GetProcAddress(
		GetModuleHandleW(L"version.dll"),
		"GetFileVersionInfoExA");

	if (RealFunction == NULL) {
		SetLastError(ERROR_PROC_NOT_FOUND);
		return FALSE;
	}

	if (!RealFunction(Flags, FileName, Handle, BufferCb, VersionInfo)) {
		return FALSE;
	}

	if (IsKernelVersionDllA(FileName)) {
		SpoofVersion(BufferCb, VersionInfo);
	}

	return TRUE;
}

KEX_REPLACEMENT(Ext_GetFileVersionInfoExA, 20)
