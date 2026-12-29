///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     main.c
//
// Abstract:
//
//     Kex8Cfg - the Kex8 configuration tool. With no command-line arguments it
//     opens a graphical interface (a list of the programs which have Kex8
//     enabled, with Add / Remove / Properties buttons); with arguments it runs
//     as the elevated configuration helper.
//
//     Command-line modes (first argument):
//
//       /REGISTER     Register the "Kex8 Configuration Elevation Task"
//                     scheduled task (runs as SYSTEM, on-demand, no UAC prompt;
//                     grants Users read+execute so non-elevated admins and
//                     standard users can trigger it).
//
//       /UNREGISTER   Delete the scheduled task.
//
//       /CHECK:<exe> [/REPORT:<file>]
//                     Report what the program needs and neither Windows 8.1 nor
//                     Kex8 has. The exit code is the number of such things, at
//                     most 250, or 255 if the program cannot be read.
//
//       /CHECKDIR:<folder> [/REPORT:<file>]
//                     The same for every EXE, DLL and .node file in the folder
//                     and its subfolders, 64-bit and 32-bit ones apart.
//
//       /MISSING:<exe> [/REPORT:<file>]
//                     Sum up what the log of that program says was looked for and
//                     not found. The exit code is the number of functions, at most
//                     250, or 255 if there is no log.
//
//       (default)     Write IFEO configuration. Command line (passed as
//                     $(Arg0) by the task, or directly):
//                       /EXE:"<full path>" /ENABLE:<0|1> /VERBOSE:<0|1>
//                       /DWMODE:<auto|native|core> /WINVER:<0-5> [/NOCHILD:<0|1>]
//                       [/D3D12:<0|1>] [/VULKANSYNC2:<0|1>]
//                     A base name instead of the path only works with /ENABLE:0,
//                     to remove the entry of an older version.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <shellapi.h>
#include <wchar.h>

#include "IfeoConfig.h"

#ifndef STATIC
#  define STATIC static
#endif

BOOLEAN Kex8CfgRegisterElevationTask(VOID);
BOOLEAN Kex8CfgUnregisterElevationTask(VOID);
VOID Kex8CfgOpenGUI(IN HINSTANCE InstanceHandle);
ULONG Kex8CfgCheckProgram(IN PCWSTR ExePath, OUT PWSTR *Report);
ULONG Kex8CfgCheckFolder(IN PCWSTR Folder, OUT PWSTR *Report);
ULONG Kex8CfgSummarizeMissing(IN PCWSTR Program, OUT PWSTR *Report);

STATIC VOID WriteReport(
	IN	PCWSTR	Path,
	IN	PCWSTR	Text)
{
	HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

	if (File != INVALID_HANDLE_VALUE) {
		int Size = WideCharToMultiByte(CP_UTF8, 0, Text, -1, NULL, 0, NULL, NULL);
		char *Bytes = (char *) LocalAlloc(LMEM_FIXED, Size);

		if (Bytes != NULL) {
			DWORD Written;

			WideCharToMultiByte(CP_UTF8, 0, Text, -1, Bytes, Size, NULL, NULL);
			WriteFile(File, Bytes, (DWORD) Size - 1, &Written, NULL);
			LocalFree(Bytes);
		}

		CloseHandle(File);
	}
}

STATIC int RunMissing(
	IN	PCWSTR	Program,
	IN	PCWSTR	ReportPath OPTIONAL)
{
	PWSTR Report = NULL;
	ULONG Missing = Kex8CfgSummarizeMissing(Program, &Report);

	if (Report != NULL) {
		if (ReportPath != NULL) {
			WriteReport(ReportPath, Report);
		}

		LocalFree(Report);
	}

	return (Missing == (ULONG) -1) ? 255 : (int) min(Missing, 250);
}

STATIC int RunCheck(
	IN	ULONG	(*Check) (IN PCWSTR Path, OUT PWSTR *Report),
	IN	PCWSTR	Path,
	IN	PCWSTR	ReportPath OPTIONAL)
{
	PWSTR Report = NULL;
	ULONG Missing = Check(Path, &Report);

	if (Missing == (ULONG) -1 || Report == NULL) {
		return 255;
	}

	if (ReportPath != NULL) {
		HANDLE File = CreateFileW(ReportPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);

		if (File != INVALID_HANDLE_VALUE) {
			WCHAR Bom = 0xFEFF;
			DWORD Written;

			WriteFile(File, &Bom, sizeof(Bom), &Written, NULL);
			WriteFile(File, Report, (DWORD) (wcslen(Report) * sizeof(WCHAR)), &Written, NULL);
			CloseHandle(File);
		}
	}

	LocalFree(Report);
	return (int) min(Missing, 250);
}

