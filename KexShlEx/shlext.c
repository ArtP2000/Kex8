///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     shlext.c
//
// Abstract:
//
//     Implements the IShellExtInit and IShellPropSheetExt interfaces of the
//     KexShlEx object. The object layout puts the IShellExtInit vtable pointer
//     at offset 0 and the IShellPropSheetExt vtable pointer at offset
//     sizeof(PVOID); the thunk functions convert the interface pointer back to
//     the object pointer accordingly.
//
///////////////////////////////////////////////////////////////////////////////

#include "KexShlEx.h"
#include "resource.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

HANDLE g_ActivationContext = INVALID_HANDLE_VALUE;

//
// The manifest which the linker embeds in a DLL is resource 2.
//
STATIC HANDLE ShlExGetActivationContext(
	VOID)
{
	ACTCTXW Context;
	HANDLE New;
	HANDLE Existing;

	if (g_ActivationContext != INVALID_HANDLE_VALUE) {
		return g_ActivationContext;
	}

	ZeroMemory(&Context, sizeof(Context));
	Context.cbSize = sizeof(Context);
	Context.dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID | ACTCTX_FLAG_HMODULE_VALID;
	Context.hModule = g_hModule;
	Context.lpResourceName = MAKEINTRESOURCEW(2);

	New = CreateActCtxW(&Context);

	if (New == INVALID_HANDLE_VALUE) {
		return INVALID_HANDLE_VALUE;
	}

	Existing = InterlockedCompareExchangePointer(&g_ActivationContext, New, INVALID_HANDLE_VALUE);

	if (Existing != INVALID_HANDLE_VALUE) {
		ReleaseActCtx(New);
		return Existing;
	}

	return New;
}

#define KEXSHLEX_FROM_SHELLEXTINIT(This)			((KEXSHLEX *) (This))
#define KEXSHLEX_FROM_SHELLPROPSHEETEXT(This)		((KEXSHLEX *) ((BYTE *) (This) - FIELD_OFFSET(KEXSHLEX, pShellPropSheetExtVtbl)))

STATIC HRESULT ShlExQueryInterface(
	IN	KEXSHLEX	*This,
	IN	REFIID		RefIID,
	OUT	void		**ObjectOut)
{
	if (ObjectOut == NULL) {
		return E_POINTER;
	}

	*ObjectOut = NULL;

	if (IsEqualIID(RefIID, &IID_IUnknown) ||
		IsEqualIID(RefIID, &IID_IShellExtInit)) {

		*ObjectOut = &This->pShellExtInitVtbl;
	} else if (IsEqualIID(RefIID, &IID_IShellPropSheetExt)) {
		*ObjectOut = &This->pShellPropSheetExtVtbl;
	} else {
		return E_NOINTERFACE;
	}

	InterlockedIncrement(&This->RefCount);
	return S_OK;
}

ULONG ShlExObjectAddRef(
	IN	KEXSHLEX	*This)
{
	return InterlockedIncrement(&This->RefCount);
}

ULONG ShlExObjectRelease(
	IN	KEXSHLEX	*This)
{
	LONG NewRefCount = InterlockedDecrement(&This->RefCount);

	if (NewRefCount == 0) {
		InterlockedDecrement(&g_DllRefCount);
		LocalFree(This);
		return 0;
	}

	return NewRefCount;
}

//
// IShellExtInit thunks.
//

STATIC HRESULT STDMETHODCALLTYPE ShellExtInit_QueryInterface(
	IN	IShellExtInit	*This,
	IN	REFIID			RefIID,
	OUT	void			**ObjectOut)
{
	return ShlExQueryInterface(KEXSHLEX_FROM_SHELLEXTINIT(This), RefIID, ObjectOut);
}

STATIC ULONG STDMETHODCALLTYPE ShellExtInit_AddRef(
	IN	IShellExtInit	*This)
{
	return ShlExObjectAddRef(KEXSHLEX_FROM_SHELLEXTINIT(This));
}

STATIC ULONG STDMETHODCALLTYPE ShellExtInit_Release(
	IN	IShellExtInit	*This)
{
	return ShlExObjectRelease(KEXSHLEX_FROM_SHELLEXTINIT(This));
}

//
// IShellPropSheetExt thunks.
//

STATIC HRESULT STDMETHODCALLTYPE ShellPropSheetExt_QueryInterface(
	IN	IShellPropSheetExt	*This,
	IN	REFIID				RefIID,
	OUT	void				**ObjectOut)
{
	return ShlExQueryInterface(KEXSHLEX_FROM_SHELLPROPSHEETEXT(This), RefIID, ObjectOut);
}

