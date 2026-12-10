// StartupManager.cpp — see StartupManager.h.
#include "StartupManager.h"

#include <windows.h>

#include <vector>

#include "file_util.h"
#include "version.h"

namespace StartupManager {
namespace {

constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kApprovedKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

std::wstring g_valueName = DI_APP_ID;

bool ReadString(const wchar_t* subKey, const std::wstring& name, std::wstring* out) {
    DWORD type = 0, size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, subKey, name.c_str(), RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ |
                     RRF_NOEXPAND, &type, nullptr, &size) != ERROR_SUCCESS || size == 0) {
        return false;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1);
    if (RegGetValueW(HKEY_CURRENT_USER, subKey, name.c_str(), RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ |
                     RRF_NOEXPAND, &type, buf.data(), &size) != ERROR_SUCCESS) {
        return false;
    }
    *out = buf.data();
    return true;
}

// StartupApproved\Run value: REG_BINARY, 12 bytes. Byte 0 even (02/06) means
// enabled, odd (03/07) means the user disabled it in Task Manager/Settings.
bool IsMarkedDisabled() {
    BYTE data[16] = {};
    DWORD size = sizeof(data), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, g_valueName.c_str(), RRF_RT_REG_BINARY, &type,
                     data, &size) != ERROR_SUCCESS || size == 0) {
        return false;
    }
    return (data[0] & 1) != 0;
}

LSTATUS DeleteValue(const wchar_t* subKey) {
    HKEY key = nullptr;
    LSTATUS rc = RegOpenKeyExW(HKEY_CURRENT_USER, subKey, 0, KEY_SET_VALUE, &key);
    if (rc == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegDeleteValueW(key, g_valueName.c_str());
    RegCloseKey(key);
    return rc == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : rc;
}

std::wstring ParseExe(const std::wstring& cmd) {
    if (cmd.empty()) return {};
    if (cmd[0] == L'"') {
        size_t end = cmd.find(L'"', 1);
        return end == std::wstring::npos ? cmd.substr(1) : cmd.substr(1, end - 1);
    }
    size_t exe = cmd.find(L".exe");
    if (exe == std::wstring::npos) exe = cmd.find(L".EXE");
    return exe == std::wstring::npos ? cmd.substr(0, cmd.find(L' ')) : cmd.substr(0, exe + 4);
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
    wchar_t fa[MAX_PATH * 2] = {}, fb[MAX_PATH * 2] = {};
    GetFullPathNameW(a.c_str(), MAX_PATH * 2, fa, nullptr);
    GetFullPathNameW(b.c_str(), MAX_PATH * 2, fb, nullptr);
    return CompareStringOrdinal(fa, -1, fb, -1, TRUE) == CSTR_EQUAL;
}

bool WriteRunValue(std::wstring* error) {
    const std::wstring cmd = BuildCommandLine();
    HKEY key = nullptr;
    LSTATUS rc = RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (rc == ERROR_SUCCESS) {
        rc = RegSetValueExW(key, g_valueName.c_str(), 0, REG_SZ, (const BYTE*)cmd.c_str(),
                            (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
    if (rc != ERROR_SUCCESS) {
        if (error) *error = L"Could not write the startup entry: " + FileUtil::LastErrorText((DWORD)rc);
        return false;
    }
    return true;
}

}  // namespace

void SetValueNameForTesting(const wchar_t* name) { g_valueName = name; }

std::wstring CurrentExePath() {
    std::vector<wchar_t> buf(MAX_PATH);
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
        if (n == 0) return {};
        if (n < buf.size()) return std::wstring(buf.data(), n);
        buf.resize(buf.size() * 2);
    }
}

std::wstring BuildCommandLine() {
    // Always quoted: an unquoted path with spaces is a hijack risk.
    return L"\"" + CurrentExePath() + L"\" --autostart";
}

Info QueryStatus() {
    Info info;
    if (!ReadString(kRunKey, g_valueName, &info.registeredCommand)) return info;
    info.registeredExe = ParseExe(info.registeredCommand);
    if (!SamePath(info.registeredExe, CurrentExePath()) && FileUtil::Exists(info.registeredExe)) {
        info.status = Status::OtherCopy;
    } else if (IsMarkedDisabled()) {
        info.status = Status::DisabledByUser;
    } else {
        info.status = Status::Enabled;
    }
    return info;
}

bool IsStartupEnabled() { return QueryStatus().status == Status::Enabled; }

bool EnableStartup(std::wstring* error) {
    if (!WriteRunValue(error)) return false;
    // Removing our StartupApproved value returns it to the default (enabled).
    LSTATUS rc = DeleteValue(kApprovedKey);
    if (rc != ERROR_SUCCESS) {
        if (error) *error = L"Startup entry written, but Windows still has it marked as disabled: " +
                            FileUtil::LastErrorText((DWORD)rc);
        return false;
    }
    return true;
}

bool DisableStartup(std::wstring* error) {
    LSTATUS rc = DeleteValue(kRunKey);
    if (rc != ERROR_SUCCESS) {
        if (error) *error = L"Could not remove the startup entry: " + FileUtil::LastErrorText((DWORD)rc);
        return false;
    }
    DeleteValue(kApprovedKey);
    return true;
}

Status ValidateStartupConfiguration() {
    Info info = QueryStatus();
    if (info.status == Status::Disabled || info.status == Status::OtherCopy) return info.status;
    // The entry belongs to this exe (or to an exe that no longer exists): make
    // sure it is exactly our canonical command line.
    if (info.registeredCommand != BuildCommandLine()) {
        WriteRunValue(nullptr);  // keeps the user's Task Manager enabled/disabled choice
    }
    return QueryStatus().status;
}

const wchar_t* StatusText(Status s) {
    switch (s) {
        case Status::Enabled: return L"Starts with Windows.";
        case Status::Disabled: return L"Does not start with Windows.";
        case Status::DisabledByUser: return L"Turned off in Task Manager > Startup apps. Tick the box to turn it back on.";
        case Status::OtherCopy: return L"Another copy of Dynamic Island is set to start with Windows.";
    }
    return L"";
}

}  // namespace StartupManager
