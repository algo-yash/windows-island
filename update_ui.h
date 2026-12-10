// update_ui.h — update scheduling, notification and the update dialog.
//
// Everything network-related runs on worker threads; results come back to the
// UI thread through a message-only window, so the island's render thread and
// the tray never block.
//
// Settings: Updates.AutoCheck (default on), Updates.Channel (stable|beta),
// Updates.SkippedVersion, Updates.ManifestUrl (optional https override).
// runtime.ini: UpdateLastAttempt / UpdateLastSuccess / UpdateRemindAfter, in
// hours since 2020-01-01 UTC.
#pragma once

#include <windows.h>

#include <string>

namespace UpdateUi {

using BalloonFn = void (*)(const wchar_t* title, const wchar_t* text);

// Starts the automatic check schedule (first check ~90 s after launch, then at
// most once a day; after a failure, retried no sooner than 6 h).
void Start(BalloonFn balloon);
// Cancels network work and joins worker threads. Call before the app exits.
void Shutdown();

void CheckNow(HWND owner);     // "Check for updates now": always reports a result
void ShowPending(HWND owner);  // tray balloon clicked
std::wstring StatusLine();     // "Last checked: …" for Settings > System
bool IsConfigured();

#ifdef _DEBUG
// Debug builds only: open the dialog for a manifest read from a local file.
void DebugShowManifestFile(HWND owner, const std::wstring& path);
#endif

}  // namespace UpdateUi
