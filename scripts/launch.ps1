#requires -version 5
<#
  Launches Retopologizer with no console window left behind.

  Prefers the installed copy (%LOCALAPPDATA%\Retopologizer\app), then the
  in-repo build (build\bin). If neither exists it offers to run setup first.

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/launch.ps1
    powershell -ExecutionPolicy Bypass -File scripts/launch.ps1 mesh.obj
    powershell -ExecutionPolicy Bypass -File scripts/launch.ps1 -Build
#>
param(
    [switch]$Build,
    [switch]$NoSetup,
    [Parameter(ValueFromRemainingArguments = $true)][string[]]$AppArgs
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$DataRoot = Join-Path $env:LOCALAPPDATA 'Retopologizer'
$InstalledExe = Join-Path $DataRoot 'app\Retopologizer.exe'
$BuiltExe = Join-Path $RepoRoot 'build\bin\Retopologizer.exe'

function Find-App {
    # When this script is copied into the install directory it sits next to the
    # exe, which is the most direct answer.
    $local = Join-Path $PSScriptRoot 'Retopologizer.exe'
    if (Test-Path $local) { return $local }
    if (Test-Path $InstalledExe) { return $InstalledExe }
    if (Test-Path $BuiltExe) { return $BuiltExe }
    return $null
}

if ($Build) {
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }
}

$exe = Find-App
if (-not $exe) {
    Write-Host 'Retopologizer is not built or installed yet.' -ForegroundColor Yellow
    if ($NoSetup) {
        throw 'Nothing to launch. Run install.cmd or scripts/setup.ps1 first.'
    }
    $answer = Read-Host 'Run setup now? This installs the build toolchain, Qt and engines [Y/n]'
    if ($answer -and $answer -notmatch '^(y|yes)$') {
        Write-Host 'Cancelled. Run install.cmd when you are ready.'
        exit 1
    }
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'setup.ps1')
    if ($LASTEXITCODE -ne 0) { throw "Setup failed ($LASTEXITCODE)." }
    $exe = Find-App
    if (-not $exe) { throw 'Setup finished but Retopologizer.exe was not found.' }
}

# A development build may not have the Qt runtime deployed yet. If the local
# toolchain knows where Qt lives, expose it for this process only.
$qtMarker = Join-Path $DataRoot 'toolchain\qt.json'
if ((Test-Path $qtMarker) -and ($exe -eq $BuiltExe)) {
    try {
        $qt = Get-Content $qtMarker -Raw | ConvertFrom-Json
        if ($qt.root -and (Test-Path (Join-Path $qt.root 'bin'))) {
            $env:PATH = "$($qt.root)\bin;$env:PATH"
            $env:QT_PLUGIN_PATH = Join-Path $qt.root 'plugins'
        }
    } catch {
        Write-Warning "Could not read ${qtMarker}: $_"
    }
}

$quoted = @()
foreach ($arg in $AppArgs) {
    # Resolve existing relative files (meshes, manifests) before we change the
    # working directory, so `launch.ps1 mesh.obj` behaves like the CLI.
    if (Test-Path -LiteralPath $arg) {
        $arg = (Resolve-Path -LiteralPath $arg).Path
    }
    if ($arg -match '\s') { $quoted += '"' + ($arg -replace '"', '\"') + '"' }
    else { $quoted += $arg }
}

$workDir = (Get-Location).Path
if (-not (Test-Path -LiteralPath $workDir)) { $workDir = Split-Path -Parent $exe }

Write-Host "Launching $exe"
if ($quoted.Count -gt 0) {
    Start-Process -FilePath $exe -WorkingDirectory $workDir `
        -ArgumentList ($quoted -join ' ') | Out-Null
} else {
    Start-Process -FilePath $exe -WorkingDirectory $workDir | Out-Null
}
exit 0
