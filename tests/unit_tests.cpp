// unit_tests.cpp — tests for the standalone distribution modules.
//
// Build + run: build.bat test
// Uses a private temp folder as %LOCALAPPDATA% and a test-only registry value
// name, so it never touches the real settings or startup entry.
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include <map>
#include <thread>

#include "../Core/ActivityManager.h"
#include "../Core/LiveActivityProtocol.h"
#include "../Core/LiveActivityServer.h"
#include "../Diagnostics/DiagnosticsExport.h"
#include "../Diagnostics/Logger.h"
#include "../SettingsBackup.h"
#include "../StartupManager.h"
#include "../UpdateManager.h"
#include "../crypto_util.h"
#include "../json_lite.h"
#include "../semver.h"
#include "../file_util.h"
#include "../version.h"
#include "../app_shim.h"
#include "../zip_store.h"

namespace {

int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            ++g_pass;                                                            \
        } else {                                                                 \
            ++g_fail;                                                            \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                        \
    } while (0)

std::wstring g_tempRoot;

std::wstring ConfigDir() { return Shim_ConfigDir(); }

std::wstring Setting(const wchar_t* key) {
    const wchar_t* v = App_GetStringSetting(key);
    std::wstring s = v ? v : L"<unset>";
    App_FreeStringSetting(v);
    return s;
}

int CountFiles(const std::wstring& pattern) {
    int n = 0;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do ++n;
    while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

void TestZipRoundTrip() {
    printf("zip: round trip\n");
    std::string bin("\x00\x01\x02\xff\x00tail", 9);
    std::vector<ZipStore::Entry> in = {{"a.txt", "hello"}, {"dir/b.bin", bin}, {"\xc3\xa9t\xc3\xa9.txt", ""}};
    std::string z = ZipStore::Build(in);
    std::vector<ZipStore::Entry> out;
    std::wstring err;
    CHECK(ZipStore::Parse(z, &out, &err));
    CHECK(out.size() == 3);
    if (out.size() == 3) {
        CHECK(out[0].name == "a.txt" && out[0].data == "hello");
        CHECK(out[1].name == "dir/b.bin" && out[1].data == bin);
        CHECK(out[2].name == "\xc3\xa9t\xc3\xa9.txt" && out[2].data.empty());
    }
    CHECK(ZipStore::Crc32("123456789") == 0xCBF43926UL);  // standard check value
}

void TestZipRejects() {
    printf("zip: rejects corrupt / unsupported / unsafe input\n");
    std::vector<ZipStore::Entry> out;
    std::wstring err;
    std::string z = ZipStore::Build({{"a.txt", "hello world"}});

    std::string bad = z;
    bad[30 + 5] ^= 0x20;  // flip a data byte (local header 30 + name 5)
    CHECK(!ZipStore::Parse(bad, &out, &err) && err.find(L"CRC") != std::wstring::npos);

    std::string deflated = z;
    deflated[8] = 8;  // local header method
    size_t cd = z.find("PK\x01\x02");
    deflated[cd + 10] = 8;  // central header method
    CHECK(!ZipStore::Parse(deflated, &out, &err) && err.find(L"compressed") != std::wstring::npos);

    CHECK(!ZipStore::Parse(z.substr(0, z.size() - 5), &out, &err));
    CHECK(!ZipStore::Parse("not a zip file at all, just text..", &out, &err));
    CHECK(!ZipStore::Parse("", &out, &err));

    std::string slip = ZipStore::Build({{"aa/x.txt", "x"}});
    size_t p;
    while ((p = slip.find("aa/x.txt")) != std::string::npos) slip.replace(p, 8, "../x.txt");
    CHECK(!ZipStore::Parse(slip, &out, &err) && err.find(L"unsafe") != std::wstring::npos);

    CHECK(!ZipStore::IsSafeEntryName("../x"));
    CHECK(!ZipStore::IsSafeEntryName("/x"));
    CHECK(!ZipStore::IsSafeEntryName("a\\b"));
    CHECK(!ZipStore::IsSafeEntryName("C:x"));
    CHECK(!ZipStore::IsSafeEntryName("a//b"));
    CHECK(!ZipStore::IsSafeEntryName("a/./b"));
    CHECK(!ZipStore::IsSafeEntryName(""));
    CHECK(ZipStore::IsSafeEntryName("filetray/abc/items.dat"));
    CHECK(!ZipStore::Write(g_tempRoot + L"\\unsafe.zip", {{"../evil", "x"}}, &err));
}

void TestAtomicWrite() {
    printf("file: atomic write\n");
    std::wstring path = g_tempRoot + L"\\atomic.txt";
    std::wstring err;
    CHECK(FileUtil::WriteAtomic(path, "one", &err));
    CHECK(FileUtil::WriteAtomic(path, "two", &err));
    std::string back;
    CHECK(FileUtil::ReadAll(path, &back, 100, &err) && back == "two");
    CHECK(!FileUtil::Exists(path + L".tmp"));
    CHECK(!FileUtil::ReadAll(path, &back, 2, &err));  // over the size cap
}

void TestValidateSettings() {
    printf("backup: settings validation\n");
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(SettingsBackup::ValidateSettingsText(
            "# comment\nAppearance.Position=top-center\nThemes.PillOpacity=90\nFuture.Thing=1\n"
            "Widgets.Custom=text|Hi|there;shortcut|Calc|C:\\Windows\\System32\\calc.exe\n",
            &p, &err));
        CHECK(p.settingCount == 4);
        CHECK(p.unknownKeys.size() == 1 && p.unknownKeys[0] == L"Future.Thing");
        CHECK(p.shortcutTargets.size() == 1 && p.shortcutTargets[0] == L"C:\\Windows\\System32\\calc.exe");
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(!SettingsBackup::ValidateSettingsText("Appearance.Position=a\x01" "b\n", &p, &err));
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(!SettingsBackup::ValidateSettingsText("NoSection=1\n", &p, &err));
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(!SettingsBackup::ValidateSettingsText("Meta.SchemaVersion=99\n", &p, &err));
        CHECK(err.find(L"newer") != std::wstring::npos);
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(!SettingsBackup::ValidateSettingsText("Themes.FontFamily=" + std::string(9000, 'a') + "\n", &p, &err));
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(!SettingsBackup::ValidateSettingsText("Themes.FontFamily=\xff\xfe\n", &p, &err));  // bad UTF-8
    }
    {
        SettingsBackup::Preview p;
        std::wstring err;
        CHECK(SettingsBackup::ValidateSettingsText("Themes.A=1\nThemes.A=2\n", &p, &err));
        CHECK(!p.warnings.empty());
    }
}

