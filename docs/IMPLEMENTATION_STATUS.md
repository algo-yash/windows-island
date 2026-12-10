# Implementation Status

Tracks the master plan ("Complete Product Transformation") milestone by milestone.
Status values: **Done** (built and tested), **Partial** (some parts built and tested, others listed as remaining), **Not started**.
Anything not tested is listed under *Unverified*. Last updated: 2026-12-10 (after M6).

## Milestone overview

| # | Milestone | Status |
| --- | --- | --- |
| 0 | Repository audit | Done: `docs/PHASE4_AUDIT.md` §1–§8 (repo, lifecycle, settings, risks) and §M0 below (state model) |
| 1 | Activity architecture | Partial: engine done and integrated (see M1 report); per-activity renderers come in M2 |
| 2 | UI and animation redesign | Not started |
| 3 | New integrations | Not started |
| 4 | Plugin ecosystem / Live Activities API | Partial: Live Activities API done (see M4 report); plugin manifests/permissions UI remaining |
| 5 | Performance and reliability | Not started (some groundwork: event-driven volume was already upstream) |
| 6 | Product distribution | Done locally (see M6 report); publishing needs the user's GitHub repo / certificate |
| 7 | Final release validation | Not started |

## M0 — State-model audit (verified in source)

- `enum class IslandKind` (island.cpp ~1041): Idle, Media, Progress, Clipboard, Notification, Volume, Brightness, BatteryLow, CapsLock, Device, Bluetooth, Timer, DoNotDisturb, Split, Lookup, SongId.
- Each event source writes a snapshot in `SharedState` (`g_state`, guarded by `g_stateMutex`) with an `active` flag and usually an `expiresAt`.
- `ChooseActivities()` (island.cpp ~22535) builds the visible list with a fixed `if` chain. **The order of the `if`s is the priority.** Element 0 is the primary pill; element 1 becomes the secondary pill of a split layout. It is called from the render thread (on a snapshot) and from the window procedure (on `g_state`).
- Persistent sources (media, progress, timer) stay in the list underneath transient ones, so transient alerts already "return" to the previous activity. What is missing: configurable priorities, tie-breaking, a lifecycle record (created/updated), a generic dismiss/suspend, and a way for external activities to enter.
- Rendering: `class Renderer` (~13118 to ~22800) draws per-kind layouts. The expanded state is a tabbed dashboard (Media/Calendar/Weather/Hardware/File Tray/custom widgets), not activity-specific.
- Threads: render, media, audio, weather, lyrics, keyboard hook, mouse hook, notifications, Bluetooth, plus detached workers.

## M1 report — Activity architecture

**Implemented**
- `Core/ActivityManager.{h,cpp}`: activity records (id, type, priority, created/updated, expiry, transient/persistent lifetime, origin, revision, suspended), configurable priorities (defaults + overrides), `Sync()` for built-in sources, `Post/Update/Complete/Cancel` for external activities, `Dismiss` (one occurrence; resurfaces on a new event; never for persistent work), `Suspend/Resume`, deterministic ranking (priority → most recently updated → id), bounded capacity (64; evicts the least important transient, never persistent work), single internal mutex.
- `island.cpp`: `ChooseActivities()` now only declares which sources are live (conditions unchanged) and lets the engine order them. Built-in table `kBuiltInActivities` with defaults that reproduce the old order. `LoadSettings()` applies `Activities.Priority.<Name>` overrides live. Middle-click can dismiss the front transient alert (`Gestures.MiddleClick=dismiss`); default stays "mute" (existing behaviour).

**New settings:** `Activities.Priority.{Lookup,SongId,Clipboard,CapsLock,Device,Bluetooth,DoNotDisturb,Volume,Brightness,Notification,Battery,Progress,Timer,Media}` (integer, lower = first; defaults 10…140 in that order) and `Gestures.MiddleClick` (`mute` | `dismiss`).

**Tests** (`build.bat test`): 251 passed, 0 failed. They cover the M1 scenario from the plan (music + download, a Bluetooth event and a notification take over, then the view returns to music and download), overrides, expiry, dismiss/resurface, suspend, the posted lifecycle, collision protection, capacity/eviction, ties, 20k-iteration two-thread stress, and **exhaustive equivalence**: all 16,383 non-empty subsets rank in the historical order.

**Runtime:** new build ran 20 s on this PC: responsive, 0.9 % CPU idle, 69 MB working set, no engine errors in the log. Installed via the installer (upgrade path) and running.

**Unverified:** middle-click dismiss at runtime (option off by default); priority overrides at runtime (logic unit-tested, settings parsing not exercised live).

**Not done (moved to M2):** per-activity compact/expanded renderers (`IActivity::RenderCompact/Expanded`); posted activities are ranked by the engine but not drawn yet (island.cpp filters to `Origin::Source`).

## M4 report — Live Activities API (first part of the plugin ecosystem)

**Implemented**
- `Core/LiveActivityProtocol.*`: JSON protocol (`create`/`update`/`complete`/`cancel`/`ping`), strict validation (unknown fields rejected, lengths, UTF-8, ranges), P0–P6 priority levels mapped onto the engine scale, 16-activity limit, namespaced ids (cannot touch built-ins).
- `Core/LiveActivityServer.*`: per-session named pipe with an explicit DACL (current user + SYSTEM), `PIPE_REJECT_REMOTE_CLIENTS`, message mode, 8 KB messages, 20 req/s, 60 s idle timeout, one client at a time, same instance reused (the name is never released while running), overlapped I/O with prompt stop, 1 s tick to redraw expiry.
- Island: `IslandKind::Live` pill (title · subtitle · percent, progress ring, width from text, ellipsis trimming); one slot shows the most important external activity.
- Off by default (`LiveActivities.Enabled`), toggled live from Settings > System > Integrations.
- Samples: `samples/live-activities/send-activity.ps1`, `build_progress.py`; docs: `docs/LIVE_ACTIVITIES.md`.

