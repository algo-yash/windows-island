// DiagnosticsExport.cpp — see DiagnosticsExport.h.
#include "DiagnosticsExport.h"

#include <windows.h>

#include <vector>

#include "../SettingsBackup.h"
#include "../StartupManager.h"
#include "../file_util.h"
#include "../version.h"
#include "../app_shim.h"
#include "../zip_store.h"
#include "Logger.h"

const wchar_t* DiArchitecture();  // version_check.cpp

namespace DiagnosticsExport {
namespace {

std::wstring RegString(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return L"?";
    return buf;
}

DWORD RegDword(HKEY root, const wchar_t* key, const wchar_t* value, DWORD def) {
    DWORD v = 0, size = sizeof(v);
    return RegGetValueW(root, key, value, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS ? v : def;
}

std::wstring WindowsVersion() {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{sizeof(v)};
    if (auto fn = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&v);
    const DWORD ubr = RegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", 0);
    wchar_t buf[128];
    swprintf_s(buf, L"%lu.%lu.%lu.%lu (%s)", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, ubr,
               RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion").c_str());
    return buf;
}

BOOL CALLBACK MonitorProc(HMONITOR mon, HDC, LPRECT r, LPARAM lp) {
    auto* out = (std::wstring*)lp;
    UINT dx = 96, dy = 96;
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (auto fn = (Fn)GetProcAddress(GetModuleHandleW(L"shcore.dll"), "GetDpiForMonitor")) fn(mon, 0, &dx, &dy);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm);
    wchar_t line[200];
    swprintf_s(line, L"  monitor: %ldx%ld, scale %u%%, %lu Hz%s\r\n", r->right - r->left, r->bottom - r->top,
               dx * 100 / 96, dm.dmDisplayFrequency, (mi.dwFlags & MONITORINFOF_PRIMARY) ? L", primary" : L"");
    *out += line;
    return TRUE;
}

void AddLogs(std::vector<ZipStore::Entry>* entries) {
    const std::wstring dir = Log::Directory();
    if (dir.empty()) return;
    Log::Flush();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"dynamic-island.log*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::string bytes;
        // The live log is open for appending with FILE_SHARE_READ, so it can be read.
        if (FileUtil::ReadAll(dir + fd.cFileName, &bytes, 4u * 1024 * 1024))
            entries->push_back({"logs/" + FileUtil::WideToUtf8(fd.cFileName), bytes});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

void AddDumps(std::vector<ZipStore::Entry>* entries) {
    const std::wstring dir = Log::Directory();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"crash-*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::string bytes;
        if (FileUtil::ReadAll(dir + fd.cFileName, &bytes, 32u * 1024 * 1024))
            entries->push_back({"crashdumps/" + FileUtil::WideToUtf8(fd.cFileName), bytes});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

}  // namespace

std::wstring DefaultFileName() { return L"DynamicIsland-Diagnostics-" + FileUtil::Timestamp() + L".zip"; }

std::wstring BuildReport() {
    std::wstring r;
    r += L"Dynamic Island for Windows diagnostics report\r\n";
    r += L"Created: " + FileUtil::Timestamp() + L"\r\n\r\n";
    r += L"Version: " DI_VERSION_WSTRING L" (" + std::wstring(DiArchitecture()) + L", channel " +
         FileUtil::Utf8ToWide(DI_RELEASE_CHANNEL) + L", built " + FileUtil::Utf8ToWide(__DATE__) + L")\r\n";
    r += L"Windows: " + WindowsVersion() + L"\r\n";
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    MEMORYSTATUSEX ms{sizeof(ms)};
    GlobalMemoryStatusEx(&ms);
    wchar_t buf[160];
    swprintf_s(buf, L"CPU threads: %lu, memory: %llu MB\r\n", si.dwNumberOfProcessors, ms.ullTotalPhys / (1024 * 1024));
    r += buf;
    r += L"Displays:\r\n";
    EnumDisplayMonitors(nullptr, nullptr, MonitorProc, (LPARAM)&r);
    const DWORD transparency = RegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                        L"EnableTransparency", 1);
    r += std::wstring(L"Transparency effects: ") + (transparency ? L"on" : L"off (blur/acrylic will show a flat tint)") + L"\r\n";
    SYSTEM_POWER_STATUS ps{};
    if (GetSystemPowerStatus(&ps)) {
        r += std::wstring(L"Battery saver: ") + ((ps.SystemStatusFlag & 1) ? L"on (disables blur)" : L"off") + L"\r\n";
    }

    // Install type: per-user installer location vs anywhere else (portable).
    const std::wstring exe = StartupManager::CurrentExePath();
    wchar_t local[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    const std::wstring installDir = std::wstring(local) + L"\\Programs\\Dynamic Island for Windows\\";
    r += std::wstring(L"Install type: ") +
         (_wcsnicmp(exe.c_str(), installDir.c_str(), installDir.size()) == 0 ? L"installed (per-user)" : L"portable / development") +
         L"\r\n";
    r += std::wstring(L"Start with Windows: ") + StartupManager::StatusText(StartupManager::QueryStatus().status) + L"\r\n";

    // Settings validation (no values are copied into the report).
    SettingsBackup::Preview p;
    std::wstring err;
    std::string ini;
    FileUtil::ReadAll(Shim_ConfigDir() + L"settings.ini", &ini, 2u * 1024 * 1024);
    if (SettingsBackup::ValidateSettingsText(ini, &p, &err)) {
        swprintf_s(buf, L"Settings: valid, %zu keys, %zu unrecognised, %zu warnings, schema %d\r\n", p.settingCount,
                   p.unknownKeys.size(), p.warnings.size(), p.schemaVersion);
        r += buf;
        for (const auto& k : p.unknownKeys) r += L"  unrecognised key: " + k + L"\r\n";
    } else {
        r += L"Settings: INVALID - " + err + L"\r\n";
    }
    return r;
}

bool Export(const std::wstring& zipPath, const Options& options, std::wstring* message) {
    std::vector<ZipStore::Entry> entries;
    entries.push_back({"report.txt", FileUtil::WideToUtf8(BuildReport())});
    AddLogs(&entries);
    if (options.includeSettings) {
        std::string ini;
        if (FileUtil::ReadAll(Shim_ConfigDir() + L"settings.ini", &ini, 2u * 1024 * 1024))
            entries.push_back({"settings.ini", ini});
    }
    if (options.includeCrashDumps) AddDumps(&entries);
    std::wstring err;
    if (!ZipStore::Write(zipPath, entries, &err)) {
        if (message) *message = L"Could not write the diagnostics file: " + err;
        return false;
    }
    if (message) *message = L"Diagnostics saved to " + zipPath + L"\n\nNothing was sent anywhere. Attach the file to a GitHub issue only if you want to.";
    Log::Writef(Log::Level::Info, L"Diagnostics exported (%zu files).", entries.size());
    return true;
}

}  // namespace DiagnosticsExport
