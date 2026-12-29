#include "core/hidpp.hpp"
#include "features/button_remapper.hpp"
#include "features/profile_manager.hpp"
#include "platform/overlay_tray.hpp"
#include "ui/vulkan_gui.hpp"
#include "api/local_server.hpp"
#include "utils/logger.hpp"

#include <iostream>
#include <iomanip>
#include <string>
#include <windows.h>

int main(int argc, char** argv) {
    bool probe_only = false;
    bool test_hw = false;
    bool dump_profile = false;
    bool test_bind_hw = false;
    bool reset_lmb = false;
    bool factory_reset = false;
    bool test_dpi_onboard = false;
    bool test_macro_hw = false;
    bool start_minimized = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--probe") {
            probe_only = true;
        } else if (std::string(argv[i]) == "--test-hw") {
            test_hw = true;
        } else if (std::string(argv[i]) == "--dump-profile") {
            dump_profile = true;
        } else if (std::string(argv[i]) == "--test-bind-hw") {
            test_bind_hw = true;
        } else if (std::string(argv[i]) == "--reset-lmb") {
            reset_lmb = true;
        } else if (std::string(argv[i]) == "--factory-reset") {
            factory_reset = true;
        } else if (std::string(argv[i]) == "--test-dpi-onboard") {
            test_dpi_onboard = true;
        } else if (std::string(argv[i]) == "--test-macro-hw") {
            test_macro_hw = true;
        } else if (std::string(argv[i]) == "--minimized") {
            start_minimized = true;
        }
    }

    const bool cli_mode = (probe_only || test_hw || dump_profile || test_bind_hw || reset_lmb || factory_reset || test_dpi_onboard || test_macro_hw);
    HANDLE single_mtx = nullptr;
    if (!cli_mode) {
        single_mtx = CreateMutexA(nullptr, TRUE, "Local\\OpenMouseSingleInstance");
        if (single_mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
            om::Logger::warn("Main", "Another OpenMouse instance is already running; exiting.");
            CloseHandle(single_mtx);
            return 0;
        }
    }

    om::HidppDevice mouse;
    const bool connected = mouse.connect_first_mouse();
    if (!connected) {
        if (cli_mode) {
            om::Logger::error("Main", "No Logitech HID++ mouse found or failed to open.");
            return 1;
        }
        om::Logger::warn("Main", "No Logitech HID++ mouse found at startup; opening GUI in disconnected mode.");
    }

    std::string dev_name = connected ? mouse.get_device_name() : "Disconnected";
    om::BatteryStatus bat = connected ? mouse.get_battery() : om::BatteryStatus{};
    std::optional<uint16_t> dpi = connected ? mouse.get_dpi() : std::nullopt;
    std::optional<uint16_t> hz = connected ? mouse.get_report_rate_hz() : std::nullopt;

    if (connected) {
        std::cout << "=== Open Mouse Probe ===" << std::endl;
        std::cout << "Device: " << dev_name << " (PID=0x" << std::hex << mouse.product_id() << std::dec
                  << ", DevIdx=" << static_cast<int>(mouse.device_index()) << ")" << std::endl;
        std::cout << "Battery: " << (bat.valid ? std::to_string(bat.percentage) + "%" : "N/A")
                  << (bat.charging ? " (Charging)" : "") << std::endl;
        std::cout << "DPI: " << (dpi ? std::to_string(*dpi) : "N/A") << std::endl;
        std::cout << "Polling Rate: " << (hz ? std::to_string(*hz) + " Hz" : "N/A") << std::endl;
        std::cout << "Discovered HID++ 2.0 Features (" << mouse.features().size() << "):" << std::endl;
        for (const auto& [fid, fidx] : mouse.features()) {
            std::cout << "  0x" << std::hex << std::setw(4) << std::setfill('0') << fid
                      << " -> idx " << std::dec << static_cast<int>(fidx) << std::endl;
        }
    }

    if (test_hw) {
        return om::run_hardware_test(mouse) ? 0 : 2;
    }

    if (test_bind_hw) {
        om::ButtonRemapper::instance().load("bindings.ini");
        auto orig_tbl = om::ButtonRemapper::instance().build_hw_button_table();
        auto test_tbl = orig_tbl;
        test_tbl[4] = { 0x80, 0x02, 0x00, 0x1A }; // SHIFT -> Key W

        std::cout << "=== Hardware 0x8100 Bind R/W Test ===" << std::endl;
        bool w1 = mouse.write_onboard_profile0_buttons(test_tbl);
        auto sec1 = mouse.read_onboard_sector(0x0001, 255);
        bool match1 = (sec1.size() == 255 && sec1[0x30] == 0x80 && sec1[0x31] == 0x02 && sec1[0x32] == 0x00 && sec1[0x33] == 0x1A);
        uint16_t calc1 = (sec1.size() == 255) ? om::crc16_ccitt(sec1.data(), 253) : 0;
        uint16_t stor1 = (sec1.size() == 255) ? static_cast<uint16_t>((sec1[253] << 8) | sec1[254]) : 1;
        bool crc1_ok = (calc1 == stor1);
        std::cout << "[1/2] Write SHIFT=W (80 02 00 1A): write=" << w1 << " readback=" << match1 << " crc=" << crc1_ok << std::endl;

        bool w2 = mouse.write_onboard_profile0_buttons(orig_tbl);
        auto sec2 = mouse.read_onboard_sector(0x0001, 255);
        bool match2 = (sec2.size() == 255 && sec2[0x30] == orig_tbl[4][0] && sec2[0x31] == orig_tbl[4][1] && sec2[0x32] == orig_tbl[4][2] && sec2[0x33] == orig_tbl[4][3]);
        uint16_t calc2 = (sec2.size() == 255) ? om::crc16_ccitt(sec2.data(), 253) : 0;
        uint16_t stor2 = (sec2.size() == 255) ? static_cast<uint16_t>((sec2[253] << 8) | sec2[254]) : 1;
        bool crc2_ok = (calc2 == stor2);
        std::cout << "[2/2] Restore SHIFT: write=" << w2 << " readback=" << match2 << " crc=" << crc2_ok << std::endl;
        return (w1 && match1 && crc1_ok && w2 && match2 && crc2_ok) ? 0 : 4;
    }

    if (dump_profile) {
        uint8_t fmt = 0, btn_cnt = 0;
        uint16_t sec_sz = 0;
        if (!mouse.get_onboard_desc(fmt, btn_cnt, sec_sz)) {
            std::cerr << "Failed to read 0x8100 descriptor" << std::endl;
            return 3;
        }
        std::cout << "=== Onboard 0x8100 Descriptor ===" << std::endl;
        std::cout << "profileFormatId=0x" << std::hex << static_cast<int>(fmt)
                  << " buttonCount=" << std::dec << static_cast<int>(btn_cnt)
                  << " sectorSize=" << sec_sz << std::endl;

        auto dump_sec = [&](uint16_t sec) {
            auto buf = mouse.read_onboard_sector(sec, sec_sz);
            std::cout << "\n--- Sector 0x" << std::hex << std::setw(4) << std::setfill('0') << sec
                      << " (" << std::dec << buf.size() << " bytes) ---" << std::endl;
            for (size_t i = 0; i < buf.size(); i += 16) {
                std::cout << std::hex << std::setw(2) << std::setfill('0') << i << ": ";
                for (size_t j = 0; j < 16 && i + j < buf.size(); ++j) {
                    std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(buf[i + j]) << " ";
                }
                std::cout << std::dec << std::endl;
            }
            if (buf.size() >= 3) {
                uint16_t calc_crc = om::crc16_ccitt(buf.data(), buf.size() - 2);
                uint16_t stored_crc = static_cast<uint16_t>((buf[buf.size() - 2] << 8) | buf[buf.size() - 1]);
                std::cout << "CRC-16 CCITT: computed=0x" << std::hex << std::setw(4) << std::setfill('0') << calc_crc
                          << " stored=0x" << std::setw(4) << stored_crc
                          << (calc_crc == stored_crc ? " [MATCH]" : " [MISMATCH]") << std::dec << std::endl;
            }
        };

        dump_sec(0x0000);
        dump_sec(0x0001);
        dump_sec(0x0101);
        return 0;
    }

    if (reset_lmb) {
        bool ok = mouse.write_onboard_profile0_single_button(0, { 0x80, 0x01, 0x00, 0x01 });
        om::Logger::info("Main", ok ? "LMB (slot 0) restored to Left Click (80 01 00 01)" : "Failed to restore LMB");
        return ok ? 0 : 5;
    }

    if (factory_reset) {
        bool ok = mouse.factory_reset_onboard_profile0();
        if (ok) {
            DeleteFileA("bindings.ini");
        }
        om::Logger::info("Main", ok ? "Factory reset (ROM 0x0101 -> 0x0001) complete" : "Factory reset failed");
        return ok ? 0 : 6;
    }

    if (test_dpi_onboard) {
        std::cout << "=== Hardware 0x8100 Onboard DPI Test ===" << std::endl;
        auto orig_onboard = mouse.get_onboard_mode();
        auto orig_cfg = mouse.read_onboard_dpi_stages();
        auto orig_dpi = mouse.get_dpi();
        auto orig_idx = mouse.get_onboard_dpi_index();
        std::cout << "Initial: onboard=" << (orig_onboard ? std::to_string(*orig_onboard) : "N/A")
                  << " dpi=" << (orig_dpi ? std::to_string(*orig_dpi) : "N/A")
                  << " dpiIdx=" << (orig_idx ? std::to_string(*orig_idx) : "N/A") << std::endl;
        if (!orig_cfg) {
            std::cerr << "Failed to read initial OnboardDpiConfig" << std::endl;
            return 7;
        }
        for (int s = 0; s < 5; ++s) {
            std::cout << "  Stage " << s << " = " << orig_cfg->stages[s] << " DPI" << std::endl;
        }

        if (!orig_onboard.value_or(false)) {
            mouse.set_onboard_mode(true);
            mouse.set_active_onboard_profile(1);
            Sleep(50);
        }

        bool all_pass = true;
        std::cout << "\n[Phase 1] Testing set_onboard_dpi_index(0..4) via 0x8100 func 0x0C:" << std::endl;
        for (uint8_t s = 0; s < 5; ++s) {
            bool set_ok = mouse.set_onboard_dpi_index(s);
            Sleep(50);
            auto cur_dpi = mouse.get_dpi();
            bool match = (set_ok && cur_dpi && *cur_dpi == orig_cfg->stages[s]);
            if (!match) all_pass = false;
            std::cout << "  stage=" << static_cast<int>(s)
                      << " expected=" << orig_cfg->stages[s]
                      << " set_ok=" << set_ok
                      << " read_dpi=" << (cur_dpi ? std::to_string(*cur_dpi) : "ERR")
                      << (match ? " [PASS]" : " [FAIL]") << std::endl;
        }

        std::cout << "\n[Phase 2] Testing write_onboard_dpi_stages() with active_stage=2 and 3:" << std::endl;
        for (uint8_t target_stage : { static_cast<uint8_t>(2), static_cast<uint8_t>(3) }) {
            om::OnboardDpiConfig test_cfg = *orig_cfg;
            test_cfg.active_stage = target_stage;
            bool w_ok = mouse.write_onboard_dpi_stages(test_cfg);
            Sleep(50);
            auto cur_dpi = mouse.get_dpi();
            auto readback_cfg = mouse.read_onboard_dpi_stages();
            bool match = (w_ok && cur_dpi && *cur_dpi == test_cfg.stages[target_stage] &&
                          readback_cfg && readback_cfg->active_stage == target_stage);
            if (!match) all_pass = false;
            std::cout << "  active_stage=" << static_cast<int>(target_stage)
                      << " expected=" << test_cfg.stages[target_stage]
                      << " write_ok=" << w_ok
                      << " read_dpi=" << (cur_dpi ? std::to_string(*cur_dpi) : "ERR")
                      << " readback_stage=" << (readback_cfg ? std::to_string(readback_cfg->active_stage) : "ERR")
                      << (match ? " [PASS]" : " [FAIL]") << std::endl;
        }

        // Restore original state (including prof[0x02] = 0x00)
        {
            uint8_t fmt = 0, bc = 0; uint16_t ssz = 255;
            mouse.get_onboard_desc(fmt, bc, ssz);
            auto prof = mouse.read_onboard_sector(0x0001, ssz);
            if (prof.size() == ssz && prof[0x02] != 0x00) {
                prof[0x02] = 0x00;
                uint16_t crc = om::crc16_ccitt(prof.data(), prof.size() - 2);
                prof[prof.size() - 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
                prof[prof.size() - 1] = static_cast<uint8_t>(crc & 0xFF);
                mouse.write_onboard_sector(0x0001, prof);
            }
        }
        mouse.write_onboard_dpi_stages(*orig_cfg);
        if (orig_onboard && !*orig_onboard) mouse.set_onboard_mode(false);
        Sleep(50);
        auto rest_dpi = mouse.get_dpi();
        std::cout << "\nRestored: dpi=" << (rest_dpi ? std::to_string(*rest_dpi) : "N/A") << std::endl;
        std::cout << (all_pass ? "=== ALL PASS ===" : "=== SOME FAILED ===") << std::endl;
        return all_pass ? 0 : 7;
    }

    if (test_macro_hw) {
        std::cout << "=== Hardware 0x8100 Macro Sector 0x0006 Test ===" << std::endl;
        uint8_t fmt = 0, bc = 0; uint16_t ssz = 255;
        if (!mouse.get_onboard_desc(fmt, bc, ssz) || ssz < 32) {
            std::cerr << "Failed to read 0x8100 descriptor" << std::endl;
            return 8;
        }
        // Save original sector 0x0006
        auto orig_m6 = mouse.read_onboard_sector(0x0006, ssz);
        // Write clean 1-key macro: A down (43 00 04), 20ms delay (40 00 14), A up (44 00 04)
        std::vector<uint8_t> bc_test = { 0x43, 0x00, 0x04, 0x40, 0x00, 0x14, 0x44, 0x00, 0x04 };
        bool w_ok = mouse.write_onboard_macro(0x0006, bc_test);
        auto rb = mouse.read_onboard_sector(0x0006, ssz);
        bool bytes_ok = (rb.size() == ssz &&
            rb[0] == 0x43 && rb[1] == 0x00 && rb[2] == 0x04 &&
            rb[3] == 0x40 && rb[4] == 0x00 && rb[5] == 0x14 &&
            rb[6] == 0x44 && rb[7] == 0x00 && rb[8] == 0x04 && rb[9] == 0xFF);
        uint16_t calc_crc = (rb.size() == ssz) ? om::crc16_ccitt(rb.data(), ssz - 2) : 0;
        uint16_t stor_crc = (rb.size() == ssz) ? static_cast<uint16_t>((rb[ssz - 2] << 8) | rb[ssz - 1]) : 1;
        bool crc_ok = (calc_crc == stor_crc);

        auto prof = mouse.read_onboard_sector(0x0001, ssz);
        std::cout << "Write sector 0x0006: ok=" << w_ok << " bytes_match=" << bytes_ok
                  << " crc=" << (crc_ok ? "[MATCH]" : "[MISMATCH]") << std::endl;
        if (prof.size() == ssz) {
            std::cout << "Sector 0x0001 slot 6 (0x38..0x3B): " << std::hex
                      << std::setw(2) << std::setfill('0') << (int)prof[0x38] << " "
                      << std::setw(2) << (int)prof[0x39] << " "
                      << std::setw(2) << (int)prof[0x3A] << " "
                      << std::setw(2) << (int)prof[0x3B] << std::dec << std::endl;
        }
        // Restore original sector 0x0006 if valid
        if (orig_m6.size() == ssz) {
            mouse.write_onboard_sector(0x0006, orig_m6);
            mouse.set_onboard_mode(false);
            mouse.set_onboard_mode(true);
            mouse.set_active_onboard_profile(1);
        }
        bool pass = (w_ok && bytes_ok && crc_ok);
        std::cout << (pass ? "=== MACRO HW PASS ===" : "=== MACRO HW FAIL ===") << std::endl;
        return pass ? 0 : 8;
    }

    if (probe_only) {
        return 0;
    }

    om::ProfileManager pm;
    pm.load_all("profiles");
    om::OverlayConfig ov_cfg = pm.load_overlay_config(".\\config.ini");

    om::OverlayTray tray;
    tray.init(ov_cfg);
    if (bat.valid) tray.update_battery(bat.percentage, bat.charging, dev_name);

    om::LocalServer server(mouse, pm, ov_cfg);
    server.start(37420);

    om::VulkanGui gui(mouse, pm, tray, ov_cfg);
    int rc = gui.run(start_minimized);

    server.stop();
    tray.shutdown();
    if (single_mtx) CloseHandle(single_mtx);
    return rc;
}
