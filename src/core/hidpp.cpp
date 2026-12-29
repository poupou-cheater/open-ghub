#include "core/hidpp.hpp"
#include "utils/logger.hpp"
#include <algorithm>
#include <cstring>
#include <sstream>

namespace om {

bool HidppDevice::connect_first_mouse() {
    std::lock_guard<std::recursive_mutex> lock(io_mtx_);
    disconnect();
    connecting_ = true;
    auto reset_connecting = [&]() { connecting_ = false; };

    auto devices = WinHidDevice::enumerate_logitech();
    Logger::info("HID++", "Found " + std::to_string(devices.size()) + " Logitech HID interfaces");

    // Filter UsagePage 0xFF00 (HID++ vendor-defined) and prioritize Long report (Usage 0x0002 -> 0x11)
    std::vector<HidDeviceInfo> candidates_if;
    for (const auto& d : devices) {
        if (d.usage_page != 0xFF00) continue;
        if (d.product_id == 0x0AAF) continue; // Skip Yeti X if present
        candidates_if.push_back(d);
    }
    std::stable_sort(candidates_if.begin(), candidates_if.end(), [](const HidDeviceInfo& a, const HidDeviceInfo& b) {
        return (a.usage == 0x0002 && b.usage != 0x0002);
    });

    for (const auto& d : candidates_if) {
        if (!hid_.open(d.path)) {
            std::ostringstream ss;
            ss << "open failed PID=0x" << std::hex << d.product_id << " usage=0x" << d.usage
               << std::dec << " err=" << GetLastError();
            Logger::warn("HID++", ss.str());
            continue;
        }

        const bool is_receiver = ((d.product_id & 0xFF00) == 0xC500);
        const uint8_t rx_order[7]  = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0xFF };
        const uint8_t usb_order[7] = { 0xFF, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 };
        const uint8_t* indices = is_receiver ? rx_order : usb_order;

        // Usage 0x0002 only supports 0x11 (20-byte); Usage 0x0001 only supports 0x10 (7-byte)
        const uint8_t rid = (d.usage == 0x0001) ? 0x10 : 0x11;

        for (int i = 0; i < 7; ++i) {
            uint8_t idx = indices[i];
            device_index_ = idx;
            std::vector<uint8_t> out;
            // IRoot (0x0000), func 0x01 = getProtocolVersion (ping)
            bool ok = send_and_recv(rid, 0x00, 0x01, { 0x00, 0x00, 0xAA }, out);
            if (!ok && d.usage != 0x0001 && d.usage != 0x0002) {
                ok = send_and_recv(0x10, 0x00, 0x01, { 0x00, 0x00, 0xAA }, out);
            }
            if (!ok && i == 0) {
                std::ostringstream ss;
                ss << "ping failed PID=0x" << std::hex << d.product_id << " usage=0x" << d.usage
                   << " rid=0x" << static_cast<int>(rid) << std::dec
                   << " idx=" << static_cast<int>(idx) << " last_err=" << hid_.last_error();
                Logger::warn("HID++", ss.str());
            }
            if (ok) {
                product_id_ = d.product_id;
                product_name_ = d.product_name;
                Logger::info("HID++", "Connected to PID=0x" +
                    [&]() { std::ostringstream ss; ss << std::hex << product_id_; return ss.str(); }() +
                    " (" + product_name_ + ") at DeviceIndex=" + std::to_string(idx));
                discover_features();
                if (auto spy_idx = get_feature_index(0x8110)) {
                    std::vector<uint8_t> spy_out;
                    send_and_recv(0x11, *spy_idx, 0x02, {}, spy_out);
                }
                reset_connecting();
                return true;
            }
        }
        hid_.close();
    }

    device_index_ = 0;
    if (!candidates_if.empty()) {
        passthrough_only_ = true;
        product_id_ = candidates_if[0].product_id;
        product_name_ = candidates_if[0].product_name.empty()
            ? "Logitech USB (Passthrough)"
            : (candidates_if[0].product_name + " (Passthrough)");
        Logger::info("HID++", "Detected Logitech USB device in Passthrough mode (HID++ unavailable)");
    }
    reset_connecting();
    return false;
}

bool HidppDevice::reconnect_unlocked() {
    if (connecting_) return false;
    uint64_t now = GetTickCount64();
    if (now - last_reconnect_ms_ < 2000) return false;
    last_reconnect_ms_ = now;
    Logger::warn("HID++", "Attempting automatic HID++ reconnect...");
    return connect_first_mouse();
}

void HidppDevice::disconnect() {
    std::lock_guard<std::recursive_mutex> lock(io_mtx_);
    spy_active_ = false;
    spy_feature_idx_ = 0;
    passthrough_only_ = false;
    hid_.close();
    device_index_ = 0;
    feature_map_.clear();
}

static bool is_fatal_hid_error(DWORD err) {
    return err == ERROR_DEVICE_NOT_CONNECTED ||
           err == ERROR_GEN_FAILURE ||
           err == ERROR_INVALID_HANDLE ||
           err == ERROR_BAD_COMMAND ||
           err == ERROR_OPERATION_ABORTED ||
           err == ERROR_ACCESS_DENIED;
}