//
// The task which runs this as SYSTEM can be started by every user, so what
// arrives here is not trusted. It must be a program, and Kex8 is only turned on
// for one file outside of Windows.
//
STATIC BOOLEAN IsAcceptableProgram(
	IN	PCWSTR	Program,
	IN	BOOLEAN	Enabled)
{
	PCWSTR Separator = wcsrchr(Program, L'\\');
	PCWSTR Name = Separator ? Separator + 1 : Program;
	size_t Length = wcslen(Name);
	WCHAR Directory[MAX_PATH];

	if (Length < 5 || Length >= 128 ||
		(_wcsicmp(Name + Length - 4, L".exe") != 0 && _wcsicmp(Name + Length - 4, L".msi") != 0) ||
		wcspbrk(Name, L"/:*?\"<>|") != NULL) {

		return FALSE;
	}

	if (Separator != NULL) {
		BOOLEAN DrivePath = (((Program[0] | 0x20) >= L'a' && (Program[0] | 0x20) <= L'z') && Program[1] == L':' && Program[2] == L'\\');
		BOOLEAN UncPath = (Program[0] == L'\\' && Program[1] == L'\\');

		if ((!DrivePath && !UncPath) || wcsstr(Program, L"\\..\\") != NULL || wcslen(Program) >= MAX_PATH) {
			return FALSE;
		}
	}

	if (!Enabled) {
		return TRUE;
	}

	if (Separator == NULL) {
		return FALSE;
	}

	// As in the Kex8 core, %SystemRoot%\Temp is not part of Windows.
	if (GetWindowsDirectoryW(Directory, ARRAYSIZE(Directory)) != 0) {
		size_t WindowsLength = wcslen(Directory);

		if (_wcsnicmp(Program, Directory, WindowsLength) == 0 && Program[WindowsLength] == L'\\' &&
			_wcsnicmp(Program + WindowsLength, L"\\Temp\\", 6) != 0) {

			return FALSE;
		}
	}

	return TRUE;
}

STATIC BOOLEAN ApplyConfiguration(
	IN	int		Argc,
	IN	LPWSTR	*Argv)
{
	PCWSTR Program;
	PCWSTR DWriteMode;
	BOOLEAN HaveEnabled;
	BOOLEAN Enabled;
	BOOLEAN Verbose;
	LONG WinVerSpoof;
	LONG DisableForChild;
	LONG EnableD3D12;
	LONG EnableVulkanSync2;
	LONG EnableVkd3d;
	int Index;

	WinVerSpoof = -1;
	DisableForChild = -1;
	EnableD3D12 = -1;
	EnableVulkanSync2 = -1;
	EnableVkd3d = -1;
	Program = NULL;
	DWriteMode = NULL;
	HaveEnabled = FALSE;
	Enabled = FALSE;
	Verbose = FALSE;

	for (Index = 1; Index < Argc; ++Index) {
		PCWSTR Arg = Argv[Index];

		if (_wcsnicmp(Arg, L"/EXE:", 5) == 0) {
			Program = Arg + 5;
		} else if (_wcsnicmp(Arg, L"/ENABLE:", 8) == 0) {
			Enabled = (Arg[8] != L'0');
			HaveEnabled = TRUE;
		} else if (_wcsnicmp(Arg, L"/VERBOSE:", 9) == 0) {
			Verbose = (Arg[9] != L'0');
		} else if (_wcsnicmp(Arg, L"/DWMODE:", 8) == 0) {
			DWriteMode = Arg + 8;
		} else if (_wcsnicmp(Arg, L"/NOCHILD:", 9) == 0) {
			DisableForChild = (Arg[9] != L'0') ? 1 : 0;
		} else if (_wcsnicmp(Arg, L"/D3D12:", 7) == 0) {
			EnableD3D12 = (Arg[7] != L'0') ? 1 : 0;
		} else if (_wcsnicmp(Arg, L"/VULKANSYNC2:", 13) == 0) {
			if (wcscmp(Arg + 13, L"1") == 0) {
				EnableVulkanSync2 = 1;
			} else if (wcscmp(Arg + 13, L"0") == 0) {
				EnableVulkanSync2 = 0;
			} else {
				return FALSE;
			}
		} else if (_wcsnicmp(Arg, L"/VKD3D:", 7) == 0) {
			if (wcscmp(Arg + 7, L"1") == 0) {
				EnableVkd3d = 1;
			} else if (wcscmp(Arg + 7, L"0") == 0) {
				EnableVkd3d = 0;
			} else {
				return FALSE;
			}
		} else if (_wcsnicmp(Arg, L"/WINVER:", 8) == 0) {
			WinVerSpoof = _wtol(Arg + 8);

			if (WinVerSpoof > 5) {
				WinVerSpoof = -1;
			}
		}
	}

	if (Program == NULL || !HaveEnabled) {
		return FALSE;
	}

	if (DWriteMode != NULL && _wcsicmp(DWriteMode, L"auto") != 0 &&
		_wcsicmp(DWriteMode, L"native") != 0 && _wcsicmp(DWriteMode, L"core") != 0) {

		return FALSE;
	}

	if (!IsAcceptableProgram(Program, Enabled)) {
		return FALSE;
	}

	if (wcschr(Program, L'\\') != NULL) {
		return IfeoApplyToFile(Program, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d);
	}

	return IfeoWriteEnabledState(Program, FALSE, FALSE, NULL, -1, -1, -1, -1, -1);
}

