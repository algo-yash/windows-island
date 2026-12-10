# test-installer.ps1 - end-to-end installer test on THIS machine (per-user).
#
# WARNING: installs/uninstalls the real per-user copy and closes any running
# Dynamic Island. Settings in %LOCALAPPDATA%\DynamicIslandForWindows are
# checked to be untouched throughout. Ends with the built version installed and running,
# Start with Windows ON.
#
#   powershell -ExecutionPolicy Bypass -File scripts\test-installer.ps1
param([string]$Setup = "", [string]$UpgradeSetup = "")
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent
if (-not $Setup) { $Setup = Join-Path $root "build\installer\DynamicIsland-Setup-x64.exe" }
if (-not $UpgradeSetup) { $UpgradeSetup = Join-Path $root "build\installer\DynamicIsland-Setup-x64-upgradetest.exe" }
$logDir = Join-Path $root "build\installer\test-logs"; New-Item -ItemType Directory -Force $logDir | Out-Null

$appDir = Join-Path $env:LOCALAPPDATA "Programs\Dynamic Island for Windows"
$exe = Join-Path $appDir "dynamic-island.exe"
$dataDir = Join-Path $env:LOCALAPPDATA "DynamicIslandForWindows"
$uninstKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{59B0E1DC-3ECB-445B-9978-96E000852F17}_is1"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$approvedKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run"
$startMenu = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
# Versions: the built app's, and the upgrade-test installer's (build it with
# build-installer.ps1 -Version <patch+1> -OutputName DynamicIsland-Setup-x64-upgradetest).
$vi = (Get-Item (Join-Path $root "build\release\dynamic-island.exe")).VersionInfo
$v0 = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart)"
$v1 = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart + 1)"

