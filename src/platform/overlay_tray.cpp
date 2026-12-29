#include "platform/overlay_tray.hpp"
#include "utils/logger.hpp"
#include <shellapi.h>
#include <mmsystem.h>
#include <algorithm>
#include <cstdio>

namespace om {

static constexpr UINT WM_TRAY_CALLBACK = WM_APP + 1;

OverlayTray::~OverlayTray() {
    shutdown();
}

HICON OverlayTray::create_battery_hicon(uint8_t pct, bool charging, bool show_pct) {
    constexpr int W = 32;
    constexpr int H = 32;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint32_t* bits = nullptr;
    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HBITMAP color_bmp = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&bits), nullptr, 0);
    HBITMAP mask_bmp = CreateBitmap(W, H, 1, 1, nullptr);

    if (!color_bmp || !mask_bmp || !bits) {
        if (color_bmp) DeleteObject(color_bmp);
        if (mask_bmp) DeleteObject(mask_bmp);
        DeleteDC(mem_dc);
        ReleaseDC(nullptr, screen_dc);
        return LoadIconA(nullptr, IDI_APPLICATION);
    }

    for (int i = 0; i < W * H; ++i) bits[i] = 0x00000000;

    uint32_t fill_argb = 0xFF3AD16F; // green
    COLORREF text_col = RGB(58, 209, 111);
    if (charging) {
        fill_argb = 0xFF38BDF8; // cyan-blue when charging
        text_col = RGB(56, 189, 248);
    } else if (pct <= 15) {
        fill_argb = 0xFFEF4444; // red
        text_col = RGB(239, 68, 68);
    } else if (pct <= 30) {
        fill_argb = 0xFFF59E0B; // orange
        text_col = RGB(245, 158, 11);
    }

    auto put_px = [&](int x, int y, uint32_t argb) {
        if (x >= 0 && x < W && y >= 0 && y < H) bits[y * W + x] = argb;
    };
    auto fill_rect = [&](int x0, int y0, int x1, int y1, uint32_t argb) {
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
                put_px(x, y, argb);
    };

    if (!show_pct) {
        // Horizontal battery icon matching Windows taskbar style
        constexpr uint32_t border = 0xFFE2E8F0;
        fill_rect(2, 8, 27, 10, border);   // top
        fill_rect(2, 22, 27, 24, border);  // bottom
        fill_rect(2, 8, 4, 24, border);    // left
        fill_rect(25, 8, 27, 24, border);  // right
        fill_rect(27, 13, 30, 19, border); // terminal nub

        int max_w = 19; // x=5..24
        int fw = (std::max)(1, static_cast<int>((static_cast<int>(pct) * max_w + 50) / 100));
        if (pct == 0) fw = 0;
        fill_rect(5, 11, 5 + fw, 21, fill_argb);
    } else {
        // Large, high-contrast percentage text filling the 32x32 tray icon
        HGDIOBJ old_bmp = SelectObject(mem_dc, color_bmp);
        int font_h = (pct >= 100) ? -22 : -32;
        HFONT font = CreateFontA(font_h, 0, 0, 0, FW_BLACK, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
            DEFAULT_PITCH | FF_SWISS, "Arial Narrow");
        HGDIOBJ old_font = SelectObject(mem_dc, font);
        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, text_col);
        char txt[8]{};
        std::snprintf(txt, sizeof(txt), "%u", pct);
        RECT trc{ -2, -2, W + 2, H + 2 };
        DrawTextA(mem_dc, txt, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        SelectObject(mem_dc, old_font);
        DeleteObject(font);
        SelectObject(mem_dc, old_bmp);

        // Fix alpha channel on GDI-drawn pixels
        for (int i = 0; i < W * H; ++i) {
            if ((bits[i] & 0x00FFFFFF) != 0) bits[i] |= 0xFF000000;
        }
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = mask_bmp;
    ii.hbmColor = color_bmp;
    HICON icon = CreateIconIndirect(&ii);

    DeleteObject(color_bmp);
    DeleteObject(mask_bmp);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
    return icon ? icon : LoadIconA(nullptr, IDI_APPLICATION);
}

void OverlayTray::set_callbacks(std::function<void()> on_show, std::function<void()> on_quit) {
    on_show_ = std::move(on_show);
    on_quit_ = std::move(on_quit);
}

LRESULT CALLBACK OverlayTray::tray_wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<OverlayTray*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    if (msg == WM_TRAY_CALLBACK && self) {
        if (lparam == WM_LBUTTONDBLCLK || lparam == WM_LBUTTONUP) {
            if (self->on_show_) self->on_show_();
        } else if (lparam == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            if (menu) {
                AppendMenuA(menu, MF_STRING, 1001, "Ouvrir Open G HUB");
                AppendMenuA(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuA(menu, MF_STRING, 1002, "Quitter");
                POINT pt{};
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd);
                UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                    pt.x, pt.y, 0, hwnd, nullptr);
                PostMessageA(hwnd, WM_NULL, 0, 0);
                DestroyMenu(menu);
                if (cmd == 1001 && self->on_show_) self->on_show_();
                else if (cmd == 1002 && self->on_quit_) self->on_quit_();
            }
        }
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wparam, lparam);
}

