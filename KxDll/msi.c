///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     msi.c
//
// Abstract:
//
//     Installing a .msi package which requires a newer Windows.
//
//     Windows Installer works out VersionNT, WindowsBuild and the like inside
//     msi.dll, from GetVersionExW, and a package compares them in its launch
//     conditions. Others read the number of the build from the registry with an
//     AppSearch. msi.dll is a Windows DLL and normally sees the real version, so
//     here its imports of GetVersionExW and RegQueryValueExW are replaced. Nothing
//     else of msi.dll changes.
//
//     An installation takes place in several processes, all of them msiexec.exe,
//     which has an IFEO entry with KEX8_LIMITED_MSI:
//
//       msiexec /i package.msi   Started by the user, or /x{GUID} by the Control
//                                Panel, which gets back to the package from the
//                                records of Windows Installer. Kex8 acts only if it is
//                                enabled for that very package, or if a program
//                                which wants this has announced an installation.
//       msiexec /V               The Windows Installer service, shared by all
//                                installations.
//       msiexec -Embedding ...   Runs the custom actions of a package, which are
//                                DLLs written for the Windows it requires.
//
//     The service has no way of telling which package a request belongs to. So a
//     process which installs an enabled package keeps a named event for as long
//     as it lives, and the service and the custom actions look for that event.
//     While no such installation is running, every other package sees the real
//     Windows. The name of the event says which version to report.
//
//     A program with Kex8 and a chosen Windows version which uses msi.dll itself
//     or starts msiexec, as setup programs do, announces an installation with
//     that version.
//
//     Programs and Features (appwiz.cpl, in Explorer) removes and repairs a
//     product with MsiConfigureProductW and MsiReinstallProductW, without
//     msiexec. Those imports of appwiz.cpl are replaced as well: for a product
//     whose package is enabled, the installation is announced for the time of
//     the call.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define KEX_MSI_TOKEN_CCH	600
#define KEX_MSI_VALUE_CCH	600
#define KEX_KEY_NAME_INFORMATION	3

#ifndef OBJ_OPENIF
#  define OBJ_OPENIF		0x00000080L
#endif

STATIC PCWSTR CONST MsiEventNames[] = {
	NULL,
	L"\\BaseNamedObjects\\Kex8MsiInstall1",
	L"\\BaseNamedObjects\\Kex8MsiInstall2",
	L"\\BaseNamedObjects\\Kex8MsiInstall3",
	L"\\BaseNamedObjects\\Kex8MsiInstall4",
	L"\\BaseNamedObjects\\Kex8MsiInstall5",
};

typedef BOOL (WINAPI *PGET_VERSION_EX_W) (
	IN OUT	POSVERSIONINFOW	Information);

typedef LONG (WINAPI *PREG_QUERY_VALUE_EX_W) (
	IN		HKEY	Key,
	IN		PCWSTR	ValueName OPTIONAL,
	IN		PDWORD	Reserved,
	OUT		PDWORD	Type OPTIONAL,
	OUT		PBYTE	Data OPTIONAL,
	IN OUT	PDWORD	DataSize OPTIONAL);

STATIC PGET_VERSION_EX_W OriginalGetVersionExW = NULL;
STATIC PREG_QUERY_VALUE_EX_W OriginalRegQueryValueExW = NULL;
STATIC BOOLEAN IsInstallerService = FALSE;
STATIC ULONG MsiWinVer = 0;			// KEX8_WINVER_*; 0 means the real version

STATIC WCHAR AsciiUpper(
	IN	WCHAR	Character)
{
	return (Character >= L'a' && Character <= L'z') ? (WCHAR) (Character - 32) : Character;
}

STATIC BOOLEAN EndsWithNoCase(
	IN	PCWSTR	Text,
	IN	ULONG	Length,
	IN	PCWSTR	Suffix,
	IN	ULONG	SuffixLength)
{
	ULONG Index;

	if (Length < SuffixLength) {
		return FALSE;
	}

	for (Index = 0; Index < SuffixLength; ++Index) {
		if (AsciiUpper(Text[Length - SuffixLength + Index]) != AsciiUpper(Suffix[Index])) {
			return FALSE;
		}
	}

	return TRUE;
}

