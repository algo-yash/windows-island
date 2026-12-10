# Prompt for ChatGPT — Dynamic Island for Windows: feature review & suggestions

You are a senior Windows desktop/UX engineer and product designer. I'm working on **"Dynamic Island for Windows"**, an open-source (MIT) C++ desktop overlay inspired by Apple's iPhone Dynamic Island. Below is a full description of what it already does and how it works. Please read it and give me suggestions (see "What I want from you" at the end).

---

## 1. What it is

- A small always-on-top floating "pill" near the top center of the screen (position configurable). It **collapses** into a tiny pill and **expands** (on hover or click) into a larger card/dashboard.
- It reacts live to system events: media playback, notifications, volume, battery, USB, Bluetooth, clipboard, Caps Lock, camera/mic use, downloads/progress, Do Not Disturb, and more.
- Originally a **Windhawk mod** (single ~26k-line C++ file, `dynamic-island-for-windows.wh.cpp`, v1.4.0). I've made a **standalone port** (`dynamic-island.exe`) that doesn't need Windhawk:
  - `island.cpp` — mod source with the Windhawk launcher stripped.
  - `wh_shim.h/.cpp` — replaces Windhawk's `Wh_*` API (settings/logging/storage) with a local INI store at `%LOCALAPPDATA%\DynamicIslandForWindows\settings.ini`.
  - `standalone_main.cpp` — `WinMain`, single-instance mutex, tray icon (Show/Hide, Settings…, Exit).
  - `settings_dialog.cpp` — native Win32 settings dialog with 7 tabs.
  - `build.bat` — finds MSVC Build Tools, compiles with Windows SDK + C++/WinRT.

## 2. Tech stack / architecture

- **Language:** C++17, Win32, C++/WinRT. No framework (no Electron/WPF).
- **Rendering:** Direct2D + DirectWrite on a dedicated render thread, layered/topmost window. Spring-physics animations (`SpringValue`), frame rate matched to the monitor (60–500 Hz, "auto"), near-zero CPU when idle or hidden.
- **Backdrop:** real DWM blur / acrylic via `SetWindowCompositionAttribute` (AccentPolicy), with fill-opacity and tint controls.
- **Threads:** render, media, audio (spectrum), weather, lyrics, keyboard hook, mouse hook, notifications, Bluetooth, plus short-lived worker threads (lookup, song ID, app icon search). Shared state lives in a `SharedState` struct of snapshots (MediaSnapshot, BatterySnapshot, VolumeSnapshot, NotificationSnapshot, etc.).
- **State model:** an `IslandKind` enum decides what the pill shows: `Idle, Media, Progress, Clipboard, Notification, Volume, Brightness, BatteryLow, CapsLock, Device, Bluetooth, Timer, DoNotDisturb, Split, Lookup, SongId`. Transient events temporarily take over and then fall back to Media/Idle; "Split" shows two activities at once.
- **System data sources:**
  - Media: `GlobalSystemMediaTransportControlsSessionManager` (SMTC) — title, artist, album, art, position, play/pause/next/prev, multi-source switching.
  - Audio spectrum: WASAPI loopback capture + FFT analyzer.
  - Volume: `IAudioEndpointVolumeCallback` + `IMMNotificationClient` (event-driven, follows default device changes).
  - Notifications: WinRT `UserNotificationListener` (needs Windows "Let apps access your notifications"); filters out terminal/console toast spam.
  - Do Not Disturb: undocumented WNF subscription (`QuietHoursActiveProfileChanged`).
  - Camera/Mic privacy dots: polls registry `CapabilityAccessManager\ConsentStore` (LastUsedTimeStart/Stop).
  - USB: `WM_DEVICECHANGE`. Bluetooth: device watcher + battery via `PKEY_Bluetooth_Battery` / BLE GATT.
  - Clipboard: `AddClipboardFormatListener` (text preview + image thumbnails).
  - Hardware monitor / game overlay: PDH counters (CPU, GPU engine utilization, RAM, disk, network up/down) + FPS.
  - Weather: wttr.in over WinHTTP. Lyrics: LRCLIB (with local disk cache, size-limited). Quick Lookup: Wiktionary + Wikipedia, dictionaryapi.dev fallback. Song recognition: Shazam-style signature generated locally from 8 s of loopback or mic audio (16 kHz mono), no API key.
  - Hotkeys: `RegisterHotKey`; fullscreen detection for auto-hide.

## 3. Feature list

### Media
- Collapsed pill: album art (optional spin), title marquee, mini spectrum, optional clock on the left, optional single-line live lyrics scrolling across the pill.
- Expanded: big art, title/artist/album, progress bar (Slim / Wavy / Squiggle / Bar), spectrum visualizer (Classic Bars / Pulse Orb / Plasma Thread / Peak Matrix LED), play/pause/next/prev, optional track-change animations (cover flip, text swap).
- Album-art-based dynamic accent color / tint and accent "bloom".
- Cross-source switching between multiple playing apps (Spotify, browsers…), right-click "Media source" menu with Auto mode.
- Media auto-expand on track change, with a blocklist of apps/sites (e.g. stop short-form video feeds popping it open).

### Lyrics
- Synced lyrics from LRCLIB; inline on collapsed pill or dedicated Lyrics tab; karaoke mode with per-letter glow; neighbor lines option.
- Sync offset in ms, with a **separate offset profile for Bluetooth output** (auto-detected) and right-click nudges (±10/50/250 ms).
- Disk cache (0/10/25/100 MB).

