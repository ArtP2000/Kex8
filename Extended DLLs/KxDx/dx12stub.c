///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dx12stub.c
//
// Abstract:
//
//     Stubs for d3d12.dll, which does not exist on Windows 8.1. Programs get
//     their "d3d12.dll" imports rewritten to "kxdx.dll" by KxDll.dll.
//
//     The stubs are intended for programs that have d3d12.dll in their import
//     table but do not actually call it, or that have a fallback for when D3D12
//     is not available. They are exported with the ordinals of the Windows 10
//     d3d12.dll (kxdx.def) because many programs import d3d12.dll by ordinal.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <d3dcommon.h>
#include <dxgi.h>
#include <KexApi.h>

//
// With "Enable D3D12On7" the same exports go to d12o7.dll, the D3D12 runtime for
// Windows 7. Kex8 does not include it: the user puts it in Kex8\D3D12On7, where the
// setup leaves it alone (see Installer\D3D12On7.txt). It is loaded by the first call.
//

#ifdef _M_X64

static HMODULE D3D12Runtime = NULL;
static INIT_ONCE D3D12RuntimeOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK LoadD3D12Runtime(
	PINIT_ONCE	InitOnce,
	PVOID		Parameter,
	PVOID		*Context)
{
	WCHAR Path[MAX_PATH + 32];
	HMODULE ThisModule;
	PWSTR Separators[2];
	PWSTR Current;

	UNREFERENCED_PARAMETER(InitOnce);
	UNREFERENCED_PARAMETER(Parameter);
	UNREFERENCED_PARAMETER(Context);

	if (!KexIsD3D12On7Enabled() ||
		!GetModuleHandleExW(
			GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			(LPCWSTR) LoadD3D12Runtime,
			&ThisModule) ||
		!GetModuleFileNameW(ThisModule, Path, MAX_PATH)) {

		return TRUE;
	}

	Separators[0] = Separators[1] = Path;

	for (Current = Path; *Current != L'\0'; ++Current) {
		if (*Current == L'\\') {
			Separators[1] = Separators[0];
			Separators[0] = Current + 1;
		}
	}

	// Kex8\Kex64\KxDx.dll -> Kex8\D3D12On7\d12o7.dll
	// d12o7.dll loads this one later, by name, when this folder is not searched.
	lstrcpyW(Separators[1], L"D3D12On7\\dxilconv7.dll");
	LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

	lstrcpyW(Separators[1], L"D3D12On7\\d12o7.dll");
	D3D12Runtime = LoadLibraryExW(Path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

	if (D3D12Runtime == NULL) {
		KexLogEvent(L"KxDx", L"Could not load %ws (%lu). See README.txt in that folder.", Path, GetLastError());
	}

	return TRUE;
}

VOID KxDxReportUnsupportedGpu(BOOLEAN EndProgram);
BOOLEAN KxDxAnyAdapterHasD3D12(PVOID CreateDevice);

static FARPROC D3D12RuntimeFunction(
	PCSTR	Name)
{
	InitOnceExecuteOnce(&D3D12RuntimeOnce, LoadD3D12Runtime, NULL, NULL);
	return (D3D12Runtime != NULL) ? GetProcAddress(D3D12Runtime, Name) : NULL;
}

#  define FORWARD_TO_RUNTIME(Name, Types, Arguments) \
	{ \
		HRESULT (WINAPI *Function) Types; \
		*(FARPROC *) &Function = D3D12RuntimeFunction(Name); \
		if (Function != NULL) { \
			return Function Arguments; \
		} \
	}

#else
#  define FORWARD_TO_RUNTIME(Name, Types, Arguments)
#endif

HRESULT WINAPI D3D12CreateDevice(
	IN	IUnknown			*Adapter OPTIONAL,
	IN	D3D_FEATURE_LEVEL	MinimumFeatureLevel,
	IN	REFIID				RefIID,
	OUT	void**				Device OPTIONAL)
{
#ifdef _M_X64
	{
		HRESULT (WINAPI *Function) (IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

		*(FARPROC *) &Function = D3D12RuntimeFunction("D3D12CreateDevice");

		if (Function != NULL) {
			HRESULT Result = Function(Adapter, MinimumFeatureLevel, RefIID, Device);

			if (Result == DXGI_ERROR_UNSUPPORTED && !KxDxAnyAdapterHasD3D12((PVOID) Function)) {
				KxDxReportUnsupportedGpu(FALSE);
			}

			return Result;
		}
	}
#endif

	if (Device) {
		*Device = NULL;
	}

	return DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12CreateRootSignatureDeserializer(
	IN	LPCVOID	SourceData,
	IN	SIZE_T	SourceDataCb,
	IN	REFIID	RefIID,
	OUT	void**	Deserializer)
{
	FORWARD_TO_RUNTIME("D3D12CreateRootSignatureDeserializer", (LPCVOID, SIZE_T, REFIID, void **), (SourceData, SourceDataCb, RefIID, Deserializer))

	if (Deserializer) {
		*Deserializer = NULL;
	}

	return DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12CreateVersionedRootSignatureDeserializer(
	IN	LPCVOID	SourceData,
	IN	SIZE_T	SourceDataCb,
	IN	REFIID	RefIID,
	OUT	void**	Deserializer)
{
	FORWARD_TO_RUNTIME("D3D12CreateVersionedRootSignatureDeserializer", (LPCVOID, SIZE_T, REFIID, void **), (SourceData, SourceDataCb, RefIID, Deserializer))

	if (Deserializer) {
		*Deserializer = NULL;
	}

	return DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12EnableExperimentalFeatures(
	IN	ULONG	NumberOfFeatures,
	IN	REFIID	*RefIIDs,
	IN	PVOID	ConfigurationStructs,
	IN	PULONG	ConfigurationStructSizes)
{
	FORWARD_TO_RUNTIME("D3D12EnableExperimentalFeatures", (ULONG, REFIID *, PVOID, PULONG), (NumberOfFeatures, RefIIDs, ConfigurationStructs, ConfigurationStructSizes))

	return DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12GetDebugInterface(
	IN	REFIID	RefIID,
	OUT	void**	DebugInterface OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12GetDebugInterface", (REFIID, void **), (RefIID, DebugInterface))

	if (DebugInterface) {
		*DebugInterface = NULL;
	}

	return E_NOINTERFACE;
}

HRESULT WINAPI D3D12GetInterface(
	IN	REFCLSID	RefCLSID,
	IN	REFIID		RefIID,
	OUT	void**		Interface OPTIONAL)
{
	if (Interface) {
		*Interface = NULL;
	}

	return E_NOINTERFACE;
}

HRESULT WINAPI D3D12SerializeRootSignature(
	IN	PVOID	RootSignature,
	IN	ULONG	Version,
	OUT	void**	Blob,
	OUT	void**	ErrorBlob OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12SerializeRootSignature", (PVOID, ULONG, void **, void **), (RootSignature, Version, Blob, ErrorBlob))

	*Blob = NULL;

	if (ErrorBlob) {
		*ErrorBlob = NULL;
	}

	return E_NOTIMPL;
}

HRESULT WINAPI D3D12SerializeVersionedRootSignature(
	IN	PVOID	RootSignature,
	OUT	void**	Blob,
	OUT	void**	ErrorBlob OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12SerializeVersionedRootSignature", (PVOID, void **, void **), (RootSignature, Blob, ErrorBlob))

	*Blob = NULL;

	if (ErrorBlob) {
		*ErrorBlob = NULL;
	}

	return E_NOTIMPL;
}
