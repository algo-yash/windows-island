// app_shim.h — settings, storage and logging for the app.
//
// The island code reads and writes settings through App_GetIntSetting,
// App_GetStringSetting, App_GetIntValue and App_SetIntValue, logs with App_Log
// and keeps files under App_GetModStoragePath, all in a local config folder
// (%LOCALAPPDATA%\DynamicIslandForWindows).
#pragma once

#include <stddef.h>

#ifdef __cplusplus
#include <string>
#endif

#include "version.h"

#ifndef APP_MOD_ID
#define APP_MOD_ID L"dynamic-island-for-windows"
#endif

#ifndef APP_MOD_VERSION
#define APP_MOD_VERSION DI_VERSION_WSTRING
#endif

// Settings (user-editable): stored in %LOCALAPPDATA%\DynamicIslandForWindows\settings.ini
const wchar_t* App_GetStringSetting(const wchar_t* name);
void App_FreeStringSetting(const wchar_t* str);
int App_GetIntSetting(const wchar_t* name);
void App_SetStringSetting(const wchar_t* name, const wchar_t* value);
void App_SaveSettings();

// Runtime values (written by the mod, e.g. right-click toggles):
// stored in %LOCALAPPDATA%\DynamicIslandForWindows\runtime.ini
int App_GetIntValue(const wchar_t* name, int defaultValue);
void App_SetIntValue(const wchar_t* name, int value);

// Base storage path for the mod (lyrics cache, file tray list).
bool App_GetModStoragePath(wchar_t* path, size_t pathSize);

// printf-style logging (wide). Writes to the debugger and a log file.
void App_Log(const wchar_t* format, ...);

// ── Standalone-only extensions ─────────────────
// Config folder, with trailing backslash.
std::wstring Shim_ConfigDir();

// Atomically replaces settings.ini (and runtime.ini when runtimeIni is non-null)
// and reloads both in-memory stores, all under the shim lock so a concurrent
// App_SetIntValue cannot write back stale values. Caller then calls
// AppModSettingsChanged() to apply.
bool Shim_ReplaceConfig(const std::string& settingsIni, const std::string* runtimeIni,
                        std::wstring* err);

// Current settings.ini / runtime.ini bytes as the shim would write them.
std::string Shim_SerializeSettings();
std::string Shim_SerializeRuntime();
