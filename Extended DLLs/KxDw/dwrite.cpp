//
// KxDw: DWriteCreateFactory that hands each caller one DirectWrite implementation.
//
// Native DirectWrite (Windows 8.1) and DWriteCore objects cannot be mixed: native Direct2D
// and DirectWrite only accept their own font faces. So each request is routed:
//   - callers inside the Windows directory (d2d1.dll, dcomp.dll, ...) always get native;
//   - DWRITE_FACTORY_TYPE_ISOLATED2 goes to DWriteCore.dll next to this DLL, falling back
//     to native if it is missing or fails;
//   - everything else goes to the native DWrite.dll, including the factory interfaces which
//     Windows 8.1 does not have. A DWriteCore object would fail in native Direct2D, so a
//     program that needs them has to be switched to the "core" mode.
//
// Settings:
//   HKLM\...\Image File Execution Options\<program.exe>
//     KEX_DWriteMode   REG_SZ   "auto", "native" or "core" (per program; set by the
//                               Kex8 shell extension). Defaults to "auto".
//   HKCU\SOFTWARE\Kex8\KxDw
//     Log              REG_DWORD  1 = write every decision to the Kex8 log of the program
//
// KxDw.dll imports the real DWrite.dll directly: KxDll.dll never rewrites the imports of
// its own extended DLLs, so DWriteCreateFactory keeps resolving to the real DWrite.dll.
//

#include <Windows.h>
#include <unknwn.h>
#include <intrin.h>
#include "../../Common Headers/KexApi.h"

extern "C" __declspec(dllimport) HRESULT WINAPI DWriteCreateFactory(int FactoryType, REFIID riid, IUnknown** Factory);

typedef HRESULT (WINAPI* PFN_DWriteCoreCreateFactory)(int FactoryType, REFIID riid, IUnknown** Factory);

#define DWRITE_FACTORY_TYPE_SHARED		0
#define DWRITE_FACTORY_TYPE_ISOLATED2	2				// DWriteCore only
#define SETTINGS_KEY					L"SOFTWARE\\Kex8\\KxDw"
#define IFEO_KEY_PREFIX					L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options\\"

struct FACTORY_IID {
	GUID		Iid;
	const char*	Name;
};

static constexpr FACTORY_IID FactoryIids[] = {
	{ { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } }, "IUnknown" },
	{ { 0xB859EE5A, 0xD838, 0x4B5B, { 0xA2, 0xE8, 0x1A, 0xDC, 0x7D, 0x93, 0xDB, 0x48 } }, "IDWriteFactory" },
	{ { 0x30572F99, 0xDAC6, 0x41DB, { 0xA1, 0x6E, 0x04, 0x86, 0x30, 0x7E, 0x60, 0x6A } }, "IDWriteFactory1" },
	{ { 0x0439FC60, 0xCA44, 0x4994, { 0x8D, 0xEE, 0x3A, 0x9A, 0xF7, 0xB7, 0x32, 0xEC } }, "IDWriteFactory2" },
	{ { 0x9A1B41C3, 0xD3BB, 0x466A, { 0x87, 0xFC, 0xFE, 0x67, 0x55, 0x6A, 0x3B, 0x65 } }, "IDWriteFactory3" },
	{ { 0x4B0B5BD3, 0x0797, 0x4549, { 0x8A, 0xC5, 0xFE, 0x91, 0x5C, 0xC5, 0x38, 0x56 } }, "IDWriteFactory4" },
	{ { 0x958DB99A, 0xBE2A, 0x4F09, { 0xAF, 0x7D, 0x65, 0x18, 0x98, 0x03, 0xD1, 0xD3 } }, "IDWriteFactory5" },
	{ { 0xF3744D80, 0x21F7, 0x42EB, { 0xB3, 0x5D, 0x99, 0x5B, 0xC7, 0x2F, 0xC2, 0x23 } }, "IDWriteFactory6" },
	{ { 0x35D0E0B3, 0x9076, 0x4D2E, { 0xA0, 0x16, 0xA9, 0x1B, 0x56, 0x8A, 0x06, 0xB4 } }, "IDWriteFactory7" },
	{ { 0xEE0A7FB5, 0xDEF4, 0x4C23, { 0xA4, 0x54, 0xC9, 0xC7, 0xDC, 0x87, 0x83, 0x98 } }, "IDWriteFactory8" },
};

// Windows 8.1 has everything in FactoryIids up to IDWriteFactory2.
#define FIRST_FACTORY_ABOVE_8_1	4

enum MODE { MODE_AUTO, MODE_NATIVE, MODE_CORE };
static const char* const ModeNames[] = { "auto", "native", "core" };

