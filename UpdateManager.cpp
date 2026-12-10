// UpdateManager.cpp — see UpdateManager.h.
#include "UpdateManager.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

#include "crypto_util.h"
#include "file_util.h"
#include "json_lite.h"
#include "app_shim.h"

namespace Update {
namespace {

constexpr uint64_t kMaxManifestBytes = 64 * 1024;
constexpr uint64_t kMaxApiBytes = 4u * 1024 * 1024;
constexpr uint64_t kMaxInstallerBytes = 300ull * 1024 * 1024;
constexpr size_t kMaxNotesChars = 4000;

std::wstring W(const std::string& s) { return FileUtil::Utf8ToWide(s); }

bool EndsWith(const std::wstring& s, const std::wstring& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool HostAllowed(const std::wstring& host, const std::vector<std::wstring>& extra) {
    if (host == L"github.com" || EndsWith(host, L".githubusercontent.com")) return true;
    return std::find(extra.begin(), extra.end(), host) != extra.end();
}

bool IsDate(const std::string& s) {
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (!isdigit((unsigned char)s[i])) return false;
    int month = std::stoi(s.substr(5, 2)), day = std::stoi(s.substr(8, 2));
    return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

bool IsSha256(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

const std::string* Str(const JsonLite::Value& o, const char* key) {
    const JsonLite::Value* v = o.Get(key);
    return (v && v->IsString()) ? &v->string : nullptr;
}

std::wstring ApiHeaders() { return L"Accept: application/vnd.github+json"; }

}  // namespace

bool ParseManifest(const std::string& json, Manifest* out, std::wstring* err,
                   const std::vector<std::wstring>& allowedHosts) {
    auto fail = [&](const std::wstring& msg) {
        if (err) *err = L"Invalid update manifest: " + msg;
        return false;
    };
    if (json.size() > kMaxManifestBytes) return fail(L"too large");
    JsonLite::Value root;
    std::string jerr;
    if (!JsonLite::Parse(json, &root, &jerr)) return fail(W(jerr));
    if (!root.IsObject()) return fail(L"not a JSON object");

    Manifest m;
    const std::string* s;
    if (!(s = Str(root, "version")) || !SemVer::Parse(*s, &m.parsed)) return fail(L"missing or invalid \"version\"");
    m.version = m.parsed.ToString();
    if (!(s = Str(root, "channel")) || (*s != "stable" && *s != "beta")) return fail(L"\"channel\" must be stable or beta");
    m.channel = *s;
    if (!(s = Str(root, "release_date")) || !IsDate(*s)) return fail(L"\"release_date\" must be YYYY-MM-DD");
    m.releaseDate = *s;
    if (!(s = Str(root, "download_url"))) return fail(L"missing \"download_url\"");
    m.downloadUrl = W(*s);
    const std::wstring host = Http::HostOf(m.downloadUrl);
    if (host.empty()) return fail(L"\"download_url\" must be an https:// URL");
    if (!HostAllowed(host, allowedHosts)) return fail(L"\"download_url\" host " + host + L" is not allowed");
    if (!(s = Str(root, "sha256"))) return fail(L"missing \"sha256\"");
    m.sha256 = *s;
    std::transform(m.sha256.begin(), m.sha256.end(), m.sha256.begin(), [](char c) { return (char)tolower((unsigned char)c); });
    if (!IsSha256(m.sha256)) return fail(L"\"sha256\" must be 64 hex characters");
    if ((s = Str(root, "minimum_supported_version"))) {
        SemVer::Version mv;
        if (!SemVer::Parse(*s, &mv)) return fail(L"invalid \"minimum_supported_version\"");
        m.minimumSupportedVersion = mv.ToString();
    }
    if ((s = Str(root, "release_notes_url"))) {
        m.releaseNotesUrl = W(*s);
        if (!Http::IsHttpsUrl(m.releaseNotesUrl)) return fail(L"\"release_notes_url\" must be https://");
    }
    if ((s = Str(root, "notes"))) {
        m.notes = W(s->substr(0, kMaxNotesChars));
    }
    if (const JsonLite::Value* sz = root.Get("size")) {
        if (sz->type != JsonLite::Value::Type::Number || sz->number < 1 || sz->number > (double)kMaxInstallerBytes)
            return fail(L"invalid \"size\"");
        m.size = (uint64_t)sz->number;
    }
    *out = m;
    return true;
}

CheckResult Evaluate(const Manifest& m, const Config& cfg) {
    CheckResult r;
    r.manifest = m;
    SemVer::Version current;
    if (!SemVer::Parse(cfg.currentVersion, &current)) {
        r.status = Status::Error;
        r.error = L"This build has an invalid version number.";
        return r;
    }
    // A stable install never takes a beta, even if one was published as "latest" by mistake.
    if ((cfg.channel != "beta" && (m.channel == "beta" || m.parsed.IsPrerelease())) ||
        SemVer::Compare(m.parsed, current) <= 0) {
        r.status = Status::UpToDate;
        return r;
    }
    if (!m.minimumSupportedVersion.empty()) {
        SemVer::Version min;
        if (SemVer::Parse(m.minimumSupportedVersion, &min) && SemVer::Compare(current, min) < 0) {
            r.status = Status::ManualRequired;
            return r;
        }
    }
    r.status = (!cfg.manual && cfg.skippedVersion == m.version) ? Status::Skipped : Status::Available;
    return r;
}

std::wstring StableManifestUrl(const std::wstring& repo) {
    return L"https://github.com/" + repo + L"/releases/latest/download/release-manifest.json";
}

std::wstring ReleasesApiUrl(const std::wstring& repo) {
    return L"https://api.github.com/repos/" + repo + L"/releases?per_page=20";
}

std::wstring PickManifestFromReleases(const std::string& json, std::wstring* err) {
    JsonLite::Value root;
    std::string jerr;
    if (!JsonLite::Parse(json, &root, &jerr) || !root.IsArray()) {
        if (err) *err = L"Unexpected response from GitHub: " + W(jerr);
        return {};
    }
    for (const auto& rel : root.array) {  // GitHub lists newest first
        const JsonLite::Value* draft = rel.Get("draft");
        if (draft && draft->type == JsonLite::Value::Type::Bool && draft->boolean) continue;
        const JsonLite::Value* assets = rel.Get("assets");
        if (!assets || !assets->IsArray()) continue;
        for (const auto& a : assets->array) {
            const std::string* name = Str(a, "name");
            const std::string* url = Str(a, "browser_download_url");
            if (name && url && *name == "release-manifest.json") {
                std::wstring w = W(*url);
                if (Http::HostOf(w) == L"github.com") return w;
            }
        }
    }
    if (err) *err = L"No published release has an update manifest yet.";
    return {};
}

CheckResult Check(Http::Transport& http, const Config& cfg, std::atomic<bool>* cancel) {
    CheckResult r;
    std::vector<std::wstring> extraHosts;
    std::wstring manifestUrl;
    if (!cfg.manifestUrl.empty()) {
        const std::wstring host = Http::HostOf(cfg.manifestUrl);
        if (host.empty()) {
            r.error = L"The configured update address must start with https://.";
            return r;
        }
        manifestUrl = cfg.manifestUrl;
        extraHosts.push_back(host);
    } else if (cfg.repo.empty()) {
        r.status = Status::NotConfigured;
        r.error = L"Update checks are not configured for this build.";
        return r;
    } else if (cfg.channel == "beta") {
        Http::Request req;
        req.url = ReleasesApiUrl(cfg.repo);
        req.headers = {ApiHeaders()};
        req.maxBytes = kMaxApiBytes;
        Http::Response resp = http.Get(req, cancel);
        if (!resp.error.empty() || resp.status != 200) {
            r.error = !resp.error.empty() ? resp.error : L"GitHub returned HTTP " + std::to_wstring(resp.status) + L".";
            return r;
        }
        manifestUrl = PickManifestFromReleases(resp.body, &r.error);
        if (manifestUrl.empty()) return r;
    } else {
        manifestUrl = StableManifestUrl(cfg.repo);
    }

    Http::Request req;
    req.url = manifestUrl;
    req.maxBytes = kMaxManifestBytes;
    Http::Response resp = http.Get(req, cancel);
    if (!resp.error.empty()) {
        r.error = resp.error;
        return r;
    }
    if (resp.status == 404) {
        r.error = L"No release with an update manifest has been published yet.";
        return r;
    }
    if (resp.status != 200) {
        r.error = L"The update server returned HTTP " + std::to_wstring(resp.status) + L".";
        return r;
    }
    Manifest m;
    if (!ParseManifest(resp.body, &m, &r.error, extraHosts)) return r;
    return Evaluate(m, cfg);
}

std::wstring InstallerFileName(const Manifest& m) {
    return L"DynamicIsland-Setup-" + W(m.version) + L".exe";
}

std::wstring UpdatesDir() {
    std::wstring dir = Shim_ConfigDir() + L"updates\\";
    FileUtil::EnsureDirectory(dir);
    return dir;
}

void RemoveOtherDownloads(const std::wstring& dir, const std::wstring& keepFile) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"DynamicIsland-Setup-*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring name = fd.cFileName;
        if (_wcsicmp(name.c_str(), keepFile.c_str()) != 0 && _wcsicmp(name.c_str(), (keepFile + L".partial").c_str()) != 0)
            DeleteFileW((dir + name).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

DownloadResult Download(Http::Transport& http, const Manifest& m, const std::wstring& dir,
                        Http::Progress progress, std::atomic<bool>* cancel) {
    DownloadResult r;
    const std::wstring finalPath = dir + InstallerFileName(m);
    const std::wstring partial = finalPath + L".partial";

    // Already downloaded and verified earlier: never fetch the same update twice.
    if (FileUtil::Exists(finalPath)) {
        if (CryptoUtil::Sha256File(finalPath) == m.sha256) {
            r.ok = true;
            r.path = finalPath;
            return r;
        }
        DeleteFileW(finalPath.c_str());
    }

    uint64_t have = 0;
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (GetFileAttributesExW(partial.c_str(), GetFileExInfoStandard, &fa))
        have = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    if (m.size && have >= m.size) have = 0;  // stale or complete-but-unverified: start over

    HANDLE f = CreateFileW(partial.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           have ? OPEN_EXISTING : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        r.error = L"Cannot write the download: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    LARGE_INTEGER zero{};
    SetFilePointerEx(f, zero, nullptr, FILE_END);

    Http::Request req;
    req.url = m.downloadUrl;
    req.rangeStart = have;
    req.maxBytes = m.size ? m.size : kMaxInstallerBytes;
    req.sink = [&](const char* data, size_t n) {
        DWORD w = 0;
        return WriteFile(f, data, (DWORD)n, &w, nullptr) && w == n;
    };
    req.progress = progress;
    Http::Response resp;
    for (int attempt = 0; attempt < 2; ++attempt) {
        resp = http.Get(req, cancel);
        // 200 to a Range request: the server ignored the range (no body was
        // delivered, see Http::Transport). 416: the range is unusable. Start over.
        if (req.rangeStart > 0 && (resp.status == 200 || resp.status == 416) && resp.error.empty()) {
            SetFilePointerEx(f, zero, nullptr, FILE_BEGIN);
            SetEndOfFile(f);
            req.rangeStart = 0;
            continue;
        }
        break;
    }
    FlushFileBuffers(f);
    CloseHandle(f);

    if (resp.cancelled) {
        r.cancelled = true;
        r.error = L"Download cancelled. It will resume next time.";
        return r;
    }
    if (!resp.error.empty() || (resp.status != 200 && resp.status != 206)) {
        std::wstring e = resp.error;
        if (!e.empty() && e.back() != L'.') e += L'.';
        r.error = !resp.error.empty() ? e + L" Try again later; the download resumes where it stopped."
                                      : L"The download server returned HTTP " + std::to_wstring(resp.status) + L".";
        return r;
    }

    std::wstring herr;
    const std::string actual = CryptoUtil::Sha256File(partial, &herr);
    if (m.size) {
        GetFileAttributesExW(partial.c_str(), GetFileExInfoStandard, &fa);
        const uint64_t got = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        if (got != m.size) {
            DeleteFileW(partial.c_str());
            r.error = L"The download has the wrong size and was deleted.";
            return r;
        }
    }
    if (actual.empty() || actual != m.sha256) {
        DeleteFileW(partial.c_str());
        r.error = L"The download failed its SHA-256 check and was deleted. It was not run.";
        App_Log(L"Update: SHA-256 mismatch for %s (expected %S, got %S).", InstallerFileName(m).c_str(),
               m.sha256.c_str(), actual.c_str());
        return r;
    }
    if (!MoveFileExW(partial.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        r.error = L"Cannot finish the download: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    r.ok = true;
    r.path = finalPath;
    return r;
}

bool DefaultLauncher(const std::wstring& exe, const std::wstring& args, std::wstring* err) {
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        if (err) *err = L"Could not start the installer: " + FileUtil::LastErrorText(GetLastError());
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

LaunchResult VerifyAndLaunch(const std::wstring& installer, const std::string& sha256, const Launcher& launch) {
    LaunchResult r;
    // Deny writers and deleters until the installer process has been created, so
    // the bytes that were hashed are the bytes that run.
    HANDLE f = CreateFileW(installer.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        r.error = L"Cannot open the downloaded installer: " + FileUtil::LastErrorText(GetLastError());
        return r;
    }
    std::wstring herr;
    const std::string actual = CryptoUtil::Sha256Handle(f, &herr);
    if (actual.empty() || actual != sha256) {
        CloseHandle(f);
        DeleteFileW(installer.c_str());
        r.error = L"The installer changed after it was downloaded, so it was deleted and not run.";
        return r;
    }
    wchar_t self[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    const CryptoUtil::SignatureInfo selfSig = CryptoUtil::VerifyAuthenticode(self);
    const CryptoUtil::SignatureInfo instSig = CryptoUtil::VerifyAuthenticode(installer);
    std::wstring why;
    if (!CryptoUtil::InstallerSignatureAcceptable(selfSig, instSig, &why)) {
        CloseHandle(f);
        DeleteFileW(installer.c_str());
        r.error = why + L" The installer was deleted and not run.";
        return r;
    }
    const std::wstring log = installer.substr(0, installer.find_last_of(L'\\') + 1) + L"install.log";
    r.ok = launch(installer, InstallerArguments(log), &r.error);
    CloseHandle(f);
    return r;
}

std::wstring InstallerArguments(const std::wstring& logPath) {
    return L"/SILENT /SP- /SUPPRESSMSGBOXES /NORESTART /RELAUNCH /LOG=\"" + logPath + L"\"";
}

}  // namespace Update
