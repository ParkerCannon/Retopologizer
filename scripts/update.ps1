#requires -version 5
<#
  Applies a downloaded Retopologizer release archive to an install directory.

  The app launches this detached and then exits, so this script:
    1. waits for the app process to finish,
    2. backs up the current install,
    3. extracts the archive into a staging folder,
    4. copies the new files over the install directory,
    5. restarts the app.

  On failure the backup is restored and the previous app is restarted, so a
  broken download can never leave the user without a working application.

  Usage (normally invoked by the app):
    powershell -ExecutionPolicy Bypass -File update.ps1 `
      -Zip C:\...\Retopologizer-0.2.0.zip `
      -InstallDir C:\...\app -WaitPid 1234 -Restart
#>
param(
    [Parameter(Mandatory = $true)][string]$Zip,
    [Parameter(Mandatory = $true)][string]$InstallDir,
    [string]$AppExe = '',
    [string]$Sha256 = '',
    [int]$WaitPid = 0,
    [switch]$Restart,
    [switch]$NoBackup
)

$ErrorActionPreference = 'Stop'

$DataRoot = Join-Path $env:LOCALAPPDATA 'Retopologizer'
$LogPath = Join-Path $DataRoot 'update.log'
$Staging = $null
$Backup = $null

New-Item -ItemType Directory -Force -Path $DataRoot | Out-Null

function Write-Log([string]$Message) {
    $line = '[{0}] {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Message
    Add-Content -Encoding UTF8 -Path $LogPath -Value $line
    Write-Host $line
}

function Start-App {
    if (-not $Restart) { return }
    $exe = if ($AppExe) { $AppExe } else { Join-Path $InstallDir 'Retopologizer.exe' }
    if (Test-Path $exe) {
        Write-Log "Restarting $exe"
        Start-Process -FilePath $exe -WorkingDirectory (Split-Path -Parent $exe) | Out-Null
    }
}

function Copy-Tree([string]$Source, [string]$Destination) {
    New-Item -ItemType Directory -Force -Path $Destination | Out-Null
    Get-ChildItem -LiteralPath $Source -Force | ForEach-Object {
        $target = Join-Path $Destination $_.Name
        if ($_.PSIsContainer) {
            Copy-Tree -Source $_.FullName -Destination $target
        } else {
            Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        }
    }
}

# Make sure the old process has released its files before touching them.
if ($WaitPid -gt 0) {
    try {
        $proc = Get-Process -Id $WaitPid -ErrorAction SilentlyContinue
        if ($proc) {
            Write-Log "Waiting for process $WaitPid to exit"
            Wait-Process -Id $WaitPid -Timeout 120 -ErrorAction SilentlyContinue
        }
    } catch {
        Write-Log "Waiting for process $WaitPid failed (continuing): $_"
    }
}

try {
    if (-not (Test-Path -LiteralPath $Zip)) {
        throw "Update archive not found: $Zip"
    }
    if (-not (Test-Path -LiteralPath (Join-Path $InstallDir 'Retopologizer.exe'))) {
        throw "Install directory does not contain Retopologizer.exe: $InstallDir"
    }

    Write-Log "Applying update $Zip -> $InstallDir"

    if ($Sha256) {
        $actual = (Get-FileHash -LiteralPath $Zip -Algorithm SHA256).Hash.ToLower()
        if ($actual -ne $Sha256.ToLower()) {
            throw "Update archive checksum mismatch (expected $Sha256, got $actual)."
        }
        Write-Log 'Archive checksum verified'
    }

    $Staging = Join-Path $DataRoot ('staging-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Force -Path $Staging | Out-Null
    Expand-Archive -LiteralPath $Zip -DestinationPath $Staging -Force

    # Releases may be zipped with or without a single top-level folder.
    $sourceRoot = $Staging
    $entries = @(Get-ChildItem -LiteralPath $Staging -Force)
    if ($entries.Count -eq 1 -and $entries[0].PSIsContainer) {
        $sourceRoot = $entries[0].FullName
    }
    if (-not (Test-Path -LiteralPath (Join-Path $sourceRoot 'Retopologizer.exe'))) {
        throw 'The update archive does not contain Retopologizer.exe at its root.'
    }

    if (-not $NoBackup) {
        $Backup = Join-Path $DataRoot ('backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
        Write-Log "Backing up current install to $Backup"
        Copy-Tree -Source $InstallDir -Destination $Backup

        # Keep the three most recent backups; drop older ones.
        Get-ChildItem -LiteralPath $DataRoot -Directory -Filter 'backup-*' |
            Sort-Object Name -Descending |
            Select-Object -Skip 3 |
            ForEach-Object {
                Write-Log "Removing old backup $($_.FullName)"
                Remove-Item -LiteralPath $_.FullName -Recurse -Force -ErrorAction SilentlyContinue
            }
    }

    Write-Log 'Copying new files'
    Get-ChildItem -LiteralPath $sourceRoot -Force | ForEach-Object {
        $target = Join-Path $InstallDir $_.Name
        if ($_.PSIsContainer) {
            Copy-Tree -Source $_.FullName -Destination $target
        } else {
            Copy-Item -LiteralPath $_.FullName -Destination $target -Force
        }
    }

    # Remember what was installed so the launcher and future updates agree.
    $version = 'unknown'
    $versionFile = Join-Path $InstallDir 'version.txt'
    if (Test-Path $versionFile) {
        $version = (Get-Content $versionFile -Raw).Trim()
    }
    $resolvedInstall = (Resolve-Path $InstallDir).Path
    $marker = [ordered]@{
        version     = $version
        installDir  = $resolvedInstall
        appExe      = (Resolve-Path (Join-Path $InstallDir 'Retopologizer.exe')).Path
        installedAt = (Get-Date).ToString('o')
    } | ConvertTo-Json
    Set-Content -Encoding UTF8 (Join-Path $resolvedInstall 'install.json') -Value $marker

    # Mirror the marker only for the managed install; update.ps1 is also usable
    # against an arbitrary directory (tests, portable copies).
    $managed = [IO.Path]::GetFullPath((Join-Path $DataRoot 'app')).TrimEnd('\')
    if ($resolvedInstall.TrimEnd('\') -ieq $managed) {
        Set-Content -Encoding UTF8 (Join-Path $DataRoot 'install.json') -Value $marker
    }

    Write-Log "Update to $version applied successfully"
    Start-App
    exit 0
} catch {
    Write-Log "ERROR: $_"
    if ($Backup -and (Test-Path -LiteralPath $Backup)) {
        Write-Log "Restoring backup from $Backup"
        try {
            Copy-Tree -Source $Backup -Destination $InstallDir
        } catch {
            Write-Log "Backup restore failed: $_"
        }
    }
    Start-App
    exit 1
} finally {
    if ($Staging -and (Test-Path -LiteralPath $Staging)) {
        Remove-Item -LiteralPath $Staging -Recurse -Force -ErrorAction SilentlyContinue
    }
}
