// settings_dialog.cpp — native settings UI for the standalone build.
//
// A data-driven tabbed dialog that edits the same settings.ini the mod reads
// through the app_shim. On OK/Apply it writes every value back and reloads the
// mod settings live (via AppModSettingsChanged -> LoadSettings).
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

#include "SettingsBackup.h"
#include "UpdateManager.h"
#include "ui_util.h"
#include "update_ui.h"
#include "Diagnostics/CrashHandler.h"
#include "Diagnostics/DiagnosticsExport.h"
#include "Diagnostics/Logger.h"
#include "StartupManager.h"
#include "version.h"
#include "app_shim.h"

// Defined in island.cpp (global scope).
extern void AppModSettingsChanged();
// Defined in standalone_main.cpp.
void IslandSetLiveActivitiesEnabled(bool enabled);
// Defined in version_check.cpp.
const wchar_t* DiArchitecture();

namespace {

using UiUtil::RunModalLoop;
using UiUtil::ScopedDpiUnaware;
HFONT UiFont() { return UiUtil::UiFont(); }

enum class SettingType { Bool, Int, Choice, String };

struct SettingDef {
    const wchar_t* key;
    const wchar_t* label;
    SettingType type;
    int minVal;
    int maxVal;
    const wchar_t* options;  // Choice only: "value|label;value|label"
    const wchar_t* def;      // default value (used for display when unset)
};

struct TabDef {
    const wchar_t* name;
    const SettingDef* items;
    int count;
};

// ── Shared option strings ─────────────────────────────────────────────────────
#define POS_OPTS L"top-center|Top Center;top-left|Top Left;top-right|Top Right;bottom-center|Bottom Center;bottom-left|Bottom Left;bottom-right|Bottom Right"
#define MON_OPTS L"primary|Primary Monitor;1|Display 1;2|Display 2;3|Display 3;follow|Follow Mouse"
#define SHAPE_OPTS L"default|Apple Pill;w11|Windows 11 Rounded;notch|macOS Notch"
#define PROG_OPTS L"slim|Slim;wavy|Wavy;squiggle|Squiggle;bar|Bar"
#define SPEC_OPTS L"bars|Classic Bars;led|Peak Matrix;plasma|Plasma Thread;orb|Pulse Orb"
#define SIZE_OPTS L"0.8|0.8x;1.0|1.0x;1.2|1.2x;1.5|1.5x;1.8|1.8x;2.0|2.0x;2.5|2.5x"
#define HIDE_OPTS L"-1|Hide instantly;0|Never hide;5|5 seconds;10|10 seconds;30|30 seconds;60|60 seconds"
#define FPS_OPTS L"auto|Auto;60|60 FPS;90|90 FPS;120|120 FPS;144|144 FPS;165|165 FPS;240|240 FPS;360|360 FPS;500|500 FPS"
#define ANIMSTYLE_OPTS L"smooth|Smooth;default|Default;bouncy|Bouncy;snappy|Snappy"
#define ANIMSPEED_OPTS L"very-slow|Very Slow;slow|Slow;normal|Normal;fast|Fast;very-fast|Very Fast;ultra-fast|Ultra Fast"
#define THEME_OPTS L"obsidian|Obsidian;graphite|Graphite;slate|Slate;nord|Nord;evergreen|Evergreen;espresso|Espresso;plum|Plum;porcelain|Porcelain;custom|Custom"
#define BACKDROP_OPTS L"none|Off;blur|Blur;acrylic|Acrylic"
#define ACCENT_OPTS L"auto|Auto (album art);system|System;custom|Custom hex"
#define CALACCENT_OPTS L"red|Island accent;system|System"
#define BORDER_OPTS L"default|Default;auto|Auto;borderless|Borderless"
#define LYRCACHE_OPTS L"0|Off;10|10 MB;25|25 MB;100|100 MB"
#define LANG_OPTS L"auto|Auto;en|English;fr|French;es|Spanish;de|German;pt|Portuguese;it|Italian;ru|Russian;tr|Turkish;hi|Hindi;zh|Chinese;ja|Japanese;ko|Korean"
#define CLOCK_OPTS L"system|System;12h|12-hour;24h|24-hour"
#define DOW_OPTS L"auto|Auto;monday|Monday;sunday|Sunday"
#define SRCSRC_OPTS L"system|System audio;mic|Microphone"
#define SRCSEC_OPTS L"5|5 seconds;8|8 seconds;12|12 seconds"
#define MOD_OPTS L"ctrl_alt|Ctrl+Alt;ctrl_shift|Ctrl+Shift;alt_shift|Alt+Shift;win_alt|Win+Alt;ctrl_alt_shift|Ctrl+Alt+Shift"

// ── Settings tables ───────────────────────────────────────────────────────────
static const SettingDef kAppearance[] = {
    {L"Appearance.Position", L"Position", SettingType::Choice, 0, 0, POS_OPTS, L"top-center"},
    {L"Appearance.TargetMonitor", L"Target monitor", SettingType::Choice, 0, 0, MON_OPTS, L"primary"},
    {L"Appearance.OffsetX", L"Offset X (px)", SettingType::Int, -10000, 10000, nullptr, L"0"},
    {L"Appearance.OffsetY", L"Offset Y (px)", SettingType::Int, -10000, 10000, nullptr, L"0"},
    {L"Appearance.SeparateExpandedOffsetY", L"Separate expanded Offset Y", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Appearance.OffsetYExpanded", L"Offset Y expanded (px)", SettingType::Int, -10000, 10000, nullptr, L"0"},
    {L"Appearance.BorderMergedMode", L"Border-merged (flush to edge)", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Appearance.ShapeStyle", L"Island shape", SettingType::Choice, 0, 0, SHAPE_OPTS, L"default"},
    {L"Appearance.StripMode", L"Strip mode", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Appearance.ProgressStyle", L"Progress bar style", SettingType::Choice, 0, 0, PROG_OPTS, L"slim"},
    {L"Appearance.SpectrumStyle", L"Audio spectrum style", SettingType::Choice, 0, 0, SPEC_OPTS, L"bars"},
    {L"Appearance.SizeScale", L"Size scale", SettingType::Choice, 0, 0, SIZE_OPTS, L"1.0"},
    {L"Appearance.AutoDpiScale", L"Auto DPI scaling", SettingType::Bool, 0, 0, nullptr, L"true"},
};

static const SettingDef kBehavior[] = {
    {L"Behavior.AlwaysOnTop", L"Always on top", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Behavior.ExpandOnHover", L"Expand on hover", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Behavior.AutoHideIdleSeconds", L"Auto-hide after idle", SettingType::Choice, 0, 0, HIDE_OPTS, L"0"},
    {L"Behavior.AutoHideFullscreen", L"Hide on full screen", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Behavior.UnhideOnHover", L"Unhide on hover", SettingType::Bool, 0, 0, nullptr, L"true"},
};

static const SettingDef kAnimations[] = {
    {L"Animations.TargetFPS", L"Refresh rate / FPS", SettingType::Choice, 0, 0, FPS_OPTS, L"auto"},
    {L"Animations.AnimationStyle", L"Animation style", SettingType::Choice, 0, 0, ANIMSTYLE_OPTS, L"default"},
    {L"Animations.AnimationSpeed", L"Animation speed", SettingType::Choice, 0, 0, ANIMSPEED_OPTS, L"normal"},
    {L"Animations.ExpandedMediaTransitions", L"Expanded player transitions", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Animations.PillCoverSpin", L"Pill cover spin", SettingType::Bool, 0, 0, nullptr, L"false"},
};

static const SettingDef kThemes[] = {
    {L"Themes.ThemePreset", L"Theme preset", SettingType::Choice, 0, 0, THEME_OPTS, L"obsidian"},
    {L"Themes.PillOpacity", L"Pill transparency (35-100)", SettingType::Int, 35, 100, nullptr, L"96"},
    {L"Themes.TintIntensity", L"Tint intensity (0-100)", SettingType::Int, 0, 100, nullptr, L"72"},
    {L"Themes.BackdropMaterial", L"Backdrop material", SettingType::Choice, 0, 0, BACKDROP_OPTS, L"none"},
    {L"Themes.BackdropFillOpacity", L"Backdrop fill opacity (0-100)", SettingType::Int, 0, 100, nullptr, L"45"},
    {L"Themes.BackdropTint", L"Acrylic tint strength (0-100)", SettingType::Int, 0, 100, nullptr, L"55"},
    {L"Themes.MaterialDepth", L"Depth shading", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Themes.DropShadow", L"Drop shadow", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Themes.AccentBloom", L"Accent bloom (0-200)", SettingType::Int, 0, 200, nullptr, L"100"},
    {L"Themes.TextScale", L"Text size (70-160)", SettingType::Int, 70, 160, nullptr, L"100"},
    {L"Themes.AccentColorMode", L"Accent color mode", SettingType::Choice, 0, 0, ACCENT_OPTS, L"auto"},
    {L"Themes.CustomAccentHex", L"Custom accent hex", SettingType::String, 0, 0, nullptr, L"#4cc9f0"},
    {L"Themes.CalendarAccent", L"Calendar accent", SettingType::Choice, 0, 0, CALACCENT_OPTS, L"red"},
    {L"Themes.ClockAccentGlow", L"Clock accent glow", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Themes.FontFamily", L"Font family", SettingType::String, 0, 0, nullptr, L""},
    {L"Themes.ContourBorderMode", L"Contour border", SettingType::Choice, 0, 0, BORDER_OPTS, L"default"},
    {L"Themes.ContourBorderHex", L"Contour border hex", SettingType::String, 0, 0, nullptr, L"#1E1E22"},
    {L"Themes.PillBgColor", L"Pill background hex", SettingType::String, 0, 0, nullptr, L"#08080A"},
    {L"Themes.TextPrimaryColor", L"Primary text hex", SettingType::String, 0, 0, nullptr, L"#FFFFFF"},
    {L"Themes.TextSecondaryColor", L"Secondary text hex", SettingType::String, 0, 0, nullptr, L"#9B9BA5"},
};

static const SettingDef kIndicators[] = {
    {L"Indicators.PrivacyDots", L"Show privacy indicators", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Indicators.PrivacyDotsMic", L"Show mic indicator", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Indicators.PrivacyDotsMicHex", L"Mic dot color hex", SettingType::String, 0, 0, nullptr, L"#FF9500"},
    {L"Indicators.PrivacyDotsCam", L"Show camera indicator", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Indicators.PrivacyDotsCamHex", L"Camera dot color hex", SettingType::String, 0, 0, nullptr, L"#34C759"},
};

static const SettingDef kModules[] = {
    {L"Modules.Media", L"Media module", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.MediaAutoExpand", L"Auto-expand on track change", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.MediaPillClock", L"Clock in media pill", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.Volume", L"Volume flyout", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.Brightness", L"Brightness flyout", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.CapsLock", L"Caps/Num Lock indicator", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.Battery", L"Battery alerts", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.BluetoothIndicator", L"Bluetooth indicator", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.BluetoothShowBattery", L"Bluetooth battery level", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.Progress", L"Progress ring", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.TimerModule", L"Focus timer", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.Clipboard", L"Clipboard preview", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.StatusCountdownProgress", L"Status countdown bar", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.DoNotDisturbIndicator", L"Do Not Disturb alert", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.NotificationRespectDnD", L"Notifications respect DnD", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.HardwareMonitorModule", L"Hardware monitor tab", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlay", L"Game overlay mode", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.ShowMetricText", L"Metric labels", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.Weather", L"Weather module", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.WeatherCity", L"Weather city", SettingType::String, 0, 0, nullptr, L""},
    {L"Modules.WeatherFahrenheit", L"Fahrenheit", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.MediaTabLyrics", L"Lyrics in media tab", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.Lyrics", L"Lyrics module", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.LyricsVisualizer", L"Lyrics visualizer", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.KaraokeLyrics", L"Karaoke glow", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.KaraokeLetterGlow", L"Karaoke letter glow", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.LyricsOffsetMs", L"Lyrics offset wired (ms)", SettingType::Int, -3000, 3000, nullptr, L"0"},
    {L"Modules.LyricsOffsetBluetoothMs", L"Lyrics offset BT (ms)", SettingType::Int, -3000, 3000, nullptr, L"0"},
    {L"Modules.LyricsNeighborLinesVisible", L"Neighbor lyric lines", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.LyricsCache", L"Lyrics disk cache", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.LyricsCacheMaxMB", L"Lyrics cache limit", SettingType::Choice, 0, 0, LYRCACHE_OPTS, L"25"},
    {L"Modules.Language", L"Language", SettingType::Choice, 0, 0, LANG_OPTS, L"auto"},
    {L"Modules.ClockFormat", L"Clock format", SettingType::Choice, 0, 0, CLOCK_OPTS, L"system"},
    {L"Modules.ShowSeconds", L"Show seconds", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.DateFormat", L"Date format", SettingType::String, 0, 0, nullptr, L""},
    {L"Modules.DateFirst", L"Date above time", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.FirstDayOfWeek", L"First day of week", SettingType::Choice, 0, 0, DOW_OPTS, L"auto"},
    {L"Modules.QuickLookup", L"Quick Lookup", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.FileTrayModule", L"File Tray", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.FileTrayMaxItems", L"File Tray capacity (1-25)", SettingType::Int, 1, 25, nullptr, L"10"},
    {L"Modules.FileTrayPersist", L"File Tray persistence", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.MediaExpandBlocklist", L"Media expand blocklist", SettingType::String, 0, 0, nullptr, L""},
    {L"Modules.GameOverlayShowFps", L"Overlay: FPS", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlayShowCpu", L"Overlay: CPU", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlayShowGpu", L"Overlay: GPU", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlayShowRam", L"Overlay: RAM", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlayShowDisk", L"Overlay: Disk", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.GameOverlayCompact", L"Overlay: compact", SettingType::Bool, 0, 0, nullptr, L"false"},
    {L"Modules.SongRecognition", L"Song recognition", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Modules.SongRecognitionSource", L"Song ID audio source", SettingType::Choice, 0, 0, SRCSRC_OPTS, L"system"},
    {L"Modules.SongRecognitionSeconds", L"Song ID listening time", SettingType::Choice, 0, 0, SRCSEC_OPTS, L"8"},
};

static const SettingDef kShortcuts[] = {
    {L"Shortcuts.HideShowHotkeyEnabled", L"Hide/show hotkey", SettingType::Bool, 0, 0, nullptr, L"true"},
    {L"Shortcuts.HideShowModifiers", L"Hide/show modifiers", SettingType::Choice, 0, 0, MOD_OPTS, L"ctrl_alt"},
    {L"Shortcuts.HideShowKey", L"Hide/show key", SettingType::String, 0, 0, nullptr, L"D"},
    {L"Shortcuts.LookupModifiers", L"Lookup modifiers", SettingType::Choice, 0, 0, MOD_OPTS, L"ctrl_alt"},
    {L"Shortcuts.LookupKey", L"Lookup key", SettingType::String, 0, 0, nullptr, L"Space"},
    {L"Shortcuts.SongIdModifiers", L"Song ID modifiers", SettingType::Choice, 0, 0, MOD_OPTS, L"ctrl_alt"},
    {L"Shortcuts.SongIdKey", L"Song ID key", SettingType::String, 0, 0, nullptr, L"R"},
};

static const TabDef kTabs[] = {
    {L"Appearance", kAppearance, (int)(sizeof(kAppearance) / sizeof(kAppearance[0]))},
    {L"Behavior", kBehavior, (int)(sizeof(kBehavior) / sizeof(kBehavior[0]))},
    {L"Animations", kAnimations, (int)(sizeof(kAnimations) / sizeof(kAnimations[0]))},
    {L"Themes", kThemes, (int)(sizeof(kThemes) / sizeof(kThemes[0]))},
    {L"Indicators", kIndicators, (int)(sizeof(kIndicators) / sizeof(kIndicators[0]))},
    {L"Modules", kModules, (int)(sizeof(kModules) / sizeof(kModules[0]))},
    {L"Shortcuts", kShortcuts, (int)(sizeof(kShortcuts) / sizeof(kShortcuts[0]))},
};
static const int kTabCount = (int)(sizeof(kTabs) / sizeof(kTabs[0]));

// ── Widgets tab (special, not data-driven) ────────────────────────────────────
constexpr int kWidgetsTabIndex = 7;  // the 8th tab
constexpr int kSystemTabIndex = 8;   // the 9th tab (startup, backup, version)
constexpr int kTotalTabs = kTabCount + 2;

// Control IDs on the System tab.
enum : UINT {
    kIdStartup = 0x400,
    kIdExport = 0x401,
    kIdImport = 0x402,
    kIdRestore = 0x403,
    kIdOpenFolder = 0x404,
    kIdCheckUpdates = 0x405,
    kIdOpenLogs = 0x406,
    kIdExportDiagnostics = 0x407,
    kIdHealth = 0x408,
};

#define CHANNEL_OPTS L"stable|Stable (recommended);beta|Beta (early access, may be less stable)"

#define DELAY_OPTS L"0|No delay;5|5 seconds;10|10 seconds;20|20 seconds;30|30 seconds;60|60 seconds"

struct SystemTabState {
    HWND startup = nullptr;
    HWND startupStatus = nullptr;
    HWND delay = nullptr;
    std::vector<std::wstring> delayValues;
    HWND autoUpdate = nullptr;
    HWND channel = nullptr;
    std::vector<std::wstring> channelValues;
    HWND updateStatus = nullptr;
    HWND logLevel = nullptr;
    std::vector<std::wstring> logLevelValues;
    HWND crashDumps = nullptr;
    HWND liveActivities = nullptr;
};
SystemTabState g_systemTab;

struct WidgetsTabState {
    HWND listbox = nullptr;
    HWND btnUp = nullptr, btnDown = nullptr, btnAddText = nullptr;
    HWND btnAddShortcut = nullptr, btnRemove = nullptr, btnEdit = nullptr;
    HWND btnAddBuiltin = nullptr;
    std::vector<std::wstring> order;   // "calendar", "weather", "text1", ...
    std::vector<std::vector<std::wstring>> customs;  // {type, label, content}
};
WidgetsTabState g_widgetsTab;

std::vector<std::wstring> SplitWidgets(const std::wstring& raw, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start <= raw.size()) {
        size_t p = raw.find(sep, start);
        size_t len = (p == std::wstring::npos) ? std::wstring::npos : (p - start);
        std::wstring s = raw.substr(start, len);
        size_t a = s.find_first_not_of(L" \t");
        size_t b = s.find_last_not_of(L" \t");
        if (a != std::wstring::npos) out.push_back(s.substr(a, b - a + 1));
        if (p == std::wstring::npos) break;
        start = p + 1;
    }
    return out;
}

int CustomTypeCount(const std::vector<std::vector<std::wstring>>& c, const wchar_t* t) {
    int n = 0; for (const auto& w : c) if (w.size() >= 3 && w[0] == t) ++n; return n;
}

const std::vector<std::wstring>* FindCustomType(const std::vector<std::vector<std::wstring>>& c, const wchar_t* t, int n) {
    int idx = 0;
    for (const auto& w : c) if (w.size() >= 3 && w[0] == t) { if (++idx == n) return &w; }
    return nullptr;
}

// Display name for a widget order entry.
std::wstring WidgetDisplayName(const std::wstring& name, const std::vector<std::vector<std::wstring>>& customs) {
    if (name == L"calendar") return L"Calendar";
    if (name == L"weather") return L"Weather";
    if (name == L"hardware") return L"Hardware Monitor";
    if (name == L"filetray") return L"File Tray";
    if (name == L"time") return L"Clock";
    if (name.compare(0, 4, L"text") == 0) {
        int n = (int)wcstol(name.c_str() + 4, nullptr, 10);
        if (const auto* w = FindCustomType(customs, L"text", n)) return L"Text: " + ((*w).size() >= 3 ? (*w)[1] : L"");
    } else if (name.compare(0, 8, L"shortcut") == 0) {
        int n = (int)wcstol(name.c_str() + 8, nullptr, 10);
        if (const auto* w = FindCustomType(customs, L"shortcut", n)) return L"Shortcut: " + ((*w).size() >= 3 ? (*w)[1] : L"");
    }
    return name;
}

void ReloadWidgetsListbox() {
    HWND lb = g_widgetsTab.listbox;
    if (!lb) return;
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (const auto& name : g_widgetsTab.order) {
        std::wstring disp = WidgetDisplayName(name, g_widgetsTab.customs);
        SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)disp.c_str());
    }
}

void LoadWidgetsState() {
    g_widgetsTab.order.clear();
    g_widgetsTab.customs.clear();
    {
        const wchar_t* v = App_GetStringSetting(L"Widgets.Order");
        std::wstring raw = v ? v : L"calendar,weather,hardware,filetray";
        App_FreeStringSetting(v);
        g_widgetsTab.order = SplitWidgets(raw, L',');
    }
    {
        const wchar_t* v = App_GetStringSetting(L"Widgets.Custom");
        std::wstring raw = v ? v : L"";
        App_FreeStringSetting(v);
        for (const auto& item : SplitWidgets(raw, L';')) {
            auto f = SplitWidgets(item, L'|');
            if (f.size() == 3) g_widgetsTab.customs.push_back(f);
        }
    }
}

void SaveWidgetsState() {
    std::wstring order;
    for (size_t i = 0; i < g_widgetsTab.order.size(); ++i) {
        if (i) order += L',';
        order += g_widgetsTab.order[i];
    }
    std::wstring customs;
    for (size_t i = 0; i < g_widgetsTab.customs.size(); ++i) {
        if (i) customs += L';';
        customs += g_widgetsTab.customs[i][0] + L"|" + g_widgetsTab.customs[i][1] + L"|" + g_widgetsTab.customs[i][2];
    }
    App_SetStringSetting(L"Widgets.Order", order.c_str());
    App_SetStringSetting(L"Widgets.Custom", customs.c_str());
}

// Handles the Widgets tab's buttons (Up/Down/Add Text/Add Shortcut/Edit/Remove).
bool PromptCustomWidget(HINSTANCE, HWND, const std::wstring&, const std::wstring&, const std::wstring&, std::wstring&, std::wstring&, bool browse = false);

void HandleWidgetsButton(UINT cmd, HWND owner) {
    HWND lb = g_widgetsTab.listbox;
    if (!lb) return;
    int sel = (int)SendMessageW(lb, LB_GETCURSEL, 0, 0);
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    auto reload = [] {
        ReloadWidgetsListbox();
    };

    if (cmd == 0x300) {  // Up
        if (sel > 0) {
            std::swap(g_widgetsTab.order[sel - 1], g_widgetsTab.order[sel]);
            reload();
            SendMessageW(lb, LB_SETCURSEL, sel - 1, 0);
        }
        return;
    }
    if (cmd == 0x301) {  // Down
        if (sel >= 0 && sel + 1 < (int)g_widgetsTab.order.size()) {
            std::swap(g_widgetsTab.order[sel], g_widgetsTab.order[sel + 1]);
            reload();
            SendMessageW(lb, LB_SETCURSEL, sel + 1, 0);
        }
        return;
    }
    if (cmd == 0x302) {  // Add Text
        std::wstring label, content;
        if (PromptCustomWidget(hInst, owner, L"Add Text Widget", L"Title", L"Text", label, content)) {
            g_widgetsTab.customs.push_back({L"text", label, content});
            int n = CustomTypeCount(g_widgetsTab.customs, L"text");
            g_widgetsTab.order.push_back(L"text" + std::to_wstring(n));
            reload();
        }
        return;
    }
    if (cmd == 0x303) {  // Add Shortcut
        std::wstring label, content;
        if (PromptCustomWidget(hInst, owner, L"Add Shortcut Widget", L"Label", L"Target (app, file, or URL)", label, content, true)) {
            g_widgetsTab.customs.push_back({L"shortcut", label, content});
            int n = CustomTypeCount(g_widgetsTab.customs, L"shortcut");
            g_widgetsTab.order.push_back(L"shortcut" + std::to_wstring(n));
            reload();
        }
        return;
    }
    if (cmd == 0x304) {  // Edit
        if (sel < 0 || sel >= (int)g_widgetsTab.order.size()) return;
        std::wstring name = g_widgetsTab.order[sel];
        const wchar_t* t = nullptr;
        int n = 0;
        if (name.compare(0, 4, L"text") == 0) { t = L"text"; n = (int)wcstol(name.c_str() + 4, nullptr, 10); }
        else if (name.compare(0, 8, L"shortcut") == 0) { t = L"shortcut"; n = (int)wcstol(name.c_str() + 8, nullptr, 10); }
        if (!t) return;
        int idx = 0;
        for (auto& w : g_widgetsTab.customs) {
            if (w.size() >= 3 && w[0] == t) {
                if (++idx == n) {
                    std::wstring label = w[1], content = w[2];
                    if (PromptCustomWidget(hInst, owner, L"Edit Widget",
                        (t == L"text") ? L"Title" : L"Label",
                        (t == L"text") ? L"Text" : L"Target (app, file, or URL)",
                        label, content, wcscmp(t, L"text") != 0)) {
                        w[1] = label; w[2] = content;
                        reload();
                    }
                    return;
                }
            }
        }
        return;
    }
    if (cmd == 0x306) {  // Add Built-in: menu of built-in widgets not already listed
        static const wchar_t* kBuiltins[] = {L"calendar", L"weather", L"hardware", L"filetray"};
        HMENU menu = CreatePopupMenu();
        int added = 0;
        for (int i = 0; i < 4; ++i) {
            if (std::find(g_widgetsTab.order.begin(), g_widgetsTab.order.end(), kBuiltins[i]) != g_widgetsTab.order.end()) continue;
            AppendMenuW(menu, MF_STRING, 1 + i, WidgetDisplayName(kBuiltins[i], g_widgetsTab.customs).c_str());
            ++added;
        }
        if (!added) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"All built-in widgets are already added");
        RECT r{};
        GetWindowRect(g_widgetsTab.btnAddBuiltin, &r);
        int pick = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, owner, nullptr);
        DestroyMenu(menu);
        if (pick >= 1 && pick <= 4) {
            g_widgetsTab.order.push_back(kBuiltins[pick - 1]);
            reload();
        }
        return;
    }
    if (cmd == 0x305) {  // Remove
        if (sel < 0 || sel >= (int)g_widgetsTab.order.size()) return;
        std::wstring name = g_widgetsTab.order[sel];
        g_widgetsTab.order.erase(g_widgetsTab.order.begin() + sel);
        const wchar_t* t = nullptr;
        int n = 0;
        if (name.compare(0, 4, L"text") == 0) { t = L"text"; n = (int)wcstol(name.c_str() + 4, nullptr, 10); }
        else if (name.compare(0, 8, L"shortcut") == 0) { t = L"shortcut"; n = (int)wcstol(name.c_str() + 8, nullptr, 10); }
        if (t) {
            int idx = 0;
            for (size_t i = 0; i < g_widgetsTab.customs.size(); ++i) {
                if (g_widgetsTab.customs[i].size() >= 3 && g_widgetsTab.customs[i][0] == t) {
                    if (++idx == n) { g_widgetsTab.customs.erase(g_widgetsTab.customs.begin() + i); break; }
                }
            }
            size_t prefix = (t == L"text") ? 4 : 8;
            for (auto& o : g_widgetsTab.order) {
                if (o.compare(0, prefix, t) == 0) {
                    int m = (int)wcstol(o.c_str() + prefix, nullptr, 10);
                    if (m > n) o = t + std::to_wstring(m - 1);
                }
            }
        }
        reload();
        return;
    }
}

// ── Layout constants ──────────────────────────────────────────────────────────
constexpr int kRowH = 24;
constexpr int kRowGap = 4;
constexpr int kMarginX = 12;
constexpr int kMarginTop = 8;
constexpr int kLabelW = 210;

// ── Runtime state ─────────────────────────────────────────────────────────────
struct RuntimeItem {
    const SettingDef* def;
    HWND ctrl;                          // checkbox, edit, or combo
    std::vector<std::wstring> values;   // Choice: combo item values
};
struct RuntimeTab {
    HWND viewport;                      // scrollable child
    HWND content;                       // tall content child (moved on scroll)
    std::vector<RuntimeItem> items;
    int scroll = 0;
    int contentH = 0;
    int viewH = 0;
};

HWND g_dlg = nullptr;
HWND g_tab = nullptr;
RuntimeTab g_tabs[kTotalTabs];
int g_activeTab = 0;

// Tab content windows are STATIC controls, which do not pass WM_COMMAND from
// their child buttons up to the dialog. Forward it (and scrolling) explicitly.
WNDPROC g_staticOldProc = nullptr;
LRESULT CALLBACK ForwardingProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND || msg == WM_VSCROLL || msg == WM_MOUSEWHEEL) {
        return SendMessageW(g_dlg, msg, wp, lp);
    }
    return CallWindowProcW(g_staticOldProc, hwnd, msg, wp, lp);
}

HWND CreateForwardingStatic(HWND parent, int x, int y, int w, int h, DWORD style) {
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | style, x, y, w, h, parent, nullptr, nullptr, nullptr);
    if (wnd) {
        WNDPROC old = (WNDPROC)SetWindowLongPtrW(wnd, GWLP_WNDPROC, (LONG_PTR)ForwardingProc);
        if (!g_staticOldProc) g_staticOldProc = old;
    }
    return wnd;
}

HWND MakeLabel(HWND parent, const wchar_t* text, int x, int y, int w, int h) {
    HWND l = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y, w, h, parent, nullptr, nullptr, nullptr);
    SendMessageW(l, WM_SETFONT, (WPARAM)UiFont(), TRUE);
    return l;
}

HWND MakeButton(HWND parent, const wchar_t* text, UINT id, int x, int y, int w, int h, DWORD extra = 0) {
    HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | extra, x, y, w, h,
                             parent, (HMENU)(UINT_PTR)id, nullptr, nullptr);
    SendMessageW(b, WM_SETFONT, (WPARAM)UiFont(), TRUE);
    return b;
}

// ── Helpers ───────────────────────────────────────────────────────────────────
std::wstring GetSetting(const SettingDef& d) {
    const wchar_t* v = App_GetStringSetting(d.key);
    std::wstring out = v ? v : L"";
    App_FreeStringSetting(v);
    if (out.empty() && d.def) out = d.def;
    return out;
}

void AddChoices(HWND combo, const wchar_t* opts, std::vector<std::wstring>& values) {
    std::wstring s = opts;
    size_t start = 0;
    while (start <= s.size()) {
        size_t semi = s.find(L';', start);
        size_t len = (semi == std::wstring::npos) ? std::wstring::npos : (semi - start);
        std::wstring item = s.substr(start, len);
        size_t bar = item.find(L'|');
        if (bar != std::wstring::npos) {
            values.push_back(item.substr(0, bar));
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)item.substr(bar + 1).c_str());
        }
        if (semi == std::wstring::npos) break;
        start = semi + 1;
    }
}

void SelectChoice(HWND combo, const std::vector<std::wstring>& values, const std::wstring& val) {
    int idx = 0;
    for (const auto& v : values) {
        if (v == val) {
            SendMessageW(combo, CB_SETCURSEL, (WPARAM)idx, 0);
            return;
        }
        ++idx;
    }
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
}

std::wstring GetChoice(HWND combo, const std::vector<std::wstring>& values) {
    int idx = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (idx >= 0 && idx < (int)values.size()) return values[idx];
    return L"";
}

std::wstring GetEditText(HWND edit) {
    int n = GetWindowTextLengthW(edit);
    std::wstring s(n, L'\0');
    if (n) GetWindowTextW(edit, &s[0], n + 1);
    return s;
}

void BuildWidgetsTab() {
    RuntimeTab& rt = g_tabs[kWidgetsTabIndex];
    if (!rt.viewport) return;
    HFONT font = UiFont();
    rt.content = CreateForwardingStatic(rt.viewport, 0, 0, 580, rt.viewH, WS_VISIBLE | SS_NOTIFY);

    g_widgetsTab.listbox = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL,
        12, 8, 380, rt.viewH - 16, rt.content, nullptr, nullptr, nullptr);
    SendMessageW(g_widgetsTab.listbox, WM_SETFONT, (WPARAM)font, TRUE);

    const int bx = 404;
    g_widgetsTab.btnUp = CreateWindowExW(0, L"BUTTON", L"Up", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 8, 150, 24, rt.content, (HMENU)0x300, nullptr, nullptr);
    g_widgetsTab.btnDown = CreateWindowExW(0, L"BUTTON", L"Down", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 36, 150, 24, rt.content, (HMENU)0x301, nullptr, nullptr);
    g_widgetsTab.btnAddText = CreateWindowExW(0, L"BUTTON", L"Add Text", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 72, 150, 24, rt.content, (HMENU)0x302, nullptr, nullptr);
    g_widgetsTab.btnAddShortcut = CreateWindowExW(0, L"BUTTON", L"Add Shortcut", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 100, 150, 24, rt.content, (HMENU)0x303, nullptr, nullptr);
    g_widgetsTab.btnEdit = CreateWindowExW(0, L"BUTTON", L"Edit", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 128, 150, 24, rt.content, (HMENU)0x304, nullptr, nullptr);
    g_widgetsTab.btnRemove = CreateWindowExW(0, L"BUTTON", L"Remove", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 156, 150, 24, rt.content, (HMENU)0x305, nullptr, nullptr);
    g_widgetsTab.btnAddBuiltin = CreateWindowExW(0, L"BUTTON", L"Add Built-in...", WS_CHILD | WS_VISIBLE | WS_TABSTOP, bx, 192, 150, 24, rt.content, (HMENU)0x306, nullptr, nullptr);
    for (HWND b : {g_widgetsTab.btnUp, g_widgetsTab.btnDown, g_widgetsTab.btnAddText,
                   g_widgetsTab.btnAddShortcut, g_widgetsTab.btnEdit, g_widgetsTab.btnRemove,
                   g_widgetsTab.btnAddBuiltin}) {
        SendMessageW(b, WM_SETFONT, (WPARAM)font, TRUE);
    }
    ReloadWidgetsListbox();
}

void RefreshStartupStatus() {
    if (!g_systemTab.startup) return;
    StartupManager::Info info = StartupManager::QueryStatus();
    SendMessageW(g_systemTab.startup, BM_SETCHECK,
                 info.status == StartupManager::Status::Enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    std::wstring text = StartupManager::StatusText(info.status);
    if (info.status == StartupManager::Status::OtherCopy) text += L"\n" + info.registeredExe;
    SetWindowTextW(g_systemTab.startupStatus, text.c_str());
    if (g_systemTab.updateStatus) SetWindowTextW(g_systemTab.updateStatus, UpdateUi::StatusLine().c_str());
}

void BuildSystemTab() {
    RuntimeTab& rt = g_tabs[kSystemTabIndex];
    if (!rt.viewport) return;
    const int viewW = 580;
    rt.contentH = 680;
    rt.content = CreateForwardingStatic(rt.viewport, 0, 0, viewW, rt.contentH, WS_VISIBLE | SS_NOTIFY);
    HWND c = rt.content;

    const char* channel = DI_RELEASE_CHANNEL;
    std::wstring version = std::wstring(DI_PRODUCT_WNAME) + L"   Version " + DI_VERSION_WSTRING + L" (" +
                           DiArchitecture() + L", " + std::wstring(channel, channel + strlen(channel)) + L" channel)";
    MakeLabel(c, version.c_str(), kMarginX, 8, viewW - 2 * kMarginX, 20);

    MakeLabel(c, L"Startup", kMarginX, 40, 200, 18);
    g_systemTab.startup = MakeButton(c, L"Start Dynamic Island when I sign in to Windows", kIdStartup,
                                     kMarginX + 8, 60, viewW - 2 * kMarginX - 8, 22, BS_AUTOCHECKBOX);
    g_systemTab.startupStatus = MakeLabel(c, L"", kMarginX + 26, 84, viewW - 2 * kMarginX - 26, 34);
    MakeLabel(c, L"Delay after sign-in", kMarginX + 8, 124, 180, 20);
    g_systemTab.delay = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                        kMarginX + 200, 120, 160, 200, c, nullptr, nullptr, nullptr);
    SendMessageW(g_systemTab.delay, WM_SETFONT, (WPARAM)UiFont(), TRUE);
    g_systemTab.delayValues.clear();
    AddChoices(g_systemTab.delay, DELAY_OPTS, g_systemTab.delayValues);
    {
        const wchar_t* v = App_GetStringSetting(L"General.StartupDelaySeconds");
        SelectChoice(g_systemTab.delay, g_systemTab.delayValues, v ? v : L"0");
        App_FreeStringSetting(v);
    }

    MakeLabel(c, L"Settings backup", kMarginX, 164, 200, 18);
    const int bw = 132, bh = 26, by = 186;
    MakeButton(c, L"Export settings...", kIdExport, kMarginX + 8, by, bw, bh);
    MakeButton(c, L"Import settings...", kIdImport, kMarginX + 8 + (bw + 6), by, bw, bh);
    MakeButton(c, L"Restore defaults...", kIdRestore, kMarginX + 8 + 2 * (bw + 6), by, bw, bh);
    MakeButton(c, L"Open settings folder", kIdOpenFolder, kMarginX + 8 + 3 * (bw + 6), by, bw, bh);
    MakeLabel(c, L"Backups contain your settings only (and, if you choose, the File Tray list of file paths). "
                 L"Before every import or reset a copy of your current settings is saved in the "
                 L"\"backups\" folder.",
              kMarginX + 8, by + 36, viewW - 2 * kMarginX - 8, 48);

    const int uy = by + 96;
    MakeLabel(c, L"Updates", kMarginX, uy, 200, 18);
    g_systemTab.autoUpdate = MakeButton(c, L"Check for updates automatically (once a day)", 0, kMarginX + 8, uy + 20,
                                        viewW - 2 * kMarginX - 8, 22, BS_AUTOCHECKBOX);
    SendMessageW(g_systemTab.autoUpdate, BM_SETCHECK, App_GetIntSetting(L"Updates.AutoCheck") ? BST_CHECKED : BST_UNCHECKED, 0);
    MakeLabel(c, L"Update channel", kMarginX + 8, uy + 54, 180, 20);
    g_systemTab.channel = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                          kMarginX + 200, uy + 50, 340, 200, c, nullptr, nullptr, nullptr);
    SendMessageW(g_systemTab.channel, WM_SETFONT, (WPARAM)UiFont(), TRUE);
    g_systemTab.channelValues.clear();
    AddChoices(g_systemTab.channel, CHANNEL_OPTS, g_systemTab.channelValues);
    {
        const wchar_t* v = App_GetStringSetting(L"Updates.Channel");
        SelectChoice(g_systemTab.channel, g_systemTab.channelValues, (v && *v) ? v : L"" DI_RELEASE_CHANNEL);
        App_FreeStringSetting(v);
    }
    MakeButton(c, L"Check for updates now", kIdCheckUpdates, kMarginX + 8, uy + 84, 170, 26);
    g_systemTab.updateStatus = MakeLabel(c, L"", kMarginX + 190, uy + 82, viewW - 2 * kMarginX - 190, 34);
    if (!UpdateUi::IsConfigured()) {
        EnableWindow(g_systemTab.autoUpdate, FALSE);
        EnableWindow(g_systemTab.channel, FALSE);
    }

