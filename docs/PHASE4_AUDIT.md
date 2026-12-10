# Phase 4 Audit — Dynamic Island for Windows (standalone)

Audit date: 2026-12-10. Every statement below was checked against the source in this folder, not the README.

## 1. Repository inventory

| File | Lines | Role |
| --- | ---: | --- |
| `dynamic-island-for-windows.wh.cpp` | 25,859 | Original Windhawk tool mod, v1.4.0. **Windhawk source of truth.** |
| `island.cpp` | 25,918 | Standalone fork of the mod (see §2.1: it has diverged). |
| `wh_shim.h` / `wh_shim.cpp` | 36 / 262 | Re-implements `Wh_*` API over local INI files. |
| `standalone_main.cpp` | 117 | `wWinMain`, single-instance mutex, tray icon. |
| `settings_dialog.cpp` | 882 | Native Win32 settings window, data-driven tabs. |
| `build.bat` | 43 | Single `cl` invocation, MSVC + Windows SDK 10.0.26100. |
| `settings.ini.example` | 128 | Documents config keys. |
| `README.md`, `BUILD.md`, `CHANGELOG.md`, `LICENSE` (MIT) | | Docs. |
| `SKILL.md` | 502 | Unrelated (REA reverse-engineering skill). Not part of the product. |
| `Dynamic Island for Windows.txt`, `New Text Document.txt` | | Scratch copies/notes. Not part of the product. |
| `*.obj`, `dynamic-island.exe` | | Build outputs committed next to sources. |

Not present: `.rc` resource script, icon (`.ico`), application manifest, version resource, tests, CI, installer, `.gitignore`. **The folder is not a git repository.**

## 2. Existing implementation (verified)

### 2.1 Windhawk vs standalone
- `island.cpp` is **not** generated from the `.wh.cpp`; it is a hand-maintained fork. `diff` shows ~25 hunks: shim include, `small`/`hyper` macro undefs, a **Widget system** (custom text/shortcut widgets, `Widgets.Order`/`Widgets.Custom`, tab-id builder) that exists only in the standalone, and the Windhawk tool-mod launcher (`EntryPoint_Hook`, `CreateProcessInternalW` relaunch, `g_toolModProcessMutex`) removed.
- Consequence: Windhawk compatibility is preserved simply by **not touching `dynamic-island-for-windows.wh.cpp`**. All Phase 4 code must live in standalone-only files. Feature parity between the two files is a pre-existing maintenance risk (fixes must be ported by hand).

### 2.2 Lifecycle
- `wWinMain` → named mutex `DynamicIslandForWindows_Standalone` (exits silently if it exists) → `WhTool_ModInit()` (`LoadSettings` + `StartThreads`) → hidden `WS_POPUP` host window + tray icon → message loop → `WhTool_ModUninit()` (posts `WM_CLOSE` to overlay, `StopThreads`).
- Threads started in `StartThreads`: render, media, audio, weather, lyrics, keyboard hook, mouse hook, notification, Bluetooth (+ detached workers for lookup, song ID, icon search, BT battery).
- Second launch is silently dropped — no "already running" feedback and no way for an installer to ask the running copy to exit.
- No `WM_ENDSESSION`/`WM_QUERYENDSESSION` handling in the host window; logoff/shutdown relies on process teardown.
- COM: each worker thread calls `CoInitializeEx(MTA)` / `winrt::init_apartment(MTA)` itself. The main/UI thread does not initialise COM (fine today; needed if Phase 4 adds shell APIs such as `IFileDialog` or `IShellLink` on the UI thread → must init STA there).

