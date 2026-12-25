///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     console.c
//
// Abstract:
//
//     Virtual terminal sequences on the console of Windows 8.1, which only
//     arrived with Windows 10. Ported from VxKex NEXT (conansi.c and consup.c, by
//     vxiiduu).
//
//     A program turns them on with ENABLE_VIRTUAL_TERMINAL_PROCESSING. From then
//     on, what it writes to the console is split at the escape sequences, and
//     those are carried out with the ordinary console functions. The differences
//     from VxKex NEXT, which come from Windows 8.1:
//
//       - Console handles are real kernel handles here, so what is an output
//         handle is asked of the console rather than read from the handle.
//       - The other output modes of Windows 10 are accepted along with it,
//         because Windows 8.1 would refuse the whole SetConsoleMode call.
//       - 256 and 24-bit colors are matched to the nearest of the 16 console
//         colors.
//       - msvcrt and ucrtbase are Windows DLLs, so their imports are not
//         rewritten and their output would miss this code. When a program turns
//         on the sequences, those few imports are pointed here.
//
//     Pseudo consoles are stubs. The conhost of Windows 8.1 cannot run headless,
//     which is what they are built on.
//
///////////////////////////////////////////////////////////////////////////////

#include "kxbase_ext.h"

#define ESC		0x1B
#define BEL		0x07

#define MAX_ESCAPE_CCH			260
#define MAX_CSI_PARAMETERS		16

#define MODE_VT_PROCESSING		0x0004
#define MODE_NO_AUTO_RETURN		0x0008
#define MODE_LVB_GRID			0x0010
#define MODES_ABOVE_8_1			(MODE_VT_PROCESSING | MODE_NO_AUTO_RETURN | MODE_LVB_GRID)

#define FOREGROUND_MASK		(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY)
#define BACKGROUND_MASK		(BACKGROUND_RED | BACKGROUND_GREEN | BACKGROUND_BLUE | BACKGROUND_INTENSITY)

typedef enum {
	ESCAPE_DONE,
	ESCAPE_INCOMPLETE,
	ESCAPE_FAILED
} ESCAPE_RESULT;

STATIC LONG volatile g_VtEnabled = 0;
STATIC ULONG g_OutputModesAbove81 = 0;			// what the program set of MODES_ABOVE_8_1
STATIC COORD g_SavedCursorPosition;				// 1-based, relative to the window
STATIC WORD g_DefaultAttributes;
STATIC SRWLOCK g_VtLock = SRWLOCK_INIT;

//
// msvcrt writes one character at a time, so a sequence can arrive in pieces.
//
STATIC WCHAR g_BufferedEscape[MAX_ESCAPE_CCH];
STATIC ULONG g_BufferedEscapeCch = 0;

//
// GetConsoleScreenBufferInfo only succeeds on output handles.
//
STATIC BOOLEAN IsConsoleOutputHandle(
	IN	HANDLE	Handle)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;

	return GetConsoleScreenBufferInfo(Handle, &Info) != FALSE;
}

//
// Parameters go up to MAXSHORT, so the sum does not fit a SHORT.
//
STATIC SHORT SaturateToShort(
	IN	LONG	Value)
{
	// Not MINSHORT: in winnt.h that is 0x8000, a positive number.
	return (SHORT) ((Value < -32768) ? -32768 : (Value > 32767) ? 32767 : Value);
}

//
// For WriteFile, which every kind of file goes through. Only a character device
// can be a console, and that takes no call to the console to find out. The
// last error of a call which then succeeds must stay what it was.
//
STATIC BOOLEAN IsConsoleOutputFile(
	IN	HANDLE	File)
{
	DWORD LastError = GetLastError();
	BOOLEAN IsConsole = (GetFileType(File) == FILE_TYPE_CHAR && IsConsoleOutputHandle(File));

	SetLastError(LastError);
	return IsConsole;
}

STATIC VOID ClampCursor(
	IN OUT	PCONSOLE_SCREEN_BUFFER_INFO	Info)
{
	Info->dwCursorPosition.X = max(Info->dwCursorPosition.X, 0);
	Info->dwCursorPosition.X = min(Info->dwCursorPosition.X, Info->dwSize.X - 1);
	Info->dwCursorPosition.Y = max(Info->dwCursorPosition.Y, Info->srWindow.Top);
	Info->dwCursorPosition.Y = min(Info->dwCursorPosition.Y, Info->srWindow.Bottom);
}

