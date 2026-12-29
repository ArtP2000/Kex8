#include "AdvancedOptions.h"
#include "IfeoConfig.h"

typedef struct _ADVANCED_DIALOG_DATA {
	PCWSTR Program;
	KEX_ADVANCED_OPTIONS *Options;
} ADVANCED_DIALOG_DATA;

VOID KexReadAdvancedOptions(
	IN	PCWSTR					Program,
	OUT	KEX_ADVANCED_OPTIONS	*Options)
{
	Options->EnableVkd3d = IfeoReadEnableVkd3d(Program);
	Options->EnableD3D12 = !Options->EnableVkd3d && IfeoReadEnableD3D12(Program);
	Options->EnableVulkanSync2 = IfeoReadEnableVulkanSync2(Program);
}

static INT_PTR CALLBACK AdvancedOptionsDialogProc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
	if (Message == WM_INITDIALOG) {
		const ADVANCED_DIALOG_DATA *Data = (const ADVANCED_DIALOG_DATA *) LParam;
		SetWindowLongPtrW(Window, DWLP_USER, LParam);
		CheckDlgButton(Window, IDC_ADVANCED_D3D12, Data->Options->EnableD3D12 ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_ADVANCED_SYNC2, Data->Options->EnableVulkanSync2 ? BST_CHECKED : BST_UNCHECKED);
		CheckDlgButton(Window, IDC_ADVANCED_VKD3D, Data->Options->EnableVkd3d ? BST_CHECKED : BST_UNCHECKED);
		EnableWindow(GetDlgItem(Window, IDC_ADVANCED_D3D12), IfeoProgramCanUseD3D12(Data->Program));
		EnableWindow(GetDlgItem(Window, IDC_ADVANCED_SYNC2), IfeoProgramCanUseVulkanSync2(Data->Program));
		return TRUE;
	}

	if (Message == WM_COMMAND) {
		switch (LOWORD(WParam)) {
		case IDC_ADVANCED_D3D12:
			if (IsDlgButtonChecked(Window, IDC_ADVANCED_D3D12) == BST_CHECKED) {
				CheckDlgButton(Window, IDC_ADVANCED_VKD3D, BST_UNCHECKED);
			}
			return TRUE;

		case IDC_ADVANCED_VKD3D:
			if (IsDlgButtonChecked(Window, IDC_ADVANCED_VKD3D) == BST_CHECKED) {
				CheckDlgButton(Window, IDC_ADVANCED_D3D12, BST_UNCHECKED);
			}
			return TRUE;

		case IDOK: {
			const ADVANCED_DIALOG_DATA *Data = (const ADVANCED_DIALOG_DATA *) GetWindowLongPtrW(Window, DWLP_USER);
			BOOL D3D12 = IsDlgButtonChecked(Window, IDC_ADVANCED_D3D12) == BST_CHECKED;
			BOOL Sync2 = IsDlgButtonChecked(Window, IDC_ADVANCED_SYNC2) == BST_CHECKED;
			BOOL Vkd3d = IsDlgButtonChecked(Window, IDC_ADVANCED_VKD3D) == BST_CHECKED;
			BOOL Changed = D3D12 != Data->Options->EnableD3D12 ||
				Sync2 != Data->Options->EnableVulkanSync2 || Vkd3d != Data->Options->EnableVkd3d;

			Data->Options->EnableD3D12 = D3D12;
			Data->Options->EnableVulkanSync2 = Sync2;
			Data->Options->EnableVkd3d = Vkd3d;
			EndDialog(Window, Changed ? IDOK : IDCANCEL);
			return TRUE;
		}

		case IDCANCEL:
			EndDialog(Window, IDCANCEL);
			return TRUE;
		}
	}

	return FALSE;
}

BOOL KexEditAdvancedOptions(
	IN		HINSTANCE				Instance,
	IN		HWND					Parent,
	IN		PCWSTR					Program,
	IN OUT	KEX_ADVANCED_OPTIONS	*Options)
{
	ADVANCED_DIALOG_DATA Data = { Program, Options };

	return DialogBoxParamW(Instance, MAKEINTRESOURCEW(IDD_ADVANCED_OPTIONS), Parent,
		AdvancedOptionsDialogProc, (LPARAM) &Data) == IDOK;
}