### 2.3 Settings persistence (`wh_shim.cpp`)
- Folder: `%LOCALAPPDATA%\DynamicIslandForWindows\` (falls back to `%TEMP%` if the env var is missing).
- `settings.ini`: `key=value` UTF-8, loaded once into a map. `Wh_SaveSettings` rewrites the whole file with `ofstream(trunc)` — **not atomic** (crash mid-write = truncated config) and **drops comments and ordering**.
- `runtime.ini`: integer values written by right-click toggles, rewritten on every `Wh_SetIntValue`.
- Defaults are baked into `DefaultIntSetting` (non-zero int defaults only).
- No settings schema version key. Unknown keys are preserved (map round-trip), which is good for forward compatibility.
- Lyrics cache and File Tray list live under the same folder via `Wh_GetModStoragePath`.

### 2.4 Settings UI (`settings_dialog.cpp`)
- 7 data-driven tabs (Appearance, Behavior, Animations, Themes, Indicators, Modules, Shortcuts) + an 8th hand-built **Widgets** tab. OK / Apply / Cancel. Apply writes via shim, saves, then calls `WhTool_ModSettingsChanged()` (live reload).
- Runs its own nested modal loop on the UI thread. Issues found:
  - Nested `GetMessageW` loop swallows `WM_QUIT` (if Exit is triggered while the dialog is open, the quit is lost).
  - Re-entrancy: nothing prevents opening a second settings window from the tray; globals (`g_dlg`, `g_tabs`) would be clobbered.
  - Uses `DEFAULT_GUI_FONT` and, with no manifest, **comctl32 v5 (Windows 2000-style) controls**.
- No General/System tab (startup, updates, backup, diagnostics, version).

### 2.5 Logging
- `Wh_Log` opens `log.txt` in append mode on **every call** and never rotates → unbounded growth; no levels; no timestamps.
- Some log lines include user-adjacent data (e.g. Bluetooth device names). Clipboard contents are not logged (verified only by grep for clipboard-text logging; a full PII review of ~600 `Wh_Log` calls is pending — Stage 5).

### 2.6 Version information
- Only `WH_MOD_VERSION L"1.4.0"` in `wh_shim.h` (used in the HTTP User-Agent) and `@version 1.4.0` in the mod header. **The exe has no VERSIONINFO resource** (verified: `FileVersion` empty).

### 2.7 Binary
- `dynamic-island.exe`: PE machine `0x8664` → **x64 only**. ARM64 is not built or tested. ~1.3 MB, **unsigned**.
- Compiled with **`/std:c++20`** (not C++17 as the Phase 4 brief states). Source uses designated initialisers etc.; keep C++20.
- Not elevated, no manifest → runs `asInvoker` by default (good), but **DPI-unaware**: no `SetProcessDpiAwareness*` call and no manifest. Under Windhawk the host `windhawk.exe` provided awareness; the standalone exe will be bitmap-scaled (blurry) above 100 % scaling. **High-priority compatibility bug.**

## 3. Build dependencies (verified on this machine)
- MSVC Build Tools at `C:\BuildTools` (`vswhere` returns nothing; `build.bat` falls back to that path).
- Windows SDK 10.0.26100.0 incl. C++/WinRT headers (`build.bat` hard-codes this SDK version for the cppwinrt include).
- `signtool.exe` available in the SDK bin (`10.0.26100.0\x64`), not on PATH.
- **Not installed:** Inno Setup (ISCC), CMake. `git`, `gh`, `winget` are installed.
- Link libs: ole32, oleaut32, shcore, d2d1, dwrite, dwmapi, gdi32, user32, shell32, runtimeobject, windowscodecs, setupapi, winhttp, pdh, winmm, advapi32, uuid, kernel32, comctl32. No third-party libraries. The old `build.bat` passed neither `/MT` nor `/MD`, so cl used its default **`/MT` (static CRT)** → no VC++ redistributable required. The Stage 2 script now sets `/MT` explicitly.

## 4. Missing distribution infrastructure
1. Version resource, icon, application manifest (DPI awareness, comctl32 v6, `asInvoker`, supportedOS).
2. Start-with-Windows.
3. Installer, uninstaller, upgrade handling, graceful close of the running instance.
4. Update checker/downloader/verifier.
5. Settings export/import/reset, schema versioning, atomic writes.
6. Structured logging with rotation, crash dumps, diagnostics export.
7. CI/CD, release artifacts, checksums, manifest generation.
8. Code signing pipeline.
9. winget manifests.
10. Tests (none exist; no test harness).
11. Source control (no git repo).

## 5. Packaging risks
- **Running instance holds the exe locked.** Installer must close it. Today there is no IPC to request a clean exit → add a well-known window class/message (`DynamicIslandHostWindow` already exists; use `WM_CLOSE` to it, or a registered message) and Inno's `CloseApplications`/Restart Manager.
- Hard-coded SDK version path in `build.bat` will break on CI runners with a different SDK.
- Build products (`.obj`, `.exe`) live next to sources; CI should output to `build\`.
- `.wh.cpp` and `island.cpp` divergence: release notes/version must state which edition they cover.
- Unsigned binaries trigger SmartScreen "unknown publisher" warnings until a real certificate and reputation exist.

## 6. Security risks
- Network: WinHTTP to wttr.in, LRCLIB, Wiktionary/Wikipedia, dictionaryapi.dev, Shazam endpoint — all HTTPS (verify in Stage 4 review). Updater must enforce HTTPS, size caps, SHA-256 and (when configured) Authenticode verification before launch.
- `Widgets.Custom` "shortcut" entries launch arbitrary targets from settings.ini — an imported settings file could carry a malicious launch target. **Settings import must show/validate shortcut targets.**
- DnD detection uses an undocumented NT WNF API via `GetProcAddress` (stability risk, not a security hole).
- Startup entry must point to the installed exe path quoted, to avoid unquoted-path hijack.
- Logs may contain device names/app names; diagnostics export must be user-reviewed and never auto-uploaded.

## 7. Compatibility issues
- DPI unawareness (§2.7) — fix via manifest in Stage 2.
- Old-style common controls (no comctl32 v6 manifest).
- Blur/acrylic need Windows 10 1803+ and Transparency effects on (documented in README; code falls back).
- Notifications need the OS privacy toggle.
- Only x64 tested/built. ARM64 would need an ARM64 MSVC toolset + test hardware — out of scope until tested.
- Minimum OS: the code uses C++/WinRT GSMTC (Windows 10 1809+) and `UserNotificationListener` (1607+). **Practical minimum: Windows 10 1809 (build 17763)** — to be confirmed in Stage 8 testing; documentation will say "Windows 10 1809+ (untested below 22H2)".

## 8. Proposed implementation order
| Stage | Work | Touches `.wh.cpp`? |
| --- | --- | --- |
| 0 | `git init`, `.gitignore` (obj/exe/build/), first commit — **recommended before any change** | No |
| 2 | `version.h` single source, `.rc` VERSIONINFO + icon, manifest (PerMonitorV2, comctl32 v6, asInvoker); `StartupManager` (HKCU Run); `SettingsBackup` (export/import/reset, atomic write, schema key); General tab; single-instance "show existing" + `--quit` switch for the installer; build.bat → `build\` output and SDK auto-detect | No |
| 3 | Inno Setup script (per-user, `PrivilegesRequired=lowest`, LocalAppData\Programs), preserve `%LOCALAPPDATA%\DynamicIslandForWindows` on upgrade, ask on uninstall | No |
| 4 | Update manager on a worker thread (WinHTTP + BCrypt SHA-256 + WinVerifyTrust), manifest schema, stable/beta, skip/remind | No |
| 5 | Logger with levels/rotation replacing `Wh_Log` body in the shim, `SetUnhandledExceptionFilter` + `MiniDumpWriteDump`, diagnostics zip | No |
| 6 | GitHub Actions on `windows-latest`, ISCC via choco, checksums, manifest, release | No |
| 7 | winget manifests, docs set | No |
| 8 | Validation checklist + report | No |

Stages 1–8 never modify `dynamic-island-for-windows.wh.cpp`; standalone-only behaviour stays in `standalone_main.cpp`, `wh_shim.cpp`, `settings_dialog.cpp` and new files.

## 9. Additional defects found during the audit

| # | Defect | Severity | Fixed in |
| --- | --- | --- | --- |
| D1 | `build.bat` had LF line endings and UTF-8 box-drawing comments; `cmd.exe` misparsed it (`'Microsoft' is not recognized…`, `'cl' is not recognized`) — the script could not build as shipped. Verified by running a copy: failed; the same commands with CRLF/ASCII built in 26 s. | High | Stage 2 |
| D2 | `build.bat` hard-coded SDK 10.0.26100.0 for C++/WinRT. | Medium | Stage 2 |
| D3 | Settings dialog: Widgets-tab buttons are children of a `STATIC` window that does not forward `WM_COMMAND`, so Up/Down/Add/Edit/Remove never reached the handler (code-path analysis; not reproduced interactively). | High | Stage 2 |
| D4 | Settings dialog: only the first tab's scroll viewport was subclassed (`if (!g_viewportOldProc)` guard). | Low | Stage 2 |
| D5 | Settings dialog: `g_activeTab`/`g_tabs` not reset on close; reopening could start on a stale tab index. | Low | Stage 2 |
| D6 | Labels in data-driven tabs had no font set (system bitmap font). | Cosmetic | Stage 2 |
| D7 | No `TaskbarCreated` handling: tray icon disappears for good if Explorer restarts. | Medium | Stage 2 |
| D8 | No `WM_ENDSESSION` handling. | Low | Stage 2 |

## 10. Stage 2 status (startup, configuration, version)

Implemented: `version.h` (single source) + `version_check.cpp` (static_assert), `resources\app.rc` (VERSIONINFO, icon), `resources\app.manifest` (asInvoker, PerMonitorV2, comctl32 v6, Win10/11), `StartupManager.*`, `SettingsBackup.*`, `zip_store.*`, `file_util.*`, atomic settings writes + `Meta.SchemaVersion`, System tab, CLI switches (`--autostart`, `--settings`, `--quit`), second-launch opens Settings, D1–D8 fixes, `tests\unit_tests.cpp`.

Verified on this machine:
- `build.bat testonly`: **101 passed, 0 failed** (zip round trip/CRC/corruption/zip-slip, atomic writes, settings validation, export→import→restore round trip incl. unknown keys and File Tray, rejection of foreign/newer/malformed backups, auto-backup cap, startup entry enable/disable/idempotence/Task-Manager-disabled/stale-path repair/other-copy using a test-only registry value which is removed afterwards).
- `build.bat release`: builds; only the 4 pre-existing warnings (C4005 ×2, C4996 ×2) remain.
- Built exe: FileVersion 1.4.0, PE x64, manifest contains asInvoker / PerMonitorV2 / Common-Controls 6.0, icon embedded, PDB produced.

Runtime checks (2026-12-10, 150 % scaling, 2560×1600):
- `--quit` against the **old 1.4.0 build** (no `--quit` support of its own): exited in 2.5 s, exit code 0. `--quit` with nothing running: exit code 0. `--quit` while Settings was open: exit 0 (WM_QUIT re-post path works).
- New build starts; `GetProcessDpiAwareness` = 2 (per-monitor); island window DPI = 144 and renders sharp at the correct size.
- Second launch exits immediately and the running copy opens Settings in the foreground; one process remains. `--settings` works.
- Settings window is GDI-scaled to 942×705 (628×470 × 1.5): Segoe UI, v6 controls, app icon, 9 tabs. System tab layout correct; startup status matches the registry.
- **Bug found and fixed:** `SelectTab` still used the old bound `kTabCount + 1`, so the System tab header selected but the Widgets content stayed visible. Fixed (`kTotalTabs`), rebuilt, tests 101/101.
- A crash seen during testing (COMCTL32, 0xc000041d) was caused by the test harness sending `TCM_GETITEMRECT` cross-process with a pointer argument; not an app defect. Not reproducible through normal input.

## 11. Stage 3 status (installer)

Implemented: `installer\DynamicIsland.iss` (Inno Setup 6.7.3), `scripts\build-installer.ps1`, `scripts\test-installer.ps1`.

| Requirement | How |
| --- | --- |
| No admin | `PrivilegesRequired=lowest`; default dir `%LOCALAPPDATA%\Programs\Dynamic Island for Windows`; directory page allows another folder. |
| Shortcuts | Start menu: app + "Dynamic Island Settings" (`--settings`); desktop shortcut optional (unchecked). |
| Launch after install | Post-install checkbox (interactive); `/RELAUNCH` for silent installs (updater). |
| Version / publisher / icon / license | Version read from the built exe's VERSIONINFO (single source: `version.h`); license page from `LICENSE`. |
| Existing install detection | Fixed AppId; previous version read from the uninstall key, shown on the Welcome page and Ready memo; previous folder and tasks reused. |
| Close running app | `PrepareToInstall` posts WM_CLOSE to `DynamicIslandHostWindow` (works for every version) and waits for the process (15 s); Restart Manager as fallback; clear error if it cannot close. |
| Preserve settings | Installer never touches `%LOCALAPPDATA%\DynamicIslandForWindows`. |
| Start with Windows | Optional task on **fresh installs only**, writing the same HKCU Run value as `StartupManager`; on upgrade the user's current choice is left alone. |
| Downgrade | Asks for confirmation; refused in silent mode. |
| Uninstall | Closes the app, removes files, shortcuts, uninstall key and any Run/StartupApproved value pointing into the install folder; asks (default **No**) before deleting user data; never deletes it in silent mode. |
| Signing hook | `/DSign` + `/Ssigntool=...` enables `SignTool` and a signed uninstaller (Stage 7). |

Verified 2026-12-10 with `scripts\test-installer.ps1` on this PC (real per-user install): **33 passed, 0 failed**. Covered: fresh install while an old copy runs (closed), files/shortcuts/uninstall key/startup value, "Administrative install mode: No", silent upgrade 1.4.0→1.4.1 with relaunch (old copy closed, exactly one new process, previous version detected, no duplicate shortcuts, startup value unchanged), silent downgrade refused, silent uninstall (app closed, files/shortcuts/keys/startup removed, settings kept), reinstall without startup. `settings.ini` and `runtime.ini` fingerprints were identical before and after every step.

Not verified (needs clicking through the wizard): Welcome-page upgrade text, license page, post-install checkbox, the "delete your settings and data?" prompt, the "could not close" error page, and installing to a non-default folder. Setup and uninstaller are unsigned (Stage 7).

Test harness note: PowerShell 5.1 `Start-Process -Wait` also waits for child processes, so it hangs on a setup that relaunches the app; the test script waits on the setup process only.

## 12. Stage 4 status (update engine)

New files: `semver.*` (SemVer 2.0 precedence), `json_lite.*` (strict JSON, depth/size limits), `crypto_util.*` (SHA-256 via CNG, Authenticode via WinVerifyTrust), `http_client.*` (WinHTTP, HTTPS only, TLS 1.2+, no HTTPS→HTTP redirects, timeouts 10/10/15/30 s, size caps, Range resume, cross-thread abort), `UpdateManager.*` (manifest validation, version decision, download, verify-and-launch), `update_ui.*` (scheduler, tray balloon, dialog), `ui_util.h` (shared dialog helpers). Settings > System gains an Updates section; tray menu gains "Check for updates...".

**Manifest** (`release-manifest.json`, an asset on each GitHub Release):
`version` (SemVer), `channel` (stable|beta), `release_date` (YYYY-MM-DD), `download_url` (https; github.com or *.githubusercontent.com, or the host of a configured `Updates.ManifestUrl`), `sha256` (64 hex); optional `minimum_supported_version`, `release_notes_url` (https), `notes` (≤4000 chars), `size` (bytes). Anything else malformed → rejected.

**Where it looks:** stable → `https://github.com/<repo>/releases/latest/download/release-manifest.json`; beta → newest non-draft release (pre-releases included) from the GitHub API that has the manifest asset. `<repo>` = `DI_UPDATE_REPO` in `version.h`, **currently empty, so update checks are disabled in this build** until the repository is decided.

