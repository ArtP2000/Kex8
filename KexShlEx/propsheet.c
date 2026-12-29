///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     propsheet.c
//
// Abstract:
//
//     Dialog procedure and property-sheet-page callback of the Kex8 page.
//
///////////////////////////////////////////////////////////////////////////////

#include "KexShlEx.h"
#include "resource.h"
#include "AdvancedOptions.h"

STATIC PCWSTR CONST WinVerNames[] = { L"Real version", L"Windows 7", L"Windows 8", L"Windows 8.1", L"Windows 10", L"Windows 11" };

typedef struct {
	KEXSHLEX	*Object;
	BOOL		SettingsChanged;
	HFONT		TitleFont;
	KEX_ADVANCED_OPTIONS Advanced;
} PROPSHEETDATA;

STATIC VOID UpdateNote(
	IN	HWND		Window,
	IN	KEXSHLEX	*Object,
	IN	BOOL		EnabledByName)
{
	WCHAR Note[160 + 2 * MAX_PATH];
	PCWSTR Name = Object->ExeBaseName;
	PCWSTR Dot = wcsrchr(Name, L'.');
	int Stem = (int) (Dot ? Dot - Name : (ptrdiff_t) wcslen(Name));

	swprintf_s(Note, ARRAYSIZE(Note),
		EnabledByName
			? L"Kex8 is enabled for every program named %s. Click Apply to limit it to this file.\n\nIts log is saved as %%AppData%%\\Kex8\\%.*s.log."
			: L"This setting applies only to this file, not to other programs named %s.\n\nIts log is saved as %%AppData%%\\Kex8\\%.*s.log.",
		Name, Stem, Name);

	SetDlgItemTextW(Window, IDC_NOTE, Note);
}