STATIC BOOLEAN VtGetCursor(
	IN	HANDLE	Console,
	OUT	PCOORD	Position)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;

	if (!GetConsoleScreenBufferInfo(Console, &Info)) {
		return FALSE;
	}

	Position->X = Info.dwCursorPosition.X + 1;
	Position->Y = Info.dwCursorPosition.Y - Info.srWindow.Top + 1;
	return TRUE;
}

//
// Column and Row are 1-based and relative to the window; 0 leaves that axis alone.
//
STATIC BOOLEAN VtSetCursor(
	IN	HANDLE	Console,
	IN	SHORT	Column,
	IN	SHORT	Row)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;

	if (!GetConsoleScreenBufferInfo(Console, &Info)) {
		return FALSE;
	}

	if (Column != 0) {
		Info.dwCursorPosition.X = Column - 1;
	}

	if (Row != 0) {
		Info.dwCursorPosition.Y = SaturateToShort((LONG) Row + Info.srWindow.Top - 1);
	}

	ClampCursor(&Info);
	return SetConsoleCursorPosition(Console, Info.dwCursorPosition) != FALSE;
}

STATIC BOOLEAN VtMoveCursor(
	IN	HANDLE	Console,
	IN	SHORT	Columns,
	IN	SHORT	Rows,
	IN	BOOLEAN	ToLineStart)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;

	if (!GetConsoleScreenBufferInfo(Console, &Info)) {
		return FALSE;
	}

	Info.dwCursorPosition.X = ToLineStart ? 0 : SaturateToShort((LONG) Info.dwCursorPosition.X + Columns);
	Info.dwCursorPosition.Y = SaturateToShort((LONG) Info.dwCursorPosition.Y + Rows);
	ClampCursor(&Info);
	return SetConsoleCursorPosition(Console, Info.dwCursorPosition) != FALSE;
}

STATIC VOID InjectInput(
	IN	PCWSTR	Text)
{
	INPUT_RECORD Records[16];
	ULONG Count;
	ULONG Written;

	RtlZeroMemory(Records, sizeof(Records));

	for (Count = 0; Text[Count] != L'\0' && Count < ARRAYSIZE(Records); ++Count) {
		Records[Count].EventType = KEY_EVENT;
		Records[Count].Event.KeyEvent.bKeyDown = TRUE;
		Records[Count].Event.KeyEvent.wRepeatCount = 1;
		Records[Count].Event.KeyEvent.uChar.UnicodeChar = Text[Count];
	}

	WriteConsoleInputW(GetStdHandle(STD_INPUT_HANDLE), Records, Count, &Written);
}

STATIC BOOL WriteConsoleAorW(
	IN	HANDLE	Console,
	IN	LPCVOID	Buffer,
	IN	ULONG	Cch,
	OUT	PULONG	Written,
	IN	BOOLEAN	Unicode)
{
	return Unicode ? WriteConsoleW(Console, Buffer, Cch, Written, NULL)
				   : WriteConsoleA(Console, Buffer, Cch, Written, NULL);
}

//
// The nearest of the 16 console colors, as a value for the foreground bits.
//
STATIC WORD NearestColor(
	IN	LONG	Red,
	IN	LONG	Green,
	IN	LONG	Blue)
{
	STATIC CONST BYTE Palette[16][3] = {
		{   0,   0,   0 }, {   0,   0, 128 }, {   0, 128,   0 }, {   0, 128, 128 },
		{ 128,   0,   0 }, { 128,   0, 128 }, { 128, 128,   0 }, { 192, 192, 192 },
		{ 128, 128, 128 }, {   0,   0, 255 }, {   0, 255,   0 }, {   0, 255, 255 },
		{ 255,   0,   0 }, { 255,   0, 255 }, { 255, 255,   0 }, { 255, 255, 255 }
	};

	ULONG Best;
	LONG BestDistance;
	ULONG Index;

	Best = 0;
	BestDistance = MAXLONG;

	for (Index = 0; Index < ARRAYSIZE(Palette); ++Index) {
		LONG R = Red - Palette[Index][0];
		LONG G = Green - Palette[Index][1];
		LONG B = Blue - Palette[Index][2];
		LONG Distance = R * R + G * G + B * B;

		if (Distance < BestDistance) {
			BestDistance = Distance;
			Best = Index;
		}
	}

	return (WORD) Best;
}