static HINSTANCE Instance;

static PFN_DWriteCoreCreateFactory CoreCreateFactory;
static INIT_ONCE CoreOnce = INIT_ONCE_STATIC_INIT;

static struct {
	BOOL	Log;
	MODE	Mode;
	WCHAR	WindowsDir[MAX_PATH];	// with a trailing backslash
	UINT	WindowsDirLength;
	WCHAR	ExeName[MAX_PATH];
} Settings;
static INIT_ONCE SettingsOnce = INIT_ONCE_STATIC_INIT;

//
// DWriteCore.dll: next to this DLL, else the normal search order
//

static BOOL CALLBACK LoadCore(PINIT_ONCE Once, PVOID Parameter, PVOID* Context)
{
	WCHAR Path[MAX_PATH + 16];
	DWORD Length = GetModuleFileNameW(Instance, Path, MAX_PATH);
	HMODULE Core = NULL;

	while (Length && Path[Length - 1] != L'\\')
		Length--;

	if (Length && Length < MAX_PATH) {
		lstrcpyW(Path + Length, L"DWriteCore.dll");
		Core = LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
	}

	if (!Core)
		Core = LoadLibraryW(L"DWriteCore.dll");

	if (Core)
		CoreCreateFactory = (PFN_DWriteCoreCreateFactory)GetProcAddress(Core, "DWriteCoreCreateFactory");

	return TRUE;
}

static HRESULT CreateCoreFactory(int FactoryType, REFIID riid, IUnknown** Factory)
{
	InitOnceExecuteOnce(&CoreOnce, LoadCore, NULL, NULL);
	return CoreCreateFactory ? CoreCreateFactory(FactoryType, riid, Factory) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
}

//
// Settings
//