bool HidppDevice::send_and_recv(
    uint8_t report_id,
    uint8_t feature_idx,
    uint8_t func_id,
    const std::vector<uint8_t>& params,
    std::vector<uint8_t>& out_params) {
    std::lock_guard<std::recursive_mutex> lock(io_mtx_);
    if (!hid_.is_open()) {
        if (connecting_ || !reconnect_unlocked() || !hid_.is_open()) {
            return false;
        }
    }

    const size_t report_len = (report_id == 0x10) ? 7 : 20;
    std::vector<uint8_t> pkt(report_len, 0);
    pkt[0] = report_id;
    pkt[1] = device_index_;
    pkt[2] = feature_idx;
    pkt[3] = static_cast<uint8_t>(((func_id & 0x0F) << 4) | (sw_id_ & 0x0F));

    const size_t max_p = report_len - 4;
    for (size_t i = 0; i < std::min(params.size(), max_p); ++i) {
        pkt[4 + i] = params[i];
    }

    Logger::hid_hex("TX", pkt.data(), pkt.size());
    if (!hid_.write_report(pkt.data(), pkt.size())) {
        DWORD err = hid_.last_error();
        Logger::warn("HID++", "write_report failed (err=" + std::to_string(err) + ")");
        if (!connecting_ && is_fatal_hid_error(err) && reconnect_unlocked()) {
            pkt[1] = device_index_;
            Logger::hid_hex("TX", pkt.data(), pkt.size());
            if (!hid_.write_report(pkt.data(), pkt.size())) {
                Logger::warn("HID++", "write_report failed after reconnect (err=" + std::to_string(hid_.last_error()) + ")");
                return false;
            }
        } else {
            return false;
        }
    }

    uint8_t rbuf[256]{};
    for (int attempt = 0; attempt < 8; ++attempt) {
        size_t rlen = 0;
        if (!hid_.read_report(rbuf, sizeof(rbuf), rlen, 250)) {
            return false;
        }
        Logger::hid_hex("RX", rbuf, rlen);
        size_t off = 0;
        while (off + 7 <= rlen) {
            const uint8_t rid = rbuf[off];
            const size_t pkt_len = (rid == 0x10) ? 7 : 20;
            if (off + pkt_len > rlen) break;
            if (rbuf[off + 1] == device_index_) {
                if (rbuf[off + 2] == 0xFF && rbuf[off + 3] == feature_idx) {
                    Logger::warn("HID++", "Error frame from mouse: err=" + std::to_string(rbuf[off + 5]));
                    return false;
                }
                const uint8_t expected_fn_sw = static_cast<uint8_t>(((func_id & 0x0F) << 4) | (sw_id_ & 0x0F));
                if (rbuf[off + 2] == feature_idx && rbuf[off + 3] == expected_fn_sw) {
                    out_params.assign(rbuf + off + 4, rbuf + off + pkt_len);
                    return true;
                }
            }
            off += pkt_len;
        }
    }
    return false;
}

std::optional<uint8_t> HidppDevice::get_feature_index(uint16_t feature_id) {
    auto it = feature_map_.find(feature_id);
    if (it != feature_map_.end()) return it->second;

    std::vector<uint8_t> out;
    uint8_t hi = static_cast<uint8_t>((feature_id >> 8) & 0xFF);
    uint8_t lo = static_cast<uint8_t>(feature_id & 0xFF);
    if (send_and_recv(0x11, 0x00, 0x00, { hi, lo }, out) && !out.empty() && out[0] != 0) {
        feature_map_[feature_id] = out[0];
        return out[0];
    }
    return std::nullopt;
}

void HidppDevice::discover_features() {
    auto fs_idx = get_feature_index(0x0001); // IFeatureSet
    if (!fs_idx) return;

    std::vector<uint8_t> out;
    if (!send_and_recv(0x11, *fs_idx, 0x00, {}, out) || out.empty()) return;
    uint8_t count = out[0];
    Logger::info("HID++", "IFeatureSet count = " + std::to_string(count));

    for (uint8_t i = 0; i < count; ++i) {
        if (send_and_recv(0x11, *fs_idx, 0x01, { i }, out) && out.size() >= 2) {
            uint16_t fid = static_cast<uint16_t>((out[0] << 8) | out[1]);
            feature_map_[fid] = i;
        }
    }
}

std::string HidppDevice::get_device_name() {
    if (!hid_.is_open() && passthrough_only_) return product_name_;
    auto idx = get_feature_index(0x0005); // DeviceTypeAndName
    if (!idx) return product_name_;
    std::vector<uint8_t> out;
    if (!send_and_recv(0x11, *idx, 0x00, {}, out) || out.empty()) return product_name_;
    uint8_t len = out[0];
    std::string name;
    for (uint8_t offset = 0; offset < len;) {
        if (!send_and_recv(0x11, *idx, 0x01, { offset }, out)) break;
        for (uint8_t b : out) {
            if (b == 0 || name.size() >= len) break;
            name.push_back(static_cast<char>(b));
        }
        offset += 16;
    }
    return name.empty() ? product_name_ : name;
}

BatteryStatus HidppDevice::get_battery() {
    BatteryStatus st{};
    // Try Unified Battery (0x1004) first
    if (auto idx = get_feature_index(0x1004)) {
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x01, {}, out) && out.size() >= 3) {
            st.percentage = out[0];
            st.charging = (out[2] != 0);
            st.valid = true;
            return st;
        }
    }
    // Fallback: Battery Status (0x1000)
    if (auto idx = get_feature_index(0x1000)) {
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x00, {}, out) && out.size() >= 3) {
            st.percentage = out[0];
            st.charging = (out[2] == 1 || out[2] == 2 || out[2] == 3);
            st.valid = true;
            return st;
        }
    }
    return st;
}