void TestExportImportRestore() {
    printf("backup: export / import / restore defaults\n");
    App_SetStringSetting(L"Appearance.Position", L"bottom-left");
    App_SetStringSetting(L"Future.Unknown", L"keep-me");
    App_SaveSettings();
    App_SetIntValue(L"ManuallyHidden", 1);

    // File Tray list, opted in.
    const std::wstring trayDir = ConfigDir() + L"filetray\\user1\\";
    FileUtil::EnsureDirectory(trayDir);
    FileUtil::WriteAtomic(trayDir + L"items.dat", "C:\\file.txt\n");

    const std::wstring zip = g_tempRoot + L"\\export.zip";
    SettingsBackup::Result ex = SettingsBackup::Export(zip, true);
    CHECK(ex.ok);

    SettingsBackup::Preview p = SettingsBackup::Inspect(zip);
    CHECK(p.valid);
    CHECK(p.hasRuntime && p.hasFileTray);
    CHECK(p.appVersion == DI_VERSION_WSTRING);

    // Change everything, then import.
    App_SetStringSetting(L"Appearance.Position", L"top-right");
    App_SetStringSetting(L"Future.Unknown", L"changed");
    App_SaveSettings();
    App_SetIntValue(L"ManuallyHidden", 0);
    DeleteFileW((trayDir + L"items.dat").c_str());

    SettingsBackup::Result im = SettingsBackup::Import(zip);
    CHECK(im.ok);
    CHECK(!im.backupPath.empty() && FileUtil::Exists(im.backupPath));
    CHECK(Setting(L"Appearance.Position") == L"bottom-left");
    CHECK(Setting(L"Future.Unknown") == L"keep-me");  // unknown keys preserved
    CHECK(App_GetIntValue(L"ManuallyHidden", -1) == 1);
    std::string tray;
    CHECK(FileUtil::ReadAll(trayDir + L"items.dat", &tray, 1024) && tray == "C:\\file.txt\n");
    // The safety backup holds the pre-import state.
    SettingsBackup::Preview safety = SettingsBackup::Inspect(im.backupPath);
    CHECK(safety.valid);

    // Restore defaults.
    SettingsBackup::Result rd = SettingsBackup::RestoreDefaults();
    CHECK(rd.ok && FileUtil::Exists(rd.backupPath));
    CHECK(Setting(L"Appearance.Position") == L"<unset>");
    CHECK(App_GetIntSetting(L"Themes.PillOpacity") == 96);  // built-in default again
    CHECK(App_GetIntValue(L"ManuallyHidden", -1) == -1);
    CHECK(FileUtil::Exists(trayDir + L"items.dat"));       // File Tray untouched

    // Settings survive a "restart": a fresh read of settings.ini.
    App_SetStringSetting(L"Themes.ThemePreset", L"nord");
    App_SaveSettings();
    std::string ini;
    CHECK(FileUtil::ReadAll(ConfigDir() + L"settings.ini", &ini, 1 << 20));
    CHECK(ini.find("Themes.ThemePreset=nord") != std::string::npos);
    CHECK(ini.find("Meta.SchemaVersion=1") != std::string::npos);
}

void TestInspectRejects() {
    printf("backup: rejects foreign / newer backups\n");
    std::wstring err;
    const std::wstring foreign = g_tempRoot + L"\\foreign.zip";
    ZipStore::Write(foreign, {{"readme.txt", "hi"}}, &err);
    CHECK(!SettingsBackup::Inspect(foreign).valid);

    const std::wstring newer = g_tempRoot + L"\\newer.zip";
    ZipStore::Write(newer, {{"backup-manifest.ini", "Format=DynamicIslandSettingsBackup\nFormatVersion=1\nSchemaVersion=50\n"},
                            {"settings.ini", "Appearance.Position=top-left\n"}}, &err);
    SettingsBackup::Preview p = SettingsBackup::Inspect(newer);
    CHECK(!p.valid && p.error.find(L"newer") != std::wstring::npos);

    const std::wstring extra = g_tempRoot + L"\\extra.zip";
    ZipStore::Write(extra, {{"backup-manifest.ini", "Format=DynamicIslandSettingsBackup\nFormatVersion=1\nSchemaVersion=1\n"},
                            {"settings.ini", "Appearance.Position=top-left\n"},
                            {"filetray/x/evil.exe", "MZ"}}, &err);
    CHECK(!SettingsBackup::Inspect(extra).valid);

    const std::wstring badRuntime = g_tempRoot + L"\\badruntime.zip";
    ZipStore::Write(badRuntime, {{"backup-manifest.ini", "Format=DynamicIslandSettingsBackup\nFormatVersion=1\n"},
                                 {"settings.ini", ""},
                                 {"runtime.ini", "Pinned=abc\n"}}, &err);
    CHECK(!SettingsBackup::Inspect(badRuntime).valid);

    // A rejected import changes nothing.
    App_SetStringSetting(L"Appearance.Position", L"top-center");
    App_SaveSettings();
    CHECK(!SettingsBackup::Import(newer).ok);
    CHECK(Setting(L"Appearance.Position") == L"top-center");
}

void TestAutoBackupPrune() {
    printf("backup: automatic backups are capped at 10\n");
    for (int i = 0; i < 13; ++i) CHECK(SettingsBackup::CreateAutomaticBackup(L"test").ok);
    CHECK(CountFiles(ConfigDir() + L"backups\\auto-*.zip") == 10);
}

void SetRun(const wchar_t* name, const std::wstring& cmd) {
    HKEY k;
    RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0,
                    KEY_SET_VALUE, nullptr, &k, nullptr);
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * 2));
    RegCloseKey(k);
}

void SetApproved(const wchar_t* name, BYTE first) {
    HKEY k;
    RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                    0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr);
    BYTE data[12] = {first};
    RegSetValueExW(k, name, 0, REG_BINARY, data, sizeof(data));
    RegCloseKey(k);
}

std::wstring GetRun(const wchar_t* name) {
    wchar_t buf[1024] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", name, RRF_RT_REG_SZ,
                     nullptr, buf, &size) != ERROR_SUCCESS) {
        return L"<none>";
    }
    return buf;
}

void TestStartupManager() {
    printf("startup: HKCU Run entry (test value name)\n");
    const wchar_t* name = L"DynamicIslandForWindows_UnitTest";
    StartupManager::SetValueNameForTesting(name);
    using S = StartupManager::Status;
    std::wstring err;

    CHECK(StartupManager::DisableStartup(&err));
    CHECK(StartupManager::QueryStatus().status == S::Disabled);
    CHECK(!StartupManager::IsStartupEnabled());
    CHECK(StartupManager::DisableStartup(&err));  // idempotent

    CHECK(StartupManager::EnableStartup(&err));
    CHECK(StartupManager::IsStartupEnabled());
    const std::wstring cmd = GetRun(name);
    CHECK(cmd == StartupManager::BuildCommandLine());
    CHECK(cmd.front() == L'"' && cmd.find(L"\" --autostart") != std::wstring::npos);
    CHECK(StartupManager::EnableStartup(&err));  // no duplicate: same single value
    CHECK(GetRun(name) == cmd);

    SetApproved(name, 0x03);  // user disabled it in Task Manager
    CHECK(StartupManager::QueryStatus().status == S::DisabledByUser);
    CHECK(StartupManager::ValidateStartupConfiguration() == S::DisabledByUser);  // respects the user's choice
    CHECK(StartupManager::EnableStartup(&err));
    CHECK(StartupManager::QueryStatus().status == S::Enabled);
    SetApproved(name, 0x02);
    CHECK(StartupManager::QueryStatus().status == S::Enabled);

    SetRun(name, L"\"C:\\Nonexistent\\Old Install\\dynamic-island.exe\" --autostart");  // moved install
    CHECK(StartupManager::ValidateStartupConfiguration() == S::Enabled);
    CHECK(GetRun(name) == StartupManager::BuildCommandLine());

    SetRun(name, StartupManager::CurrentExePath());  // unquoted, no flag
    CHECK(StartupManager::ValidateStartupConfiguration() == S::Enabled);
    CHECK(GetRun(name) == StartupManager::BuildCommandLine());

    SetRun(name, L"\"C:\\Windows\\System32\\notepad.exe\" --autostart");  // another existing copy
    CHECK(StartupManager::QueryStatus().status == S::OtherCopy);
    CHECK(StartupManager::ValidateStartupConfiguration() == S::OtherCopy);
    CHECK(GetRun(name).find(L"notepad.exe") != std::wstring::npos);  // left alone

    CHECK(StartupManager::DisableStartup(&err));
    CHECK(GetRun(name) == L"<none>");
}