    const int dy = uy + 136;
    MakeLabel(c, L"Diagnostics", kMarginX, dy, 200, 18);
    MakeLabel(c, L"Log detail", kMarginX + 8, dy + 26, 180, 20);
    g_systemTab.logLevel = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                           kMarginX + 200, dy + 22, 200, 200, c, nullptr, nullptr, nullptr);
    SendMessageW(g_systemTab.logLevel, WM_SETFONT, (WPARAM)UiFont(), TRUE);
    g_systemTab.logLevelValues.clear();
    AddChoices(g_systemTab.logLevel, L"error|Errors only;warn|Warnings;info|Normal (recommended);debug|Detailed",
               g_systemTab.logLevelValues);
    {
        const wchar_t* v = App_GetStringSetting(L"Diagnostics.LogLevel");
        SelectChoice(g_systemTab.logLevel, g_systemTab.logLevelValues, (v && *v) ? v : L"info");
        App_FreeStringSetting(v);
    }
    g_systemTab.crashDumps = MakeButton(c, L"Save a crash report on this PC if Dynamic Island crashes", 0, kMarginX + 8,
                                        dy + 54, viewW - 2 * kMarginX - 8, 22, BS_AUTOCHECKBOX);
    SendMessageW(g_systemTab.crashDumps, BM_SETCHECK, App_GetIntSetting(L"Diagnostics.CrashDumps") ? BST_CHECKED : BST_UNCHECKED, 0);
    MakeButton(c, L"Check app health", kIdHealth, kMarginX + 8, dy + 84, bw, bh);
    MakeButton(c, L"Export diagnostics...", kIdExportDiagnostics, kMarginX + 8 + (bw + 6), dy + 84, bw, bh);
    MakeButton(c, L"Open logs folder", kIdOpenLogs, kMarginX + 8 + 2 * (bw + 6), dy + 84, bw, bh);
    MakeLabel(c, L"Logs and crash reports stay on this PC. Nothing is sent anywhere; you decide whether to share an export.",
              kMarginX + 8, dy + 118, viewW - 2 * kMarginX - 8, 34);

    const int iy = dy + 160;
    MakeLabel(c, L"Integrations", kMarginX, iy, 200, 18);
    g_systemTab.liveActivities = MakeButton(c, L"Let apps on this PC show activities on the island (Live Activities API)", 0,
                                            kMarginX + 8, iy + 20, viewW - 2 * kMarginX - 8, 22, BS_AUTOCHECKBOX);
    SendMessageW(g_systemTab.liveActivities, BM_SETCHECK, App_GetIntSetting(L"LiveActivities.Enabled") ? BST_CHECKED : BST_UNCHECKED, 0);
    MakeLabel(c, L"Local only: a named pipe that only your Windows account can open. See docs\\LIVE_ACTIVITIES.md.",
              kMarginX + 26, iy + 44, viewW - 2 * kMarginX - 26, 20);

    RefreshStartupStatus();
}