STATIC WORD Color256(
	IN	LONG	Index)
{
	if (Index < 16) {
		// ANSI order has red as the lowest bit, the console has blue.
		return (WORD) (((Index & 1) ? FOREGROUND_RED : 0) |
					   ((Index & 2) ? FOREGROUND_GREEN : 0) |
					   ((Index & 4) ? FOREGROUND_BLUE : 0) |
					   ((Index & 8) ? FOREGROUND_INTENSITY : 0));
	}

	if (Index < 232) {
		LONG R = (Index - 16) / 36;
		LONG G = ((Index - 16) / 6) % 6;
		LONG B = (Index - 16) % 6;

		return NearestColor(R ? 55 + 40 * R : 0, G ? 55 + 40 * G : 0, B ? 55 + 40 * B : 0);
	}

	return NearestColor(8 + 10 * (Index - 232), 8 + 10 * (Index - 232), 8 + 10 * (Index - 232));
}

STATIC VOID ExecuteSgr(
	IN	HANDLE	Console,
	IN	SHORT	*Parameters,
	IN	ULONG	Count)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;
	WORD Attributes;
	ULONG Index;

	if (!GetConsoleScreenBufferInfo(Console, &Info)) {
		return;
	}

	Attributes = Info.wAttributes;

	// No parameters are the same as a single 0, and the array starts out zeroed.
	Count = max(Count, 1);

	for (Index = 0; Index < Count; ++Index) {
		SHORT Parameter = Parameters[Index];

		if (Attributes & COMMON_LVB_REVERSE_VIDEO) {
			if ((Parameter >= 30 && Parameter <= 39) || (Parameter >= 90 && Parameter <= 97)) {
				Parameter += 10;
			} else if ((Parameter >= 40 && Parameter <= 49) || (Parameter >= 100 && Parameter <= 107)) {
				Parameter -= 10;
			}
		}

		if (Parameter == 38 || Parameter == 48) {
			WORD Color;

			if (Index + 2 < Count && Parameters[Index + 1] == 5) {
				Color = Color256(Parameters[Index + 2]);
				Index += 2;
			} else if (Index + 4 < Count && Parameters[Index + 1] == 2) {
				Color = NearestColor(Parameters[Index + 2], Parameters[Index + 3], Parameters[Index + 4]);
				Index += 4;
			} else {
				break;
			}

			if (Parameter == 38) {
				Attributes = (WORD) ((Attributes & ~FOREGROUND_MASK) | Color);
			} else {
				Attributes = (WORD) ((Attributes & ~BACKGROUND_MASK) | (Color << 4));
			}

			continue;
		}

		if (Parameter >= 30 && Parameter <= 39) {
			Attributes &= ~FOREGROUND_MASK;
		} else if (Parameter >= 40 && Parameter <= 49) {
			Attributes &= ~BACKGROUND_MASK;
		} else if (Parameter >= 90 && Parameter <= 97) {
			Attributes &= ~FOREGROUND_MASK;
			Attributes |= FOREGROUND_INTENSITY;
			Parameter -= 60;
		} else if (Parameter >= 100 && Parameter <= 107) {
			Attributes &= ~BACKGROUND_MASK;
			Attributes |= BACKGROUND_INTENSITY;
			Parameter -= 60;
		}

		switch (Parameter) {
		case 0:		Attributes = g_DefaultAttributes; break;
		case 1:		Attributes |= FOREGROUND_INTENSITY; break;
		case 22:	Attributes &= ~FOREGROUND_INTENSITY; break;
		case 7:
		case 27:
			if (((Attributes & COMMON_LVB_REVERSE_VIDEO) != 0) != (Parameter == 7)) {
				// The flag does nothing on the console, it only remembers the state.
				Attributes ^= COMMON_LVB_REVERSE_VIDEO;
				Attributes = (WORD) ((Attributes & 0xFF00) | ((Attributes & 0x0F) << 4) | ((Attributes & 0xF0) >> 4));
			}
			break;
		case 31:	Attributes |= FOREGROUND_RED; break;
		case 32:	Attributes |= FOREGROUND_GREEN; break;
		case 33:	Attributes |= FOREGROUND_RED | FOREGROUND_GREEN; break;
		case 34:	Attributes |= FOREGROUND_BLUE; break;
		case 35:	Attributes |= FOREGROUND_RED | FOREGROUND_BLUE; break;
		case 36:	Attributes |= FOREGROUND_GREEN | FOREGROUND_BLUE; break;
		case 37:	Attributes |= FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE; break;
		case 39:	Attributes |= g_DefaultAttributes & FOREGROUND_MASK; break;
		case 41:	Attributes |= BACKGROUND_RED; break;
		case 42:	Attributes |= BACKGROUND_GREEN; break;
		case 43:	Attributes |= BACKGROUND_RED | BACKGROUND_GREEN; break;
		case 44:	Attributes |= BACKGROUND_BLUE; break;
		case 45:	Attributes |= BACKGROUND_RED | BACKGROUND_BLUE; break;
		case 46:	Attributes |= BACKGROUND_GREEN | BACKGROUND_BLUE; break;
		case 47:	Attributes |= BACKGROUND_RED | BACKGROUND_GREEN | BACKGROUND_BLUE; break;
		case 49:	Attributes |= g_DefaultAttributes & BACKGROUND_MASK; break;
		}
	}

	SetConsoleTextAttribute(Console, Attributes);
}

