// update_ui.cpp — see update_ui.h.
#include "update_ui.h"

#include <commctrl.h>
#include <shellapi.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

#include "UpdateManager.h"
#include "file_util.h"
#include "ui_util.h"
#include "version.h"
#include "app_shim.h"

std::string DiFullVersion();  // version_check.cpp

namespace UpdateUi {
namespace {

constexpr UINT WM_CHECK_DONE = WM_APP + 1;   // wParam: manual, lParam: CheckResult*
constexpr UINT WM_DL_PROGRESS = WM_APP + 2;  // to dialog: wParam permille (or 0xFFFF), lParam KB received
constexpr UINT WM_DL_DONE = WM_APP + 3;      // to dialog: lParam DownloadResult*
constexpr UINT_PTR kFirstCheckTimer = 1, kPeriodicTimer = 2;
constexpr UINT kFirstCheckDelayMs = 90 * 1000;
constexpr UINT kPeriodicMs = 30 * 60 * 1000;
constexpr int kCheckEveryHours = 24, kRetryAfterFailureHours = 6, kRemindLaterHours = 72;

enum : UINT { kIdSkip = 10, kIdLater = 11, kIdUpdate = 12, kIdNotes = 13 };

struct Job {
    std::thread thread;
    std::atomic<bool> cancel{false};
    std::unique_ptr<Http::WinHttpTransport> http =
        std::make_unique<Http::WinHttpTransport>(L"DynamicIslandForWindows/" DI_VERSION_WSTRING L" (updater)");
    void Stop() {
        cancel = true;
        http->Abort();
        if (thread.joinable()) thread.join();
    }
};

HWND g_msgWnd = nullptr;
BalloonFn g_balloon = nullptr;
std::unique_ptr<Job> g_checkJob;
HWND g_checkOwner = nullptr;

bool g_hasPending = false;
Update::CheckResult g_pending;

struct DialogState {
    Update::CheckResult result;
    HWND dlg = nullptr, status = nullptr, progress = nullptr, skip = nullptr, later = nullptr, update = nullptr;
    std::unique_ptr<Job> download;
    bool downloading = false, installing = false, closeAfterCancel = false;
};
DialogState* g_dialog = nullptr;

// ── Settings / runtime helpers ───────────────────────────────────────────────
std::string SettingUtf8(const wchar_t* key, const char* def = "") {
    const wchar_t* v = App_GetStringSetting(key);
    std::string out = (v && *v) ? FileUtil::WideToUtf8(v) : def;
    App_FreeStringSetting(v);
    return out;
}

int NowHours() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    constexpr unsigned long long k2020 = 132223104000000000ULL;  // 2020-01-01T00:00:00Z as FILETIME
    return (int)((u.QuadPart - k2020) / 36000000000ULL);
}

std::wstring HoursToLocalDate(int hours) {
    ULARGE_INTEGER u;
    u.QuadPart = 132223104000000000ULL + (unsigned long long)hours * 36000000000ULL;
    FILETIME ft{u.LowPart, u.HighPart}, local;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&ft, &local);
    FileTimeToSystemTime(&local, &st);
    wchar_t buf[64] = {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, buf, 64, nullptr);
    return buf;
}

Update::Config MakeConfig(bool manual) {
    Update::Config cfg;
    cfg.currentVersion = DiFullVersion();
    cfg.channel = SettingUtf8(L"Updates.Channel", DI_RELEASE_CHANNEL);
    if (cfg.channel != "beta") cfg.channel = "stable";
    cfg.skippedVersion = SettingUtf8(L"Updates.SkippedVersion");
    cfg.repo = DI_UPDATE_REPO;
    cfg.manifestUrl = FileUtil::Utf8ToWide(SettingUtf8(L"Updates.ManifestUrl"));
    cfg.manual = manual;
    return cfg;
}

const wchar_t* StatusName(Update::Status s) {
    switch (s) {
        case Update::Status::UpToDate: return L"up to date";
        case Update::Status::Available: return L"update available";
        case Update::Status::Skipped: return L"skipped by user";
        case Update::Status::ManualRequired: return L"manual update required";
        case Update::Status::NotConfigured: return L"not configured";
        case Update::Status::Error: return L"error";
    }
    return L"";
}

std::wstring ReleasesPage(const Update::Manifest& m) {
    if (!m.releaseNotesUrl.empty()) return m.releaseNotesUrl;
    return L"https://github.com/" + std::wstring(DI_UPDATE_REPO) + L"/releases";
}

