// SettingsBackup.cpp — see SettingsBackup.h.
#include "SettingsBackup.h"

#include <windows.h>

#include <algorithm>
#include <map>
#include <set>

#include "file_util.h"
#include "version.h"
#include "app_shim.h"
#include "zip_store.h"

namespace SettingsBackup {
namespace {

constexpr const char* kManifestName = "backup-manifest.ini";
constexpr const char* kFormatId = "DynamicIslandSettingsBackup";
constexpr int kFormatVersion = 1;
constexpr size_t kMaxIniBytes = 1024 * 1024;
constexpr size_t kMaxValueChars = 8192;
constexpr int kMaxAutoBackups = 10;

const std::set<std::wstring>& KnownSections() {
    static const std::set<std::wstring> s = {L"Appearance", L"Behavior",   L"Animations", L"Themes",
                                             L"Indicators", L"Modules",    L"Shortcuts",  L"Widgets",
                                             L"General",    L"Updates",    L"Diagnostics", L"Meta"};
    return s;
}

std::map<std::string, std::string> ParseSimpleIni(const std::string& text) {
    std::map<std::string, std::string> m;
    size_t start = 0;
    while (start < text.size()) {
        size_t nl = text.find('\n', start);
        std::string line = text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? text.size() : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        m[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return m;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r");
    if (a == std::wstring::npos) return {};
    size_t b = s.find_last_not_of(L" \t\r");
    return s.substr(a, b - a + 1);
}

// Files under <config>\filetray\<key>\items.dat (dropped\ is excluded on purpose).
std::vector<ZipStore::Entry> CollectFileTray(const std::wstring& configDir) {
    std::vector<ZipStore::Entry> out;
    const std::wstring root = configDir + L"filetray\\";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((root + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L".." || _wcsicmp(name.c_str(), L"dropped") == 0) continue;
        std::string bytes;
        if (FileUtil::ReadAll(root + name + L"\\items.dat", &bytes, 4u * 1024 * 1024)) {
            out.push_back({"filetray/" + FileUtil::WideToUtf8(name) + "/items.dat", std::move(bytes)});
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return out;
}

void PruneAutoBackups(const std::wstring& dir) {
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"auto-*.zip").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do names.push_back(fd.cFileName);
    while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end());  // timestamped names sort chronologically
    for (size_t i = 0; i + kMaxAutoBackups < names.size(); ++i) DeleteFileW((dir + names[i]).c_str());
}

bool BuildArchive(bool includeFileTray, std::vector<ZipStore::Entry>* entries) {
    const std::wstring dir = Shim_ConfigDir();
    std::string manifest;
    manifest += std::string("Format=") + kFormatId + "\n";
    manifest += "FormatVersion=" + std::to_string(kFormatVersion) + "\n";
    manifest += std::string("AppVersion=") + DI_VERSION_STRING + "\n";
    manifest += "SchemaVersion=" + std::to_string(DI_SETTINGS_SCHEMA_VERSION) + "\n";
    manifest += "Created=" + FileUtil::WideToUtf8(FileUtil::Timestamp()) + "\n";
    entries->push_back({kManifestName, manifest});
    entries->push_back({"settings.ini", Shim_SerializeSettings()});
    entries->push_back({"runtime.ini", Shim_SerializeRuntime()});
    if (includeFileTray) {
        for (auto& e : CollectFileTray(dir)) entries->push_back(std::move(e));
    }
    return true;
}

const ZipStore::Entry* Find(const std::vector<ZipStore::Entry>& entries, const char* name) {
    for (const auto& e : entries)
        if (e.name == name) return &e;
    return nullptr;
}

// runtime.ini: "Name=<integer>" lines written by the right-click menu.
bool ValidateRuntimeText(const std::string& ini, std::wstring* error) {
    if (ini.size() > 64 * 1024) {
        *error = L"runtime.ini is larger than 64 KB.";
        return false;
    }
    size_t start = 0, lineNo = 0;
    while (start < ini.size()) {
        size_t nl = ini.find('\n', start);
        std::string line = ini.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? ini.size() : nl + 1;
        ++lineNo;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        bool ok = eq != std::string::npos && eq > 0 && eq <= 64;
        for (size_t i = 0; ok && i < eq; ++i) ok = isalnum((unsigned char)line[i]) || line[i] == '_' || line[i] == '.';
        for (size_t i = eq + 1; ok && i < line.size(); ++i)
            ok = isdigit((unsigned char)line[i]) || (i == eq + 1 && line[i] == '-');
        if (!ok) {
            *error = L"runtime.ini line " + std::to_wstring(lineNo) + L" is not Name=number.";
            return false;
        }
    }
    return true;
}

}  // namespace

std::wstring DefaultExportFileName() {
    return L"DynamicIsland-Settings-Backup-" + FileUtil::Timestamp() + L".zip";
}

bool ValidateSettingsText(const std::string& ini, Preview* preview, std::wstring* error) {
    if (ini.size() > kMaxIniBytes) {
        *error = L"settings.ini is larger than 1 MB.";
        return false;
    }
    // Must be valid UTF-8: a round trip through UTF-16 has to be lossless.
    if (!ini.empty()) {
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ini.data(), (int)ini.size(), nullptr, 0) == 0) {
            *error = L"settings.ini is not valid UTF-8 text.";
            return false;
        }
    }
    std::set<std::wstring> seen;
    size_t start = 0, lineNo = 0;
    while (start < ini.size()) {
        size_t nl = ini.find('\n', start);
        std::string raw = ini.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        start = nl == std::string::npos ? ini.size() : nl + 1;
        ++lineNo;
        std::wstring line = Trim(FileUtil::Utf8ToWide(raw));
        if (lineNo == 1 && !line.empty() && line[0] == 0xFEFF) line = Trim(line.substr(1));
        if (line.empty() || line[0] == L'#' || line[0] == L';') continue;
        for (wchar_t c : line) {
            if ((c < 0x20 && c != L'\t') || c == 0x7f) {
                *error = L"settings.ini line " + std::to_wstring(lineNo) + L" contains control characters.";
                return false;
            }
        }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) {
            preview->warnings.push_back(L"Line " + std::to_wstring(lineNo) + L" is not key=value and will be ignored.");
            continue;
        }
        std::wstring key = Trim(line.substr(0, eq));
        std::wstring value = Trim(line.substr(eq + 1));
        size_t dot = key.find(L'.');
        bool keyOk = dot != std::wstring::npos && dot > 0 && dot + 1 < key.size() && key.size() <= 128;
        for (wchar_t c : key) {
            if (!(iswalnum(c) || c == L'.' || c == L'_' || c == L'-')) keyOk = false;
        }
        if (!keyOk) {
            *error = L"settings.ini line " + std::to_wstring(lineNo) + L" has an invalid key.";
            return false;
        }
        if (value.size() > kMaxValueChars) {
            *error = L"Setting " + key + L" has a value longer than 8192 characters.";
            return false;
        }
        if (!seen.insert(key).second) preview->warnings.push_back(L"Duplicate key " + key + L"; the last value wins.");
        if (!KnownSections().count(key.substr(0, dot))) preview->unknownKeys.push_back(key);
        if (key == L"Meta.SchemaVersion") preview->schemaVersion = _wtoi(value.c_str());
        if (key == L"Widgets.Custom") {
            // Entries: type|label|content ; ... — "shortcut" content is launched.
            size_t s = 0;
            if (value.size() >= 2 && value.front() == L'"' && value.back() == L'"') value = value.substr(1, value.size() - 2);
            while (s <= value.size()) {
                size_t semi = value.find(L';', s);
                std::wstring item = value.substr(s, semi == std::wstring::npos ? std::wstring::npos : semi - s);
                size_t p1 = item.find(L'|');
                size_t p2 = p1 == std::wstring::npos ? p1 : item.find(L'|', p1 + 1);
                if (p2 != std::wstring::npos && Trim(item.substr(0, p1)) == L"shortcut") {
                    preview->shortcutTargets.push_back(Trim(item.substr(p2 + 1)));
                }
                if (semi == std::wstring::npos) break;
                s = semi + 1;
            }
        }
    }
    preview->settingCount = seen.size();
    if (preview->schemaVersion > DI_SETTINGS_SCHEMA_VERSION) {
        *error = L"These settings were saved by a newer version of Dynamic Island (settings schema " +
                 std::to_wstring(preview->schemaVersion) + L"). Update the app before importing them.";
        return false;
    }
    return true;
}