STATIC ULONG STDMETHODCALLTYPE ShellPropSheetExt_AddRef(
	IN	IShellPropSheetExt	*This)
{
	return ShlExObjectAddRef(KEXSHLEX_FROM_SHELLPROPSHEETEXT(This));
}

STATIC ULONG STDMETHODCALLTYPE ShellPropSheetExt_Release(
	IN	IShellPropSheetExt	*This)
{
	return ShlExObjectRelease(KEXSHLEX_FROM_SHELLPROPSHEETEXT(This));
}

//
// Returns the extension of a path, or NULL. Prefers the last dot after the last
// path separator.
//
STATIC PCWSTR FindExtension(
	IN	PCWSTR	Path)
{
	PCWSTR p = Path + wcslen(Path);

	while (p > Path) {
		--p;

		if (*p == L'.') {
			return p;
		}

		if (*p == L'\\' || *p == L'/') {
			break;
		}
	}

	return NULL;
}

//
// Returns a pointer to the file name (after the last '\' or '/').
//
STATIC PCWSTR FindFileName(
	IN	PCWSTR	Path)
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

//
// Resolves a .lnk file in place to the path of its target.
//
STATIC HRESULT ResolveLnkTarget(
	IN OUT	PWSTR	Path,
	IN		DWORD	PathCch)
{
	IShellLinkW *ShellLink = NULL;
	IPersistFile *PersistFile = NULL;
	HRESULT Result;

	Result = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **) &ShellLink);

	if (FAILED(Result)) {
		return Result;
	}

	Result = ShellLink->lpVtbl->QueryInterface(ShellLink, &IID_IPersistFile, (void **) &PersistFile);

	if (SUCCEEDED(Result)) {
		Result = PersistFile->lpVtbl->Load(PersistFile, Path, STGM_READ);

		if (SUCCEEDED(Result)) {
			Result = ShellLink->lpVtbl->Resolve(ShellLink, NULL, SLR_NOTRACK | SLR_NOSEARCH | SLR_NO_UI | SLR_NOUPDATE);

			if (SUCCEEDED(Result)) {
				WCHAR Target[MAX_PATH];

				// A shortcut to something other than a file succeeds with no path.
				Target[0] = L'\0';

				Result = ShellLink->lpVtbl->GetPath(ShellLink, Target, ARRAYSIZE(Target), NULL, SLGP_UNCPRIORITY);

				if (SUCCEEDED(Result)) {
					wcscpy_s(Path, PathCch, Target);
				}
			}
		}

		PersistFile->lpVtbl->Release(PersistFile);
	}

	ShellLink->lpVtbl->Release(ShellLink);
	return Result;
}

STATIC HRESULT STDMETHODCALLTYPE ShellExtInit_Initialize(
	IN	IShellExtInit	*This,
	IN	LPCITEMIDLIST	FolderIdList,
	IN	LPDATAOBJECT	DataObject,
	IN	HKEY			ProgIdKey)
{
	KEXSHLEX *Object = KEXSHLEX_FROM_SHELLEXTINIT(This);
	FORMATETC Format;
	STGMEDIUM StorageMedium;
	HDROP Drop;
	UINT NumberOfFiles;
	PCWSTR Extension;

	UNREFERENCED_PARAMETER(FolderIdList);
	UNREFERENCED_PARAMETER(ProgIdKey);

	if (DataObject == NULL) {
		return E_INVALIDARG;
	}

	Format.cfFormat = CF_HDROP;
	Format.ptd = NULL;
	Format.dwAspect = DVASPECT_CONTENT;
	Format.lindex = -1;
	Format.tymed = TYMED_HGLOBAL;

	if (FAILED(DataObject->lpVtbl->GetData(DataObject, &Format, &StorageMedium))) {
		return E_FAIL;
	}

	Drop = (HDROP) StorageMedium.hGlobal;
	NumberOfFiles = DragQueryFile(Drop, 0xFFFFFFFF, NULL, 0);

	if (NumberOfFiles != 1) {
		ReleaseStgMedium(&StorageMedium);
		return E_FAIL;
	}

	DragQueryFile(Drop, 0, Object->ExeFullPath, ARRAYSIZE(Object->ExeFullPath));
	ReleaseStgMedium(&StorageMedium);

	Extension = FindExtension(Object->ExeFullPath);

	if (Extension != NULL && _wcsicmp(Extension, L".lnk") == 0) {
		if (FAILED(ResolveLnkTarget(Object->ExeFullPath, ARRAYSIZE(Object->ExeFullPath)))) {
			return E_FAIL;
		}

		Extension = FindExtension(Object->ExeFullPath);
	}

	if (Extension == NULL ||
		(_wcsicmp(Extension, L".exe") != 0 && _wcsicmp(Extension, L".msi") != 0)) {

		return E_NOTIMPL;
	}

	wcscpy_s(Object->ExeBaseName, ARRAYSIZE(Object->ExeBaseName), FindFileName(Object->ExeFullPath));

	return S_OK;
}

