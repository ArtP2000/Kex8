///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     rogetactfact.cpp
//
// Abstract:
//
//     RoGetActivationFactory / RoActivateInstance overrides. KxCom forwards
//     every combase export back to combase.dll (forwards.c) except these two,
//     which add the Windows 10 runtime classes implemented by this DLL and
//     delegate everything else to the real combase.
//
///////////////////////////////////////////////////////////////////////////////

#include "Header.h"

typedef HRESULT (WINAPI *PFN_ROGETACTIVATIONFACTORY)(HSTRING, REFIID, void**);
typedef HRESULT (WINAPI *PFN_ROACTIVATEINSTANCE)(HSTRING, IInspectable**);

static PFN_ROGETACTIVATIONFACTORY g_RealRoGetActivationFactory;
static PFN_ROACTIVATEINSTANCE   g_RealRoActivateInstance;

static void ResolveRealCombase(void)
{
    HMODULE Combase = GetModuleHandleW(L"combase.dll");

    if (Combase) {
        g_RealRoGetActivationFactory =
            (PFN_ROGETACTIVATIONFACTORY)GetProcAddress(Combase, "RoGetActivationFactory");
        g_RealRoActivateInstance =
            (PFN_ROACTIVATEINSTANCE)GetProcAddress(Combase, "RoActivateInstance");
    }
}

//
// GetRuntimeClassFactory returns REGDB_E_CLASSNOTREG for classes that this DLL
// does not implement; in that case we chain to the real combase so that every
// existing Windows 8.1 runtime class keeps working.
//
extern "C" HRESULT WINAPI RoGetActivationFactoryHook(
    _In_ HSTRING  ActivatableClassId,
    _In_ REFIID   Iid,
    _COM_Outptr_ void** Factory)
{
    HRESULT Result;

    Result = GetRuntimeClassFactory(ActivatableClassId, Iid, Factory);

    if (Result == REGDB_E_CLASSNOTREG) {
        if (!g_RealRoGetActivationFactory)
            ResolveRealCombase();

        if (g_RealRoGetActivationFactory)
            return g_RealRoGetActivationFactory(ActivatableClassId, Iid, Factory);
    }

    return Result;
}

extern "C" HRESULT WINAPI RoActivateInstanceHook(
    _In_ HSTRING ActivatableClassId,
    _COM_Outptr_ IInspectable** Instance)
{
    IActivationFactory* Factory;
    HRESULT Result;

    if (!Instance)
        return E_POINTER;

    *Instance = nullptr;

    Result = GetRuntimeClassFactory(ActivatableClassId, IID_IActivationFactory, (void**)&Factory);

    if (Result == REGDB_E_CLASSNOTREG) {
        if (!g_RealRoActivateInstance)
            ResolveRealCombase();

        if (g_RealRoActivateInstance)
            return g_RealRoActivateInstance(ActivatableClassId, Instance);

        return Result;
    }

    if (FAILED(Result))
        return Result;

    Result = Factory->ActivateInstance(Instance);
    Factory->Release();
    return Result;
}