**Tests:** 316 passed (+48): protocol validation and lifecycle, limit, namespacing; real pipe: ping/create/complete, bad request, oversized message, busy second client, rate limit, instance reuse, stop within 3 s with a client connected.
**End-to-end on this PC:** both samples against the running app; Python sample ran a 10-step build in 5.2 s; typo field rejected with a clear error; pill rendered. A first capture showed clipped text ("…xporting video") — fixed by sizing the pill from its text and adding ellipsis trimming; recapture showed the full text. Captures deleted.

**Unverified / limits:** access from another user account (DACL) not tested (needs a second account); external activities have no expanded card yet; the plugin manifest / per-plugin permission UI from the plan is not built (any app running as you can post when the API is on).

## M6 report — Product distribution

| Item | Status | Evidence |
| --- | --- | --- |
| Installer (`installer/DynamicIsland.iss`) | Done | 33/33 end-to-end checks (`scripts/test-installer.ps1`): fresh install, upgrade while running, downgrade refused, uninstall, reinstall |
| Startup manager (`StartupManager.*`) | Done | unit tests incl. Task-Manager-disabled and stale-path repair |
| Updater (`UpdateManager.*`, `update_ui.*`) | Done; live GitHub path unverified | 116 tests; real hand-off upgrade 1.4.0→1.4.1 in 4.8 s; dialog checked visually. DNS was down for the live test |
| Settings backup (`SettingsBackup.*`) | Done | round-trip, rejection, auto-backup tests |
| Diagnostics (`Diagnostics/*`) | Done | logger/rotation/redaction/export tests; crash handler verified with a forced crash (log line + 54 KB minidump) |
| CI/CD (`.github/workflows/build-release.yml`) | Written, **not run on GitHub** | YAML parses; every release step was dry-run locally (build with repo injected → installer → assets → manifest validated by the app's parser → winget manifests) |
| Code signing (`scripts/sign.ps1`) | Wired, **not exercised** | no certificate available; unsigned path verified (reports "NOT signed", release notes say so) |
| winget (`scripts/make-winget.ps1`) | Generated + validated | `winget validate`: "Manifest validation succeeded" (example values); not submitted |
| Docs | Done | README, INSTALLATION, UPDATING, TROUBLESHOOTING, PRIVACY, SECURITY, CONTRIBUTING, docs/RELEASING, CHANGELOG (Unreleased) |
| Beta versions | Done | `DI_VERSION_PRERELEASE` from the tag so a beta build compares correctly against later betas |

Bugs found and fixed during M6: release notes were garbled (PowerShell 5.1 read UTF-8 as ANSI); manifest validation could be passed by an old test binary (now requires explicit "valid:" output); `FileUtil::ReadAll` could not read the open log; private data in 7 log lines.

## Decisions taken without asking (per the user's instruction to proceed autonomously)

| Decision | Reason |
| --- | --- |
| Keep C++20 (`/std:c++20`) | The existing code needs it (audit §2.7). |
| `dynamic-island-for-windows.wh.cpp` is never modified | It *is* the Windhawk build; all new work is in standalone files or `island.cpp`. |
| Default activity priorities reproduce today's order exactly | "Preserve existing behaviour." The master plan's P0–P6 bands are supported and configurable (`Activities.Priority.<Kind>`); changing the defaults is a product decision for a later release. |
| Update repository comes from CI (`github.repository`) | No repository was named; release builds get `DI_UPDATE_REPO` from the workflow, and local builds have updates disabled. |
| Local git repository with commits per milestone; nothing pushed | Rollback safety; publishing needs the user's GitHub account. |

## Next steps (in order)

1. **M2 — per-activity expanded cards.** Today the expanded island is the tabbed dashboard. Add an `IslandKind`-keyed expanded layout table in `Renderer` (start with Live, Timer, Progress, Notification), keeping the dashboard for Media/Idle. Then morph geometry (width/height/radius) through the existing `SpringValue` with the plan's timings (expand 300 ms, collapse 220 ms). Verify with captures of the pill region only.
2. **M2 — multi-activity:** render `kinds[1..2]` as small indicators (split layout exists for `kinds[1]` only); scroll switches the front activity via `ActivityEngine().Suspend/Resume` or a "focus" override.
3. **M3 — Network Island** (`NotifyAddrChange`/`GetIfTable2`, INetworkListManager events, VPN = adapters of type PPP/tunnel), then **Audio device switching** (`IMMDeviceEnumerator` exists in island.cpp for volume; add default-endpoint switching via the documented `IPolicyConfig`-free path: open Sound settings — the undocumented COM is not used), then **multiple timers/stopwatch** persisted in runtime.ini.
4. **M4 — plugin manifests:** `%LOCALAPPDATA%\DynamicIslandForWindows\plugins\*.json` (name, exe, permissions), per-plugin allow list checked against `GetNamedPipeClientProcessId` → image path; Settings list to enable/disable.
5. **M5 —** measure render-loop allocations (ChooseActivities now allocates per frame: small, but cache `live` vectors), FFT pause when the spectrum is hidden, display-change tests.
6. **M7 —** run `scripts/test-installer.ps1`, `unit_tests --network` (needs DNS), a tag build on GitHub, then the checklist in this file.

## Needs the user (cannot be done from here)

- A GitHub repository to push to and publish Releases from (CI is prepared to use whatever repository it runs in).
- A code-signing certificate (signing is wired but optional).
- Submitting the winget manifest PR (manifests are generated, not submitted).
- Working DNS on this PC to run `unit_tests --network` (timed out on 2026-12-10).
