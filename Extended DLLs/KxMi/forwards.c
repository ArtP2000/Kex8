//
// KxMi forwards.c is maintained by hand: wldp.dll is 64-bit only on Windows 8.1
// (there is no SysWOW64\wldp.dll), so GenForwarders.py cannot generate the x86
// forwarders. 32-bit programs never import wldp.dll.
//
// Forwarders for every export of the Windows 8.1 wldp.dll. WldpQueryWindowsLockdownMode
// is not in Windows 8.1 and is exported by kxmi.def instead.
//

#ifdef _M_X64
#pragma comment(linker, "/export:WldpCheckRetailConfiguration=wldp.WldpCheckRetailConfiguration,@1")
#pragma comment(linker, "/export:WldpGetLockdownPolicy=wldp.WldpGetLockdownPolicy,@2")
#pragma comment(linker, "/export:WldpIsClassInApprovedList=wldp.WldpIsClassInApprovedList,@3")
#pragma comment(linker, "/export:WldpIsDebugAllowed=wldp.WldpIsDebugAllowed,@4")
#pragma comment(linker, "/export:WldpIsRundll32Allowed=wldp.WldpIsRundll32Allowed,@5")
#endif
