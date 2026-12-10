# Dynamic Island for Windows

**A contextual activity layer for your desktop.**

[![Build](https://github.com/algo-yash/windows-island/actions/workflows/build-release.yml/badge.svg)](https://github.com/algo-yash/windows-island/actions/workflows/build-release.yml)
[![Latest release](https://img.shields.io/github/v/release/algo-yash/windows-island)](https://github.com/algo-yash/windows-island/releases/latest)
![Windows 10/11 x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D6)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

A small floating island at the top of your screen that shows what is happening on your PC — music with live lyrics, timers, downloads, device and battery alerts, notifications, volume and brightness — and expands into a richer card when you hover or click it. It stays out of the way in full-screen apps and costs almost no CPU while idle.

Inspired by the iPhone's Dynamic Island. Not affiliated with, endorsed by, or connected to Apple Inc.

<p align="center">
  <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/desktop.png" alt="Dynamic Island on the Windows desktop" width="860"/>
</p>

| Media | Calendar | Weather | Game overlay | Idle |
| :---: | :---: | :---: | :---: | :---: |
| <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/media-v2.png" width="170"/> | <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/calendar.png" width="170"/> | <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/weather-v2.png" width="170"/> | <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/gamebar-v2.png" width="170"/> | <img src="https://raw.githubusercontent.com/devcode90/Dynamic-Island-for-Windows/9fdd6610ff4e48928ecde99362a87f1d43afefbe/previews/idle-v2.png" width="170"/> |

## Install

1. Download **[DynamicIsland-Setup-x64.exe](https://github.com/algo-yash/windows-island/releases/latest/download/DynamicIsland-Setup-x64.exe)** (latest release).
2. Run it. No administrator rights are needed.
3. If Windows shows *"Windows protected your PC"*, click **More info → Run anyway**. The installer is not code-signed yet; you can check it against `SHA256SUMS.txt` on the release page.

The island appears straight away and starts by itself every time you sign in to Windows.

All files on the [Releases page](https://github.com/algo-yash/windows-island/releases):

- `DynamicIsland-Setup-x64.exe` — installer (recommended; no administrator rights needed, updates itself).
- `DynamicIsland-Portable-x64.zip` — run without installing.
- `SHA256SUMS.txt` — checksums to verify your download.

Run the installer and the island appears straight away. It then starts by itself every time you sign in to Windows; untick *Start Dynamic Island when I sign in* in Setup, or use *Settings → System → Startup*, to turn that off. See [INSTALLATION.md](INSTALLATION.md) for details.

## Build from source

Needs Visual Studio 2022 Build Tools (C++ workload, Windows SDK) and, for the installer, Inno Setup 6.

```
build.bat release test
powershell -ExecutionPolicy Bypass -File scripts\build-installer.ps1
```

The installer lands in `build\installer\`. See [BUILD.md](BUILD.md). Releases are built by GitHub Actions when a `v<version>` tag is pushed ([docs/RELEASING.md](docs/RELEASING.md)).

## Requirements

- Windows 10 version 1809 or later, or Windows 11, **x64**. (ARM64 is not built yet.)
- For blur/acrylic: Windows *Transparency effects* on and Battery saver off.
- For notifications on the island: *Settings → Privacy & security → Notifications → Let apps access your notifications*.

Tested on Windows 11 24H2 at 150 % scaling; other versions follow from the APIs used and are not yet individually tested.

## Features

- **Media** — album art, title/artist/album, progress, playback controls, audio spectrum, multiple players with source switching, live synchronized lyrics (LRCLIB) with a local cache.
- **Song recognition** — identify the song playing on your PC (`Ctrl+Alt+R`).
- **Quick Lookup** — definitions and summaries from Wiktionary/Wikipedia (`Ctrl+Alt+Space`, off by default).
- **Activity engine** — alerts take over temporarily and the island returns to what you were doing; the order is configurable (`Activities.Priority.*`).
- **System alerts** — volume and brightness flyouts, battery, Caps/Num Lock, USB, Bluetooth (with battery level), Do Not Disturb, download progress, notifications, clipboard preview.
- **Privacy dots** — orange for microphone, green for camera.
- **Dashboards** — scroll between calendar, weather (wttr.in), hardware monitor, File Tray and custom widgets.
- **Productivity** — focus timer, File Tray (park files on the island).
- **Game overlay** — FPS, CPU, GPU, RAM, disk.
- **Look** — pill, notch or Windows 11 style; 8 themes plus custom colours; real blur/acrylic; 12 languages; per-monitor DPI aware.
- **Product** — installer, Start with Windows, secure automatic updates (stable/beta), settings backup/restore, local diagnostics.

## Using it

- Hover (or click) the island to expand it; scroll to switch views; right-click for the menu.
- Tray icon: right-click for Show/Hide, **Settings…**, **Check for updates…**, Exit; double-click for Settings.
- `Ctrl+Alt+D` hides/shows the island.
- All options: **Settings** (9 tabs). Every key is documented in [settings.ini.example](settings.ini.example).

## Documentation

| | |
| --- | --- |
| [INSTALLATION.md](INSTALLATION.md) | Install, portable use, uninstall |
| [UPDATING.md](UPDATING.md) | How updates work, channels, verification |
| [TROUBLESHOOTING.md](TROUBLESHOOTING.md) | Common problems and diagnostics |
| [PRIVACY.md](PRIVACY.md) | What is stored, what goes over the network |
| [SECURITY.md](SECURITY.md) | Reporting vulnerabilities, update security |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Building, testing, code layout |
| [BUILD.md](BUILD.md) | Build and installer commands |
| [docs/RELEASING.md](docs/RELEASING.md) | Publishing a release |
| [docs/IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md) | Roadmap and what is done |
| [CHANGELOG.md](CHANGELOG.md) | Version history |

The original Windhawk mod and its README live on: [dynamic-island-for-windows.wh.cpp](dynamic-island-for-windows.wh.cpp), [docs/WINDHAWK_MOD_README.md](docs/WINDHAWK_MOD_README.md).

## Credits

Dynamic Island for Windows was created as a Windhawk mod by **Himanshu ([devcode90](https://github.com/devcode90))**, with major contributions from
[Sarthak Singh](https://github.com/sarthakaksh), [ciizerr](https://github.com/ciizerr), [ChrisSch-dev](https://github.com/ChrisSch-dev),
[thevioletto](https://github.com/thevioletto), [David Ravelo](https://github.com/DavidRaveloU) and [Retr0dev-jpg](https://github.com/Retr0dev-jpg)
(details in [docs/WINDHAWK_MOD_README.md](docs/WINDHAWK_MOD_README.md)). This repository packages it as a standalone Windows application.

MIT License — see [LICENSE](LICENSE).