// ── Updater ──────────────────────────────────────────────────────────────────

bool V(const char* s, SemVer::Version* v) { return SemVer::Parse(s, v); }
int Cmp(const char* a, const char* b) {
    SemVer::Version x, y;
    V(a, &x);
    V(b, &y);
    return SemVer::Compare(x, y);
}

void TestSemVer() {
    printf("update: semantic versions\n");
    const char* order[] = {"1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta", "1.0.0-beta.2",
                           "1.0.0-beta.11", "1.0.0-rc.1", "1.0.0", "1.4.0", "1.4.1", "1.5.0", "2.0.0"};
    for (size_t i = 0; i + 1 < sizeof(order) / sizeof(order[0]); ++i) {
        CHECK(Cmp(order[i], order[i + 1]) < 0);
        CHECK(Cmp(order[i + 1], order[i]) > 0);
    }
    CHECK(Cmp("1.4.0+build.5", "1.4.0") == 0);
    SemVer::Version v;
    CHECK(V("v1.2.3", &v) && v.ToString() == "1.2.3");
    for (const char* bad : {"1.2", "01.2.3", "1.2.3-", "1.2.3-01", "a.b.c", "", "1.2.3.4", "1..3"}) CHECK(!V(bad, &v));
}

void TestJson() {
    printf("update: JSON parser\n");
    JsonLite::Value v;
    std::string err;
    CHECK(JsonLite::Parse("{\"a\":[1,2.5e1,true,null,{\"b\":\"x\\u00e9\\ud83d\\ude00\\n\"}],\"c\":-0}", &v, &err));
    const JsonLite::Value* a = v.Get("a");
    CHECK(a && a->IsArray() && a->array.size() == 5 && a->array[1].number == 25.0);
    if (a && a->array.size() == 5) {
        const JsonLite::Value* b = a->array[4].Get("b");
        CHECK(b && b->string == "x\xc3\xa9\xf0\x9f\x98\x80\n");
    }
    for (const char* bad : {"{\"a\":1,}", "{\"a\":\"x}", "\"\\ud83d\"", "1 2", "{a:1}", "[01]", "", "{\"a\":\"\x01\"}"})
        CHECK(!JsonLite::Parse(bad, &v, &err));
    std::string deep(40, '[');
    deep += std::string(40, ']');
    CHECK(!JsonLite::Parse(deep, &v, &err));
}

const std::string kSha(64, 'a');

std::string ManifestJson(const std::string& version, const std::string& url, const std::string& sha = kSha,
                         const std::string& extra = "", const std::string& channel = "stable") {
    return "{\"version\":\"" + version + "\",\"channel\":\"" + channel + "\",\"release_date\":\"2026-12-10\","
           "\"download_url\":\"" + url + "\",\"sha256\":\"" + sha + "\"" + extra + "}";
}

const char* kGh = "https://github.com/owner/repo/releases/download/v1.5.0/DynamicIsland-Setup-x64.exe";

void TestManifest() {
    printf("update: manifest validation\n");
    Update::Manifest m;
    std::wstring err;
    CHECK(Update::ParseManifest(ManifestJson("1.5.0", kGh, kSha,
        ",\"minimum_supported_version\":\"1.4.0\",\"release_notes_url\":\"https://github.com/owner/repo/releases/tag/v1.5.0\","
        "\"notes\":\"Line 1\\nLine 2\",\"size\":2560000"), &m, &err));
    CHECK(m.version == "1.5.0" && m.size == 2560000 && m.notes == L"Line 1\nLine 2" && m.minimumSupportedVersion == "1.4.0");
    std::string upper(64, 'A');
    CHECK(Update::ParseManifest(ManifestJson("1.5.0", kGh, upper), &m, &err) && m.sha256 == kSha);  // normalised
    CHECK(Update::ParseManifest(ManifestJson("1.5.0", "https://objects.githubusercontent.com/x/y.exe"), &m, &err));

    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", "http://github.com/a.exe"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", "https://evil.example.com/a.exe"), &m, &err));
    CHECK(err.find(L"not allowed") != std::wstring::npos);
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", "https://github.com.evil.com/a.exe"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", "https://user@github.com/a.exe"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", "https://github.com:8443/a.exe"), &m, &err));
    CHECK(Update::ParseManifest(ManifestJson("1.5.0", "https://downloads.example.com/a.exe"), &m, &err,
                                {L"downloads.example.com"}));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", kGh, "abc"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", kGh, std::string(64, 'g')), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5", kGh), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", kGh, kSha, "", "nightly"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", kGh, kSha, ",\"size\":-1"), &m, &err));
    CHECK(!Update::ParseManifest(ManifestJson("1.5.0", kGh, kSha, ",\"release_notes_url\":\"http://x.com\""), &m, &err));
    CHECK(!Update::ParseManifest("{\"version\":\"1.5.0\"}", &m, &err));
    CHECK(!Update::ParseManifest("[]", &m, &err));
    CHECK(!Update::ParseManifest(std::string(70000, ' '), &m, &err));
    std::string badDate = ManifestJson("1.5.0", kGh);
    badDate.replace(badDate.find("2026-12-10"), 10, "2026-13-40");
    CHECK(!Update::ParseManifest(badDate, &m, &err));
}

void TestEvaluate() {
    printf("update: version decisions\n");
    auto eval = [](const std::string& version, const std::string& channel, const std::string& cfgChannel,
                   const std::string& skipped, bool manual, const std::string& extra = "") {
        Update::Manifest m;
        std::wstring err;
        Update::ParseManifest(ManifestJson(version, kGh, kSha, extra, channel), &m, &err);
        Update::Config cfg;
        cfg.currentVersion = "1.4.0";
        cfg.channel = cfgChannel;
        cfg.skippedVersion = skipped;
        cfg.manual = manual;
        return Update::Evaluate(m, cfg).status;
    };
    using S = Update::Status;
    CHECK(eval("1.5.0", "stable", "stable", "", false) == S::Available);
    CHECK(eval("1.4.0", "stable", "stable", "", false) == S::UpToDate);
    CHECK(eval("1.3.9", "stable", "stable", "", false) == S::UpToDate);
    CHECK(eval("1.5.0-beta.1", "beta", "stable", "", false) == S::UpToDate);   // stable never takes a beta
    CHECK(eval("1.5.0-beta.1", "stable", "stable", "", false) == S::UpToDate); // even if mislabelled
    CHECK(eval("1.5.0", "beta", "stable", "", false) == S::UpToDate);
    CHECK(eval("1.5.0-beta.1", "beta", "beta", "", false) == S::Available);
    CHECK(eval("1.5.0", "stable", "beta", "", false) == S::Available);          // beta users get stable too
    CHECK(eval("1.5.0", "stable", "stable", "1.5.0", false) == S::Skipped);
    CHECK(eval("1.5.0", "stable", "stable", "1.5.0", true) == S::Available);    // manual check ignores skip
    CHECK(eval("1.6.0", "stable", "stable", "1.5.0", false) == S::Available);   // skip is per version
    CHECK(eval("2.0.0", "stable", "stable", "", false, ",\"minimum_supported_version\":\"1.4.5\"") == S::ManualRequired);
    CHECK(eval("2.0.0", "stable", "stable", "", false, ",\"minimum_supported_version\":\"1.4.0\"") == S::Available);
}