int WINAPI wWinMain(
	IN	HINSTANCE	InstanceHandle,
	IN	HINSTANCE	PreviousInstanceHandle,
	IN	PWSTR		CommandLine,
	IN	int			ShowCommand)
{
	int Argc;
	LPWSTR *Argv;
	BOOLEAN Success;

	UNREFERENCED_PARAMETER(PreviousInstanceHandle);
	UNREFERENCED_PARAMETER(CommandLine);
	UNREFERENCED_PARAMETER(ShowCommand);

	Success = FALSE;

	Argv = CommandLineToArgvW(GetCommandLineW(), &Argc);

	if (Argc >= 2) {
		if (_wcsnicmp(Argv[1], L"/MISSING:", 9) == 0) {
			int ExitCode = RunMissing(Argv[1] + 9, (Argc >= 3 && _wcsnicmp(Argv[2], L"/REPORT:", 8) == 0) ? Argv[2] + 8 : NULL);

			LocalFree(Argv);
			return ExitCode;
		} else if (_wcsnicmp(Argv[1], L"/CHECKDIR:", 10) == 0) {
			int ExitCode = RunCheck(Kex8CfgCheckFolder, Argv[1] + 10, (Argc >= 3 && _wcsnicmp(Argv[2], L"/REPORT:", 8) == 0) ? Argv[2] + 8 : NULL);

			LocalFree(Argv);
			return ExitCode;
		} else if (_wcsnicmp(Argv[1], L"/CHECK:", 7) == 0) {
			int ExitCode = RunCheck(Kex8CfgCheckProgram, Argv[1] + 7, (Argc >= 3 && _wcsnicmp(Argv[2], L"/REPORT:", 8) == 0) ? Argv[2] + 8 : NULL);

			LocalFree(Argv);
			return ExitCode;
		} else if (_wcsicmp(Argv[1], L"/REGISTER") == 0) {
			Success = Kex8CfgRegisterElevationTask();
		} else if (_wcsicmp(Argv[1], L"/UNREGISTER") == 0) {
			Success = Kex8CfgUnregisterElevationTask();
		} else {
			Success = ApplyConfiguration(Argc, Argv);
		}
	} else {
		//
		// No arguments: open the GUI. The IFEO writes need elevation, so
		// relaunch ourselves elevated first if necessary. In session 0 (the
		// scheduled task, started without arguments) nobody could see it.
		//

		DWORD SessionId = 0;

		if (ProcessIdToSessionId(GetCurrentProcessId(), &SessionId) && SessionId == 0) {
			return 1;
		}

		if (IfeoElevationRequired()) {
			WCHAR ExePath[MAX_PATH];

			if (GetModuleFileNameW(NULL, ExePath, ARRAYSIZE(ExePath))) {
				ShellExecuteW(NULL, L"runas", ExePath, NULL, NULL, SW_SHOWNORMAL);
			}
		} else {
			Kex8CfgOpenGUI(InstanceHandle);
		}

		Success = TRUE;
	}

	if (Argv != NULL) {
		LocalFree(Argv);
	}

	return Success ? 0 : 1;
}
