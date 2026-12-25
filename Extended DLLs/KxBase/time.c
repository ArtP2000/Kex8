///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     time.c
//
// Abstract:
//
//     QueryInterruptTime / QueryInterruptTimePrecise /
//     QueryUnbiasedInterruptTimePrecise (Windows 10).
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

typedef struct _KSYSTEM_TIME {
	ULONG	LowPart;
	LONG	High1Time;
	LONG	High2Time;
} KSYSTEM_TIME, *PKSYSTEM_TIME;

KXBASEAPI VOID WINAPI QueryInterruptTime(
	OUT	PULONGLONG	InterruptTime)
{
	volatile KSYSTEM_TIME *Time;
	ULONG High;
	ULONG Low;

	Time = (volatile KSYSTEM_TIME *) ((PBYTE) SharedUserData + 0x08);

	do {
		High = Time->High1Time;
		Low = Time->LowPart;
	} while (High != Time->High2Time);

	*InterruptTime = ((ULONGLONG) High << 32) | Low;
}

KXBASEAPI VOID WINAPI QueryInterruptTimePrecise(
	OUT	PULONGLONG	InterruptTimePrecise)
{
	QueryInterruptTime(InterruptTimePrecise);
}

KXBASEAPI VOID WINAPI QueryUnbiasedInterruptTimePrecise(
	OUT	PULONGLONG	UnbiasedInterruptTimePrecise)
{
	QueryUnbiasedInterruptTime(UnbiasedInterruptTimePrecise);
}