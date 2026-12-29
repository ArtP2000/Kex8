; ============================================================================
;  Kex8 installer / uninstaller (NSIS 3.x)
;
;  Build Kex8.sln first (Release, both x64 and Win32), then compile this file:
;
;    makensis Installer\Kex8.nsi
;
;  The installer writes:
;    - KxDll.dll (x64)  -> %WINDIR%\System32
;    - KxDll.dll (x86)  -> %WINDIR%\SysWOW64 (64-bit OS) / System32 (32-bit OS)
;    - KxBase.dll, KxNt.dll, KxUser.dll -> %InstallDir%\Kex64 and \Kex32
;    - KexShlEx.dll (x64), KexShl32.dll (x86) -> %InstallDir%
;    - HKLM\SOFTWARE\Kex8  KexDir = %InstallDir% (64-bit view)
;    - the Kex8 property-sheet extension (exefile, lnkfile, Msi.Package)
;    - the service Kex8Svc, and the limited mode for some programs of Windows
; ============================================================================

Unicode true
RequestExecutionLevel admin
SetCompressor lzma
ManifestDPIAware true

Target amd64-unicode

!include "x64.nsh"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "MUI2.nsh"

Name "Kex8"
Caption "Kex8 Setup"

!define APPNAME "Kex8"
!searchparse /file "..\Common Headers\Kex8Version.h" '#define KEX8_VERSION_STR "' VERSION '"'
; makensis /DOUTFILE=<path> writes the setup somewhere else, e.g. for a test build.
!ifndef OUTFILE
!define OUTFILE "Kex8-Setup-${VERSION}.exe"
!endif
OutFile "${OUTFILE}"
!define CLSID_KEXSHLEX "{26316A17-69AF-4878-A8CD-4F0C7DFF0576}"
!define CLSID_EXECHOOK "{8F1C2E5A-3D47-4B96-A1E2-7C60D9B4F318}"
!define EXPLORER_KEY "SOFTWARE\Microsoft\Windows\CurrentVersion"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Kex8"
!define PROPAGATION_KEY "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\{Kex8PropagationVirtualKey}"

!define BUILD64 "..\Build\x64\Release"
!define BUILD32 "..\Build\Win32\Release"
!define PREBUILT "..\Prebuilt DLLs"
!define VULKAN_EXPLICIT_LAYERS "SOFTWARE\Khronos\Vulkan\ExplicitLayers"
!define SYNC2_DLL "VkLayer_khronos_synchronization2.dll"
!define SYNC2_JSON "VkLayer_khronos_synchronization2.json"
!define SYNC2_BUILD64 "..\Build\VulkanSync2\x64\layer\Release"
!define SYNC2_BUILD32 "..\Build\VulkanSync2\x86\layer\Release"

; The name which older versions registered the property sheet handler under.
; VxKex uses the same name, so the key is only ours if it holds our CLSID.
!macro RemoveOldShellKey FILETYPE
	ReadRegStr $1 HKLM "SOFTWARE\Classes\${FILETYPE}\shellex\PropertySheetHandlers\KexShlEx Property Page" ""
	StrCmp $1 "${CLSID_KEXSHLEX}" 0 +2
	DeleteRegKey HKLM "SOFTWARE\Classes\${FILETYPE}\shellex\PropertySheetHandlers\KexShlEx Property Page"
!macroend

; A hook of the shell which versions up to 0.3.0 installed. The policy value may be
; there for another program, so it only goes if that hook was ours.
!macro RemoveExecuteHook
	ReadRegStr $1 HKLM "${EXPLORER_KEY}\Explorer\ShellExecuteHooks" "${CLSID_EXECHOOK}"
	${If} $1 != ""
		DeleteRegValue HKLM "${EXPLORER_KEY}\Policies\Explorer" "EnableShellExecuteHooks"
	${EndIf}
	DeleteRegKey HKLM "SOFTWARE\Classes\CLSID\${CLSID_EXECHOOK}"
	DeleteRegValue HKLM "${EXPLORER_KEY}\Explorer\ShellExecuteHooks" "${CLSID_EXECHOOK}"
!macroend

