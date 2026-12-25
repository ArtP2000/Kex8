///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     main.c
//
// Abstract:
//
//     Kex8Svc removes the check of the subsystem version (KxDll\cpiwbypa.c) from
//     processes which Kex8 cannot enter when they start:
//
//       - The Application Information service, which creates the programs started
//         with "Run as administrator". It lives in a svchost.exe shared with other
//         services, and an IFEO entry would reach every svchost.exe.
//
//       - The Explorer which is already running when Kex8 is installed. Any later
//         one has the IFEO entry.
//
//     Nothing is polled. The service depends on Application Information, so the
//     Service Control Manager has started that one by the time this one runs, and
//     a change of its state is reported by NotifyServiceStatusChange. Only if that
//     stops working is the service opened again, a few seconds later.
//
//     kernel32 and kernelbase are at the same address in all 64-bit processes,
//     unless something else happened to occupy it. So the places to change are
//     found in this process, and in another process only a place which still
//     holds the expected value is changed.
//
///////////////////////////////////////////////////////////////////////////////

#include <Windows.h>
#include <TlHelp32.h>

#define STATIC static

#define KEX_SERVICE_NAME			L"Kex8Svc"
#define USER_NT_MAJOR_VERSION		0x7FFE026C
#define USER_NT_MINOR_VERSION		0x7FFE0270
#define USER_NUMBER_OF_PAGES		0x7FFE02E8
#define MAX_PATCH_SITES				8
#define RETRY_DELAY_MS				5000

// elevate.c
VOID KexSvcStartElevation(IN HANDLE StopEvent);
VOID KexSvcStopElevation(VOID);

STATIC SERVICE_STATUS_HANDLE g_StatusHandle;
STATIC HANDLE g_StopEvent;
STATIC ULONG *g_Sites[MAX_PATCH_SITES];
STATIC ULONG g_SiteCount;

STATIC VOID ReportStatus(
	IN	DWORD	State)
{
	SERVICE_STATUS Status;

	ZeroMemory(&Status, sizeof(Status));
	Status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
	Status.dwCurrentState = State;
	Status.dwControlsAccepted = (State == SERVICE_RUNNING) ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
	SetServiceStatus(g_StatusHandle, &Status);
}

STATIC DWORD WINAPI ServiceControl(
	IN	DWORD	Control,
	IN	DWORD	EventType,
	IN	LPVOID	EventData,
	IN	LPVOID	Context)
{
	UNREFERENCED_PARAMETER(EventType);
	UNREFERENCED_PARAMETER(EventData);
	UNREFERENCED_PARAMETER(Context);

	if (Control == SERVICE_CONTROL_STOP || Control == SERVICE_CONTROL_SHUTDOWN) {
		ReportStatus(SERVICE_STOP_PENDING);
		SetEvent(g_StopEvent);
	}

	return NO_ERROR;
}

STATIC VOID FindSitesIn(
	IN	PCWSTR	ModuleName)
{
	PBYTE Base;
	PIMAGE_NT_HEADERS Headers;
	PIMAGE_SECTION_HEADER Section;
	WORD Index;

	Base = (PBYTE) GetModuleHandleW(ModuleName);

	if (Base == NULL) {
		return;
	}

	Headers = (PIMAGE_NT_HEADERS) (Base + ((PIMAGE_DOS_HEADER) Base)->e_lfanew);
	Section = IMAGE_FIRST_SECTION(Headers);

	for (Index = 0; Index < Headers->FileHeader.NumberOfSections; ++Index, ++Section) {
		PBYTE Current;
		PBYTE End;

		if (Section->Name[0] != '.' || Section->Name[1] != 't' || Section->Name[2] != 'e' ||
			Section->Name[3] != 'x' || Section->Name[4] != 't' || Section->Name[5] != '\0') {

			continue;
		}

		Current = Base + Section->VirtualAddress;
		End = Current + min(Section->Misc.VirtualSize, Section->SizeOfRawData) - sizeof(ULONG);

		for (; Current <= End && g_SiteCount < MAX_PATCH_SITES; ++Current) {
			ULONG Value = *(ULONG UNALIGNED *) Current;

			if (Value == USER_NT_MAJOR_VERSION || Value == USER_NT_MINOR_VERSION) {
				g_Sites[g_SiteCount++] = (ULONG *) Current;
				Current += sizeof(ULONG) - 1;
			}
		}

		break;
	}
}

STATIC VOID PatchProcess(
	IN	DWORD	ProcessId)
{
	HANDLE Process;
	BOOL Wow64;
	ULONG Index;

	Process = OpenProcess(
		PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_LIMITED_INFORMATION,
		FALSE,
		ProcessId);

	if (Process == NULL) {
		return;
	}

	if (IsWow64Process(Process, &Wow64) && !Wow64) {
		for (Index = 0; Index < g_SiteCount; ++Index) {
			ULONG Value = 0;
			ULONG NewValue = USER_NUMBER_OF_PAGES;
			DWORD OldProtect;
			SIZE_T Count;

			if (!ReadProcessMemory(Process, g_Sites[Index], &Value, sizeof(Value), &Count) ||
				(Value != USER_NT_MAJOR_VERSION && Value != USER_NT_MINOR_VERSION)) {

				continue;
			}

			if (VirtualProtectEx(Process, g_Sites[Index], sizeof(ULONG), PAGE_EXECUTE_READWRITE, &OldProtect)) {
				WriteProcessMemory(Process, g_Sites[Index], &NewValue, sizeof(NewValue), &Count);
				VirtualProtectEx(Process, g_Sites[Index], sizeof(ULONG), OldProtect, &OldProtect);
				FlushInstructionCache(Process, g_Sites[Index], sizeof(ULONG));
			}
		}
	}

	CloseHandle(Process);
}