//
// Whether a switch such as /V is on the command line by itself. Part of a path, or
// the V of /l*v, is not that switch.
//
STATIC BOOLEAN HasSwitch(
	IN	PCUNICODE_STRING	CommandLine,
	IN	PCWSTR				Name,
	IN	ULONG				NameLength)
{
	ULONG Length = CommandLine->Length / sizeof(WCHAR);
	ULONG Index;
	BOOLEAN InQuotes = FALSE;

	for (Index = 0; Index < Length; ++Index) {
		WCHAR Character = CommandLine->Buffer[Index];

		if (Character == L'"') {
			InQuotes = !InQuotes;
		} else if (!InQuotes && (Character == L'/' || Character == L'-') && Index != 0 &&
				   (CommandLine->Buffer[Index - 1] == L' ' || CommandLine->Buffer[Index - 1] == L'\t') &&
				   Index + 1 + NameLength <= Length &&
				   EndsWithNoCase(CommandLine->Buffer + Index + 1, NameLength, Name, NameLength) &&
				   (Index + 1 + NameLength == Length ||
					CommandLine->Buffer[Index + 1 + NameLength] == L' ' ||
					CommandLine->Buffer[Index + 1 + NameLength] == L'\t')) {

			return TRUE;
		}
	}

	return FALSE;
}

STATIC BOOLEAN ContainsNoCase(
	IN	PCUNICODE_STRING	Text,
	IN	PCWSTR				Pattern,
	IN	ULONG				PatternLength)
{
	ULONG Length = Text->Length / sizeof(WCHAR);
	ULONG Start;

	for (Start = 0; Start + PatternLength <= Length; ++Start) {
		if (EndsWithNoCase(Text->Buffer + Start, PatternLength, Pattern, PatternLength)) {
			return TRUE;
		}
	}

	return FALSE;
}

//
// An event with this name stays until the last process which opened it has ended,
// however it ends. That is why it is left open on purpose.
//
STATIC HANDLE AnnounceInstallation(
	IN	ULONG	WinVer)
{
	UNICODE_STRING Name;
	OBJECT_ATTRIBUTES Attributes;
	HANDLE Event;
	NTSTATUS Status;

	if (WinVer == 0 || WinVer >= ARRAYSIZE(MsiEventNames)) {
		return NULL;
	}

	RtlInitUnicodeString(&Name, MsiEventNames[WinVer]);
	InitializeObjectAttributes(&Attributes, &Name, OBJ_OPENIF, NULL, NULL);

	Status = NtCreateEvent(&Event, SYNCHRONIZE, &Attributes, NotificationEvent, FALSE);

	if (!NT_SUCCESS(Status)) {
		KexLog("Could not announce the installation to Windows Installer (0x%08lx)\n", Status);
		return NULL;
	}

	return Event;
}

//
// What an installation in progress wants to be told, 0 if there is none. Being
// denied access means the event does exist: it belongs to an elevated process.
//
STATIC ULONG FindInstallation(
	VOID)
{
	ULONG WinVer;

	for (WinVer = ARRAYSIZE(MsiEventNames) - 1; WinVer != 0; --WinVer) {
		UNICODE_STRING Name;
		OBJECT_ATTRIBUTES Attributes;
		HANDLE Event;
		NTSTATUS Status;

		RtlInitUnicodeString(&Name, MsiEventNames[WinVer]);
		InitializeObjectAttributes(&Attributes, &Name, 0, NULL, NULL);

		Status = NtOpenEvent(&Event, SYNCHRONIZE, &Attributes);

		if (NT_SUCCESS(Status)) {
			NtClose(Event);
			return WinVer;
		}

		if (Status == STATUS_ACCESS_DENIED) {
			return WinVer;
		}
	}

	return 0;
}

STATIC ULONG CurrentWinVer(
	VOID)
{
	return IsInstallerService ? FindInstallation() : MsiWinVer;
}

