#requires -Version 5.1
<#
    Build and test Open-Strike on Windows with the MSYS2 UCRT64 GCC toolchain.

    Usage:
      powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1
      powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -Preset windows-gcc-release
      powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1 -Clean
#>
param(
    [ValidateSet("windows-gcc-debug", "windows-gcc-release")]
    [string]$Preset = "windows-gcc-debug",
    [switch]$Clean,
    [switch]$WarningsAsErrors
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

function Find-Tool([string]$name, [string]$fallbackGlob) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $found = Get-ChildItem $fallbackGlob -ErrorAction SilentlyContinue |
             Select-Object -First 1 -ExpandProperty FullName
    if ($found) { return $found }
    throw "Required tool '$name' not found. Run scripts/setup_windows.ps1 first."
}

$env:Path = [Environment]::GetEnvironmentVariable("Path", "Machine") + ";" +
            [Environment]::GetEnvironmentVariable("Path", "User")

$msysPrefix = Join-Path $env:USERPROFILE "msys64\ucrt64"
$msysBin = Join-Path $msysPrefix "bin"
if (-not (Test-Path (Join-Path $msysBin "g++.exe"))) {
    throw "MSYS2 UCRT64 GCC not found at $msysBin. Run scripts/setup_windows.ps1 first."
}
$env:Path = "$msysBin;$env:Path"
# Help find_package() locate MSYS2-provided Vulkan/SDL/etc. without hardcoding it
# into the CMake project.
$env:CMAKE_PREFIX_PATH = "$msysPrefix;$env:CMAKE_PREFIX_PATH"

$cmake = Find-Tool "cmake" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Kitware.CMake*\cmake-*\bin\cmake.exe"
$ninja = Find-Tool "ninja" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Ninja-build.Ninja*\ninja.exe"

if ($Clean) {
    $buildDir = Join-Path $root "build\$Preset"
    if (Test-Path $buildDir) {
        Write-Host "Removing $buildDir"
        Remove-Item -Recurse -Force $buildDir
    }
}

Push-Location $root
try {
    Write-Host "== Configure ($Preset) ==" -ForegroundColor Cyan
    $configureArgs = @("--preset", $Preset)
    if ($WarningsAsErrors) {
        $configureArgs += "-DOS_WARNINGS_AS_ERRORS=ON"
    }
    & $cmake @configureArgs
    if ($LASTEXITCODE -ne 0) { throw "Configure failed" }

    Write-Host "== Build ($Preset) ==" -ForegroundColor Cyan
    & $cmake --build --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "Build failed" }

    Write-Host "== Test ($Preset) ==" -ForegroundColor Cyan
    $ctest = Join-Path (Split-Path $cmake) "ctest.exe"
    if (-not (Test-Path $ctest)) { $ctest = Find-Tool "ctest" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Kitware.CMake*\cmake-*\bin\ctest.exe" }
    & $ctest --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "Tests failed" }

    Write-Host ""
    Write-Host "Build and tests OK." -ForegroundColor Green
    Write-Host "Movement lab: $(Join-Path $root "build\$Preset\tools\movement_lab\movement_lab.exe")"
}
finally {
    Pop-Location
}