!macro RemoveOldShellKeys
	!insertmacro RemoveOldShellKey "exefile"
	!insertmacro RemoveOldShellKey "lnkfile"
	!insertmacro RemoveOldShellKey "Msi.Package"
!macroend

; Kex8 goes to %ProgramFiles%\Kex8 and nowhere else: the folder page shows it
; with the field and the Browse button disabled, and .onInit sets it again over
; /D=. KxDll in every Kex8 process loads the extended DLLs from there, and only
; administrators can write to it.
InstallDir "$PROGRAMFILES64\Kex8"

Function .onInit
	${IfNot} ${IsWin8.1}
	${OrIfNot} ${RunningX64}
		MessageBox MB_ICONSTOP "Kex8 requires 64-bit Windows 8.1 with Update (KB2919355).$\n$\nThis version of Windows is not supported."
		Abort
	${EndIf}

	StrCpy $INSTDIR "$PROGRAMFILES64\Kex8"

	; An older version in another folder: its files may be in use, and removing it
	; also removes the settings of programs, so that is left to the user.
	SetRegView 64
	ReadRegStr $0 HKLM "SOFTWARE\Kex8" "KexDir"
	${If} $0 != ""
	${AndIf} $0 != $INSTDIR
	${AndIf} ${FileExists} "$0\Kex8Cfg.exe"
		MessageBox MB_ICONSTOP "Kex8 is installed in $0.$\n$\nThis version goes to $INSTDIR only. Uninstall Kex8 first (Control Panel, Programs and Features), then run this setup again." /SD IDOK
		SetErrorLevel 2
		Abort
	${EndIf}
FunctionEnd

!define MUI_ICON "Setup.ico"
!define MUI_UNICON "Uninstall.ico"

!define MUI_LICENSEPAGE_TEXT_TOP "Kex8 contains parts of other projects, under these terms."
!insertmacro MUI_PAGE_LICENSE "Licenses\THIRD-PARTY.txt"

!define MUI_DIRECTORYPAGE_TEXT_TOP "Kex8 is always installed in this folder: every program which uses Kex8 loads its DLLs from there."
!define MUI_PAGE_CUSTOMFUNCTION_SHOW DirectoryPageShow
!insertmacro MUI_PAGE_DIRECTORY

!insertmacro MUI_PAGE_INSTFILES

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

; The folder field (1019) and the Browse button (1001) of the folder page, grey.
Function DirectoryPageShow
	FindWindow $0 "#32770" "" $HWNDPARENT
	GetDlgItem $1 $0 1019
	EnableWindow $1 0
	GetDlgItem $1 $0 1001
	EnableWindow $1 0
FunctionEnd

; What the Properties of the file show, the same as in the other files of Kex8.
VIProductVersion "${VERSION}.0"
VIFileVersion "${VERSION}.0"
VIAddVersionKey "CompanyName" "Kex8"
VIAddVersionKey "FileDescription" "Kex8 Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "InternalName" "Kex8-Setup-${VERSION}.exe"
VIAddVersionKey "OriginalFilename" "Kex8-Setup-${VERSION}.exe"
VIAddVersionKey "ProductName" "Kex8"
VIAddVersionKey "ProductVersion" "${VERSION}"

; ----------------------------------------------------------------------------
; Register the "Kex8 Configuration Elevation Task" scheduled task. It runs
; Kex8Cfg.exe as LOCAL SYSTEM so the shell extension can write IFEO without a
; UAC prompt. The $(Arg0) placeholder is substituted at run time through
; IRegisteredTask::Run.
; ----------------------------------------------------------------------------

Function RegisterElevationTask
	nsExec::ExecToLog '"$INSTDIR\Kex8Cfg.exe" /REGISTER'
FunctionEnd

; ----------------------------------------------------------------------------
; Write the IFEO key which child processes of Kex8 programs read (in the
; current registry view). See KxDll\propagte.c.
; ----------------------------------------------------------------------------