// Reads an option from the IFEO key which the loader chose for this process: the one of
// its full path if it has one, otherwise the one of its name.
static BOOL ReadLoaderOption(PCWSTR ImagePath, PCWSTR Name, PWSTR Buffer, ULONG BufferSize)
{
	struct COUNTED_STRING { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
	typedef LONG (NTAPI* PFN_Open)(COUNTED_STRING*, BOOLEAN, PHANDLE);
	typedef LONG (NTAPI* PFN_Query)(HANDLE, PCWSTR, ULONG, PVOID, ULONG, PULONG);

	HMODULE Ntdll = GetModuleHandleW(L"ntdll.dll");
	PFN_Open Open = (PFN_Open) GetProcAddress(Ntdll, "LdrOpenImageFileOptionsKey");
	PFN_Query Query = (PFN_Query) GetProcAddress(Ntdll, "LdrQueryImageFileKeyOption");
	COUNTED_STRING Path;
	HANDLE Key;
	BOOL Found;

	if (Open == NULL || Query == NULL)
		return FALSE;

	Path.Buffer = (PWSTR) ImagePath;
	Path.Length = (USHORT) (lstrlenW(ImagePath) * sizeof(WCHAR));
	Path.MaximumLength = Path.Length + sizeof(WCHAR);

	if (Open(&Path, FALSE, &Key) < 0)
		return FALSE;

	Found = Query(Key, Name, REG_SZ, Buffer, BufferSize, NULL) >= 0;
	CloseHandle(Key);
	return Found;
}

static BOOL CALLBACK LoadSettings(PINIT_ONCE Once, PVOID Parameter, PVOID* Context)
{
	WCHAR Exe[MAX_PATH];
	const WCHAR* Name = Exe;
	WCHAR Mode[16];
	WCHAR IfeoKey[ARRAYSIZE(IFEO_KEY_PREFIX) + MAX_PATH];
	DWORD ModeSize;
	DWORD Log = 0, LogSize = sizeof(Log);
	UINT Length;
	HKEY Key;

	Length = GetSystemWindowsDirectoryW(Settings.WindowsDir, MAX_PATH - 1);
	if (Length && Length < MAX_PATH - 1) {
		if (Settings.WindowsDir[Length - 1] != L'\\')
			Settings.WindowsDir[Length++] = L'\\';
		Settings.WindowsDir[Length] = 0;
		Settings.WindowsDirLength = Length;
	}

	if (!GetModuleFileNameW(NULL, Exe, MAX_PATH))
		lstrcpyW(Exe, L"?");
	for (const WCHAR* p = Exe; *p; p++)
		if (*p == L'\\') Name = p + 1;
	lstrcpynW(Settings.ExeName, Name, MAX_PATH);

	// The DirectWrite mode is per-program: it is read from the IFEO key that
	// the Kex8 shell extension writes (KEX_DWriteMode). Defaults to "auto".
	Settings.Mode = MODE_AUTO;
	lstrcpyW(IfeoKey, IFEO_KEY_PREFIX);
	lstrcatW(IfeoKey, Name);

	Mode[0] = 0;
	ModeSize = sizeof(Mode);

	// KxDll knows the mode also when it was inherited from the parent process.
	{
		typedef ULONG (NTAPI *PQUERY_DWRITE_MODE)(VOID);
		HMODULE KxDll = GetModuleHandleW(L"kxdll.dll");
		PQUERY_DWRITE_MODE Query = KxDll ? (PQUERY_DWRITE_MODE) GetProcAddress(KxDll, "KexQueryDWriteMode") : nullptr;
		ULONG Inherited = Query ? Query() : 0;

		if (Inherited == 2) lstrcpyW(Mode, L"native");
		else if (Inherited == 3) lstrcpyW(Mode, L"core");
		else if (Inherited == 1) lstrcpyW(Mode, L"auto");
	}

	if (Mode[0] != 0 ||
		ReadLoaderOption(Exe, L"KEX_DWriteMode", Mode, sizeof(Mode)) ||
		RegGetValueW(HKEY_LOCAL_MACHINE, IfeoKey, L"KEX_DWriteMode",
			RRF_RT_REG_SZ, NULL, Mode, &ModeSize) == ERROR_SUCCESS) {

		if (!lstrcmpiW(Mode, L"native"))
			Settings.Mode = MODE_NATIVE;
		else if (!lstrcmpiW(Mode, L"core"))
			Settings.Mode = MODE_CORE;
	}

	// The Log flag stays global (HKCU\SOFTWARE\Kex8\KxDw).
	if (RegOpenKeyExW(HKEY_CURRENT_USER, SETTINGS_KEY, 0, KEY_QUERY_VALUE, &Key) == ERROR_SUCCESS) {
		if (RegGetValueW(Key, NULL, L"Log", RRF_RT_REG_DWORD, NULL, &Log, &LogSize) == ERROR_SUCCESS)
			Settings.Log = Log != 0;

		RegCloseKey(Key);
	}

	return TRUE;
}

// Fills the caller's module file name; TRUE if it lives in the Windows directory
static BOOL IsSystemCaller(void* ReturnAddress, WCHAR* Name, DWORD NameLength)
{
	WCHAR Path[MAX_PATH];
	HMODULE Module = NULL;
	const WCHAR* File = Path;

	lstrcpyW(Name, L"?");

	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)ReturnAddress, &Module) ||
		!GetModuleFileNameW(Module, Path, MAX_PATH))
		return FALSE;

	for (const WCHAR* p = Path; *p; p++)
		if (*p == L'\\') File = p + 1;
	lstrcpynW(Name, File, NameLength);

	return Settings.WindowsDirLength && (UINT)lstrlenW(Path) > Settings.WindowsDirLength &&
		CompareStringOrdinal(Path, Settings.WindowsDirLength, Settings.WindowsDir, Settings.WindowsDirLength, TRUE) == CSTR_EQUAL;
}

//
// Log: one line per factory request
//

static void Log(int FactoryType, REFIID riid, const FACTORY_IID* Known, const WCHAR* Caller, const char* Reason, const char* Target, HRESULT Result)
{
	if (Known) {
		KexLogEvent(L"KxDw", L"caller=%ws type=%d %hs [%hs] -> %hs hr=0x%08lX",
			Caller, FactoryType, Known->Name, Reason, Target, (ULONG)Result);
	}
	else {
		KexLogEvent(L"KxDw", L"caller=%ws type=%d {%08lX-%04hX-%04hX-%02X%02X-%02X%02X%02X%02X%02X%02X} [%hs] -> %hs hr=0x%08lX",
			Caller, FactoryType, riid.Data1, riid.Data2, riid.Data3,
			riid.Data4[0], riid.Data4[1], riid.Data4[2], riid.Data4[3],
			riid.Data4[4], riid.Data4[5], riid.Data4[6], riid.Data4[7],
			Reason, Target, (ULONG)Result);
	}
}

//
// A program can start with the DirectWrite of Windows 8.1 and ask for a newer
// factory later, with QueryInterface. The native factory has no answer for that,
// so DWriteCore gives one. Every native factory shares this vtable.
//

typedef HRESULT (STDMETHODCALLTYPE* PFN_QUERY_INTERFACE)(IUnknown* This, REFIID riid, void** Object);

static PFN_QUERY_INTERFACE NativeFactoryQueryInterface;
static INIT_ONCE FactoryHookOnce = INIT_ONCE_STATIC_INIT;