### Song recognition ("Shazam")
- Hotkey `Ctrl+Alt+R` or right-click; listens to system audio (or mic) for N seconds, shows title, artist, cover.

### Quick Lookup
- `Ctrl+Alt+Space` opens a search box in the island; suggests clipboard text and recent lookups; Enter searches dictionary/Wikipedia; Up/Down/Esc navigation. Nothing sent until Enter.

### Dashboards (mouse-wheel scroll between tabs when expanded)
- Media (or idle clock when nothing plays), Lyrics, Calendar (month grid, locale-aware first day of week), Weather (temp, feels-like, wind, humidity), Hardware Monitor (CPU/RAM/GPU/disk/network, bars amber >75 %, red >90 %), File Tray.
- Idle view: big clock + date, battery, pagination dots; hover clock expand.
- Custom widgets: `text|title|body` and `shortcut|label|target` entries.

### System alerts / flyouts
- Volume and brightness slider flyouts (spring-animated, replace the Windows OSD feel).
- Caps Lock / Num Lock alerts.
- Battery: plug/unplug animation, low battery warning.
- USB device connect/disconnect.
- Bluetooth connect/disconnect card with device category icon + battery %.
- Notifications preview (respects DnD), DnD toggle status alert.
- Clipboard: text preview, image thumbnail.
- Progress (e.g. downloads) with optional countdown bar.
- Privacy dots: orange = mic, green = camera (colors configurable).

### Productivity
- Focus timer from right-click: 25 min focus, 50 min focus, 5 min break, pause/resume/stop.
- File Tray: drag files onto the island to park them (references only, persisted across restarts, max items configurable), click to open, drag out, paste from clipboard, clear.

### Game overlay
- FPS / CPU / GPU / RAM / disk, each toggleable; compact strip mode that fits the taskbar; pinnable from menu.

### Visibility & behavior
- Expand on hover or click; pin expanded; dismiss.
- Hide/unhide hotkey `Ctrl+Alt+D` (near-zero CPU while hidden); unhide on hover.
- Auto-hide when idle (N seconds) and in fullscreen apps/games/videos.
- Multi-monitor: primary / specific monitor / follow.
- Positions: top/bottom × left/center/right, X/Y offsets, separate Y offset for expanded state.

### Appearance
- Shapes: iPhone Pill, macOS Notch (merged with screen edge), Windows 11 Flyout; Strip mode.
- 8 themes: Obsidian, Graphite, Slate, Nord, Evergreen, Espresso, Plum, Porcelain (light) + custom palette (hex with alpha).
- Opacity, tint intensity, material depth shading, specular glass edge, drop shadow, accent bloom 0–200 %, contour border modes.
- Backdrop: none / blur / acrylic.
- Size scale, auto DPI scale, text scale 70–160 %, custom font family with fallbacks.
- Animation style (Smooth / Default / Bouncy / Snappy) and speed (very slow → ultra fast).
- 12 UI languages (auto-follows Windows): en, fr, es, de, pt, it, ru, tr, hi, zh, ja, ko.
- Clock: 12/24 h, seconds, date-first, custom date pattern (CJK supported).

### Right-click menu
Show/Hide, Dismiss, Identify song, Focus Timer ▸, Media source ▸, File Tray ▸, Pin expanded, Show/Hide game overlay, Shape style ▸ (+ Strip mode), Expand on Hover/Click, collapsed lyrics toggle, lyrics cache clear, Lyrics sync ▸, Transparency ▸ (100/85/70/55 %/theme), Theme ▸, Open settings.

### Configuration
- ~110 INI keys across sections: Appearance, Behavior, Animations, Themes, Indicators, Modules, Shortcuts. Native 7-tab settings dialog from the tray icon.

## 4. Known constraints
- Windows 10 1803+ for blur/acrylic; needs "Transparency effects" on and Battery Saver off.
- Notifications need the OS privacy permission.
- Some right-click menu choices are session-only (theme/shape/pin reset on restart).
- The codebase is essentially one ~26k-line C++ file (hard to maintain/test).
- DnD detection relies on an undocumented WNF state name.

---

## What I want from you

1. **New feature ideas** that fit a Dynamic-Island-style overlay on Windows (think: what iOS/macOS Dynamic Island, notch apps like NotchNook/Alcove/boring.notch, and Android islands do that this doesn't). Rank by usefulness vs. effort, and say which Windows APIs would power each one.
2. **UX improvements** to existing features (interactions, gestures, priority/stacking of multiple simultaneous activities, discoverability, onboarding, accessibility, multi-monitor).
3. **Integrations** worth adding (e.g. calendar events/Outlook, timers/alarms, phone link, Discord/Teams calls, screen recording indicator, network/VPN status, AI assistant, system tray apps, download managers, Pomodoro stats).
4. **Performance & reliability** risks in the architecture above and how to fix them (threading, polling vs events, GPU/CPU usage, fullscreen detection, startup).
5. **Code architecture** advice for splitting the 26k-line single file into modules / a plugin system without breaking the Windhawk version.
6. **Distribution** ideas for the standalone build (installer, auto-update, startup on login, Microsoft Store/winget, code signing, settings UI modernization).
7. Anything that would make it feel **more "Apple-polished"** (animation timing, morphing shapes, haptics-like feedback, sound).

Please be concrete: for each suggestion give a short description, why it's valuable, rough implementation approach on Windows (APIs/libraries), and difficulty (Easy/Medium/Hard).