STATIC BOOL WINAPI Msi_GetVersionExW(
	IN OUT	POSVERSIONINFOW	Information)
{
	ULONG WinVer;
	ULONG Major;
	ULONG Minor;
	ULONG Build;
	USHORT ServicePack;

	if (!OriginalGetVersionExW(Information)) {
		return FALSE;
	}

	WinVer = CurrentWinVer();

	if (KexQueryVersionOf(WinVer, &Major, &Minor, &Build, &ServicePack)) {
		STATIC CONST WCHAR ServicePack1[] = L"Service Pack 1";

		Information->dwMajorVersion = Major;
		Information->dwMinorVersion = Minor;
		Information->dwBuildNumber = Build;
		Information->szCSDVersion[0] = L'\0';

		if (ServicePack != 0) {
			memcpy(Information->szCSDVersion, ServicePack1, sizeof(ServicePack1));
		}

		if (Information->dwOSVersionInfoSize == sizeof(OSVERSIONINFOEXW)) {
			((POSVERSIONINFOEXW) Information)->wServicePackMajor = ServicePack;
			((POSVERSIONINFOEXW) Information)->wServicePackMinor = 0;
		}
	}

	return TRUE;
}

//
// Is this the key from which programs read the version of Windows? Both views.
//
STATIC BOOLEAN IsCurrentVersionKey(
	IN	HKEY	Key)
{
	UNICODE_STRING Native = RTL_CONSTANT_STRING(L"\\REGISTRY\\MACHINE\\SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion");
	UNICODE_STRING Wow64 = RTL_CONSTANT_STRING(L"\\REGISTRY\\MACHINE\\SOFTWARE\\Wow6432Node\\Microsoft\\Windows NT\\CurrentVersion");
	UNICODE_STRING Name;
	ULONG ResultLength;

	struct {
		ULONG	NameLength;
		WCHAR	Name[128];
	} Information;

	if (!NT_SUCCESS(NtQueryKey(Key, KEX_KEY_NAME_INFORMATION, &Information, sizeof(Information), &ResultLength))) {
		return FALSE;
	}

	Name.Buffer = Information.Name;
	Name.Length = (USHORT) Information.NameLength;
	Name.MaximumLength = (USHORT) Information.NameLength;

	return (RtlEqualUnicodeString(&Name, &Native, TRUE) || RtlEqualUnicodeString(&Name, &Wow64, TRUE));
}

STATIC LONG ReturnValue(
	IN		DWORD		ValueType,
	IN		LPCVOID		Value,
	IN		DWORD		ValueSize,
	OUT		PDWORD		Type OPTIONAL,
	OUT		PBYTE		Data OPTIONAL,
	IN OUT	PDWORD		DataSize OPTIONAL)
{
	if (Data != NULL && DataSize == NULL) {
		return ERROR_INVALID_PARAMETER;
	}

	if (Type != NULL) {
		*Type = ValueType;
	}

	if (DataSize == NULL) {
		return ERROR_SUCCESS;
	}

	if (Data != NULL) {
		if (*DataSize < ValueSize) {
			*DataSize = ValueSize;
			return ERROR_MORE_DATA;
		}

		memcpy(Data, Value, ValueSize);
	}

	*DataSize = ValueSize;
	return ERROR_SUCCESS;
}

STATIC LONG ReturnString(
	IN		PCWSTR	Text,
	OUT		PDWORD	Type OPTIONAL,
	OUT		PBYTE	Data OPTIONAL,
	IN OUT	PDWORD	DataSize OPTIONAL)
{
	ULONG Length = 0;

	while (Text[Length] != L'\0') {
		++Length;
	}

	return ReturnValue(REG_SZ, Text, (Length + 1) * sizeof(WCHAR), Type, Data, DataSize);
}

