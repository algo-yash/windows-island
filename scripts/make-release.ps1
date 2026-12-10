# make-release.ps1 - assembles release assets in build\dist from an already
# built app + installer. Used by .github/workflows/build-release.yml and
# runnable locally.
#
#   powershell -File scripts\make-release.ps1 -Version 1.5.0 -Repo owner/name [-MinimumSupported 1.4.0]
#
# Produces:
#   DynamicIsland-Setup-x64.exe     (copied from build\installer)
#   DynamicIsland-Portable-x64.zip  (exe + docs; settings still go to %LOCALAPPDATA%)
#   release-manifest.json           (validated with unit_tests --validate-manifest)
#   SHA256SUMS.txt
#   CHANGELOG.md
#   RELEASE_NOTES.md                (this version's CHANGELOG section, for the GitHub Release body)
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$Repo,
    [string]$MinimumSupported = "",
    [string]$ReleaseDate = ((Get-Date).ToUniversalTime().ToString("yyyy-MM-dd"))
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
$dist = Join-Path $root "build\dist"
if ($Version -notmatch '^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$') { throw "Version '$Version' is not SemVer." }
if ($Repo -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw "Repo '$Repo' must be owner/name." }
$channel = if ($Version -match '-') { "beta" } else { "stable" }

$exe = Join-Path $root "build\release\dynamic-island.exe"
$setup = Join-Path $root "build\installer\DynamicIsland-Setup-x64.exe"
$tests = Join-Path $root "build\release\unit_tests.exe"
foreach ($f in $exe, $setup, $tests) { if (-not (Test-Path $f)) { throw "Missing $f (build first)." } }

# The exe's own version must match the release version (without the pre-release suffix).
$exeVer = (Get-Item $exe).VersionInfo.FileVersion
$core = $Version.Split('-')[0]
if ($exeVer -ne $core) { throw "dynamic-island.exe reports $exeVer but the release is $Version." }

if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory -Force $dist | Out-Null

Copy-Item $setup (Join-Path $dist "DynamicIsland-Setup-x64.exe")

# Portable ZIP.
$stage = Join-Path $root "build\portable"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item $exe $stage
Copy-Item (Join-Path $root "LICENSE") (Join-Path $stage "LICENSE.txt")
Copy-Item (Join-Path $root "README.md"), (Join-Path $root "settings.ini.example") $stage
@"
Dynamic Island for Windows $Version - portable

Run dynamic-island.exe. No installation and no administrator rights are needed.
Settings are stored in %LOCALAPPDATA%\DynamicIslandForWindows (shared with the
installed version). To remove: right-click the tray icon > Exit, delete this
folder, and optionally delete %LOCALAPPDATA%\DynamicIslandForWindows.
The portable copy does not update itself in place; download a new ZIP or use
the installer for automatic updates.
"@ | Set-Content (Join-Path $stage "PORTABLE.txt") -Encoding utf8
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath (Join-Path $dist "DynamicIsland-Portable-x64.zip")

# Changelog + this version's notes.
Copy-Item (Join-Path $root "CHANGELOG.md") $dist
$log = Get-Content (Join-Path $root "CHANGELOG.md") -Raw -Encoding UTF8
$pattern = "(?ms)^## \[" + [regex]::Escape($Version) + "\][^\n]*\n(.*?)(?=^## \[|\z)"
$m = [regex]::Match($log, $pattern)
$notes = if ($m.Success) { $m.Groups[1].Value.Trim() } else { "See CHANGELOG.md." }
$notes | Set-Content (Join-Path $dist "RELEASE_NOTES.md") -Encoding utf8
$summary = ($notes -split "`n" | Where-Object { $_ -match '^\s*[-*]\s' } | Select-Object -First 8 | ForEach-Object { ($_ -replace '^\s*[-*]\s+', '- ').Trim() }) -join "`n"
if ($summary.Length -gt 3500) { $summary = $summary.Substring(0, 3500) }

# Manifest.
$setupDist = Join-Path $dist "DynamicIsland-Setup-x64.exe"
$manifest = [ordered]@{
    version           = $Version
    channel           = $channel
    release_date      = $ReleaseDate
    download_url      = "https://github.com/$Repo/releases/download/v$Version/DynamicIsland-Setup-x64.exe"
    sha256            = (Get-FileHash $setupDist -Algorithm SHA256).Hash.ToLower()
    size              = (Get-Item $setupDist).Length
    release_notes_url = "https://github.com/$Repo/releases/tag/v$Version"
    notes             = $summary
}
if ($MinimumSupported) { $manifest.minimum_supported_version = $MinimumSupported }
$manifestPath = Join-Path $dist "release-manifest.json"
[IO.File]::WriteAllText($manifestPath, ($manifest | ConvertTo-Json), (New-Object Text.UTF8Encoding $false))
# Must print "valid:" - a test binary without the validator would just run its
# suite and exit 0, which must not count as a validated manifest.
$check = & $tests --validate-manifest $manifestPath 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $check -notmatch '(?m)^valid: version') { throw "release-manifest.json failed validation: $check" }
Write-Host $check.Trim()

# Checksums (sha256sum format).
$sums = Get-ChildItem $dist -File | Where-Object { $_.Name -notin "SHA256SUMS.txt", "RELEASE_NOTES.md" } | Sort-Object Name |
    ForEach-Object { "{0}  {1}" -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.Name }
[IO.File]::WriteAllText((Join-Path $dist "SHA256SUMS.txt"), (($sums -join "`n") + "`n"), (New-Object Text.UTF8Encoding $false))

Write-Host "[OK] Release $Version ($channel) assets in $dist"
Get-ChildItem $dist | ForEach-Object { Write-Host ("     {0,-34} {1,10:N0} bytes" -f $_.Name, $_.Length) }