; The limited modes of programs of Windows (KEX8_LIMITED_* in Kex8.h). What these
; programs start does not get Kex8 because of this.
;
;   Explorer, cmd   can start a program marked for a newer Windows
;   PowerShell      also gets TLS 1.2 and 1.3 for its downloads
;   msiexec         installs a package for which Kex8 is enabled (KxDll\msi.c)
!macro LimitedModeKey KEY MODE
	WriteRegStr HKLM "${KEY}" "VerifierDlls" "kxdll.dll"
	WriteRegDWORD HKLM "${KEY}" "GlobalFlag" 0x100
	WriteRegDWORD HKLM "${KEY}" "VerifierFlags" 0x80000000
	WriteRegDWORD HKLM "${KEY}" "KEX_LimitedMode" ${MODE}
!macroend

!macro RemoveLimitedModeKey KEY
	DeleteRegValue HKLM "${KEY}" "VerifierDlls"
	DeleteRegValue HKLM "${KEY}" "GlobalFlag"
	DeleteRegValue HKLM "${KEY}" "VerifierFlags"
	DeleteRegValue HKLM "${KEY}" "KEX_LimitedMode"
	DeleteRegKey /ifempty HKLM "${KEY}"
!macroend

!define IFEO_POWERSHELL "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\powershell.exe"
!define IFEO_POWERSHELL_ISE "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\powershell_ise.exe"
!define IFEO_EXPLORER "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\explorer.exe"
!define IFEO_CMD "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\cmd.exe"
!define IFEO_MSIEXEC "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\msiexec.exe"

Function WriteLimitedModeKeys
	!insertmacro LimitedModeKey "${IFEO_POWERSHELL}" 2
	!insertmacro LimitedModeKey "${IFEO_POWERSHELL_ISE}" 2
	!insertmacro LimitedModeKey "${IFEO_EXPLORER}" 1
	!insertmacro LimitedModeKey "${IFEO_CMD}" 1
	!insertmacro LimitedModeKey "${IFEO_MSIEXEC}" 3
FunctionEnd

Function un.RemoveLimitedModeKeys
	!insertmacro RemoveLimitedModeKey "${IFEO_POWERSHELL}"
	!insertmacro RemoveLimitedModeKey "${IFEO_POWERSHELL_ISE}"
	!insertmacro RemoveLimitedModeKey "${IFEO_EXPLORER}"
	!insertmacro RemoveLimitedModeKey "${IFEO_CMD}"
	!insertmacro RemoveLimitedModeKey "${IFEO_MSIEXEC}"
FunctionEnd

Function WritePropagationKey
	WriteRegStr HKLM "${PROPAGATION_KEY}" "VerifierDlls" "kxdll.dll"
	WriteRegDWORD HKLM "${PROPAGATION_KEY}" "GlobalFlag" 0x100
	WriteRegDWORD HKLM "${PROPAGATION_KEY}" "VerifierFlags" 0x80000000
FunctionEnd

; ----------------------------------------------------------------------------
; Make way for the new version of the file $0. A DLL which a running program has
; loaded cannot be deleted or overwritten, but it can be renamed; what is left
; under the other name goes away at the next restart.
; ----------------------------------------------------------------------------

Var OldIndex

!macro MoveAsideFunctions UN
Function ${UN}MoveAsideFile
	IfFileExists "$0" 0 done
	ClearErrors
	Delete "$0"
	IfErrors 0 done

	next:
	IntOp $OldIndex $OldIndex + 1
	IfFileExists "$0.old$OldIndex" next

	Rename "$0" "$0.old$OldIndex"
	Delete /REBOOTOK "$0.old$OldIndex"

	done:
FunctionEnd

; Every DLL in the directory $1.
Function ${UN}MoveAsideDlls
	Delete "$1\*.old*"
	FindFirst $2 $3 "$1\*.dll"

	loop:
	StrCmp $3 "" end
	StrCpy $0 "$1\$3"
	Call ${UN}MoveAsideFile
	FindNext $2 $3
	Goto loop

	end:
	FindClose $2
FunctionEnd
!macroend

!insertmacro MoveAsideFunctions ""
!insertmacro MoveAsideFunctions "un."

