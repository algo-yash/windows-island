# Troubleshooting

Start with *Settings → System → Check app health*. It shows the version, Windows build, displays and scaling, transparency setting, install type, startup state and whether your settings file is valid.

| Problem | What to do |
| --- | --- |
| The island doesn't appear | Press `Ctrl+Alt+D` (it may be hidden). Check the tray icon exists. Full-screen apps hide it while *Auto-hide in full screen* is on. |
| Nothing happens when I start it again | Only one copy runs; starting it again opens Settings in the running copy. |
| Blurry island | Update: builds before 1.4 (standalone) were not DPI-aware. |
| Blur/acrylic shows a flat colour | Turn on *Settings → Personalization → Colors → Transparency effects*, and turn off Battery saver. |
| No notifications on the island | Allow *Settings → Privacy & security → Notifications → Let apps access your notifications*. Notifications from terminals (PowerShell, cmd) are filtered on purpose. |
| No lyrics / weather / song recognition | These need internet access. Check a firewall/VPN/DNS. Lyrics exist only for tracks in LRCLIB. |
| A shortcut (e.g. `Ctrl+Alt+R`) doesn't work | Another program owns that combination. Change it in *Settings → Shortcuts*. The log says "Failed to register … hotkey (error 1409)". |
| Doesn't start with Windows | *Settings → System* shows the real state. "Turned off in Task Manager" means Windows' Startup apps page disabled it; tick the box again to re-enable. |
| "Update checks are not configured" | You are running a build compiled locally. Install a release build. |
| Update fails with a network error | The download resumes next time. Check DNS/VPN; corporate proxies are used automatically (WinHTTP). |
| "Failed its SHA-256 check" | The download was corrupted or altered; it was deleted and not run. Try again later or download manually and verify against `SHA256SUMS.txt`. |
| Settings look wrong after an import | *Settings → System → Import settings…* and pick the newest file in `…\DynamicIslandForWindows\backups\` (a copy is made before every import/reset), or *Restore defaults…*. |
| It crashed | A crash report is saved in `…\DynamicIslandForWindows\Logs\` (unless disabled). |

## Logs and reporting a problem

*Settings → System → Open logs folder* — `dynamic-island.log` (rotated at 1 MB, last 5 kept).
Set *Log detail* to *Detailed* to capture more, reproduce the problem, then *Export diagnostics…*. The export always contains a report and the logs; it asks separately before adding your settings file or crash reports. Nothing is uploaded: attach the ZIP to a GitHub issue yourself if you want to.

Logs never contain clipboard contents, notification text, song titles, device names or your weather city, and your user-profile path is replaced with `%USERPROFILE%`.
