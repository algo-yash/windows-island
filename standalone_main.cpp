// standalone_main.cpp — Windows entry point + tray icon for the standalone port.
//
// A normal WinMain: start the island, show a tray icon, and run
// a message loop until exit.
//
// Command line:
//   (none)        start; if already running, open the running copy's Settings
//   --autostart   started by Windows sign-in (HKCU Run); waits
//                 General.StartupDelaySeconds first, never opens Settings
//   --settings    start (or reach the running copy) and open Settings
//   --quit        ask a running copy to exit and wait up to 15 s for it.
//                 Exit code 0 = not running / exited, 2 = still running.
//                 Used by the installer and the updater.
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <string>

#include "Core/LiveActivityServer.h"
#include "Diagnostics/CrashHandler.h"
#include "Diagnostics/Logger.h"
#include "StartupManager.h"
#include "update_ui.h"
#include "resources/resource.h"
#include "version.h"
#include "app_shim.h"

// Defined in island.cpp (global scope, the island lifecycle).
BOOL AppModInit();
void AppModUninit();
void IslandToggleVisibility();
Activities::ActivityManager& IslandActivityEngine();
void IslandNotifyActivitiesChanged();

// Live Activities API (off by default). Also called from Settings > System.
void IslandSetLiveActivitiesEnabled(bool enabled) {
    if (enabled && !LiveActivityServer::IsRunning()) {
        if (!LiveActivityServer::Start(&IslandActivityEngine(), [] { IslandNotifyActivitiesChanged(); }))
            App_Log(L"Live Activities: could not start the local endpoint.");
    } else if (!enabled && LiveActivityServer::IsRunning()) {
        LiveActivityServer::Stop();
        App_Log(L"Live Activities: stopped.");
    }
}

// Defined in settings_dialog.cpp.
void ShowSettingsDialog(HINSTANCE hInstance, HWND owner);