// Serves canned responses; honours the Http::Transport contract.
struct FakeTransport : Http::Transport {
    struct Route {
        int status = 200;
        std::string body;
        bool honourRange = true;
        size_t failAfter = (size_t)-1;  // simulate a dropped connection after N body bytes
    };
    std::map<std::wstring, Route> routes;
    std::vector<std::pair<std::wstring, uint64_t>> requests;  // url, rangeStart

    Http::Response Get(const Http::Request& req, std::atomic<bool>* cancel) override {
        requests.push_back({req.url, req.rangeStart});
        Http::Response r;
        if (!Http::IsHttpsUrl(req.url)) {
            r.error = L"Refusing a non-HTTPS URL.";
            return r;
        }
        if (cancel && cancel->load()) {
            r.cancelled = true;
            r.error = L"Cancelled.";
            return r;
        }
        auto it = routes.find(req.url);
        if (it == routes.end()) {
            r.status = 404;
            return r;
        }
        const Route& rt = it->second;
        r.status = rt.status;
        if (rt.status != 200) return r;
        if (req.rangeStart > 0 && !rt.honourRange) return r;  // 200, body not delivered
        const size_t start = (size_t)req.rangeStart;
        if (start > 0) {
            r.status = 206;
            r.partial = true;
        }
        r.totalSize = rt.body.size();
        std::string data = rt.body.substr(std::min(start, rt.body.size()));
        if (data.size() + start > req.maxBytes) {
            r.error = L"The response is larger than allowed.";
            return r;
        }
        bool dropped = false;
        if (rt.failAfter < data.size()) {
            data.resize(rt.failAfter);
            dropped = true;
        }
        if (req.sink) req.sink(data.data(), data.size());
        else r.body = data;
        if (req.progress) req.progress(start + data.size(), r.totalSize);
        if (dropped) r.error = L"Download interrupted.";
        return r;
    }
};

void TestCheckFlow() {
    printf("update: check flow (stable, beta, override, errors)\n");
    FakeTransport http;
    Update::Config cfg;
    cfg.currentVersion = "1.4.0";
    cfg.repo = L"owner/repo";
    std::atomic<bool> cancel{false};

    http.routes[Update::StableManifestUrl(L"owner/repo")] = {200, ManifestJson("1.5.0", kGh)};
    Update::CheckResult r = Update::Check(http, cfg, &cancel);
    CHECK(r.status == Update::Status::Available && r.manifest.version == "1.5.0");
    CHECK(http.requests.back().first == L"https://github.com/owner/repo/releases/latest/download/release-manifest.json");

    http.routes.clear();
    r = Update::Check(http, cfg, &cancel);
    CHECK(r.status == Update::Status::Error && r.error.find(L"No release") != std::wstring::npos);

    http.routes[Update::StableManifestUrl(L"owner/repo")] = {200, "{not json"};
    r = Update::Check(http, cfg, &cancel);
    CHECK(r.status == Update::Status::Error && r.error.find(L"Invalid update manifest") != std::wstring::npos);

    // Beta: newest non-draft release that has a manifest asset.
    cfg.channel = "beta";
    const std::wstring betaManifest = L"https://github.com/owner/repo/releases/download/v1.5.0-beta.1/release-manifest.json";
    http.routes[Update::ReleasesApiUrl(L"owner/repo")] = {200,
        "[{\"draft\":true,\"assets\":[{\"name\":\"release-manifest.json\",\"browser_download_url\":\"https://github.com/owner/repo/releases/download/v9/release-manifest.json\"}]},"
        " {\"draft\":false,\"prerelease\":true,\"assets\":[{\"name\":\"other.zip\",\"browser_download_url\":\"https://github.com/x\"},"
        "  {\"name\":\"release-manifest.json\",\"browser_download_url\":\"https://github.com/owner/repo/releases/download/v1.5.0-beta.1/release-manifest.json\"}]}]"};
    http.routes[betaManifest] = {200, ManifestJson("1.5.0-beta.1", kGh, kSha, "", "beta")};
    r = Update::Check(http, cfg, &cancel);
    CHECK(r.status == Update::Status::Available && r.manifest.version == "1.5.0-beta.1");

    // Not configured / bad override.
    cfg = Update::Config{};
    cfg.currentVersion = "1.4.0";
    CHECK(Update::Check(http, cfg, &cancel).status == Update::Status::NotConfigured);
    cfg.manifestUrl = L"http://example.com/m.json";
    CHECK(Update::Check(http, cfg, &cancel).status == Update::Status::Error);
    // Self-hosted override: its own host may serve the installer.
    cfg.manifestUrl = L"https://updates.example.com/m.json";
    http.routes[cfg.manifestUrl] = {200, ManifestJson("1.5.0", "https://updates.example.com/setup.exe")};
    CHECK(Update::Check(http, cfg, &cancel).status == Update::Status::Available);
    http.routes[cfg.manifestUrl] = {200, ManifestJson("1.5.0", "https://elsewhere.example.com/setup.exe")};
    CHECK(Update::Check(http, cfg, &cancel).status == Update::Status::Error);
}

std::string RandomBytes(size_t n, unsigned seed) {
    std::string s(n, '\0');
    for (size_t i = 0; i < n; ++i) {
        seed = seed * 1103515245u + 12345u;
        s[i] = (char)(seed >> 16);
    }
    return s;
}

void TestDownload() {
    printf("update: download, resume, verification\n");
    const std::wstring dir = g_tempRoot + L"\\updates\\";
    FileUtil::EnsureDirectory(dir);
    const std::string payload = RandomBytes(300 * 1024, 7);
    const std::wstring url = L"https://github.com/owner/repo/releases/download/v1.5.0/DynamicIsland-Setup-x64.exe";
    Update::Manifest m;
    std::wstring err;
    CHECK(Update::ParseManifest(ManifestJson("1.5.0", FileUtil::WideToUtf8(url), CryptoUtil::Sha256Hex(payload),
                                             ",\"size\":" + std::to_string(payload.size())), &m, &err));
    const std::wstring finalPath = dir + Update::InstallerFileName(m);
    std::atomic<bool> cancel{false};
    FakeTransport http;

    // Interrupted after 100 KB: partial kept, no final file.
    http.routes[url] = {200, payload, true, 100 * 1024};
    Update::DownloadResult r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(!r.ok && !FileUtil::Exists(finalPath));
    std::string part;
    CHECK(FileUtil::ReadAll(finalPath + L".partial", &part, 1 << 20) && part.size() == 100 * 1024);

    // Resume with Range from 100 KB.
    http.routes[url].failAfter = (size_t)-1;
    uint64_t lastProgress = 0;
    r = Update::Download(http, m, dir, [&](uint64_t got, uint64_t) { lastProgress = got; }, &cancel);
    CHECK(r.ok && r.path == finalPath);
    CHECK(http.requests.back().second == 100 * 1024);
    CHECK(lastProgress == payload.size());
    CHECK(CryptoUtil::Sha256File(finalPath) == m.sha256);
    CHECK(!FileUtil::Exists(finalPath + L".partial"));

    // Already verified: no second download.
    const size_t before = http.requests.size();
    r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(r.ok && http.requests.size() == before);

    // Server ignores Range: restart from zero, still correct.
    DeleteFileW(finalPath.c_str());
    FileUtil::WriteAtomic(finalPath + L".partial", payload.substr(0, 50 * 1024));
    http.routes[url].honourRange = false;
    r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(r.ok && CryptoUtil::Sha256File(finalPath) == m.sha256);
    http.routes[url].honourRange = true;

    // Tampered content: rejected, deleted, never returned.
    DeleteFileW(finalPath.c_str());
    std::string evil = payload;
    evil[1234] ^= 1;
    http.routes[url].body = evil;
    r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(!r.ok && r.error.find(L"SHA-256") != std::wstring::npos);
    CHECK(!FileUtil::Exists(finalPath) && !FileUtil::Exists(finalPath + L".partial"));

    // Larger than the manifest says: refused.
    http.routes[url].body = payload + "extra";
    r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(!r.ok && !FileUtil::Exists(finalPath));
    DeleteFileW((finalPath + L".partial").c_str());

    // Cancelled.
    http.routes[url].body = payload;
    cancel = true;
    r = Update::Download(http, m, dir, nullptr, &cancel);
    CHECK(!r.ok && r.cancelled);
    cancel = false;

    // Other downloads are cleaned up, the kept one stays.
    FileUtil::WriteAtomic(dir + L"DynamicIsland-Setup-1.4.9.exe", "old");
    r = Update::Download(http, m, dir, nullptr, &cancel);
    Update::RemoveOtherDownloads(dir, Update::InstallerFileName(m));
    CHECK(r.ok && FileUtil::Exists(finalPath) && !FileUtil::Exists(dir + L"DynamicIsland-Setup-1.4.9.exe"));
}

