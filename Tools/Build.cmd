@echo off
REM ==========================================================================
REM  Builds Kex8: the whole solution for x64 and x86, and with "installer" the
REM  setup as well (NSIS 3).
REM
REM  usage: Build.cmd [Release|Debug] [installer]       (default: Release)
REM
REM  MSBuild is found with vswhere (Visual Studio 2019 or later with the v142
REM  toolset). Build with the Windows 8.1 and Windows 10 10.0.19041.0 SDKs.
REM  makensis is found in the NSIS folder or on the PATH.
REM ==========================================================================

setlocal
set ROOT=%~dp0..
set CFG=Release
set INSTALLER=

:Arguments
if "%~1"=="" goto ArgumentsDone
if /i "%~1"=="Release" set CFG=Release
if /i "%~1"=="Debug" set CFG=Debug
if /i "%~1"=="installer" set INSTALLER=1
shift
goto Arguments
:ArgumentsDone

REM An empty value: msbuild must find its tools, not the files of the current folder.
set "NoDefaultCurrentDirectoryInExePath="

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "MSB="
if exist "%VSWHERE%" (
	for /f "usebackq delims=" %%M in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do if not defined MSB set "MSB=%%M"
)
if not defined MSB (
	echo MSBuild was not found. Install Visual Studio or Build Tools with MSVC v142.
	exit /b 1
)

for %%P in (x64 x86) do (
	echo Building %CFG% %%P
	rem Use the UCRT from the Windows 10 SDK required by the solution.
	"%MSB%" "%ROOT%\Kex8.sln" /t:Build /p:Configuration=%CFG% /p:Platform=%%P /p:TargetUniversalCRTVersion=10.0.19041.0 /m /p:PreferredToolArchitecture=x64 /v:m /nologo
	if errorlevel 1 (
		echo BUILD FAILED: %CFG% %%P
		exit /b 1
	)
)

if not defined INSTALLER goto Done

if /i not "%CFG%"=="Release" (
	echo The setup is made from the Release build only.
	exit /b 1
)

set "NSIS=%ProgramFiles%\NSIS\makensis.exe"
if defined ProgramW6432 set "NSIS=%ProgramW6432%\NSIS\makensis.exe"
if not exist "%NSIS%" set "NSIS=%ProgramFiles(x86)%\NSIS\makensis.exe"
if not exist "%NSIS%" set "NSIS=makensis.exe"

set "SYNC2_DEFINE="
set "SYNC2_64=%ROOT%\Build\VulkanSync2\x64\layer\Release"
set "SYNC2_32=%ROOT%\Build\VulkanSync2\x86\layer\Release"
if exist "%SYNC2_64%\VkLayer_khronos_synchronization2.dll" if exist "%SYNC2_64%\VkLayer_khronos_synchronization2.json" (
	if exist "%SYNC2_32%\VkLayer_khronos_synchronization2.dll" if exist "%SYNC2_32%\VkLayer_khronos_synchronization2.json" (
		if exist "%SYNC2_64%\licenses\Vulkan-ExtensionLayer\Apache-2.0.txt" set "SYNC2_DEFINE=-DVULKAN_SYNC2"
	)
)

echo Building the setup
if defined SYNC2_DEFINE echo Including Vulkan Synchronization2 for x64 and x86
"%NSIS%" -V2 %SYNC2_DEFINE% "%ROOT%\Installer\Kex8.nsi"
if errorlevel 1 (
	echo SETUP FAILED
	exit /b 1
)

:Done
echo BUILD OK
exit /b 0
