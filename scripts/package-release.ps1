#requires -version 5
<#
  Packages a built Retopologizer into a release zip plus an update manifest.

  The zip contains the app, Qt runtime, CLI and the updater. The manifest is
  what the in-app "Check for updates" button reads:

    { "version": "...", "url": "...", "sha256": "...", "size": ..., "notes": "..." }

  Usage:
    powershell -ExecutionPolicy Bypass -File scripts/package-release.ps1
    powershell -ExecutionPolicy Bypass -File scripts/package-release.ps1 -Version 0.2.0 -DownloadUrl https://example.com/Retopologizer-0.2.0-win64.zip

  Without -DownloadUrl the manifest points at the local zip via a file:// URL,
  which is handy for testing the full check → download → verify → restart loop.
#>
param(
    [string]$Version = '',
    [string]$OutDir = '',
    [string]$DownloadUrl = '',
    [string]$Notes = '',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
if (-not $OutDir) { $OutDir = Join-Path $RepoRoot 'dist' }
$BuildBin = Join-Path $RepoRoot 'build\bin'

function Get-ProjectVersion {
    if ($Version) { return $Version }
    $cmake = Join-Path $RepoRoot 'CMakeLists.txt'
    $match = Select-String -Path $cmake -Pattern 'project\s*\(\s*Retopologizer\s+VERSION\s+([0-9.]+)' |
        Select-Object -First 1
    if ($match) { return $match.Matches[0].Groups[1].Value }
    throw 'Could not read the project version from CMakeLists.txt.'
}

$Version = Get-ProjectVersion
$safeVersion = $Version -replace '[^A-Za-z0-9._-]', '_'

if (-not $SkipBuild) {
    Write-Host 'Building before packaging…'
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)." }
}

$appExe = Join-Path $BuildBin 'Retopologizer.exe'
if (-not (Test-Path $appExe)) {
    throw "Retopologizer.exe not found at $appExe. Build first or drop -SkipBuild."
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$staging = Join-Path $env:TEMP ('retopologizer-package-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $staging | Out-Null

try {
    Write-Host 'Staging release files…'
    # Everything windeployqt produced, except test binaries and build byproducts.
    Get-ChildItem -LiteralPath $BuildBin -File |
        Where-Object { $_.Name -notmatch '_tests\.exe$' } |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $staging -Force }
    Get-ChildItem -LiteralPath $BuildBin -Directory |
        ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $staging -Recurse -Force }

    foreach ($name in 'update.ps1', 'launch.ps1') {
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $staging -Force
    }
    foreach ($name in 'LICENSE', 'NOTICE', 'README.md') {
        $source = Join-Path $RepoRoot $name
        if (Test-Path $source) {
            Copy-Item -LiteralPath $source -Destination $staging -Force
        }
    }
    Set-Content -Encoding ASCII -Path (Join-Path $staging 'version.txt') -Value $Version

    $zipName = "Retopologizer-$safeVersion-win64.zip"
    $zipPath = Join-Path $OutDir $zipName
    if (Test-Path $zipPath) { Remove-Item -LiteralPath $zipPath -Force }

    Write-Host "Compressing $zipName…"
    Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $zipPath -CompressionLevel Optimal

    $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLower()
    $size = (Get-Item -LiteralPath $zipPath).Length

    if (-not $DownloadUrl) {
        $DownloadUrl = [System.Uri]::new((Get-Item -LiteralPath $zipPath).FullName).AbsoluteUri
    }
    if (-not $Notes) {
        $Notes = "Retopologizer $Version"
    }

    $manifest = [ordered]@{
        version = $Version
        url     = $DownloadUrl
        sha256  = $hash
        size    = $size
        notes   = $Notes
    }
    $manifestPath = Join-Path $OutDir 'update.json'
    [IO.File]::WriteAllText($manifestPath,
        ($manifest | ConvertTo-Json), [Text.UTF8Encoding]::new($false))

    [ordered]@{
        manifest = [System.Uri]::new((Get-Item -LiteralPath $manifestPath).FullName).AbsoluteUri
    } | ConvertTo-Json | Set-Content -Encoding UTF8 (Join-Path $OutDir 'update-config.example.json')

    Write-Host ''
    Write-Host 'Release ready.' -ForegroundColor Green
    Write-Host "  version : $Version"
    Write-Host "  archive : $zipPath"
    Write-Host "  manifest: $manifestPath"
    Write-Host "  sha256  : $hash"
    Write-Host "  size    : $size bytes"
    Write-Host ''
    Write-Host 'Test the in-app updater against the local manifest with:'
    Write-Host "  `$env:RETOPOLOGIZER_UPDATE_URL = '$manifestPath'"
    Write-Host '  build\bin\Retopologizer.exe'
    Write-Host 'or headless:'
    Write-Host "  build\bin\Retopologizer.exe --update-url '$manifestPath' --check-updates updates.json"
} finally {
    if (Test-Path -LiteralPath $staging) {
        Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
    }
}
