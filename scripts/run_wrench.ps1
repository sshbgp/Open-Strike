#requires -Version 5.1
<#
    Run Open-Strike Wrench from the repository root so relative asset paths resolve.

    Usage:
      powershell -ExecutionPolicy Bypass -File scripts/run_wrench.ps1
      powershell -ExecutionPolicy Bypass -File scripts/run_wrench.ps1 -Template
      powershell -ExecutionPolicy Bypass -File scripts/run_wrench.ps1 -Preset windows-gcc-release
#>
param(
    [ValidateSet("windows-gcc-debug", "windows-gcc-release")]
    [string]$Preset = "windows-gcc-debug",
    [switch]$Template,
    [switch]$ThreeD
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "build\$Preset\editor\wrench\wrench.exe"
if (-not (Test-Path $exe)) {
    throw "Wrench not found at $exe. Run scripts/build_windows.ps1 first."
}

$arguments = @()
if ($Template) {
    $arguments += "--template"
}
if ($ThreeD) {
    $arguments += "--3d"
}

Push-Location $root
try {
    & $exe @arguments
    exit $LASTEXITCODE
} finally {
    Pop-Location
}