Section "Install" SEC01
	w7tbp::Start /NOUNLOAD
	
	SetShellVarContext all
	SetRegView 64

	; ------------------------------------------------------------------
	; Programs may be running, and Explorer may hold the shell extension.
	; ------------------------------------------------------------------

	nsExec::Exec '"$SYSDIR\sc.exe" stop Kex8Svc'
	Sleep 1000

	${If} ${RunningX64}
		${DisableX64FSRedirection}
		Delete "$WINDIR\System32\KxDll.dll.old*"
		StrCpy $0 "$WINDIR\System32\KxDll.dll"
		Call MoveAsideFile
		${EnableX64FSRedirection}
	${EndIf}

	Delete "$SYSDIR\KxDll.dll.old*"
	StrCpy $0 "$SYSDIR\KxDll.dll"
	Call MoveAsideFile

	StrCpy $1 "$INSTDIR\Kex64"
	Call MoveAsideDlls
	StrCpy $0 "$INSTDIR\Kex64\KexPrep64.exe"
	Call MoveAsideFile
	StrCpy $0 "$INSTDIR\icudt72l.dat"
	Call MoveAsideFile
	StrCpy $1 "$INSTDIR\Kex32"
	Call MoveAsideDlls
!ifdef VULKAN_SYNC2
	StrCpy $1 "$INSTDIR\Kex64\Synchronization2"
	Call MoveAsideDlls
	StrCpy $1 "$INSTDIR\Kex32\Synchronization2"
	Call MoveAsideDlls
!endif
	StrCpy $1 "$INSTDIR"
	Call MoveAsideDlls
	Delete "$INSTDIR\Kex8Cfg.exe.old*"
	StrCpy $0 "$INSTDIR\Kex8Cfg.exe"
	Call MoveAsideFile
	Delete "$INSTDIR\Kex8Svc.exe.old*"
	StrCpy $0 "$INSTDIR\Kex8Svc.exe"
	Call MoveAsideFile

	; The name of the uninstaller until version 0.1.0.
	Delete "$INSTDIR\Uninstall.exe"

	; ------------------------------------------------------------------
	; Core DLL. The 64-bit copy goes into the real System32 (disable WOW64
	; file redirection); the 32-bit copy goes into $SYSDIR, which is SysWOW64
	; on 64-bit Windows and System32 on 32-bit Windows.
	; ------------------------------------------------------------------

	${If} ${RunningX64}
		${DisableX64FSRedirection}
		SetOutPath "$WINDIR\System32"
		File "${BUILD64}\KxDll.dll"
		${EnableX64FSRedirection}
	${EndIf}

	SetOutPath "$SYSDIR"
	File "${BUILD32}\KxDll.dll"

	; ------------------------------------------------------------------
	; Extended DLLs (kernel32/ntdll/user32 replacements).
	; ------------------------------------------------------------------

	CreateDirectory "$INSTDIR\Kex64"
	SetOutPath "$INSTDIR\Kex64"
	File "${BUILD64}\KxBase.dll"
	File "${BUILD64}\KxNt.dll"
	File "${BUILD64}\KxUser.dll"
	File "${BUILD64}\KxTheme.dll"
	File "${BUILD64}\KxCom.dll"
	File "${BUILD64}\KxAdvapi.dll"
	File "${BUILD64}\KxDx.dll"
	File "${BUILD64}\KxDw.dll"
	File "${BUILD64}\KxUia.dll"
	File "${BUILD64}\KxVer.dll"
	File "${BUILD64}\KxVulkan.dll"
	File "${BUILD64}\KxMi.dll"
	File "${BUILD64}\KxNet.dll"
	File "${BUILD64}\KxCryp.dll"
	File "${BUILD64}\KxSspi.dll"
	File "${PREBUILT}\x64\DWriteCore.dll"
	File "${PREBUILT}\x64\ic2.dll"
	File "${BUILD64}\schannex.dll"
	File "${BUILD64}\KexPrep64.exe"

	CreateDirectory "$INSTDIR\Kex32"
	SetOutPath "$INSTDIR\Kex32"
	File "${BUILD32}\KxBase.dll"
	File "${BUILD32}\KxNt.dll"
	File "${BUILD32}\KxUser.dll"
	File "${BUILD32}\KxTheme.dll"
	File "${BUILD32}\KxCom.dll"
	File "${BUILD32}\KxAdvapi.dll"
	File "${BUILD32}\KxDx.dll"
	File "${BUILD32}\KxDw.dll"
	File "${BUILD32}\KxUia.dll"
	File "${BUILD32}\KxVer.dll"
	File "${BUILD32}\KxVulkan.dll"
	File "${BUILD32}\KxMi.dll"
	File "${BUILD32}\KxNet.dll"
	File "${BUILD32}\KxCryp.dll"
	File "${PREBUILT}\x86\DWriteCore.dll"
	File "${PREBUILT}\x86\ic2.dll"
	File "${BUILD32}\KxSspi.dll"
	File "${BUILD32}\schannex.dll"

	; ------------------------------------------------------------------
	; Shell extension.
	; ------------------------------------------------------------------

	SetOutPath "$INSTDIR"
	File "${BUILD64}\KexShlEx.dll"
	File "${BUILD64}\Kex8Cfg.exe"
	File "${BUILD64}\Kex8Svc.exe"

	${If} ${RunningX64}
		File "${BUILD32}\KexShl32.dll"
	${EndIf}

	; ------------------------------------------------------------------
	; Core configuration.
	; ------------------------------------------------------------------

	WriteRegStr HKLM "SOFTWARE\Kex8" "KexDir" "$INSTDIR"

	; The user supplies the graphics DLLs. The private names keep the loader's
	; static import lookup separate from the system and application-local DXGI.
	!macro Vkd3dLink Architecture Alias Target
		System::Call 'kernel32::GetFileAttributesW(w "$INSTDIR\${Architecture}\${Alias}.dll") i.r0'
		${If} $0 == -1
			System::Call 'kernel32::CreateSymbolicLinkW(w "$INSTDIR\${Architecture}\${Alias}.dll", w "..\VKD3D\${Target}.dll", i 0) i.r0'
			${If} $0 == 0
				DetailPrint "Could not create ${Architecture}\${Alias}.dll for VKD3D + DXVK."
			${EndIf}
		${EndIf}
	!macroend
	!insertmacro Vkd3dLink "Kex64" "vkd3d" "d3d12"
	!insertmacro Vkd3dLink "Kex64" "vkgi" "dxgi"
	!insertmacro Vkd3dLink "Kex64" "vkd3dcore" "d3d12core"
	!insertmacro Vkd3dLink "Kex32" "vkd3d" "x86\d3d12"
	!insertmacro Vkd3dLink "Kex32" "vkgi" "x86\dxgi"
	!insertmacro Vkd3dLink "Kex32" "vkd3dcore" "x86\d3d12core"
	SetOutPath "$INSTDIR\VKD3D"
	File /oname=README.txt "VKD3D.txt"
	CreateDirectory "$INSTDIR\VKD3D\x86"

