#requires -version 5
<#
  Runs the M1 benchmark scorecard over the procedural corpus and writes
  results under benchmarks/out.

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1
    powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1 -TargetRatio 0.5
    powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1 -Build
    powershell -ExecutionPolicy Bypass -File scripts/run-bench.ps1 -Corpus path\to\obj\dir
#>
param(
    [double]$TargetRatio = 0.25,
    [string]$Corpus = '',
    [switch]$Build
)

$ErrorActionPreference = 'Stop'

$Repo = Split-Path -Parent $PSScriptRoot

if ($Build) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw "build failed ($LASTEXITCODE)" }
}

$exe = Join-Path $Repo 'build\bin\retopologizer-cli.exe'
if (-not (Test-Path $exe)) {
    throw "retopologizer-cli.exe not found at $exe. Build first (scripts/build.ps1)."
}

if ([string]::IsNullOrWhiteSpace($Corpus)) {
    $Corpus = Join-Path $Repo 'tests\assets\corpus'
}
if (-not (Test-Path $Corpus)) {
    Write-Host "Corpus missing; generating procedural assets."
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'gen-test-assets.ps1')
}

$outDir = Join-Path $Repo 'benchmarks\out'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$csv = Join-Path $outDir 'scorecard.csv'
$log = Join-Path $outDir 'scorecard.txt'

Write-Host "Corpus      : $Corpus"
Write-Host "Target ratio: $TargetRatio (target quads = input triangles * ratio)"
Write-Host "Results     : $outDir"

& $exe --input-dir $Corpus --out-dir (Join-Path $outDir 'meshes') --csv $csv --target-ratio $TargetRatio 2>&1 |
    Tee-Object -FilePath $log | Out-String

$code = $LASTEXITCODE
Write-Host "Scorecard: $csv"
exit $code
