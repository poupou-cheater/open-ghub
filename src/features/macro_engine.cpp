#include "features/macro_engine.hpp"
#include "features/button_remapper.hpp"
#include "utils/logger.hpp"
#include <windows.h>
#include <algorithm>
#include <cstdio>

namespace om {

static bool is_extended_vk(uint16_t vk) {
    switch (vk) {
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT:
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
    case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN:
    case VK_DIVIDE:
        return true;
    default:
        return false;
    }
}

static void send_macro_key(uint16_t vk, bool down) {
    INPUT in{};
    if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON) {
        in.type = INPUT_MOUSE;
        if (vk == VK_LBUTTON) in.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        else if (vk == VK_RBUTTON) in.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        else in.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        SendInput(1, &in, sizeof(INPUT));
        return;
    }
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyA(vk, MAPVK_VK_TO_VSC));
    DWORD flags = down ? 0 : KEYEVENTF_KEYUP;
    if (is_extended_vk(vk)) flags |= KEYEVENTF_EXTENDEDKEY;
    in.ki.dwFlags = flags;
    SendInput(1, &in, sizeof(INPUT));
}

MacroEngine& MacroEngine::instance() {
    static MacroEngine inst;
    return inst;
}

MacroEngine::~MacroEngine() {
    uninstall_hook();
}

void MacroEngine::play(const std::vector<MacroStep>& steps) {
    for (const auto& s : steps) {
        if (s.type == MacroStepType::DelayMs) {
            Sleep(s.delay_ms);
            continue;
        }
        send_macro_key(s.vk, s.type == MacroStepType::KeyDown);
    }
}

