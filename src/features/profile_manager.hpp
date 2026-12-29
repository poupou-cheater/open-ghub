#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace om {

struct OverlayConfig {
    bool enabled = true;
    bool show_percentage = true;
    std::string position = "bottom-right"; // bottom-right, bottom-left, top-right, top-left, custom
    int custom_x = 20;
    int custom_y = 20;
    uint8_t low_battery_threshold = 15;
    std::string low_battery_action = "notify"; // none, notify, command
    std::string low_battery_command;
};

struct MouseProfile {
    std::string name = "Default";
    std::string target_exe; // empty = global default
    uint16_t dpi = 800;
    uint16_t polling_rate_hz = 1000;
    std::string rgb_mode = "static";
    std::string rgb_color = "#00AEEF";
};

class ProfileManager {
public:
    bool load_all(const std::string& dir);
    bool save_profile(const std::string& dir, const MouseProfile& p);
    bool save_overlay_config(const std::string& path, const OverlayConfig& cfg);
    OverlayConfig load_overlay_config(const std::string& path);

    static std::string get_foreground_exe();
    const std::vector<MouseProfile>& profiles() const { return profiles_; }

private:
    std::vector<MouseProfile> profiles_;
};

} // namespace om
