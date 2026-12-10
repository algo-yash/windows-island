// DiagnosticsExport.h — builds a diagnostics ZIP the user can choose to share.
//
// Always contains: report.txt (version, Windows build, display/DPI, transparency
// setting, install type, startup status, settings validation summary) and the
// rotated logs (already redacted). Only with explicit consent: settings.ini
// (may contain the weather city and widget text) and crash minidumps.
// Nothing is uploaded; the user picks where the ZIP is saved.
#pragma once

#include <string>

namespace DiagnosticsExport {

struct Options {
    bool includeSettings = false;
    bool includeCrashDumps = false;
};

std::wstring BuildReport();  // also used for "Check application health"
bool Export(const std::wstring& zipPath, const Options& options, std::wstring* message);
std::wstring DefaultFileName();  // DynamicIsland-Diagnostics-<timestamp>.zip

}  // namespace DiagnosticsExport