Result CreateAutomaticBackup(const wchar_t* reason) {
    Result r;
    const std::wstring dir = Shim_ConfigDir() + L"backups\\";
    if (!FileUtil::EnsureDirectory(dir)) {
        r.message = L"Cannot create backup folder " + dir;
        return r;
    }
    std::vector<ZipStore::Entry> entries;
    BuildArchive(/*includeFileTray=*/true, &entries);
    // Milliseconds + a counter keep two backups in the same second from colliding.
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ms[8];
    swprintf_s(ms, L"%03u", st.wMilliseconds);
    std::wstring base = dir + L"auto-" + FileUtil::Timestamp() + ms + L"-" + reason;
    std::wstring path = base + L".zip";
    for (int n = 2; FileUtil::Exists(path) && n < 100; ++n) path = base + L"-" + std::to_wstring(n) + L".zip";
    std::wstring err;
    if (!ZipStore::Write(path, entries, &err)) {
        r.message = err;
        return r;
    }
    PruneAutoBackups(dir);
    r.ok = true;
    r.backupPath = path;
    return r;
}

Result Export(const std::wstring& zipPath, bool includeFileTray) {
    Result r;
    std::vector<ZipStore::Entry> entries;
    BuildArchive(includeFileTray, &entries);
    std::wstring err;
    if (!ZipStore::Write(zipPath, entries, &err)) {
        r.message = L"Export failed: " + err;
        return r;
    }
    r.ok = true;
    r.message = L"Settings exported to " + zipPath;
    return r;
}