void OpenUrl(HWND owner, const std::wstring& url) {
    if (Http::IsHttpsUrl(url)) ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ── Dialog ───────────────────────────────────────────────────────────────────
HWND Child(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h,
           UINT id = 0, DWORD ex = 0, bool bold = false) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
                             (HMENU)(UINT_PTR)id, nullptr, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)UiUtil::UiFont(bold), TRUE);
    return c;
}

void SetStatus(DialogState* s, const std::wstring& text) { SetWindowTextW(s->status, text.c_str()); }

void SetIdleButtons(DialogState* s, const wchar_t* updateText) {
    EnableWindow(s->skip, TRUE);
    EnableWindow(s->update, TRUE);
    EnableWindow(s->later, TRUE);
    SetWindowTextW(s->update, updateText);
    SetWindowTextW(s->later, L"Remind me later");
}

void StartDownload(DialogState* s) {
    s->downloading = true;
    EnableWindow(s->skip, FALSE);
    EnableWindow(s->update, FALSE);
    SetWindowTextW(s->later, L"Cancel");
    ShowWindow(s->progress, SW_SHOW);
    SendMessageW(s->progress, PBM_SETPOS, 0, 0);
    SetStatus(s, L"Downloading...");
    App_Log(L"Update: downloading %S.", s->result.manifest.version.c_str());

    s->download = std::make_unique<Job>();
    Job* job = s->download.get();
    const Update::Manifest m = s->result.manifest;
    HWND dlg = s->dlg;
    job->thread = std::thread([job, m, dlg] {
        int lastPermille = -1;
        auto progress = [&](uint64_t got, uint64_t total) {
            int permille = total ? (int)(got * 1000 / total) : 0xFFFF;
            if (permille != lastPermille) {
                lastPermille = permille;
                PostMessageW(dlg, WM_DL_PROGRESS, (WPARAM)permille, (LPARAM)(got / 1024));
            }
        };
        auto* r = new Update::DownloadResult(Update::Download(*job->http, m, Update::UpdatesDir(), progress, &job->cancel));
        if (!PostMessageW(dlg, WM_DL_DONE, 0, (LPARAM)r)) delete r;
    });
}

void OnDownloadDone(DialogState* s, Update::DownloadResult* r) {
    std::unique_ptr<Update::DownloadResult> res(r);
    if (s->download && s->download->thread.joinable()) s->download->thread.join();
    s->downloading = false;
    if (s->closeAfterCancel) {
        DestroyWindow(s->dlg);
        return;
    }
    if (!res->ok) {
        ShowWindow(s->progress, SW_HIDE);
        SetStatus(s, res->error);
        SetIdleButtons(s, res->cancelled ? L"Update now" : L"Retry");
        App_Log(L"Update: download not completed (%s).", res->error.c_str());
        return;
    }
    SetStatus(s, L"Verifying the download...");
    UpdateWindow(s->dlg);
    Update::LaunchResult lr = Update::VerifyAndLaunch(res->path, s->result.manifest.sha256, Update::DefaultLauncher);
    if (!lr.ok) {
        ShowWindow(s->progress, SW_HIDE);
        SetStatus(s, lr.error);
        SetIdleButtons(s, L"Retry");
        App_Log(L"Update: not installed (%s).", lr.error.c_str());
        return;
    }
    Update::RemoveOtherDownloads(Update::UpdatesDir(), Update::InstallerFileName(s->result.manifest));
    App_Log(L"Update: verified installer started for %S.", s->result.manifest.version.c_str());
    s->installing = true;
    EnableWindow(s->skip, FALSE);
    EnableWindow(s->update, FALSE);
    EnableWindow(s->later, FALSE);
    SetStatus(s, L"Verified. Installing now: Dynamic Island will close and restart in a moment.");
}

