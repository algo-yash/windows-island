# Updating

## Automatic checks

With *Settings → System → Check for updates automatically* on (default), the app checks GitHub Releases about 90 seconds after it starts and then at most once a day. When an update exists you get a tray notification; click it to see the version, release date and notes, then choose:

- **Update now** — downloads, verifies, and installs. The island closes and restarts by itself; settings are kept.
- **Remind me later** — no reminder for 3 days.
- **Skip this version** — never offered again (a newer version will be).

Nothing is downloaded or installed without you choosing **Update now**. *Check for updates…* in the tray menu or in Settings checks immediately.

## Channels

- **Stable** (default) — normal releases.
- **Beta** — also offers pre-releases (`1.6.0-beta.1`). Beta users also receive newer stable releases. A stable installation never installs a beta.

## How an update is verified

1. The release manifest (`release-manifest.json`) is fetched over HTTPS from GitHub and strictly validated (version format, HTTPS-only download link on GitHub, 64-character SHA-256, sizes, dates).
2. The installer is downloaded over HTTPS to `%LOCALAPPDATA%\DynamicIslandForWindows\updates\`. Interrupted downloads resume.
3. Its size and **SHA-256** must match the manifest; otherwise it is deleted.
4. Just before running, it is hashed again while locked against changes, and its **digital signature** is checked: a broken signature is always rejected; once releases are signed, the installer must be signed by the same publisher as the running app.
5. The installer runs with a progress window, closes the island, upgrades it and restarts it.

If a release says *"minimum supported version"* higher than yours, the app does not install it automatically and opens the release page instead.

## Manual update

Download the new `DynamicIsland-Setup-x64.exe` and run it over the existing installation. Your settings stay.

## Turning updates off

Untick *Check for updates automatically*. Builds made locally from source (without CI) have update checks disabled and say so in Settings.

## Rollback

Download the older installer from the Releases page and run it; Setup will ask before installing an older version. Settings saved by a newer version are kept; if they cause problems, *Settings → System → Import settings…* can restore an automatic backup from `…\DynamicIslandForWindows\backups\`.
