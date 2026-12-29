///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     gui.c
//
// Abstract:
//
//     The graphical interface of Kex8Cfg: a window with a list of the programs
//     which have Kex8 enabled, and Add / Remove / Properties buttons, laid out
//     like the task dialogs of Windows: a white area and a grey one for the
//     buttons which end the dialog. main.c
//     relaunches Kex8Cfg elevated before opening the GUI, so the IFEO writes
//     below succeed directly.
//
///////////////////////////////////////////////////////////////////////////////

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <wchar.h>
#include <string.h>

#include "resource.h"
#include "IfeoConfig.h"
#include "AdvancedOptions.h"

#ifndef STATIC
#  define STATIC static
#endif

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#define COLOR_MAIN_INSTRUCTION	RGB(0, 51, 153)
#define COLOR_FOOTER_LINE		RGB(223, 223, 223)

STATIC PCWSTR CONST WinVerNames[] = { L"Real version", L"Windows 7", L"Windows 8", L"Windows 8.1", L"Windows 10", L"Windows 11" };

STATIC HINSTANCE g_hInstance;
STATIC HFONT g_TitleFont;
STATIC POINT g_MinimumSize;

//
// The programs shown in the list view, in order. Item i of the list view
// corresponds to g_AppNames[i].
//
STATIC WCHAR (*g_AppNames)[MAX_PATH];
STATIC ULONG g_AppCount;

typedef struct _PROPERTIES_DATA {
	PCWSTR AppName;
	KEX_ADVANCED_OPTIONS Advanced;
} PROPERTIES_DATA;

STATIC INT_PTR CALLBACK PropertiesDialogProc(HWND, UINT, WPARAM, LPARAM);

ULONG Kex8CfgCheckProgram(IN PCWSTR ExePath, OUT PWSTR *Report);
ULONG Kex8CfgSummarizeMissing(IN PCWSTR Program, OUT PWSTR *Report);

STATIC VOID FreeAppList(VOID)
{
	if (g_AppNames != NULL) {
		LocalFree(g_AppNames);
		g_AppNames = NULL;
	}

	g_AppCount = 0;
}

STATIC VOID RebuildAppList(VOID)
{
	WCHAR Name[MAX_PATH];
	ULONG Index = 0;

	FreeAppList();

	while (IfeoEnumerateKex8App(Index, Name, ARRAYSIZE(Name))) {
		WCHAR (*New)[MAX_PATH];
		ULONG i;
		BOOLEAN Duplicate = FALSE;

		// A program enabled in both registry views is reported twice.
		for (i = 0; i < g_AppCount; ++i) {
			if (_wcsicmp(g_AppNames[i], Name) == 0) {
				Duplicate = TRUE;
				break;
			}
		}

		if (Duplicate) {
			++Index;
			continue;
		}

		New = (WCHAR (*)[MAX_PATH]) LocalAlloc(LPTR, (g_AppCount + 1) * sizeof(WCHAR[MAX_PATH]));

		if (New == NULL) {
			FreeAppList();
			return;
		}

		if (g_AppNames != NULL) {
			memcpy(New, g_AppNames, g_AppCount * sizeof(WCHAR[MAX_PATH]));
			LocalFree(g_AppNames);
		}

		g_AppNames = New;
		lstrcpynW(g_AppNames[g_AppCount], Name, MAX_PATH);
		++g_AppCount;
		++Index;
	}
}

STATIC BOOL HasPath(IN PCWSTR AppName)
{
	return (wcschr(AppName, L'\\') != NULL);
}

STATIC BOOL IsMissingFile(IN PCWSTR AppName)
{
	return (HasPath(AppName) && GetFileAttributesW(AppName) == INVALID_FILE_ATTRIBUTES);
}

