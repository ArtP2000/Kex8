# Update the version header, README and changelog for a release.
# Rebuilding the current version leaves those files untouched.

param([Parameter(Mandatory = $true)][string] $Version)

$ErrorActionPreference = 'Stop'

if ($Version -cnotmatch '^(0|[1-9][0-9]{0,4})(\.(0|[1-9][0-9]{0,4})){2}$') {
	throw 'Specify the release as three numeric components, for example 1.0.0.'
}
$Parts = $Version.Split('.')
foreach ($Part in $Parts) {
	if ([int] $Part -gt [UInt16]::MaxValue) {
		throw 'Each component must fit in a Windows file version field (0-65535).'
	}
}

$Root = Split-Path -Parent $PSScriptRoot
$Utf8 = New-Object System.Text.UTF8Encoding($false)
$HeaderPath = Join-Path $Root 'Common Headers\Kex8Version.h'
$ReadmePath = Join-Path $Root 'README.md'
$ChangelogPath = Join-Path $Root 'CHANGELOG.md'

function ReplaceLine([string] $Text, [string] $Pattern, [string] $Replacement, [string] $Path) {
	if ([regex]::Matches($Text, $Pattern).Count -ne 1) {
		throw "Expected exactly one matching line in $Path."
	}
	[regex]::Replace($Text, $Pattern, $Replacement)
}

$Header = [IO.File]::ReadAllText($HeaderPath, $Utf8)
$Readme = [IO.File]::ReadAllText($ReadmePath, $Utf8)
$Changelog = [IO.File]::ReadAllText($ChangelogPath, $Utf8)

$NewHeader = ReplaceLine $Header '(?m)^#define KEX8_VERSION_STR "[0-9.]+"(?=\r?$)' ('#define KEX8_VERSION_STR "{0}"' -f $Version) $HeaderPath
$NewHeader = ReplaceLine $NewHeader '(?m)^#define KEX8_VERSION_FV [0-9,]+(?=\r?$)' ('#define KEX8_VERSION_FV {0},0' -f ($Parts -join ',')) $HeaderPath
$NewReadme = ReplaceLine $Readme '(?m)^Version [0-9.]+(?= \(see \[CHANGELOG\.md\])' ('Version ' + $Version) $ReadmePath

$ReleasePattern = '(?m)^## ' + [regex]::Escape($Version) + '(?: \([0-9-]+\))?(?=\r?$)'
if ($Changelog -cmatch $ReleasePattern) {
	if ($Header -ceq $NewHeader -and $Readme -ceq $NewReadme) {
		Write-Output "Version $Version is already set."
		return
	}
	throw "CHANGELOG.md already has a section for $Version."
}

$ReleaseHeading = '## {0} ({1})' -f $Version, (Get-Date -Format 'yyyy-MM-dd')
$NewChangelog = ReplaceLine $Changelog '(?m)^## Unreleased(?=\r?$)' $ReleaseHeading $ChangelogPath

[IO.File]::WriteAllText($HeaderPath, $NewHeader, $Utf8)
[IO.File]::WriteAllText($ReadmePath, $NewReadme, $Utf8)
[IO.File]::WriteAllText($ChangelogPath, $NewChangelog, $Utf8)
Write-Output "Version $Version set in Kex8Version.h, README.md, and CHANGELOG.md."
