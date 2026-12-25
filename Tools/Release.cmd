@echo off
REM Build the release installer for the requested version.
REM Add a "## Unreleased" section to CHANGELOG.md before bumping the version.
REM usage: Release.cmd <x.y.z>

setlocal
set "VERSION=%~1"
if "%VERSION%"=="" (
	echo usage: %~nx0 ^<x.y.z^>
	exit /b 1
)

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0SetVersion.ps1" "%VERSION%"
if errorlevel 1 exit /b 1

call "%~dp0Build.cmd" Release installer
if errorlevel 1 exit /b 1

set "SETUP=%~dp0..\Installer\Kex8-Setup-%VERSION%.exe"
if not exist "%SETUP%" (
	echo Setup was not created: "%SETUP%"
	exit /b 1
)

echo Release %VERSION% built: "%SETUP%"
exit /b 0
