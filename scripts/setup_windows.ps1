#requires -Version 5.1
<#
    Open-Strike - Windows developer bootstrap.

    Installs, per-user where possible:
      * CMake (winget, user scope)
      * Ninja (winget, user scope)
      * MSYS2 + UCRT64 GCC (C++23)

    This script does not require administrator rights. It is idempotent.
#>
$ErrorActionPreference = "Stop"

function Refresh-Path {
    $env:Path = [Environment]::GetEnvironmentVariable("Path", "Machine") + ";" +
                [Environment]::GetEnvironmentVariable("Path", "User")
}

function Find-Tool([string]$name, [string]$fallbackGlob) {
    $cmd = Get-Command $name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $found = Get-ChildItem $fallbackGlob -ErrorAction SilentlyContinue |
             Select-Object -First 1 -ExpandProperty FullName
    if ($found) { return $found }
    return $null
}

Write-Host "== Open-Strike Windows setup ==" -ForegroundColor Cyan
Refresh-Path

if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    throw "winget is required but was not found. Install 'App Installer' from the Microsoft Store, then re-run."
}

$cmake = Find-Tool "cmake" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Kitware.CMake*\cmake-*\bin\cmake.exe"
if (-not $cmake) {
    Write-Host "Installing CMake (user scope)..."
    winget install --id Kitware.CMake --exact --scope user --silent `
        --accept-package-agreements --accept-source-agreements --disable-interactivity
    Refresh-Path
}

$ninja = Find-Tool "ninja" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Ninja-build.Ninja*\ninja.exe"
if (-not $ninja) {
    Write-Host "Installing Ninja (user scope)..."
    winget install --id Ninja-build.Ninja --exact --scope user --silent `
        --accept-package-agreements --accept-source-agreements --disable-interactivity
    Refresh-Path
}

$msysRoot = Join-Path $env:USERPROFILE "msys64"
if (-not (Test-Path (Join-Path $msysRoot "usr\bin\pacman.exe"))) {
    Write-Host "Installing MSYS2 (user scope)..."
    winget install --id MSYS2.MSYS2 --exact --scope user --location $msysRoot --silent `
        --accept-package-agreements --accept-source-agreements --disable-interactivity
}

$gxx = Join-Path $msysRoot "ucrt64\bin\g++.exe"
$vulkanHeader = Join-Path $msysRoot "ucrt64\include\vulkan\vulkan.h"
$validationLayer = Join-Path $msysRoot "ucrt64\bin\VkLayer_khronos_validation.json"
if (-not (Test-Path $gxx) -or -not (Test-Path $vulkanHeader) -or -not (Test-Path $validationLayer)) {
    Write-Host "Installing MSYS2 UCRT64 GCC and Vulkan development packages..."
    & (Join-Path $msysRoot "usr\bin\bash.exe") -lc "pacman -S --noconfirm --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-vulkan-headers mingw-w64-ucrt-x86_64-vulkan-loader mingw-w64-ucrt-x86_64-vulkan-validation-layers mingw-w64-ucrt-x86_64-glslang"
}

Refresh-Path
$cmake = Find-Tool "cmake" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Kitware.CMake*\cmake-*\bin\cmake.exe"
$ninja = Find-Tool "ninja" "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Ninja-build.Ninja*\ninja.exe"

Write-Host ""
Write-Host "Toolchain:" -ForegroundColor Green
if ($cmake) { & $cmake --version | Select-Object -First 1 } else { Write-Warning "CMake not found" }
if ($ninja) { & $ninja --version } else { Write-Warning "Ninja not found" }
if (Test-Path $gxx) { & $gxx --version | Select-Object -First 1 } else { Write-Warning "g++ not found" }
Write-Host ""
Write-Host "Now run: powershell -ExecutionPolicy Bypass -File scripts/build_windows.ps1"