void TestVerifyAndLaunch() {
    printf("update: verify-and-launch\n");
    const std::wstring dir = g_tempRoot + L"\\launch\\";
    FileUtil::EnsureDirectory(dir);
    const std::string payload = RandomBytes(64 * 1024, 3);
    const std::string sha = CryptoUtil::Sha256Hex(payload);
    const std::wstring path = dir + L"DynamicIsland-Setup-1.5.0.exe";

    FileUtil::WriteAtomic(path, payload);
    bool launched = false, lockedDuringLaunch = false;
    std::wstring argsSeen;
    Update::LaunchResult lr = Update::VerifyAndLaunch(path, sha, [&](const std::wstring& exe, const std::wstring& args, std::wstring*) {
        launched = exe == path;
        argsSeen = args;
        HANDLE w = CreateFileW(exe.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        lockedDuringLaunch = (w == INVALID_HANDLE_VALUE);
        if (w != INVALID_HANDLE_VALUE) CloseHandle(w);
        return true;
    });
    CHECK(lr.ok && launched);
    CHECK(lockedDuringLaunch);  // nobody can swap the file between hash and launch
    CHECK(argsSeen.find(L"/RELAUNCH") != std::wstring::npos && argsSeen.find(L"/SILENT") != std::wstring::npos);

    std::string changed = payload;
    changed[10] ^= 1;
    FileUtil::WriteAtomic(path, changed);
    launched = false;
    lr = Update::VerifyAndLaunch(path, sha, [&](const std::wstring&, const std::wstring&, std::wstring*) {
        launched = true;
        return true;
    });
    CHECK(!lr.ok && !launched && !FileUtil::Exists(path));
}

void TestAuthenticode() {
    printf("update: Authenticode policy\n");
    using CryptoUtil::SignatureStatus;
    const std::wstring unsignedFile = g_tempRoot + L"\\unsigned.exe";
    FileUtil::WriteAtomic(unsignedFile, "MZ not really a program");
    CHECK(CryptoUtil::VerifyAuthenticode(unsignedFile).status == SignatureStatus::NotSigned);

    wchar_t local[MAX_PATH];
    GetEnvironmentVariableW(L"USERPROFILE", local, MAX_PATH);
    const std::wstring candidates[] = {std::wstring(local) + L"\\AppData\\Local\\Programs\\Inno Setup 6\\ISCC.exe",
                                       L"C:\\Program Files\\Git\\cmd\\git.exe"};
    std::wstring signedFile;
    for (const auto& c : candidates)
        if (FileUtil::Exists(c) && CryptoUtil::VerifyAuthenticode(c).status == SignatureStatus::Valid) {
            signedFile = c;
            break;
        }
    if (signedFile.empty()) {
        printf("  (skipped embedded-signature checks: no signed sample found)\n");
    } else {
        CryptoUtil::SignatureInfo s = CryptoUtil::VerifyAuthenticode(signedFile);
        CHECK(s.status == SignatureStatus::Valid && !s.signer.empty());
        std::string bytes;
        FileUtil::ReadAll(signedFile, &bytes, 64u << 20);
        bytes[bytes.size() / 3] ^= 0x55;  // tamper with signed content
        const std::wstring tampered = g_tempRoot + L"\\tampered.exe";
        FileUtil::WriteAtomic(tampered, bytes);
        CHECK(CryptoUtil::VerifyAuthenticode(tampered).status == SignatureStatus::Invalid);
    }

    CryptoUtil::SignatureInfo none, good, other, bad;
    good.status = SignatureStatus::Valid;
    good.signer = L"Publisher A";
    other.status = SignatureStatus::Valid;
    other.signer = L"Publisher B";
    bad.status = SignatureStatus::Invalid;
    CHECK(CryptoUtil::InstallerSignatureAcceptable(none, none, nullptr));    // unsigned build: SHA-256 only
    CHECK(CryptoUtil::InstallerSignatureAcceptable(none, good, nullptr));
    CHECK(!CryptoUtil::InstallerSignatureAcceptable(none, bad, nullptr));    // broken signature: never
    CHECK(CryptoUtil::InstallerSignatureAcceptable(good, good, nullptr));
    CHECK(!CryptoUtil::InstallerSignatureAcceptable(good, none, nullptr));   // signed app needs signed installer
    CHECK(!CryptoUtil::InstallerSignatureAcceptable(good, other, nullptr));  // ...from the same publisher
    CHECK(CryptoUtil::Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

// Real network (run with --network): HTTPS GET against the GitHub API.
void TestNetwork() {
    printf("network: WinHTTP against api.github.com\n");
    Http::WinHttpTransport http(L"DynamicIslandForWindows-tests");
    std::atomic<bool> cancel{false};
    Http::Request req;
    req.url = L"https://api.github.com/repos/jrsoftware/issrc/releases?per_page=2";
    req.headers = {L"Accept: application/vnd.github+json"};
    req.maxBytes = 4u << 20;
    Http::Response r = http.Get(req, &cancel);
    CHECK(r.error.empty() && r.status == 200 && !r.body.empty());
    std::wstring err;
    CHECK(Update::PickManifestFromReleases(r.body, &err).empty() && !err.empty());  // that repo has no manifest
    req.url = L"http://api.github.com/";
    CHECK(!http.Get(req, &cancel).error.empty());  // plain HTTP refused before any I/O
}

// --download <url> <file>: fetch with the real transport and print SHA-256.
int DownloadCommand(const std::wstring& url, const std::wstring& out) {
    Http::WinHttpTransport http(L"DynamicIslandForWindows-tests");
    std::atomic<bool> cancel{false};
    HANDLE f = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    Http::Request req;
    req.url = url;
    req.maxBytes = 300u << 20;
    req.sink = [&](const char* d, size_t n) {
        DWORD w;
        return WriteFile(f, d, (DWORD)n, &w, nullptr) && w == n;
    };
    Http::Response r = http.Get(req, &cancel);
    CloseHandle(f);
    printf("status=%d error=%ls total=%llu\nsha256=%s\n", r.status, r.error.c_str(), (unsigned long long)r.totalSize,
           CryptoUtil::Sha256File(out).c_str());
    return r.error.empty() && r.status == 200 ? 0 : 1;
}

// ── Activity engine ──────────────────────────────────────────────────────────
using Activities::ActivityManager;
using Activities::Lifetime;
using Activities::SourceCandidate;

enum : int { kMedia = 1, kProgress = 2, kTimer = 3, kBluetooth = 4, kVolume = 5, kNotification = 6, kExternal = 7 };

std::string Ids(const std::vector<Activities::Activity>& v) {
    std::string s;
    for (const auto& a : v) s += (s.empty() ? "" : ",") + a.id;
    return s;
}

void TestActivityEngine() {
    printf("activities: priority engine\n");
    ActivityManager m;
    // Defaults mirror island.cpp's historical order (lower = more important).
    m.SetDefaultPriority(kBluetooth, 50);
    m.SetDefaultPriority(kVolume, 70);
    m.SetDefaultPriority(kNotification, 90);
    m.SetDefaultPriority(kProgress, 110);
    m.SetDefaultPriority(kTimer, 120);
    m.SetDefaultPriority(kMedia, 130);
    m.SetDefaultPriority(kExternal, 115);

    SourceCandidate media{kMedia, "media", 0, Lifetime::Persistent, 0};
    SourceCandidate dl{kProgress, "progress", 0, Lifetime::Persistent, 0};
    SourceCandidate bt{kBluetooth, "bluetooth", 15.0, Lifetime::Transient, 15.0};
    SourceCandidate note{kNotification, "notification", 18.0, Lifetime::Transient, 18.0};

    // Music + download running.
    m.Sync({media, dl}, 1.0);
    CHECK(Ids(m.Ranked(1.0)) == "progress,media");
    // Bluetooth disconnect and a notification arrive: Bluetooth takes over, nothing is lost.
    m.Sync({media, dl, bt, note}, 10.0);
    CHECK(Ids(m.Ranked(10.0)) == "bluetooth,notification,progress,media");
    // Alerts expire: back to the previous activities.
    CHECK(Ids(m.Ranked(20.0)) == "progress,media");
    m.Sync({media, dl}, 20.0);
    CHECK(m.Size() == 2);

    // Configurable priorities.
    m.SetPriorityOverride(kMedia, 1);
    CHECK(Ids(m.Ranked(21.0)) == "media,progress");
    m.ClearPriorityOverrides();
    CHECK(m.PriorityOf(kMedia) == 130 && m.PriorityOf(999) == 1000);

    // Dismiss: hides this occurrence only; a new occurrence (new revision) shows again.
    SourceCandidate vol{kVolume, "volume", 30.0, Lifetime::Transient, 30.0};
    m.Sync({media, dl, vol}, 25.0);
    CHECK(m.Ranked(25.0).front().id == "volume");
    CHECK(m.Dismiss("volume"));
    CHECK(Ids(m.Ranked(25.5)) == "progress,media");
    m.Sync({media, dl, vol}, 26.0);
    CHECK(Ids(m.Ranked(26.0)) == "progress,media");  // same occurrence stays dismissed
    vol.revision = vol.expiresAt = 40.0;
    m.Sync({media, dl, vol}, 27.0);
    CHECK(m.Ranked(27.0).front().id == "volume");  // new volume change resurfaces
    CHECK(!m.Dismiss("media"));                     // persistent work cannot be dismissed

    // Suspend / resume.
    CHECK(m.Suspend("progress"));
    CHECK(Ids(m.Ranked(28.0)) == "volume,media");
    CHECK(m.Resume("progress"));
    CHECK(Ids(m.Ranked(28.0)) == "volume,progress,media");

    // Posted (external) activities: lifecycle and expiry.
    Activities::Activity ext;
    ext.id = "build-001";
    ext.type = kExternal;
    ext.title = "Building";
    ext.progress = 10;
    ext.lifetime = Lifetime::Persistent;
    CHECK(m.Post(ext, 29.0));
    CHECK(Ids(m.Ranked(29.0)) == "volume,progress,build-001,media");
    CHECK(m.Update("build-001", "Building", "Release", 67, 0, 30.0));
    auto ranked = m.Ranked(30.0);
    CHECK(ranked.size() == 4 && ranked[2].progress == 67 && ranked[2].subtitle == "Release");
    m.Sync({media, dl}, 31.0);  // source sync leaves posted activities alone
    CHECK(Ids(m.Ranked(31.0)) == "progress,build-001,media");
    CHECK(!m.Update("media", "x", "y", 1, 0, 31.0));  // cannot hijack a built-in
    Activities::Activity clash = ext;
    clash.id = "media";
    CHECK(!m.Post(clash, 31.0));
    CHECK(m.Complete("build-001") && !m.Cancel("build-001"));
    Activities::Activity temp = ext;
    temp.id = "toast";
    temp.lifetime = Lifetime::Transient;
    temp.expiresAt = 35.0;
    CHECK(m.Post(temp, 32.0));
    CHECK(m.Ranked(34.0).size() == 3);
    CHECK(m.Ranked(36.0).size() == 2 && m.Size() == 2);  // expired posted activity purged

    // Ties: most recently updated first.
    ActivityManager t;
    t.SetDefaultPriority(1, 10);
    t.Sync({{1, "a", 0, Lifetime::Persistent, 0}}, 1.0);
    t.Sync({{1, "a", 0, Lifetime::Persistent, 0}, {1, "b", 0, Lifetime::Persistent, 0}}, 2.0);
    CHECK(Ids(t.Ranked(3.0)) == "b,a");

    // Bounded: capacity 3, persistent work is never evicted, less important transients are.
    ActivityManager small(3);
    small.SetDefaultPriority(1, 10);
    small.SetDefaultPriority(2, 50);
    small.SetDefaultPriority(3, 90);
    small.Sync({{1, "p1", 0, Lifetime::Persistent, 0}, {1, "p2", 0, Lifetime::Persistent, 0},
                {3, "low", 99, Lifetime::Transient, 99}}, 1.0);
    Activities::Activity urgent;
    urgent.id = "urgent";
    urgent.type = 2;
    CHECK(small.Post(urgent, 2.0));                     // evicts "low"
    CHECK(Ids(small.Ranked(2.0)) == "p1,p2,urgent");
    Activities::Activity unimportant = urgent;
    unimportant.id = "x";
    unimportant.type = 3;
    CHECK(!small.Post(unimportant, 3.0));               // would only evict more important work
    CHECK(small.Size() == 3);

    // Behaviour preservation: with strictly increasing default priorities in the
    // old if-chain order, every subset of the 14 built-in sources ranks exactly
    // in if-chain order (the old ChooseActivities() result).
    {
        const int kCount = 14;
        bool allMatch = true;
        for (int mask = 1; mask < (1 << kCount) && allMatch; ++mask) {
            ActivityManager e;
            std::vector<SourceCandidate> live;
            std::string expected;
            for (int i = 0; i < kCount; ++i) {
                e.SetDefaultPriority(100 + i, (i + 1) * 10);
                if (mask & (1 << i)) {
                    const bool persistent = i >= 11;  // progress, timer, media
                    live.push_back({100 + i, "k" + std::to_string(i), persistent ? 0 : 50.0,
                                    persistent ? Lifetime::Persistent : Lifetime::Transient, persistent ? 0 : 50.0});
                    expected += (expected.empty() ? "" : ",") + ("k" + std::to_string(i));
                }
            }
            std::reverse(live.begin(), live.end());  // input order must not matter
            e.Sync(live, (double)(mask % 7));
            allMatch = Ids(e.Ranked(10.0)) == expected;
        }
        CHECK(allMatch);
    }

    // Concurrency: render thread and window thread both sync/rank.
    ActivityManager shared;
    std::thread a([&] { for (int i = 0; i < 20000; ++i) shared.Sync({media, dl, {kVolume, "volume", i + 1.0, Lifetime::Transient, (double)i}}, i); });
    std::thread b([&] { for (int i = 0; i < 20000; ++i) shared.Ranked(i); });
    a.join();
    b.join();
    CHECK(shared.Size() == 3);
}

// ── Live Activities API ──────────────────────────────────────────────────────
void TestLiveProtocol() {
    printf("live activities: protocol\n");
    ActivityManager e;
    LiveActivities::RegisterDefaultPriorities(e);
    bool changed = false;
    auto send = [&](const std::string& m, double now = 1.0) { return LiveActivities::HandleMessage(m, e, now, &changed); };

    CHECK(send("{\"op\":\"ping\"}") == "{\"ok\":true}");
    CHECK(send("{\"op\":\"create\",\"id\":\"build-001\",\"type\":\"progress\",\"title\":\"Building application\","
               "\"subtitle\":\"Release configuration\",\"progress\":67,\"priority\":2,\"persistent\":true}") == "{\"ok\":true}");
    CHECK(changed);
    auto all = e.All();
    CHECK(all.size() == 1 && all[0].id == "ext:build-001" && all[0].progress == 67 && all[0].title == "Building application");
    CHECK(e.PriorityOf(all[0].type) == LiveActivities::EnginePriorityForLevel(2));
    CHECK(send("{\"op\":\"update\",\"id\":\"build-001\",\"progress\":80}") == "{\"ok\":true}");
    all = e.All();
    CHECK(all[0].progress == 80 && all[0].subtitle == "Release configuration");  // unspecified fields kept
    CHECK(send("{\"op\":\"complete\",\"id\":\"build-001\"}") == "{\"ok\":true}");
    CHECK(e.Size() == 0);
    CHECK(send("{\"op\":\"complete\",\"id\":\"build-001\"}").find("no such activity") != std::string::npos);
    CHECK(send("{\"op\":\"update\",\"id\":\"nope\",\"progress\":1}").find("no such activity") != std::string::npos);

    // Transient alert with TTL.
    CHECK(send("{\"op\":\"create\",\"id\":\"toast\",\"title\":\"Done\",\"persistent\":false,\"ttl_seconds\":5}", 10.0) == "{\"ok\":true}");
    CHECK(e.Ranked(14.0).size() == 1 && e.Ranked(16.0).empty());

    // Validation.
    for (const char* bad : {
             "not json", "[]", "{\"op\":\"explode\",\"id\":\"a\"}", "{\"op\":\"create\",\"id\":\"a\"}",
             "{\"op\":\"create\",\"id\":\"bad id\",\"title\":\"x\"}", "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"progress\":101}",
             "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"priority\":7}", "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"priority\":1.5}",
             "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"persistent\":\"yes\"}", "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"colour\":\"red\"}",
             "{\"op\":\"create\",\"id\":\"a\",\"title\":\"line\\nbreak\"}", "{\"op\":\"create\",\"id\":\"a\",\"title\":\"x\",\"ttl_seconds\":99999}"}) {
        CHECK(send(bad).find("\"ok\":false") != std::string::npos);
    }
    CHECK(send("{\"op\":\"create\",\"id\":\"a\",\"title\":\"" + std::string(81, 'x') + "\"}").find("\"ok\":false") != std::string::npos);
    CHECK(send("{\"op\":\"create\",\"id\":\"" + std::string(65, 'a') + "\",\"title\":\"x\"}").find("\"ok\":false") != std::string::npos);
    CHECK(send("{\"op\":\"create\",\"id\":\"utf\",\"title\":\"Caf\xc3\xa9 \xe2\x9c\x93\"}") == "{\"ok\":true}");  // UTF-8 ok
    // Cannot touch built-ins: ids are namespaced.
    e.Sync({{1, "media", 0, Lifetime::Persistent, 0}}, 1.0);
    CHECK(send("{\"op\":\"cancel\",\"id\":\"media\"}").find("no such activity") != std::string::npos);
    CHECK(e.Size() == 2);

    // Limit of 16 external activities.
    for (int i = 0; i < 20; ++i) send("{\"op\":\"create\",\"id\":\"n" + std::to_string(i) + "\",\"title\":\"t\"}");
    size_t external = 0;
    for (const auto& a : e.All()) external += a.origin == Activities::Origin::Posted;
    CHECK(external == 16);
    CHECK(send("{\"op\":\"create\",\"id\":\"n0\",\"title\":\"replace\"}") == "{\"ok\":true}");  // replacing is allowed at the limit
}

std::string PipeCall(HANDLE pipe, const std::string& msg) {
    DWORD n = 0;
    if (!WriteFile(pipe, msg.data(), (DWORD)msg.size(), &n, nullptr)) return "<write failed>";
    char buf[1024];
    if (!ReadFile(pipe, buf, sizeof(buf), &n, nullptr)) return "<read failed>";
    return std::string(buf, n);
}

HANDLE PipeConnect() {
    HANDLE h = CreateFileW(LiveActivityServer::PipeName().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD mode = PIPE_READMODE_MESSAGE;
        SetNamedPipeHandleState(h, &mode, nullptr, nullptr);
    }
    return h;
}

void TestLiveServer() {
    printf("live activities: named pipe server\n");
    ActivityManager engine;
    std::atomic<int> changes{0};
    CHECK(LiveActivityServer::Start(&engine, [&] { ++changes; }));
    CHECK(LiveActivityServer::PipeName().find(L"\\\\.\\pipe\\DynamicIslandForWindows.LiveActivities.") == 0);

    HANDLE p = PipeConnect();
    CHECK(p != INVALID_HANDLE_VALUE);
    if (p != INVALID_HANDLE_VALUE) {
        CHECK(PipeCall(p, "{\"op\":\"ping\"}") == "{\"ok\":true}");
        CHECK(PipeCall(p, "{\"op\":\"create\",\"id\":\"job\",\"title\":\"Copying files\",\"progress\":10}") == "{\"ok\":true}");
        CHECK(engine.Size() == 1 && changes.load() >= 1);
        CHECK(PipeCall(p, "{\"op\":\"bad\"}").find("\"ok\":false") != std::string::npos);
        // Oversized message is rejected, connection stays usable.
        CHECK(PipeCall(p, std::string(9000, ' ')).find("too large") != std::string::npos);
        CHECK(PipeCall(p, "{\"op\":\"ping\"}") == "{\"ok\":true}");

        // A second client is refused while one is connected.
        HANDLE second = CreateFileW(LiveActivityServer::PipeName().c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(second == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY);
        if (second != INVALID_HANDLE_VALUE) CloseHandle(second);

        // Rate limit: 30 requests at once, some must be refused.
        int limited = 0;
        for (int i = 0; i < 30; ++i) limited += PipeCall(p, "{\"op\":\"ping\"}").find("rate limit") != std::string::npos;
        CHECK(limited >= 5);
        CloseHandle(p);
    }
    // The same pipe instance serves the next client.
    Sleep(1100);  // leave the rate-limit window
    HANDLE p2 = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 50 && p2 == INVALID_HANDLE_VALUE; ++i) {
        p2 = PipeConnect();
        if (p2 == INVALID_HANDLE_VALUE) Sleep(20);
    }
    CHECK(p2 != INVALID_HANDLE_VALUE);
    if (p2 != INVALID_HANDLE_VALUE) {
        CHECK(PipeCall(p2, "{\"op\":\"complete\",\"id\":\"job\"}") == "{\"ok\":true}");
        CHECK(engine.Size() == 0);
    }
    // Stop returns promptly even with a client still connected.
    const ULONGLONG t0 = GetTickCount64();
    LiveActivityServer::Stop();
    CHECK(GetTickCount64() - t0 < 3000);
    CHECK(!LiveActivityServer::IsRunning());
    if (p2 != INVALID_HANDLE_VALUE) CloseHandle(p2);
}

// ── Diagnostics ──────────────────────────────────────────────────────────────
void TestLoggerAndExport() {
    printf("diagnostics: logger, rotation, redaction, export\n");
    const std::wstring logDir = ConfigDir() + L"Logs\\";
    Log::Init(logDir);  // the shim already did this on its first App_Log; idempotent
    CHECK(Log::Directory() == logDir);

    wchar_t profile[MAX_PATH] = {};
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
    const std::wstring redacted = Log::Redact(std::wstring(L"open ") + profile + L"\\Music\\a.mp3 failed");
    CHECK(redacted == L"open %USERPROFILE%\\Music\\a.mp3 failed");

    Log::SetLevel(Log::Level::Warn);
    Log::Write(Log::Level::Info, L"hidden-info-line");
    Log::Write(Log::Level::Warn, L"visible-warn-line\nwith newline");
    App_Log(L"Shim: something failed (error 5)");  // routed through the shim as WARN
    Log::SetLevel(Log::Level::Info);
    Log::Flush();
    std::string text;
    CHECK(FileUtil::ReadAll(logDir + L"dynamic-island.log", &text, 8u << 20));  // readable while open
    CHECK(text.find("hidden-info-line") == std::string::npos);
    CHECK(text.find("WARN  [") != std::string::npos && text.find("visible-warn-line with newline") != std::string::npos);
    CHECK(text.find("Shim: something failed") != std::string::npos);

    Log::SetRotationLimitForTesting(4096);
    for (int i = 0; i < 400; ++i) Log::Writef(Log::Level::Info, L"rotation filler line %d ................................", i);
    Log::SetRotationLimitForTesting(1024 * 1024);
    CHECK(FileUtil::Exists(logDir + L"dynamic-island.log.1"));
    CHECK(FileUtil::Exists(logDir + L"dynamic-island.log.5"));
    CHECK(!FileUtil::Exists(logDir + L"dynamic-island.log.6"));  // at most 5 rotated files

    const std::wstring report = DiagnosticsExport::BuildReport();
    CHECK(report.find(L"Version: " DI_VERSION_WSTRING) != std::wstring::npos);
    CHECK(report.find(L"Windows: ") != std::wstring::npos && report.find(L"monitor:") != std::wstring::npos);
    CHECK(report.find(L"Settings: valid") != std::wstring::npos);

    App_SetStringSetting(L"Modules.WeatherCity", L"SecretTown");
    App_SaveSettings();
    const std::wstring zip = g_tempRoot + L"\\diag.zip";
    std::wstring msg;
    CHECK(DiagnosticsExport::Export(zip, {}, &msg));
    std::vector<ZipStore::Entry> entries;
    std::wstring err;
    CHECK(ZipStore::Read(zip, &entries, &err));
    bool hasReport = false, hasLog = false, hasSettings = false, leaksCity = false;
    for (const auto& e : entries) {
        hasReport |= e.name == "report.txt";
        hasLog |= e.name == "logs/dynamic-island.log";
        hasSettings |= e.name == "settings.ini";
        leaksCity |= e.data.find("SecretTown") != std::string::npos;
    }
    CHECK(hasReport && hasLog && !hasSettings && !leaksCity);  // settings only with consent
    DiagnosticsExport::Options withSettings;
    withSettings.includeSettings = true;
    CHECK(DiagnosticsExport::Export(zip, withSettings, &msg));
    ZipStore::Read(zip, &entries, &err);
    hasSettings = false;
    for (const auto& e : entries) hasSettings |= e.name == "settings.ini";
    CHECK(hasSettings);
}

// --handoff <setup.exe> <version>: the real update path minus the network. The
// installer bytes are served by FakeTransport under a GitHub URL, then
// Download -> SHA-256 -> VerifyAndLaunch(DefaultLauncher) start the real
// installer, which must close the running app, upgrade and relaunch it.
int HandoffCommand(const std::wstring& setup, const std::wstring& version) {
    std::string bytes;
    std::wstring err;
    if (!FileUtil::ReadAll(setup, &bytes, 300u << 20, &err)) {
        printf("cannot read setup: %ls\n", err.c_str());
        return 2;
    }
    const std::string url = "https://github.com/owner/repo/releases/download/test/DynamicIsland-Setup-x64.exe";
    Update::Manifest m;
    if (!Update::ParseManifest(ManifestJson(FileUtil::WideToUtf8(version), url, CryptoUtil::Sha256Hex(bytes),
                                            ",\"size\":" + std::to_string(bytes.size())), &m, &err)) {
        printf("manifest: %ls\n", err.c_str());
        return 2;
    }
    FakeTransport http;
    http.routes[FileUtil::Utf8ToWide(url)] = {200, bytes};
    std::atomic<bool> cancel{false};
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"di-handoff-" + FileUtil::Timestamp() + L"\\";
    FileUtil::EnsureDirectory(dir);
    Update::DownloadResult d = Update::Download(http, m, dir, nullptr, &cancel);
    printf("download ok=%d path=%ls %ls\n", d.ok, d.path.c_str(), d.error.c_str());
    if (!d.ok) return 1;
    Update::LaunchResult lr = Update::VerifyAndLaunch(d.path, m.sha256, Update::DefaultLauncher);
    printf("launch ok=%d %ls\n", lr.ok, lr.error.c_str());
    return lr.ok ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && wcscmp(argv[1], L"--download") == 0) return DownloadCommand(argv[2], argv[3]);
    if (argc == 4 && wcscmp(argv[1], L"--handoff") == 0) return HandoffCommand(argv[2], argv[3]);
    if (argc == 3 && wcscmp(argv[1], L"--validate-manifest") == 0) {  // used by the release workflow
        std::string json;
        std::wstring err;
        Update::Manifest m;
        if (!FileUtil::ReadAll(argv[2], &json, 64 * 1024, &err) || !Update::ParseManifest(json, &m, &err)) {
            printf("INVALID: %ls\n", err.c_str());
            return 1;
        }
        printf("valid: version %s, channel %s, %ls\n", m.version.c_str(), m.channel.c_str(), m.downloadUrl.c_str());
        return 0;
    }
    const bool network = argc >= 2 && wcscmp(argv[1], L"--network") == 0;
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_tempRoot = std::wstring(tmp) + L"di-unit-tests-" + FileUtil::Timestamp();
    FileUtil::EnsureDirectory(g_tempRoot);
    SetEnvironmentVariableW(L"LOCALAPPDATA", g_tempRoot.c_str());  // before the shim's first use
    printf("Dynamic Island unit tests (%s), temp: %ls\n", DI_VERSION_STRING, g_tempRoot.c_str());

    TestZipRoundTrip();
    TestZipRejects();
    TestAtomicWrite();
    TestValidateSettings();
    TestExportImportRestore();
    TestInspectRejects();
    TestAutoBackupPrune();
    TestStartupManager();
    TestSemVer();
    TestJson();
    TestManifest();
    TestEvaluate();
    TestCheckFlow();
    TestDownload();
    TestVerifyAndLaunch();
    TestAuthenticode();
    TestActivityEngine();
    TestLoggerAndExport();
    TestLiveProtocol();
    TestLiveServer();
    if (network) TestNetwork();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
