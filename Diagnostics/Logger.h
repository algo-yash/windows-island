// Logger.h — structured, rotating log for the standalone build.
//
// File: %LOCALAPPDATA%\DynamicIslandForWindows\Logs\dynamic-island.log
// Line: 2026-12-10T22:41:03.123 INFO  [1234] message
// Rotation: at 1 MB the file becomes .1 (… up to .5, oldest deleted).
// Privacy: the user-profile path is replaced with %USERPROFILE%; callers must
// not pass clipboard text, notification content, track titles or device names.
// Nothing is ever uploaded.
#pragma once

#include <cstdarg>
#include <string>

namespace Log {

enum class Level { Error = 0, Warn = 1, Info = 2, Debug = 3 };

void Init(const std::wstring& logDir);  // idempotent; creates the folder
void SetLevel(Level level);
Level ParseLevel(const wchar_t* text);  // "error" | "warn" | "info" | "debug" (default info)
const wchar_t* LevelName(Level level);

void Write(Level level, const std::wstring& message);
void Writef(Level level, const wchar_t* format, ...);
void WriteV(Level level, const wchar_t* format, va_list args);

std::wstring Directory();               // with trailing backslash, "" before Init
std::wstring Redact(const std::wstring& text);
void Flush();

// Tests only.
void SetRotationLimitForTesting(unsigned long bytes);

}  // namespace Log