void BuildTab(int tabIndex) {
    if (tabIndex == kWidgetsTabIndex) {
        BuildWidgetsTab();
        return;
    }
    if (tabIndex == kSystemTabIndex) {
        BuildSystemTab();
        return;
    }
    RuntimeTab& rt = g_tabs[tabIndex];
    const TabDef& tab = kTabs[tabIndex];

    rt.contentH = kMarginTop + tab.count * (kRowH + kRowGap);
    const int viewW = 580;

    rt.content = CreateForwardingStatic(rt.viewport, 0, 0, viewW, rt.contentH, WS_VISIBLE | SS_NOTIFY);
    rt.items.reserve(tab.count);

    HFONT font = UiFont();
    int y = kMarginTop;
    for (int i = 0; i < tab.count; ++i) {
        const SettingDef& d = tab.items[i];
        RuntimeItem item;
        item.def = &d;
        std::wstring cur = GetSetting(d);
        if (d.type == SettingType::Bool) {
            item.ctrl = CreateWindowExW(0, L"BUTTON", d.label,
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                kMarginX, y, viewW - 2 * kMarginX, kRowH - 2, rt.content, nullptr, nullptr, nullptr);
            int on = (_wcsicmp(cur.c_str(), L"true") == 0 || _wtoi(cur.c_str()) != 0) ? BST_CHECKED : BST_UNCHECKED;
            SendMessageW(item.ctrl, BM_SETCHECK, on, 0);
        } else {
            HWND lab = CreateWindowExW(0, L"STATIC", d.label, WS_CHILD | WS_VISIBLE,
                kMarginX, y + 3, kLabelW, kRowH - 4, rt.content, nullptr, nullptr, nullptr);
            SendMessageW(lab, WM_SETFONT, (WPARAM)font, TRUE);
            int cx = kMarginX + kLabelW + 8;
            int cw = viewW - cx - kMarginX;
            if (d.type == SettingType::Int || d.type == SettingType::String) {
                item.ctrl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", cur.c_str(),
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                    cx, y, cw, kRowH - 2, rt.content, nullptr, nullptr, nullptr);
            } else {  // Choice
                item.ctrl = CreateWindowExW(0, L"COMBOBOX", L"",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                    cx, y, cw, kRowH * 8, rt.content, nullptr, nullptr, nullptr);
                AddChoices(item.ctrl, d.options, item.values);
                SelectChoice(item.ctrl, item.values, cur);
            }
        }
        SendMessageW(item.ctrl, WM_SETFONT, (WPARAM)font, TRUE);
        rt.items.push_back(std::move(item));
        y += kRowH + kRowGap;
    }
}