std::vector<uint8_t> MacroEngine::compile_onboard_bytecode(const MacroDef& m) {
    std::vector<uint8_t> out;
    size_t last_release_pos = std::string::npos;
    for (const auto& ev : m.events) {
        if (ev.kind == MacroEvent::Kind::Delay) {
            int d_ms = m.use_standard_delay ? m.standard_delay_ms : ev.delay_ms;
            uint16_t ms = static_cast<uint16_t>(std::clamp(d_ms, 1, 65535));
            out.push_back(0x40); // HIDPP20_MACRO_DELAY (3 bytes)
            out.push_back(static_cast<uint8_t>((ms >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>(ms & 0xFF));
        } else {
            const bool is_down = (ev.kind == MacroEvent::Kind::KeyDown);
            if (!is_down) last_release_pos = out.size();
            if (ev.vk == VK_LBUTTON || ev.vk == VK_RBUTTON || ev.vk == VK_MBUTTON) {
                uint8_t mask = (ev.vk == VK_LBUTTON) ? 0x01 : (ev.vk == VK_RBUTTON) ? 0x02 : 0x04;
                out.push_back(is_down ? 0x41 : 0x42); // HIDPP20_MACRO_BUTTON_DOWN / UP (3 bytes)
                out.push_back(0x00);
                out.push_back(mask);
            } else {
                uint8_t usage = ButtonRemapper::vk_to_hid(ev.vk);
                if (usage != 0) {
                    out.push_back(is_down ? 0x43 : 0x44); // HIDPP20_MACRO_KEY_PRESS / RELEASE (3 bytes)
                    out.push_back(0x00); // modifier
                    out.push_back(usage);
                }
            }
        }
    }
    if (m.type == 1 || m.type == 2) {
        if (m.events.empty() || m.events.back().kind != MacroEvent::Kind::Delay) {
            uint16_t tail_ms = static_cast<uint16_t>(std::clamp(m.use_standard_delay ? m.standard_delay_ms : 1, 1, 65535));
            out.push_back(0x40); // Ensure >=1ms delay before loop repeat to prevent USB/HID flood
            out.push_back(static_cast<uint8_t>((tail_ms >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>(tail_ms & 0xFF));
        }
        out.push_back(m.type == 1 ? 0x02 : 0x03); // 0x02 = Repeat While Holding, 0x03 = Toggle
    } else if (m.type == 3 && last_release_pos != std::string::npos) {
        out.insert(out.begin() + static_cast<std::ptrdiff_t>(last_release_pos), 0x01); // HIDPP20_MACRO_WAIT_FOR_RELEASE (Sequence)
    }
    return out;
}

void MacroEngine::install_hook() {
    if (!worker_.joinable()) {
        quit_worker_ = false;
        worker_ = std::thread(&MacroEngine::worker_loop, this);
    }
    if (!hook_) {
        hook_ = SetWindowsHookExA(WH_KEYBOARD_LL, reinterpret_cast<HOOKPROC>(ll_keyboard_proc), GetModuleHandleA(nullptr), 0);
        if (hook_) {
            Logger::info("Macro", "WH_KEYBOARD_LL hook installed (F13-F22 macro engine ready)");
        } else {
            Logger::warn("Macro", "SetWindowsHookExA(WH_KEYBOARD_LL) failed");
        }
    }
}

void MacroEngine::uninstall_hook() {
    if (hook_) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(hook_));
        hook_ = nullptr;
    }
    run_gen_.fetch_add(1);
    active_slot_.store(-1);
    {
        std::lock_guard<std::mutex> lk(work_mtx_);
        quit_worker_ = true;
    }
    work_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void MacroEngine::sync_snapshot() {
    std::lock_guard<std::mutex> lk(mtx_);
    snapshot_ = macros_;
}

static std::string resolve_macro_ini(const std::string& path) {
    if (path.find('\\') == std::string::npos && path.find('/') == std::string::npos) {
        return ".\\" + path;
    }
    return path;
}

void MacroEngine::load(const std::string& path) {
    const std::string p = resolve_macro_ini(path);
    std::lock_guard<std::mutex> lk(mtx_);
    macros_.clear();
    int cnt = GetPrivateProfileIntA("Macros", "Count", 0, p.c_str());
    for (int i = 0; i < cnt && i < kMaxMacros; ++i) {
        std::string sec = "Macro" + std::to_string(i);
        char nbuf[64]{};
        GetPrivateProfileStringA(sec.c_str(), "Name", ("Macro " + std::to_string(i + 1)).c_str(), nbuf, sizeof(nbuf), p.c_str());
        MacroDef m;
        m.name = nbuf;
        m.type = GetPrivateProfileIntA(sec.c_str(), "Type", 0, p.c_str());
        m.advanced_delay = GetPrivateProfileIntA(sec.c_str(), "AdvDelay", 0, p.c_str()) != 0;
        m.use_standard_delay = GetPrivateProfileIntA(sec.c_str(), "StdDelay", 1, p.c_str()) != 0;
        m.standard_delay_ms = std::clamp(static_cast<int>(GetPrivateProfileIntA(sec.c_str(), "StdDelayMs", 50, p.c_str())), 1, 5000);

        int ecnt = GetPrivateProfileIntA(sec.c_str(), "Events", -1, p.c_str());
        if (ecnt >= 0) {
            for (int e = 0; e < ecnt && e < 256; ++e) {
                char ebuf[64]{};
                GetPrivateProfileStringA(sec.c_str(), ("E" + std::to_string(e)).c_str(), "", ebuf, sizeof(ebuf), p.c_str());
                int k = 0, vk = 0, ms = 20;
                if (std::sscanf(ebuf, "%d,%d,%d", &k, &vk, &ms) == 3) {
                    m.events.push_back({ static_cast<MacroEvent::Kind>(k), static_cast<uint16_t>(vk), ms });
                }
            }
        } else {
            // Migrate legacy S0..Sn format
            int scnt = GetPrivateProfileIntA(sec.c_str(), "Steps", 0, p.c_str());
            for (int s = 0; s < scnt && s < 64; ++s) {
                char sbuf[64]{};
                GetPrivateProfileStringA(sec.c_str(), ("S" + std::to_string(s)).c_str(), "", sbuf, sizeof(sbuf), p.c_str());
                int d = 0, vk = 0, ms = 50;
                if (std::sscanf(sbuf, "%d,%d,%d", &d, &vk, &ms) == 3) {
                    if (d != 0) {
                        m.events.push_back({ MacroEvent::Kind::Delay, 0, ms });
                    } else if (vk != 0) {
                        m.events.push_back({ MacroEvent::Kind::KeyDown, static_cast<uint16_t>(vk), 0 });
                        m.events.push_back({ MacroEvent::Kind::Delay, 0, 20 });
                        m.events.push_back({ MacroEvent::Kind::KeyUp, static_cast<uint16_t>(vk), 0 });
                    }
                }
            }
        }
        macros_.push_back(std::move(m));
    }
    if (macros_.empty()) {
        macros_.push_back({ "Macro 1", 0, false, {} });
    }
    snapshot_ = macros_;
}

void MacroEngine::save(const std::string& path) const {
    const std::string p = resolve_macro_ini(path);
    std::lock_guard<std::mutex> lk(mtx_);
    WritePrivateProfileStringA("Macros", "Count", std::to_string(macros_.size()).c_str(), p.c_str());
    for (size_t i = 0; i < macros_.size(); ++i) {
        std::string sec = "Macro" + std::to_string(i);
        WritePrivateProfileStringA(sec.c_str(), "Name", macros_[i].name.c_str(), p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "Type", std::to_string(macros_[i].type).c_str(), p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "AdvDelay", macros_[i].advanced_delay ? "1" : "0", p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "StdDelay", macros_[i].use_standard_delay ? "1" : "0", p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "StdDelayMs", std::to_string(macros_[i].standard_delay_ms).c_str(), p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "Events", std::to_string(macros_[i].events.size()).c_str(), p.c_str());
        for (size_t e = 0; e < macros_[i].events.size(); ++e) {
            std::string k = "E" + std::to_string(e);
            std::string v = std::to_string(static_cast<int>(macros_[i].events[e].kind)) + "," +
                            std::to_string(macros_[i].events[e].vk) + "," +
                            std::to_string(macros_[i].events[e].delay_ms);
            WritePrivateProfileStringA(sec.c_str(), k.c_str(), v.c_str(), p.c_str());
        }
    }
}

void MacroEngine::start_recording(int macro_idx) {
    std::lock_guard<std::mutex> lk(mtx_);
    recorded_.clear();
    rec_has_first_key_ = false;
    record_target_idx_ = macro_idx;
    last_rec_tick_ = GetTickCount64();
    recording_.store(true);
}

void MacroEngine::stop_recording() {
    recording_.store(false);
}

std::vector<MacroEvent> MacroEngine::take_recorded_events() {
    std::lock_guard<std::mutex> lk(mtx_);
    auto out = std::move(recorded_);
    recorded_.clear();
    return out;
}

std::string MacroEngine::last_trigger_status() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return last_status_;
}

void MacroEngine::test_macro(int slot) {
    if (slot < 0 || slot >= kMaxMacros) return;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        last_status_ = "Test manuel -> Macro " + std::to_string(slot + 1);
    }
    {
        std::lock_guard<std::mutex> lk(work_mtx_);
        run_gen_.fetch_add(1);
        active_type_.store(0);
        active_slot_.store(slot);
    }
    work_cv_.notify_one();
    Logger::info("Macro", "Test playback triggered for slot " + std::to_string(slot));
}

void MacroEngine::trigger_slot(int slot, bool is_down) {
    if (slot < 0 || slot >= kMaxMacros) return;
    int mtype = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (slot >= static_cast<int>(snapshot_.size())) return;
        if (snapshot_[slot].events.empty()) return;
        mtype = snapshot_[slot].type;
    }

    if (mtype == 0) { // Une fois (No Repeat)
        if (is_down && !key_held_[slot]) {
            key_held_[slot] = true;
            {
                std::lock_guard<std::mutex> lk(work_mtx_);
                run_gen_.fetch_add(1);
                active_type_.store(0);
                active_slot_.store(slot);
            }
            work_cv_.notify_one();
        } else if (!is_down) {
            key_held_[slot] = false;
        }
    } else if (mtype == 1) { // Maintenir (Hold)
        if (is_down && !key_held_[slot]) {
            key_held_[slot] = true;
            {
                std::lock_guard<std::mutex> lk(work_mtx_);
                run_gen_.fetch_add(1);
                active_type_.store(1);
                active_slot_.store(slot);
            }
            work_cv_.notify_one();
        } else if (!is_down) {
            key_held_[slot] = false;
            std::lock_guard<std::mutex> lk(work_mtx_);
            if (active_slot_.load() == slot) {
                run_gen_.fetch_add(1);
                active_slot_.store(-1);
            }
        }
    } else if (mtype == 2) { // Bascule (Toggle)
        if (is_down && !key_held_[slot]) {
            key_held_[slot] = true;
            bool started = false;
            {
                std::lock_guard<std::mutex> lk(work_mtx_);
                if (active_slot_.load() == slot) {
                    run_gen_.fetch_add(1);
                    active_slot_.store(-1);
                } else {
                    run_gen_.fetch_add(1);
                    active_type_.store(2);
                    active_slot_.store(slot);
                    started = true;
                }
            }
            if (started) work_cv_.notify_one();
        } else if (!is_down) {
            key_held_[slot] = false;
        }
    }
}

