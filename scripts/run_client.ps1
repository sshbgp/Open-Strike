#requires -Version 5.1
<#
    Run the Open-Strike client with the MSYS2 runtime on PATH.

    Usage:
      powershell -ExecutionPolicy Bypass -File scripts/run_client.ps1
      powershell -ExecutionPolicy Bypass -File scripts/run_client.ps1 -Frames 120
      powershell -ExecutionPolicy Bypass -File scripts/run_client.ps1 -Preset windows-gcc-release
      powershell -ExecutionPolicy Bypass -File scripts/run_client.ps1 -Map assets/maps/default.wmap
      powershell -ExecutionPolicy Bypass -File scripts/run_client.ps1 -Benchmark -BenchmarkOut reports/bench.json

    -Benchmark runs assets/maps/render_bench.wmap with frozen input and writes a JSON report
    (render_bench.json in the repository root unless -BenchmarkOut is given).
#>
param(
    [ValidateSet("windows-gcc-debug", "windows-gcc-release")]
    [string]$Preset = "windows-gcc-debug",
    [int]$Frames = 0,
    [string]$Map = "",
    [switch]$Benchmark,
    [int]$BenchmarkWarmup = 120,
    [string]$BenchmarkOut = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$msys = Join-Path $env:USERPROFILE "msys64\ucrt64"
$env:Path = "$msys\bin;$env:Path"

$exe = Join-Path $root "build\$Preset\game\client\openstrike.exe"
if (-not (Test-Path $exe)) {
    throw "Client not found at $exe. Run scripts/build_windows.ps1 first."
}

$arguments = @()
if ($Frames -gt 0) {
    $arguments += "--frames"
    $arguments += "$Frames"
}
if ($Map -ne "") {
    $arguments += "--map"
    $arguments += $Map
}
if ($Benchmark) {
    $arguments += "--benchmark"
    $arguments += "--benchmark-warmup"
    $arguments += "$BenchmarkWarmup"
    if ($BenchmarkOut -ne "") {
        $arguments += "--benchmark-out"
        $arguments += $BenchmarkOut
    }
}

& $exe @arguments
exit $LASTEXITCODE
