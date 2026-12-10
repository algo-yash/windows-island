# Privacy

Dynamic Island for Windows has **no telemetry, no analytics and no accounts**. It never uploads logs, crash reports, settings, clipboard contents or notifications.

## Data that stays on your PC

| Data | Where | Notes |
| --- | --- | --- |
| Settings | `%LOCALAPPDATA%\DynamicIslandForWindows\settings.ini`, `runtime.ini` | Includes your weather city and custom widget text if you set them. |
| Settings backups | `…\backups\` | Last 10 automatic copies. |
| File Tray list | `…\filetray\` | File paths only; files are never copied (except items dropped from apps that provide no file). |
| Lyrics cache | `…\lyrics\` | Size limit configurable (default 25 MB). |
| Logs | `…\Logs\` | No clipboard text, notification text, track titles, device names or city; profile path redacted. |
| Crash reports | `…\Logs\crash-*.dmp` | Optional (on by default), thread stacks and module list only, last 5 kept. |
| Clipboard preview | memory only | Shown briefly; never written to disk or logs. |
| Quick Lookup history | memory only | Lost on exit. |

## Network connections

All HTTPS. Each one only happens when its feature is enabled and in use:

| Feature | Service | What is sent |
| --- | --- | --- |
| Weather | wttr.in | Your configured city (or none, then wttr.in uses your IP's location). |
| Lyrics | lrclib.net | Title, artist, album and duration of the playing track. |
| Song recognition | Shazam (amp.shazam.com) | An audio *fingerprint* (not audio) of ~8 s you asked to identify. |
| Quick Lookup | en.wiktionary.org, en.wikipedia.org, api.dictionaryapi.dev | The word or phrase you submit with Enter. |
| Update check | github.com / api.github.com / GitHub's CDN | A normal HTTPS request with the app's version in the User-Agent. |

Turn any of these off in Settings (Modules, Updates).

## Permissions Windows may ask for

- **Notifications access** — to show notifications on the island. The content is displayed, not stored or logged.
- **Microphone** — only for song recognition in *Microphone* mode, only while identifying.

The camera/microphone dots read Windows' own privacy records; they do not access your camera or microphone.

## Diagnostics export

*Export diagnostics…* creates a ZIP on your PC containing a system report and logs. It asks separately before including your settings file or crash reports. You decide whether to share it.
