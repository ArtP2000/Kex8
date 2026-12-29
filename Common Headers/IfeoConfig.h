///////////////////////////////////////////////////////////////////////////////
//
// Module Name:
//
//     IfeoConfig.h
//
// Abstract:
//
//     Shared declarations for reading/writing the Kex8 IFEO configuration.
//     Used by both the KexShlEx shell extension and the Kex8Cfg elevation
//     helper.
//
//     Kex8 is enabled for one file, by its full path (IFEO UseFilter /
//     FilterFullPath). Wherever a function takes a Program, that is this full
//     path, or the base name of an EXE for the entries of older versions, which
//     stand for every file of that name.
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <windows.h>

//
// Reads the current Kex8 enable state for a program.
// Always succeeds (returns TRUE); *Enabled/*Verbose default to FALSE.
//
BOOL IfeoReadEnabledState(
	IN	PCWSTR	Program,
	OUT	BOOL	*Enabled,
	OUT	BOOL	*Verbose);

//
// Reads the KEX_DWriteMode value ("auto", "native" or "core"). Always returns
// a valid mode; defaults to "auto".
//
void IfeoReadDWriteMode(
	IN	PCWSTR	Program,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch);

//
// Reads KEX_WinVerSpoof: one of the KEX8_WINVER_* values of Kex8.h, 0 if the
// program sees the real version.
//
ULONG IfeoReadWinVerSpoof(
	IN	PCWSTR	Program);

//
// Reads KEX_DisableForChild: child processes do not inherit Kex8.
//
BOOL IfeoReadDisableForChild(
	IN	PCWSTR	Program);

BOOL IfeoReadEnableD3D12(
	IN	PCWSTR	Program);

BOOL IfeoReadEnableVkd3d(
	IN	PCWSTR	Program);

BOOL IfeoReadEnableVulkanSync2(
	IN	PCWSTR	Program);

BOOL IfeoProgramCanUseVulkanSync2(
	IN	PCWSTR	Program);

//
// D3D12 On 7 is 64-bit only. A program given by name alone could be either.
//
BOOL IfeoProgramCanUseD3D12(
	IN	PCWSTR	Program);

//
// Enumerates the programs which have Kex8 enabled (their IFEO key has
// VerifierDlls = "kxdll.dll"). Returns TRUE and fills Buffer with the base name
// or full path of the Index-th such program, or FALSE if Index is out of range. Both the
// 64-bit and 32-bit IFEO views are searched, so a program enabled in both views
// may be returned twice.
//
BOOL IfeoEnumerateKex8App(
	IN	ULONG	Index,
	OUT	PWSTR	Buffer,
	IN	DWORD	BufferCch);

//
// Writes the Kex8 enable state. WinVerSpoof is a KEX8_WINVER_* value, 0 removes
// the setting and a negative value leaves it unchanged, and so does DisableForChild. DWriteMode ("auto"/"native"/"core") is written
// as KEX_DWriteMode; NULL leaves the value unchanged and an empty string removes
// it. Returns TRUE if all values were written.
//
BOOL IfeoWriteEnabledState(
	IN	PCWSTR	Program,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	LONG	DisableForChild,
	IN	LONG	EnableD3D12,
	IN	LONG	EnableVulkanSync2,
	IN	LONG	EnableVkd3d);

//
// Whether this one file has an entry of its own.
//
BOOL IfeoHasPathEntry(
	IN	PCWSTR	FullPath);

//
// Applies the settings to one file. An entry for its name goes away, so that
// other files with the name are no longer affected.
//
BOOL IfeoApplyToFile(
	IN	PCWSTR	FullPath,
	IN	BOOL	Enabled,
	IN	BOOL	Verbose,
	IN	PCWSTR	DWriteMode,
	IN	LONG	WinVerSpoof,
	IN	LONG	DisableForChild,
	IN	LONG	EnableD3D12,
	IN	LONG	EnableVulkanSync2,
	IN	LONG	EnableVkd3d);

//
// Returns TRUE if the current process cannot write to IFEO and therefore
// needs to delegate the write to an elevated helper (scheduled task).
//
BOOL IfeoElevationRequired(
	VOID);
