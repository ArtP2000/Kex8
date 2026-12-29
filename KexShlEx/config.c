///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     config.c
//
// Abstract:
//
//     Registry access and elevation for KexShlEx. Reading/writing the actual
//     IFEO values lives in Common\IfeoConfig.c (shared with the Kex8Cfg
//     helper). This file adds the "elevation dance": when the property sheet
//     runs unelevated (the normal case in Explorer), the IFEO write is
//     delegated to a scheduled task that runs the Kex8Cfg helper as SYSTEM, so
//     there is no UAC prompt. If the task is missing it falls back to a normal
//     "runas" ShellExecute (which does show a UAC prompt).
//
///////////////////////////////////////////////////////////////////////////////

#include "KexShlEx.h"
#include "IfeoConfig.h"

#include <oleauto.h>
#define COBJMACROS
#include <taskschd.h>
#include <wchar.h>

#define KEX8_REGKEY					L"SOFTWARE\\Kex8"
#define KEX8_REGVALUE_KEXDIR		L"KexDir"

#define KEX8_ELEVATION_TASK_NAME	L"Kex8 Configuration Elevation Task"

#define SAFE_RELEASE(Ptr)	do { if (Ptr) { (Ptr)->lpVtbl->Release(Ptr); (Ptr) = NULL; } } while (0)

//
// Case-insensitive prefix comparison (ASCII only).
//
STATIC BOOLEAN PathStartsWithNoCase(
	IN	PCWSTR	Path,
	IN	PCWSTR	Prefix)
{
	while (*Prefix) {
		WCHAR A = *Path++;
		WCHAR B = *Prefix++;

		if (A >= L'a' && A <= L'z') A -= L'a' - L'A';
		if (B >= L'a' && B <= L'z') B -= L'a' - L'A';

		if (A != B) {
			return FALSE;
		}
	}

	return TRUE;
}

BOOL ShlExReadKexDir(
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch)
{
	HKEY Key;
	DWORD Type;
	DWORD Size;
	LONG Status;

	if (Buffer == NULL || BufferCch == 0) {
		return FALSE;
	}

	Buffer[0] = L'\0';

	Status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, KEX8_REGKEY, 0, KEY_READ | KEY_WOW64_64KEY, &Key);

	if (Status != ERROR_SUCCESS) {
		return FALSE;
	}

	Type = 0;
	Size = BufferCch * sizeof(WCHAR);
	Status = RegQueryValueExW(Key, KEX8_REGVALUE_KEXDIR, NULL, &Type, (LPBYTE) Buffer, &Size);
	RegCloseKey(Key);

	return (Status == ERROR_SUCCESS && Type == REG_SZ && Buffer[0] != L'\0');
}

BOOL ShlExIsFileAllowed(
	IN	PCWSTR	ExeFullPath)
{
	WCHAR WindowsDir[MAX_PATH];
	WCHAR WindowsTempDir[MAX_PATH];
	WCHAR KexDir[MAX_PATH];
	DWORD Length;

	if (ExeFullPath == NULL || ExeFullPath[0] == L'\0') {
		return FALSE;
	}

	//
	// No page for Windows components. As in the Kex8 core, an exception is made
	// for %SystemRoot%\Temp (installers copy themselves there).
	//

	Length = GetWindowsDirectoryW(WindowsDir, ARRAYSIZE(WindowsDir));

	if (Length != 0 && Length + 8 < ARRAYSIZE(WindowsDir)) {
		wcscpy_s(WindowsTempDir, ARRAYSIZE(WindowsTempDir), WindowsDir);
		wcscat_s(WindowsTempDir, ARRAYSIZE(WindowsTempDir), L"\\Temp\\");
		wcscat_s(WindowsDir, ARRAYSIZE(WindowsDir), L"\\");

		if (PathStartsWithNoCase(ExeFullPath, WindowsDir) &&
			!PathStartsWithNoCase(ExeFullPath, WindowsTempDir)) {

			return FALSE;
		}
	}

	//
	// No page for Kex8's own files either.
	//

	if (ShlExReadKexDir(KexDir, ARRAYSIZE(KexDir)) && wcslen(KexDir) + 1 < ARRAYSIZE(KexDir)) {
		wcscat_s(KexDir, ARRAYSIZE(KexDir), L"\\");

		if (PathStartsWithNoCase(ExeFullPath, KexDir)) {
			return FALSE;
		}
	}

	return TRUE;
}