STATIC VOID RefreshListView(IN HWND ListView)
{
	LVITEM Item;
	ULONG Index;
	SHFILEINFOW FileInfo;

	//
	// The icon of programs in general, for what has no file: the entries of older
	// versions, which only have a name, and files which are gone.
	//

	ZeroMemory(&FileInfo, sizeof(FileInfo));
	SHGetFileInfoW(L"program.exe", FILE_ATTRIBUTE_NORMAL, &FileInfo, sizeof(FileInfo),
				   SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON);

	ListView_DeleteAllItems(ListView);

	for (Index = 0; Index < g_AppCount; ++Index) {
		WCHAR DWriteMode[16];
		WCHAR Text[MAX_PATH + 32];
		SHFILEINFOW OwnIcon;
		BOOL Enabled = FALSE;
		BOOL Verbose = FALSE;

		ZeroMemory(&Item, sizeof(Item));
		Item.mask = LVIF_TEXT | LVIF_IMAGE;
		Item.iItem = (int) Index;
		Item.iImage = FileInfo.iIcon;
		Item.pszText = g_AppNames[Index];

		if (IsMissingFile(g_AppNames[Index])) {
			swprintf_s(Text, ARRAYSIZE(Text), L"%s (file not found)", g_AppNames[Index]);
			Item.pszText = Text;
		} else if (HasPath(g_AppNames[Index])) {
			ZeroMemory(&OwnIcon, sizeof(OwnIcon));

			if (SHGetFileInfoW(g_AppNames[Index], 0, &OwnIcon, sizeof(OwnIcon), SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) {
				Item.iImage = OwnIcon.iIcon;
			}
		}

		ListView_InsertItem(ListView, &Item);

		IfeoReadEnabledState(g_AppNames[Index], &Enabled, &Verbose);
		IfeoReadDWriteMode(g_AppNames[Index], DWriteMode, ARRAYSIZE(DWriteMode));

		ListView_SetItemText(ListView, (int) Index, 1,
			_wcsicmp(DWriteMode, L"native") == 0 ? L"Native" :
			_wcsicmp(DWriteMode, L"core") == 0 ? L"DWriteCore" : L"Auto");

		ListView_SetItemText(ListView, (int) Index, 2, Verbose ? L"Verbose" : L"Normal");

		{
			ULONG WinVer = IfeoReadWinVerSpoof(g_AppNames[Index]);

			ListView_SetItemText(ListView, (int) Index, 3,
				(PWSTR) WinVerNames[WinVer < ARRAYSIZE(WinVerNames) ? WinVer : 0]);
		}
	}
}

STATIC VOID InitializeListView(IN HWND ListView)
{
	STATIC PCWSTR Names[] = { L"Program", L"DirectWrite", L"Logging", L"Windows version" };
	LVCOLUMN Column;
	SHFILEINFOW FileInfo;
	int Index;

	SetWindowTheme(ListView, L"Explorer", NULL);
	ListView_SetExtendedListViewStyle(ListView, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

	ZeroMemory(&FileInfo, sizeof(FileInfo));
	ListView_SetImageList(ListView,
		(HIMAGELIST) SHGetFileInfoW(L"program.exe", FILE_ATTRIBUTE_NORMAL, &FileInfo, sizeof(FileInfo),
									SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON),
		LVSIL_SMALL);

	for (Index = 0; Index < ARRAYSIZE(Names); ++Index) {
		ZeroMemory(&Column, sizeof(Column));
		Column.mask = LVCF_TEXT | LVCF_WIDTH;
		Column.pszText = (PWSTR) Names[Index];
		Column.cx = 100;
		ListView_InsertColumn(ListView, Index, &Column);
	}
}

//
// The white area, the grey one around FooterButton and the line between them.
//
STATIC VOID PaintDialogBackground(
	IN	HWND	Window,
	IN	HDC		Dc,
	IN	int		FooterButton)
{
	RECT Client;
	RECT Button;
	RECT Part;
	HBRUSH Line;

	GetClientRect(Window, &Client);
	GetWindowRect(GetDlgItem(Window, FooterButton), &Button);
	MapWindowPoints(HWND_DESKTOP, Window, (LPPOINT) &Button, 2);

	Part = Client;
	Part.bottom = Button.top - (Client.bottom - Button.bottom);
	FillRect(Dc, &Part, (HBRUSH) GetStockObject(WHITE_BRUSH));

	Part.top = Part.bottom;
	Part.bottom = Client.bottom;
	FillRect(Dc, &Part, GetSysColorBrush(COLOR_3DFACE));

	Part.bottom = Part.top + 1;
	Line = CreateSolidBrush(COLOR_FOOTER_LINE);
	FillRect(Dc, &Part, Line);
	DeleteObject(Line);
}

//
// What both dialogs do alike. Returns TRUE if the message was handled.
//
STATIC BOOL HandleDialogLook(
	IN	HWND		Window,
	IN	UINT		Message,
	IN	WPARAM		WParam,
	IN	LPARAM		LParam,
	IN	int			FooterButton,
	OUT	INT_PTR		*Result)
{
	switch (Message) {
	case WM_ERASEBKGND:
	case WM_PRINTCLIENT:
		PaintDialogBackground(Window, (HDC) WParam, FooterButton);
		SetWindowLongPtrW(Window, DWLP_MSGRESULT, TRUE);
		*Result = TRUE;
		return TRUE;

	case WM_CTLCOLORSTATIC:
		SetBkMode((HDC) WParam, TRANSPARENT);

		if (GetDlgCtrlID((HWND) LParam) == IDC_TITLE) {
			SetTextColor((HDC) WParam, COLOR_MAIN_INSTRUCTION);
		}

		*Result = (INT_PTR) GetStockObject(WHITE_BRUSH);
		return TRUE;
	}

	return FALSE;
}

STATIC VOID ApplyTitleFont(IN HWND Window)
{
	if (g_TitleFont == NULL) {
		LOGFONTW Font;

		if (GetObjectW((HFONT) SendMessageW(Window, WM_GETFONT, 0, 0), sizeof(Font), &Font) == 0) {
			return;
		}

		// 12 points where the dialog has 9.
		Font.lfHeight = MulDiv(Font.lfHeight, 4, 3);
		g_TitleFont = CreateFontIndirectW(&Font);
	}

	SendDlgItemMessageW(Window, IDC_TITLE, WM_SETFONT, (WPARAM) g_TitleFont, FALSE);
}

STATIC PCWSTR GetSelectedAppName(IN HWND Window)
{
	HWND ListView = GetDlgItem(Window, IDC_LIST);
	int Index = ListView_GetNextItem(ListView, -1, LVNI_SELECTED);

	if (Index < 0 || (ULONG) Index >= g_AppCount) {
		return NULL;
	}

	return g_AppNames[Index];
}

STATIC VOID UpdateButtonState(IN HWND Window)
{
	PCWSTR AppName = GetSelectedAppName(Window);
	BOOL HasSelection = (AppName != NULL);
	BOOL Missing = (HasSelection && IsMissingFile(AppName));

	EnableWindow(GetDlgItem(Window, IDC_REMOVE), HasSelection);
	EnableWindow(GetDlgItem(Window, IDC_PROPERTIES), HasSelection);
	EnableWindow(GetDlgItem(Window, IDC_CHECK), HasSelection && HasPath(AppName) && !Missing);
	EnableWindow(GetDlgItem(Window, IDC_MISSING), HasSelection);
	EnableWindow(GetDlgItem(Window, IDC_LOCATE), Missing);
}

STATIC PCWSTR BaseNameOf(IN PCWSTR Path)
{
	PCWSTR p = Path + wcslen(Path);

	while (p > Path) {
		--p;

		if (*p == L'\\' || *p == L'/') {
			return p + 1;
		}
	}

	return Path;
}

STATIC VOID WriteState(
	IN	HWND	Window,
	IN	PCWSTR	AppName,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	LONG	DisableForChild,
	IN	LONG	EnableD3D12,
	IN	LONG	EnableVulkanSync2,
	IN	LONG	EnableVkd3d)
{
	if (!IfeoWriteEnabledState(AppName, Enabled, Verbose, DWriteMode, WinVerSpoof, DisableForChild, EnableD3D12, EnableVulkanSync2, EnableVkd3d)) {
		MessageBoxW(Window, L"Could not write the Kex8 settings.", L"Kex8", MB_ICONERROR | MB_OK);
	}
}

STATIC BOOL AskForProgram(IN HWND Window, OUT PWSTR FileName, IN DWORD FileNameCch)
{
	OPENFILENAMEW OpenFileName;
	WCHAR Filter[] = L"Executables (*.exe;*.msi)\0*.exe;*.msi\0All files (*.*)\0*.*\0";

	FileName[0] = L'\0';

	ZeroMemory(&OpenFileName, sizeof(OpenFileName));
	OpenFileName.lStructSize = sizeof(OpenFileName);
	OpenFileName.hwndOwner = Window;
	OpenFileName.lpstrFilter = Filter;
	OpenFileName.lpstrFile = FileName;
	OpenFileName.nMaxFile = FileNameCch;
	OpenFileName.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;

	return GetOpenFileNameW(&OpenFileName);
}

//
// A program which moved, usually with an update. Its settings go along.
//
STATIC VOID LocateSelected(IN HWND Window)
{
	PCWSTR AppName = GetSelectedAppName(Window);
	WCHAR FileName[MAX_PATH];
	WCHAR DWriteMode[16];
	BOOL Enabled = FALSE;
	BOOL Verbose = FALSE;

	if (AppName == NULL || !AskForProgram(Window, FileName, ARRAYSIZE(FileName))) {
		return;
	}

	IfeoReadEnabledState(AppName, &Enabled, &Verbose);
	IfeoReadDWriteMode(AppName, DWriteMode, ARRAYSIZE(DWriteMode));

	if (IfeoApplyToFile(FileName, TRUE, Verbose, DWriteMode, (LONG) IfeoReadWinVerSpoof(AppName),
		IfeoReadDisableForChild(AppName) ? 1 : 0, IfeoReadEnableD3D12(AppName) ? 1 : 0,
		IfeoReadEnableVulkanSync2(AppName) ? 1 : 0, IfeoReadEnableVkd3d(AppName) ? 1 : 0)) {
		IfeoWriteEnabledState(AppName, FALSE, FALSE, NULL, -1, -1, -1, -1, -1);
	} else {
		MessageBoxW(Window, L"Could not write the Kex8 settings.", L"Kex8", MB_ICONERROR | MB_OK);
	}

	RebuildAppList();
	RefreshListView(GetDlgItem(Window, IDC_LIST));
	UpdateButtonState(Window);
}

STATIC PCWSTR g_ReportTitle = NULL;

STATIC INT_PTR CALLBACK CheckDialogProc(
	IN	HWND	Window,
	IN	UINT	Message,
	IN	WPARAM	WParam,
	IN	LPARAM	LParam)
{
	INT_PTR Result;

	if (HandleDialogLook(Window, Message, WParam, LParam, IDCANCEL, &Result)) {
		return Result;
	}

	if (Message == WM_INITDIALOG) {
		SetDlgItemTextW(Window, IDC_REPORT, (PCWSTR) LParam);

		if (g_ReportTitle != NULL) {
			SetWindowTextW(Window, g_ReportTitle);
		}

		return TRUE;
	}

	if (Message == WM_COMMAND && (LOWORD(WParam) == IDOK || LOWORD(WParam) == IDCANCEL)) {
		EndDialog(Window, 0);
		return TRUE;
	}

	return FALSE;
}

STATIC VOID CheckSelected(IN HWND Window)
{
	PCWSTR AppName = GetSelectedAppName(Window);
	HCURSOR Previous;
	PWSTR Report = NULL;

	if (AppName == NULL || !HasPath(AppName)) {
		return;
	}

	Previous = SetCursor(LoadCursorW(NULL, IDC_WAIT));
	Kex8CfgCheckProgram(AppName, &Report);
	SetCursor(Previous);

	if (Report != NULL) {
		DialogBoxParamW(g_hInstance, MAKEINTRESOURCE(IDD_CHECK), Window, CheckDialogProc, (LPARAM) Report);
		LocalFree(Report);
	} else {
		MessageBoxW(Window, L"This file could not be read as a program.", L"Kex8", MB_ICONERROR | MB_OK);
	}
}

STATIC VOID ShowMissingFunctions(IN HWND Window)
{
	PCWSTR AppName = GetSelectedAppName(Window);
	PWSTR Report = NULL;

	if (AppName == NULL) {
		return;
	}

	Kex8CfgSummarizeMissing(AppName, &Report);

	if (Report != NULL) {
		g_ReportTitle = L"Functions the program did not find";
		DialogBoxParamW(g_hInstance, MAKEINTRESOURCE(IDD_CHECK), Window, CheckDialogProc, (LPARAM) Report);
		g_ReportTitle = NULL;
		LocalFree(Report);
	} else {
		MessageBoxW(Window, L"The log of this program could not be read.", L"Kex8", MB_ICONERROR | MB_OK);
	}
}

STATIC VOID AddProgram(IN HWND Window)
{
	WCHAR FileName[MAX_PATH];

	if (!AskForProgram(Window, FileName, ARRAYSIZE(FileName))) {
		return;
	}

	{
		BOOL Enabled = FALSE;

		// Adding a program twice must not reset its settings.
		IfeoReadEnabledState(FileName, &Enabled, NULL);

		if (!Enabled && !IfeoApplyToFile(FileName, TRUE, FALSE, L"auto", -1, -1, -1, -1, -1)) {
			MessageBoxW(Window, L"Could not write the Kex8 settings.", L"Kex8", MB_ICONERROR | MB_OK);
		}
	}

	RebuildAppList();
	RefreshListView(GetDlgItem(Window, IDC_LIST));
	UpdateButtonState(Window);
}

STATIC VOID RemoveSelected(IN HWND Window)
{
	PCWSTR AppName = GetSelectedAppName(Window);

	if (AppName == NULL) {
		return;
	}

	WriteState(Window, AppName, FALSE, FALSE, NULL, -1, -1, -1, -1, -1);

	RebuildAppList();
	RefreshListView(GetDlgItem(Window, IDC_LIST));
	UpdateButtonState(Window);
}

STATIC VOID ShowProperties(IN HWND Window, IN PCWSTR AppName)
{
	if (AppName != NULL) {
		PROPERTIES_DATA Data = { AppName };

		KexReadAdvancedOptions(AppName, &Data.Advanced);
		DialogBoxParamW(g_hInstance, MAKEINTRESOURCE(IDD_PROPERTIES), Window, PropertiesDialogProc, (LPARAM) &Data);
	}
}

STATIC INT_PTR CALLBACK PropertiesDialogProc(
	IN	HWND	Window,
	IN	UINT	Message,
	IN	WPARAM	WParam,
	IN	LPARAM	LParam)
{
	PROPERTIES_DATA *Data = (PROPERTIES_DATA *) GetWindowLongPtrW(Window, GWLP_USERDATA);
	INT_PTR Result;

	if (HandleDialogLook(Window, Message, WParam, LParam, IDOK, &Result)) {
		return Result;
	}

	switch (Message) {
	case WM_INITDIALOG: {
		HWND Combo;
		BOOL Enabled;
		BOOL Verbose;
		WCHAR DWriteMode[16];
		WCHAR Title[64 + MAX_PATH];
		WCHAR Note[160 + 2 * MAX_PATH];
		SHFILEINFOW FileInfo;
		PCWSTR AppName;
		PCWSTR Name;
		PCWSTR Dot;
		int Selection;

		Data = (PROPERTIES_DATA *) LParam;
		AppName = Data->AppName;
		SetWindowLongPtrW(Window, GWLP_USERDATA, (LONG_PTR) Data);

		swprintf_s(Title, ARRAYSIZE(Title), L"Kex8 Properties - %s", AppName);
		SetWindowTextW(Window, Title);

		ApplyTitleFont(Window);
		SetDlgItemTextW(Window, IDC_TITLE, AppName);

		ZeroMemory(&FileInfo, sizeof(FileInfo));

		if (SHGetFileInfoW(L"program.exe", FILE_ATTRIBUTE_NORMAL, &FileInfo, sizeof(FileInfo),
						   SHGFI_USEFILEATTRIBUTES | SHGFI_ICON | SHGFI_LARGEICON)) {

			// The icon lives as long as the control does.
			SendDlgItemMessageW(Window, IDC_HEADERICON, STM_SETICON, (WPARAM) FileInfo.hIcon, 0);
			SetPropW(Window, L"Kex8Icon", FileInfo.hIcon);
		}

		Name = BaseNameOf(AppName);
		Dot = wcsrchr(Name, L'.');

		swprintf_s(Note, ARRAYSIZE(Note),
			Name != AppName
				? L"This setting applies only to this file, %s.\n\nIts log is saved as %%AppData%%\\Kex8\\%.*s.log."
				: L"This setting applies to every program named %s.\n\nIts log is saved as %%AppData%%\\Kex8\\%.*s.log.",
			AppName, (int) (Dot ? Dot - Name : (ptrdiff_t) wcslen(Name)), Name);

		SetDlgItemTextW(Window, IDC_NOTE, Note);

		IfeoReadEnabledState(AppName, &Enabled, &Verbose);
		IfeoReadDWriteMode(AppName, DWriteMode, ARRAYSIZE(DWriteMode));

		CheckDlgButton(Window, IDC_ENABLE, Enabled ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_VERBOSE, Verbose ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_NOCHILD, IfeoReadDisableForChild(AppName) ? BST_CHECKED : BST_UNCHECKED);
		EnableWindow(GetDlgItem(Window, IDC_VERBOSE), Enabled);
		EnableWindow(GetDlgItem(Window, IDC_NOCHILD), Enabled);
		EnableWindow(GetDlgItem(Window, IDC_ADVANCED_OPTIONS), Enabled);

		Combo = GetDlgItem(Window, IDC_DWMODE);
		SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM) L"Auto");
		SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM) L"Native");
		SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM) L"DWriteCore");

		Selection = 0;
		if (_wcsicmp(DWriteMode, L"native") == 0) Selection = 1;
		else if (_wcsicmp(DWriteMode, L"core") == 0) Selection = 2;
		SendMessageW(Combo, CB_SETCURSEL, Selection, 0);
		EnableWindow(Combo, Enabled);

		Combo = GetDlgItem(Window, IDC_WINVER);

		for (Selection = 0; Selection < ARRAYSIZE(WinVerNames); ++Selection) {
			SendMessageW(Combo, CB_ADDSTRING, 0, (LPARAM) WinVerNames[Selection]);
		}

		SendMessageW(Combo, CB_SETCURSEL, IfeoReadWinVerSpoof(AppName), 0);
		EnableWindow(Combo, Enabled);

		return TRUE;
	}

	case WM_COMMAND:
		if (LOWORD(WParam) == IDC_ENABLE) {
			BOOL Enabled = (IsDlgButtonChecked(Window, IDC_ENABLE) == BST_CHECKED);
			EnableWindow(GetDlgItem(Window, IDC_VERBOSE), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_NOCHILD), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_ADVANCED_OPTIONS), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_DWMODE), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_WINVER), Enabled);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_ADVANCED_OPTIONS) {
			KexEditAdvancedOptions(g_hInstance, Window, Data->AppName, &Data->Advanced);
			return TRUE;
		} else if (LOWORD(WParam) == IDOK) {
			BOOL Enabled = (IsDlgButtonChecked(Window, IDC_ENABLE) == BST_CHECKED);
			BOOL Verbose = (IsDlgButtonChecked(Window, IDC_VERBOSE) == BST_CHECKED);
			int Selection = (int) SendMessageW(GetDlgItem(Window, IDC_DWMODE), CB_GETCURSEL, 0, 0);
			PCWSTR DWriteMode = (Selection == 1) ? L"native" : (Selection == 2) ? L"core" : L"auto";

			WriteState(Window, Data->AppName, Enabled, Verbose, DWriteMode,
					   (LONG) SendMessageW(GetDlgItem(Window, IDC_WINVER), CB_GETCURSEL, 0, 0),
					   IsDlgButtonChecked(Window, IDC_NOCHILD) == BST_CHECKED ? 1 : 0,
					   Data->Advanced.EnableD3D12 && IfeoProgramCanUseD3D12(Data->AppName) ? 1 : 0,
					   Data->Advanced.EnableVulkanSync2 ? 1 : 0, Data->Advanced.EnableVkd3d ? 1 : 0);

			EndDialog(Window, TRUE);
			return TRUE;
		} else if (LOWORD(WParam) == IDCANCEL) {
			EndDialog(Window, FALSE);
			return TRUE;
		}

		break;

	case WM_DESTROY: {
		HICON Icon = (HICON) RemovePropW(Window, L"Kex8Icon");

		if (Icon != NULL) {
			DestroyIcon(Icon);
		}

		break;
	}
	}

	return FALSE;
}

