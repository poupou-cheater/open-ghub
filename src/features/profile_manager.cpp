#include "features/profile_manager.hpp"
#include <windows.h>
#include <psapi.h>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace om {

bool ProfileManager::load_all(const std::string& dir) {
    profiles_.clear();
    if (!fs::exists(dir)) {
        fs::create_directories(dir);
        MouseProfile def;
        save_profile(dir, def);
        profiles_.push_back(def);
        return true;
    }
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.path().extension() == ".ini") {
            MouseProfile p;
            p.name = entry.path().stem().string();
            char buf[256]{};
            std::string path = entry.path().string();
            GetPrivateProfileStringA("Profile", "TargetExe", "", buf, sizeof(buf), path.c_str());
            p.target_exe = buf;
            p.dpi = static_cast<uint16_t>(GetPrivateProfileIntA("Profile", "DPI", 800, path.c_str()));
            p.polling_rate_hz = static_cast<uint16_t>(GetPrivateProfileIntA("Profile", "PollingRateHz", 1000, path.c_str()));
            GetPrivateProfileStringA("Profile", "RgbMode", "static", buf, sizeof(buf), path.c_str());
            p.rgb_mode = buf;
            GetPrivateProfileStringA("Profile", "RgbColor", "#00AEEF", buf, sizeof(buf), path.c_str());
            p.rgb_color = buf;
            profiles_.push_back(std::move(p));
        }
    }
    if (profiles_.empty()) {
        MouseProfile def;
        save_profile(dir, def);
        profiles_.push_back(def);
    }
    return true;
}

bool ProfileManager::save_profile(const std::string& dir, const MouseProfile& p) {
    if (!fs::exists(dir)) fs::create_directories(dir);
    std::string path = (fs::path(dir) / (p.name + ".ini")).string();
    WritePrivateProfileStringA("Profile", "TargetExe", p.target_exe.c_str(), path.c_str());
    WritePrivateProfileStringA("Profile", "DPI", std::to_string(p.dpi).c_str(), path.c_str());
    WritePrivateProfileStringA("Profile", "PollingRateHz", std::to_string(p.polling_rate_hz).c_str(), path.c_str());
    WritePrivateProfileStringA("Profile", "RgbMode", p.rgb_mode.c_str(), path.c_str());
    WritePrivateProfileStringA("Profile", "RgbColor", p.rgb_color.c_str(), path.c_str());
    return true;
}

bool ProfileManager::save_overlay_config(const std::string& path, const OverlayConfig& cfg) {
    WritePrivateProfileStringA("Overlay", "Enabled", cfg.enabled ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Overlay", "ShowPercentage", cfg.show_percentage ? "1" : "0", path.c_str());
    WritePrivateProfileStringA("Overlay", "Position", cfg.position.c_str(), path.c_str());
    WritePrivateProfileStringA("Overlay", "CustomX", std::to_string(cfg.custom_x).c_str(), path.c_str());
    WritePrivateProfileStringA("Overlay", "CustomY", std::to_string(cfg.custom_y).c_str(), path.c_str());
    WritePrivateProfileStringA("Overlay", "LowBatteryThreshold", std::to_string(cfg.low_battery_threshold).c_str(), path.c_str());
    WritePrivateProfileStringA("Overlay", "LowBatteryAction", cfg.low_battery_action.c_str(), path.c_str());
    WritePrivateProfileStringA("Overlay", "LowBatteryCommand", cfg.low_battery_command.c_str(), path.c_str());
    return true;
}

OverlayConfig ProfileManager::load_overlay_config(const std::string& path) {
    OverlayConfig cfg;
    if (!fs::exists(path)) {
        save_overlay_config(path, cfg);
        return cfg;
    }
    char buf[256]{};
    cfg.enabled = GetPrivateProfileIntA("Overlay", "Enabled", 1, path.c_str()) != 0;
    cfg.show_percentage = GetPrivateProfileIntA("Overlay", "ShowPercentage", 1, path.c_str()) != 0;
    GetPrivateProfileStringA("Overlay", "Position", "bottom-right", buf, sizeof(buf), path.c_str());
    cfg.position = buf;
    cfg.custom_x = GetPrivateProfileIntA("Overlay", "CustomX", 20, path.c_str());
    cfg.custom_y = GetPrivateProfileIntA("Overlay", "CustomY", 20, path.c_str());
    cfg.low_battery_threshold = static_cast<uint8_t>(GetPrivateProfileIntA("Overlay", "LowBatteryThreshold", 15, path.c_str()));
    GetPrivateProfileStringA("Overlay", "LowBatteryAction", "notify", buf, sizeof(buf), path.c_str());
    cfg.low_battery_action = buf;
    GetPrivateProfileStringA("Overlay", "LowBatteryCommand", "", buf, sizeof(buf), path.c_str());
    cfg.low_battery_command = buf;
    return cfg;
}

std::string ProfileManager::get_foreground_exe() {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};
    char path[MAX_PATH]{};
    DWORD sz = MAX_PATH;
    std::string exe;
    if (QueryFullProcessImageNameA(proc, 0, path, &sz)) {
        exe = fs::path(path).filename().string();
    }
    CloseHandle(proc);
    return exe;
}

} // namespace om
