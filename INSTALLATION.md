# Installation

## Installer (recommended)

1. Download `DynamicIsland-Setup-x64.exe` from the Releases page.
2. Optional: verify it. In PowerShell: `Get-FileHash .\DynamicIsland-Setup-x64.exe` and compare with `SHA256SUMS.txt` from the same release.
3. Run it. No administrator prompt appears: it installs for your user only, by default into
   `%LOCALAPPDATA%\Programs\Dynamic Island for Windows`. You can choose another folder.
4. Options: *Start Dynamic Island when I sign in* (ticked by default), *desktop shortcut*, *launch now*.

With the startup option on, Windows starts the island each time you sign in (Windows apps cannot start before sign-in). It is a per-user `Run` entry, so it appears in *Task Manager → Startup apps* and *Settings → Apps → Startup*, where you can switch it off; *Settings → System → Startup* in the app does the same and can add a delay after sign-in.

If the release is not code-signed, Windows SmartScreen may show "Windows protected your PC". Choose **More info → Run anyway** only if the checksum matches.

**Upgrading:** run a newer installer (or use **Check for updates**). It closes the running island, replaces the program and restarts it. Settings are never touched by an upgrade. Automatic (silent) updates keep your Start with Windows choice exactly as it is; when you run a newer installer yourself, the startup box shows your current choice and you can change it there.

**Silent install** (IT / scripts):
`DynamicIsland-Setup-x64.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART [/MERGETASKS="!startup"] [/RELAUNCH]`

## Portable

1. Download `DynamicIsland-Portable-x64.zip` and extract it anywhere.
2. Run `dynamic-island.exe`.

Settings are still stored in `%LOCALAPPDATA%\DynamicIslandForWindows` (shared with an installed copy). The portable copy checks for updates but cannot install them in place: use the installer or download a new ZIP. Only one copy runs at a time.

## Where things are

| What | Where |
| --- | --- |
| Program (installed) | `%LOCALAPPDATA%\Programs\Dynamic Island for Windows` |
| Settings | `%LOCALAPPDATA%\DynamicIslandForWindows\settings.ini`, `runtime.ini` |
| Settings backups | `…\DynamicIslandForWindows\backups\` |
| Logs and crash reports | `…\DynamicIslandForWindows\Logs\` |
| Downloaded updates | `…\DynamicIslandForWindows\updates\` |
| Start with Windows | `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` → `DynamicIslandForWindows` |

## Uninstall

*Settings → Apps → Installed apps → Dynamic Island for Windows → Uninstall*.
The uninstaller closes the island, removes the program, shortcuts and the Start-with-Windows entry, and then **asks** whether to delete your settings and data (default: keep them, so a reinstall picks them up). A silent uninstall (`unins000.exe /VERYSILENT`) always keeps them.

Portable: Exit from the tray icon, delete the folder, and optionally `%LOCALAPPDATA%\DynamicIslandForWindows`.

## Moving settings to another PC

*Settings → System → Export settings…* creates a ZIP; on the other PC use *Import settings…*. Importing shows what will change (including any shortcut widgets that launch programs) and saves a copy of the current settings first.
