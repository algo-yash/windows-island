// Logger.cpp — see Logger.h.
#include "Logger.h"

#include <windows.h>

#include <cwchar>
#include <mutex>

#include "../file_util.h"

namespace Log {
namespace {

constexpr int kKeepFiles = 5;

std::mutex g_mutex;
std::wstring g_dir;
HANDLE g_file = INVALID_HANDLE_VALUE;
Level g_level = Level::Info;
unsigned long g_rotateAt = 1024 * 1024;
std::wstring g_profile;  // lower-case user profile path, for redaction

std::wstring FilePath(int n) {
    return g_dir + L"dynamic-island.log" + (n ? L"." + std::to_wstring(n) : L"");
}

void OpenLocked() {
    if (g_file != INVALID_HANDLE_VALUE || g_dir.empty()) return;
    g_file = CreateFileW(FilePath(0).c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void RotateIfNeededLocked() {
    if (g_file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(g_file, &size) || size.QuadPart < (LONGLONG)g_rotateAt) return;
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
    DeleteFileW(FilePath(kKeepFiles).c_str());
    for (int i = kKeepFiles - 1; i >= 0; --i) MoveFileExW(FilePath(i).c_str(), FilePath(i + 1).c_str(), MOVEFILE_REPLACE_EXISTING);
    OpenLocked();
}

}  // namespace

void Init(const std::wstring& logDir) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_dir.empty()) return;
    g_dir = logDir;
    if (!g_dir.empty() && g_dir.back() != L'\\') g_dir += L'\\';
    FileUtil::EnsureDirectory(g_dir);
    wchar_t profile[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH)) {
        g_profile = profile;
        for (auto& c : g_profile) c = (wchar_t)towlower(c);
    }
    OpenLocked();
}

void SetLevel(Level level) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_level = level;
}

Level ParseLevel(const wchar_t* t) {
    if (!t) return Level::Info;
    if (_wcsicmp(t, L"error") == 0) return Level::Error;
    if (_wcsicmp(t, L"warn") == 0 || _wcsicmp(t, L"warning") == 0) return Level::Warn;
    if (_wcsicmp(t, L"debug") == 0) return Level::Debug;
    return Level::Info;
}

const wchar_t* LevelName(Level l) {
    switch (l) {
        case Level::Error: return L"ERROR";
        case Level::Warn: return L"WARN ";
        case Level::Info: return L"INFO ";
        case Level::Debug: return L"DEBUG";
    }
    return L"INFO ";
}

std::wstring Redact(const std::wstring& text) {
    if (g_profile.size() < 4) return text;
    std::wstring lower = text;
    for (auto& c : lower) c = (wchar_t)towlower(c);
    std::wstring out;
    size_t pos = 0;
    for (;;) {
        size_t hit = lower.find(g_profile, pos);
        if (hit == std::wstring::npos) {
            out += text.substr(pos);
            return out;
        }
        out += text.substr(pos, hit - pos) + L"%USERPROFILE%";
        pos = hit + g_profile.size();
    }
}

void Write(Level level, const std::wstring& message) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if ((int)level > (int)g_level) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t head[64];
    swprintf_s(head, L"%04u-%02u-%02uT%02u:%02u:%02u.%03u %s [%lu] ", st.wYear, st.wMonth, st.wDay, st.wHour,
               st.wMinute, st.wSecond, st.wMilliseconds, LevelName(level), GetCurrentThreadId());
    std::wstring line = head + Redact(message);
    for (auto& c : line)
        if (c == L'\r' || c == L'\n') c = L' ';  // one record per line
    OutputDebugStringW((line + L"\r\n").c_str());
    if (g_dir.empty()) return;
    OpenLocked();
    if (g_file == INVALID_HANDLE_VALUE) return;
    const std::string utf8 = FileUtil::WideToUtf8(line) + "\r\n";
    DWORD written = 0;
    WriteFile(g_file, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    RotateIfNeededLocked();
}

void WriteV(Level level, const wchar_t* format, va_list args) {
    wchar_t buf[2048];
    _vsnwprintf_s(buf, _TRUNCATE, format, args);
    Write(level, buf);
}

void Writef(Level level, const wchar_t* format, ...) {
    va_list args;
    va_start(args, format);
    WriteV(level, format, args);
    va_end(args);
}

std::wstring Directory() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_dir;
}

void Flush() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) FlushFileBuffers(g_file);
}

void SetRotationLimitForTesting(unsigned long bytes) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_rotateAt = bytes;
}

}  // namespace Log