namespace {

constexpr UINT WM_APP_TRAY = WM_APP + 100;
constexpr DWORD kQuitWaitMs = 15000;

NOTIFYICONDATAW g_nid{};
bool g_trayAdded = false;
bool g_modRunning = false;
UINT g_taskbarCreatedMsg = 0;
UINT g_activateMsg = 0;

enum ActivateAction : WPARAM { kActivateSettings = 1 };

struct Options {
    bool autostart = false;
    bool settings = false;
    bool quit = false;
    std::wstring debugManifest;  // --debug-update-manifest=<file> (debug builds only)
    bool debugCrash = false;     // --debug-crash (debug builds only)
};

// Logging, crash handling and a one-line startup record.
void StartDiagnostics() {
    const std::wstring config = Shim_ConfigDir();
    Log::Init(config + L"Logs\\");
    {
        const wchar_t* level = App_GetStringSetting(L"Diagnostics.LogLevel");
        Log::SetLevel(Log::ParseLevel(level));
        App_FreeStringSetting(level);
    }
    // Last start time, to notice a crash since then.
    const int lastStartLow = App_GetIntValue(L"LastStartLow", 0), lastStartHigh = App_GetIntValue(L"LastStartHigh", 0);
    const unsigned long long lastStart = ((unsigned long long)(unsigned)lastStartHigh << 32) | (unsigned)lastStartLow;
    CrashHandler::Install(config + L"Logs\\", App_GetIntSetting(L"Diagnostics.CrashDumps") != 0);

    // Builds before 1.4 logged to log.txt without redaction (track titles,
    // Bluetooth device names, city): remove it.
    if (DeleteFileW((config + L"log.txt").c_str()))
        Log::Write(Log::Level::Info, L"Removed the old unredacted log.txt.");

    UINT awareness = 0;
    using Fn = DPI_AWARENESS_CONTEXT(WINAPI*)();
    if (auto get = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetThreadDpiAwarenessContext")) {
        using AwFn = int(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto aw = (AwFn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetAwarenessFromDpiAwarenessContext"))
            awareness = (UINT)aw(get());
    }
    Log::Writef(Log::Level::Info, L"Start: version %s, %d monitor(s), DPI awareness %u, pid %lu.", DI_VERSION_WSTRING,
                GetSystemMetrics(SM_CMONITORS), awareness, GetCurrentProcessId());
    if (lastStart && CrashHandler::CountDumpsSince(lastStart) > 0)
        Log::Write(Log::Level::Warn, L"The previous run ended with a crash; a minidump is in the Logs folder.");
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    App_SetIntValue(L"LastStartLow", (int)now.dwLowDateTime);
    App_SetIntValue(L"LastStartHigh", (int)now.dwHighDateTime);
}

Options ParseOptions() {
    Options o;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--autostart") == 0) o.autostart = true;
        else if (_wcsicmp(argv[i], L"--settings") == 0) o.settings = true;
        else if (_wcsicmp(argv[i], L"--quit") == 0) o.quit = true;
#ifdef _DEBUG
        else if (_wcsnicmp(argv[i], L"--debug-update-manifest=", 24) == 0) o.debugManifest = argv[i] + 24;
        else if (_wcsicmp(argv[i], L"--debug-crash") == 0) o.debugCrash = true;
#endif
    }
    if (argv) LocalFree(argv);
    return o;
}

HICON LoadAppIcon(HINSTANCE inst, int cx, int cy) {
    HICON icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

void AddTrayIcon(HWND hwnd) {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    if (!g_nid.hIcon) {
        g_nid.hIcon = LoadAppIcon(GetModuleHandleW(nullptr), GetSystemMetrics(SM_CXSMICON),
                                  GetSystemMetrics(SM_CYSMICON));
    }
    swprintf_s(g_nid.szTip, L"%s %s", DI_PRODUCT_WNAME, DI_VERSION_WSTRING);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

void RemoveTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
    }
}

void StopMod() {
    if (g_modRunning) {
        g_modRunning = false;
        UpdateUi::Shutdown();
        LiveActivityServer::Stop();
        AppModUninit();
    }
}

// Tray notification ("balloon"); a click arrives as NIN_BALLOONUSERCLICK.
void ShowBalloon(const wchar_t* title, const wchar_t* text) {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    n.hBalloonIcon = g_nid.hIcon;
    wcsncpy_s(n.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(n.szInfo, text, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

void ShowTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"Show / Hide Island");
    AppendMenuW(menu, MF_STRING, 3, L"Settings...");
    AppendMenuW(menu, MF_STRING | (UpdateUi::IsConfigured() ? 0 : MF_GRAYED), 4, L"Check for updates...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 2, L"Exit");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                              pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);  // ensure the menu fully closes
    DestroyMenu(menu);
    if (cmd == 1) {
        IslandToggleVisibility();
    } else if (cmd == 2) {
        DestroyWindow(hwnd);
    } else if (cmd == 3) {
        ShowSettingsDialog(GetModuleHandleW(nullptr), hwnd);
    } else if (cmd == 4) {
        UpdateUi::CheckNow(nullptr);
    }
}

LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_taskbarCreatedMsg && g_taskbarCreatedMsg) {
        // Explorer restarted (crash, update, or it started after us at sign-in).
        g_trayAdded = false;
        AddTrayIcon(hwnd);
        return 0;
    }
    if (msg == g_activateMsg && g_activateMsg) {
        if (wParam == kActivateSettings) ShowSettingsDialog(GetModuleHandleW(nullptr), hwnd);
        return 0;
    }
    switch (msg) {
        case WM_APP_TRAY:
            if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
                ShowTrayMenu(hwnd);
            } else if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
                ShowSettingsDialog(GetModuleHandleW(nullptr), hwnd);
            } else if (LOWORD(lParam) == NIN_BALLOONUSERCLICK) {
                UpdateUi::ShowPending(nullptr);
            }
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;  // nothing unsaved: settings are written on Apply
        case WM_ENDSESSION:
            if (wParam) {
                // The process may be terminated as soon as we return.
                RemoveTrayIcon();
                StopMod();
            }
            return 0;
        case WM_DESTROY:
            RemoveTrayIcon();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Asks a running copy (this or an older version — the host window class has
// not changed) to exit, and waits for the process to end.
int QuitRunningInstance() {
    HWND host = FindWindowW(DI_HOST_WINDOW_CLASS, nullptr);
    if (!host) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(host, &pid);
    HANDLE proc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    PostMessageW(host, WM_CLOSE, 0, 0);
    DWORD wait = proc ? WaitForSingleObject(proc, kQuitWaitMs) : WAIT_FAILED;
    if (proc) CloseHandle(proc);
    if (wait == WAIT_OBJECT_0) return 0;
    return FindWindowW(DI_HOST_WINDOW_CLASS, nullptr) ? 2 : 0;
}

void ActivateRunningInstance(WPARAM action) {
    HWND host = FindWindowW(DI_HOST_WINDOW_CLASS, nullptr);
    if (!host) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(host, &pid);
    AllowSetForegroundWindow(pid);  // let it bring Settings to the front
    PostMessageW(host, g_activateMsg, action, 0);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    const Options opt = ParseOptions();
    g_activateMsg = RegisterWindowMessageW(DI_ACTIVATE_MESSAGE);

    if (opt.quit) return QuitRunningInstance();

    // Single-instance guard (matches the mutex the tool-mod launcher used).
    HANDLE mutex = CreateMutexW(nullptr, TRUE, DI_INSTANCE_MUTEX);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // A manual launch while running opens Settings in the running copy;
        // a sign-in launch stays silent.
        if (!opt.autostart) ActivateRunningInstance(kActivateSettings);
        CloseHandle(mutex);
        return 0;
    }

    // STA on the UI thread for the common file dialogs and ShellExecute.
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    StartDiagnostics();
#ifdef _DEBUG
    if (opt.debugCrash) *(volatile int*)nullptr = 0;  // exercises the crash handler
#endif

    if (opt.autostart) {
        int delay = App_GetIntSetting(L"General.StartupDelaySeconds");
        if (delay > 0) Sleep((DWORD)(delay > 120 ? 120 : delay) * 1000);
    }

    // Repairs a startup entry left pointing at a moved/reinstalled exe.
    StartupManager::ValidateStartupConfiguration();

    if (!AppModInit()) {
        App_Log(L"Startup failed: AppModInit returned FALSE.");
        if (SUCCEEDED(hrCo)) CoUninitialize();
        if (mutex) CloseHandle(mutex);
        return 1;
    }
    g_modRunning = true;

    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadAppIcon(hInstance, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    wc.lpszClassName = DI_HOST_WINDOW_CLASS;
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, DI_PRODUCT_WNAME,
                                WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, hInstance,
                                nullptr);
    if (hwnd) {
        // Hidden host window; add the tray icon manually.
        AddTrayIcon(hwnd);
        // Let the (unelevated) installer/updater reach us even if this copy
        // somehow runs at a higher integrity level.
        using Fn = BOOL(WINAPI*)(HWND, UINT, DWORD, void*);
        if (auto allow = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                             "ChangeWindowMessageFilterEx"))) {
            allow(hwnd, g_activateMsg, 1 /* MSGFLT_ALLOW */, nullptr);
            allow(hwnd, WM_CLOSE, 1, nullptr);
        }
        if (opt.settings) PostMessageW(hwnd, g_activateMsg, kActivateSettings, 0);
        UpdateUi::Start(ShowBalloon);
        IslandSetLiveActivitiesEnabled(App_GetIntSetting(L"LiveActivities.Enabled") != 0);
#ifdef _DEBUG
        if (!opt.debugManifest.empty()) UpdateUi::DebugShowManifestFile(nullptr, opt.debugManifest);
#endif
    } else {
        App_Log(L"Startup: could not create the host window (error %lu).", GetLastError());
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopMod();
    if (g_nid.hIcon) DestroyIcon(g_nid.hIcon);
    if (SUCCEEDED(hrCo)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}

// Called from the island's right-click menu (render thread): the Settings
// window belongs to the host window's thread, so ask it by message.
void IslandOpenSettings() { ActivateRunningInstance(kActivateSettings); }
