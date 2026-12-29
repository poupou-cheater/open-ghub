#pragma once
#include "core/hidpp.hpp"
#include "features/profile_manager.hpp"
#include "platform/overlay_tray.hpp"

namespace om {

class VulkanGui {
public:
    VulkanGui(HidppDevice& dev, ProfileManager& pm, OverlayTray& tray, OverlayConfig& ov_cfg);
    int run(bool start_minimized = false);

private:
    HidppDevice& dev_;
    ProfileManager& pm_;
    OverlayTray& tray_;
    OverlayConfig& ov_cfg_;
};

} // namespace om
