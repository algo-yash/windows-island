# Building & Installing — Dynamic Island for Windows (standalone)

`dynamic-island.exe` is a standalone port of the Windhawk mod. It does **not**
require Windhawk — settings are stored locally and configured via the tray icon
(right-click → **Settings...**, or double-click the icon).

## Requirements

- Windows 10/11 x64.
- Visual Studio 2022 Build Tools with **Desktop development with C++** (MSVC x64).
  `build.bat` finds it with `vswhere`, falling back to `C:\BuildTools`.
- A Windows 10/11 SDK that includes the C++/WinRT headers (tested: 10.0.26100.0).
  The SDK is picked by `vcvars64.bat`; nothing is hard-coded.
- No third-party libraries. The CRT is linked statically (`/MT`), so no VC++
  redistributable is needed at runtime.

## Build

```
build.bat               Release x64 -> build\release\dynamic-island.exe (+ .pdb)
build.bat debug         Debug x64   -> build\debug\dynamic-island.exe
build.bat test          Release build, then build and run the unit tests
build.bat testonly      Unit tests only (about 5 seconds)
```

`build.bat` must stay ASCII with CRLF line endings — `cmd.exe` misparses
LF-only or UTF-8 batch files (this broke the previous version of the script).

ARM64 is **not** built or tested.

## Installer

Needs Inno Setup 6 (`winget install JRSoftware.InnoSetup`; a per-user install is fine).

```
build.bat release
powershell -ExecutionPolicy Bypass -File scripts\build-installer.ps1
```

Output: `build\installer\DynamicIsland-Setup-x64.exe`. Per-user, no admin prompt.
Silent install (used by the updater):
`DynamicIsland-Setup-x64.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART [/RELAUNCH] [/MERGETASKS="!startup"]`.

`scripts\test-installer.ps1` runs install → upgrade → downgrade guard →
uninstall → reinstall against the real per-user location (it closes a running
copy; settings are checked to be untouched). Build the upgrade test package first:
`scripts\build-installer.ps1 -Version 1.4.1 -OutputName DynamicIsland-Setup-x64-upgradetest`.

## Run

Double-click `build\release\dynamic-island.exe`. Command-line switches:

| Switch | Effect |
| --- | --- |
| *(none)* | Start. If already running, the running copy opens Settings. |
| `--settings` | Start (or reach the running copy) and open Settings. |
| `--autostart` | Used by the Windows startup entry: waits `General.StartupDelaySeconds`, never opens Settings. |
| `--quit` | Ask a running copy to exit; waits up to 15 s. Exit code 0 = gone, 2 = still running. |

## Configure

Settings → 9 tabs: the original seven, **Widgets**, and **System** (Start with
Windows, startup delay, export / import / restore defaults, open settings folder).

Files live in `%LOCALAPPDATA%\DynamicIslandForWindows\`:

| Path | Contents |
| --- | --- |
| `settings.ini` | Settings (see `settings.ini.example`). Written atomically. |
| `runtime.ini` | Right-click menu toggles. |
| `backups\auto-*.zip` | Automatic copy made before every import / reset (last 10 kept). |
| `filetray\`, lyrics cache | Module data. |
| `Logs\dynamic-island.log*` | Rotating log (1 MB × 5), plus `crash-*.dmp` crash reports. |

## Files

| File | Purpose |
| --- | --- |
| `dynamic-island-for-windows.wh.cpp` | The original Windhawk mod. **Never modified by the standalone work.** |
| `island.cpp` | Standalone fork of the mod (Windhawk launcher removed, widget system added). |
| `wh_shim.h` / `wh_shim.cpp` | Replaces the Windhawk `Wh_*` API with a local config store. |
| `standalone_main.cpp` | `wWinMain`, single instance, tray icon, command-line switches. |
| `settings_dialog.cpp` | Native settings window. |
| `StartupManager.*` | Start with Windows (HKCU Run key). |
| `SettingsBackup.*` | Export / import / restore defaults with validation. |
| `zip_store.*`, `file_util.*` | Dependency-free ZIP (stored) and atomic file writes. |
| `version.h`, `version_check.cpp` | Single source of the version number. |
| `resources\` | Icon, application manifest (PerMonitorV2 DPI, common controls v6, asInvoker), VERSIONINFO. |
| `scripts\make-icon.ps1` | Regenerates `resources\app.ico`. |
| `tests\unit_tests.cpp` | Unit tests (`build.bat test`). |
| `docs\PHASE4_AUDIT.md` | Distribution audit and stage plan. |

## Source of truth

<https://github.com/devcode90/Dynamic-Island-for-Windows> (MIT).