STATIC VOID LayoutMainWindow(IN HWND Window)
{
	RECT Client;
	RECT Units;
	RECT ListClient;
	HWND ListView;
	int MarginX;
	int MarginY;
	int ButtonWidth;
	int ButtonHeight;
	int TextX;
	int ListTop;
	int Gap;
	int ButtonX;
	int FooterTop;
	int Width;

	ListView = GetDlgItem(Window, IDC_LIST);

	if (ListView == NULL) {
		return;
	}

	GetClientRect(Window, &Client);

	//
	// The sizes in Kex8Cfg.rc are in dialog units.
	//

	SetRect(&Units, 8, 8, 62, 15);
	MapDialogRect(Window, &Units);
	MarginX = Units.left;
	MarginY = Units.top;
	ButtonWidth = Units.right;
	ButtonHeight = Units.bottom;

	SetRect(&Units, 38, 38, 0, 4);
	MapDialogRect(Window, &Units);
	TextX = Units.left;
	ListTop = Units.top;
	Gap = Units.bottom;

	ButtonX = Client.right - ButtonWidth - MarginX;
	FooterTop = Client.bottom - ButtonHeight - 2 * MarginY;

	Width = Client.right - TextX - MarginX;
	SetWindowPos(GetDlgItem(Window, IDC_TITLE), NULL, 0, 0, Width, MulDiv(Units.bottom, 13, 4), SWP_NOMOVE | SWP_NOZORDER);
	SetWindowPos(GetDlgItem(Window, IDC_SUBTITLE), NULL, 0, 0, Width, MulDiv(Units.bottom, 10, 4), SWP_NOMOVE | SWP_NOZORDER);

	MoveWindow(ListView, MarginX, ListTop, ButtonX - 2 * MarginX, FooterTop - MarginY - ListTop, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_ADD), ButtonX, ListTop, ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_REMOVE), ButtonX, ListTop + ButtonHeight + Gap, ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_PROPERTIES), ButtonX, ListTop + 2 * (ButtonHeight + Gap), ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_CHECK), ButtonX, ListTop + 3 * (ButtonHeight + Gap), ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_LOCATE), ButtonX, ListTop + 4 * (ButtonHeight + Gap), ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDC_MISSING), ButtonX, ListTop + 5 * (ButtonHeight + Gap), ButtonWidth, ButtonHeight, TRUE);
	MoveWindow(GetDlgItem(Window, IDCANCEL), ButtonX, FooterTop + MarginY, ButtonWidth, ButtonHeight, TRUE);

	GetClientRect(ListView, &ListClient);
	ListView_SetColumnWidth(ListView, 1, ButtonWidth);
	ListView_SetColumnWidth(ListView, 2, ButtonWidth * 3 / 4);
	ListView_SetColumnWidth(ListView, 3, ButtonWidth + MarginX);
	ListView_SetColumnWidth(ListView, 0, max(ListClient.right - ButtonWidth * 11 / 4 - MarginX, ButtonWidth));

	InvalidateRect(Window, NULL, TRUE);
}

