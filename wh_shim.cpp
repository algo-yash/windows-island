// wh_shim.cpp — Windhawk API compatibility shim for the standalone build.
#include "wh_shim.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

#include "Diagnostics/Logger.h"
#include "file_util.h"

using FileUtil::Utf8ToWide;
using FileUtil::WideToUtf8;

namespace {

std::mutex g_shimMutex;
std::wstring g_configDir;  // ends with '\', empty until first use

// std::map keeps settings.ini sorted, so saved files and backups diff cleanly.
std::map<std::wstring, std::wstring> g_settings;
std::map<std::wstring, int> g_runtime;
bool g_settingsLoaded = false;
bool g_runtimeLoaded = false;

void TrimW(std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) {
        s.clear();
        return;
    }
    size_t b = s.find_last_not_of(L" \t\r\n");
    s = s.substr(a, b - a + 1);
    if (s.size() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = s.substr(1, s.size() - 2);
    }
}

void InitConfigDir() {
    if (!g_configDir.empty()) return;
    wchar_t local[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        GetTempPathW(MAX_PATH, local);
    }
    g_configDir = local;
    if (!g_configDir.empty() && g_configDir.back() != L'\\') g_configDir += L'\\';
    g_configDir += L"DynamicIslandForWindows\\";
    CreateDirectoryW(g_configDir.c_str(), nullptr);
}

template <typename Fn>
void ForEachIniLine(const std::string& bytes, Fn fn) {
    size_t start = 0;
    // Skip a UTF-8 BOM if an editor added one.
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB &&
        (unsigned char)bytes[2] == 0xBF) {
        start = 3;
    }
    while (start < bytes.size()) {
        size_t nl = bytes.find('\n', start);
        std::string line = bytes.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? bytes.size() : nl + 1;
        std::wstring w = Utf8ToWide(line);
        size_t first = w.find_first_not_of(L" \t");
        if (first == std::wstring::npos || w[first] == L'#' || w[first] == L';') continue;
        size_t eq = w.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = w.substr(0, eq);
        std::wstring val = w.substr(eq + 1);
        TrimW(key);
        TrimW(val);
        if (!key.empty()) fn(key, val);
    }
}

std::map<std::wstring, std::wstring> ParseSettings(const std::string& bytes) {
    std::map<std::wstring, std::wstring> m;
    ForEachIniLine(bytes, [&](const std::wstring& k, const std::wstring& v) { m[k] = v; });
    return m;
}

std::map<std::wstring, int> ParseRuntime(const std::string& bytes) {
    std::map<std::wstring, int> m;
    ForEachIniLine(bytes, [&](const std::wstring& k, const std::wstring& v) {
        m[k] = (int)wcstol(v.c_str(), nullptr, 10);
    });
    return m;
}

std::string ReadConfigFile(const wchar_t* name) {
    InitConfigDir();
    std::string bytes;
    FileUtil::ReadAll(g_configDir + name, &bytes, 4u * 1024 * 1024);
    return bytes;
}

// Callers hold g_shimMutex.
std::map<std::wstring, std::wstring>& SettingsMap() {
    if (!g_settingsLoaded) {
        g_settingsLoaded = true;
        g_settings = ParseSettings(ReadConfigFile(L"settings.ini"));
    }
    return g_settings;
}

std::map<std::wstring, int>& RuntimeMap() {
    if (!g_runtimeLoaded) {
        g_runtimeLoaded = true;
        g_runtime = ParseRuntime(ReadConfigFile(L"runtime.ini"));
    }
    return g_runtime;
}

std::string SerializeSettingsLocked() {
    auto& map = SettingsMap();
    map[L"Meta.SchemaVersion"] = std::to_wstring(DI_SETTINGS_SCHEMA_VERSION);
    std::string out = "# Dynamic Island for Windows settings. See settings.ini.example for every key.\n";
    for (const auto& kv : map) out += WideToUtf8(kv.first) + "=" + WideToUtf8(kv.second) + "\n";
    return out;
}

std::string SerializeRuntimeLocked() {
    std::string out;
    for (const auto& kv : RuntimeMap()) out += WideToUtf8(kv.first) + "=" + std::to_string(kv.second) + "\n";
    return out;
}

void SaveRuntimeLocked() {
    InitConfigDir();
    std::wstring err;
    if (!FileUtil::WriteAtomic(g_configDir + L"runtime.ini", SerializeRuntimeLocked(), &err)) {
        OutputDebugStringW((L"[shim] " + err + L"\r\n").c_str());
    }
}

