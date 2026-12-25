///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     dllmain.c
//
// Abstract:
//
//     COM entry points and class factory of KexShlEx.dll.
//
///////////////////////////////////////////////////////////////////////////////

#include "KexShlEx.h"
#include "resource.h"

// {26316A17-69AF-4878-A8CD-4F0C7DFF0576}
STATIC CONST CLSID CLSID_KexShlEx = {
	0x26316a17, 0x69af, 0x4878, { 0xa8, 0xcd, 0x4f, 0x0c, 0x7d, 0xff, 0x05, 0x76 }
};

extern HANDLE g_ActivationContext;

HMODULE g_hModule = NULL;
LONG g_DllRefCount = 0;

//
// Class factory. It is a static singleton, so AddRef/Release return a fixed
// value and never free it.
//

STATIC HRESULT STDMETHODCALLTYPE ClassFactory_QueryInterface(
	IN	IClassFactory	*This,
	IN	REFIID			RefIID,
	OUT	void			**ObjectOut)
{
	if (ObjectOut == NULL) {
		return E_POINTER;
	}

	*ObjectOut = NULL;

	if (IsEqualIID(RefIID, &IID_IUnknown) || IsEqualIID(RefIID, &IID_IClassFactory)) {
		*ObjectOut = This;
		return S_OK;
	}

	return E_NOINTERFACE;
}

STATIC ULONG STDMETHODCALLTYPE ClassFactory_AddRef(
	IN	IClassFactory	*This)
{
	UNREFERENCED_PARAMETER(This);
	return 1;
}

STATIC ULONG STDMETHODCALLTYPE ClassFactory_Release(
	IN	IClassFactory	*This)
{
	UNREFERENCED_PARAMETER(This);
	return 1;
}

STATIC HRESULT STDMETHODCALLTYPE ClassFactory_CreateInstance(
	IN	IClassFactory	*This,
	IN	IUnknown		*OuterIUnknown,
	IN	REFIID			RefIID,
	OUT	void			**ObjectOut)
{
	UNREFERENCED_PARAMETER(This);

	if (OuterIUnknown != NULL) {
		return CLASS_E_NOAGGREGATION;
	}

	return ShlExCreateInstance(RefIID, ObjectOut);
}

STATIC HRESULT STDMETHODCALLTYPE ClassFactory_LockServer(
	IN	IClassFactory	*This,
	IN	BOOL			Lock)
{
	UNREFERENCED_PARAMETER(This);

	if (Lock) {
		InterlockedIncrement(&g_DllRefCount);
	} else {
		InterlockedDecrement(&g_DllRefCount);
	}

	return S_OK;
}

STATIC IClassFactoryVtbl g_ClassFactoryVtbl = {
	ClassFactory_QueryInterface,
	ClassFactory_AddRef,
	ClassFactory_Release,
	ClassFactory_CreateInstance,
	ClassFactory_LockServer
};

STATIC IClassFactory g_ClassFactory = {
	&g_ClassFactoryVtbl
};

BOOL WINAPI DllMain(
	IN	HMODULE	InstanceHandle,
	IN	ULONG	Reason,
	IN	PVOID	Reserved)
{
	if (Reason == DLL_PROCESS_ATTACH) {
		g_hModule = InstanceHandle;
		DisableThreadLibraryCalls(InstanceHandle);
	} else if (Reason == DLL_PROCESS_DETACH && Reserved == NULL && g_ActivationContext != INVALID_HANDLE_VALUE) {
		ReleaseActCtx(g_ActivationContext);
	}

	return TRUE;
}

STDAPI DllGetClassObject(
	IN	REFCLSID	RefCLSID,
	IN	REFIID		RefIID,
	OUT	void		**ClassObjectOut)
{
	if (ClassObjectOut == NULL) {
		return E_POINTER;
	}

	*ClassObjectOut = NULL;

	if (IsEqualGUID(&CLSID_KexShlEx, RefCLSID)) {
		return g_ClassFactory.lpVtbl->QueryInterface(&g_ClassFactory, RefIID, ClassObjectOut);
	}

	return CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllCanUnloadNow(
	VOID)
{
	return (g_DllRefCount == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer(
	VOID)
{
	return ShlExRegisterServer();
}

STDAPI DllUnregisterServer(
	VOID)
{
	return ShlExUnregisterServer();
}