void DestroyTab(int tabIndex) {
    RuntimeTab& rt = g_tabs[tabIndex];
    for (auto& it : rt.items) {
        if (it.ctrl) DestroyWindow(it.ctrl);
    }
    rt.items.clear();
    if (rt.content) DestroyWindow(rt.content);
    rt.content = nullptr;
    rt.scroll = 0;
    if (tabIndex == kWidgetsTabIndex) {
        g_widgetsTab.listbox = nullptr;
        g_widgetsTab.btnUp = g_widgetsTab.btnDown = nullptr;
        g_widgetsTab.btnAddText = g_widgetsTab.btnAddShortcut = nullptr;
        g_widgetsTab.btnEdit = g_widgetsTab.btnRemove = nullptr;
        g_widgetsTab.btnAddBuiltin = nullptr;
    }
    if (tabIndex == kSystemTabIndex) {
        g_systemTab = SystemTabState{};
    }
}

void UpdateScrollbar(int idx) {
    RuntimeTab& rt = g_tabs[idx];
    int maxScroll = std::max(0, rt.contentH - rt.viewH);
    rt.scroll = std::max(0, std::min(rt.scroll, maxScroll));
    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = rt.contentH;
    si.nPage = rt.viewH;
    si.nPos = rt.scroll;
    SetScrollInfo(rt.viewport, SB_VERT, &si, TRUE);
    if (rt.content) {
        SetWindowPos(rt.content, nullptr, 0, -rt.scroll, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }
}

void SelectTab(int idx) {
    if (idx < 0 || idx >= kTotalTabs || idx == g_activeTab) return;
    ShowWindow(g_tabs[g_activeTab].viewport, SW_HIDE);
    g_activeTab = idx;
    ShowWindow(g_tabs[g_activeTab].viewport, SW_SHOW);
    SendMessageW(g_tab, TCM_SETCURSEL, (WPARAM)idx, 0);
}

// Read every control and write to the shim, then flush + reload.
void ApplySettings() {
    for (int t = 0; t < kTabCount; ++t) {
        for (auto& it : g_tabs[t].items) {
            const SettingDef& d = *it.def;
            std::wstring val;
            if (d.type == SettingType::Bool) {
                val = (SendMessageW(it.ctrl, BM_GETCHECK, 0, 0) == BST_CHECKED) ? L"true" : L"false";
            } else if (d.type == SettingType::Choice) {
                val = GetChoice(it.ctrl, it.values);
            } else {
                val = GetEditText(it.ctrl);
                if (d.type == SettingType::Int) {
                    int n = (int)wcstol(val.c_str(), nullptr, 10);
                    n = std::max(d.minVal, std::min(d.maxVal, n));
                    wchar_t buf[16];
                    swprintf_s(buf, L"%d", n);
                    val = buf;
                }
            }
            App_SetStringSetting(d.key, val.c_str());
        }
    }
    SaveWidgetsState();
    if (g_systemTab.delay) {
        App_SetStringSetting(L"General.StartupDelaySeconds", GetChoice(g_systemTab.delay, g_systemTab.delayValues).c_str());
    }
    if (g_systemTab.autoUpdate && UpdateUi::IsConfigured()) {
        App_SetStringSetting(L"Updates.AutoCheck",
                            SendMessageW(g_systemTab.autoUpdate, BM_GETCHECK, 0, 0) == BST_CHECKED ? L"true" : L"false");
        App_SetStringSetting(L"Updates.Channel", GetChoice(g_systemTab.channel, g_systemTab.channelValues).c_str());
    }
    if (g_systemTab.logLevel) {
        const std::wstring level = GetChoice(g_systemTab.logLevel, g_systemTab.logLevelValues);
        const bool dumps = SendMessageW(g_systemTab.crashDumps, BM_GETCHECK, 0, 0) == BST_CHECKED;
        App_SetStringSetting(L"Diagnostics.LogLevel", level.c_str());
        App_SetStringSetting(L"Diagnostics.CrashDumps", dumps ? L"true" : L"false");
        Log::SetLevel(Log::ParseLevel(level.c_str()));
        CrashHandler::SetWriteDumps(dumps);
    }
    if (g_systemTab.liveActivities) {
        const bool live = SendMessageW(g_systemTab.liveActivities, BM_GETCHECK, 0, 0) == BST_CHECKED;
        App_SetStringSetting(L"LiveActivities.Enabled", live ? L"true" : L"false");
        IslandSetLiveActivitiesEnabled(live);
    }
    App_SaveSettings();
    AppModSettingsChanged();

    // Startup lives in the registry, not settings.ini: apply only on a change.
    if (g_systemTab.startup) {
        const bool want = SendMessageW(g_systemTab.startup, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const StartupManager::Status now = StartupManager::QueryStatus().status;
        const bool have = now == StartupManager::Status::Enabled;
        std::wstring err;
        bool ok = true;
        if (want && !have) {
            ok = StartupManager::EnableStartup(&err);
        } else if (!want && (now == StartupManager::Status::Enabled || now == StartupManager::Status::DisabledByUser)) {
            ok = StartupManager::DisableStartup(&err);
        }
        if (!ok) MessageBoxW(g_dlg, err.c_str(), L"Start with Windows", MB_OK | MB_ICONERROR);
        RefreshStartupStatus();
    }
}

// Rebuilds every tab from the current settings (after import / reset).
void ReloadAllTabs() {
    for (int i = 0; i < kTotalTabs; ++i) DestroyTab(i);
    LoadWidgetsState();
    BuildTab(g_activeTab);
    UpdateScrollbar(g_activeTab);
}

bool PickFile(HWND owner, bool save, std::wstring* path) {
    wchar_t file[MAX_PATH * 4] = {};
    if (save) wcsncpy_s(file, SettingsBackup::DefaultExportFileName().c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Dynamic Island settings backup (*.zip)\0*.zip\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = (DWORD)(sizeof(file) / sizeof(file[0]));
    ofn.lpstrDefExt = L"zip";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    if (ok) *path = file;
    return ok != FALSE;
}

std::wstring JoinFirst(const std::vector<std::wstring>& items, size_t max, const wchar_t* bullet) {
    std::wstring out;
    for (size_t i = 0; i < items.size() && i < max; ++i) out += bullet + items[i] + L"\n";
    if (items.size() > max) out += bullet + std::wstring(L"... and ") + std::to_wstring(items.size() - max) + L" more\n";
    return out;
}

void DoExport(HWND owner) {
    std::wstring path;
    if (!PickFile(owner, true, &path)) return;
    int tray = MessageBoxW(owner,
        L"Include your File Tray list in the backup?\n\nOnly the list of file paths is saved; the files themselves are not copied.",
        L"Export settings", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (tray == IDCANCEL) return;
    SettingsBackup::Result r = SettingsBackup::Export(path, tray == IDYES);
    MessageBoxW(owner, r.message.c_str(), L"Export settings", MB_OK | (r.ok ? MB_ICONINFORMATION : MB_ICONERROR));
}

void DoImport(HWND owner) {
    std::wstring path;
    if (!PickFile(owner, false, &path)) return;
    SettingsBackup::Preview p = SettingsBackup::Inspect(path);
    if (!p.valid) {
        MessageBoxW(owner, (L"This backup cannot be imported.\n\n" + p.error).c_str(), L"Import settings",
                    MB_OK | MB_ICONERROR);
        return;
    }
    std::wstring msg = L"Replace your current settings with this backup?\n\n";
    msg += L"Made by version: " + (p.appVersion.empty() ? std::wstring(L"unknown") : p.appVersion) + L"\n";
    msg += L"Settings in backup: " + std::to_wstring(p.settingCount) + L"\n";
    if (p.hasFileTray) msg += L"Includes a File Tray list (applies after restarting Dynamic Island).\n";
    if (!p.unknownKeys.empty()) msg += L"\nSettings this version does not recognise (kept unchanged):\n" + JoinFirst(p.unknownKeys, 5, L"  - ");
    if (!p.warnings.empty()) msg += L"\nWarnings:\n" + JoinFirst(p.warnings, 5, L"  - ");
    if (!p.shortcutTargets.empty()) {
        msg += L"\nThis backup adds shortcut widgets that open:\n" + JoinFirst(p.shortcutTargets, 8, L"  - ");
        msg += L"Only continue if you trust where this file came from.\n";
    }
    msg += L"\nUnsaved changes in this window will be discarded. A copy of your current settings is saved first.";
    if (MessageBoxW(owner, msg.c_str(), L"Import settings", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    SettingsBackup::Result r = SettingsBackup::Import(path);
    if (r.ok) {
        AppModSettingsChanged();
        ReloadAllTabs();
    }
    MessageBoxW(owner, r.message.c_str(), L"Import settings", MB_OK | (r.ok ? MB_ICONINFORMATION : MB_ICONERROR));
}

void DoExportDiagnostics(HWND owner) {
    wchar_t file[MAX_PATH * 4] = {};
    wcsncpy_s(file, DiagnosticsExport::DefaultFileName().c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"ZIP file (*.zip)\0*.zip\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = (DWORD)(sizeof(file) / sizeof(file[0]));
    ofn.lpstrDefExt = L"zip";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&ofn)) return;
    DiagnosticsExport::Options o;
    o.includeSettings = MessageBoxW(owner,
        L"Include your settings file?\n\nIt helps reproduce display problems but may contain your weather city and the text of custom widgets.",
        L"Export diagnostics", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    o.includeCrashDumps = MessageBoxW(owner,
        L"Include crash reports (minidumps), if any?\n\nThey contain program state at the moment of a crash and can include fragments of what was on screen.",
        L"Export diagnostics", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    std::wstring msg;
    const bool ok = DiagnosticsExport::Export(file, o, &msg);
    MessageBoxW(owner, msg.c_str(), L"Export diagnostics", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
}

void DoRestoreDefaults(HWND owner) {
    if (MessageBoxW(owner,
            L"Restore all settings to their defaults?\n\nYour current settings are saved to the backups folder first. "
            L"Start with Windows, the File Tray and the lyrics cache are not changed.",
            L"Restore defaults", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
        return;
    }
    SettingsBackup::Result r = SettingsBackup::RestoreDefaults();
    if (r.ok) {
        AppModSettingsChanged();
        ReloadAllTabs();
    }
    MessageBoxW(owner, r.message.c_str(), L"Restore defaults", MB_OK | (r.ok ? MB_ICONINFORMATION : MB_ICONERROR));
}

// ── Prompt dialog (add/edit a custom widget) ──────────────────────────────────
struct PromptData {
    std::wstring label;
    std::wstring content;
    std::wstring title;
    std::wstring labelField;
    std::wstring contentField;
    bool browse = false;  // shortcut prompt: offer Browse... for the target
    bool ok = false;
};

// Text boxes need their own IDs: IDOK and IDCANCEL are 1 and 2, and an edit
// control's change notification is also WM_COMMAND with its ID.
constexpr int kPromptLabelId = 101;
constexpr int kPromptContentId = 102;
constexpr int kPromptBrowseId = 103;

LRESULT CALLBACK PromptProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            PromptData* pd = (PromptData*)((CREATESTRUCTW*)lp)->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)pd);
            HFONT font = UiFont();
            HWND l1 = CreateWindowExW(0, L"STATIC", pd->labelField.c_str(), WS_CHILD | WS_VISIBLE, 12, 12, 130, 20, hwnd, nullptr, nullptr, nullptr);
            HWND e1 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", pd->label.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 12, 34, 250, 22, hwnd, (HMENU)kPromptLabelId, nullptr, nullptr);
            HWND l2 = CreateWindowExW(0, L"STATIC", pd->contentField.c_str(), WS_CHILD | WS_VISIBLE, 12, 66, 130, 20, hwnd, nullptr, nullptr, nullptr);
            HWND e2 = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", pd->content.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 12, 88, pd->browse ? 170 : 250, 22, hwnd, (HMENU)kPromptContentId, nullptr, nullptr);
            if (pd->browse) {
                HWND bb = CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 188, 87, 74, 24, hwnd, (HMENU)kPromptBrowseId, nullptr, nullptr);
                SendMessageW(bb, WM_SETFONT, (WPARAM)font, TRUE);
            }
            CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP, 108, 122, 70, 26, hwnd, (HMENU)IDOK, nullptr, nullptr);
            CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 192, 122, 70, 26, hwnd, (HMENU)IDCANCEL, nullptr, nullptr);
            SendMessageW(e1, WM_SETFONT, (WPARAM)font, TRUE);
            SendMessageW(e2, WM_SETFONT, (WPARAM)font, TRUE);
            SendMessageW(l1, WM_SETFONT, (WPARAM)font, TRUE);
            SendMessageW(l2, WM_SETFONT, (WPARAM)font, TRUE);
            return 0;
        }
        case WM_COMMAND: {
            // Only real button clicks; ignore edit-box change notifications.
            if (HIWORD(wp) != BN_CLICKED) return 0;
            if (LOWORD(wp) == kPromptBrowseId) {
                wchar_t file[MAX_PATH] = {};
                OPENFILENAMEW ofn{};
                ofn.lStructSize = sizeof(ofn);
                ofn.hwndOwner = hwnd;
                ofn.lpstrFilter = L"Apps and shortcuts (*.exe;*.lnk;*.url;*.bat;*.cmd)\0*.exe;*.lnk;*.url;*.bat;*.cmd\0All files (*.*)\0*.*\0";
                ofn.lpstrFile = file;
                ofn.nMaxFile = MAX_PATH;
                ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NODEREFERENCELINKS;
                if (GetOpenFileNameW(&ofn)) {
                    SetDlgItemTextW(hwnd, kPromptContentId, file);
                    // Fill an empty label with the file name, without extension.
                    if (GetWindowTextLengthW(GetDlgItem(hwnd, kPromptLabelId)) == 0) {
                        std::wstring name = file;
                        size_t slash = name.find_last_of(L"\\/");
                        if (slash != std::wstring::npos) name = name.substr(slash + 1);
                        size_t dot = name.find_last_of(L'.');
                        if (dot != std::wstring::npos && dot > 0) name = name.substr(0, dot);
                        SetDlgItemTextW(hwnd, kPromptLabelId, name.c_str());
                    }
                }
                return 0;
            }
            if (LOWORD(wp) == IDOK) {
                PromptData* pd = (PromptData*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
                wchar_t buf[2048];
                GetDlgItemTextW(hwnd, kPromptLabelId, buf, 2048); pd->label = buf;
                GetDlgItemTextW(hwnd, kPromptContentId, buf, 2048); pd->content = buf;
                pd->ok = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
            return 0;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool PromptCustomWidget(HINSTANCE hInst, HWND owner, const std::wstring& title,
                        const std::wstring& labelField, const std::wstring& contentField,
                        std::wstring& label, std::wstring& content, bool browse) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = PromptProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"DynamicIslandPrompt";
        RegisterClassExW(&wc);
        registered = true;
    }
    PromptData pd;
    pd.title = title; pd.labelField = labelField; pd.contentField = contentField;
    pd.label = label; pd.content = content; pd.browse = browse;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"DynamicIslandPrompt", title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 290, 190,
        owner, nullptr, hInst, &pd);
    if (!dlg) return false;
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    EnableWindow(owner, FALSE);
    RunModalLoop(dlg);
    if (IsWindow(owner)) EnableWindow(owner, TRUE);
    if (pd.ok) { label = pd.label; content = pd.content; }
    return pd.ok;
}

// ── Dialog procedure ──────────────────────────────────────────────────────────
WNDPROC g_viewportOldProc = nullptr;
LRESULT CALLBACK ViewportProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // Forward scrollbar drags and the mouse wheel to the dialog for the active tab.
    if (msg == WM_VSCROLL || msg == WM_MOUSEWHEEL) {
        return SendMessageW(g_dlg, msg, wp, lp);
    }
    return CallWindowProcW(g_viewportOldProc, hwnd, msg, wp, lp);
}

LRESULT CALLBACK DlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_dlg = hwnd;
            // Tab control
            g_tab = CreateWindowExW(0, WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE,
                                    8, 8, 604, 380, hwnd, nullptr, nullptr, nullptr);
            HFONT font = UiFont();
            SendMessageW(g_tab, WM_SETFONT, (WPARAM)font, TRUE);
            for (int i = 0; i < kTabCount; ++i) {
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = const_cast<wchar_t*>(kTabs[i].name);
                SendMessageW(g_tab, TCM_INSERTITEMW, (WPARAM)i, (LPARAM)&ti);
            }
            {
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = const_cast<wchar_t*>(L"Widgets");
                SendMessageW(g_tab, TCM_INSERTITEMW, (WPARAM)kWidgetsTabIndex, (LPARAM)&ti);
            }
            {
                TCITEMW ti{};
                ti.mask = TCIF_TEXT;
                ti.pszText = const_cast<wchar_t*>(L"System");
                SendMessageW(g_tab, TCM_INSERTITEMW, (WPARAM)kSystemTabIndex, (LPARAM)&ti);
            }
            // Viewport rect (display area of the tab control)
            RECT vr;
            GetClientRect(g_tab, &vr);
            SendMessageW(g_tab, TCM_ADJUSTRECT, FALSE, (LPARAM)&vr);
            // Create one scrollable viewport per tab, inside the tab's display area.
            for (int i = 0; i < kTotalTabs; ++i) {
                int vw = vr.right - vr.left - 8;
                int vh = vr.bottom - vr.top - 8;
                g_tabs[i].viewH = vh;
                g_tabs[i].viewport = CreateWindowExW(0, L"STATIC", L"",
                    WS_CHILD | WS_VSCROLL, vr.left + 4, vr.top + 4, vw, vh,
                    g_tab, nullptr, nullptr, nullptr);
                // Subclass every viewport (previously only the first one was).
                WNDPROC old = (WNDPROC)SetWindowLongPtrW(g_tabs[i].viewport,
                    GWLP_WNDPROC, (LONG_PTR)ViewportProc);
                if (!g_viewportOldProc) g_viewportOldProc = old;
            }
            LoadWidgetsState();
            BuildTab(0);
            UpdateScrollbar(0);
            ShowWindow(g_tabs[0].viewport, SW_SHOW);
            // Buttons
            CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP,
                            424, 398, 72, 26, hwnd, (HMENU)IDOK, nullptr, nullptr);
            CreateWindowExW(0, L"BUTTON", L"Apply", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                            500, 398, 72, 26, hwnd, (HMENU)0x200, nullptr, nullptr);
            CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                            576 - 72, 398, 72, 26, hwnd, (HMENU)IDCANCEL, nullptr, nullptr);
            return 0;
        }

        case WM_NOTIFY: {
            NMHDR* nm = (NMHDR*)lp;
            if (nm->hwndFrom == g_tab && nm->code == TCN_SELCHANGE) {
                int idx = (int)SendMessageW(g_tab, TCM_GETCURSEL, 0, 0);
                if (!g_tabs[idx].content) BuildTab(idx);
                UpdateScrollbar(idx);
                SelectTab(idx);
            }
            return 0;
        }

        case WM_VSCROLL: {
            RuntimeTab& rt = g_tabs[g_activeTab];
            int newScroll = rt.scroll;
            switch (LOWORD(wp)) {
                case SB_LINEUP: newScroll -= 12; break;
                case SB_LINEDOWN: newScroll += 12; break;
                case SB_PAGEUP: newScroll -= rt.viewH; break;
                case SB_PAGEDOWN: newScroll += rt.viewH; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: newScroll = HIWORD(wp); break;
                default: return 0;
            }
            rt.scroll = newScroll;
            UpdateScrollbar(g_activeTab);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            int delta = (short)HIWORD(wp);
            g_tabs[g_activeTab].scroll -= (delta / 120) * 36;
            UpdateScrollbar(g_activeTab);
            return 0;
        }

        case WM_COMMAND: {
            if (LOWORD(wp) == IDOK) {
                ApplySettings();
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wp) == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wp) == 0x200) {  // Apply
                ApplySettings();
                return 0;
            }
            if (LOWORD(wp) >= 0x300 && LOWORD(wp) <= 0x306 && HIWORD(wp) == BN_CLICKED) {  // Widgets tab buttons
                HandleWidgetsButton(LOWORD(wp), hwnd);
                return 0;
            }
            switch (LOWORD(wp)) {
                case kIdExport: DoExport(hwnd); return 0;
                case kIdImport: DoImport(hwnd); return 0;
                case kIdRestore: DoRestoreDefaults(hwnd); return 0;
                case kIdOpenLogs:
                    ShellExecuteW(hwnd, L"open", (Shim_ConfigDir() + L"Logs").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
                case kIdHealth:
                    MessageBoxW(hwnd, DiagnosticsExport::BuildReport().c_str(), L"Dynamic Island health", MB_OK | MB_ICONINFORMATION);
                    return 0;
                case kIdExportDiagnostics:
                    DoExportDiagnostics(hwnd);
                    return 0;
                case kIdCheckUpdates:
                    UpdateUi::CheckNow(hwnd);
                    RefreshStartupStatus();
                    return 0;
                case kIdOpenFolder:
                    ShellExecuteW(hwnd, L"open", Shim_ConfigDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return 0;
            }
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            for (int i = 0; i < kTotalTabs; ++i) DestroyTab(i);
            for (auto& t : g_tabs) t = RuntimeTab{};
            g_activeTab = 0;
            g_dlg = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void ShowSettingsDialog(HINSTANCE hInst, HWND owner) {
    // Already open (tray clicked twice, or a second launch asked us to show it).
    if (g_dlg && IsWindow(g_dlg)) {
        ShowWindow(g_dlg, SW_RESTORE);
        SetForegroundWindow(g_dlg);
        return;
    }
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_TAB_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101 /* IDI_APP */));
    wc.lpszClassName = L"DynamicIslandSettingsDialog";
    RegisterClassExW(&wc);

    HWND dlg = nullptr;
    {
        // Windows created now get the GDI-scaled context; children created
        // later inherit it from the dialog automatically.
        ScopedDpiUnaware dpiScope;
        int sw = GetSystemMetrics(SM_CXSCREEN);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        int w = 628, h = 470;
        dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, wc.lpszClassName,
            L"Dynamic Island Settings",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
            (sw - w) / 2, (sh - h) / 2, w, h, owner, nullptr, hInst, nullptr);
    }

    if (!dlg) return;
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);

    SetForegroundWindow(dlg);

    EnableWindow(owner, FALSE);
    RunModalLoop(dlg);
    if (IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
}
