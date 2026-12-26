#requires -version 5
<#
  Launches the Retopologizer desktop app with the local Qt runtime on PATH.

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1
    powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 path\to\mesh.obj
    powershell -ExecutionPolicy Bypass -File scripts/run-app.ps1 -Screenshot out.png -Remesh mesh.obj
#>
param(
    [string]$Mesh = '',
    [string]$Screenshot = '',
    [string]$Report = '',
    [switch]$Remesh,
    [int]$TargetQuads = 10000,
    [switch]$Build
)

$ErrorActionPreference = 'Stop'

$Repo = Split-Path -Parent $PSScriptRoot
$ToolchainRoot = Join-Path $env:LOCALAPPDATA 'Retopologizer\toolchain'

if ($Build) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
}

$exe = Join-Path $Repo 'build\bin\Retopologizer.exe'
if (-not (Test-Path $exe)) {
    throw "Retopologizer.exe not found at $exe. Build first (scripts/build.ps1)."
}

$qtMarker = Join-Path $ToolchainRoot 'qt.json'
if (Test-Path $qtMarker) {
    $qt = Get-Content $qtMarker -Raw | ConvertFrom-Json
    if ($qt.root -and (Test-Path (Join-Path $qt.root 'bin'))) {
        $env:PATH = "$($qt.root)\bin;$env:PATH"
        $env:QT_PLUGIN_PATH = Join-Path $qt.root 'plugins'
    }
}

$appArgs = @()
if ($Screenshot) {
    $appArgs += @('--screenshot', $Screenshot)
    if ($Remesh) { $appArgs += '--remesh' }
    $appArgs += @('--target-quads', $TargetQuads)
    if ($Report) { $appArgs += @('--save-report', $Report) }
}
if ($Mesh) { $appArgs += $Mesh }

& $exe @appArgs
exit $LASTEXITCODE