$script:pass = 0; $script:fail = 0
function Check($cond, $msg) { if ($cond) { $script:pass++; Write-Host "  ok   $msg" } else { $script:fail++; Write-Host "  FAIL $msg" } }
function RunValue { (Get-ItemProperty $runKey -ErrorAction SilentlyContinue).DynamicIslandForWindows }
function ApprovedValue { (Get-ItemProperty $approvedKey -ErrorAction SilentlyContinue).DynamicIslandForWindows }
# What Task Manager writes when the user disables a startup app.
function DisableInTaskManager {
    if (-not (Test-Path $approvedKey)) { New-Item $approvedKey -Force | Out-Null }
    Set-ItemProperty $approvedKey -Name DynamicIslandForWindows -Type Binary -Value ([byte[]](3,0,0,0,0,0,0,0,0,0,0,0))
}
function InstalledVersion { (Get-ItemProperty $uninstKey -ErrorAction SilentlyContinue).DisplayVersion }
function Running { @(Get-Process dynamic-island -ErrorAction SilentlyContinue) }
function DataHash {
    if (-not (Test-Path $dataDir)) { return "<none>" }
    # runtime.ini is the app's own state (last start time etc.) and changes on every run.
    $files = Get-ChildItem $dataDir -File -Filter *.ini | Where-Object Name -ne "runtime.ini" | Sort-Object Name
    ($files | ForEach-Object { $_.Name + ":" + (Get-FileHash $_.FullName).Hash }) -join ";"
}
# Start-Process -Wait would also wait for the app Setup relaunches (PS 5.1 waits
# for child processes), so wait on the setup process alone.
function RunProc($file, $argList) {
    $p = Start-Process $file -ArgumentList $argList -PassThru
    $p.WaitForExit()
    return $p.ExitCode
}
function RunSetup($file, $extra, $log) {
    return RunProc $file (@("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$logDir\$log`"") + $extra)
}
function WaitFor($cond, $sec = 10) { $t = 0; while (-not (& $cond) -and $t -lt $sec * 5) { Start-Sleep -Milliseconds 200; $t++ } }

$data0 = DataHash
Write-Host "settings fingerprint: $data0"

if (Test-Path (Join-Path $appDir "unins000.exe")) {
    Write-Host "`n[0] removing an existing installation first (silent, settings kept)"
    [void](RunProc (Join-Path $appDir "unins000.exe") @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"))
    WaitFor { -not (Test-Path $exe) } 15
    Check ((DataHash) -eq $data0) "settings kept by the clean-up uninstall"
    if (-not (Running).Count) { Start-Process (Join-Path $root "build\release\dynamic-island.exe"); Start-Sleep -Seconds 3 }
}

Write-Host "`n[1] fresh install (startup task on) while an older copy is running"
$before = Running
Check ($null -eq (InstalledVersion)) "not installed beforehand"
$code = RunSetup $Setup @() "1-install.log"
Check ($code -eq 0) "setup exit code 0 (got $code)"
Check (@($before | Where-Object { -not $_.HasExited -and (Get-Process -Id $_.Id -ErrorAction SilentlyContinue) }).Count -eq 0) "previously running copy was closed"
Check (Test-Path $exe) "exe installed under LocalAppData\Programs"
Check ((InstalledVersion) -eq $v0) "uninstall entry version $v0 (got $(InstalledVersion))"
Check ((RunValue) -eq "`"$exe`" --autostart") "startup entry written in the app's own format"
Check (Test-Path "$startMenu\Dynamic Island for Windows.lnk") "Start menu shortcut"
Check (Test-Path "$startMenu\Dynamic Island Settings.lnk") "Start menu Settings shortcut"
Check ((Get-Content "$logDir\1-install.log" -Raw) -match "Administrative install mode: No") "installed without admin rights"
Check ((DataHash) -eq $data0) "settings untouched"

Write-Host "`n[2] silent upgrade to $v1 with /RELAUNCH while running"
Start-Process $exe; WaitFor { (Running).Count -ge 1 }; Start-Sleep -Seconds 2
$oldPid = (Running)[0].Id
DisableInTaskManager
$code = RunSetup $UpgradeSetup @("/RELAUNCH") "2-upgrade.log"
Check ($code -eq 0) "setup exit code 0 (got $code)"
Check ($null -eq (Get-Process -Id $oldPid -ErrorAction SilentlyContinue)) "running copy closed for the upgrade"
WaitFor { (Running).Count -ge 1 }
Check ((Running).Count -eq 1) "relaunched after upgrade (exactly one process)"
Check ((InstalledVersion) -eq $v1) "version now $v1"
Check ((Get-Content "$logDir\2-upgrade.log" -Raw) -match "Previous version: $([regex]::Escape($v0))") "detected previous version"
Check (@(Get-ChildItem $startMenu -Filter "Dynamic Island*.lnk").Count -eq 2) "no duplicate shortcuts"
Check ((RunValue) -eq "`"$exe`" --autostart") "startup entry unchanged on upgrade"
Check ($null -ne (ApprovedValue) -and ((ApprovedValue)[0] -band 1)) "Task Manager 'disabled' choice kept by the silent upgrade"
Check ((DataHash) -eq $data0) "settings untouched"

Write-Host "`n[3] downgrade $v1 -> $v0 is refused in silent mode"
$code = RunSetup $Setup @() "3-downgrade.log"
Check ($code -ne 0) "setup refused (exit $code)"
Check ((InstalledVersion) -eq $v1) "still $v1"
Check ((Running).Count -eq 1) "running copy left alone"

Write-Host "`n[4] silent uninstall"
$unins = Join-Path $appDir "unins000.exe"
$code = RunProc $unins @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$logDir\4-uninstall.log`"")
WaitFor { -not (Test-Path $exe) } 15
Check ($code -eq 0) "uninstaller exit code 0 (got $code)"
Check ((Running).Count -eq 0) "running copy closed"
Check (-not (Test-Path $exe)) "exe removed"
Check (-not (Test-Path "$startMenu\Dynamic Island for Windows.lnk")) "shortcuts removed"
Check ($null -eq (InstalledVersion)) "uninstall entry removed"
Check ($null -eq (RunValue)) "startup entry removed"
Check ($null -eq (ApprovedValue)) "StartupApproved value removed"
Check ((DataHash) -eq $data0) "settings kept (silent uninstall never deletes them)"

Write-Host "`n[5] reinstall without startup, relaunch"
$code = RunSetup $Setup @("/MERGETASKS=`"!startup`"", "/RELAUNCH") "5-reinstall.log"
Check ($code -eq 0) "setup exit code 0 (got $code)"
Check ($null -eq (RunValue)) "no startup entry when the task is off"
WaitFor { (Running).Count -ge 1 }
Check ((Running).Count -eq 1) "running from install"
Check ((DataHash) -eq $data0) "settings still the same after reinstall"

Write-Host "`n[6] reinstall with startup over a stale Task Manager 'disabled' flag"
DisableInTaskManager
$code = RunSetup $Setup @("/MERGETASKS=`"startup`"", "/RELAUNCH") "6-startup-on.log"
Check ($code -eq 0) "setup exit code 0 (got $code)"
Check ((RunValue) -eq "`"$exe`" --autostart") "startup entry written"
Check ($null -eq (ApprovedValue)) "stale 'disabled' flag cleared, so Windows starts it at sign-in"
WaitFor { (Running).Count -ge 1 }
Check ((Running).Count -eq 1) "running after reinstall"
Check ((DataHash) -eq $data0) "settings still the same"

Write-Host "`n$($script:pass) passed, $($script:fail) failed   (logs: $logDir)"
exit $script:fail
