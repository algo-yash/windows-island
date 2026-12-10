// StartupManager.h — per-user "Start with Windows" via the HKCU Run key.
//
// Why HKCU\...\Run: per-user, no elevation, honoured by Task Manager's
// Startup tab (which records a user's "Disabled" choice under
// HKCU\...\Explorer\StartupApproved\Run). The Startup folder needs a .lnk and
// COM; Startup Tasks (windows.startupTask) only exist for packaged (MSIX) apps.
//
// The registry is the source of truth: the UI always shows QueryStatus(), so
// an entry removed or disabled outside the app is reflected immediately.
#pragma once

#include <string>

namespace StartupManager {

enum class Status {
    Disabled,          // no Run entry
    Enabled,           // Run entry for this exe, not disabled in Task Manager
    DisabledByUser,    // Run entry exists but Task Manager / Settings > Startup turned it off
    OtherCopy,         // Run entry points at a different, existing dynamic-island.exe
};

struct Info {
    Status status = Status::Disabled;
    std::wstring registeredCommand;  // raw Run value, if any
    std::wstring registeredExe;      // exe path parsed from it
};

Info QueryStatus();
bool IsStartupEnabled();
bool EnableStartup(std::wstring* error = nullptr);   // also clears a Task Manager "Disabled" mark
bool DisableStartup(std::wstring* error = nullptr);
// Rewrites an entry that points at this exe with stale arguments/quoting, or at
// an exe that no longer exists (moved/reinstalled). Leaves another existing
// copy's entry alone. Returns the status after any repair.
Status ValidateStartupConfiguration();

std::wstring CurrentExePath();
std::wstring BuildCommandLine();  // "\"<exe>\" --autostart"
const wchar_t* StatusText(Status s);

// Tests only: use a different value name so the real entry is never touched.
void SetValueNameForTesting(const wchar_t* name);

}  // namespace StartupManager