//
// What the registry of the reported Windows holds. The others, CurrentVersion
// among them (6.3 on Windows 10 as well), stay as they are. Windows before 10 does
// not have the values which only exist from Windows 10 on.
//
STATIC LONG WINAPI Msi_RegQueryValueExW(
	IN		HKEY	Key,
	IN		PCWSTR	ValueName OPTIONAL,
	IN		PDWORD	Reserved,
	OUT		PDWORD	Type OPTIONAL,
	OUT		PBYTE	Data OPTIONAL,
	IN OUT	PDWORD	DataSize OPTIONAL)
{
	ULONG WinVer;
	ULONG Major;
	ULONG Minor;
	ULONG Build;

	if (ValueName != NULL &&
		(KexEqualNoCaseW(ValueName, L"CurrentBuild") ||
		 KexEqualNoCaseW(ValueName, L"CurrentBuildNumber") ||
		 KexEqualNoCaseW(ValueName, L"CurrentMajorVersionNumber") ||
		 KexEqualNoCaseW(ValueName, L"CurrentMinorVersionNumber") ||
		 KexEqualNoCaseW(ValueName, L"ReleaseId") ||
		 KexEqualNoCaseW(ValueName, L"DisplayVersion")) &&
		KexQueryVersionOf((WinVer = CurrentWinVer()), &Major, &Minor, &Build, NULL) &&
		IsCurrentVersionKey(Key)) {

		if (KexEqualNoCaseW(ValueName, L"CurrentBuild") || KexEqualNoCaseW(ValueName, L"CurrentBuildNumber")) {
			WCHAR Text[6];
			ULONG Index = ARRAYSIZE(Text) - 1;

			Text[Index] = L'\0';

			do {
				Text[--Index] = (WCHAR) (L'0' + Build % 10);
				Build /= 10;
			} while (Build != 0 && Index != 0);

			return ReturnString(Text + Index, Type, Data, DataSize);
		}

		if (Major >= 10) {
			if (KexEqualNoCaseW(ValueName, L"CurrentMajorVersionNumber")) {
				return ReturnValue(REG_DWORD, &Major, sizeof(Major), Type, Data, DataSize);
			}

			if (KexEqualNoCaseW(ValueName, L"CurrentMinorVersionNumber")) {
				return ReturnValue(REG_DWORD, &Minor, sizeof(Minor), Type, Data, DataSize);
			}

			if (KexEqualNoCaseW(ValueName, L"ReleaseId")) {
				return ReturnString(L"2009", Type, Data, DataSize);
			}

			return ReturnString((WinVer == KEX8_WINVER_11) ? L"25H2" : L"22H2", Type, Data, DataSize);
		}
	}

	return OriginalRegQueryValueExW(Key, ValueName, Reserved, Type, Data, DataSize);
}

STATIC BOOLEAN ReadKeyString(
	IN	HANDLE	Key,
	IN	PCWSTR	ValueName,
	OUT	PWSTR	Buffer,
	IN	ULONG	BufferCb)
{
	UNICODE_STRING Name;
	ULONG ResultLength;

	struct {
		KEY_VALUE_PARTIAL_INFORMATION	Information;
		WCHAR							Text[KEX_MSI_VALUE_CCH];
	} Value;

	RtlInitUnicodeString(&Name, ValueName);

	if (!NT_SUCCESS(NtQueryValueKey(Key, &Name, KeyValuePartialInformation, &Value, sizeof(Value), &ResultLength)) ||
		(Value.Information.Type != REG_SZ && Value.Information.Type != REG_EXPAND_SZ) ||
		Value.Information.DataLength + sizeof(WCHAR) > BufferCb) {

		return FALSE;
	}

	memcpy(Buffer, Value.Information.Data, Value.Information.DataLength);
	Buffer[Value.Information.DataLength / sizeof(WCHAR)] = L'\0';
	return TRUE;
}

STATIC HANDLE OpenRelativeKey(
	IN	HANDLE	Root OPTIONAL,
	IN	PCWSTR	Path)
{
	UNICODE_STRING Name;
	OBJECT_ATTRIBUTES Attributes;
	HANDLE Key;

	RtlInitUnicodeString(&Name, Path);
	InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, Root, NULL);

	return NT_SUCCESS(NtOpenKey(&Key, KEY_QUERY_VALUE, &Attributes)) ? Key : NULL;
}

