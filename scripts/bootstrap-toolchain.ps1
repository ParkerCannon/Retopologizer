#requires -version 5
<#
  Bootstraps a local, admin-free build toolchain for Retopologizer:
    - CMake (portable zip)
    - Ninja (portable zip)
    - Python 3.12 (per-user silent install; used only to fetch Qt via aqtinstall)

  Everything lands under %LOCALAPPDATA%\Retopologizer\toolchain.
  Idempotent: re-running skips work that is already done.
#>
$ErrorActionPreference = 'Stop'

$Root   = Join-Path $env:LOCALAPPDATA 'Retopologizer\toolchain'
$Dl     = Join-Path $Root 'downloads'
$Marker = Join-Path $Root 'toolchain.json'
New-Item -ItemType Directory -Force -Path $Root, $Dl | Out-Null

function Fetch([string]$Url, [string]$Out) {
    if (Test-Path $Out) { Write-Host "  cached: $Out"; return }
    Write-Host "  downloading: $Url"
    & curl.exe -L --fail --retry 3 --silent --show-error -o $Out $Url
    if ($LASTEXITCODE -ne 0) { throw "curl failed ($LASTEXITCODE) for $Url" }
}

function ExePath([string]$Dir, [string]$Name) {
    $hit = Get-ChildItem -Path $Dir -Recurse -Filter $Name -ErrorAction SilentlyContinue |
           Select-Object -First 1
    if ($hit) { return $hit.FullName }
    return $null
}

# ---------------------------------------------------------------- CMake
Write-Host '[1/3] CMake'
$cmakeZip = Join-Path $Dl 'cmake.zip'
Fetch 'https://github.com/Kitware/CMake/releases/download/v3.30.5/cmake-3.30.5-windows-x86_64.zip' $cmakeZip
$cmakeDir = Join-Path $Root 'cmake'
$cmake = ExePath $cmakeDir 'cmake.exe'
if (-not $cmake) {
    Write-Host '  extracting'
    New-Item -ItemType Directory -Force -Path $cmakeDir | Out-Null
    Expand-Archive -Force $cmakeZip $cmakeDir
    $cmake = ExePath $cmakeDir 'cmake.exe'
}
if (-not $cmake) { throw 'cmake.exe not found after extraction' }
Write-Host "  cmake: $cmake"

# ---------------------------------------------------------------- Ninja
Write-Host '[2/3] Ninja'
$ninjaZip = Join-Path $Dl 'ninja.zip'
Fetch 'https://github.com/ninja-build/ninja/releases/download/v1.12.1/ninja-win.zip' $ninjaZip
$ninjaDir = Join-Path $Root 'ninja'
$ninja = ExePath $ninjaDir 'ninja.exe'
if (-not $ninja) {
    Write-Host '  extracting'
    New-Item -ItemType Directory -Force -Path $ninjaDir | Out-Null
    Expand-Archive -Force $ninjaZip $ninjaDir
    $ninja = ExePath $ninjaDir 'ninja.exe'
}
if (-not $ninja) { throw 'ninja.exe not found after extraction' }
Write-Host "  ninja: $ninja"

# ---------------------------------------------------------------- Python
Write-Host '[3/3] Python'
$pyDir = Join-Path $Root 'python'
$python = ExePath $pyDir 'python.exe'
if (-not $python) {
    $pyInst = Join-Path $Dl 'python-installer.exe'
    Fetch 'https://www.python.org/ftp/python/3.12.7/python-3.12.7-amd64.exe' $pyInst
    Write-Host '  installing (per-user, silent)'
    $args = @(
        '/quiet',
        'InstallAllUsers=0',
        "TargetDir=$pyDir",
        'PrependPath=0',
        'Include_launcher=0',
        'Include_test=0',
        'Include_doc=0',
        'Shortcuts=0'
    )
    $p = Start-Process -FilePath $pyInst -ArgumentList $args -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "python installer exited $($p.ExitCode)" }
    $python = ExePath $pyDir 'python.exe'
}
if (-not $python) { throw 'python.exe not found after install' }
Write-Host "  python: $python"

# ---------------------------------------------------------------- record
$json = [ordered]@{
    root   = $Root
    cmake  = $cmake
    ninja  = $ninja
    python = $python
} | ConvertTo-Json
$json | Set-Content -Encoding UTF8 $Marker
Write-Host "Wrote $Marker"
Write-Host 'TOOLCHAIN READY'
