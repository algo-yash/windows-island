// UpdateManager.h — update check, verified download and installer hand-off.
//
// Flow: Check() fetches release-manifest.json over HTTPS from GitHub Releases
// (stable: releases/latest/download/…; beta: newest release incl. pre-releases
// via the GitHub API), validates it strictly and compares versions.
// Download() streams the installer to %LOCALAPPDATA%\DynamicIslandForWindows\updates\
// as "<name>.partial" (resumable with HTTP Range), checks size and SHA-256, and
// only then renames it. VerifyAndLaunch() re-hashes the file through a handle
// that blocks writes, checks the Authenticode policy, and starts the installer
// while that handle is still held. Nothing is ever executed before both checks.
//
// No UI and no threads here: update_ui.cpp runs these on a worker thread.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "http_client.h"
#include "semver.h"

namespace Update {

struct Manifest {
    std::string version;            // "1.5.0"
    SemVer::Version parsed;
    std::string channel;            // "stable" | "beta"
    std::string releaseDate;        // "YYYY-MM-DD"
    std::wstring downloadUrl;       // https, GitHub host (or the configured manifest's host)
    std::string sha256;             // 64 lower-case hex chars
    std::string minimumSupportedVersion;  // optional: oldest version that can update directly
    std::wstring releaseNotesUrl;   // optional, https
    std::wstring notes;             // optional short text shown in the dialog
    uint64_t size = 0;              // optional installer size in bytes
};

// allowedHosts: hosts download_url may use in addition to github.com and
// *.githubusercontent.com.
bool ParseManifest(const std::string& json, Manifest* out, std::wstring* err,
                   const std::vector<std::wstring>& allowedHosts = {});

enum class Status { UpToDate, Available, Skipped, ManualRequired, NotConfigured, Error };

struct Config {
    std::string currentVersion;      // DI_VERSION_STRING
    std::string channel = "stable";  // "stable" | "beta"
    std::string skippedVersion;      // Updates.SkippedVersion
    std::wstring repo;               // "owner/name" (DI_UPDATE_REPO)
    std::wstring manifestUrl;        // Updates.ManifestUrl override (https), optional
    bool manual = false;             // user clicked "Check now": ignores Skipped
};

struct CheckResult {
    Status status = Status::Error;
    Manifest manifest;
    std::wstring error;
};

CheckResult Evaluate(const Manifest& m, const Config& cfg);
CheckResult Check(Http::Transport& http, const Config& cfg, std::atomic<bool>* cancel);

std::wstring StableManifestUrl(const std::wstring& repo);
std::wstring ReleasesApiUrl(const std::wstring& repo);
// From a GitHub "list releases" response: the newest non-draft release's
// release-manifest.json asset URL ("" if none).
std::wstring PickManifestFromReleases(const std::string& json, std::wstring* err);

struct DownloadResult {
    bool ok = false;
    bool cancelled = false;
    std::wstring path;   // verified installer
    std::wstring error;
};

DownloadResult Download(Http::Transport& http, const Manifest& m, const std::wstring& dir,
                        Http::Progress progress, std::atomic<bool>* cancel);

std::wstring InstallerFileName(const Manifest& m);  // DynamicIsland-Setup-<version>.exe
std::wstring UpdatesDir();                          // <config>\updates\ (created)
void RemoveOtherDownloads(const std::wstring& dir, const std::wstring& keepFile);

// Launches `exe` with `args`; returns false with *err on failure.
using Launcher = std::function<bool(const std::wstring& exe, const std::wstring& args, std::wstring* err)>;
bool DefaultLauncher(const std::wstring& exe, const std::wstring& args, std::wstring* err);

struct LaunchResult {
    bool ok = false;
    std::wstring error;
};
LaunchResult VerifyAndLaunch(const std::wstring& installer, const std::string& sha256, const Launcher& launch);

// Inno Setup switches: progress window only, close + relaunch the app.
std::wstring InstallerArguments(const std::wstring& logPath);

}  // namespace Update