static BOOL IsFactoryAbove81(REFIID riid)
{
	for (UINT i = FIRST_FACTORY_ABOVE_8_1; i < ARRAYSIZE(FactoryIids); i++) {
		if (IsEqualGUID(riid, FactoryIids[i].Iid))
			return TRUE;
	}

	return FALSE;
}

static HRESULT STDMETHODCALLTYPE FactoryQueryInterface(IUnknown* This, REFIID riid, void** Object)
{
	WCHAR Caller[MAX_PATH];
	HRESULT Result = NativeFactoryQueryInterface(This, riid, Object);

	if (Result == E_NOINTERFACE && IsFactoryAbove81(riid) && !IsSystemCaller(_ReturnAddress(), Caller, MAX_PATH)) {
		HRESULT CoreResult = CreateCoreFactory(DWRITE_FACTORY_TYPE_SHARED, riid, (IUnknown**)Object);

		if (SUCCEEDED(CoreResult))
			return CoreResult;

		*Object = NULL;
	}

	return Result;
}

static BOOL CALLBACK HookFactoryQueryInterface(PINIT_ONCE Once, PVOID Factory, PVOID* Context)
{
	void** Vtable = *(void***)Factory;
	HMODULE ThisModule;
	DWORD OldProtect;

	// The vtable belongs to DWrite.dll, which can outlive this DLL.
	if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
						   (LPCWSTR)HookFactoryQueryInterface, &ThisModule) &&
		VirtualProtect(&Vtable[0], sizeof(void*), PAGE_READWRITE, &OldProtect)) {

		NativeFactoryQueryInterface = (PFN_QUERY_INTERFACE)Vtable[0];
		Vtable[0] = (void*)FactoryQueryInterface;
		VirtualProtect(&Vtable[0], sizeof(void*), OldProtect, &OldProtect);
	}

	return TRUE;
}

//
// Exports
//

extern "C" {

BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD Reason, LPVOID Reserved)
{
	if (Reason == DLL_PROCESS_ATTACH) {
		Instance = hInstance;
		DisableThreadLibraryCalls(hInstance);
	}

	return TRUE;
}

HRESULT WINAPI Dwrtex_CreateFactory(int FactoryType, REFIID riid, IUnknown** Factory)
{
	WCHAR Caller[MAX_PATH];
	const FACTORY_IID* Known = NULL;
	const char* Reason;
	const char* Target;
	BOOL System, Core;
	HRESULT Result;
	UINT i;

	InitOnceExecuteOnce(&SettingsOnce, LoadSettings, NULL, NULL);

	for (i = 0; i < ARRAYSIZE(FactoryIids); i++) {
		if (IsEqualGUID(riid, FactoryIids[i].Iid)) {
			Known = &FactoryIids[i];
			break;
		}
	}

	// Which implementation is tried first
	System = IsSystemCaller(_ReturnAddress(), Caller, MAX_PATH);
	if (System) {
		Reason = "system caller";
		Core = FALSE;
	}
	else if (Settings.Mode != MODE_AUTO) {
		Reason = Settings.Mode == MODE_CORE ? "override core" : "override native";
		Core = Settings.Mode == MODE_CORE;
	}
	else if (FactoryType == DWRITE_FACTORY_TYPE_ISOLATED2) {
		Reason = "isolated2";
		Core = TRUE;
	}
	else if (Known != NULL && Known >= &FactoryIids[FIRST_FACTORY_ABOVE_8_1]) {
		// The program wants the DirectWrite of Windows 10. Falling back to what
		// Windows 8.1 has is how a program gets squares instead of text.
		Reason = "newer interface";
		Core = TRUE;
	}
	else {
		Reason = "auto";
		Core = FALSE;
	}

	if (Core) {
		Result = CreateCoreFactory(FactoryType, riid, Factory);
		if (SUCCEEDED(Result)) {
			Target = "DWriteCore";
		}
		else {
			Target = CoreCreateFactory ? "native (DWriteCore failed)" : "native (no DWriteCore.dll)";
			Result = DWriteCreateFactory(FactoryType, riid, Factory);
		}
	}
	else {
		Target = "native";
		Result = DWriteCreateFactory(FactoryType, riid, Factory);

		if (SUCCEEDED(Result) && Settings.Mode == MODE_AUTO && !System)
			InitOnceExecuteOnce(&FactoryHookOnce, HookFactoryQueryInterface, *Factory, NULL);
	}

	if (Settings.Log)
		Log(FactoryType, riid, Known, Caller, Reason, Target, Result);

	return Result;
}

} // extern "C"
