// ui_util.h — shared helpers for the standalone build's Win32 windows.
#pragma once

#include <windows.h>

namespace UiUtil {

// The dialogs use fixed pixel coordinates. The process is per-monitor DPI
// aware (resources/app.manifest), so dialogs are created GDI-scaled instead:
// Windows scales them to the monitor's DPI and keeps text sharp.
class ScopedDpiUnaware {
public:
    ScopedDpiUnaware() {
        using Fn = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
        fn_ = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetThreadDpiAwarenessContext"));
        if (fn_) {
            prev_ = fn_(DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED);
            if (!prev_) prev_ = fn_(DPI_AWARENESS_CONTEXT_UNAWARE);  // before Windows 10 1809
        }
    }
    ~ScopedDpiUnaware() {
        if (fn_ && prev_) fn_(prev_);
    }
    ScopedDpiUnaware(const ScopedDpiUnaware&) = delete;
    ScopedDpiUnaware& operator=(const ScopedDpiUnaware&) = delete;

private:
    DPI_AWARENESS_CONTEXT(WINAPI* fn_)(DPI_AWARENESS_CONTEXT) = nullptr;
    DPI_AWARENESS_CONTEXT prev_ = nullptr;
};

// System message font (Segoe UI on Windows 10/11); `bold`/`scale` for headings.
inline HFONT UiFont(bool bold = false) {
    static HFONT normal = nullptr, heading = nullptr;
    HFONT& slot = bold ? heading : normal;
    if (!slot) {
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof(ncm);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
            if (bold) {
                ncm.lfMessageFont.lfWeight = FW_SEMIBOLD;
                ncm.lfMessageFont.lfHeight = ncm.lfMessageFont.lfHeight * 4 / 3;
            }
            slot = CreateFontIndirectW(&ncm.lfMessageFont);
        }
        if (!slot) slot = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
    return slot;
}

// Runs a nested modal loop until `dlg` is destroyed. If WM_QUIT arrives
// (Exit from the tray, or the installer asks the app to close) it is re-posted
// so the main loop still sees it. Tab navigation is intentionally disabled.
inline void RunModalLoop(HWND dlg) {
    MSG m;
    while (IsWindow(dlg)) {
        BOOL r = GetMessageW(&m, nullptr, 0, 0);
        if (r == 0) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (r < 0) break;
        if (m.message == WM_KEYDOWN && m.wParam == VK_TAB) continue;
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

}  // namespace UiUtil