STATIC VOID ExecuteErase(
	IN	HANDLE	Console,
	IN	SHORT	Mode,
	IN	BOOLEAN	LineOnly)
{
	CONSOLE_SCREEN_BUFFER_INFO Info;
	COORD Start;
	COORD End;
	ULONG Count;

	if (!GetConsoleScreenBufferInfo(Console, &Info)) {
		return;
	}

	switch (Mode) {
	case 0:
		Start = Info.dwCursorPosition;
		End.X = Info.dwSize.X - 1;
		End.Y = LineOnly ? Info.dwCursorPosition.Y : Info.srWindow.Bottom;
		break;
	case 1:
		End = Info.dwCursorPosition;
		Start.X = 0;
		Start.Y = LineOnly ? Info.dwCursorPosition.Y : Info.srWindow.Top;
		break;
	case 2:
		Start.X = 0;
		End.X = Info.dwSize.X - 1;
		Start.Y = LineOnly ? Info.dwCursorPosition.Y : Info.srWindow.Top;
		End.Y = LineOnly ? Info.dwCursorPosition.Y : Info.srWindow.Bottom;
		break;
	default:
		return;
	}

	Count = (End.Y - Start.Y) * Info.dwSize.X + End.X - Start.X + 1;

	FillConsoleOutputCharacterW(Console, L' ', Count, Start, &Count);
	FillConsoleOutputAttribute(Console, Info.wAttributes, Count, Start, &Count);
}

STATIC VOID ExecuteCsi(
	IN	HANDLE	Console,
	IN	WCHAR	Command,
	IN	BOOLEAN	Private,
	IN	SHORT	*Parameters,
	IN	ULONG	Count)
{
	SHORT First = max(1, Parameters[0]);

	if (Private) {
		if ((Command == 'h' || Command == 'l') && Parameters[0] == 25) {
			CONSOLE_CURSOR_INFO Cursor;

			if (GetConsoleCursorInfo(Console, &Cursor)) {
				Cursor.bVisible = (Command == 'h');
				SetConsoleCursorInfo(Console, &Cursor);
			}
		}

		return;
	}

	switch (Command) {
	case 'A':	VtMoveCursor(Console, 0, -First, FALSE); break;
	case 'B':	VtMoveCursor(Console, 0, First, FALSE); break;
	case 'C':	VtMoveCursor(Console, First, 0, FALSE); break;
	case 'D':	VtMoveCursor(Console, -First, 0, FALSE); break;
	case 'E':	VtMoveCursor(Console, 0, First, TRUE); break;
	case 'F':	VtMoveCursor(Console, 0, -First, TRUE); break;
	case 'G':	VtSetCursor(Console, First, 0); break;
	case 'd':	VtSetCursor(Console, 0, First); break;
	case 'H':
	case 'f':	VtSetCursor(Console, max(1, Parameters[1]), First); break;
	case 'J':	ExecuteErase(Console, Parameters[0], FALSE); break;
	case 'K':	ExecuteErase(Console, Parameters[0], TRUE); break;
	case 'm':	ExecuteSgr(Console, Parameters, Count); break;
	case 's':	VtGetCursor(Console, &g_SavedCursorPosition); break;
	case 'u':	VtSetCursor(Console, g_SavedCursorPosition.X, g_SavedCursorPosition.Y); break;
	case 'c':
		if (Parameters[0] == 0) {
			InjectInput(L"\x1b[?1;0c");
		}
		break;
	}
}