//
// Assemble the command line for the Kex8Cfg helper.
//
STATIC BOOL AssembleHelperCommandLine(
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch,
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	BOOL	DisableForChild,
	IN	BOOL	EnableD3D12,
	IN	BOOL	EnableVulkanSync2,
	IN	BOOL	EnableVkd3d)
{
	// This runs inside Explorer, where swprintf_s would end the process.
	return (_snwprintf_s(Buffer, BufferCch, _TRUNCATE,
			L"/EXE:\"%s\" /ENABLE:%u /VERBOSE:%u /DWMODE:%s /WINVER:%ld /NOCHILD:%u /D3D12:%u /VULKANSYNC2:%u /VKD3D:%u",
			FullPath, Enabled ? 1u : 0u, Verbose ? 1u : 0u, DWriteMode, WinVerSpoof, DisableForChild ? 1u : 0u,
			EnableD3D12 ? 1u : 0u, EnableVulkanSync2 ? 1u : 0u, EnableVkd3d ? 1u : 0u) > 0);
}

//
// Run the "Kex8 Configuration Elevation Task" scheduled task, passing the
// helper command line as $(Arg0). Returns TRUE if the task was started (not a
// guarantee that the write succeeded - like VxKex).
//
STATIC BOOL ShlExInvokeElevationTask(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	BOOL	DisableForChild,
	IN	BOOL	EnableD3D12,
	IN	BOOL	EnableVulkanSync2,
	IN	BOOL	EnableVkd3d)
{
	HRESULT Result;
	WCHAR Args[1024];
	BSTR Argument;
	VARIANT VariantNull;
	VARIANT VariantArgs;
	SAFEARRAYBOUND Bounds;
	LPSAFEARRAY ArgsArray;
	LONG Zero;
	ITaskService *TaskService;
	ITaskFolder *TaskFolder;
	IRegisteredTask *Task;
	BOOL Success;

	Success = FALSE;
	ArgsArray = NULL;
	TaskService = NULL;
	TaskFolder = NULL;
	Task = NULL;
	Zero = 0;

	ZeroMemory(&VariantNull, sizeof(VariantNull));
	ZeroMemory(&VariantArgs, sizeof(VariantArgs));

	if (!AssembleHelperCommandLine(Args, ARRAYSIZE(Args), FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d)) {
		return FALSE;
	}

	Result = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

	if (FAILED(Result)) {
		return FALSE;
	}

	Result = CoCreateInstance(
		&CLSID_TaskScheduler,
		NULL,
		CLSCTX_INPROC_SERVER,
		&IID_ITaskService,
		(void **) &TaskService);

	if (SUCCEEDED(Result)) {
		Result = ITaskService_Connect(TaskService, VariantNull, VariantNull, VariantNull, VariantNull);

		if (SUCCEEDED(Result)) {
			Result = ITaskService_GetFolder(TaskService, L"\\", &TaskFolder);

			if (SUCCEEDED(Result)) {
				Result = ITaskFolder_GetTask(TaskFolder, KEX8_ELEVATION_TASK_NAME, &Task);

				if (SUCCEEDED(Result)) {
					Bounds.cElements = 1;
					Bounds.lLbound = 0;

					ArgsArray = SafeArrayCreate(VT_BSTR, 1, &Bounds);

					Argument = SysAllocString(Args);

					if (ArgsArray != NULL && Argument != NULL) {
						// The array keeps a copy of the string.
						if (SUCCEEDED(SafeArrayPutElement(ArgsArray, &Zero, Argument))) {
							VariantArgs.vt = VT_ARRAY | VT_BSTR;
							VariantArgs.parray = ArgsArray;

							Result = IRegisteredTask_Run(Task, VariantArgs, NULL);
							Success = SUCCEEDED(Result);
						}
					}

					SysFreeString(Argument);
				}
			}
		}
	}

	if (ArgsArray != NULL) {
		SafeArrayDestroy(ArgsArray);
	}

	SAFE_RELEASE(Task);
	SAFE_RELEASE(TaskFolder);
	SAFE_RELEASE(TaskService);

	CoUninitialize();

	return Success;
}

//
// Fallback: run Kex8Cfg.exe elevated via ShellExecute "runas" (shows a UAC
// prompt).
//
STATIC BOOL ShlExElevatedShellExecute(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	BOOL	DisableForChild,
	IN	BOOL	EnableD3D12,
	IN	BOOL	EnableVulkanSync2,
	IN	BOOL	EnableVkd3d)
{
	WCHAR KexDir[MAX_PATH];
	WCHAR ExePath[MAX_PATH];
	WCHAR Args[1024];
	HINSTANCE Result;

	if (!ShlExReadKexDir(KexDir, ARRAYSIZE(KexDir))) {
		return FALSE;
	}

	if (_snwprintf_s(ExePath, ARRAYSIZE(ExePath), _TRUNCATE, L"%s\\Kex8Cfg.exe", KexDir) < 0) {
		return FALSE;
	}

	if (!AssembleHelperCommandLine(Args, ARRAYSIZE(Args), FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d)) {
		return FALSE;
	}

	Result = ShellExecuteW(NULL, L"runas", ExePath, Args, NULL, SW_HIDE);

	return ((INT_PTR) Result > 32);
}

