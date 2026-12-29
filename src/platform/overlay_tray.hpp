#pragma once
#include "features/profile_manager.hpp"
#include <cstdint>
#include <functional>
#include <string>
#include <windows.h>
#include <shellapi.h>

namespace om {

class OverlayTray {
public:
    ~OverlayTray();

    bool init(const OverlayConfig& cfg);
    void set_callbacks(std::function<void()> on_show, std::function<void()> on_quit);
    void update_battery(uint8_t pct, bool charging, const std::string& dev_name = "G502 X");
    void apply_config(const OverlayConfig& cfg);
    void play_low_battery_sound();
    void pump_messages();
    void shutdown();

private:
    void sync_tray_icon();
    void trigger_low_battery_action();
    static HICON create_battery_hicon(uint8_t pct, bool charging, bool show_pct);

    OverlayConfig cfg_;
    uint8_t battery_pct_ = 0;
    bool charging_ = false;
    std::string device_name_ = "G502 X";
    bool low_bat_triggered_ = false;

    HWND tray_hwnd_ = nullptr;
    HICON tray_icon_ = nullptr;
    NOTIFYICONDATAA nid_{};
    bool tray_added_ = false;
    std::function<void()> on_show_;
    std::function<void()> on_quit_;
    static long long __stdcall tray_wnd_proc(HWND hwnd, unsigned int msg, unsigned long long wparam, long long lparam);
};

} // namespace om
