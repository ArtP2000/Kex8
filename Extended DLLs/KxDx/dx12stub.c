///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dx12stub.c
//
// Abstract:
//
//     Entry points for applications whose d3d12.dll imports are redirected
//     to KxDx.dll on Windows 8.1.
//
//     KxDx exports the Windows 10 d3d12.dll ordinals (kxdx.def) and can dispatch
//     to D3D12On7 or the opt-in Wine VKD3D backend. Applications can use their
//     fallback when the requested runtime or feature is unavailable.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <d3d12.h>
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

static FARPROC D3D12On7Function(
	PCSTR	Name)
{
	InitOnceExecuteOnce(&D3D12RuntimeOnce, LoadD3D12Runtime, NULL, NULL);
	return (D3D12Runtime != NULL) ? GetProcAddress(D3D12Runtime, Name) : NULL;
}

#endif

#ifdef KEX_WINE_VKD3D
#include "WineVkd3d/winevkd3d.h"
#define FORWARD_TO_WINE(Name, Types, Arguments) \
    if (KexIsVkd3dEnabled()) { \
        HRESULT (*Function) Types = (HRESULT (*) Types) KxWineVkd3dProc(Name); \
        if (Function != NULL) return Function Arguments; \
    }
#else
#define FORWARD_TO_WINE(Name, Types, Arguments)
#endif

static FARPROC D3D12RuntimeFunction(PCSTR Name)
{
#ifdef _M_X64
    if (KexIsD3D12On7Enabled()) {
        return D3D12On7Function(Name);
    }
#endif
    return NULL;
}

#define FORWARD_TO_RUNTIME(Name, Types, Arguments) \
	{ \
		HRESULT (WINAPI *Function) Types; \
		*(FARPROC *) &Function = D3D12RuntimeFunction(Name); \
		if (Function != NULL) { \
			return Function Arguments; \
		} \
	}

HRESULT WINAPI D3D12CreateDevice(
	IN	IUnknown			*Adapter OPTIONAL,
	IN	D3D_FEATURE_LEVEL	MinimumFeatureLevel,
	IN	REFIID				RefIID,
	OUT	void**				Device OPTIONAL)
{
#ifdef _M_X64
	if (KexIsD3D12On7Enabled()) {
		HRESULT (WINAPI *Function) (IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

		*(FARPROC *) &Function = D3D12On7Function("D3D12CreateDevice");

		if (Function != NULL) {
			HRESULT Result = Function(Adapter, MinimumFeatureLevel, RefIID, Device);

			if (Result == DXGI_ERROR_UNSUPPORTED && !KxDxAnyAdapterHasD3D12((PVOID) Function)) {
				KxDxReportUnsupportedGpu(FALSE);
			}

			return Result;
		}
	}
#endif
#ifdef KEX_WINE_VKD3D
	if (KexIsVkd3dEnabled()) {
		return KxWineD3D12CreateDevice(Adapter, MinimumFeatureLevel, RefIID, Device);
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
	FORWARD_TO_WINE("vkd3d_create_root_signature_deserializer", (LPCVOID, SIZE_T, REFIID, void **), (SourceData, SourceDataCb, RefIID, Deserializer))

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
	FORWARD_TO_WINE("vkd3d_create_versioned_root_signature_deserializer", (LPCVOID, SIZE_T, REFIID, void **), (SourceData, SourceDataCb, RefIID, Deserializer))

	if (Deserializer) {
		*Deserializer = NULL;
	}

	return DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12EnableExperimentalFeatures(
	IN	UINT	NumberOfFeatures,
	IN	CONST IID	*RefIIDs,
	IN	PVOID	ConfigurationStructs,
	IN	UINT	*ConfigurationStructSizes)
{
	FORWARD_TO_RUNTIME("D3D12EnableExperimentalFeatures", (UINT, CONST IID *, PVOID, UINT *), (NumberOfFeatures, RefIIDs, ConfigurationStructs, ConfigurationStructSizes))

	return KexIsVkd3dEnabled() ? E_NOINTERFACE : DXGI_ERROR_UNSUPPORTED;
}

HRESULT WINAPI D3D12GetDebugInterface(
	IN	REFIID	RefIID,
	OUT	void**	DebugInterface OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12GetDebugInterface", (REFIID, void **), (RefIID, DebugInterface))

	if (DebugInterface) {
		*DebugInterface = NULL;
	}

	return KexIsVkd3dEnabled() ? DXGI_ERROR_SDK_COMPONENT_MISSING : E_NOINTERFACE;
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
	IN	CONST D3D12_ROOT_SIGNATURE_DESC *RootSignature,
	IN	D3D_ROOT_SIGNATURE_VERSION Version,
	OUT	ID3DBlob **Blob,
	OUT	ID3DBlob **ErrorBlob OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12SerializeRootSignature", (CONST D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **), (RootSignature, Version, Blob, ErrorBlob))
	FORWARD_TO_WINE("vkd3d_serialize_root_signature", (CONST D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **), (RootSignature, Version, Blob, ErrorBlob))

	*Blob = NULL;

	if (ErrorBlob) {
		*ErrorBlob = NULL;
	}

	return E_NOTIMPL;
}

HRESULT WINAPI D3D12SerializeVersionedRootSignature(
	IN	CONST D3D12_VERSIONED_ROOT_SIGNATURE_DESC *RootSignature,
	OUT	ID3DBlob **Blob,
	OUT	ID3DBlob **ErrorBlob OPTIONAL)
{
	FORWARD_TO_RUNTIME("D3D12SerializeVersionedRootSignature", (CONST D3D12_VERSIONED_ROOT_SIGNATURE_DESC *, ID3DBlob **, ID3DBlob **), (RootSignature, Blob, ErrorBlob))
	FORWARD_TO_WINE("vkd3d_serialize_versioned_root_signature", (CONST D3D12_VERSIONED_ROOT_SIGNATURE_DESC *, ID3DBlob **, ID3DBlob **), (RootSignature, Blob, ErrorBlob))

	*Blob = NULL;

	if (ErrorBlob) {
		*ErrorBlob = NULL;
	}

	return E_NOTIMPL;
}
