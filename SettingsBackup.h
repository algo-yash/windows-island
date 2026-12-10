// SettingsBackup.h — export, validate, import and reset the standalone config.
//
// Archive layout (stored ZIP, see zip_store.h):
//   backup-manifest.ini       Format=DynamicIslandSettingsBackup, FormatVersion,
//                             AppVersion, SchemaVersion, Created
//   settings.ini              user settings (always)
//   runtime.ini               right-click toggles (always)
//   filetray/<key>/items.dat  File Tray item list, only when the user opts in
//                             (paths only; the files themselves are never copied)
//
// Not included: lyrics cache, logs, crash dumps, dropped File Tray files.
#pragma once

#include <string>
#include <vector>

namespace SettingsBackup {

struct Result {
    bool ok = false;
    std::wstring message;     // user-facing outcome or error
    std::wstring backupPath;  // automatic safety backup made before a change, if any
};

struct Preview {
    bool valid = false;
    std::wstring error;
    std::wstring appVersion;
    int schemaVersion = 0;
    size_t settingCount = 0;
    std::vector<std::wstring> unknownKeys;      // preserved, but listed for the user
    std::vector<std::wstring> shortcutTargets;  // Widgets.Custom launch targets (security review)
    std::vector<std::wstring> warnings;
    bool hasRuntime = false;
    bool hasFileTray = false;
};

// Validates settings.ini text. Returns false with *error on anything unsafe.
bool ValidateSettingsText(const std::string& ini, Preview* preview, std::wstring* error);

Result Export(const std::wstring& zipPath, bool includeFileTray);
Preview Inspect(const std::wstring& zipPath);
// Applies a backup that Inspect() accepted. Makes an automatic backup of the
// current config first. The caller reloads the app (WhTool_ModSettingsChanged).
Result Import(const std::wstring& zipPath);
// Clears settings.ini and runtime.ini to built-in defaults, after an automatic
// backup. File Tray and lyrics cache are left alone.
Result RestoreDefaults();

// %LOCALAPPDATA%\DynamicIslandForWindows\backups\auto-<timestamp>.zip
Result CreateAutomaticBackup(const wchar_t* reason);

std::wstring DefaultExportFileName();  // DynamicIsland-Settings-Backup-<timestamp>.zip

}  // namespace SettingsBackup
