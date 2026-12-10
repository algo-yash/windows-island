# make-winget.ps1 - generates winget manifests (schema 1.6.0) for a published
# release into build\dist\winget\<Identifier>\<Version>\. Validate with
# `winget validate --manifest <folder>`; submit by PR to microsoft/winget-pkgs
# (not automated: it must come from the maintainer's account).
#
#   powershell -File scripts\make-winget.ps1 -Version 1.5.0 -Repo owner/name -Publisher "Your Name"
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$Repo,
    [Parameter(Mandatory = $true)][string]$Publisher,
    [string]$Identifier = "",
    [string]$InstallerPath = ""
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
if (-not $InstallerPath) { $InstallerPath = Join-Path $root "build\dist\DynamicIsland-Setup-x64.exe" }
if (-not (Test-Path $InstallerPath)) { throw "Missing $InstallerPath" }
if (-not $Identifier) {
    $owner = ($Repo.Split('/')[0] -replace '[^A-Za-z0-9]', '')
    $Identifier = "$owner.DynamicIslandForWindows"
}
$sha = (Get-FileHash $InstallerPath -Algorithm SHA256).Hash.ToUpper()
$url = "https://github.com/$Repo/releases/download/v$Version/DynamicIsland-Setup-x64.exe"
$out = Join-Path $root "build\dist\winget\$Identifier\$Version"
New-Item -ItemType Directory -Force $out | Out-Null
$utf8 = New-Object Text.UTF8Encoding $false
$header = "# yaml-language-server: `$schema=https://aka.ms/winget-manifest"

[IO.File]::WriteAllText("$out\$Identifier.yaml", @"
$header.version.1.6.0.schema.json
PackageIdentifier: $Identifier
PackageVersion: $Version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: 1.6.0
"@, $utf8)

[IO.File]::WriteAllText("$out\$Identifier.installer.yaml", @"
$header.installer.1.6.0.schema.json
PackageIdentifier: $Identifier
PackageVersion: $Version
MinimumOSVersion: 10.0.17763.0
InstallerType: inno
Scope: user
InstallModes:
- interactive
- silent
- silentWithProgress
UpgradeBehavior: install
ProductCode: '{59B0E1DC-3ECB-445B-9978-96E000852F17}_is1'
Installers:
- Architecture: x64
  InstallerUrl: $url
  InstallerSha256: $sha
ManifestType: installer
ManifestVersion: 1.6.0
"@, $utf8)

[IO.File]::WriteAllText("$out\$Identifier.locale.en-US.yaml", @"
$header.defaultLocale.1.6.0.schema.json
PackageIdentifier: $Identifier
PackageVersion: $Version
PackageLocale: en-US
Publisher: $Publisher
PublisherUrl: https://github.com/$($Repo.Split('/')[0])
PackageName: Dynamic Island for Windows
PackageUrl: https://github.com/$Repo
License: MIT
LicenseUrl: https://github.com/$Repo/blob/main/LICENSE
ShortDescription: A contextual activity layer for your desktop - media, timers, alerts and more in a floating pill.
Description: An always-on-top floating island that shows what is happening on your PC - media playback with lyrics, timers, downloads, device and battery alerts, notifications and system flyouts - in compact and expanded views. Not affiliated with Apple.
Tags:
- dynamic-island
- overlay
- media
- productivity
- widgets
ReleaseNotesUrl: https://github.com/$Repo/releases/tag/v$Version
ManifestType: defaultLocale
ManifestVersion: 1.6.0
"@, $utf8)

Write-Host "[OK] winget manifests in $out"