**Rules:** stable never takes a beta (even one mislabelled as stable); beta users also get newer stable releases; "Skip this version" is per version and ignored by a manual check; `minimum_supported_version` above the current version → "manual update needed" (opens the release page, never auto-installs).

**Safety:** downloads go to `%LOCALAPPDATA%\DynamicIslandForWindows\updates\<name>.partial`; size and SHA-256 are checked before the file is renamed; a mismatch deletes it. Before launch the file is re-hashed through a handle that denies writers (verified: another writer gets a sharing violation during launch), and the Authenticode policy is applied: a broken signature is always rejected; if this app is signed, the installer must be signed by the same signer; an unsigned build relies on the HTTPS manifest's SHA-256. Installer runs with `/SILENT /SP- /SUPPRESSMSGBOXES /NORESTART /RELAUNCH /LOG=…`. Nothing runs on the island's render thread; checks and downloads run on worker threads that are aborted and joined at exit.

**Loop prevention:** first automatic check 90 s after start, then a 30-minute timer that only checks if ≥24 h since the last successful check and ≥6 h since the last attempt; "Remind me later" silences the notification for 72 h; a verified download is reused instead of fetched again; one check at a time.

Verified 2026-12-10:
- `build.bat release test`: **217 passed, 0 failed** (+116 new): SemVer ordering incl. the spec's pre-release chain; JSON escapes/surrogates/rejections/depth; manifest rejections (http, foreign host, `github.com.evil.com`, userinfo, non-443 port, bad sha/date/channel/size/notes URL, oversize); every version decision above; check flow for stable, beta (skips drafts), 404, bad JSON, not configured, http override, self-hosted override; download interrupted → partial kept → resumed with `Range` → verified; server ignoring Range → clean restart; tampered bytes → deleted, never returned; oversize → refused; cancel; reuse without re-download; cleanup of old downloads; verify-and-launch (args, write lock during launch, tampered file deleted and not launched); real Authenticode on a signed binary and a tampered copy (Invalid); policy matrix; CNG SHA-256 test vector.
- **End-to-end hand-off** (`unit_tests --handoff`, fake transport serving the real 1.4.1 test installer): download → SHA-256 → launch → installer closed the running 1.4.0 (logged "Closing running Dynamic Island (pid …)"), upgraded, relaunched; 4.8 s total; settings files byte-identical.
- **Dialog** (debug build, `--debug-update-manifest=`): layout correct at 150 %; Update now → progress → network error shown with Retry; "Remind me later" closes and sets the 72 h reminder; empty `.partial` only.

Not verified: real downloads from GitHub. DNS on this PC timed out during testing (`Resolve-DnsName github.com` timeout; TCP to 1.1.1.1:443 fine), so `unit_tests --network` and the GitHub→CDN redirect download could not run. Re-run when DNS works: `build\release\unit_tests.exe --network`. Also unverified: the tray balloon and its click (needs a configured repo), a signed-to-signed update (needs a certificate, Stage 7).

## 13. Stage 2 items still unverified

Still unverified: tray double-click, Explorer-restart tray recovery (would restart the user's Explorer), clicking the Widgets-tab buttons interactively, Start-with-Windows via the UI followed by a real sign-in, import/export through the file dialogs (logic covered by unit tests).
