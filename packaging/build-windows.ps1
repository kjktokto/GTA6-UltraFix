#requires -Version 5.1
<#
.SYNOPSIS
Builds, tests and packages FixedGPUDLSS on Windows with Visual Studio 2022.

.DESCRIPTION
Creates a Release build in ..\build-windows (or -BuildDir), runs CTest and then
invokes CPack to produce a portable ZIP under <BuildDir>\package. The ZIP
contains bin\fixedgpudlss.exe plus share\fixedgpudlss\{profiles,assets}.

.PARAMETER BuildDir
Build directory. Defaults to <repo>\build-windows.

.PARAMETER Config
CMake configuration, Release by default.

.PARAMETER SkipTests
Skip running ctest.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1

.EXAMPLE
powershell -ExecutionPolicy Bypass -File packaging\build-windows.ps1 -Config RelWithDebInfo -SkipTests
#>
param(
    [string]$BuildDir = "",
    [string]$Config = "Release",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"
$repo = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $repo "build-windows"
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory = $true)][string]$Label,
        [Parameter(Mandatory = $true)][scriptblock]$Command
    )
    Write-Host "==> $Label"
    & $Command
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) {
    throw "cmake was not found in PATH. Install CMake and Visual Studio 2022 (Desktop development with C++)."
}

Invoke-Checked "Configure" {
    cmake -S $repo -B $BuildDir -G "Visual Studio 17 2022" -A x64 `
        -DCMAKE_BUILD_TYPE=$Config `
        -DFGD_BUILD_TESTS=ON `
        -DFGD_ENABLE_WARNINGS=ON
}

Invoke-Checked "Build" {
    cmake --build $BuildDir --config $Config --parallel
}

if (-not $SkipTests) {
    Invoke-Checked "Test" {
        ctest --test-dir $BuildDir -C $Config --output-on-failure
    }
}

$exe = Join-Path $BuildDir "$Config\fixedgpudlss.exe"
if (-not (Test-Path $exe)) {
    throw "Expected binary not found: $exe"
}

Invoke-Checked "Package (CPack ZIP)" {
    cpack --config (Join-Path $BuildDir "CPackConfig.cmake") -C $Config -B (Join-Path $BuildDir "package")
}

Write-Host ""
Write-Host "Executable: $exe"
Write-Host "Packages:   $(Join-Path $BuildDir 'package')"
Write-Host ""
Write-Host "Quick start:"
Write-Host "  & '$exe' --help"
Write-Host "  & '$exe' gpu"
Write-Host "  & '$exe' recommend"

# Portable builds verified with cmake 3.28+ — see packaging\README.md.
