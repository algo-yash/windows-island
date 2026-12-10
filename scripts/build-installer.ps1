# build-installer.ps1 - compiles installer\DynamicIsland.iss with Inno Setup 6.
#
#   powershell -ExecutionPolicy Bypass -File scripts\build-installer.ps1 [-Version 1.4.1]
#
# Requires build\release\dynamic-island.exe (run build.bat release first) and
# Inno Setup 6 (winget install JRSoftware.InnoSetup). -Version overrides the
# version read from the exe; use it only for upgrade testing.
param([string]$Version = "", [string]$OutputName = "")

$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root "build\release\dynamic-island.exe"
if (-not (Test-Path $exe)) { throw "Missing $exe - run build.bat release first." }

$iscc = @(
    (Get-Command iscc.exe -ErrorAction SilentlyContinue).Source,
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 not found. Install it: winget install JRSoftware.InnoSetup" }

$isccArgs = @("/Q")
if ($Version) { $isccArgs += "/DAppVersion=$Version" }
# The repository releases come from (CI sets DI_UPDATE_REPO=owner/repo).
if ($env:DI_UPDATE_REPO) { $isccArgs += "/DAppURL=https://github.com/$($env:DI_UPDATE_REPO)" }
if ($OutputName) { $isccArgs += "/F$OutputName" }
$isccArgs += (Join-Path $root "installer\DynamicIsland.iss")
& $iscc @isccArgs
if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }

$name = if ($OutputName) { $OutputName } else { "DynamicIsland-Setup-x64" }
$setup = Join-Path $root "build\installer\$name.exe"
$hash = (Get-FileHash $setup -Algorithm SHA256).Hash.ToLower()
Write-Host "[OK] $setup"
Write-Host "     $([math]::Round((Get-Item $setup).Length / 1KB)) KB  sha256 $hash"