LRESULT CALLBACK DialogProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    DialogState* s = (DialogState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE: {
            s = (DialogState*)((CREATESTRUCTW*)lp)->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)s);
            s->dlg = hwnd;
            const Update::Manifest& m = s->result.manifest;
            const bool manual = s->result.status == Update::Status::ManualRequired;
            const std::wstring ver = FileUtil::Utf8ToWide(m.version);
            Child(hwnd, L"STATIC", manual ? L"A manual update is needed" : L"An update is available", 0, 16, 12, 480, 26, 0, 0, true);
            std::wstring line = manual
                ? L"Version " + ver + L" can't be installed automatically from version " + FileUtil::Utf8ToWide(DiFullVersion()) +
                  L". Download it from the release page."
                : L"Dynamic Island " + ver + L" is ready to install. You have version " + FileUtil::Utf8ToWide(DiFullVersion()) + L".";
            Child(hwnd, L"STATIC", line.c_str(), 0, 16, 44, 488, 34);
            std::wstring meta = L"Released " + FileUtil::Utf8ToWide(m.releaseDate) + L"  -  " +
                                FileUtil::Utf8ToWide(m.channel) + L" channel";
            Child(hwnd, L"STATIC", meta.c_str(), 0, 16, 80, 488, 18);
            std::wstring notes = m.notes.empty() ? L"No summary was included with this release. Use \"View release notes\" for details."
                                                 : m.notes;
            std::wstring crlf;
            for (wchar_t c : notes) {
                if (c == L'\n' && (crlf.empty() || crlf.back() != L'\r')) crlf += L'\r';
                crlf += c;
            }
            Child(hwnd, L"EDIT", crlf.c_str(), ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 16, 104, 488,
                  120, 0, WS_EX_CLIENTEDGE);
            Child(hwnd, L"BUTTON", L"View release notes", WS_TABSTOP, 16, 232, 150, 26, kIdNotes);
            s->progress = Child(hwnd, PROGRESS_CLASSW, L"", 0, 16, 268, 488, 14);
            SendMessageW(s->progress, PBM_SETRANGE32, 0, 1000);
            ShowWindow(s->progress, SW_HIDE);
            s->status = Child(hwnd, L"STATIC", manual ? L"" : L"Dynamic Island will close and restart to finish the update. Your settings are kept.",
                              0, 16, 288, 488, 36);
            s->skip = Child(hwnd, L"BUTTON", L"Skip this version", WS_TABSTOP, 16, 332, 130, 28, kIdSkip);
            s->later = Child(hwnd, L"BUTTON", manual ? L"Close" : L"Remind me later", WS_TABSTOP, 252, 332, 120, 28, kIdLater);
            s->update = Child(hwnd, L"BUTTON", manual ? L"Open release page" : L"Update now", WS_TABSTOP | BS_DEFPUSHBUTTON,
                              380, 332, 124, 28, kIdUpdate);
            return 0;
        }
        case WM_COMMAND: {
            if (!s) return 0;
            const bool manual = s->result.status == Update::Status::ManualRequired;
            switch (LOWORD(wp)) {
                case kIdNotes:
                    OpenUrl(hwnd, ReleasesPage(s->result.manifest));
                    return 0;
                case kIdUpdate:
                    if (manual) {
                        OpenUrl(hwnd, ReleasesPage(s->result.manifest));
                        DestroyWindow(hwnd);
                    } else if (!s->downloading && !s->installing) {
                        StartDownload(s);
                    }
                    return 0;
                case kIdSkip:
                    App_SetStringSetting(L"Updates.SkippedVersion", FileUtil::Utf8ToWide(s->result.manifest.version).c_str());
                    App_SaveSettings();
                    g_hasPending = false;
                    App_Log(L"Update: user skipped %S.", s->result.manifest.version.c_str());
                    DestroyWindow(hwnd);
                    return 0;
                case kIdLater:
                    if (s->downloading) {
                        SetStatus(s, L"Cancelling...");
                        s->download->cancel = true;
                        s->download->http->Abort();
                        return 0;
                    }
                    if (!manual) App_SetIntValue(L"UpdateRemindAfter", NowHours() + kRemindLaterHours);
                    DestroyWindow(hwnd);
                    return 0;
            }
            return 0;
        }
        case WM_DL_PROGRESS: {
            if (!s) return 0;
            const uint64_t kb = (uint64_t)lp;
            const uint64_t total = s->result.manifest.size / 1024;
            if (wp != 0xFFFF) SendMessageW(s->progress, PBM_SETPOS, wp, 0);
            wchar_t buf[128];
            if (total) swprintf_s(buf, L"Downloading... %.1f MB of %.1f MB", kb / 1024.0, total / 1024.0);
            else swprintf_s(buf, L"Downloading... %.1f MB", kb / 1024.0);
            SetStatus(s, buf);
            return 0;
        }
        case WM_DL_DONE:
            if (!s) {
                delete (Update::DownloadResult*)lp;
                return 0;
            }
            OnDownloadDone(s, (Update::DownloadResult*)lp);
            return 0;
        case WM_CLOSE:
            if (s && s->downloading) {  // cancel first, close when the worker has stopped
                s->closeAfterCancel = true;
                s->download->cancel = true;
                s->download->http->Abort();
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (s && s->download) s->download->Stop();
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void ShowDialog(HWND owner, const Update::CheckResult& result) {
    if (g_dialog && IsWindow(g_dialog->dlg)) {
        SetForegroundWindow(g_dialog->dlg);
        return;
    }
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DialogProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101 /* IDI_APP */));
        wc.lpszClassName = L"DynamicIslandUpdateDialog";
        RegisterClassExW(&wc);
        registered = true;
    }
    DialogState state;
    state.result = result;
    g_dialog = &state;
    HWND dlg = nullptr;
    {
        UiUtil::ScopedDpiUnaware dpi;
        const int w = 536, h = 410;
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"DynamicIslandUpdateDialog", L"Dynamic Island Update",
                              WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, wa.left + (wa.right - wa.left - w) / 2,
                              wa.top + (wa.bottom - wa.top - h) / 2, w, h, owner, nullptr, inst, &state);
    }
    if (!dlg) {
        g_dialog = nullptr;
        return;
    }
    ShowWindow(dlg, SW_SHOW);
    SetForegroundWindow(dlg);
    const bool ownerWasEnabled = owner && IsWindowEnabled(owner);
    if (ownerWasEnabled) EnableWindow(owner, FALSE);
    UiUtil::RunModalLoop(dlg);
    // The loop also ends on WM_QUIT with the window still open: destroy it while
    // `state` (its GWLP_USERDATA) is still alive.
    if (IsWindow(dlg)) DestroyWindow(dlg);
    if (ownerWasEnabled && IsWindow(owner)) EnableWindow(owner, TRUE);
    if (state.download) state.download->Stop();
    g_dialog = nullptr;
}