//
// {12345678-ABCD-EFGH-IJKL-MNOPQRSTUVWX} is kept under the name
// 87654321DCBAHGFEJILKNMPORQTSVUXW, and Length is that of the GUID.
//
STATIC BOOLEAN PackGuid(
	IN	PCWSTR	Guid,
	OUT	PWSTR	Packed)
{
	STATIC CONST UCHAR Order[32] = {
		8, 7, 6, 5, 4, 3, 2, 1,
		13, 12, 11, 10,
		18, 17, 16, 15,
		21, 20, 23, 22,
		26, 25, 28, 27, 30, 29, 32, 31, 34, 33, 36, 35,
	};

	ULONG Index;

	if (Guid[0] != L'{' || Guid[37] != L'}' ||
		Guid[9] != L'-' || Guid[14] != L'-' || Guid[19] != L'-' || Guid[24] != L'-') {

		return FALSE;
	}

	for (Index = 0; Index < ARRAYSIZE(Order); ++Index) {
		Packed[Index] = AsciiUpper(Guid[Order[Index]]);
	}

	Packed[ARRAYSIZE(Order)] = L'\0';
	return TRUE;
}

STATIC VOID AppendText(
	IN OUT	PWSTR	Target,
	IN		ULONG	TargetCch,
	IN		PCWSTR	Text)
{
	ULONG Length = 0;

	while (Target[Length] != L'\0') {
		++Length;
	}

	while (*Text != L'\0' && Length < TargetCch - 1) {
		Target[Length++] = *Text++;
	}

	Target[Length] = L'\0';
}

//
// An installed product, as msiexec /x{GUID} names it: the package it came from,
// which is where the setting of Kex8 is. Packages which are for all users and those
// for one user are recorded in different places. The package need not exist any more.
//
STATIC BOOLEAN GetProductPackagePath(
	IN	PCWSTR			Guid,
	OUT	PWSTR			FullPath,
	IN	ULONG			FullPathCb,
	OUT	PUNICODE_STRING	Result)
{
	WCHAR Packed[33];
	WCHAR KeyPath[128];
	WCHAR PackageName[KEX_MSI_VALUE_CCH / 2];
	WCHAR Source[KEX_MSI_VALUE_CCH / 2];
	HANDLE CurrentUser = NULL;
	HANDLE Key;
	PCWSTR Directory;
	ULONG Index;
	ULONG Separators;
	ULONG Length;
	BOOLEAN Found;

	if (!PackGuid(Guid, Packed)) {
		return FALSE;
	}

	KeyPath[0] = L'\0';
	AppendText(KeyPath, ARRAYSIZE(KeyPath), L"\\REGISTRY\\MACHINE\\SOFTWARE\\Classes\\Installer\\Products\\");
	AppendText(KeyPath, ARRAYSIZE(KeyPath), Packed);
	AppendText(KeyPath, ARRAYSIZE(KeyPath), L"\\SourceList");
	Key = OpenRelativeKey(NULL, KeyPath);

	if (Key == NULL && NT_SUCCESS(RtlOpenCurrentUser(KEY_QUERY_VALUE, &CurrentUser))) {
		KeyPath[0] = L'\0';
		AppendText(KeyPath, ARRAYSIZE(KeyPath), L"Software\\Microsoft\\Installer\\Products\\");
		AppendText(KeyPath, ARRAYSIZE(KeyPath), Packed);
		AppendText(KeyPath, ARRAYSIZE(KeyPath), L"\\SourceList");
		Key = OpenRelativeKey(CurrentUser, KeyPath);
		NtClose(CurrentUser);
	}

	if (Key == NULL) {
		return FALSE;
	}

	Found = ReadKeyString(Key, L"PackageName", PackageName, sizeof(PackageName)) &&
			ReadKeyString(Key, L"LastUsedSource", Source, sizeof(Source));

	NtClose(Key);

	if (!Found) {
		return FALSE;
	}

	// n;1;C:\Folder\ is a folder; the two first fields are the type and an index.
	Directory = NULL;
	Separators = 0;

	for (Index = 0; Source[Index] != L'\0'; ++Index) {
		if (Source[Index] == L';' && ++Separators == 2) {
			Directory = Source + Index + 1;
			break;
		}
	}

	if (Directory == NULL || AsciiUpper(Source[0]) != L'N' || FullPathCb < 2 * sizeof(WCHAR)) {
		return FALSE;
	}

	FullPath[0] = L'\0';
	AppendText(FullPath, FullPathCb / sizeof(WCHAR), Directory);
	AppendText(FullPath, FullPathCb / sizeof(WCHAR), PackageName);

	Length = 0;

	while (FullPath[Length] != L'\0') {
		++Length;
	}

	Result->Buffer = FullPath;
	Result->Length = (USHORT) (Length * sizeof(WCHAR));
	Result->MaximumLength = (USHORT) FullPathCb;
	return TRUE;
}

