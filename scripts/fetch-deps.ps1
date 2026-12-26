#requires -version 5
<#
  Fetches pinned third-party sources into third_party/.
  Currently: AutoRemesher 1.2.0 (MIT) - our quad-remeshing core.
  Idempotent: skips a checkout that already exists.
#>
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$Dest     = Join-Path $RepoRoot 'third_party\autoremesher'
$Tag      = '1.2.0'
$Url      = 'https://github.com/huxingyi/autoremesher.git'

if (Test-Path (Join-Path $Dest '.git')) {
    Write-Host "AutoRemesher already present at $Dest"
    exit 0
}

New-Item -ItemType Directory -Force -Path (Split-Path $Dest) | Out-Null
Write-Host "Cloning AutoRemesher $Tag -> $Dest"
git clone --depth 1 --branch $Tag $Url $Dest
if ($LASTEXITCODE -ne 0) { throw "git clone failed ($LASTEXITCODE)" }

Write-Host 'Dependencies ready.'