void MacroEngine::worker_loop() {
    while (true) {
        int slot = -1;
        int mtype = 0;
        uint64_t gen = 0;
        {
            std::unique_lock<std::mutex> lk(work_mtx_);
            work_cv_.wait(lk, [&]() { return quit_worker_ || active_slot_.load() >= 0; });
            if (quit_worker_) break;
            slot = active_slot_.load();
            mtype = active_type_.load();
            gen = run_gen_.load();
        }

        std::vector<MacroEvent> evs;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (slot >= 0 && slot < static_cast<int>(snapshot_.size())) {
                evs = snapshot_[slot].events;
            }
        }
        if (evs.empty()) {
            active_slot_.store(-1);
            continue;
        }

        do {
            for (const auto& e : evs) {
                if (quit_worker_ || run_gen_.load() != gen || active_slot_.load() != slot) break;
                if (e.kind == MacroEvent::Kind::Delay) {
                    int rem = (std::max)(1, e.delay_ms);
                    while (rem > 0 && !quit_worker_ && run_gen_.load() == gen && active_slot_.load() == slot) {
                        int sl = (std::min)(rem, 5);
                        Sleep(static_cast<DWORD>(sl));
                        rem -= sl;
                    }
                } else {
                    send_macro_key(e.vk, e.kind == MacroEvent::Kind::KeyDown);
                }
            }
            if (mtype == 0) {
                int expected = slot;
                active_slot_.compare_exchange_strong(expected, -1);
                break;
            }
            // Small inter-loop yield for Hold/Toggle
            if (!quit_worker_ && run_gen_.load() == gen && active_slot_.load() == slot) {
                Sleep(5);
            }
        } while (!quit_worker_ && run_gen_.load() == gen && active_slot_.load() == slot);
    }
}

long long __stdcall MacroEngine::ll_keyboard_proc(int nCode, unsigned long long wParam, long long lParam) {
    if (nCode == HC_ACTION) {
        auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        if ((kb->flags & LLKHF_INJECTED) == 0) {
            const bool is_down = (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN);
            const bool is_up = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
            const uint16_t vk = static_cast<uint16_t>(kb->vkCode);

            auto& eng = instance();
            if (eng.recording_.load() && (is_down || is_up)) {
                if (vk < VK_F13 || vk > VK_F22) {
                    std::lock_guard<std::mutex> lk(eng.mtx_);
                    uint64_t now = GetTickCount64();
                    int dt = static_cast<int>(now - eng.last_rec_tick_);
                    if (eng.rec_has_first_key_ && dt >= 5) {
                        eng.recorded_.push_back({ MacroEvent::Kind::Delay, 0, (std::min)(dt, 5000) });
                    }
                    eng.rec_has_first_key_ = true;
                    eng.last_rec_tick_ = now;
                    eng.recorded_.push_back({ is_down ? MacroEvent::Kind::KeyDown : MacroEvent::Kind::KeyUp, vk, 0 });
                }
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

} // namespace om
