#include "features/macro_engine.hpp"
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

void MacroEngine::test_macro(int slot) {
    if (slot < 0 || slot >= kMaxMacros) return;
    run_gen_.fetch_add(1);
    active_type_.store(0);
    active_slot_.store(slot);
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
            run_gen_.fetch_add(1);
            active_type_.store(0);
            active_slot_.store(slot);
            work_cv_.notify_one();
        } else if (!is_down) {
            key_held_[slot] = false;
        }
    } else if (mtype == 1) { // Maintenir (Hold)
        if (is_down && !key_held_[slot]) {
            key_held_[slot] = true;
            run_gen_.fetch_add(1);
            active_type_.store(1);
            active_slot_.store(slot);
            work_cv_.notify_one();
        } else if (!is_down) {
            key_held_[slot] = false;
            if (active_slot_.load() == slot) {
                run_gen_.fetch_add(1);
                active_slot_.store(-1);
            }
        }
    } else if (mtype == 2) { // Bascule (Toggle)
        if (is_down && !key_held_[slot]) {
            key_held_[slot] = true;
            if (active_slot_.load() == slot) {
                run_gen_.fetch_add(1);
                active_slot_.store(-1);
            } else {
                run_gen_.fetch_add(1);
                active_type_.store(2);
                active_slot_.store(slot);
                work_cv_.notify_one();
            }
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
                    if (!eng.recorded_.empty() && dt >= 5) {
                        eng.recorded_.push_back({ MacroEvent::Kind::Delay, 0, (std::min)(dt, 5000) });
                    }
                    eng.last_rec_tick_ = now;
                    eng.recorded_.push_back({ is_down ? MacroEvent::Kind::KeyDown : MacroEvent::Kind::KeyUp, vk, 0 });
                }
                return CallNextHookEx(nullptr, nCode, wParam, lParam);
            }

            if (vk >= VK_F13 && vk <= VK_F22 && (is_down || is_up)) {
                int slot = static_cast<int>(vk - VK_F13);
                bool has_macro = false;
                {
                    std::lock_guard<std::mutex> lk(eng.mtx_);
                    has_macro = (slot < static_cast<int>(eng.snapshot_.size()) && !eng.snapshot_[slot].events.empty());
                }
                if (has_macro) {
                    Logger::info("Macro", "Hook intercepted F" + std::to_string(13 + slot) + (is_down ? " DOWN" : " UP"));
                    eng.trigger_slot(slot, is_down);
                    return 1; // Block F13..F22 from reaching apps
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

} // namespace om
