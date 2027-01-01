param(
	[Parameter(Mandatory = $true)][string] $GccX64,
	[Parameter(Mandatory = $true)][string] $GccX86,
	[Parameter(Mandatory = $true)][string] $WinFlexBison
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Project = Join-Path $PSScriptRoot 'WineVkd3d'
$BuildRoot = Join-Path $Root 'Build\WineVkd3d'
$Stage = Join-Path $BuildRoot 'prebuilt'
$Prebuilt = Join-Path $Root 'Prebuilt DLLs'
$Bison = (Resolve-Path -LiteralPath (Join-Path $WinFlexBison 'win_bison.exe')).Path
$Flex = (Resolve-Path -LiteralPath (Join-Path $WinFlexBison 'win_flex.exe')).Path
[void] (Get-Command ninja -CommandType Application)

function Invoke-CMake {
	& cmake @args
	if ($LASTEXITCODE -ne 0) {
		throw "CMake failed with exit code $LASTEXITCODE."
	}
}

$Targets = @(
	@{ Arch = 'x64'; Compiler = $GccX64; TargetPattern = '^x86_64-.*mingw32$' }
	@{ Arch = 'x86'; Compiler = $GccX86; TargetPattern = '^i[3-6]86-.*mingw32$' }
)
foreach ($Target in $Targets) {
	$Compiler = (Get-Command $Target.Compiler -CommandType Application).Source
	$Machine = & $Compiler -dumpmachine
	if ($LASTEXITCODE -ne 0 -or $Machine -notmatch $Target.TargetPattern) {
		throw "$Compiler must target MinGW-w64 $($Target.Arch)."
	}

	$Build = Join-Path $BuildRoot $Target.Arch
	$Configure = @(
		'-S', $Project, '-B', $Build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release'
		"-DCMAKE_C_COMPILER=$($Compiler.Replace('\', '/'))", "-DBISON_EXECUTABLE=$Bison", "-DFLEX_EXECUTABLE=$Flex"
	)
    $PreviousPath = $env:PATH
    try {
        $env:PATH = (Split-Path -Parent $Compiler) + [IO.Path]::PathSeparator + $PreviousPath
        Invoke-CMake @Configure
        Invoke-CMake --build $Build
    } finally {
        $env:PATH = $PreviousPath
    }
}

foreach ($Target in $Targets) {
	Invoke-CMake --install (Join-Path $BuildRoot $Target.Arch) --prefix $Stage
}
foreach ($Target in $Targets) {
	$RelativeDll = Join-Path $Target.Arch 'libvkd3d.dll'
	Invoke-CMake -E copy_if_different (Join-Path $Stage $RelativeDll) (Join-Path $Prebuilt $RelativeDll)
}
Invoke-CMake -E copy_directory_if_different (Join-Path $Stage 'VKD3D') (Join-Path $Prebuilt 'VKD3D')
Write-Output "Updated both VKD3D architectures in $Prebuilt."
