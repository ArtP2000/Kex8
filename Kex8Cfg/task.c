///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     task.c
//
// Abstract:
//
//     Registration of the "Kex8 Configuration Elevation Task" scheduled task.
//     The task runs Kex8Cfg.exe as LOCAL SYSTEM so the unelevated shell
//     extension can write IFEO without a UAC prompt. $(Arg0) is substituted at
//     run time through IRegisteredTask::Run.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <wchar.h>

#include <oleauto.h>
#define COBJMACROS
#include <taskschd.h>

#define KEX8_TASK_NAME	L"Kex8 Configuration Elevation Task"
#define KEX8_TASK_SDDL	L"O:BAG:BAD:AI(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGX;;;BU)"

#ifndef STATIC
#  define STATIC static
#endif

#define SAFE_RELEASE(Ptr)	do { if (Ptr) { (Ptr)->lpVtbl->Release(Ptr); (Ptr) = NULL; } } while (0)

//
// Build the task XML. KexDir is the directory containing Kex8Cfg.exe.
//
STATIC BOOLEAN BuildTaskXml(
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch,
	IN	PCWSTR	KexDir)
{
	return (swprintf_s(Buffer, BufferCch,
		L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
		L"<Task version=\"1.3\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
		L"<RegistrationInfo><Author>Kex8</Author><Source>Kex8</Source>"
		L"<Description>Kex8 configuration elevation task (run on-demand, no UAC prompt).</Description></RegistrationInfo>"
		L"<Triggers />"
		L"<Principals><Principal><UserId>S-1-5-18</UserId><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
		L"<Settings>"
		L"<MultipleInstancesPolicy>Parallel</MultipleInstancesPolicy>"
		L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
		L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
		L"<AllowHardTerminate>true</AllowHardTerminate>"
		L"<StartWhenAvailable>false</StartWhenAvailable>"
		L"<RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>"
		L"<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
		L"<AllowStartOnDemand>true</AllowStartOnDemand>"
		L"<Enabled>true</Enabled>"
		L"<Hidden>false</Hidden>"
		L"<RunOnlyIfIdle>false</RunOnlyIfIdle>"
		L"<DisallowStartOnRemoteAppSession>false</DisallowStartOnRemoteAppSession>"
		L"<UseUnifiedSchedulingEngine>false</UseUnifiedSchedulingEngine>"
		L"<WakeToRun>false</WakeToRun>"
		L"<ExecutionTimeLimit>PT1H</ExecutionTimeLimit>"
		L"<Priority>7</Priority>"
		L"</Settings>"
		L"<Actions><Exec>"
		L"<Command>%s\\Kex8Cfg.exe</Command>"
		L"<Arguments>$(Arg0)</Arguments>"
		L"<WorkingDirectory>%s</WorkingDirectory>"
		L"</Exec></Actions>"
		L"</Task>",
		KexDir, KexDir) >= 0);
}

//
// Strip the file name from a full path, leaving the directory.
//
STATIC VOID GetDirectoryOf(
	IN	PCWSTR	FullPath,
	OUT	PWSTR	Directory,
	IN	DWORD	DirectoryCch)
{
	PCWSTR Sep = wcsrchr(FullPath, L'\\');

	if (Sep != NULL) {
		size_t Length = (size_t) (Sep - FullPath);

		if (Length < DirectoryCch) {
			wcsncpy_s(Directory, DirectoryCch, FullPath, Length);
			Directory[Length] = L'\0';
			return;
		}
	}

	Directory[0] = L'\0';
}

BOOLEAN Kex8CfgRegisterElevationTask(
	VOID)
{
	WCHAR ExePath[MAX_PATH];
	WCHAR KexDir[MAX_PATH];
	WCHAR Xml[4096];
	HRESULT Result;
	ITaskService *TaskService;
	ITaskFolder *TaskFolder;
	IRegisteredTask *Task;
	VARIANT VariantNull;
	VARIANT VariantSddl;
	BSTR XmlBstr;
	BSTR PathBstr;
	BOOLEAN Success;

	Success = FALSE;
	TaskService = NULL;
	TaskFolder = NULL;
	Task = NULL;
	XmlBstr = NULL;
	PathBstr = NULL;

	ZeroMemory(&VariantNull, sizeof(VariantNull));
	ZeroMemory(&VariantSddl, sizeof(VariantSddl));

	if (!GetModuleFileNameW(NULL, ExePath, ARRAYSIZE(ExePath))) {
		return FALSE;
	}

	GetDirectoryOf(ExePath, KexDir, ARRAYSIZE(KexDir));

	if (!BuildTaskXml(Xml, ARRAYSIZE(Xml), KexDir)) {
		return FALSE;
	}

	VariantSddl.vt = VT_BSTR;
	VariantSddl.bstrVal = SysAllocString(KEX8_TASK_SDDL);

	Result = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

	if (FAILED(Result)) {
		VariantClear(&VariantSddl);
		return FALSE;
	}

	Result = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **) &TaskService);

	if (SUCCEEDED(Result)) {
		Result = ITaskService_Connect(TaskService, VariantNull, VariantNull, VariantNull, VariantNull);

		if (SUCCEEDED(Result)) {
			Result = ITaskService_GetFolder(TaskService, L"\\", &TaskFolder);

			if (SUCCEEDED(Result)) {
				XmlBstr = SysAllocString(Xml);
				PathBstr = SysAllocString(KEX8_TASK_NAME);

				Result = ITaskFolder_RegisterTask(
					TaskFolder,
					PathBstr,
					XmlBstr,
					TASK_CREATE_OR_UPDATE,
					VariantNull,
					VariantNull,
					TASK_LOGON_GROUP,
					VariantSddl,
					&Task);

				Success = SUCCEEDED(Result);
			}
		}
	}

	SAFE_RELEASE(Task);
	SAFE_RELEASE(TaskFolder);
	SAFE_RELEASE(TaskService);

	if (PathBstr) SysFreeString(PathBstr);
	if (XmlBstr) SysFreeString(XmlBstr);
	VariantClear(&VariantSddl);

	CoUninitialize();

	return Success;
}

BOOLEAN Kex8CfgUnregisterElevationTask(
	VOID)
{
	HRESULT Result;
	ITaskService *TaskService;
	ITaskFolder *TaskFolder;
	VARIANT VariantNull;
	BSTR NameBstr;
	BOOLEAN Success;

	Success = FALSE;
	TaskService = NULL;
	TaskFolder = NULL;
	NameBstr = NULL;

	ZeroMemory(&VariantNull, sizeof(VariantNull));

	Result = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

	if (FAILED(Result)) {
		return FALSE;
	}

	Result = CoCreateInstance(&CLSID_TaskScheduler, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskService, (void **) &TaskService);

	if (SUCCEEDED(Result)) {
		Result = ITaskService_Connect(TaskService, VariantNull, VariantNull, VariantNull, VariantNull);

		if (SUCCEEDED(Result)) {
			Result = ITaskService_GetFolder(TaskService, L"\\", &TaskFolder);

			if (SUCCEEDED(Result)) {
				NameBstr = SysAllocString(KEX8_TASK_NAME);
				Result = ITaskFolder_DeleteTask(TaskFolder, NameBstr, 0);

				Success = SUCCEEDED(Result) || (Result == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND));
			}
		}
	}

	SAFE_RELEASE(TaskFolder);
	SAFE_RELEASE(TaskService);

	if (NameBstr) SysFreeString(NameBstr);

	CoUninitialize();

	return Success;
}
