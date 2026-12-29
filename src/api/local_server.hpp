#pragma once
#include "core/hidpp.hpp"
#include "features/profile_manager.hpp"
#include <atomic>
#include <cstdint>
#include <thread>

namespace om {

class LocalServer {
public:
    LocalServer(HidppDevice& dev, ProfileManager& pm, OverlayConfig& ov_cfg);
    ~LocalServer();

    bool start(uint16_t port = 37420);
    void stop();

private:
    void run_loop();

    HidppDevice& dev_;
    ProfileManager& pm_;
    OverlayConfig& ov_cfg_;
    uint16_t port_ = 37420;
    std::atomic<bool> running_{ false };
    std::thread thread_;
};

} // namespace om
