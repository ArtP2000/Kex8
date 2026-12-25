///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     main.c
//
// Abstract:
//
//     KexPrep64 prepares a 64-bit child process of a 32-bit Kex8 program, which
//     the parent cannot do itself (see KxDll\childprep.c). It has no window and
//     lives for a few milliseconds.
//
//     Command line, after the program name:
//
//       <parent PID>|<child handle in the parent>|<WinDirNt>|<WinTempDirNt>
//       |<flags>|<Windows version>|<verbose>|<no TLS 1.3>|<D3D12>|<DirectWrite mode>
//
//     The numbers are hexadecimal; the last six are the settings the child
//     inherits (KEX8_INHERITED) and may be missing. The exit code is an NTSTATUS.
//
///////////////////////////////////////////////////////////////////////////////

#include <Kex8Nt.h>
#include <Kex8.h>
#include "..\KxDll\childprep.h"

//
// Returns the next |-separated field; *Text is left after it.
//
STATIC VOID NextField(
	IN OUT	PCWSTR			*Text,
	IN		PCWSTR			End,
	OUT		PUNICODE_STRING	Field)
{
	PCWSTR Start = *Text;
	PCWSTR Current = Start;

	while (Current < End && *Current != L'|') {
		++Current;
	}

	Field->Buffer = (PWSTR) Start;
	Field->Length = (USHORT) ((Current - Start) * sizeof(WCHAR));
	Field->MaximumLength = Field->Length;

	*Text = (Current < End) ? Current + 1 : End;
}

STATIC ULONG_PTR ParseHex(
	IN	PCUNICODE_STRING	Text)
{
	ULONG_PTR Value = 0;
	ULONG Index;

	for (Index = 0; Index < Text->Length / sizeof(WCHAR); ++Index) {
		WCHAR Ch = Text->Buffer[Index];

		Value <<= 4;
		Value |= (Ch >= L'a') ? (Ch - L'a' + 10) : (Ch >= L'A') ? (Ch - L'A' + 10) : (Ch - L'0');
	}

	return Value;
}

STATIC NTSTATUS Run(
	VOID)
{
	PUNICODE_STRING CommandLine;
	PCWSTR Current;
	PCWSTR End;
	UNICODE_STRING PidText;
	UNICODE_STRING HandleText;
	UNICODE_STRING WinDirNt;
	UNICODE_STRING WinTempDirNt;
	UNICODE_STRING Field;
	KEX8_INHERITED Inherited;
	CLIENT_ID ClientId;
	OBJECT_ATTRIBUTES Attributes;
	HANDLE Parent;
	HANDLE Child;
	NTSTATUS Status;

	CommandLine = &NtCurrentPeb()->ProcessParameters->CommandLine;
	Current = CommandLine->Buffer;
	End = Current + CommandLine->Length / sizeof(WCHAR);

	// The program name is quoted by the parent.
	if (Current < End && *Current == L'"') {
		++Current;

		while (Current < End && *Current != L'"') {
			++Current;
		}

		++Current;
	}

	while (Current < End && *Current == L' ') {
		++Current;
	}

	NextField(&Current, End, &PidText);
	NextField(&Current, End, &HandleText);
	NextField(&Current, End, &WinDirNt);
	NextField(&Current, End, &WinTempDirNt);

	NextField(&Current, End, &Field);
	Inherited.Flags = (ULONG) ParseHex(&Field);
	NextField(&Current, End, &Field);
	Inherited.WinVerSpoof = (ULONG) ParseHex(&Field);
	NextField(&Current, End, &Field);
	Inherited.Verbose = (ULONG) ParseHex(&Field);
	NextField(&Current, End, &Field);
	Inherited.DisableTls13 = (ULONG) ParseHex(&Field);
	NextField(&Current, End, &Field);
	Inherited.EnableD3D12 = (ULONG) ParseHex(&Field);
	NextField(&Current, End, &Field);
	Inherited.DWriteMode = (ULONG) ParseHex(&Field);

	ClientId.UniqueProcess = (HANDLE) ParseHex(&PidText);
	ClientId.UniqueThread = NULL;
	InitializeObjectAttributes(&Attributes, NULL, 0, NULL, NULL);

	Status = NtOpenProcess(&Parent, PROCESS_DUP_HANDLE, &Attributes, &ClientId);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = NtDuplicateObject(
		Parent,
		(HANDLE) ParseHex(&HandleText),
		NtCurrentProcess(),
		&Child,
		0,
		0,
		DUPLICATE_SAME_ACCESS);

	NtClose(Parent);

	if (!NT_SUCCESS(Status)) {
		return Status;
	}

	Status = KexPrepareChildProcess(Child, &WinDirNt, &WinTempDirNt, (Inherited.Flags & KEX8_INHERIT_PRESENT) ? &Inherited : NULL);
	NtClose(Child);
	return Status;
}

VOID KexPrepMain(
	VOID)
{
	NtTerminateProcess(NtCurrentProcess(), Run());
}
