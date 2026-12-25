///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     log.c
//
// Abstract:
//
//     The Kex8 log. Every message goes to two places:
//
//       - the debug output (DbgPrintEx), visible in DebugView with "Capture
//         Kernel" enabled, or in an attached debugger. The component/level
//         pair (IHVDRIVER, ERROR) is enabled by default on Windows 8.1;
//
//       - %AppData%\Kex8\<program>.log, plain UTF-8 text.
//
//     The extended DLLs write through the exported KexLogEvent instead of
//     implementing a log of their own.
//
//     The file is opened when the first message is written and stays open.
//     Each line is written by a single NtWriteFile at the end of the file, so
//     threads and processes writing to the same log need no lock and cannot
//     split each other's lines. A log which has grown past KEX_LOG_SIZE_LIMIT
//     is started over the next time a process opens it.
//
//     If the file cannot be created (no %APPDATA%, a sandboxed process...),
//     the file output is silently given up, and the debug output still works.
//
//     Format strings: %wZ for PUNICODE_STRING, %hZ for PANSI_STRING, %ws for
//     PCWSTR, %hs for PCSTR, %p for pointers. Plain %s means different things
//     in the narrow and wide formatters, so it must not be used.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxdllp.h"

#define KEX_LOG_MESSAGE_CCH		960
#define KEX_LOG_PREFIX_CCH		64
#define KEX_LOG_FORMAT_CCH		512
#define KEX_LOG_SIZE_LIMIT		(4 * 1024 * 1024)

//
// A UTF-16 code unit never takes more than 3 bytes of UTF-8.
//
#define KEX_LOG_LINE_BYTES		((KEX_LOG_PREFIX_CCH + KEX_LOG_MESSAGE_CCH) * 3 + 2)

typedef int (__cdecl *PKEX_VSNWPRINTF) (
	OUT	PWSTR	Buffer,
	IN	SIZE_T	BufferCch,
	IN	PCWSTR	Format,
	IN	va_list	Arguments);

//
// The file handle has three states: NULL (not opened yet), a real handle, and
// INVALID_HANDLE_VALUE (could not be opened; do not try again).
//
STATIC HANDLE volatile KexpLogFile = NULL;

//
// The import library of ntdll in SDK 8.1 does not have _vsnwprintf, although
// ntdll exports it.
//
STATIC PKEX_VSNWPRINTF KexpGetFormatter(
	VOID)
{
	STATIC PKEX_VSNWPRINTF Formatter = NULL;
	STATIC ANSI_STRING Name = RTL_CONSTANT_STRING("_vsnwprintf");
	PLDR_DATA_TABLE_ENTRY Ntdll;
	PVOID Address;

	if (Formatter == NULL) {
		Ntdll = KexFindLoadedModule(L"ntdll.dll");

		if (Ntdll != NULL && NT_SUCCESS(LdrGetProcedureAddress(Ntdll->DllBase, &Name, 0, &Address))) {
			Formatter = (PKEX_VSNWPRINTF) Address;
		}
	}

	return Formatter;
}

STATIC VOID KexpFormat(
	OUT	PWSTR	Buffer,
	IN	ULONG	BufferCch,
	IN	PCWSTR	Format,
	IN	va_list	Arguments)
{
	PKEX_VSNWPRINTF Formatter;
	int Cch;

	Buffer[0] = '\0';
	Formatter = KexpGetFormatter();

	if (Formatter == NULL) {
		return;
	}

	// Returns a negative value and leaves the text unterminated when truncating.
	Cch = Formatter(Buffer, BufferCch - 1, Format, Arguments);
	Buffer[(Cch < 0) ? (BufferCch - 1) : Cch] = '\0';
}

STATIC VOID KexpFormatV(
	OUT	PWSTR	Buffer,
	IN	ULONG	BufferCch,
	IN	PCWSTR	Format,
	IN	...)
{
	va_list Arguments;

	va_start(Arguments, Format);
	KexpFormat(Buffer, BufferCch, Format, Arguments);
	va_end(Arguments);
}

//
// The log is %AppData%\Kex8\<program>.log, <program> being the base name of the
// EXE without its extension.
//
// That folder belongs to the user, and Kex8 also runs in elevated programs, such
// as setups. A program of the same user without elevation could put a junction
// or a hard link there, and the elevated one would write, or cut off, a file it
// was never meant to touch. So the folders and the file are opened one by one,
// each relative to the one before, without following reparse points
// (FILE_OPEN_REPARSE_POINT), and nothing is written unless %AppData%, Kex8 and
// the log are a plain folder, a plain folder and a file with one name only.
//

