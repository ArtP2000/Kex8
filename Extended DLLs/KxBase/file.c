///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     file.c
//
// Abstract:
//
//     ANSI-to-Unicode helper used by the extended functions.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

PWSTR KxBaseFileNameAtoW(
	IN	PCSTR	Name)
{
	ANSI_STRING Ansi;
	UNICODE_STRING Wide;
	NTSTATUS Status;

	RtlInitAnsiString(&Ansi, Name);
	Status = RtlAnsiStringToUnicodeString(&Wide, &Ansi, TRUE);

	if (!NT_SUCCESS(Status)) {
		return NULL;
	}

	return Wide.Buffer;
}