// ── Checking ─────────────────────────────────────────────────────────────────
void StartCheck(bool manual, HWND owner) {
    if (g_checkJob) {
        if (manual) MessageBoxW(owner, L"Dynamic Island is already checking for updates.", L"Dynamic Island Update", MB_OK | MB_ICONINFORMATION);
        return;
    }
    App_SetIntValue(L"UpdateLastAttempt", NowHours());
    g_checkOwner = owner;
    g_checkJob = std::make_unique<Job>();
    Job* job = g_checkJob.get();
    const Update::Config cfg = MakeConfig(manual);
    HWND target = g_msgWnd;
    job->thread = std::thread([job, cfg, manual, target] {
        auto* r = new Update::CheckResult(Update::Check(*job->http, cfg, &job->cancel));
        if (!PostMessageW(target, WM_CHECK_DONE, manual, (LPARAM)r)) delete r;
    });
}

void OnCheckDone(bool manual, Update::CheckResult* raw) {
    std::unique_ptr<Update::CheckResult> r(raw);
    if (g_checkJob) {
        if (g_checkJob->thread.joinable()) g_checkJob->thread.join();
        g_checkJob.reset();
    }
    App_Log(L"Update check (%s): %s%s%s", manual ? L"manual" : L"automatic", StatusName(r->status),
           r->manifest.version.empty() ? L"" : (L", latest " + FileUtil::Utf8ToWide(r->manifest.version)).c_str(),
           r->error.empty() ? L"" : (L", " + r->error).c_str());
    const bool reachedServer = r->status == Update::Status::UpToDate || r->status == Update::Status::Available ||
                               r->status == Update::Status::Skipped || r->status == Update::Status::ManualRequired;
    if (reachedServer) App_SetIntValue(L"UpdateLastSuccess", NowHours());
    if (r->status == Update::Status::Available || r->status == Update::Status::ManualRequired) {
        g_pending = *r;
        g_hasPending = true;
    } else if (reachedServer) {
        g_hasPending = false;
    }

    HWND owner = g_checkOwner && IsWindow(g_checkOwner) ? g_checkOwner : nullptr;
    if (manual) {
        switch (r->status) {
            case Update::Status::Available:
            case Update::Status::ManualRequired:
                ShowDialog(owner, *r);
                break;
            case Update::Status::UpToDate:
            case Update::Status::Skipped: {
                std::wstring msg = L"You're up to date.\n\nDynamic Island " + FileUtil::Utf8ToWide(DiFullVersion()) + L" is the newest " +
                                   FileUtil::Utf8ToWide(MakeConfig(true).channel) + L" version.";
                MessageBoxW(owner, msg.c_str(), L"Dynamic Island Update", MB_OK | MB_ICONINFORMATION);
                break;
            }
            default:
                MessageBoxW(owner, (L"Could not check for updates.\n\n" + r->error).c_str(), L"Dynamic Island Update",
                            MB_OK | MB_ICONWARNING);
                break;
        }
        return;
    }
    // Automatic: notify quietly via the tray, at most until the user says "later".
    if ((r->status == Update::Status::Available || r->status == Update::Status::ManualRequired) && g_balloon &&
        NowHours() >= App_GetIntValue(L"UpdateRemindAfter", 0)) {
        std::wstring text = L"Version " + FileUtil::Utf8ToWide(r->manifest.version) +
                            L" is available. Click here to see what's new.";
        g_balloon(L"Dynamic Island update available", text.c_str());
    }
}