//
// Whether a handle opened with FILE_OPEN_REPARSE_POINT is a plain folder or a
// file which has no other name.
//
STATIC BOOLEAN KexpIsPlainObject(
	IN	HANDLE	Handle,
	IN	BOOLEAN	Directory)
{
	IO_STATUS_BLOCK IoStatus;
	FILE_ATTRIBUTE_TAG_INFORMATION Tag;
	FILE_STANDARD_INFORMATION Standard;

	if (!NT_SUCCESS(NtQueryInformationFile(Handle, &IoStatus, &Tag, sizeof(Tag), FileAttributeTagInformation)) ||
		(Tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {

		return FALSE;
	}

	if (!NT_SUCCESS(NtQueryInformationFile(Handle, &IoStatus, &Standard, sizeof(Standard), FileStandardInformation)) ||
		Standard.Directory != Directory) {

		return FALSE;
	}

	return Directory || Standard.NumberOfLinks == 1;
}

STATIC NTSTATUS KexpOpenLogObject(
	OUT	PHANDLE				Handle,
	IN	HANDLE				Root OPTIONAL,
	IN	PUNICODE_STRING		Name,
	IN	BOOLEAN				Directory,
	IN	ULONG				Disposition,
	OUT	PIO_STATUS_BLOCK	IoStatus)
{
	OBJECT_ATTRIBUTES ObjectAttributes;
	NTSTATUS Status;

	InitializeObjectAttributes(&ObjectAttributes, Name, OBJ_CASE_INSENSITIVE, Root, NULL);

	//
	// FILE_WRITE_DATA is what allows the file to be cut off when it is too big.
	// Lines are still appended, because KexpWriteLine always writes at the end.
	//

	Status = NtCreateFile(
		Handle,
		// FILE_READ_ATTRIBUTES for FileAttributeTagInformation (KexpIsPlainObject).
		FILE_READ_ATTRIBUTES | SYNCHRONIZE |
			(Directory ? (FILE_LIST_DIRECTORY | FILE_TRAVERSE) : (FILE_APPEND_DATA | FILE_WRITE_DATA)),
		&ObjectAttributes,
		IoStatus,
		NULL,
		FILE_ATTRIBUTE_NORMAL,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		Disposition,
		(Directory ? FILE_DIRECTORY_FILE : FILE_NON_DIRECTORY_FILE) | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_REPARSE_POINT,
		NULL,
		0);

	if (NT_SUCCESS(Status) && !KexpIsPlainObject(*Handle, Directory)) {
		NtClose(*Handle);
		*Handle = NULL;
		Status = STATUS_ACCESS_DENIED;
	}

	return Status;
}

STATIC VOID KexpWriteAtEnd(
	IN	HANDLE	File,
	IN	PVOID	Data,
	IN	ULONG	Length)
{
	IO_STATUS_BLOCK IoStatus;
	LARGE_INTEGER Offset;

	Offset.HighPart = -1;
	Offset.LowPart = FILE_WRITE_TO_END_OF_FILE;

	NtWriteFile(File, NULL, NULL, NULL, &IoStatus, Data, Length, &Offset, NULL);
}

STATIC HANDLE KexpOpenLogFile(
	VOID)
{
	STATIC UNICODE_STRING AppDataName = RTL_CONSTANT_STRING(L"APPDATA");
	STATIC UNICODE_STRING FolderName = RTL_CONSTANT_STRING(L"Kex8");
	NTSTATUS Status;
	WCHAR AppDataBuffer[KEX8_PATH_CCH];
	WCHAR FileNameBuffer[KEX8_PATH_CCH];
	UNICODE_STRING AppData;
	UNICODE_STRING AppDataNt;
	UNICODE_STRING Program;
	UNICODE_STRING FileName;
	IO_STATUS_BLOCK IoStatus;
	FILE_STANDARD_INFORMATION Standard;
	HANDLE AppDataHandle = NULL;
	HANDLE FolderHandle = NULL;
	HANDLE File = NULL;
	BOOLEAN Empty;
	USHORT Index;

	AppData.Buffer = AppDataBuffer;
	AppData.Length = 0;
	AppData.MaximumLength = sizeof(AppDataBuffer) - sizeof(WCHAR);

	if (!NT_SUCCESS(RtlQueryEnvironmentVariable_U(NULL, &AppDataName, &AppData)) || AppData.Length == 0) {
		return INVALID_HANDLE_VALUE;
	}

	AppDataBuffer[AppData.Length / sizeof(WCHAR)] = '\0';

	// <program>.log
	KexGetBaseName(&NtCurrentPeb()->ProcessParameters->ImagePathName, &Program);

	for (Index = Program.Length / sizeof(WCHAR); Index > 0; --Index) {
		if (Program.Buffer[Index - 1] == '.') {
			Program.Length = (Index - 1) * sizeof(WCHAR);
			break;
		}
	}

	FileName.Buffer = FileNameBuffer;
	FileName.Length = 0;
	FileName.MaximumLength = sizeof(FileNameBuffer);

	if (Program.Length == 0 ||
		!NT_SUCCESS(RtlAppendUnicodeStringToString(&FileName, &Program)) ||
		!NT_SUCCESS(RtlAppendUnicodeToString(&FileName, L".log"))) {

		return INVALID_HANDLE_VALUE;
	}

	if (!RtlDosPathNameToNtPathName_U(AppDataBuffer, &AppDataNt, NULL, NULL)) {
		return INVALID_HANDLE_VALUE;
	}

	Status = KexpOpenLogObject(&AppDataHandle, NULL, &AppDataNt, TRUE, FILE_OPEN, &IoStatus);
	RtlFreeUnicodeString(&AppDataNt);

	if (NT_SUCCESS(Status)) {
		Status = KexpOpenLogObject(&FolderHandle, AppDataHandle, &FolderName, TRUE, FILE_OPEN_IF, &IoStatus);
		NtClose(AppDataHandle);
	}

	if (NT_SUCCESS(Status)) {
		Status = KexpOpenLogObject(&File, FolderHandle, &FileName, FALSE, FILE_OPEN_IF, &IoStatus);
		NtClose(FolderHandle);
	}

	if (!NT_SUCCESS(Status)) {
		return INVALID_HANDLE_VALUE;
	}

	//
	// Too big: start again. Only now, with the file known to be the log.
	//

	Empty = (IoStatus.Information == FILE_CREATED);

	if (NT_SUCCESS(NtQueryInformationFile(File, &IoStatus, &Standard, sizeof(Standard), FileStandardInformation))) {
		if (Standard.EndOfFile.QuadPart > KEX_LOG_SIZE_LIMIT) {
			FILE_END_OF_FILE_INFORMATION EndOfFile;

			EndOfFile.EndOfFile.QuadPart = 0;
			Empty = NT_SUCCESS(NtSetInformationFile(File, &IoStatus, &EndOfFile, sizeof(EndOfFile), FileEndOfFileInformation));
		} else if (Standard.EndOfFile.QuadPart == 0) {
			Empty = TRUE;
		}
	}

	//
	// The byte order mark makes Notepad of Windows 8.1 recognize the encoding
	// when the log contains nothing but a few non-English characters.
	//

	if (Empty) {
		STATIC UCHAR ByteOrderMark[] = { 0xEF, 0xBB, 0xBF };
		KexpWriteAtEnd(File, ByteOrderMark, sizeof(ByteOrderMark));
	}

	return File;
}

STATIC HANDLE KexpGetLogFile(
	VOID)
{
	HANDLE File;
	HANDLE Previous;

	// Only a handle which is set already; setting it is interlocked below.
#pragma warning(suppress: 28112)
	File = KexpLogFile;

	if (File != NULL) {
		return File;
	}

	File = KexpOpenLogFile();
	Previous = InterlockedCompareExchangePointer(&KexpLogFile, File, NULL);

	if (Previous != NULL) {
		// Another thread was faster.
		if (File != INVALID_HANDLE_VALUE) {
			NtClose(File);
		}

		return Previous;
	}

	return File;
}

//
// Appends Text to a UTF-8 buffer and returns the number of bytes written.
//
STATIC ULONG KexpAppendUtf8(
	OUT	PCHAR	Utf8,
	IN	ULONG	Utf8Size,
	IN	PCWSTR	Text,
	IN	ULONG	TextCch)
{
	NTSTATUS Status;
	ULONG Written;

	Written = 0;
	Status = RtlUnicodeToUTF8N(Utf8, Utf8Size, &Written, Text, TextCch * sizeof(WCHAR));

	// An unpaired surrogate is converted to U+FFFD and reported like this.
	if (!NT_SUCCESS(Status) && Status != STATUS_SOME_NOT_MAPPED) {
		return 0;
	}

	return Written;
}

//
// Writes "2026-11-08 12:34:56.789 [pid:tid] Component: Message" to the file.
//
STATIC VOID KexpWriteLine(
	IN	PCWSTR	Component,
	IN	PCWSTR	Message)
{
	HANDLE File;
	LARGE_INTEGER SystemTime;
	LARGE_INTEGER LocalTime;
	TIME_FIELDS Time;
	WCHAR Prefix[KEX_LOG_PREFIX_CCH];
	CHAR Line[KEX_LOG_LINE_BYTES];
	ULONG Cch;
	ULONG Length;

	File = KexpGetLogFile();

	if (File == INVALID_HANDLE_VALUE) {
		return;
	}

	NtQuerySystemTime(&SystemTime);

	if (!NT_SUCCESS(RtlSystemTimeToLocalTime(&SystemTime, &LocalTime))) {
		LocalTime = SystemTime;
	}

	RtlTimeToTimeFields(&LocalTime, &Time);

	KexpFormatV(
		Prefix,
		ARRAYSIZE(Prefix),
		L"%04hd-%02hd-%02hd %02hd:%02hd:%02hd.%03hd [%lu:%lu] %ws: ",
		Time.Year, Time.Month, Time.Day,
		Time.Hour, Time.Minute, Time.Second, Time.Milliseconds,
		KEX_CURRENT_PROCESS_ID(),
		KEX_CURRENT_THREAD_ID(),
		Component);

	for (Cch = 0; Prefix[Cch] != '\0'; ++Cch);
	Length = KexpAppendUtf8(Line, sizeof(Line), Prefix, Cch);

	//
	// The messages of KexLog end with a line break, which is the debug output
	// convention. The file uses CRLF, whatever the message had.
	//

	for (Cch = 0; Message[Cch] != '\0'; ++Cch);

	while (Cch > 0 && (Message[Cch - 1] == '\n' || Message[Cch - 1] == '\r')) {
		--Cch;
	}

	Length += KexpAppendUtf8(Line + Length, sizeof(Line) - 2 - Length, Message, Cch);

	Line[Length++] = '\r';
	Line[Length++] = '\n';

	KexpWriteAtEnd(File, Line, Length);
}

//
// Used by KxDll itself. The format is narrow, as it is also given to DbgPrint.
//
VOID __cdecl KexLog(
	IN	PCSTR	Format,
	IN	...)
{
	va_list Arguments;
	WCHAR WideFormat[KEX_LOG_FORMAT_CCH];
	WCHAR Message[KEX_LOG_MESSAGE_CCH];
	ULONG Index;

	va_start(Arguments, Format);
	vDbgPrintExWithPrefix("[Kex8] ", DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, Format, Arguments);
	va_end(Arguments);

	// Format strings are plain ASCII.
	for (Index = 0; Format[Index] != '\0' && Index < ARRAYSIZE(WideFormat) - 1; ++Index) {
		WideFormat[Index] = (WCHAR) (UCHAR) Format[Index];
	}

	WideFormat[Index] = '\0';

	va_start(Arguments, Format);
	KexpFormat(Message, ARRAYSIZE(Message), WideFormat, Arguments);
	va_end(Arguments);

	KexpWriteLine(L"KxDll", Message);
}

//
// Exported for the extended DLLs. Component is the name of the DLL ("KxDw").
//
VOID __cdecl KexLogEvent(
	IN	PCWSTR	Component,
	IN	PCWSTR	Format,
	IN	...)
{
	va_list Arguments;
	WCHAR Message[KEX_LOG_MESSAGE_CCH];

	va_start(Arguments, Format);
	KexpFormat(Message, ARRAYSIZE(Message), Format, Arguments);
	va_end(Arguments);

	DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "[Kex8] %ws: %ws\n", Component, Message);

	KexpWriteLine(Component, Message);
}

//
// Lets the extended DLLs skip expensive messages (KEX_Verbose=1 in the IFEO key
// of the program).
//
BOOLEAN NTAPI KexLogIsVerbose(
	VOID)
{
	return (KexData.Verbose != 0);
}