//
// The package named on the command line of msiexec, as a full path. Its name is
// in quotes or not, on its own or straight after the switch, as in /i"a b.msi".
// A value of a property (NAME=value) is not the package.
//
STATIC BOOLEAN GetPackagePath(
	IN	PCUNICODE_STRING	CommandLine,
	OUT	PWSTR				FullPath,
	IN	ULONG				FullPathCb,
	OUT	PUNICODE_STRING		Result)
{
	WCHAR Token[KEX_MSI_TOKEN_CCH];
	ULONG Length = CommandLine->Length / sizeof(WCHAR);
	ULONG Index = 0;

	while (Index < Length) {
		ULONG TokenLength = 0;
		BOOLEAN InQuotes = FALSE;
		BOOLEAN IsProperty = FALSE;
		BOOLEAN TooLong = FALSE;
		PCWSTR Name;

		while (Index < Length && (CommandLine->Buffer[Index] == L' ' || CommandLine->Buffer[Index] == L'\t')) {
			++Index;
		}

		for (; Index < Length; ++Index) {
			WCHAR Character = CommandLine->Buffer[Index];

			if (Character == L'"') {
				InQuotes = !InQuotes;
				continue;
			}

			if (!InQuotes && (Character == L' ' || Character == L'\t')) {
				break;
			}

			if (!InQuotes && Character == L'=') {
				IsProperty = TRUE;
			}

			if (TokenLength < ARRAYSIZE(Token) - 1) {
				Token[TokenLength++] = Character;
			} else {
				TooLong = TRUE;
			}
		}

		Token[TokenLength] = L'\0';

		if (TooLong || IsProperty) {
			continue;
		}

		Name = ((Token[0] == L'/' || Token[0] == L'-') && TokenLength >= 2) ? Token + 2 : Token;

		if (TokenLength - (ULONG) (Name - Token) == 38 && Name[0] == L'{') {
			return GetProductPackagePath(Name, FullPath, FullPathCb, Result);
		}

		if (!EndsWithNoCase(Token, TokenLength, L".msi", 4)) {
			continue;
		}

		{
			ULONG Cb = RtlGetFullPathName_U(Name, FullPathCb, FullPath, NULL);

			if (Cb == 0 || Cb >= FullPathCb) {
				return FALSE;
			}

			Result->Buffer = FullPath;
			Result->Length = (USHORT) Cb;
			Result->MaximumLength = (USHORT) FullPathCb;
			return TRUE;
		}
	}

	return FALSE;
}

//
// The version an enabled package wants, 0 if Kex8 is not enabled for it. A package
// without one gets Windows 10, which is what a package needing Kex8 is after.
//
STATIC ULONG GetEnabledPackageWinVer(
	IN	PUNICODE_STRING	PackagePath)
{
	HANDLE Key;
	WCHAR Verifier[16];
	ULONG WinVer = 0;
	BOOLEAN Enabled;

	if (!NT_SUCCESS(LdrOpenImageFileOptionsKey(PackagePath, FALSE, &Key))) {
		return 0;
	}

	Enabled = NT_SUCCESS(LdrQueryImageFileKeyOption(Key, L"VerifierDlls", REG_SZ, Verifier, sizeof(Verifier), NULL)) &&
			  KexEqualNoCaseW(Verifier, L"kxdll.dll");

	if (Enabled) {
		LdrQueryImageFileKeyOption(Key, KEX8_IFEO_WINVER_SPOOF, REG_DWORD, &WinVer, sizeof(WinVer), NULL);

		if (WinVer == KEX8_WINVER_NONE || WinVer >= ARRAYSIZE(MsiEventNames)) {
			WinVer = KEX8_WINVER_10;
		}
	}

	NtClose(Key);
	return WinVer;
}