std::optional<uint16_t> HidppDevice::get_dpi() {
    if (auto idx = get_feature_index(0x2202)) { // Extended Adjustable DPI
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x05, { 0x00 }, out) && out.size() >= 3) {
            // 0x2202 func 5: getSensorDpi -> [sensorIdx, dpiX_hi, dpiX_lo, ...]
            uint16_t dpi = static_cast<uint16_t>((out[1] << 8) | out[2]);
            if (dpi > 0) return dpi;
        }
    }
    if (auto idx = get_feature_index(0x2201)) { // Adjustable DPI
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x02, { 0x00 }, out) && out.size() >= 3) {
            return static_cast<uint16_t>((out[1] << 8) | out[2]);
        }
    }
    return std::nullopt;
}

static bool is_valid_sector_crc(const std::vector<uint8_t>& buf) {
    if (buf.size() < 3) return false;
    uint16_t calc = crc16_ccitt(buf.data(), buf.size() - 2);
    uint16_t stor = static_cast<uint16_t>((buf[buf.size() - 2] << 8) | buf[buf.size() - 1]);
    return calc == stor;
}

std::optional<OnboardDpiConfig> HidppDevice::read_onboard_dpi_stages() {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return std::nullopt;
    auto prof = read_onboard_sector(0x0001, sec_sz);
    if (prof.size() != sec_sz) return std::nullopt;
    bool empty_slot = true;
    for (size_t i = 0; i < 16; ++i) {
        if (prof[i] != 0xFF) { empty_slot = false; break; }
    }
    if (empty_slot) {
        prof = read_onboard_sector(0x0101, sec_sz);
        if (prof.size() != sec_sz) return std::nullopt;
    }
    OnboardDpiConfig cfg{};
    cfg.active_stage = (prof[0x01] < 5) ? prof[0x01] : 0;
    for (int s = 0; s < 5; ++s) {
        uint16_t val = static_cast<uint16_t>(prof[0x03 + s * 2] | (prof[0x04 + s * 2] << 8));
        if (val >= 100 && val <= 25600) cfg.stages[s] = val;
    }
    if (auto cur_dpi = get_dpi()) {
        for (uint8_t s = 0; s < 5; ++s) {
            if (cfg.stages[s] == *cur_dpi) {
                cfg.active_stage = s;
                break;
            }
        }
    }
    return cfg;
}

bool HidppDevice::write_onboard_dpi_stages(const OnboardDpiConfig& cfg) {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return false;
    auto prof = read_onboard_sector(0x0001, sec_sz);
    if (prof.size() != sec_sz) return false;
    bool empty_slot = true;
    for (size_t i = 0; i < 16; ++i) {
        if (prof[i] != 0xFF) { empty_slot = false; break; }
    }
    if (empty_slot) {
        prof = read_onboard_sector(0x0101, sec_sz);
        if (prof.size() != sec_sz) return false;
    } else if (!is_valid_sector_crc(prof)) {
        Logger::error("HID++", "Aborting write_onboard_dpi_stages: sector 0x0001 CRC mismatch on readback");
        return false;
    }

    prof[0x01] = (cfg.active_stage < 5) ? cfg.active_stage : 0;
    for (int s = 0; s < 5; ++s) {
        uint16_t val = std::clamp<uint16_t>(cfg.stages[s], 100, 25600);
        prof[0x03 + s * 2] = static_cast<uint8_t>(val & 0xFF);
        prof[0x04 + s * 2] = static_cast<uint8_t>((val >> 8) & 0xFF);
    }

    uint16_t crc = crc16_ccitt(prof.data(), prof.size() - 2);
    prof[prof.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    prof[prof.size() - 1] = static_cast<uint8_t>(crc & 0xFF);
    if (!write_onboard_sector(0x0001, prof)) return false;

    auto dir = read_onboard_sector(0x0000, sec_sz);
    if (dir.size() == sec_sz && (dir[0] != 0x00 || dir[1] != 0x01 || dir[2] != 0x01)) {
        dir[0] = 0x00; dir[1] = 0x01; dir[2] = 0x01; dir[3] = 0x00;
        uint16_t dcrc = crc16_ccitt(dir.data(), dir.size() - 2);
        dir[dir.size() - 2] = static_cast<uint8_t>((dcrc >> 8) & 0xFF);
        dir[dir.size() - 1] = static_cast<uint8_t>(dcrc & 0xFF);
        if (!write_onboard_sector(0x0000, dir)) return false;
    }

    set_onboard_mode(true);
    set_active_onboard_profile(1);
    set_onboard_dpi_index(prof[0x01]);
    Logger::info("HID++", "Onboard DPI stages updated in sector 0x0001 (active stage=" +
        std::to_string(prof[0x01]) + " = " + std::to_string(cfg.stages[prof[0x01]]) + ")");
    return true;
}

bool HidppDevice::set_dpi(uint16_t dpi) {
    // Check Onboard mode first so we never send a live 0x2202 command that triggers err=5
    if (get_onboard_mode().value_or(false)) {
        if (auto cfg = read_onboard_dpi_stages()) {
            cfg->stages[0] = std::clamp<uint16_t>(dpi, 100, 25600);
            cfg->active_stage = 0;
            return write_onboard_dpi_stages(*cfg);
        }
        return false;
    }

    uint8_t hi = static_cast<uint8_t>((dpi >> 8) & 0xFF);
    uint8_t lo = static_cast<uint8_t>(dpi & 0xFF);
    if (auto idx = get_feature_index(0x2202)) {
        std::vector<uint8_t> out;
        return send_and_recv(0x11, *idx, 0x06, { 0x00, hi, lo, hi, lo }, out);
    }
    if (auto idx = get_feature_index(0x2201)) {
        std::vector<uint8_t> out;
        return send_and_recv(0x11, *idx, 0x03, { 0x00, hi, lo }, out);
    }
    return false;
}

std::optional<uint16_t> HidppDevice::get_report_rate_hz() {
    if (auto idx = get_feature_index(0x8061)) { // Extended Report Rate
        std::vector<uint8_t> out;
        uint8_t conn_type = (device_index_ == 0xFF) ? 0x00 : 0x01; // 0=wired, 1=wireless
        if (send_and_recv(0x11, *idx, 0x02, { conn_type }, out) && !out.empty()) {
            // 0x8061: 0=125Hz, 1=250Hz, 2=500Hz, 3=1000Hz, 4=2000Hz, 5=4000Hz, 6=8000Hz
            static const uint16_t rates[] = { 125, 250, 500, 1000, 2000, 4000, 8000 };
            if (out[0] < 7) return rates[out[0]];
        }
    }
    if (auto idx = get_feature_index(0x8060)) {
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x01, {}, out) && !out.empty() && out[0] > 0) {
            return static_cast<uint16_t>(1000 / out[0]);
        }
    }
    return std::nullopt;
}

