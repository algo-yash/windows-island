// file_util.h — small file helpers for the standalone build.
#pragma once

#include <string>

namespace FileUtil {

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);

// Reads a whole file. Fails (returns false) if it is larger than maxBytes.
bool ReadAll(const std::wstring& path, std::string* out, size_t maxBytes, std::wstring* err = nullptr);

// Writes to "<path>.tmp", flushes, then MoveFileEx(REPLACE_EXISTING|WRITE_THROUGH),
// so a crash never leaves a half-written file at `path`.
bool WriteAtomic(const std::wstring& path, const std::string& bytes, std::wstring* err = nullptr);

bool Exists(const std::wstring& path);
bool EnsureDirectory(const std::wstring& dir);  // creates intermediate folders
std::wstring LastErrorText(unsigned long code);
std::wstring Timestamp();  // local time, "YYYYMMDD-HHMMSS"

}  // namespace FileUtil