STATIC VOID RefreshMainWindow(IN HWND Window)
{
	RebuildAppList();
	RefreshListView(GetDlgItem(Window, IDC_LIST));
	UpdateButtonState(Window);
}

STATIC INT_PTR CALLBACK MainDialogProc(
	IN	HWND	Window,
	IN	UINT	Message,
	IN	WPARAM	WParam,
	IN	LPARAM	LParam)
{
	INT_PTR Result;

	if (HandleDialogLook(Window, Message, WParam, LParam, IDCANCEL, &Result)) {
		return Result;
	}

	switch (Message) {
	case WM_INITDIALOG: {
		RECT Size;

		SendMessageW(Window, WM_SETICON, ICON_BIG, (LPARAM) LoadImageW(
			g_hInstance, MAKEINTRESOURCEW(IDI_KEX8), IMAGE_ICON,
			GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));

		SendMessageW(Window, WM_SETICON, ICON_SMALL, (LPARAM) LoadImageW(
			g_hInstance, MAKEINTRESOURCEW(IDI_KEX8), IMAGE_ICON,
			GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));

		GetWindowRect(Window, &Size);
		g_MinimumSize.x = (Size.right - Size.left) * 3 / 4;
		g_MinimumSize.y = (Size.bottom - Size.top) * 3 / 4;

		ApplyTitleFont(Window);
		InitializeListView(GetDlgItem(Window, IDC_LIST));
		RefreshListView(GetDlgItem(Window, IDC_LIST));
		UpdateButtonState(Window);
		LayoutMainWindow(Window);
		return TRUE;
	}

	case WM_GETMINMAXINFO:
		((MINMAXINFO *) LParam)->ptMinTrackSize = g_MinimumSize;
		return TRUE;

	case WM_COMMAND:
		if (LOWORD(WParam) == IDC_ADD) {
			AddProgram(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_REMOVE) {
			RemoveSelected(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_CHECK) {
			CheckSelected(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_MISSING) {
			ShowMissingFunctions(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_LOCATE) {
			LocateSelected(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDC_PROPERTIES) {
			ShowProperties(Window, GetSelectedAppName(Window));
			RefreshMainWindow(Window);
			return TRUE;
		} else if (LOWORD(WParam) == IDOK || LOWORD(WParam) == IDCANCEL) {
			EndDialog(Window, 0);
			return TRUE;
		}

		break;

	case WM_NOTIFY:
		if (((LPNMHDR) LParam)->code == NM_DBLCLK) {
			ShowProperties(Window, GetSelectedAppName(Window));
			RefreshMainWindow(Window);
			return TRUE;
		} else if (((LPNMHDR) LParam)->code == LVN_ITEMCHANGED) {
			UpdateButtonState(Window);
			return TRUE;
		} else if (((LPNMHDR) LParam)->code == LVN_GETEMPTYMARKUP) {
			NMLVEMPTYMARKUP *Markup = (NMLVEMPTYMARKUP *) LParam;

			Markup->dwFlags = EMF_CENTERED;
			lstrcpynW(Markup->szMarkup, L"No programs use Kex8 yet. Click Add to choose one.", ARRAYSIZE(Markup->szMarkup));
			SetWindowLongPtrW(Window, DWLP_MSGRESULT, TRUE);
			return TRUE;
		}

		break;

	case WM_SIZE:
		if (WParam != SIZE_MINIMIZED) {
			LayoutMainWindow(Window);
		}

		return TRUE;

	case WM_CLOSE:
		EndDialog(Window, 0);
		return TRUE;
	}

	return FALSE;
}

VOID Kex8CfgOpenGUI(IN HINSTANCE InstanceHandle)
{
	INITCOMMONCONTROLSEX InitControls;

	g_hInstance = InstanceHandle;

	InitControls.dwSize = sizeof(InitControls);
	InitControls.dwICC = ICC_LISTVIEW_CLASSES;
	InitCommonControlsEx(&InitControls);

	RebuildAppList();

	DialogBoxParamW(InstanceHandle, MAKEINTRESOURCE(IDD_MAIN), NULL, MainDialogProc, 0);

	FreeAppList();

	if (g_TitleFont != NULL) {
		DeleteObject(g_TitleFont);
		g_TitleFont = NULL;
	}
}

