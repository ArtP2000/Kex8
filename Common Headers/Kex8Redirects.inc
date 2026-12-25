//
// The DLL redirection table: { From, To, StaticOnly, OnlyIfImports (delay-load), AlwaysForLoad }. Included by
// KxDll\rewrite.c and by Kex8Cfg\check.c, which has to reach the same verdicts.
// From and To are lower case, without ".dll"; To is never longer than From.
//

{ "kernel32",		"kxbase" },
{ "ntdll",			"kxnt" },
{ "user32",			"kxuser" },
{ "api-ms-win-ntuser-sysparams-l1-1-0",	"kxuser" },
{ "uxtheme",		"kxtheme" },
{ "advapi32",		"kxadvapi" },
// Only the WinRT activation API set needs to be replaced: 8.1's combase.dll
// already provides the HSTRING functions and the rest, it only cannot
// activate the Windows 10 runtime classes. Redirecting combase.dll itself
// would needlessly intercept every COM call of every Kex8 program.
{ "api-ms-win-core-winrt-l1-1-0",         "kxcom" },
{ "coremessaging",		"kxcom" },
{ "d3d11",			"kxdx" },
// .NET gets it with LoadLibrary, so the static imports alone would miss the new interfaces.
{ "dxgi",			"kxdx", FALSE, NULL, TRUE },
// Only stubs: LoadLibrary("d3d12.dll") has to keep failing, so that programs
// which probe for D3D12 at run time take their D3D11 path.
{ "d3d12",			"kxdx", TRUE },
{ "d2d1",			"kxdx" },
{ "dwrite",			"kxdw" },
{ "uiautomationcore",	"kxuia" },
{ "ext-ms-win-uiacore-l1-1-1",	"kxuia" },
{ "version",			"kxver" },
{ "wldp",				"kxmi" },
{ "dnsapi",				"kxnet" },
// A static import always (the pseudo-handles of Windows 10, see KxCryp), a delay-
// loaded one only in a module which needs BCryptHash: browsers delay-load
// bcrypt.dll, and their sandboxed processes could not open a DLL from the Kex8
// directory that late. GetProcAddress gives the functions of KxCryp anyway.
{ "bcrypt",				"kxcryp", FALSE, "BCryptHash" },
// .NET gets these with LoadLibrary, so the static imports alone would miss it.
{ "secur32",			"kxsspi", FALSE, NULL, TRUE },
{ "sspicli",			"kxsspi", FALSE, NULL, TRUE },
{ "schannel",			"kxsspi" },
// ICU is one DLL, as icu.dll is on Windows 10; icuuc and icuin forward to it there.
// A copy which is already in System32 must not win, for LoadLibrary either: it
// could be of any version, and its data would not be ours.
{ "icu",				"ic2", FALSE, NULL, TRUE },
{ "icuuc",				"ic2", FALSE, NULL, TRUE },
{ "icuin",				"ic2", FALSE, NULL, TRUE },
