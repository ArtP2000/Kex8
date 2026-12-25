///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     uiacore.c
//
// Abstract:
//
//     Windows 10 UIAutomationCore functions which Windows 8.1 does not have.
//     They are exported by kxuia.def; everything else is forwarded by
//     forwards.c to the real uiautomationcore.dll. The stubs return E_NOTIMPL:
//     a program calling them gets a clean failure instead of a missing import.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxuiap.h"

HRESULT WINAPI UiaRaiseNotificationEvent(
	IN	void					*provider,
	IN	NotificationKind		notificationKind,
	IN	NotificationProcessing	notificationProcessing,
	IN	BSTR					displayString OPTIONAL,
	IN	BSTR					activityId)
{
	UNREFERENCED_PARAMETER(provider);
	UNREFERENCED_PARAMETER(notificationKind);
	UNREFERENCED_PARAMETER(notificationProcessing);
	UNREFERENCED_PARAMETER(displayString);
	UNREFERENCED_PARAMETER(activityId);

	return E_NOTIMPL;
}

HRESULT WINAPI UiaRaiseChangesEvent(
	IN	void			*provider,
	IN	int				eventIdCount,
	IN	UiaChangeInfo	*uiaChanges)
{
	UNREFERENCED_PARAMETER(provider);
	UNREFERENCED_PARAMETER(eventIdCount);
	UNREFERENCED_PARAMETER(uiaChanges);

	return E_NOTIMPL;
}

HRESULT WINAPI UiaRaiseActiveTextPositionChangedEvent(
	IN	void	*provider,
	IN	void	*textRange)
{
	UNREFERENCED_PARAMETER(provider);
	UNREFERENCED_PARAMETER(textRange);

	return E_NOTIMPL;
}