STATIC ESCAPE_RESULT ProcessEscape(
	IN	HANDLE	Console,
	IN	LPCVOID	Buffer,
	IN	ULONG	BufferCch,
	OUT	PULONG	Processed,
	IN	BOOLEAN	Unicode)
{
	WCHAR Text[MAX_ESCAPE_CCH];
	ULONG Cch;
	ULONG Index;

	*Processed = 0;
	Cch = min(BufferCch, ARRAYSIZE(Text));

	// Escape sequences are ASCII, so the bytes can be taken as they are.
	for (Index = 0; Index < Cch; ++Index) {
		Text[Index] = Unicode ? ((LPCWCH) Buffer)[Index] : ((const BYTE *) Buffer)[Index];
	}

	if (Cch < 2) {
		return ESCAPE_INCOMPLETE;
	}

	switch (Text[1]) {
	case 'M':
		VtMoveCursor(Console, 0, -1, FALSE);
		*Processed = 2;
		return ESCAPE_DONE;
	case '7':
		VtGetCursor(Console, &g_SavedCursorPosition);
		*Processed = 2;
		return ESCAPE_DONE;
	case '8':
		VtSetCursor(Console, g_SavedCursorPosition.X, g_SavedCursorPosition.Y);
		*Processed = 2;
		return ESCAPE_DONE;

	case '[': {
		SHORT Parameters[MAX_CSI_PARAMETERS];
		ULONG Count;
		ULONG End;
		BOOLEAN Private;

		for (End = 2; End < Cch && !(Text[End] >= 0x40 && Text[End] <= 0x7E); ++End) {
		}

		if (End >= Cch) {
			return ESCAPE_INCOMPLETE;
		}

		RtlZeroMemory(Parameters, sizeof(Parameters));
		Count = 0;
		Index = 2;
		Private = (Text[Index] == L'?');

		if (Private) {
			++Index;
		}

		while (Index < End && Count < ARRAYSIZE(Parameters)) {
			LONG Value = 0;
			ULONG Start = Index;

			while (Index < End && Text[Index] >= L'0' && Text[Index] <= L'9') {
				Value = min(Value * 10 + (Text[Index] - L'0'), MAXSHORT);
				++Index;
			}

			if (Index < End && Text[Index] != L';') {
				if (Index == Start) {
					break;
				}
			}

			Parameters[Count++] = (SHORT) Value;

			if (Index < End && Text[Index] == L';') {
				++Index;
			} else {
				break;
			}
		}

		ExecuteCsi(Console, Text[End], Private, Parameters, Count);
		*Processed = End + 1;
		return ESCAPE_DONE;
	}

	case ']': {
		ULONG End;
		ULONG Terminators;

		for (End = 2; End < Cch && Text[End] != BEL && Text[End] != ESC; ++End) {
		}

		if (End >= Cch) {
			return ESCAPE_INCOMPLETE;
		}

		Terminators = 1;

		if (Text[End] == ESC) {
			if (End + 1 >= Cch) {
				return ESCAPE_INCOMPLETE;
			}

			Terminators = 2;
		}

		if (End >= 4 && (Text[2] == L'0' || Text[2] == L'2') && Text[3] == L';') {
			WCHAR Title[256];
			ULONG Length = min(End - 4, ARRAYSIZE(Title) - 1);

			RtlCopyMemory(Title, &Text[4], Length * sizeof(WCHAR));
			Title[Length] = L'\0';
			SetConsoleTitleW(Title);
		}

		*Processed = End + Terminators;
		return ESCAPE_DONE;
	}

	default:
		//
		// ESC, any number of intermediate bytes, and a final byte. tput sgr0 and
		// ncurses send ESC ( B to select the character set.
		//

		if (Text[1] >= 0x20 && Text[1] <= 0x2F) {
			ULONG End;

			for (End = 2; End < Cch && Text[End] >= 0x20 && Text[End] <= 0x2F; ++End) {
			}

			if (End >= Cch) {
				return ESCAPE_INCOMPLETE;
			}

			*Processed = End + 1;
			return ESCAPE_DONE;
		}

		*Processed = 2;
		return ESCAPE_DONE;
	}
}

STATIC ULONG AppendToBufferedEscape(
	IN	LPCVOID	Buffer,
	IN	ULONG	Cch,
	IN	BOOLEAN	Unicode)
{
	ULONG Appended;
	ULONG Index;

	Appended = min(Cch, ARRAYSIZE(g_BufferedEscape) - g_BufferedEscapeCch);

	for (Index = 0; Index < Appended; ++Index) {
		g_BufferedEscape[g_BufferedEscapeCch + Index] =
			Unicode ? ((LPCWCH) Buffer)[Index] : ((const BYTE *) Buffer)[Index];
	}

	g_BufferedEscapeCch += Appended;
	return Appended;
}

