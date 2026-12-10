// file_util.cpp — see file_util.h.
#include "file_util.h"

#include <windows.h>

#include <cwchar>

namespace FileUtil {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string u((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &u[0], n, nullptr, nullptr);
    return u;
}

std::wstring LastErrorText(unsigned long code) {
    wchar_t* buf = nullptr;
    // WinHTTP errors (12001-12199) have their text in winhttp.dll, not the system table.
    HMODULE source = (code >= 12000 && code < 12200) ? GetModuleHandleW(L"winhttp.dll") : nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS |
                                 (source ? FORMAT_MESSAGE_FROM_HMODULE : FORMAT_MESSAGE_FROM_SYSTEM),
                             source, code, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring out = (n && buf) ? std::wstring(buf, n) : std::wstring();
    if (buf) LocalFree(buf);
    while (!out.empty() && (out.back() == L'\n' || out.back() == L'\r' || out.back() == L' ')) out.pop_back();
    wchar_t code_buf[32];
    swprintf_s(code_buf, L" (error %lu)", code);
    return out + code_buf;
}

bool ReadAll(const std::wstring& path, std::string* out, size_t maxBytes, std::wstring* err) {
    out->clear();
    // FILE_SHARE_WRITE: also readable while another handle appends (the live log).
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (err) *err = L"Cannot open " + path + L": " + LastErrorText(GetLastError());
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || (unsigned long long)size.QuadPart > maxBytes) {
        CloseHandle(h);
        if (err) *err = L"File is too large or unreadable: " + path;
        return false;
    }
    out->resize((size_t)size.QuadPart);
    DWORD read = 0;
    bool ok = size.QuadPart == 0 ||
              (ReadFile(h, &(*out)[0], (DWORD)size.QuadPart, &read, nullptr) && read == (DWORD)size.QuadPart);
    if (!ok && err) *err = L"Read failed: " + path + L": " + LastErrorText(GetLastError());
    CloseHandle(h);
    return ok;
}

bool WriteAtomic(const std::wstring& path, const std::string& bytes, std::wstring* err) {
    const std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (err) *err = L"Cannot create " + tmp + L": " + LastErrorText(GetLastError());
        return false;
    }
    DWORD written = 0;
    bool ok = bytes.empty() ||
              (WriteFile(h, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == bytes.size());
    if (ok) ok = FlushFileBuffers(h) != FALSE;
    DWORD writeErr = GetLastError();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        if (err) *err = L"Write failed: " + tmp + L": " + LastErrorText(writeErr);
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD e = GetLastError();
        DeleteFileW(tmp.c_str());
        if (err) *err = L"Cannot replace " + path + L": " + LastErrorText(e);
        return false;
    }
    return true;
}

bool Exists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool EnsureDirectory(const std::wstring& dir) {
    if (dir.empty()) return false;
    DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    size_t slash = dir.find_last_of(L"\\/", dir.size() >= 2 ? dir.size() - 2 : 0);
    if (slash != std::wstring::npos && slash > 2) EnsureDirectory(dir.substr(0, slash));
    return CreateDirectoryW(dir.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

std::wstring Timestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[32];
    swprintf_s(buf, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour,
               st.wMinute, st.wSecond);
    return buf;
}

}  // namespace FileUtil
