#pragma once
#include "platform/win_hid.hpp"
#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace om {

struct BatteryStatus {
    uint8_t percentage = 0;
    bool charging = false;
    bool valid = false;
};

struct DpiInfo {
    uint16_t current_dpi = 0;
    std::vector<uint16_t> supported_dpis;
};

struct OnboardDpiConfig {
    uint8_t active_stage = 2;
    uint16_t stages[5] = { 800, 1200, 1600, 2400, 3200 };
};

struct FirmwareEntity {
    uint8_t type = 0;
    std::string prefix;
    uint8_t rev = 0;
    uint8_t build = 0;
    bool active = false;
};

struct HardwareCapabilities {
    bool has_battery = false;
    bool has_dpi = false;
    bool has_polling = false;
    bool has_onboard = false;
    bool has_macros = false;
    bool has_rgb = false;
    bool has_firmware_info = false;
    uint8_t profile_format = 0;
    uint8_t macro_format = 0;
    uint8_t profile_count = 0;
    uint8_t button_count = 0;
    uint8_t sector_count = 0;
    uint16_t sector_size = 0;
};

class HidppDevice {
public:
    bool connect_first_mouse();
    void disconnect();
    bool is_connected() const { return hid_.is_open() && device_index_ != 0; }
    bool is_passthrough_only() const { return passthrough_only_; }

    uint16_t product_id() const { return product_id_; }
    const std::string& product_name() const { return product_name_; }
    uint8_t device_index() const { return device_index_; }
    const std::map<uint16_t, uint8_t>& features() const { return feature_map_; }
    bool has_rgb() const { return feature_map_.count(0x8070) > 0 || feature_map_.count(0x8071) > 0; }

    // HID++ 2.0 core
    std::optional<uint8_t> get_feature_index(uint16_t feature_id);
    std::string get_device_name();
    std::vector<FirmwareEntity> get_firmware_info();

    // Mouse features
    BatteryStatus get_battery();
    std::optional<uint16_t> get_dpi();
    bool set_dpi(uint16_t dpi);
    std::optional<uint16_t> get_report_rate_hz();
    bool set_report_rate_hz(uint16_t hz);

    // Onboard Profiles (0x8100)
    std::optional<bool> get_onboard_mode();
    bool set_onboard_mode(bool onboard);
    std::optional<uint8_t> get_active_onboard_profile();
    bool set_active_onboard_profile(uint8_t idx);
    bool get_onboard_desc(uint8_t& profile_format, uint8_t& button_count, uint16_t& sector_size);
    std::vector<uint8_t> read_onboard_sector(uint16_t sector, uint16_t sector_size = 255);
    bool write_onboard_sector(uint16_t sector, const std::vector<uint8_t>& data);
    std::optional<std::array<std::array<uint8_t, 4>, 11>> read_onboard_profile0_buttons();
    bool write_onboard_profile0_buttons(const std::array<std::array<uint8_t, 4>, 11>& hw_buttons);
    bool write_onboard_profile0_single_button(int hw_slot, const std::array<uint8_t, 4>& btn_bytes);
    bool factory_reset_onboard_profile0();
    std::optional<OnboardDpiConfig> read_onboard_dpi_stages();
    bool write_onboard_dpi_stages(const OnboardDpiConfig& cfg);
    std::optional<uint8_t> get_onboard_dpi_index();
    bool set_onboard_dpi_index(uint8_t idx);
    bool raw_hidpp_cmd(uint8_t feature_idx, uint8_t func_id, const std::vector<uint8_t>& params, std::vector<uint8_t>& out);
    bool write_onboard_macro(uint16_t sector, const std::vector<uint8_t>& bytecode);
    HardwareCapabilities scan_capabilities();

    // Mouse Button Spy (0x8110)
    bool start_button_spy();
    bool stop_button_spy();
    std::optional<uint16_t> poll_button_spy_mask();

private:
    bool send_and_recv(
        uint8_t report_id,
        uint8_t feature_idx,
        uint8_t func_id,
        const std::vector<uint8_t>& params,
        std::vector<uint8_t>& out_params);

    bool reconnect_unlocked();
    void discover_features();

    WinHidDevice hid_;
    mutable std::recursive_mutex io_mtx_;
    bool connecting_ = false;
    bool passthrough_only_ = false;
    uint64_t last_reconnect_ms_ = 0;
    bool spy_active_ = false;
    uint8_t spy_feature_idx_ = 0;
    uint16_t product_id_ = 0;
    std::string product_name_;
    uint8_t device_index_ = 0;
    uint8_t sw_id_ = 0x0A;
    std::map<uint16_t, uint8_t> feature_map_;
};

bool run_hardware_test(HidppDevice& dev);
uint16_t crc16_ccitt(const uint8_t* data, size_t len);

} // namespace om