STATIC BOOL WriteWithEscapes(
	IN	HANDLE	Console,
	IN	LPCVOID	BufferIn,
	IN	ULONG	Cch,
	OUT	PULONG	WrittenOut OPTIONAL,
	IN	BOOLEAN	Unicode)
{
	const BYTE *Buffer;
	ULONG CharSize;
	ULONG Written;
	BOOL Success;

	Buffer = (const BYTE *) BufferIn;
	CharSize = Unicode ? sizeof(WCHAR) : sizeof(CHAR);
	Written = 0;
	Success = TRUE;

	AcquireSRWLockExclusive(&g_VtLock);

	while (Cch != 0) {
		ULONG Run;
		ULONG Dummy;

		//
		// The rest of a sequence which began in an earlier write.
		//

		if (g_BufferedEscapeCch != 0) {
			ULONG OldCch = g_BufferedEscapeCch;
			ULONG Appended = AppendToBufferedEscape(Buffer, Cch, Unicode);
			ULONG Processed;
			ESCAPE_RESULT Result;

			Result = ProcessEscape(Console, g_BufferedEscape, g_BufferedEscapeCch, &Processed, TRUE);

			if (Result == ESCAPE_DONE) {
				ULONG FromThisCall = Processed - OldCch;

				Written += FromThisCall;
				Cch -= FromThisCall;
				Buffer += FromThisCall * CharSize;
				g_BufferedEscapeCch = 0;
			} else if (Result == ESCAPE_INCOMPLETE && g_BufferedEscapeCch < ARRAYSIZE(g_BufferedEscape)) {
				Written += Appended;
				Cch -= Appended;
				Buffer += Appended * CharSize;
			} else {
				// Longer than any sequence should be: show it as text.
				WriteConsoleW(Console, g_BufferedEscape, g_BufferedEscapeCch, &Dummy, NULL);
				Written += Appended;
				Cch -= Appended;
				Buffer += Appended * CharSize;
				g_BufferedEscapeCch = 0;
			}

			continue;
		}

		//
		// Ordinary text up to the next sequence.
		//

		for (Run = 0; Run < Cch; ++Run) {
			if ((Unicode ? ((LPCWCH) Buffer)[Run] : Buffer[Run]) == ESC) {
				break;
			}
		}

		if (Run != 0) {
			Success = WriteConsoleAorW(Console, Buffer, Run, &Dummy, Unicode);

			if (!Success) {
				break;
			}

			Written += Run;
			Cch -= Run;
			Buffer += Run * CharSize;
		}

		if (Cch != 0) {
			ULONG Processed;
			ESCAPE_RESULT Result;

			Result = ProcessEscape(Console, Buffer, Cch, &Processed, Unicode);

			if (Result == ESCAPE_INCOMPLETE) {
				Processed = AppendToBufferedEscape(Buffer, Cch, Unicode);
			}

			Written += Processed;
			Cch -= Processed;
			Buffer += Processed * CharSize;
		}
	}

	ReleaseSRWLockExclusive(&g_VtLock);

	if (WrittenOut != NULL) {
		*WrittenOut = Written;
	}

	return Success;
}

BOOL WINAPI Ext_WriteConsoleA(
	IN	HANDLE	Console,
	IN	LPCVOID	Buffer,
	IN	DWORD	Cch,
	OUT	PDWORD	Written OPTIONAL,
	IN	PVOID	Reserved OPTIONAL)
{
	if (g_VtEnabled) {
		return WriteWithEscapes(Console, Buffer, Cch, Written, FALSE);
	}

	return WriteConsoleA(Console, Buffer, Cch, Written, Reserved);
}
KEX_REPLACEMENT(Ext_WriteConsoleA, 20)

BOOL WINAPI Ext_WriteConsoleW(
	IN	HANDLE	Console,
	IN	LPCVOID	Buffer,
	IN	DWORD	Cch,
	OUT	PDWORD	Written OPTIONAL,
	IN	PVOID	Reserved OPTIONAL)
{
	if (g_VtEnabled) {
		return WriteWithEscapes(Console, Buffer, Cch, Written, TRUE);
	}

	return WriteConsoleW(Console, Buffer, Cch, Written, Reserved);
}
KEX_REPLACEMENT(Ext_WriteConsoleW, 20)

BOOL WINAPI Ext_WriteFile(
	IN		HANDLE			File,
	IN		LPCVOID			Buffer,
	IN		DWORD			Bytes,
	OUT		PDWORD			Written OPTIONAL,
	IN OUT	LPOVERLAPPED	Overlapped OPTIONAL)
{
	if (g_VtEnabled && Overlapped == NULL && IsConsoleOutputFile(File)) {
		return WriteWithEscapes(File, Buffer, Bytes, Written, FALSE);
	}

	return WriteFile(File, Buffer, Bytes, Written, Overlapped);
}
KEX_REPLACEMENT(Ext_WriteFile, 20)

