///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     forwards.c
//
// Abstract:
//
//     KxCom.dll forwards the api-ms-win-core-winrt-l1-1-0 contract functions to
//     combase.dll (the real Windows 8.1 combase). Everything else in combase
//     (Co*, Windows*, Dll*, ...) is not redirected and stays on combase.
//
//     This file is maintained by hand, not generated.
//
///////////////////////////////////////////////////////////////////////////////

#pragma comment(linker, "/export:RoGetApartmentIdentifier=combase.RoGetApartmentIdentifier")
#pragma comment(linker, "/export:RoInitialize=combase.RoInitialize")
#pragma comment(linker, "/export:RoRegisterActivationFactories=combase.RoRegisterActivationFactories")
#pragma comment(linker, "/export:RoRegisterForApartmentShutdown=combase.RoRegisterForApartmentShutdown")
#pragma comment(linker, "/export:RoRevokeActivationFactories=combase.RoRevokeActivationFactories")
#pragma comment(linker, "/export:RoUninitialize=combase.RoUninitialize")
#pragma comment(linker, "/export:RoUnregisterForApartmentShutdown=combase.RoUnregisterForApartmentShutdown")
