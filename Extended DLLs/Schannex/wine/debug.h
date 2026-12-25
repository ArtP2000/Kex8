#pragma once
#include <stdio.h>
#define WINE_DEFAULT_DEBUG_CHANNEL(x)
#define CP_UNIXCP CP_ACP
#define TRACE(...) ((void) 0)
#define WARN(...) ((void) 0)
#define FIXME(...) ((void) 0)
#define debugstr_a(x) ""
#define debugstr_w(x) ""
static __inline void schan_err(const char *format, ...)
{
	char text[256];
	va_list arguments;
	va_start(arguments, format);
	_vsnprintf(text, sizeof(text) - 1, format, arguments);
	text[sizeof(text) - 1] = 0;
	va_end(arguments);

	/* In the log of the program, if Kex8 is active in it. */
	{
		typedef VOID (__cdecl *PKEX_LOG_EVENT)(PCWSTR, PCWSTR, ...);
		HMODULE kxdll = GetModuleHandleA("kxdll.dll");
		PKEX_LOG_EVENT log_event = kxdll ? (PKEX_LOG_EVENT) GetProcAddress(kxdll, "KexLogEvent") : NULL;

		if (log_event)
			log_event(L"schannex", L"%hs", text);
		else
			OutputDebugStringA(text);
	}
}
#define ERR schan_err