STATIC HRESULT STDMETHODCALLTYPE ShellPropSheetExt_AddPages(
	IN	IShellPropSheetExt		*This,
	IN	LPFNADDPROPSHEETPAGE	AddPage,
	IN	LPARAM					LParam)
{
	KEXSHLEX *Object = KEXSHLEX_FROM_SHELLPROPSHEETEXT(This);
	PROPSHEETPAGE Page;
	HPROPSHEETPAGE PageHandle;

	if (AddPage == NULL) {
		return E_INVALIDARG;
	}

	if (!ShlExIsFileAllowed(Object->ExeFullPath)) {
		return E_FAIL;
	}

	ZeroMemory(&Page, sizeof(Page));
	Page.dwSize = sizeof(Page);
	Page.dwFlags = PSP_USETITLE | PSP_USECALLBACK;

	//
	// The sheet creates the controls of the page in this context, which is what
	// gives them the visual styles.
	//

	Page.hActCtx = ShlExGetActivationContext();

	if (Page.hActCtx != INVALID_HANDLE_VALUE) {
		Page.dwFlags |= PSP_USEFUSIONCONTEXT;
	}

	Page.hInstance = g_hModule;
	Page.pszTemplate = MAKEINTRESOURCE(IDD_KEX8_PROPSHEET);
	Page.pszTitle = L"Kex8";
	Page.pfnDlgProc = ShlExDialogProc;
	Page.pfnCallback = ShlExPropSheetCallback;
	Page.lParam = (LPARAM) Object;

	PageHandle = CreatePropertySheetPage(&Page);

	if (PageHandle == NULL) {
		return E_OUTOFMEMORY;
	}

	if (!AddPage(PageHandle, LParam)) {
		DestroyPropertySheetPage(PageHandle);
		return E_FAIL;
	}

	return S_OK;
}

STATIC HRESULT STDMETHODCALLTYPE ShellPropSheetExt_ReplacePage(
	IN	IShellPropSheetExt		*This,
	IN	UINT					PageId,
	IN	LPFNADDPROPSHEETPAGE	ReplacePage,
	IN	LPARAM					LParam)
{
	UNREFERENCED_PARAMETER(This);
	UNREFERENCED_PARAMETER(PageId);
	UNREFERENCED_PARAMETER(ReplacePage);
	UNREFERENCED_PARAMETER(LParam);

	return E_NOTIMPL;
}

IShellExtInitVtbl g_ShellExtInitVtbl = {
	ShellExtInit_QueryInterface,
	ShellExtInit_AddRef,
	ShellExtInit_Release,
	ShellExtInit_Initialize
};

IShellPropSheetExtVtbl g_ShellPropSheetExtVtbl = {
	ShellPropSheetExt_QueryInterface,
	ShellPropSheetExt_AddRef,
	ShellPropSheetExt_Release,
	ShellPropSheetExt_AddPages,
	ShellPropSheetExt_ReplacePage
};

HRESULT ShlExCreateInstance(
	IN	REFIID	RefIID,
	OUT	void	**ObjectOut)
{
	KEXSHLEX *Object;
	HRESULT Result;

	if (ObjectOut == NULL) {
		return E_POINTER;
	}

	*ObjectOut = NULL;

	Object = (KEXSHLEX *) LocalAlloc(LPTR, sizeof(*Object));

	if (Object == NULL) {
		return E_OUTOFMEMORY;
	}

	Object->pShellExtInitVtbl = &g_ShellExtInitVtbl;
	Object->pShellPropSheetExtVtbl = &g_ShellPropSheetExtVtbl;

	InterlockedIncrement(&g_DllRefCount);

	Result = ShlExQueryInterface(Object, RefIID, ObjectOut);

	if (FAILED(Result)) {
		InterlockedDecrement(&g_DllRefCount);
		LocalFree(Object);
	}

	return Result;
}