bool HidppDevice::set_report_rate_hz(uint16_t hz) {
    if (hz == 0) return false;
    if (get_onboard_mode().value_or(false)) {
        uint8_t fmt = 0, btn_cnt = 0;
        uint16_t sec_sz = 255;
        if (get_onboard_desc(fmt, btn_cnt, sec_sz) && sec_sz >= 0x50) {
            auto prof = read_onboard_sector(0x0001, sec_sz);
            if (prof.size() == sec_sz) {
                bool empty_slot = true;
                for (size_t i = 0; i < 16; ++i) {
                    if (prof[i] != 0xFF) { empty_slot = false; break; }
                }
                if (empty_slot) prof = read_onboard_sector(0x0101, sec_sz);
                if (prof.size() == sec_sz) {
                    prof[0x00] = static_cast<uint8_t>(std::max<uint16_t>(1, 1000 / hz));
                    uint16_t crc = crc16_ccitt(prof.data(), prof.size() - 2);
                    prof[prof.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
                    prof[prof.size() - 1] = static_cast<uint8_t>(crc & 0xFF);
                    if (write_onboard_sector(0x0001, prof)) {
                        set_onboard_mode(true);
                        set_active_onboard_profile(1);
                        Logger::info("HID++", "Onboard polling rate updated in sector 0x0001 (" + std::to_string(hz) + " Hz)");
                        return true;
                    }
                }
            }
        }
        return false;
    }

    if (auto idx = get_feature_index(0x8061)) { // Extended Report Rate
        uint8_t rate_idx = 3;
        if (hz == 125) rate_idx = 0;
        else if (hz == 250) rate_idx = 1;
        else if (hz == 500) rate_idx = 2;
        else if (hz == 1000) rate_idx = 3;
        else if (hz == 2000) rate_idx = 4;
        else if (hz == 4000) rate_idx = 5;
        else if (hz == 8000) rate_idx = 6;
        else return false;
        std::vector<uint8_t> out;
        return send_and_recv(0x11, *idx, 0x03, { rate_idx }, out);
    }
    if (auto idx = get_feature_index(0x8060)) {
        uint8_t ms = static_cast<uint8_t>(std::max<uint16_t>(1, 1000 / hz));
        std::vector<uint8_t> out;
        return send_and_recv(0x11, *idx, 0x02, { ms }, out);
    }
    return false;
}

std::optional<bool> HidppDevice::get_onboard_mode() {
    auto idx = get_feature_index(0x8100);
    if (!idx) return std::nullopt;
    std::vector<uint8_t> out;
    if (send_and_recv(0x11, *idx, 0x02, {}, out) && !out.empty()) {
        return out[0] == 1; // 1 = onboard, 2 = host
    }
    return std::nullopt;
}

bool HidppDevice::set_onboard_mode(bool onboard) {
    auto idx = get_feature_index(0x8100);
    if (!idx) return false;
    std::vector<uint8_t> out;
    uint8_t mode = onboard ? 1 : 2;
    return send_and_recv(0x11, *idx, 0x01, { mode }, out);
}

std::optional<uint8_t> HidppDevice::get_active_onboard_profile() {
    auto idx = get_feature_index(0x8100);
    if (!idx) return std::nullopt;
    std::vector<uint8_t> out;
    if (send_and_recv(0x11, *idx, 0x04, {}, out) && out.size() >= 2) {
        return out[1];
    }
    return std::nullopt;
}

bool HidppDevice::set_active_onboard_profile(uint8_t profile_idx) {
    auto idx = get_feature_index(0x8100);
    if (!idx) return false;
    std::vector<uint8_t> out;
    return send_and_recv(0x11, *idx, 0x03, { 0x00, profile_idx }, out);
}

std::optional<uint8_t> HidppDevice::get_onboard_dpi_index() {
    auto idx = get_feature_index(0x8100);
    if (!idx) return std::nullopt;
    std::vector<uint8_t> out;
    if (send_and_recv(0x11, *idx, 0x0B, {}, out) && !out.empty()) {
        return out[0];
    }
    return std::nullopt;
}

bool HidppDevice::set_onboard_dpi_index(uint8_t dpi_idx) {
    auto idx = get_feature_index(0x8100);
    if (!idx) return false;
    std::vector<uint8_t> out;
    return send_and_recv(0x11, *idx, 0x0C, { dpi_idx }, out);
}

bool HidppDevice::raw_hidpp_cmd(uint8_t feature_idx, uint8_t func_id, const std::vector<uint8_t>& params, std::vector<uint8_t>& out) {
    return send_and_recv(0x11, feature_idx, func_id, params, out);
}

bool run_hardware_test(HidppDevice& dev) {
    Logger::info("HW_TEST", "=== Starting Hardware Self-Test ===");
    bool all_ok = true;

    auto orig_onboard = dev.get_onboard_mode();
    bool switched_to_host = false;
    if (orig_onboard && *orig_onboard) {
        Logger::info("HW_TEST", "Mouse is in Onboard mode; switching temporarily to Host mode for live R/W test...");
        switched_to_host = dev.set_onboard_mode(false);
    }

    // 1. Battery
    auto bat = dev.get_battery();
    bool bat_ok = bat.valid && bat.percentage <= 100;
    Logger::info("HW_TEST", std::string("[1/3] Battery Read: ") + (bat_ok ? "PASS (" + std::to_string(bat.percentage) + "%)" : "FAIL"));
    all_ok &= bat_ok;

    // 2. DPI write + readback + restore
    auto orig_dpi = dev.get_dpi();
    bool dpi_ok = false;
    if (orig_dpi) {
        uint16_t test_dpi = (*orig_dpi == 1200) ? 1000 : 1200;
        bool w1 = dev.set_dpi(test_dpi);
        auto r1 = dev.get_dpi();
        bool w2 = dev.set_dpi(*orig_dpi);
        auto r2 = dev.get_dpi();
        dpi_ok = w1 && r1 && (*r1 == test_dpi) && w2 && r2 && (*r2 == *orig_dpi);
        Logger::info("HW_TEST", std::string("[2/3] DPI R/W/Restore: ") + (dpi_ok ? "PASS" : "FAIL") +
            " (orig=" + std::to_string(*orig_dpi) +
            " test=" + std::to_string(test_dpi) +
            " r1=" + (r1 ? std::to_string(*r1) : "N/A") +
            " r2=" + (r2 ? std::to_string(*r2) : "N/A") + ")");
    } else {
        Logger::warn("HW_TEST", "[2/3] DPI R/W/Restore: FAIL (initial read N/A)");
    }
    all_ok &= dpi_ok;

    // 3. Polling Rate write + readback + restore
    auto orig_hz = dev.get_report_rate_hz();
    bool hz_ok = false;
    if (orig_hz) {
        uint16_t test_hz = (*orig_hz == 500) ? 1000 : 500;
        bool w1 = dev.set_report_rate_hz(test_hz);
        auto r1 = dev.get_report_rate_hz();
        bool w2 = dev.set_report_rate_hz(*orig_hz);
        auto r2 = dev.get_report_rate_hz();
        hz_ok = w1 && r1 && (*r1 == test_hz) && w2 && r2 && (*r2 == *orig_hz);
        Logger::info("HW_TEST", std::string("[3/3] Polling Rate R/W/Restore: ") + (hz_ok ? "PASS" : "FAIL") +
            " (orig=" + std::to_string(*orig_hz) +
            " test=" + std::to_string(test_hz) +
            " r1=" + (r1 ? std::to_string(*r1) : "N/A") +
            " r2=" + (r2 ? std::to_string(*r2) : "N/A") + ")");
    } else {
        Logger::warn("HW_TEST", "[3/3] Polling Rate R/W/Restore: FAIL (initial read N/A)");
    }
    all_ok &= hz_ok;

    if (switched_to_host) {
        dev.set_onboard_mode(true);
        Logger::info("HW_TEST", "Restored Onboard mode.");
    }

    Logger::info("HW_TEST", std::string("=== Hardware Self-Test Result: ") + (all_ok ? "ALL PASS ===" : "SOME FAILED ==="));
    return all_ok;
}

std::vector<FirmwareEntity> HidppDevice::get_firmware_info() {
    std::vector<FirmwareEntity> res;
    auto idx = get_feature_index(0x0003); // IFirmwareInfo
    if (!idx) return res;
    std::vector<uint8_t> cnt_out;
    if (!send_and_recv(0x11, *idx, 0x00, {}, cnt_out) || cnt_out.empty()) return res;
    uint8_t count = (std::min)(cnt_out[0], static_cast<uint8_t>(16));
    for (uint8_t i = 0; i < count; ++i) {
        std::vector<uint8_t> out;
        if (!send_and_recv(0x11, *idx, 0x01, { i }, out) || out.size() < 6) continue;
        FirmwareEntity e{};
        e.type = out[0];
        for (int c = 1; c <= 3; ++c) {
            if (out[c] >= 32 && out[c] < 127) e.prefix.push_back(static_cast<char>(out[c]));
        }
        e.rev = out[4];
        e.build = out[5];
        e.active = (out.size() > 6) ? (out[6] != 0) : false;
        res.push_back(std::move(e));
    }
    return res;
}

bool HidppDevice::start_button_spy() {
    auto idx = get_feature_index(0x8110);
    if (!idx) return false;
    std::vector<uint8_t> out;
    if (send_and_recv(0x11, *idx, 0x01, {}, out)) {
        spy_feature_idx_ = *idx;
        spy_active_ = true;
        Logger::info("Spy", "0x8110 Mouse Button Spy started (idx=" + std::to_string(*idx) + ")");
        return true;
    }
    return false;
}

bool HidppDevice::stop_button_spy() {
    if (!spy_active_) return true;
    auto idx = get_feature_index(0x8110);
    spy_active_ = false;
    if (!idx) return false;
    std::vector<uint8_t> out;
    bool ok = send_and_recv(0x11, *idx, 0x02, {}, out);
    Logger::info("Spy", "0x8110 Mouse Button Spy stopped");
    return ok;
}

std::optional<uint16_t> HidppDevice::poll_button_spy_mask() {
    if (!spy_active_ || spy_feature_idx_ == 0) return std::nullopt;
    std::lock_guard<std::recursive_mutex> lock(io_mtx_);
    if (!hid_.is_open()) return std::nullopt;

    uint8_t rbuf[256]{};
    size_t rlen = 0;
    if (!hid_.read_report(rbuf, sizeof(rbuf), rlen, 1)) {
        return std::nullopt;
    }

    std::optional<uint16_t> latest_mask;
    size_t off = 0;
    while (off + 7 <= rlen) {
        const uint8_t rid = rbuf[off];
        const size_t pkt_len = (rid == 0x10) ? 7 : 20;
        if (off + pkt_len > rlen) break;
        if (rbuf[off + 1] == device_index_ &&
            rbuf[off + 2] == spy_feature_idx_ &&
            (rbuf[off + 3] & 0xF0) == 0x00) {
            latest_mask = static_cast<uint16_t>(rbuf[off + 4] | (rbuf[off + 5] << 8));
        }
        off += pkt_len;
    }
    return latest_mask;
}

uint16_t crc16_ccitt(const uint8_t* data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x8000) crc = static_cast<uint16_t>((crc << 1) ^ 0x1021);
            else crc = static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

bool HidppDevice::get_onboard_desc(uint8_t& profile_format, uint8_t& button_count, uint16_t& sector_size) {
    auto idx = get_feature_index(0x8100);
    if (!idx) return false;
    std::vector<uint8_t> out;
    if (!send_and_recv(0x11, *idx, 0x00, {}, out) || out.size() < 9) return false;
    profile_format = out[1];
    button_count = out[5];
    sector_size = static_cast<uint16_t>((out[7] << 8) | out[8]);
    if (sector_size == 0) sector_size = 255;
    return true;
}

std::vector<uint8_t> HidppDevice::read_onboard_sector(uint16_t sector, uint16_t sector_size) {
    std::vector<uint8_t> data;
    auto idx = get_feature_index(0x8100);
    if (!idx || sector_size < 16) return data;
    data.reserve(sector_size);

    for (uint16_t offset = 0; offset < sector_size; offset += 16) {
        uint16_t read_off = (offset + 16 <= sector_size) ? offset : (sector_size - 16);
        std::vector<uint8_t> params = {
            static_cast<uint8_t>((sector >> 8) & 0xFF),
            static_cast<uint8_t>(sector & 0xFF),
            static_cast<uint8_t>((read_off >> 8) & 0xFF),
            static_cast<uint8_t>(read_off & 0xFF)
        };
        std::vector<uint8_t> out;
        if (!send_and_recv(0x11, *idx, 0x05, params, out) || out.size() < 16) {
            data.clear();
            return data;
        }
        size_t skip = static_cast<size_t>(offset - read_off);
        for (size_t i = skip; i < 16 && data.size() < sector_size; ++i) {
            data.push_back(out[i]);
        }
    }
    return data;
}

bool HidppDevice::write_onboard_sector(uint16_t sector, const std::vector<uint8_t>& data) {
    auto idx = get_feature_index(0x8100);
    if (!idx || data.empty()) return false;

    uint16_t len = static_cast<uint16_t>(data.size());
    std::vector<uint8_t> start_params = {
        static_cast<uint8_t>((sector >> 8) & 0xFF),
        static_cast<uint8_t>(sector & 0xFF),
        0x00, 0x00,
        static_cast<uint8_t>((len >> 8) & 0xFF),
        static_cast<uint8_t>(len & 0xFF)
    };
    std::vector<uint8_t> out;
    if (!send_and_recv(0x11, *idx, 0x06, start_params, out)) {
        Logger::warn("HID++", "0x8100 memoryAddrWrite failed");
        return false;
    }

    for (size_t off = 0; off < data.size(); off += 16) {
        std::vector<uint8_t> chunk(16, 0xFF);
        for (size_t i = 0; i < 16 && off + i < data.size(); ++i) {
            chunk[i] = data[off + i];
        }
        if (!send_and_recv(0x11, *idx, 0x07, chunk, out)) {
            Logger::warn("HID++", "0x8100 memoryWrite failed at off=" + std::to_string(off));
            return false;
        }
    }

    if (!send_and_recv(0x11, *idx, 0x08, {}, out)) {
        Logger::warn("HID++", "0x8100 memoryWriteEnd failed");
        return false;
    }
    return true;
}

bool HidppDevice::write_onboard_profile0_buttons(const std::array<std::array<uint8_t, 4>, 11>& hw_buttons) {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return false;

    auto prof = read_onboard_sector(0x0001, sec_sz);
    if (prof.size() != sec_sz) return false;

    bool empty_slot = true;
    for (size_t i = 0; i < 16; ++i) {
        if (prof[i] != 0xFF) { empty_slot = false; break; }
    }
    if (empty_slot) {
        auto rom = read_onboard_sector(0x0101, sec_sz);
        if (rom.size() != sec_sz) return false;
        prof = std::move(rom);
    } else if (!is_valid_sector_crc(prof)) {
        Logger::error("HID++", "Aborting write_onboard_profile0_buttons: sector 0x0001 CRC mismatch on readback");
        return false;
    }

    for (size_t b = 0; b < 11; ++b) {
        for (size_t j = 0; j < 4; ++j) {
            prof[0x20 + b * 4 + j] = hw_buttons[b][j];
        }
    }

    uint16_t crc = crc16_ccitt(prof.data(), prof.size() - 2);
    prof[prof.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    prof[prof.size() - 1] = static_cast<uint8_t>(crc & 0xFF);

    if (!write_onboard_sector(0x0001, prof)) return false;

    auto dir = read_onboard_sector(0x0000, sec_sz);
    if (dir.size() == sec_sz) {
        bool need_dir = (dir[0] != 0x00 || dir[1] != 0x01 || dir[2] != 0x01);
        if (need_dir) {
            dir[0] = 0x00;
            dir[1] = 0x01;
            dir[2] = 0x01;
            dir[3] = 0x00;
            uint16_t dcrc = crc16_ccitt(dir.data(), dir.size() - 2);
            dir[dir.size() - 2] = static_cast<uint8_t>((dcrc >> 8) & 0xFF);
            dir[dir.size() - 1] = static_cast<uint8_t>(dcrc & 0xFF);
            if (!write_onboard_sector(0x0000, dir)) return false;
        }
    }

    set_onboard_mode(false);
    set_onboard_mode(true);
    set_active_onboard_profile(1);
    Logger::info("HID++", "Onboard Profile 0 (sector 0x0001) written & activated");
    return true;
}

bool HidppDevice::write_onboard_profile0_single_button(int hw_slot, const std::array<uint8_t, 4>& btn_bytes) {
    if (hw_slot < 0 || hw_slot >= 11) return false;
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return false;

    auto prof = read_onboard_sector(0x0001, sec_sz);
    if (prof.size() != sec_sz) return false;

    bool empty_slot = true;
    for (size_t i = 0; i < 16; ++i) {
        if (prof[i] != 0xFF) { empty_slot = false; break; }
    }
    if (empty_slot) {
        auto rom = read_onboard_sector(0x0101, sec_sz);
        if (rom.size() != sec_sz) return false;
        prof = std::move(rom);
    } else if (!is_valid_sector_crc(prof)) {
        Logger::error("HID++", "Aborting write_onboard_profile0_single_button: sector 0x0001 CRC mismatch on readback");
        return false;
    }

    for (size_t j = 0; j < 4; ++j) {
        prof[0x20 + static_cast<size_t>(hw_slot) * 4 + j] = btn_bytes[j];
    }

    uint16_t crc = crc16_ccitt(prof.data(), prof.size() - 2);
    prof[prof.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    prof[prof.size() - 1] = static_cast<uint8_t>(crc & 0xFF);

    if (!write_onboard_sector(0x0001, prof)) return false;

    auto dir = read_onboard_sector(0x0000, sec_sz);
    if (dir.size() == sec_sz) {
        if (dir[0] != 0x00 || dir[1] != 0x01 || dir[2] != 0x01) {
            dir[0] = 0x00; dir[1] = 0x01; dir[2] = 0x01; dir[3] = 0x00;
            uint16_t dcrc = crc16_ccitt(dir.data(), dir.size() - 2);
            dir[dir.size() - 2] = static_cast<uint8_t>((dcrc >> 8) & 0xFF);
            dir[dir.size() - 1] = static_cast<uint8_t>(dcrc & 0xFF);
            if (!write_onboard_sector(0x0000, dir)) return false;
        }
    }

    set_onboard_mode(false);
    set_onboard_mode(true);
    set_active_onboard_profile(1);
    Logger::info("HID++", "Onboard slot " + std::to_string(hw_slot) + " updated without overwriting other buttons");
    return true;
}

bool HidppDevice::factory_reset_onboard_profile0() {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return false;

    auto rom = read_onboard_sector(0x0101, sec_sz);
    if (rom.size() != sec_sz) return false;
    if (rom[0x20] != 0x80 || rom[0x21] != 0x01 || rom[0x22] != 0x00 || rom[0x23] != 0x01) {
        Logger::error("HID++", "ROM 0x0101 sanity check failed (LMB mismatch)");
        return false;
    }

    uint16_t crc = crc16_ccitt(rom.data(), rom.size() - 2);
    rom[rom.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    rom[rom.size() - 1] = static_cast<uint8_t>(crc & 0xFF);
    if (!write_onboard_sector(0x0001, rom)) return false;

    auto dir = read_onboard_sector(0x0000, sec_sz);
    if (dir.size() == sec_sz && (dir[0] != 0x00 || dir[1] != 0x01 || dir[2] != 0x01)) {
        dir[0] = 0x00; dir[1] = 0x01; dir[2] = 0x01; dir[3] = 0x00;
        uint16_t dcrc = crc16_ccitt(dir.data(), dir.size() - 2);
        dir[dir.size() - 2] = static_cast<uint8_t>((dcrc >> 8) & 0xFF);
        dir[dir.size() - 1] = static_cast<uint8_t>(dcrc & 0xFF);
        if (!write_onboard_sector(0x0000, dir)) return false;
    }

    set_onboard_mode(false);
    set_onboard_mode(true);
    set_active_onboard_profile(1);
    Logger::info("HID++", "Factory reset complete: ROM 0x0101 restored to 0x0001 & activated");
    return true;
}

std::optional<std::array<std::array<uint8_t, 4>, 11>> HidppDevice::read_onboard_profile0_buttons() {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 0x50) return std::nullopt;

    auto prof = read_onboard_sector(0x0001, sec_sz);
    if (prof.size() != sec_sz) return std::nullopt;

    bool empty_slot = true;
    for (size_t i = 0; i < 16; ++i) {
        if (prof[i] != 0xFF) { empty_slot = false; break; }
    }
    if (empty_slot) {
        prof = read_onboard_sector(0x0101, sec_sz);
        if (prof.size() != sec_sz) return std::nullopt;
    }

    std::array<std::array<uint8_t, 4>, 11> tbl{};
    for (size_t b = 0; b < 11; ++b) {
        for (size_t j = 0; j < 4; ++j) {
            tbl[b][j] = prof[0x20 + b * 4 + j];
        }
    }
    return tbl;
}

bool HidppDevice::write_onboard_macro(uint16_t sector, const std::vector<uint8_t>& bytecode) {
    uint8_t fmt = 0, btn_cnt = 0;
    uint16_t sec_sz = 255;
    if (!get_onboard_desc(fmt, btn_cnt, sec_sz) || sec_sz < 16) return false;

    std::vector<uint8_t> buf(sec_sz, 0xFF);
    size_t copy_len = (std::min)(bytecode.size(), static_cast<size_t>(sec_sz - 3));
    for (size_t i = 0; i < copy_len; ++i) {
        buf[i] = bytecode[i];
    }
    buf[copy_len] = 0xFF; // HIDPP20_MACRO_END

    uint16_t crc = crc16_ccitt(buf.data(), buf.size() - 2);
    buf[buf.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    buf[buf.size() - 1] = static_cast<uint8_t>(crc & 0xFF);

    if (!write_onboard_sector(sector, buf)) return false;
    set_onboard_mode(false);
    set_onboard_mode(true);
    set_active_onboard_profile(1);
    std::ostringstream ss;
    ss << "Onboard macro written to sector 0x" << std::hex << sector << std::dec << " (" << copy_len << " bytes)";
    Logger::info("HID++", ss.str());
    return true;
}

HardwareCapabilities HidppDevice::scan_capabilities() {
    HardwareCapabilities caps{};
    caps.has_battery = (feature_map_.count(0x1004) > 0 || feature_map_.count(0x1000) > 0);
    caps.has_dpi = (feature_map_.count(0x2202) > 0 || feature_map_.count(0x2201) > 0);
    caps.has_polling = (feature_map_.count(0x8061) > 0 || feature_map_.count(0x8060) > 0);
    caps.has_rgb = has_rgb();
    caps.has_firmware_info = (feature_map_.count(0x0003) > 0);

    if (auto idx = get_feature_index(0x8100)) {
        std::vector<uint8_t> out;
        if (send_and_recv(0x11, *idx, 0x00, {}, out) && out.size() >= 9) {
            caps.has_onboard = true;
            caps.profile_format = out[1];
            caps.macro_format = out[2];
            caps.profile_count = out[3];
            caps.button_count = out[5];
            caps.sector_count = out[6];
            caps.sector_size = static_cast<uint16_t>((out[7] << 8) | out[8]);
            if (caps.sector_size == 0) caps.sector_size = 255;
            caps.has_macros = (caps.macro_format != 0 && caps.sector_count > caps.profile_count + 1);
        }
    }

    Logger::info("SCAN", "Caps: bat=" + std::to_string(caps.has_battery) +
        " dpi=" + std::to_string(caps.has_dpi) +
        " hz=" + std::to_string(caps.has_polling) +
        " onboard=" + std::to_string(caps.has_onboard) +
        " macros=" + std::to_string(caps.has_macros) +
        " rgb=" + std::to_string(caps.has_rgb) +
        " (fmt=" + std::to_string(caps.profile_format) +
        " macroFmt=" + std::to_string(caps.macro_format) +
        " btns=" + std::to_string(caps.button_count) +
        " sectors=" + std::to_string(caps.sector_count) + ")");
    return caps;
}

} // namespace om