// Windhawk resolves an unset setting to its YAML default; here those defaults
// are baked in so the standalone build behaves identically out of the box.
// Only non-zero defaults are listed (0 is the natural fallback).
int DefaultIntSetting(const wchar_t* name) {
    static const std::unordered_map<std::wstring, int> defaults = {
        {L"Appearance.AutoDpiScale", 1},
        {L"Behavior.AlwaysOnTop", 1},
        {L"Behavior.ExpandOnHover", 1},
        {L"Behavior.AutoHideFullscreen", 1},
        {L"Behavior.UnhideOnHover", 1},
        {L"Themes.MaterialDepth", 1},
        {L"Themes.DropShadow", 1},
        {L"Themes.ClockAccentGlow", 1},
        {L"Themes.PillOpacity", 96},
        {L"Themes.TintIntensity", 72},
        {L"Themes.BackdropFillOpacity", 45},
        {L"Themes.BackdropTint", 55},
        {L"Themes.AccentBloom", 100},
        {L"Themes.TextScale", 100},
        {L"Indicators.PrivacyDots", 1},
        {L"Indicators.PrivacyDotsMic", 1},
        {L"Indicators.PrivacyDotsCam", 1},
        {L"Modules.Media", 1},
        {L"Modules.Volume", 1},
        {L"Modules.Brightness", 1},
        {L"Modules.CapsLock", 1},
        {L"Modules.Battery", 1},
        {L"Modules.BluetoothIndicator", 1},
        {L"Modules.BluetoothShowBattery", 1},
        {L"Modules.Progress", 1},
        {L"Modules.TimerModule", 1},
        {L"Modules.Clipboard", 1},
        {L"Modules.DoNotDisturbIndicator", 1},
        {L"Modules.NotificationRespectDnD", 1},
        {L"Modules.HardwareMonitorModule", 1},
        {L"Modules.Weather", 1},
        {L"Modules.LyricsVisualizer", 1},
        {L"Modules.KaraokeLyrics", 1},
        {L"Modules.KaraokeLetterGlow", 1},
        {L"Modules.LyricsCache", 1},
        {L"Modules.FileTrayMaxItems", 10},
        {L"Modules.FileTrayPersist", 1},
        {L"Modules.GameOverlayShowFps", 1},
        {L"Modules.GameOverlayShowCpu", 1},
        {L"Modules.GameOverlayShowGpu", 1},
        {L"Modules.GameOverlayShowRam", 1},
        {L"Modules.GameOverlayShowDisk", 1},
        {L"Modules.SongRecognition", 1},
        {L"Shortcuts.HideShowHotkeyEnabled", 1},
        {L"Updates.AutoCheck", 1},
        {L"Diagnostics.CrashDumps", 1},
    };
    auto it = defaults.find(name);
    return it == defaults.end() ? 0 : it->second;
}

}  // namespace

const wchar_t* Wh_GetStringSetting(const wchar_t* name) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    auto& map = SettingsMap();
    auto it = map.find(name);
    if (it == map.end()) return nullptr;
    size_t len = it->second.size();
    wchar_t* out = new wchar_t[len + 1];
    wmemcpy(out, it->second.c_str(), len + 1);
    return out;
}

void Wh_FreeStringSetting(const wchar_t* str) {
    delete[] str;
}

int Wh_GetIntSetting(const wchar_t* name) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    auto& map = SettingsMap();
    auto it = map.find(name);
    if (it == map.end()) return DefaultIntSetting(name);
    if (_wcsicmp(it->second.c_str(), L"true") == 0) return 1;
    if (_wcsicmp(it->second.c_str(), L"false") == 0) return 0;
    return (int)wcstol(it->second.c_str(), nullptr, 10);
}

void Wh_SetStringSetting(const wchar_t* name, const wchar_t* value) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    SettingsMap()[name] = value ? value : L"";
}

void Wh_SaveSettings() {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    InitConfigDir();
    std::wstring err;
    if (!FileUtil::WriteAtomic(g_configDir + L"settings.ini", SerializeSettingsLocked(), &err)) {
        OutputDebugStringW((L"[shim] " + err + L"\r\n").c_str());
    }
}

int Wh_GetIntValue(const wchar_t* name, int defaultValue) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    auto& map = RuntimeMap();
    auto it = map.find(name);
    return it == map.end() ? defaultValue : it->second;
}

void Wh_SetIntValue(const wchar_t* name, int value) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    RuntimeMap()[name] = value;
    SaveRuntimeLocked();
}

bool Wh_GetModStoragePath(wchar_t* path, size_t pathSize) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    InitConfigDir();
    if (pathSize < g_configDir.size() + 1) return false;
    wcsncpy_s(path, pathSize, g_configDir.c_str(), _TRUNCATE);
    return true;
}

// Routed to the rotating structured log (Diagnostics/Logger). The Windhawk API
// has no levels, so failures are recognised by wording and logged as WARN.
void Wh_Log(const wchar_t* format, ...) {
    wchar_t buf[2048];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(buf, _TRUNCATE, format, args);
    va_end(args);
    std::wstring dir;
    {
        std::lock_guard<std::mutex> lock(g_shimMutex);
        InitConfigDir();
        dir = g_configDir;
    }
    Log::Init(dir + L"Logs\\");
    std::wstring lower = buf;
    for (auto& c : lower) c = (wchar_t)towlower(c);
    const bool problem = lower.find(L"fail") != std::wstring::npos || lower.find(L"error") != std::wstring::npos ||
                         lower.find(L"exception") != std::wstring::npos || lower.find(L"denied") != std::wstring::npos;
    Log::Write(problem ? Log::Level::Warn : Log::Level::Info, buf);
}

// ── Standalone-only extensions ────────────────────────────────────────────────
std::wstring Shim_ConfigDir() {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    InitConfigDir();
    return g_configDir;
}

bool Shim_ReplaceConfig(const std::string& settingsIni, const std::string* runtimeIni, std::wstring* err) {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    InitConfigDir();
    if (!FileUtil::WriteAtomic(g_configDir + L"settings.ini", settingsIni, err)) return false;
    if (runtimeIni && !FileUtil::WriteAtomic(g_configDir + L"runtime.ini", *runtimeIni, err)) return false;
    g_settings = ParseSettings(settingsIni);
    g_settingsLoaded = true;
    if (runtimeIni) {
        g_runtime = ParseRuntime(*runtimeIni);
        g_runtimeLoaded = true;
    }
    return true;
}

std::string Shim_SerializeSettings() {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    return SerializeSettingsLocked();
}

std::string Shim_SerializeRuntime() {
    std::lock_guard<std::mutex> lock(g_shimMutex);
    return SerializeRuntimeLocked();
}
