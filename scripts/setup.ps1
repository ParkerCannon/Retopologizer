#requires -version 5
<#
  One-click setup for Retopologizer on Windows.

  Installs the pieces needed to build and run from source without polluting the
  machine:
    - Git and Visual Studio 2022 Build Tools (C++ workload) via winget, if missing
    - CMake, Ninja and Python under %LOCALAPPDATA%\Retopologizer\toolchain
    - Qt 6.5.3 under the same toolchain folder
    - AutoRemesher sources under third_party\
    - a Release build, then a copy in %LOCALAPPDATA%\Retopologizer\app

  Finally it writes start-menu/desktop shortcuts and launches the app.
  Everything is idempotent; re-running upgrades an existing install in place.

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/setup.ps1
    powershell -ExecutionPolicy Bypass -File scripts/setup.ps1 -SkipPrerequisites
    powershell -ExecutionPolicy Bypass -File scripts/setup.ps1 -SkipBuild -NoLaunch
#>
param(
    [switch]$SkipPrerequisites,
    [switch]$SkipToolchain,
    [switch]$SkipBuild,
    [switch]$SkipShortcuts,
    [switch]$NoLaunch,
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA 'Retopologizer\app'),
    [string]$UpdateManifest = ''
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$DataRoot = Join-Path $env:LOCALAPPDATA 'Retopologizer'
$ToolchainRoot = Join-Path $DataRoot 'toolchain'

function Write-Step([string]$Message) {
    Write-Host ''
    Write-Host "==> $Message" -ForegroundColor Cyan
}

function Refresh-Path {
    $machine = [Environment]::GetEnvironmentVariable('Path', 'Machine')
    $user = [Environment]::GetEnvironmentVariable('Path', 'User')
    $env:Path = ($machine, $user -join ';')
}

function Get-Winget {
    return Get-Command winget.exe -ErrorAction SilentlyContinue
}

function Install-WingetPackage([string]$Id, [string]$Label, [string]$Override = '') {
    $winget = Get-Winget
    if (-not $winget) {
        throw "$Label is not installed and winget is unavailable. Install it manually, then re-run setup."
    }
    Write-Host "Installing $Label via winget ($Id)…"
    $wingetArgs = @(
        'install', '--id', $Id, '--exact', '--source', 'winget',
        '--accept-package-agreements', '--accept-source-agreements',
        '--disable-interactivity'
    )
    if ($Override) {
        $wingetArgs += @('--override', $Override)
    }
    & $winget.Source @wingetArgs
    if ($LASTEXITCODE -ne 0) {
        throw "winget could not install $Label (exit $LASTEXITCODE). Install it manually and re-run setup."
    }
    Refresh-Path
}

function Get-VsInstallPath {
    $candidates = @(
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'),
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio\Installer\vswhere.exe')
    )
    foreach ($vswhere in $candidates) {
        if (-not (Test-Path $vswhere)) { continue }
        $path = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath
        if ($path) { return $path }
    }
    return $null
}

function Invoke-Script([string]$Path) {
    if (-not (Test-Path $Path)) { throw "Missing script: $Path" }
    Write-Host "Running $(Split-Path -Leaf $Path)"
    & powershell -NoProfile -ExecutionPolicy Bypass -File $Path
    if ($LASTEXITCODE -ne 0) {
        throw "$(Split-Path -Leaf $Path) failed (exit $LASTEXITCODE)"
    }
}

function Get-ProjectVersion {
    $cmake = Join-Path $RepoRoot 'CMakeLists.txt'
    $match = Select-String -Path $cmake -Pattern 'project\s*\(\s*Retopologizer\s+VERSION\s+([0-9.]+)' |
        Select-Object -First 1
    if ($match) { return $match.Matches[0].Groups[1].Value }
    return '0.0.0'
}

function Install-App {
    $bin = Join-Path $RepoRoot 'build\bin'
    $sourceExe = Join-Path $bin 'Retopologizer.exe'
    if (-not (Test-Path $sourceExe)) {
        throw "Build output not found at $sourceExe. Run scripts/build.ps1 first."
    }

    Write-Step "Installing to $InstallDir"
    New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

    # Runtime files and plugin folders (platforms, imageformats, tls, …).
    Get-ChildItem -LiteralPath $bin -File |
        Where-Object { $_.Name -notmatch '_tests\.exe$' } |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $InstallDir -Force }
    Get-ChildItem -LiteralPath $bin -Directory |
        ForEach-Object {
            $target = Join-Path $InstallDir $_.Name
            if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
            Copy-Item -LiteralPath $_.FullName -Destination $InstallDir -Recurse -Force
        }

    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'update.ps1') -Destination $InstallDir -Force
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'launch.ps1') -Destination $InstallDir -Force
    foreach ($doc in 'LICENSE', 'NOTICE', 'README.md') {
        $source = Join-Path $RepoRoot $doc
        if (Test-Path $source) {
            Copy-Item -LiteralPath $source -Destination $InstallDir -Force
        }
    }

    $version = Get-ProjectVersion
    Set-Content -Encoding ASCII -Path (Join-Path $InstallDir 'version.txt') -Value $version

    [ordered]@{
        version     = $version
        installDir  = (Resolve-Path $InstallDir).Path
        appExe      = (Resolve-Path (Join-Path $InstallDir 'Retopologizer.exe')).Path
        installedAt = (Get-Date).ToString('o')
    } | ConvertTo-Json | Set-Content -Encoding UTF8 (Join-Path $DataRoot 'install.json')

    # Seed the update feed configuration on first install only, so re-running
    # setup never clobbers a feed the user configured.
    $configPath = Join-Path $DataRoot 'update-config.json'
    if ($UpdateManifest) {
        [ordered]@{ manifest = $UpdateManifest } |
            ConvertTo-Json | Set-Content -Encoding UTF8 $configPath
    } elseif (-not (Test-Path $configPath)) {
        [ordered]@{
            manifest = ''
            _comment = 'Leave empty to check ParkerCannon/Retopologizer on GitHub by default, or set a custom release update.json URL (or file path).'
        } | ConvertTo-Json | Set-Content -Encoding UTF8 $configPath
    }

    Write-Host "Installed Retopologizer $version"
}