STATIC VOID PatchRunningExplorers(
	VOID)
{
	HANDLE Snapshot;
	PROCESSENTRY32W Entry;

	Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

	if (Snapshot == INVALID_HANDLE_VALUE) {
		return;
	}

	Entry.dwSize = sizeof(Entry);

	if (Process32FirstW(Snapshot, &Entry)) {
		do {
			if (lstrcmpiW(Entry.szExeFile, L"explorer.exe") == 0) {
				PatchProcess(Entry.th32ProcessID);
			}
		} while (Process32NextW(Snapshot, &Entry));
	}

	CloseHandle(Snapshot);
}

STATIC VOID CALLBACK OnStateChanged(
	IN	PVOID	Parameter)
{
	// Only here to end the alertable wait below.
	UNREFERENCED_PARAMETER(Parameter);
}

//
// A state in the mask which is the current state would be reported at once, for
// ever. So the mask always asks for a state which it has not reached yet.
//
STATIC VOID WatchApplicationInformation(
	IN	SC_HANDLE	Service)
{
	for (;;) {
		SERVICE_STATUS_PROCESS Status;
		SERVICE_NOTIFYW Notify;
		DWORD Needed;
		DWORD Mask;
		DWORD Result;

		if (!QueryServiceStatusEx(Service, SC_STATUS_PROCESS_INFO, (LPBYTE) &Status, sizeof(Status), &Needed)) {
			return;
		}

		if (Status.dwProcessId != 0) {
			PatchProcess(Status.dwProcessId);
		}

		switch (Status.dwCurrentState) {
		case SERVICE_RUNNING:
			Mask = SERVICE_NOTIFY_STOP_PENDING | SERVICE_NOTIFY_STOPPED;
			break;
		case SERVICE_STOPPED:
			Mask = SERVICE_NOTIFY_START_PENDING | SERVICE_NOTIFY_RUNNING;
			break;
		case SERVICE_START_PENDING:
			Mask = SERVICE_NOTIFY_RUNNING | SERVICE_NOTIFY_STOPPED;
			break;
		default:
			Mask = SERVICE_NOTIFY_RUNNING | SERVICE_NOTIFY_STOPPED | SERVICE_NOTIFY_START_PENDING;
			break;
		}

		ZeroMemory(&Notify, sizeof(Notify));
		Notify.dwVersion = SERVICE_NOTIFY_STATUS_CHANGE;
		Notify.pfnNotifyCallback = OnStateChanged;

		Result = NotifyServiceStatusChangeW(Service, Mask, &Notify);

		if (Result != ERROR_SUCCESS) {
			return;
		}

		if (WaitForSingleObjectEx(g_StopEvent, INFINITE, TRUE) != WAIT_IO_COMPLETION) {
			return;
		}
	}
}

STATIC VOID WINAPI ServiceMain(
	IN	DWORD	ArgumentCount,
	IN	PWSTR	*Arguments)
{
	SC_HANDLE Manager;
	SC_HANDLE Service;

	UNREFERENCED_PARAMETER(ArgumentCount);
	UNREFERENCED_PARAMETER(Arguments);

	g_StatusHandle = RegisterServiceCtrlHandlerExW(KEX_SERVICE_NAME, ServiceControl, NULL);

	if (g_StatusHandle == NULL) {
		return;
	}

	g_StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

	if (g_StopEvent != NULL) {
		ReportStatus(SERVICE_RUNNING);

		// Kex8 for the programs which Kex8 programs start elevated (elevate.c).
		KexSvcStartElevation(g_StopEvent);

		FindSitesIn(L"kernelbase.dll");
		FindSitesIn(L"kernel32.dll");
		PatchRunningExplorers();

		do {
			Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);

			if (Manager != NULL) {
				Service = OpenServiceW(Manager, L"Appinfo", SERVICE_QUERY_STATUS);

				if (Service != NULL) {
					WatchApplicationInformation(Service);
					CloseServiceHandle(Service);
				}

				CloseServiceHandle(Manager);
			}
		} while (WaitForSingleObject(g_StopEvent, RETRY_DELAY_MS) == WAIT_TIMEOUT);

		KexSvcStopElevation();
		CloseHandle(g_StopEvent);
	}

	ReportStatus(SERVICE_STOPPED);
}

VOID WINAPI KexSvcMain(
	VOID)
{
	WCHAR Name[] = KEX_SERVICE_NAME;
	SERVICE_TABLE_ENTRYW Table[2];

	Table[0].lpServiceName = Name;
	Table[0].lpServiceProc = ServiceMain;
	Table[1].lpServiceName = NULL;
	Table[1].lpServiceProc = NULL;

	ExitProcess(StartServiceCtrlDispatcherW(Table) ? 0 : GetLastError());
}