//
// Point the imports of a Windows C runtime at the functions above.
//
STATIC VOID RedirectCrtOutput(
	IN	PBYTE	Base)
{
	PIMAGE_NT_HEADERS Headers;
	PIMAGE_DATA_DIRECTORY Directory;
	PIMAGE_IMPORT_DESCRIPTOR Descriptor;

	Headers = (PIMAGE_NT_HEADERS) (Base + ((PIMAGE_DOS_HEADER) Base)->e_lfanew);
	Directory = &Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

	if (Directory->VirtualAddress == 0) {
		return;
	}

	for (Descriptor = (PIMAGE_IMPORT_DESCRIPTOR) (Base + Directory->VirtualAddress); Descriptor->Name != 0; ++Descriptor) {
		PIMAGE_THUNK_DATA Names;
		PIMAGE_THUNK_DATA Addresses;

		if (Descriptor->OriginalFirstThunk == 0) {
			continue;
		}

		Names = (PIMAGE_THUNK_DATA) (Base + Descriptor->OriginalFirstThunk);
		Addresses = (PIMAGE_THUNK_DATA) (Base + Descriptor->FirstThunk);

		for (; Names->u1.AddressOfData != 0; ++Names, ++Addresses) {
			PCSTR Name;
			PVOID Target;
			DWORD OldProtect;

			if (IMAGE_SNAP_BY_ORDINAL(Names->u1.Ordinal)) {
				continue;
			}

			Name = (PCSTR) ((PIMAGE_IMPORT_BY_NAME) (Base + Names->u1.AddressOfData))->Name;

			if (lstrcmpA(Name, "WriteFile") == 0) {
				Target = (PVOID) Ext_WriteFile;
			} else if (lstrcmpA(Name, "WriteConsoleA") == 0) {
				Target = (PVOID) Ext_WriteConsoleA;
			} else if (lstrcmpA(Name, "WriteConsoleW") == 0) {
				Target = (PVOID) Ext_WriteConsoleW;
			} else {
				continue;
			}

			if (VirtualProtect(&Addresses->u1.Function, sizeof(PVOID), PAGE_READWRITE, &OldProtect)) {
				InterlockedExchangePointer((PVOID volatile *) &Addresses->u1.Function, Target);
				VirtualProtect(&Addresses->u1.Function, sizeof(PVOID), OldProtect, &OldProtect);
			}
		}
	}
}

//
// Each C runtime once, whenever it arrives: with escape sequences on by default a
// program can load one long after they were turned on.
//
STATIC LONG volatile g_MsvcrtRedirected = 0;
STATIC LONG volatile g_UcrtRedirected = 0;

STATIC VOID RedirectCrtOnce(
	IN		PVOID			Base,
	IN OUT	LONG volatile	*Done)
{
	if (Base != NULL && InterlockedExchange(Done, 1) == 0) {
		RedirectCrtOutput((PBYTE) Base);
	}
}

STATIC VOID NTAPI CrtLoadNotification(
	IN	ULONG						Reason,
	IN	PCLDR_DLL_NOTIFICATION_DATA	Data,
	IN	PVOID						Context OPTIONAL)
{
	UNICODE_STRING Msvcrt = RTL_CONSTANT_STRING(L"msvcrt.dll");
	UNICODE_STRING Ucrt = RTL_CONSTANT_STRING(L"ucrtbase.dll");

	UNREFERENCED_PARAMETER(Context);

	if (Reason != LDR_DLL_NOTIFICATION_REASON_LOADED) {
		return;
	}

	if (RtlEqualUnicodeString(Data->BaseDllName, &Msvcrt, TRUE)) {
		RedirectCrtOnce(Data->DllBase, &g_MsvcrtRedirected);
	} else if (RtlEqualUnicodeString(Data->BaseDllName, &Ucrt, TRUE)) {
		RedirectCrtOnce(Data->DllBase, &g_UcrtRedirected);
	}
}

