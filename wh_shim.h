// wh_shim.h — Windhawk API compatibility shim for the standalone build.
//
// The original mod is a Windhawk "tool mod" and calls the Windhawk API
// (Wh_GetStringSetting, Wh_GetIntSetting, Wh_GetIntValue, Wh_SetIntValue,
// Wh_Log, Wh_GetModStoragePath, WH_MOD_ID). Windhawk injects these at compile
// time. This shim re-implements them against a plain local config folder so the
// mod compiles and runs as a standalone Windows application.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
#include <string>
#endif

#include "version.h"

#ifndef WH_MOD_ID
#define WH_MOD_ID L"dynamic-island-for-windows"
#endif

#ifndef WH_MOD_VERSION
#define WH_MOD_VERSION DI_VERSION_WSTRING
#endif

// Settings (user-editable): stored in %LOCALAPPDATA%\DynamicIslandForWindows\settings.ini
const wchar_t* Wh_GetStringSetting(const wchar_t* name);
void Wh_FreeStringSetting(const wchar_t* str);
int Wh_GetIntSetting(const wchar_t* name);
void Wh_SetStringSetting(const wchar_t* name, const wchar_t* value);
void Wh_SaveSettings();

// Runtime values (written by the mod, e.g. right-click toggles):
// stored in %LOCALAPPDATA%\DynamicIslandForWindows\runtime.ini
int Wh_GetIntValue(const wchar_t* name, int defaultValue);
void Wh_SetIntValue(const wchar_t* name, int value);

// Base storage path for the mod (lyrics cache, file tray list).
bool Wh_GetModStoragePath(wchar_t* path, size_t pathSize);

// printf-style logging (wide). Writes to the debugger and a log file.
void Wh_Log(const wchar_t* format, ...);

// ── Standalone-only extensions (not part of the Windhawk API) ─────────────────
// Config folder, with trailing backslash.
std::wstring Shim_ConfigDir();

// Atomically replaces settings.ini (and runtime.ini when runtimeIni is non-null)
// and reloads both in-memory stores, all under the shim lock so a concurrent
// Wh_SetIntValue cannot write back stale values. Caller then calls
// WhTool_ModSettingsChanged() to apply.
bool Shim_ReplaceConfig(const std::string& settingsIni, const std::string* runtimeIni,
                        std::wstring* err);

// Current settings.ini / runtime.ini bytes as the shim would write them.
std::string Shim_SerializeSettings();
std::string Shim_SerializeRuntime();
