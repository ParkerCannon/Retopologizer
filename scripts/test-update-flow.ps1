#requires -version 5
<#
  End-to-end check of the update pipeline, using only local files:
    package a release → app --check-updates sees it → update.ps1 applies it
    → a bad checksum is rejected without damaging the install.

  Run directly:
    powershell -ExecutionPolicy Bypass -File scripts/test-update-flow.ps1
  Also registered with CTest as `update_flow`.
#>
param(
    [string]$TestVersion = '9.9.9'
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$App = Join-Path $RepoRoot 'build\bin\Retopologizer.exe'
if (-not (Test-Path $App)) {
    throw "Build the app first: $App not found."
}

$Work = Join-Path $RepoRoot 'tests\out\update-flow'
$Dist = Join-Path $Work 'dist'
$Install = Join-Path $Work 'install'
Remove-Item -LiteralPath $Work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $Dist, $Install | Out-Null

Write-Host 'Packaging test release…'
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'package-release.ps1') `
    -Version $TestVersion -OutDir $Dist -SkipBuild -Notes 'Automated update-flow test'
if ($LASTEXITCODE -ne 0) { throw "package-release.ps1 failed ($LASTEXITCODE)." }

$manifestPath = Join-Path $Dist 'update.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
$zipPath = Join-Path $Dist "Retopologizer-$TestVersion-win64.zip"
if (-not (Test-Path $zipPath)) { throw "Expected release archive missing: $zipPath" }

Write-Host 'Checking for updates headlessly…'
$statusPath = Join-Path $Work 'status.json'
$proc = Start-Process -FilePath $App -Wait -PassThru -ArgumentList @(
    '--update-url', "`"$manifestPath`"",
    '--check-updates', "`"$statusPath`""
)
if ($proc.ExitCode -ne 0) { throw "Update check failed ($($proc.ExitCode))." }
$status = Get-Content -LiteralPath $statusPath -Raw | ConvertFrom-Json
if ($status.status -ne 'update_available') {
    throw "Expected update_available, got '$($status.status)': $($status.error)"
}
if ($status.version -ne $TestVersion) {
    throw "Expected version $TestVersion, got '$($status.version)'."
}
Write-Host "  update_available: $($status.version)"

Write-Host 'Applying the update to a simulated install…'
Copy-Item -LiteralPath $App -Destination $Install
Set-Content -Encoding ASCII -Path (Join-Path $Install 'version.txt') -Value '0.0.0'

& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'update.ps1') `
    -Zip $zipPath -InstallDir $Install -Sha256 $manifest.sha256 -NoBackup
if ($LASTEXITCODE -ne 0) { throw "update.ps1 failed ($LASTEXITCODE)." }

$installedVersion = (Get-Content -LiteralPath (Join-Path $Install 'version.txt') -Raw).Trim()
if ($installedVersion -ne $TestVersion) {
    throw "Update did not apply: version.txt is '$installedVersion'."
}
if (-not (Test-Path (Join-Path $Install 'platforms\qwindows.dll'))) {
    throw 'Update did not deploy the Qt platform plugin.'
}
Write-Host "  installed: $installedVersion"

Write-Host 'Rejecting a bad checksum…'
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'update.ps1') `
    -Zip $zipPath -InstallDir $Install -Sha256 'deadbeef' -NoBackup 2>$null
if ($LASTEXITCODE -eq 0) { throw 'update.ps1 accepted a bad checksum.' }
$stillVersion = (Get-Content -LiteralPath (Join-Path $Install 'version.txt') -Raw).Trim()
if ($stillVersion -ne $TestVersion) {
    throw "A rejected update damaged the install (version '$stillVersion')."
}
Write-Host '  bad checksum rejected; install intact'

Write-Host 'UPDATE FLOW PASSED' -ForegroundColor Green
