#include "kxuserp.h"

//
// Feature staging stubs: every feature reports its default state
// and change notifications are never delivered.
//

FEATURE_ENABLED_STATE WINAPI GetFeatureEnabledState(
	IN	UINT32				FeatureId,
	IN	FEATURE_CHANGE_TIME	ChangeTime)
{
	return FEATURE_ENABLED_STATE_DEFAULT;
}

UINT32 WINAPI GetFeatureVariant(
	IN	UINT32				FeatureId,
	IN	FEATURE_CHANGE_TIME	ChangeTime,
	OUT	UINT32*				PayloadId,
	OUT	BOOL*				HasNotification)
{
	if (PayloadId) {
		*PayloadId = 0;
	}

	if (HasNotification) {
		*HasNotification = FALSE;
	}

	return 0;
}

VOID WINAPI RecordFeatureError(
	IN	UINT32					FeatureId,
	IN	const FEATURE_ERROR*	Error)
{
	return;
}

VOID WINAPI RecordFeatureUsage(
	IN	UINT32	FeatureId,
	IN	UINT32	Kind,
	IN	UINT32	Addend,
	IN	PCSTR	OriginName)
{
	return;
}

VOID WINAPI SubscribeFeatureStateChangeNotification(
	OUT	FEATURE_STATE_CHANGE_SUBSCRIPTION*	Subscription,
	IN	PFEATURE_STATE_CHANGE_CALLBACK		Callback,
	IN	PVOID								Context OPTIONAL)
{
	if (Subscription) {
		*Subscription = NULL;
	}
}

VOID WINAPI UnsubscribeFeatureStateChangeNotification(
	IN	FEATURE_STATE_CHANGE_SUBSCRIPTION	Subscription)
{
	return;
}
