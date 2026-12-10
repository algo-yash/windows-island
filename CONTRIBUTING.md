# Contributing

Thanks for helping! Bugs and ideas: open an issue (attach a diagnostics export if relevant, see [TROUBLESHOOTING.md](TROUBLESHOOTING.md)). Security problems: see [SECURITY.md](SECURITY.md).

## Build and test

Requirements: Visual Studio 2022 Build Tools (Desktop C++, x64) and a Windows 10/11 SDK with C++/WinRT.

```
build.bat release test     # app + unit tests
build.bat debug            # debug build (extra --debug-* switches)
powershell -File scripts\build-installer.ps1    # installer (needs Inno Setup 6)
```

Every pull request must keep `build.bat release test` green; CI runs it for Release and Debug.

## Code map

| Area | Files |
| --- | --- |
| Island (rendering, sources, interaction) | `island.cpp` — standalone fork of the Windhawk mod |
| Windhawk mod (separate product) | `dynamic-island-for-windows.wh.cpp` — **do not edit for standalone features** |
| Activity engine | `Core/ActivityManager.*` |
| Standalone shell | `standalone_main.cpp`, `wh_shim.*`, `settings_dialog.cpp`, `ui_util.h` |
| Distribution | `StartupManager.*`, `SettingsBackup.*`, `UpdateManager.*`, `update_ui.*`, `http_client.*`, `crypto_util.*`, `semver.*`, `json_lite.*`, `zip_store.*`, `file_util.*` |
| Diagnostics | `Diagnostics/*` |
| Installer / release | `installer/`, `scripts/`, `.github/workflows/` |
| Tests | `tests/unit_tests.cpp` |

## Rules

1. **Don't break other people's features.** Refine and improve; remove only with a clear reason in the PR.
2. **Keep the island light.** No polling where an event exists; no work on the render thread that can block; no allocations in hot render paths without reason.
3. **Privacy.** Never log clipboard text, notification content, track titles, device names, locations or full user paths. Nothing may be uploaded without an explicit user action.
4. **Settings.** Every new key goes in `settings.ini.example` with its default; defaults for non-zero ints go in `wh_shim.cpp`.
5. **Tests.** New logic that can run without UI gets a test in `tests/unit_tests.cpp`.
6. **Credit yourself** in the README credits.
7. `build.bat` stays ASCII with CRLF line endings.

## Commit / PR

Small, focused PRs with a description of what changed and how it was tested. Update `CHANGELOG.md` under *Unreleased*.