bool OverlayTray::init(const OverlayConfig& cfg) {
    cfg_ = cfg;
    HINSTANCE hinst = GetModuleHandleA(nullptr);

    WNDCLASSA wc_tray{};
    wc_tray.lpfnWndProc = tray_wnd_proc;
    wc_tray.hInstance = hinst;
    wc_tray.lpszClassName = "OpenMouseTrayClass";
    RegisterClassA(&wc_tray);
    tray_hwnd_ = CreateWindowExA(0, wc_tray.lpszClassName, "OpenMouseTray", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, hinst, nullptr);

    if (tray_hwnd_) {
        SetWindowLongPtrA(tray_hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        nid_.cbSize = sizeof(NOTIFYICONDATAA);
        nid_.hWnd = tray_hwnd_;
        nid_.uID = 1;
        nid_.uCallbackMessage = WM_TRAY_CALLBACK;
        sync_tray_icon();
    }

    Logger::info("Tray", "Initialized (enabled=" + std::string(cfg_.enabled ? "true" : "false") +
        ", show_pct=" + (cfg_.show_percentage ? "true" : "false") +
        ", action=" + cfg_.low_battery_action + ")");
    return true;
}

void OverlayTray::sync_tray_icon() {
    if (!tray_hwnd_) return;

    if (!cfg_.enabled) {
        if (tray_added_) {
            Shell_NotifyIconA(NIM_DELETE, &nid_);
            tray_added_ = false;
        }
        return;
    }

    HICON next_icon = create_battery_hicon(battery_pct_, charging_, cfg_.show_percentage);
    if (tray_icon_) DestroyIcon(tray_icon_);
    tray_icon_ = next_icon;

    nid_.hIcon = tray_icon_;
    std::snprintf(nid_.szTip, sizeof(nid_.szTip), "%s - %u%%%s",
        device_name_.c_str(), battery_pct_, charging_ ? " (En charge)" : "");
    nid_.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;

    if (!tray_added_) {
        tray_added_ = Shell_NotifyIconA(NIM_ADD, &nid_) != FALSE;
    } else {
        Shell_NotifyIconA(NIM_MODIFY, &nid_);
    }
}

void OverlayTray::play_low_battery_sound() {
    if (!cfg_.low_battery_command.empty()) {
        if (PlaySoundA(cfg_.low_battery_command.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT)) {
            Logger::info("Tray", "Playing custom WAV alert: " + cfg_.low_battery_command);
            return;
        }
    }
    if (!PlaySoundA("SystemExclamation", nullptr, SND_ALIAS | SND_ASYNC)) {
        MessageBeep(MB_ICONEXCLAMATION);
    }
    Logger::info("Tray", "Playing low-battery sound alert");
}

void OverlayTray::trigger_low_battery_action() {
    if (cfg_.low_battery_action == "none") return;
    if (cfg_.low_battery_action == "sound" || cfg_.low_battery_action == "notify") {
        play_low_battery_sound();
    }
    if (cfg_.low_battery_action == "notify" && tray_added_) {
        nid_.uFlags = NIF_INFO;
        std::snprintf(nid_.szInfoTitle, sizeof(nid_.szInfoTitle), "Open Mouse - Batterie faible");
        std::snprintf(nid_.szInfo, sizeof(nid_.szInfo), "%s : %u%% restants", device_name_.c_str(), battery_pct_);
        nid_.dwInfoFlags = NIIF_WARNING;
        Shell_NotifyIconA(NIM_MODIFY, &nid_);
    }
}

void OverlayTray::update_battery(uint8_t pct, bool charging, const std::string& dev_name) {
    battery_pct_ = pct;
    charging_ = charging;
    if (!dev_name.empty()) device_name_ = dev_name;

    sync_tray_icon();

    if (!charging_ && battery_pct_ > 0 && battery_pct_ <= cfg_.low_battery_threshold) {
        if (!low_bat_triggered_) {
            low_bat_triggered_ = true;
            trigger_low_battery_action();
        }
    } else {
        low_bat_triggered_ = false;
    }
}

void OverlayTray::apply_config(const OverlayConfig& cfg) {
    cfg_ = cfg;
    sync_tray_icon();
}

void OverlayTray::pump_messages() {
    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

void OverlayTray::shutdown() {
    if (tray_added_) {
        Shell_NotifyIconA(NIM_DELETE, &nid_);
        tray_added_ = false;
    }
    if (tray_icon_) {
        DestroyIcon(tray_icon_);
        tray_icon_ = nullptr;
    }
    if (tray_hwnd_) {
        DestroyWindow(tray_hwnd_);
        tray_hwnd_ = nullptr;
    }
}

} // namespace om