STATIC VOID EnableVt(
	IN	HANDLE	Console)
{
	STATIC LONG NotificationRegistered = 0;
	CONSOLE_SCREEN_BUFFER_INFO Info;

	RedirectCrtOnce(GetModuleHandleW(L"msvcrt.dll"), &g_MsvcrtRedirected);
	RedirectCrtOnce(GetModuleHandleW(L"ucrtbase.dll"), &g_UcrtRedirected);

	if (InterlockedExchange(&NotificationRegistered, 1) == 0) {
		PLDR_REGISTER_DLL_NOTIFICATION Register;
		PVOID Cookie;

		*(FARPROC *) &Register = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");

		if (Register != NULL) {
			Register(0, CrtLoadNotification, NULL, &Cookie);
		}
	}

	AcquireSRWLockExclusive(&g_VtLock);

	if (!g_VtEnabled) {
		g_SavedCursorPosition.X = 1;
		g_SavedCursorPosition.Y = 1;
		g_DefaultAttributes = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;

		//
		// The colors the console has now are what a reset goes back to: the
		// user can have changed them, and PowerShell starts with its own.
		//

		if (GetConsoleScreenBufferInfo(Console, &Info)) {
			g_DefaultAttributes = Info.wAttributes & ~COMMON_LVB_REVERSE_VIDEO;
			VtGetCursor(Console, &g_SavedCursorPosition);
		}

		g_BufferedEscapeCch = 0;
		InterlockedExchange(&g_VtEnabled, 1);
	}

	ReleaseSRWLockExclusive(&g_VtLock);
}

//
// Newer versions of Windows 10 and 11 process escape sequences without being asked,
// and programs which never call SetConsoleMode rely on that.
//
VOID KexConsoleProcessAttach(
	VOID)
{
	STATIC CONST DWORD Handles[] = { STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
	ULONG Index;

	// With the output redirected, a program still colours what it writes to stderr.
	for (Index = 0; Index < ARRAYSIZE(Handles); ++Index) {
		HANDLE Output = GetStdHandle(Handles[Index]);

		if (Output != NULL && Output != INVALID_HANDLE_VALUE && IsConsoleOutputHandle(Output)) {
			g_OutputModesAbove81 = MODE_VT_PROCESSING;
			EnableVt(Output);
			break;
		}
	}
}

BOOL WINAPI Ext_GetConsoleMode(
	IN	HANDLE	Console,
	OUT	PDWORD	Mode)
{
	BOOL Success = GetConsoleMode(Console, Mode);

	if (Success && g_OutputModesAbove81 != 0 && IsConsoleOutputHandle(Console)) {
		*Mode |= g_OutputModesAbove81;
	}

	return Success;
}
KEX_REPLACEMENT(Ext_GetConsoleMode, 8)

BOOL WINAPI Ext_SetConsoleMode(
	IN	HANDLE	Console,
	IN	DWORD	Mode)
{
	BOOL IsOutput;
	BOOL Success;

	IsOutput = IsConsoleOutputHandle(Console);
	Success = SetConsoleMode(Console, IsOutput ? (Mode & ~MODES_ABOVE_8_1) : Mode);

	if (Success && IsOutput) {
		g_OutputModesAbove81 = Mode & MODES_ABOVE_8_1;

		if (Mode & MODE_VT_PROCESSING) {
			EnableVt(Console);
		} else {
			InterlockedExchange(&g_VtEnabled, 0);
		}
	}

	return Success;
}
KEX_REPLACEMENT(Ext_SetConsoleMode, 8)

BOOL WINAPI Ext_FreeConsole(
	VOID)
{
	InterlockedExchange(&g_VtEnabled, 0);
	g_OutputModesAbove81 = 0;
	return FreeConsole();
}
KEX_REPLACEMENT(Ext_FreeConsole, 0)

HRESULT WINAPI CreatePseudoConsole(
	IN	COORD	Size,
	IN	HANDLE	Input,
	IN	HANDLE	Output,
	IN	DWORD	Flags,
	OUT	PVOID	*PseudoConsole)
{
	UNREFERENCED_PARAMETER(Size);
	UNREFERENCED_PARAMETER(Input);
	UNREFERENCED_PARAMETER(Output);
	UNREFERENCED_PARAMETER(Flags);

	if (PseudoConsole != NULL) {
		*PseudoConsole = NULL;
	}

	KexLogEvent(L"KxBase", L"CreatePseudoConsole is not implemented");
	return E_NOTIMPL;
}

HRESULT WINAPI ResizePseudoConsole(
	IN	PVOID	PseudoConsole,
	IN	COORD	Size)
{
	UNREFERENCED_PARAMETER(PseudoConsole);
	UNREFERENCED_PARAMETER(Size);
	return E_NOTIMPL;
}

VOID WINAPI ClosePseudoConsole(
	IN	PVOID	PseudoConsole)
{
	UNREFERENCED_PARAMETER(PseudoConsole);
}