INT_PTR CALLBACK ShlExDialogProc(
	IN	HWND	Window,
	IN	UINT	Message,
	IN	WPARAM	WParam,
	IN	LPARAM	LParam)
{
	PROPSHEETDATA *Data;

	Data = (PROPSHEETDATA *) GetWindowLongPtr(Window, GWLP_USERDATA);

	switch (Message) {
	case WM_INITDIALOG: {
		LPPROPSHEETPAGE PropSheetPage;
		KEXSHLEX *Object;
		HWND Combo;
		BOOL Enabled;
		BOOL Verbose;
		WCHAR DWriteMode[16];
		int Selection;
		BOOL HasPathEntry;
		PCWSTR Program;

		PropSheetPage = (LPPROPSHEETPAGE) LParam;
		Object = (KEXSHLEX *) PropSheetPage->lParam;

		Data = (PROPSHEETDATA *) LocalAlloc(LPTR, sizeof(*Data));

		if (Data != NULL) {
			Data->Object = Object;
			Data->SettingsChanged = FALSE;
			SetWindowLongPtr(Window, GWLP_USERDATA, (LONG_PTR) Data);
		}

		Enabled = FALSE;
		Verbose = FALSE;
		// What an older version wrote for the name applies until this is applied.
		HasPathEntry = IfeoHasPathEntry(Object->ExeFullPath);
		Program = HasPathEntry ? Object->ExeFullPath : Object->ExeBaseName;

		IfeoReadEnabledState(Program, &Enabled, &Verbose);
		IfeoReadDWriteMode(Program, DWriteMode, ARRAYSIZE(DWriteMode));
		if (Data != NULL) {
			KexReadAdvancedOptions(Program, &Data->Advanced);
		}

		CheckDlgButton(Window, IDC_ENABLE_KEX8, Enabled ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_VERBOSE, Verbose ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_NOCHILD, IfeoReadDisableForChild(Program) ? BST_CHECKED : BST_UNCHECKED);
		EnableWindow(GetDlgItem(Window, IDC_VERBOSE), Enabled);
		EnableWindow(GetDlgItem(Window, IDC_NOCHILD), Enabled);
		EnableWindow(GetDlgItem(Window, IDC_ADVANCED_OPTIONS), Enabled && Data != NULL);

		// DirectWrite mode combo: 0 = Auto, 1 = Native, 2 = DWriteCore.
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

		SendMessageW(Combo, CB_SETCURSEL, IfeoReadWinVerSpoof(Program), 0);
		EnableWindow(Combo, Enabled);

		if (Data != NULL) {
			LOGFONTW Font;

			if (GetObjectW((HFONT) SendMessageW(Window, WM_GETFONT, 0, 0), sizeof(Font), &Font) != 0) {
				Font.lfWeight = FW_BOLD;
				Data->TitleFont = CreateFontIndirectW(&Font);
				SendDlgItemMessageW(Window, IDC_KEX8_TITLE, WM_SETFONT, (WPARAM) Data->TitleFont, FALSE);
			}
		}

		UpdateNote(Window, Object, !HasPathEntry && Enabled);

		if (!HasPathEntry && Enabled && Data != NULL) {
			Data->SettingsChanged = TRUE;
			PropSheet_Changed(GetParent(Window), Window);
		}

		return TRUE;
	}

	case WM_COMMAND:
		if (LOWORD(WParam) == IDC_ENABLE_KEX8) {
			BOOL Enabled = (IsDlgButtonChecked(Window, IDC_ENABLE_KEX8) == BST_CHECKED);
			EnableWindow(GetDlgItem(Window, IDC_VERBOSE), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_NOCHILD), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_ADVANCED_OPTIONS), Enabled && Data != NULL);
			EnableWindow(GetDlgItem(Window, IDC_DWMODE), Enabled);
			EnableWindow(GetDlgItem(Window, IDC_WINVER), Enabled);
		}

		if (LOWORD(WParam) == IDC_ADVANCED_OPTIONS) {
			if (Data != NULL && KexEditAdvancedOptions(g_hModule, Window, Data->Object->ExeFullPath, &Data->Advanced)) {
				Data->SettingsChanged = TRUE;
				PropSheet_Changed(GetParent(Window), Window);
			}
			return TRUE;
		}

		if (LOWORD(WParam) == IDC_ENABLE_KEX8 ||
			LOWORD(WParam) == IDC_VERBOSE ||
			LOWORD(WParam) == IDC_NOCHILD ||
			((LOWORD(WParam) == IDC_DWMODE || LOWORD(WParam) == IDC_WINVER) && HIWORD(WParam) == CBN_SELCHANGE)) {

			if (Data != NULL) {
				Data->SettingsChanged = TRUE;
			}

			PropSheet_Changed(GetParent(Window), Window);
		}

		break;

	case WM_NOTIFY: {
		LPNMHDR Header = (LPNMHDR) LParam;

		if (Header->code == PSN_APPLY && Data != NULL && Data->SettingsChanged) {
			BOOL Enabled = (IsDlgButtonChecked(Window, IDC_ENABLE_KEX8) == BST_CHECKED);
			BOOL Verbose = (IsDlgButtonChecked(Window, IDC_VERBOSE) == BST_CHECKED);
			int Selection = (int) SendMessageW(GetDlgItem(Window, IDC_DWMODE), CB_GETCURSEL, 0, 0);
			PCWSTR DWriteMode = (Selection == 1) ? L"native" : (Selection == 2) ? L"core" : L"auto";
			LONG WinVerSpoof = (LONG) SendMessageW(GetDlgItem(Window, IDC_WINVER), CB_GETCURSEL, 0, 0);

			if (!ShlExApplyEnabledState(Data->Object->ExeFullPath, Enabled, Verbose, DWriteMode, WinVerSpoof,
										IsDlgButtonChecked(Window, IDC_NOCHILD) == BST_CHECKED,
									Data->Advanced.EnableD3D12 &&
										IfeoProgramCanUseD3D12(Data->Object->ExeFullPath),
									Data->Advanced.EnableVulkanSync2, Data->Advanced.EnableVkd3d)) {
				MessageBoxW(Window,
					L"Could not write the Kex8 settings.\n\n"
					L"The Kex8 elevation task may be missing, or the User Account\n"
					L"Control prompt was cancelled.",
					L"Kex8", MB_ICONERROR);

				SetWindowLongPtr(Window, DWLP_MSGRESULT, PSNRET_INVALID_NOCHANGEPAGE);
				return TRUE;
			}

			Data->SettingsChanged = FALSE;
			UpdateNote(Window, Data->Object, FALSE);
		}

		break;
	}

	case WM_DESTROY:
		if (Data != NULL) {
			if (Data->TitleFont != NULL) {
				DeleteObject(Data->TitleFont);
			}

			LocalFree(Data);
			SetWindowLongPtr(Window, GWLP_USERDATA, 0);
		}

		break;
	}

	return FALSE;
}

UINT CALLBACK ShlExPropSheetCallback(
	IN		HWND				Window,
	IN		UINT				Message,
	IN OUT	LPPROPSHEETPAGE		PropSheetPage)
{
	KEXSHLEX *Object;

	UNREFERENCED_PARAMETER(Window);

	Object = (KEXSHLEX *) PropSheetPage->lParam;

	switch (Message) {
	case PSPCB_ADDREF:
		ShlExObjectAddRef(Object);
		break;

	case PSPCB_RELEASE:
		ShlExObjectRelease(Object);
		break;
	}

	return 1;
}
