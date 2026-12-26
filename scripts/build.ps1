#requires -version 5
<#
  Configures and builds Retopologizer using the local toolchain
  (scripts/bootstrap-toolchain.ps1) and the VS 2022 x64 toolchain.

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/build.ps1
    powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Clean
#>
param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ToolchainRoot = Join-Path $env:LOCALAPPDATA 'Retopologizer\toolchain'

function Find-Exe([string]$Dir, [string]$Name) {
    if (-not (Test-Path $Dir)) { return $null }
    $hit = Get-ChildItem $Dir -Recurse -Filter $Name -ErrorAction SilentlyContinue |
           Select-Object -First 1
    if ($hit) { return $hit.FullName }
    return $null
}

$cmake = $null
$ninja = $null
$marker = Join-Path $ToolchainRoot 'toolchain.json'
if (Test-Path $marker) {
    $tc = Get-Content $marker -Raw | ConvertFrom-Json
    $cmake = $tc.cmake
    $ninja = $tc.ninja
}
if (-not $cmake) { $cmake = Find-Exe (Join-Path $ToolchainRoot 'cmake') 'cmake.exe' }
if (-not $ninja) { $ninja = Find-Exe (Join-Path $ToolchainRoot 'ninja') 'ninja.exe' }

if (-not $cmake) { throw 'CMake not found. Run scripts/bootstrap-toolchain.ps1 first.' }
if (-not $ninja) { throw 'Ninja not found. Run scripts/bootstrap-toolchain.ps1 first.' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found; is Visual Studio installed?' }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { throw 'Visual Studio with the C++ workload was not found.' }
$vcvars = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found at $vcvars" }

$buildDir = Join-Path $RepoRoot 'build'
if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "Removing $buildDir"
    Remove-Item -Recurse -Force $buildDir
}

# ---------------------------------------------------------------------------
# Qt (optional; only needed for the desktop app). Detected via qt.json written
# by scripts/bootstrap-qt.ps1. When present we enable the app target and add
# Qt's bin directory to PATH so the app can find its DLLs at runtime.
# ---------------------------------------------------------------------------
$qtConfigureArgs = @()
$qtMarker = Join-Path $ToolchainRoot 'qt.json'
$qtRoot = $null
if (Test-Path $qtMarker) {
    $qt = Get-Content $qtMarker -Raw | ConvertFrom-Json
    if ($qt.root -and (Test-Path (Join-Path $qt.root 'lib\cmake\Qt6\Qt6Config.cmake'))) {
        $qtRoot = $qt.root
        $qtConfigureArgs += "-DCMAKE_PREFIX_PATH=`"$qtRoot`""
        $qtConfigureArgs += "-DRETOPOLOGIZER_BUILD_APP=ON"
        $qtBin = Join-Path $qtRoot 'bin'
        if (Test-Path $qtBin) { $env:PATH = "$qtBin;$env:PATH" }
    }
}

Write-Host "CMake : $cmake"
Write-Host "Ninja : $ninja"
Write-Host "VS    : $vsPath"
Write-Host "Build : $buildDir"
if ($qtRoot) {
    Write-Host "Qt    : $qtRoot (app enabled)"
} else {
    Write-Host "Qt    : not found (app disabled; run scripts/bootstrap-qt.ps1)"
}

$configureExtra = ($qtConfigureArgs -join ' ')
$steps = @(
    "call `"$vcvars`"",
    "`"$cmake`" -S `"$RepoRoot`" -B `"$buildDir`" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=`"$ninja`" $configureExtra",
    "`"$cmake`" --build `"$buildDir`" --config Release"
)
$commandLine = $steps -join ' && '

& cmd.exe /c $commandLine
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

Write-Host ''
Write-Host "Built: $(Join-Path $buildDir 'bin\retopologizer-cli.exe')"
if ($qtRoot) {
    $appExe = Join-Path $buildDir 'bin\Retopologizer.exe'
    Write-Host "App  : $appExe"

    # Keep the updater next to the app so the in-app "Check for updates"
    # button can hand off to it in a development build too.
    $updaterSource = Join-Path $RepoRoot 'scripts\update.ps1'
    if (Test-Path $updaterSource) {
        Copy-Item -Force $updaterSource (Join-Path $buildDir 'bin\update.ps1')
    }

    # Deploy the Qt runtime next to the app so it runs standalone (double-click
    # or a clean shell) without needing Qt's bin on PATH.
    $windeployqt = Join-Path $qtRoot 'bin\windeployqt.exe'
    if ((Test-Path $windeployqt) -and (Test-Path $appExe)) {
        Write-Host 'Deploying Qt runtime (windeployqt)…'
        # Let windeployqt find and copy the MSVC runtime (VCRUNTIME140*.dll)
        # app-local so the app runs without the VC++ redistributable installed.
        $env:VCINSTALLDIR = Join-Path $vsPath 'VC'
        & $windeployqt --no-translations --no-compiler-runtime --no-system-d3d-compiler --no-opengl-sw $appExe | Out-Null
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "windeployqt exited with code $LASTEXITCODE; the app may still need Qt's bin on PATH."
        } else {
            # windeployqt only ships the 'windows' platform plugin. The app's
            # headless screenshot mode needs the 'offscreen' plugin too.
            $offscreen = Join-Path $qtRoot 'plugins\platforms\qoffscreen.dll'
            $platformDir = Join-Path $buildDir 'bin\platforms'
            if ((Test-Path $offscreen) -and (Test-Path $platformDir)) {
                Copy-Item -Force $offscreen (Join-Path $platformDir 'qoffscreen.dll')
            }

            # Deploy the MSVC runtime app-local so the app runs without the
            # VC++ redistributable being installed system-wide. windeployqt's
            # CRT step is unreliable when VCINSTALLDIR changes between builds,
            # so copy it from the VS redist folder directly.
            $crtDirs = Get-ChildItem (Join-Path $vsPath 'VC\Redist\MSVC') -Directory -ErrorAction SilentlyContinue |
                Sort-Object Name -Descending
            foreach ($crtDir in $crtDirs) {
                $crtX64 = Join-Path $crtDir.FullName 'x64'
                if (-not (Test-Path $crtX64)) { continue }
                $crt = Get-ChildItem $crtX64 -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue |
                    Select-Object -First 1
                if ($crt) {
                    $binDir = Join-Path $buildDir 'bin'
                    Get-ChildItem $crt.FullName -Filter '*.dll' -ErrorAction SilentlyContinue |
                        ForEach-Object { Copy-Item -Force $_.FullName (Join-Path $binDir $_.Name) }
                    break
                }
            }

            Write-Host 'Qt runtime deployed.'
        }
    }
}
