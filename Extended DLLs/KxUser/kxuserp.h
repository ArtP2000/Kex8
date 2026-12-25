#pragma once

#include <Windows.h>
#include <ShellScalingApi.h>
#include <KexTypes.h>

//
// Goes after an Ext_ function. The /export directive in forwards.c names it
// without the __stdcall decoration of x86, which the linker only resolves in
// .def files. ArgumentBytes is the size of the parameters of the function.
//

#ifdef _M_X64
#  define KEX_REPLACEMENT(Name, ArgumentBytes)
#else
#  define KEX_REPLACEMENT(Name, ArgumentBytes) \
	__pragma(comment(linker, "/alternatename:" #Name "=_" #Name "@" #ArgumentBytes))
#endif

//
// DPI awareness contexts (Windows 10 1607+).
// Windows SDK 10.0.14393+ declares these in windef.h; define them only for older SDKs.
//

#ifndef _DPI_AWARENESS_CONTEXTS_
#define _DPI_AWARENESS_CONTEXTS_

DECLARE_HANDLE(DPI_AWARENESS_CONTEXT);

typedef enum DPI_AWARENESS {
	DPI_AWARENESS_INVALID = -1,
	DPI_AWARENESS_UNAWARE = 0,
	DPI_AWARENESS_SYSTEM_AWARE = 1,
	DPI_AWARENESS_PER_MONITOR_AWARE = 2
} DPI_AWARENESS;

#define DPI_AWARENESS_CONTEXT_UNAWARE				((DPI_AWARENESS_CONTEXT) -1)
#define DPI_AWARENESS_CONTEXT_SYSTEM_AWARE			((DPI_AWARENESS_CONTEXT) -2)
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE		((DPI_AWARENESS_CONTEXT) -3)
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2	((DPI_AWARENESS_CONTEXT) -4)
#define DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED		((DPI_AWARENESS_CONTEXT) -5)

typedef enum DPI_HOSTING_BEHAVIOR {
	DPI_HOSTING_BEHAVIOR_INVALID = -1,
	DPI_HOSTING_BEHAVIOR_DEFAULT = 0,
	DPI_HOSTING_BEHAVIOR_MIXED = 1
} DPI_HOSTING_BEHAVIOR;

#endif // _DPI_AWARENESS_CONTEXTS_

// Windows SDK 10.0.10240+ declares this in ShellScalingApi.h.
#ifndef SHELL_UI_COMPONENT_ENUMS_DECLARED
#define SHELL_UI_COMPONENT_ENUMS_DECLARED
typedef enum {
	SHELL_UI_COMPONENT_TASKBARS = 0,
	SHELL_UI_COMPONENT_NOTIFICATIONAREA = 1,
	SHELL_UI_COMPONENT_DESKBAND = 2
} SHELL_UI_COMPONENT;
#endif

// DPI_AWARENESS_CONTEXT is a handle type, so switch on its integer value.
#define DPI_CTX(ctx)					((LONG_PTR) (ctx))
#define DPI_CTX_UNAWARE					(-1)
#define DPI_CTX_SYSTEM_AWARE			(-2)
#define DPI_CTX_PER_MONITOR_AWARE		(-3)
#define DPI_CTX_PER_MONITOR_AWARE_V2	(-4)
#define DPI_CTX_UNAWARE_GDISCALED		(-5)

//
// Process UI context (undocumented).
//

typedef enum _PROCESS_UICONTEXT {
	PROCESS_UICONTEXT_DESKTOP,
	PROCESS_UICONTEXT_IMMERSIVE,
	PROCESS_UICONTEXT_IMMERSIVE_BROKER,
	PROCESS_UICONTEXT_IMMERSIVE_BROWSER
} TYPEDEF_TYPE_NAME(PROCESS_UICONTEXT);

#define PROCESS_UIF_NONE					0
#define PROCESS_UIF_AUTHORING_MODE			1
#define PROCESS_UIF_RESTRICTIONS_DISABLED	2

typedef struct _PROCESS_UICONTEXT_INFORMATION {
	PROCESS_UICONTEXT	UIContext;
	ULONG				Flags;		// PROCESS_UIF_*
} TYPEDEF_TYPE_NAME(PROCESS_UICONTEXT_INFORMATION);

//
// Feature staging (Windows 10).
//

DECLARE_HANDLE(FEATURE_STATE_CHANGE_SUBSCRIPTION);

typedef void WINAPI FEATURE_STATE_CHANGE_CALLBACK(void*);
typedef FEATURE_STATE_CHANGE_CALLBACK* PFEATURE_STATE_CHANGE_CALLBACK;

typedef struct _FEATURE_ERROR {
	HRESULT	hr;
	UINT16	lineNumber;
	PCSTR	file;
	PCSTR	process;
	PCSTR	module;
	UINT32	callerReturnAddressOffset;
	PCSTR	callerModule;
	PCSTR	message;
	UINT16	originLineNumber;
	PCSTR	originFile;
	PCSTR	originModule;
	UINT32	originCallerReturnAddressOffset;
	PCSTR	originCallerModule;
	PCSTR	originName;
} TYPEDEF_TYPE_NAME(FEATURE_ERROR);

typedef enum _FEATURE_CHANGE_TIME {
	FEATURE_CHANGE_TIME_READ = 0,
	FEATURE_CHANGE_TIME_MODULE_RELOAD = 1,
	FEATURE_CHANGE_TIME_SESSION = 2,
	FEATURE_CHANGE_TIME_REBOOT = 3
} TYPEDEF_TYPE_NAME(FEATURE_CHANGE_TIME);

typedef enum _FEATURE_ENABLED_STATE {
	FEATURE_ENABLED_STATE_DEFAULT = 0,
	FEATURE_ENABLED_STATE_DISABLED = 1,
	FEATURE_ENABLED_STATE_ENABLED = 2
} TYPEDEF_TYPE_NAME(FEATURE_ENABLED_STATE);

//
// Functions implemented in this library and used internally.
//

UINT WINAPI GetDpiForSystem(VOID);