Preview Inspect(const std::wstring& zipPath) {
    Preview p;
    std::vector<ZipStore::Entry> entries;
    std::wstring err;
    if (!ZipStore::Read(zipPath, &entries, &err)) {
        p.error = err;
        return p;
    }
    const ZipStore::Entry* manifest = Find(entries, kManifestName);
    const ZipStore::Entry* settings = Find(entries, "settings.ini");
    if (!manifest || !settings) {
        p.error = L"This file is not a Dynamic Island settings backup.";
        return p;
    }
    auto m = ParseSimpleIni(manifest->data);
    if (m["Format"] != kFormatId) {
        p.error = L"This file is not a Dynamic Island settings backup.";
        return p;
    }
    if (atoi(m["FormatVersion"].c_str()) > kFormatVersion) {
        p.error = L"This backup uses a newer backup format. Update Dynamic Island before importing it.";
        return p;
    }
    p.appVersion = FileUtil::Utf8ToWide(m["AppVersion"]);
    int manifestSchema = atoi(m["SchemaVersion"].c_str());
    if (!ValidateSettingsText(settings->data, &p, &p.error)) return p;
    if (manifestSchema > DI_SETTINGS_SCHEMA_VERSION) {
        p.error = L"This backup was made by a newer version of Dynamic Island. Update the app before importing it.";
        return p;
    }
    if (const ZipStore::Entry* rt = Find(entries, "runtime.ini")) {
        if (!ValidateRuntimeText(rt->data, &p.error)) return p;
        p.hasRuntime = true;
    }
    for (const auto& e : entries) {
        if (e.name.rfind("filetray/", 0) == 0) {
            // Exactly filetray/<key>/items.dat — nothing else may be restored.
            const std::string rest = e.name.substr(9);
            size_t slash = rest.find('/');
            if (slash == std::string::npos || slash == 0 || rest.substr(slash) != "/items.dat") {
                p.error = L"Backup contains an unexpected file: " + FileUtil::Utf8ToWide(e.name);
                return p;
            }
            p.hasFileTray = true;
        } else if (e.name != kManifestName && e.name != "settings.ini" && e.name != "runtime.ini") {
            p.warnings.push_back(L"Ignoring unexpected file in backup: " + FileUtil::Utf8ToWide(e.name));
        }
    }
    p.valid = true;
    return p;
}

Result Import(const std::wstring& zipPath) {
    Result r;
    Preview p = Inspect(zipPath);
    if (!p.valid) {
        r.message = L"Import failed: " + p.error;
        return r;
    }
    Result safety = CreateAutomaticBackup(L"before-import");
    if (!safety.ok) {
        r.message = L"Import cancelled: could not back up the current settings first. " + safety.message;
        return r;
    }
    r.backupPath = safety.backupPath;

    std::vector<ZipStore::Entry> entries;
    std::wstring err;
    if (!ZipStore::Read(zipPath, &entries, &err)) {
        r.message = L"Import failed: " + err;
        return r;
    }
    const ZipStore::Entry* settings = Find(entries, "settings.ini");
    const ZipStore::Entry* runtime = Find(entries, "runtime.ini");
    if (!Shim_ReplaceConfig(settings->data, runtime ? &runtime->data : nullptr, &err)) {
        r.message = L"Import failed while writing settings: " + err;
        return r;
    }
    const std::wstring dir = Shim_ConfigDir();
    for (const auto& e : entries) {
        if (e.name.rfind("filetray/", 0) != 0) continue;
        std::wstring rel = FileUtil::Utf8ToWide(e.name);
        std::replace(rel.begin(), rel.end(), L'/', L'\\');
        std::wstring target = dir + rel;
        FileUtil::EnsureDirectory(target.substr(0, target.find_last_of(L'\\')));
        if (!FileUtil::WriteAtomic(target, e.data, &err)) {
            r.message = L"Settings were imported, but the File Tray list could not be restored: " + err;
            r.ok = true;
            return r;
        }
    }
    r.ok = true;
    r.message = L"Settings imported. Your previous settings were saved to " + r.backupPath;
    return r;
}

Result RestoreDefaults() {
    Result r;
    Result safety = CreateAutomaticBackup(L"before-reset");
    if (!safety.ok) {
        r.message = L"Reset cancelled: could not back up the current settings first. " + safety.message;
        return r;
    }
    r.backupPath = safety.backupPath;
    std::string empty;
    std::wstring err;
    if (!Shim_ReplaceConfig(empty, &empty, &err)) {
        r.message = L"Reset failed: " + err;
        return r;
    }
    r.ok = true;
    r.message = L"Settings restored to defaults. Your previous settings were saved to " + r.backupPath;
    return r;
}

}  // namespace SettingsBackup