//
// Called for a process with KEX8_LIMITED_MSI, instead of the rest of the startup
// of Kex8 unless this leaves the limited mode.
//
VOID KexMsiInitialize(
	VOID)
{
	PCUNICODE_STRING CommandLine = &NtCurrentPeb()->ProcessParameters->CommandLine;

	if (HasSwitch(CommandLine, L"V", 1)) {
		IsInstallerService = TRUE;
		return;
	}

	if (HasSwitch(CommandLine, L"Embedding", 9)) {
		//
		// Custom actions are ordinary DLLs of the package and may need the extended
		// DLLs, so this one process becomes a Kex8 program of its own.
		//

		MsiWinVer = FindInstallation();

		if (MsiWinVer != 0) {
			KexData.WinVerSpoof = MsiWinVer;
			KexData.LimitedMode = 0;
		}

		return;
	}

	{
		WCHAR FullPath[KEX_MSI_TOKEN_CCH];
		UNICODE_STRING PackagePath;

		if (GetPackagePath(CommandLine, FullPath, sizeof(FullPath), &PackagePath)) {
			MsiWinVer = GetEnabledPackageWinVer(&PackagePath);
		}
	}

	if (MsiWinVer != 0) {
		AnnounceInstallation(MsiWinVer);
	} else {
		MsiWinVer = FindInstallation();
	}
}

//
// A program with Kex8 and a chosen Windows version is about to start something.
// The event then lives as long as that program does, which covers the installation.
//
VOID KexMsiOnProcessCreating(
	IN	PCWSTR	ApplicationName OPTIONAL,
	IN	PCWSTR	CommandLine OPTIONAL)
{
	PCWSTR Names[2];
	ULONG Index;

	if (MsiWinVer != 0 || KexData.WinVerSpoof == 0 || KexData.WinVerSpoof >= ARRAYSIZE(MsiEventNames)) {
		return;
	}

	Names[0] = ApplicationName;
	Names[1] = CommandLine;

	for (Index = 0; Index < ARRAYSIZE(Names); ++Index) {
		UNICODE_STRING Text;

		if (Names[Index] == NULL) {
			continue;
		}

		RtlInitUnicodeString(&Text, Names[Index]);

		if (ContainsNoCase(&Text, L"msiexec", 7)) {
			MsiWinVer = KexData.WinVerSpoof;
			AnnounceInstallation(MsiWinVer);
			return;
		}
	}
}

//
// From the DLL load notification. By then the loader has filled in the import
// table of the DLL, which is what gets changed.
//
//
// Programs and Features: remove or repair a product (see the top of this file).
//

typedef UINT (WINAPI *PMSI_CONFIGURE_PRODUCT_W) (PCWSTR, INT, INT);
typedef UINT (WINAPI *PMSI_REINSTALL_PRODUCT_W) (PCWSTR, DWORD);

STATIC PMSI_CONFIGURE_PRODUCT_W OriginalMsiConfigureProductW = NULL;
STATIC PMSI_REINSTALL_PRODUCT_W OriginalMsiReinstallProductW = NULL;

//
// The version the package of an installed product wants, 0 if Kex8 is not
// enabled for it.
//
STATIC ULONG ProductWinVer(
	IN	PCWSTR	ProductCode OPTIONAL)
{
	WCHAR FullPath[KEX_MSI_TOKEN_CCH];
	UNICODE_STRING PackagePath;
	ULONG Length = 0;

	if (ProductCode == NULL) {
		return 0;
	}

	while (Length < 39 && ProductCode[Length] != L'\0') {
		++Length;
	}

	if (Length != 38 || !GetProductPackagePath(ProductCode, FullPath, sizeof(FullPath), &PackagePath)) {
		return 0;
	}

	return GetEnabledPackageWinVer(&PackagePath);
}

STATIC UINT WINAPI Appwiz_MsiConfigureProductW(
	IN	PCWSTR	ProductCode,
	IN	INT		InstallLevel,
	IN	INT		InstallState)
{
	HANDLE Event = AnnounceInstallation(ProductWinVer(ProductCode));
	UINT Result = OriginalMsiConfigureProductW(ProductCode, InstallLevel, InstallState);

	if (Event != NULL) {
		NtClose(Event);
	}

	return Result;
}