//
// Apply the enabled state. Writes directly when possible, otherwise delegates
// to the elevated helper.
//
BOOL ShlExApplyEnabledState(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	BOOL	DisableForChild,
	IN	BOOL	EnableD3D12,
	IN	BOOL	EnableVulkanSync2,
	IN	BOOL	EnableVkd3d)
{
	BOOL Success;

	if (!IfeoElevationRequired()) {
		return IfeoApplyToFile(FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild ? 1 : 0,
			EnableD3D12 ? 1 : 0, EnableVulkanSync2 ? 1 : 0, EnableVkd3d ? 1 : 0);
	}

	Success = ShlExInvokeElevationTask(FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d);

	if (!Success) {
		Success = ShlExElevatedShellExecute(FullPath, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d);
	}

	return Success;
}

//
// Older versions of Kex8 used the name "KexShlEx Property Page". VxKex uses that
// name too, so the key is only ours if it holds our CLSID.
//
static VOID RemoveOwnOldHandler(
	IN	PCWSTR	FileType)
{
	WCHAR KeyName[MAX_PATH];
	WCHAR Value[64];
	DWORD Size;

	swprintf_s(KeyName, ARRAYSIZE(KeyName), L"%s\\shellex\\PropertySheetHandlers\\KexShlEx Property Page", FileType);
	Size = sizeof(Value);

	if (RegGetValueW(HKEY_CLASSES_ROOT, KeyName, NULL, RRF_RT_REG_SZ, NULL, Value, &Size) == ERROR_SUCCESS &&
		_wcsicmp(Value, CLSID_KEXSHLEX_STR) == 0) {

		RegDeleteTreeW(HKEY_CLASSES_ROOT, KeyName);
	}
}

//
// Register the property sheet handler for a file type (DllRegisterServer).
//
STATIC BOOL RegisterHandler(
	IN	PCWSTR	FileType)
{
	WCHAR KeyName[MAX_PATH];
	HKEY Key;

	RemoveOwnOldHandler(FileType);

	swprintf_s(KeyName, ARRAYSIZE(KeyName), L"%s\\shellex\\PropertySheetHandlers\\Kex8 Property Page", FileType);

	if (RegCreateKeyExW(HKEY_CLASSES_ROOT, KeyName, 0, NULL, 0, KEY_WRITE, NULL, &Key, NULL) != ERROR_SUCCESS) {
		return FALSE;
	}

	RegSetValueExW(Key, NULL, 0, REG_SZ, (const BYTE *) CLSID_KEXSHLEX_STR, (DWORD) sizeof(CLSID_KEXSHLEX_STR));
	RegCloseKey(Key);
	return TRUE;
}

HRESULT ShlExRegisterServer(
	VOID)
{
	WCHAR DllPath[MAX_PATH];
	WCHAR KeyName[MAX_PATH];
	HKEY Key;

	if (!GetModuleFileNameW(g_hModule, DllPath, ARRAYSIZE(DllPath))) {
		return HRESULT_FROM_WIN32(GetLastError());
	}

	swprintf_s(KeyName, ARRAYSIZE(KeyName), L"CLSID\\%s\\InProcServer32", CLSID_KEXSHLEX_STR);

	if (RegCreateKeyExW(HKEY_CLASSES_ROOT, KeyName, 0, NULL, 0, KEY_WRITE, NULL, &Key, NULL) != ERROR_SUCCESS) {
		return E_FAIL;
	}

	RegSetValueExW(Key, NULL, 0, REG_SZ, (const BYTE *) DllPath, (DWORD) ((wcslen(DllPath) + 1) * sizeof(WCHAR)));
	RegSetValueExW(Key, L"ThreadingModel", 0, REG_SZ, (const BYTE *) L"Apartment", (DWORD) sizeof(L"Apartment"));
	RegCloseKey(Key);

	RegisterHandler(L"exefile");
	RegisterHandler(L"lnkfile");
	RegisterHandler(L"Msi.Package");

	return S_OK;
}

HRESULT ShlExUnregisterServer(
	VOID)
{
	WCHAR KeyName[MAX_PATH];

	swprintf_s(KeyName, ARRAYSIZE(KeyName), L"CLSID\\%s", CLSID_KEXSHLEX_STR);
	RegDeleteTreeW(HKEY_CLASSES_ROOT, KeyName);

	RegDeleteTreeW(HKEY_CLASSES_ROOT, L"exefile\\shellex\\PropertySheetHandlers\\Kex8 Property Page");
	RegDeleteTreeW(HKEY_CLASSES_ROOT, L"lnkfile\\shellex\\PropertySheetHandlers\\Kex8 Property Page");
	RegDeleteTreeW(HKEY_CLASSES_ROOT, L"Msi.Package\\shellex\\PropertySheetHandlers\\Kex8 Property Page");
	RemoveOwnOldHandler(L"exefile");
	RemoveOwnOldHandler(L"lnkfile");
	RemoveOwnOldHandler(L"Msi.Package");

	return S_OK;
}