bool AutoCheckDue() {
    if (!App_GetIntSetting(L"Updates.AutoCheck") || !IsConfigured()) return false;
    const int now = NowHours();
    return now - App_GetIntValue(L"UpdateLastAttempt", 0) >= kRetryAfterFailureHours &&
           now - App_GetIntValue(L"UpdateLastSuccess", 0) >= kCheckEveryHours;
}

LRESULT CALLBACK MsgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kFirstCheckTimer) {
                KillTimer(hwnd, kFirstCheckTimer);
                SetTimer(hwnd, kPeriodicTimer, kPeriodicMs, nullptr);
            }
            if (!g_checkJob && AutoCheckDue()) StartCheck(false, nullptr);
            return 0;
        case WM_CHECK_DONE:
            OnCheckDone(wp != 0, (Update::CheckResult*)lp);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

bool IsConfigured() {
    return DI_UPDATE_REPO[0] != 0 || !SettingUtf8(L"Updates.ManifestUrl").empty();
}

void Start(BalloonFn balloon) {
    g_balloon = balloon;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MsgWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"DynamicIslandUpdater";
    RegisterClassExW(&wc);
    g_msgWnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (g_msgWnd) SetTimer(g_msgWnd, kFirstCheckTimer, kFirstCheckDelayMs, nullptr);
}

void Shutdown() {
    if (g_msgWnd) {
        KillTimer(g_msgWnd, kFirstCheckTimer);
        KillTimer(g_msgWnd, kPeriodicTimer);
    }
    if (g_dialog && g_dialog->download) g_dialog->download->Stop();
    if (g_checkJob) {
        g_checkJob->Stop();
        g_checkJob.reset();
    }
    if (g_msgWnd) {
        DestroyWindow(g_msgWnd);
        g_msgWnd = nullptr;
    }
}

void CheckNow(HWND owner) {
    if (!IsConfigured()) {
        MessageBoxW(owner, L"Update checks are not configured for this build of Dynamic Island.",
                    L"Dynamic Island Update", MB_OK | MB_ICONINFORMATION);
        return;
    }
    StartCheck(true, owner);
}

void ShowPending(HWND owner) {
    if (g_hasPending) ShowDialog(owner, g_pending);
    else CheckNow(owner);
}

std::wstring StatusLine() {
    if (!IsConfigured()) return L"Update checks are not configured for this build.";
    if (g_checkJob) return L"Checking for updates...";
    std::wstring line;
    const int last = App_GetIntValue(L"UpdateLastSuccess", 0);
    line = last > 0 ? L"Last checked: " + HoursToLocalDate(last) + L"." : L"Not checked yet.";
    if (g_hasPending) line += L" Version " + FileUtil::Utf8ToWide(g_pending.manifest.version) + L" is available.";
    if (!App_GetIntSetting(L"Updates.AutoCheck")) line += L" Automatic checks are off.";
    return line;
}

#ifdef _DEBUG
void DebugShowManifestFile(HWND owner, const std::wstring& path) {
    std::string json;
    std::wstring err;
    Update::Manifest m;
    if (!FileUtil::ReadAll(path, &json, 64 * 1024, &err) || !Update::ParseManifest(json, &m, &err)) {
        MessageBoxW(owner, err.c_str(), L"Debug update manifest", MB_OK | MB_ICONERROR);
        return;
    }
    Update::CheckResult r = Update::Evaluate(m, MakeConfig(true));
    if (r.status == Update::Status::Available || r.status == Update::Status::ManualRequired) ShowDialog(owner, r);
    else MessageBoxW(owner, StatusName(r.status), L"Debug update manifest", MB_OK);
}
#endif

}  // namespace UpdateUi
