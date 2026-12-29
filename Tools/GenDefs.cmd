@echo off
REM Regenerates forwards.c of the extended DLLs from the Windows 8.1 system DLLs.
REM Must be run on Windows 8.1 x64 (it reads both System32 and SysWOW64).
REM Run it after changing an implemented.txt file.

setlocal
set ROOT=%~dp0..
set SYS64=%SystemRoot%\System32
if defined PROCESSOR_ARCHITEW6432 set SYS64=%SystemRoot%\Sysnative
if /i "%~1"=="Vulkan" goto GenerateVulkan

python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\kernel32.dll" "%SystemRoot%\SysWOW64\kernel32.dll" kernel32 "%ROOT%\Extended DLLs\KxBase\implemented.txt" "%ROOT%\Extended DLLs\KxBase\forwards.c" "%SYS64%\kernelbase.dll" "%SystemRoot%\SysWOW64\kernelbase.dll" kernelbase || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\ntdll.dll" "%SystemRoot%\SysWOW64\ntdll.dll" ntdll "%ROOT%\Extended DLLs\KxNt\implemented.txt" "%ROOT%\Extended DLLs\KxNt\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\user32.dll" "%SystemRoot%\SysWOW64\user32.dll" user32 "%ROOT%\Extended DLLs\KxUser\implemented.txt" "%ROOT%\Extended DLLs\KxUser\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\uxtheme.dll" "%SystemRoot%\SysWOW64\uxtheme.dll" uxtheme "%ROOT%\Extended DLLs\KxTheme\implemented.txt" "%ROOT%\Extended DLLs\KxTheme\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\advapi32.dll" "%SystemRoot%\SysWOW64\advapi32.dll" advapi32 "%ROOT%\Extended DLLs\KxAdvapi\implemented.txt" "%ROOT%\Extended DLLs\KxAdvapi\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\d3d11.dll" "%SystemRoot%\SysWOW64\d3d11.dll" d3d11 "%ROOT%\Extended DLLs\KxDx\implemented.txt" "%ROOT%\Extended DLLs\KxDx\forwards.c" "%SYS64%\dxgi.dll" "%SystemRoot%\SysWOW64\dxgi.dll" dxgi noordinals || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\uiautomationcore.dll" "%SystemRoot%\SysWOW64\uiautomationcore.dll" uiautomationcore "%ROOT%\Extended DLLs\KxUia\implemented.txt" "%ROOT%\Extended DLLs\KxUia\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\version.dll" "%SystemRoot%\SysWOW64\version.dll" version "%ROOT%\Extended DLLs\KxVer\implemented.txt" "%ROOT%\Extended DLLs\KxVer\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\dnsapi.dll" "%SystemRoot%\SysWOW64\dnsapi.dll" dnsapi "%ROOT%\Extended DLLs\KxNet\implemented.txt" "%ROOT%\Extended DLLs\KxNet\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\secur32.dll" "%SystemRoot%\SysWOW64\secur32.dll" secur32 "%ROOT%\Extended DLLs\KxSspi\implemented.txt" "%ROOT%\Extended DLLs\KxSspi\forwards.c" || exit /b 1
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\bcrypt.dll" "%SystemRoot%\SysWOW64\bcrypt.dll" bcrypt "%ROOT%\Extended DLLs\KxCryp\implemented.txt" "%ROOT%\Extended DLLs\KxCryp\forwards.c" || exit /b 1
REM KxCom's forwards.c is maintained by hand (it forwards only the
REM api-ms-win-core-winrt-l1-1-0 contract to combase.dll).
REM KxDx's d2d1 and d3d12 exports are in kxdx.def (not forwarded): d2d1 is the
REM Direct2D 1.3 layer and d3d12 does not exist on Windows 8.1.
REM KxMi's forwards.c is maintained by hand: wldp.dll is 64-bit only on
REM Windows 8.1 (no SysWOW64 copy), so GenForwarders.py cannot read an x86 copy.

REM Vulkan is supplied by the driver or runtime and may be absent.
:GenerateVulkan
if not exist "%SYS64%\vulkan-1.dll" goto SkipVulkan
if not exist "%SystemRoot%\SysWOW64\vulkan-1.dll" goto SkipVulkan
set "VULKAN=%ROOT%\Extended DLLs\KxVulkan"
python "%ROOT%\Tools\GenForwarders.py" "%SYS64%\vulkan-1.dll" "%SystemRoot%\SysWOW64\vulkan-1.dll" vulkan-1 "%VULKAN%\implemented.txt" "%VULKAN%\forwards.c"
exit /b %errorlevel%

:SkipVulkan
echo KxVulkan: regeneration requires both System32 and SysWOW64 vulkan-1.dll.
if /i "%~1"=="Vulkan" exit /b 1
exit /b 0