STATIC UINT WINAPI Appwiz_MsiReinstallProductW(
	IN	PCWSTR	ProductCode,
	IN	DWORD	ReinstallMode)
{
	HANDLE Event = AnnounceInstallation(ProductWinVer(ProductCode));
	UINT Result = OriginalMsiReinstallProductW(ProductCode, ReinstallMode);

	if (Event != NULL) {
		NtClose(Event);
	}

	return Result;
}

//
// appwiz.cpl imports msi.dll by ordinal, so its slots are found by the address
// they hold, which the loader has filled in by now.
//
STATIC VOID KexpHookProgramsAndFeatures(
	IN	PVOID	DllBase)
{
	STATIC UNICODE_STRING MsiName = RTL_CONSTANT_STRING(L"msi.dll");
	ANSI_STRING Configure = RTL_CONSTANT_STRING("MsiConfigureProductW");
	ANSI_STRING Reinstall = RTL_CONSTANT_STRING("MsiReinstallProductW");
	PVOID Msi;
	PVOID Address;

	if (!NT_SUCCESS(LdrGetDllHandle(NULL, NULL, &MsiName, &Msi))) {
		return;
	}

	if (NT_SUCCESS(LdrGetProcedureAddress(Msi, &Configure, 0, &Address))) {
		OriginalMsiConfigureProductW = (PMSI_CONFIGURE_PRODUCT_W) Address;

		if (!KexRedirectImportByAddress((PBYTE) DllBase, "msi.dll", Address, (PVOID) Appwiz_MsiConfigureProductW)) {
			KexLogVerbose("appwiz.cpl: MsiConfigureProductW not redirected\n");
		}
	}

	if (NT_SUCCESS(LdrGetProcedureAddress(Msi, &Reinstall, 0, &Address))) {
		OriginalMsiReinstallProductW = (PMSI_REINSTALL_PRODUCT_W) Address;
		KexRedirectImportByAddress((PBYTE) DllBase, "msi.dll", Address, (PVOID) Appwiz_MsiReinstallProductW);
	}
}

VOID KexMsiOnDllLoaded(
	IN	PVOID				DllBase,
	IN	PCUNICODE_STRING	BaseDllName)
{
	UNICODE_STRING Msi = RTL_CONSTANT_STRING(L"msi.dll");
	UNICODE_STRING Appwiz = RTL_CONSTANT_STRING(L"appwiz.cpl");
	PVOID Original;

	if (RtlEqualUnicodeString(BaseDllName, &Appwiz, TRUE)) {
		KexpHookProgramsAndFeatures(DllBase);
		return;
	}

	if (!RtlEqualUnicodeString(BaseDllName, &Msi, TRUE)) {
		return;
	}

	if (KexData.LimitedMode == 0) {
		if (KexData.WinVerSpoof == 0 || KexData.WinVerSpoof >= ARRAYSIZE(MsiEventNames)) {
			return;
		}

		if (MsiWinVer == 0) {
			MsiWinVer = KexData.WinVerSpoof;
			AnnounceInstallation(MsiWinVer);
		}
	} else if (KexData.LimitedMode != KEX8_LIMITED_MSI || (!IsInstallerService && MsiWinVer == 0)) {
		return;
	}

	//
	// The originals are functions of system DLLs, which stay. Another load of
	// msi.dll has its import table filled in again and is changed in the same way.
	//

	if (KexRedirectImport((PBYTE) DllBase, "KERNEL32.dll", "GetVersionExW", (PVOID) Msi_GetVersionExW, &Original)) {
		OriginalGetVersionExW = (PGET_VERSION_EX_W) Original;
	} else {
		KexLog("Could not change the version which msi.dll sees\n");
	}

	if (KexRedirectImport((PBYTE) DllBase, "ADVAPI32.dll", "RegQueryValueExW", (PVOID) Msi_RegQueryValueExW, &Original)) {
		OriginalRegQueryValueExW = (PREG_QUERY_VALUE_EX_W) Original;
	} else {
		KexLog("Could not change the registry values which msi.dll sees\n");
	}
}
