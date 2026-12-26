#requires -version 5
<#
  Fetches a Qt 6 SDK (default 6.5.3, win64_msvc2019_64) using aqtinstall, into
  %LOCALAPPDATA%\Retopologizer\toolchain\qt.

  Uses a dedicated Python venv so it never pollutes another project. If no
  Python is found locally it falls back to any usable interpreter on PATH.

  Idempotent: a Qt version that is already installed is skipped.
#>
param(
    [string]$QtVersion = '6.5.3',
    [string]$Arch = 'win64_msvc2019_64'
)

$ErrorActionPreference = 'Stop'

$Root	 = Join-Path $env:LOCALAPPDATA 'Retopologizer\toolchain'
$Venv	 = Join-Path $Root 'pyqt-venv'
$QtRoot = Join-Path $Root 'qt'
$Marker = Join-Path $Root 'qt.json'
New-Item -ItemType Directory -Force -Path $Root, $QtRoot | Out-Null

function Find-Python {
    $candidates = @(
        (Join-Path $Root 'python\python.exe'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python312\python.exe'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python313\python.exe'),
        'C:\Users\Parker Cannon\Desktop\Projects\AI\Opencode\LithoMaker\.venv\Scripts\python.exe'
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    # PATH fallbacks (skip the Windows Store shim, which prints a notice).
    foreach ($name in 'python', 'python3', 'py') {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd -and $cmd.Source -notmatch 'WindowsApps') { return $cmd.Source }
    }
    return $null
}

$systemPython = Find-Python
if (-not $systemPython) {
    throw 'No usable Python interpreter found. Run scripts/bootstrap-toolchain.ps1 (or install Python) first.'
}
Write-Host "Base Python: $systemPython"

$venvPython = Join-Path $Venv 'Scripts\python.exe'
if (-not (Test-Path $venvPython)) {
    Write-Host "Creating venv: $Venv"
    & $systemPython -m venv $Venv
    if ($LASTEXITCODE -ne 0) { throw "venv creation failed ($LASTEXITCODE)" }
}

Write-Host 'Installing aqtinstall (upgrade)'
& $venvPython -m pip install --disable-pip-version-check --quiet --upgrade pip aqtinstall
if ($LASTEXITCODE -ne 0) { throw "pip install aqtinstall failed ($LASTEXITCODE)" }

# aqt installs into <QtRoot>/<version>/<folder-arch> (it drops the "win64_"
# prefix, e.g. win64_msvc2019_64 -> msvc2019_64). Skip if that exists.
$FolderArch = $Arch -replace '^win64_', ''
$qtInstallDir = Join-Path (Join-Path $QtRoot $QtVersion) $FolderArch
$qtConfig = Join-Path $qtInstallDir 'bin\qtpaths.exe'
if (Test-Path $qtConfig) {
    Write-Host "Qt $QtVersion already installed at $qtInstallDir"
} else {
    Write-Host "Downloading Qt $QtVersion ($Arch) -> $QtRoot"
    & $venvPython -m aqt install-qt windows desktop $QtVersion $Arch --outputdir $QtRoot
    if ($LASTEXITCODE -ne 0) { throw "aqt install-qt failed ($LASTEXITCODE)" }
}

$cmakeDir = Join-Path $qtInstallDir 'lib\cmake'
if (-not (Test-Path $cmakeDir)) {
    throw "Qt CMake config directory not found at $cmakeDir"
}

[ordered]@{
    qtVersion = $QtVersion
    arch      = $Arch
    root      = $qtInstallDir
    cmakeDir  = $cmakeDir
} | ConvertTo-Json | Set-Content -Encoding UTF8 $Marker

Write-Host "Wrote $Marker"
Write-Host 'QT READY'