!ifdef VULKAN_SYNC2
	; The loader discovers these as explicit layers. Kex8 requests the layer
	; when Synchronization2 is enabled for the application.
	SetOutPath "$INSTDIR\Kex64\Synchronization2"
	File "${SYNC2_BUILD64}\${SYNC2_DLL}"
	File "${SYNC2_BUILD64}\${SYNC2_JSON}"
	WriteRegDWORD HKLM "${VULKAN_EXPLICIT_LAYERS}" "$INSTDIR\Kex64\Synchronization2\${SYNC2_JSON}" 0

	SetOutPath "$INSTDIR\Kex32\Synchronization2"
	File "${SYNC2_BUILD32}\${SYNC2_DLL}"
	File "${SYNC2_BUILD32}\${SYNC2_JSON}"
	SetRegView 32
	WriteRegDWORD HKLM "${VULKAN_EXPLICIT_LAYERS}" "$INSTDIR\Kex32\Synchronization2\${SYNC2_JSON}" 0
	SetRegView 64

	SetOutPath "$INSTDIR\Licenses\Synchronization2"
	File /r "${SYNC2_BUILD64}\licenses\*.*"
	WriteRegDWORD HKLM "SOFTWARE\Kex8" "VulkanSync2Installed" 1
!endif

	; The list of trusted roots for TLS 1.3, which schannex.dll finds by its own path.
	SetOutPath "$INSTDIR"
	File "${PREBUILT}\trusted-ca-list.pem"

	; The data of ic2.dll, which finds it by its own path.
	File "${PREBUILT}\icudt72l.dat"

	; The licenses of what Kex8 contains. Version 0.2.0 had one of them here.
	Delete "$INSTDIR\ICU-LICENSE.txt"
	SetOutPath "$INSTDIR\Licenses"
	File "Licenses\THIRD-PARTY.txt"
	File "Licenses\LGPL-2.1.txt"
	File "Licenses\MPL-2.0.txt"
	File "Licenses\DWriteCore.txt"
	File /oname=ICU.txt "${PREBUILT}\ICU-LICENSE.txt"
	File /oname=MbedTLS.txt "..\Import Libraries\LICENSE"

	; LGPL: whoever gets schannex.dll gets its source along with it.
	SetOutPath "$INSTDIR\Licenses\Schannex source"
	File /r "..\Extended DLLs\Schannex\*.*"

	; The user puts D3D12 On 7 here. The setup does not touch what is in this folder.
	SetOutPath "$INSTDIR\D3D12On7"
	File /oname=README.txt "D3D12On7.txt"
	SetOutPath "$INSTDIR"

	; The IFEO key which child processes of Kex8 programs read.
	Call WritePropagationKey
	Call WriteLimitedModeKeys

	${If} ${RunningX64}
		SetRegView 32
		Call WritePropagationKey
	Call WriteLimitedModeKeys
		SetRegView 64
	${EndIf}

	; ------------------------------------------------------------------
	; Register the property sheet extension (64-bit view).
	; ------------------------------------------------------------------

	WriteRegStr HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}\InProcServer32" "" "$INSTDIR\KexShlEx.dll"
	WriteRegStr HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}\InProcServer32" "ThreadingModel" "Apartment"

	!insertmacro RemoveOldShellKeys
	WriteRegStr HKLM "SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"
	WriteRegStr HKLM "SOFTWARE\Classes\lnkfile\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"
	WriteRegStr HKLM "SOFTWARE\Classes\Msi.Package\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"

	!insertmacro RemoveExecuteHook

	${If} ${RunningX64}
		; 32-bit view (Wow6432Node).
		SetRegView 32
		WriteRegStr HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}\InProcServer32" "" "$INSTDIR\KexShl32.dll"
		WriteRegStr HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}\InProcServer32" "ThreadingModel" "Apartment"

		!insertmacro RemoveOldShellKeys
		WriteRegStr HKLM "SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"
		WriteRegStr HKLM "SOFTWARE\Classes\lnkfile\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"
		WriteRegStr HKLM "SOFTWARE\Classes\Msi.Package\shellex\PropertySheetHandlers\Kex8 Property Page" "" "${CLSID_KEXSHLEX}"
		!insertmacro RemoveExecuteHook
		SetRegView 64
	${EndIf}

	; ------------------------------------------------------------------
	; Register the elevation scheduled task (UAC-free IFEO writes).
	; ------------------------------------------------------------------

	Call RegisterElevationTask

	; ------------------------------------------------------------------
	; The service. Windows Installer, if it is running, has to start again
	; to get the IFEO entry; it refuses while an installation is going on.
	; ------------------------------------------------------------------

	nsExec::Exec '"$SYSDIR\sc.exe" create Kex8Svc binPath= "\"$INSTDIR\Kex8Svc.exe\"" start= auto depend= Appinfo DisplayName= "Kex8 Support Service"'
	nsExec::Exec '"$SYSDIR\sc.exe" config Kex8Svc binPath= "\"$INSTDIR\Kex8Svc.exe\"" start= auto depend= Appinfo DisplayName= "Kex8 Support Service"'
	nsExec::Exec '"$SYSDIR\sc.exe" description Kex8Svc "Lets programs marked for a newer Windows start with Run as administrator."'
	nsExec::Exec '"$SYSDIR\sc.exe" start Kex8Svc'
	nsExec::Exec '"$SYSDIR\sc.exe" stop msiserver'

	; ------------------------------------------------------------------
	; Uninstall entry.
	; ------------------------------------------------------------------

	WriteRegStr HKLM "${UNINST_KEY}" "DisplayName" "${APPNAME}"
	WriteRegStr HKLM "${UNINST_KEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr HKLM "${UNINST_KEY}" "Publisher" "Kex8"
	WriteRegStr HKLM "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\Kex8Cfg.exe,0"
	WriteRegStr HKLM "${UNINST_KEY}" "UninstallString" '"$INSTDIR\unins00.exe"'
	WriteRegDWORD HKLM "${UNINST_KEY}" "NoModify" 1
	WriteRegDWORD HKLM "${UNINST_KEY}" "NoRepair" 1

	WriteUninstaller "$INSTDIR\unins00.exe"

	; The Start menu of all users. A shortcut starts in the output directory.
	SetOutPath "$INSTDIR"
	CreateDirectory "$SMPROGRAMS\Kex8"
	CreateShortcut "$SMPROGRAMS\Kex8\Kex8 Configuration.lnk" "$INSTDIR\Kex8Cfg.exe"
	CreateShortcut "$SMPROGRAMS\Kex8\Uninstall Kex8.lnk" "$INSTDIR\unins00.exe"