function New-Shortcuts {
    $exe = Join-Path $InstallDir 'Retopologizer.exe'
    if (-not (Test-Path $exe)) { return }

    $shell = New-Object -ComObject WScript.Shell
    $targets = @(
        [Environment]::GetFolderPath('DesktopDirectory'),
        (Join-Path ([Environment]::GetFolderPath('StartMenu')) 'Programs')
    )
    foreach ($target in $targets) {
        if (-not $target -or -not (Test-Path $target)) { continue }
        try {
            $linkPath = Join-Path $target 'Retopologizer.lnk'
            $link = $shell.CreateShortcut($linkPath)
            $link.TargetPath = $exe
            $link.WorkingDirectory = $InstallDir
            $link.IconLocation = $exe
            $link.Description = 'Automatic quad retopology'
            $link.Save()
            Write-Host "Shortcut: $linkPath"
        } catch {
            Write-Warning "Could not create shortcut in ${target}: $_"
        }
    }
}

# ---------------------------------------------------------------------------
Write-Host 'Retopologizer setup' -ForegroundColor Green
Write-Host "  repo: $RepoRoot"

if (-not $IsWindows -and $PSVersionTable.PSEdition -eq 'Core') {
    throw 'This setup script targets Windows.'
}

# ---------------------------------------------------------------------------
if (-not $SkipPrerequisites) {
    Write-Step 'Checking build prerequisites'

    if (-not (Get-Command git.exe -ErrorAction SilentlyContinue)) {
        Install-WingetPackage -Id 'Git.Git' -Label 'Git'
    }
    if (-not (Get-Command git.exe -ErrorAction SilentlyContinue)) {
        throw 'Git is still not on PATH after installation. Open a new terminal and re-run setup.'
    }
    Write-Host "Git: $((Get-Command git.exe).Source)"

    $vsPath = Get-VsInstallPath
    if (-not $vsPath) {
        Write-Host 'Visual Studio C++ build tools were not found.'
        Install-WingetPackage -Id 'Microsoft.VisualStudio.2022.BuildTools' `
            -Label 'Visual Studio 2022 Build Tools' `
            -Override '--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended'
        $vsPath = Get-VsInstallPath
    }
    if (-not $vsPath) {
        throw @'
Visual Studio with the C++ workload was not found.
Install "Visual Studio 2022 Build Tools" and select "Desktop development with C++":
  https://visualstudio.microsoft.com/downloads/
Then re-run: powershell -ExecutionPolicy Bypass -File scripts/setup.ps1 -SkipPrerequisites
'@
    }
    Write-Host "Visual Studio: $vsPath"
} else {
    Write-Host 'Skipping prerequisite installation (-SkipPrerequisites).'
}

# ---------------------------------------------------------------------------
if (-not $SkipToolchain) {
    Write-Step 'Fetching the local build toolchain (CMake, Ninja, Python, Qt)'
    Invoke-Script (Join-Path $PSScriptRoot 'bootstrap-toolchain.ps1')
    Invoke-Script (Join-Path $PSScriptRoot 'bootstrap-qt.ps1')
} else {
    Write-Host 'Skipping toolchain download (-SkipToolchain).'
}

Write-Step 'Fetching pinned engine sources'
Invoke-Script (Join-Path $PSScriptRoot 'fetch-deps.ps1')

# ---------------------------------------------------------------------------
if (-not $SkipBuild) {
    Write-Step 'Building Retopologizer'
    Invoke-Script (Join-Path $PSScriptRoot 'build.ps1')
} else {
    Write-Host 'Skipping build (-SkipBuild).'
}

# ---------------------------------------------------------------------------
Install-App

if (-not $SkipShortcuts) {
    Write-Step 'Creating shortcuts'
    New-Shortcuts
}

# ---------------------------------------------------------------------------
Write-Host ''
Write-Host 'Setup complete.' -ForegroundColor Green
Write-Host "  app     : $(Join-Path $InstallDir 'Retopologizer.exe')"
Write-Host "  updates : $DataRoot\update-config.json"
Write-Host '  launch  : Retopologizer.cmd (repo root) or the desktop shortcut'

if (-not $NoLaunch) {
    $exe = Join-Path $InstallDir 'Retopologizer.exe'
    if (Test-Path $exe) {
        Write-Host ''
        Write-Host 'Launching Retopologizer…'
        Start-Process -FilePath $exe -WorkingDirectory $InstallDir | Out-Null
    }
}
