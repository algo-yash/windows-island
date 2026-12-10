# sign.ps1 - Authenticode-signs files with a real code-signing certificate,
# timestamps them, and verifies the result. Never creates certificates.
#
# Certificate sources (first one found wins):
#   -PfxPath + $env:SIGN_CERT_PASSWORD          local .pfx file
#   $env:SIGN_CERT_PFX_BASE64 + SIGN_CERT_PASSWORD   CI secret (decoded to a temp file, deleted afterwards)
#   $env:SIGN_CERT_THUMBPRINT                   certificate already in the user's store
# With none of these the script reports "not signed" and exits 0 (unsigned
# builds are allowed; the release notes must say so) unless -Require is given.
#
#   powershell -File scripts\sign.ps1 -Files build\release\dynamic-island.exe [-Require]
param(
    [Parameter(Mandatory = $true)][string[]]$Files,
    [string]$PfxPath = "",
    [string]$TimestampUrl = "http://timestamp.digicert.com",
    [switch]$Require
)
$ErrorActionPreference = "Stop"

$signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
    Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (-not $signtool) { throw "signtool.exe not found (install the Windows 10/11 SDK)." }

$tempPfx = $null
$certArgs = @()
if ($PfxPath) {
    $certArgs = @("/f", $PfxPath, "/p", $env:SIGN_CERT_PASSWORD)
} elseif ($env:SIGN_CERT_PFX_BASE64) {
    $tempPfx = Join-Path ([IO.Path]::GetTempPath()) ("sign-" + [guid]::NewGuid() + ".pfx")
    [IO.File]::WriteAllBytes($tempPfx, [Convert]::FromBase64String($env:SIGN_CERT_PFX_BASE64))
    $certArgs = @("/f", $tempPfx, "/p", $env:SIGN_CERT_PASSWORD)
} elseif ($env:SIGN_CERT_THUMBPRINT) {
    $certArgs = @("/sha1", $env:SIGN_CERT_THUMBPRINT)
} else {
    if ($Require) { throw "No signing certificate configured." }
    Write-Host "[--] No signing certificate configured: files are NOT signed."
    exit 0
}

try {
    foreach ($f in $Files) {
        & $signtool sign /fd sha256 /td sha256 /tr $TimestampUrl @certArgs $f
        if ($LASTEXITCODE -ne 0) { throw "signtool sign failed for $f" }
        & $signtool verify /pa /all $f
        if ($LASTEXITCODE -ne 0) { throw "Signature verification failed for $f" }
        Write-Host "[OK] Signed and verified: $f"
    }
} finally {
    if ($tempPfx -and (Test-Path $tempPfx)) { Remove-Item $tempPfx -Force }
}