SectionEnd

; ----------------------------------------------------------------------------
; Remove Kex8's per-program IFEO values (in the current registry view).
; ----------------------------------------------------------------------------

Function un.RemoveKex8Ifeo
	StrCpy $0 0
	StrCpy $6 0

	${Do}
		EnumRegKey $1 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options" $0

		${If} $1 == ""
			${ExitDo}
		${EndIf}

		ReadRegStr $2 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "VerifierDlls"

		${If} $2 == "kxdll.dll"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "VerifierDlls"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "GlobalFlag"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "VerifierFlags"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_Verbose"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_DWriteMode"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_WinVerSpoof"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_DisableForChild"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_DisableTls13"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_EnableD3D12"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_EnableVulkanSync2"
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "KEX_EnableVkd3d"
			StrCpy $6 1
		${EndIf}

		; The entries of single files: subkeys named Kex8-<hash>.
		StrCpy $3 0

		${Do}
			EnumRegKey $4 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" $3

			${If} $4 == ""
				${ExitDo}
			${EndIf}

			StrCpy $5 $4 5

			${If} $5 == "Kex8-"
				DeleteRegKey HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1\$4"
				StrCpy $6 1
			${Else}
				IntOp $3 $3 + 1
			${EndIf}
		${Loop}

		${If} $3 == 0
		${AndIf} $6 == 1
			DeleteRegValue HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1" "UseFilter"
		${EndIf}

		; A key which held only our values goes too, and the next key then has this index.
		StrCpy $7 $1

		${If} $6 == 1
			DeleteRegKey /ifempty HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$1"
			EnumRegKey $7 HKLM "SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options" $0
		${EndIf}

		${If} $7 == $1
			IntOp $0 $0 + 1
		${EndIf}

		StrCpy $6 0
	${Loop}
FunctionEnd

Section "Uninstall"
	w7tbp::Start /NOUNLOAD
	
	SetShellVarContext all
	SetRegView 64

	nsExec::Exec '"$SYSDIR\sc.exe" stop Kex8Svc'
	Sleep 1000
	nsExec::Exec '"$SYSDIR\sc.exe" delete Kex8Svc'

	Delete "$SMPROGRAMS\Kex8\Kex8 Configuration.lnk"
	Delete "$SMPROGRAMS\Kex8\Uninstall Kex8.lnk"
	RMDir "$SMPROGRAMS\Kex8"

	; Remove the shell extension registration.
	!insertmacro RemoveExecuteHook
	DeleteRegKey HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}"
	!insertmacro RemoveOldShellKeys
	DeleteRegKey HKLM "SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\Kex8 Property Page"
	DeleteRegKey HKLM "SOFTWARE\Classes\lnkfile\shellex\PropertySheetHandlers\Kex8 Property Page"
	DeleteRegKey HKLM "SOFTWARE\Classes\Msi.Package\shellex\PropertySheetHandlers\Kex8 Property Page"

	${If} ${RunningX64}
		SetRegView 32
		!insertmacro RemoveExecuteHook
		DeleteRegKey HKLM "SOFTWARE\Classes\CLSID\${CLSID_KEXSHLEX}"
		!insertmacro RemoveOldShellKeys
		DeleteRegKey HKLM "SOFTWARE\Classes\exefile\shellex\PropertySheetHandlers\Kex8 Property Page"
		DeleteRegKey HKLM "SOFTWARE\Classes\lnkfile\shellex\PropertySheetHandlers\Kex8 Property Page"
		DeleteRegKey HKLM "SOFTWARE\Classes\Msi.Package\shellex\PropertySheetHandlers\Kex8 Property Page"
		SetRegView 64
	${EndIf}

	; Best-effort cleanup of per-program IFEO entries, so programs do not try
	; to load a verifier DLL that no longer exists.
	Call un.RemoveKex8Ifeo

	DeleteRegKey HKLM "${PROPAGATION_KEY}"
	Call un.RemoveLimitedModeKeys

	${If} ${RunningX64}
		SetRegView 32
		Call un.RemoveKex8Ifeo
		DeleteRegKey HKLM "${PROPAGATION_KEY}"
	Call un.RemoveLimitedModeKeys
		SetRegView 64
	${EndIf}

	; Core registry keys.
	DeleteRegValue HKLM "${VULKAN_EXPLICIT_LAYERS}" "$INSTDIR\Kex64\Synchronization2\${SYNC2_JSON}"
	SetRegView 32
	DeleteRegValue HKLM "${VULKAN_EXPLICIT_LAYERS}" "$INSTDIR\Kex32\Synchronization2\${SYNC2_JSON}"
	SetRegView 64
	DeleteRegKey HKLM "SOFTWARE\Kex8"
	DeleteRegKey HKLM "${UNINST_KEY}"

	; Remove the elevation scheduled task.
	nsExec::ExecToLog '"$INSTDIR\Kex8Cfg.exe" /UNREGISTER'

	; Files. What running programs still hold goes away at the next restart, but
	; under another name: a restart must not delete the files of a version which
	; was installed after this.
	${If} ${RunningX64}
		${DisableX64FSRedirection}
		StrCpy $0 "$WINDIR\System32\KxDll.dll"
		Call un.MoveAsideFile
		Delete /REBOOTOK "$WINDIR\System32\KxDll.dll.old*"
		${EnableX64FSRedirection}
	${EndIf}

	StrCpy $0 "$SYSDIR\KxDll.dll"
	Call un.MoveAsideFile
	Delete /REBOOTOK "$SYSDIR\KxDll.dll.old*"

	StrCpy $1 "$INSTDIR\Kex64"
	Call un.MoveAsideDlls
	StrCpy $0 "$INSTDIR\Kex64\KexPrep64.exe"
	Call un.MoveAsideFile
	StrCpy $0 "$INSTDIR\icudt72l.dat"
	Call un.MoveAsideFile
	StrCpy $1 "$INSTDIR\Kex32"
	Call un.MoveAsideDlls
	StrCpy $1 "$INSTDIR\Kex64\Synchronization2"
	Call un.MoveAsideDlls
	StrCpy $1 "$INSTDIR\Kex32\Synchronization2"
	Call un.MoveAsideDlls
	StrCpy $1 "$INSTDIR"
	Call un.MoveAsideDlls
	StrCpy $0 "$INSTDIR\Kex8Cfg.exe"
	Call un.MoveAsideFile
	StrCpy $0 "$INSTDIR\Kex8Svc.exe"
	Call un.MoveAsideFile

	RMDir /r /REBOOTOK "$INSTDIR\Kex64"
	RMDir /r /REBOOTOK "$INSTDIR\Kex32"
	Delete /REBOOTOK "$INSTDIR\*.old*"
	Delete "$INSTDIR\trusted-ca-list.pem"
	Delete /REBOOTOK "$INSTDIR\icudt72l.dat"
	Delete "$INSTDIR\ICU-LICENSE.txt"
	RMDir /r /REBOOTOK "$INSTDIR\D3D12On7"
	Delete "$INSTDIR\VKD3D\README.txt"
	RMDir "$INSTDIR\VKD3D\x86"
	RMDir "$INSTDIR\VKD3D"
	RMDir /r /REBOOTOK "$INSTDIR\Licenses"
	Delete "$INSTDIR\unins00.exe"
	RMDir /REBOOTOK "$INSTDIR"
SectionEnd
