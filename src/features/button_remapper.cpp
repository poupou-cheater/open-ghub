#include "features/button_remapper.hpp"
#include "features/macro_engine.hpp"
#include "utils/logger.hpp"
#include <windows.h>
#include <cstdio>

namespace om {

ButtonRemapper& ButtonRemapper::instance() {
    static ButtonRemapper inst;
    return inst;
}

void ButtonRemapper::install_hook(std::function<void(int)> dpi_step_cb) {
    dpi_cb_ = std::move(dpi_step_cb);
    if (!hook_) {
        hook_ = SetWindowsHookExA(WH_MOUSE_LL, reinterpret_cast<HOOKPROC>(ll_mouse_proc), GetModuleHandleA(nullptr), 0);
        if (hook_) {
            Logger::info("Remapper", "WH_MOUSE_LL hook installed");
        } else {
            Logger::warn("Remapper", "SetWindowsHookExA failed");
        }
    }
}

void ButtonRemapper::uninstall_hook() {
    if (hook_) {
        UnhookWindowsHookEx(reinterpret_cast<HHOOK>(hook_));
        hook_ = nullptr;
    }
}

ButtonBinding ButtonRemapper::get_binding(int btn_id) const {
    if (btn_id < 0 || btn_id >= kButtonCount) return {};
    return bindings_[btn_id];
}

void ButtonRemapper::set_binding(int btn_id, const ButtonBinding& b) {
    if (btn_id < 0 || btn_id >= kButtonCount) return;
    bindings_[btn_id] = b;
}

std::string ButtonRemapper::vk_name(uint16_t vk) {
    if (vk == 0) return "Aucune";
    if (vk == VK_SPACE) return "SPACE";
    if (vk == VK_RETURN) return "ENTER";
    if (vk == VK_TAB) return "TAB";
    if (vk == VK_LSHIFT || vk == VK_SHIFT) return "SHIFT";
    if (vk == VK_LCONTROL || vk == VK_CONTROL) return "CTRL";
    if (vk == VK_LMENU || vk == VK_MENU) return "ALT";
    if (vk == VK_LWIN) return "WIN";
    if (vk == VK_ESCAPE) return "ESC";
    if (vk == VK_BACK) return "BACKSPACE";
    if (vk == VK_INSERT) return "INSERT";
    if (vk == VK_DELETE) return "DELETE";
    if (vk == VK_HOME) return "HOME";
    if (vk == VK_END) return "END";
    if (vk == VK_PRIOR) return "PAGE UP";
    if (vk == VK_NEXT) return "PAGE DOWN";
    if (vk == VK_UP) return "UP";
    if (vk == VK_DOWN) return "DOWN";
    if (vk == VK_LEFT) return "LEFT";
    if (vk == VK_RIGHT) return "RIGHT";
    if (vk == VK_MEDIA_PLAY_PAUSE) return "Media Play/Pause";
    if (vk == VK_MEDIA_NEXT_TRACK) return "Media Next";
    if (vk == VK_MEDIA_PREV_TRACK) return "Media Prev";
    if (vk == VK_MEDIA_STOP) return "Media Stop";
    if (vk == VK_VOLUME_UP) return "Volume +";
    if (vk == VK_VOLUME_DOWN) return "Volume -";
    if (vk == VK_VOLUME_MUTE) return "Mute";
    if (vk == VK_BROWSER_BACK) return "Page Precedente";
    if (vk == VK_BROWSER_FORWARD) return "Page Suivante";
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "NUM " + std::to_string(vk - VK_NUMPAD0);
    char buf[32]{};
    UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    if (scan && GetKeyNameTextA(static_cast<LONG>(scan << 16), buf, sizeof(buf)) > 0) {
        return std::string(buf);
    }
    std::snprintf(buf, sizeof(buf), "0x%02X", vk);
    return std::string(buf);
}

std::string ButtonRemapper::binding_label(int btn_id) const {
    const auto b = get_binding(btn_id);
    switch (b.type) {
    case BindType::Default:     return "default";
    case BindType::Disabled:    return "Desactive";
    case BindType::Key:         return vk_name(b.vk);
    case BindType::Copy:        return "Copier (Ctrl+C)";
    case BindType::Paste:       return "Coller (Ctrl+V)";
    case BindType::DpiUp:       return "DPI +";
    case BindType::DpiDown:     return "DPI -";
    case BindType::Cut:         return "Couper (Ctrl+X)";
    case BindType::Undo:        return "Annuler (Ctrl+Z)";
    case BindType::AltTab:      return "Alt+Tab";
    case BindType::ShowDesktop: return "Bureau (Win+D)";
    case BindType::Macro:       return "Macro " + std::to_string(b.vk + 1) + " (Flash)";
    }
    return "default";
}

std::string ButtonRemapper::short_binding_label(int btn_id) const {
    const auto b = get_binding(btn_id);
    switch (b.type) {
    case BindType::Default:     return "default";
    case BindType::Disabled:    return "Off";
    case BindType::Key: {
        if (b.vk == VK_MEDIA_PLAY_PAUSE) return "Play/Pause";
        if (b.vk == VK_MEDIA_NEXT_TRACK) return "Next";
        if (b.vk == VK_MEDIA_PREV_TRACK) return "Prev";
        if (b.vk == VK_MEDIA_STOP) return "Stop";
        if (b.vk == VK_VOLUME_UP) return "Vol+";
        if (b.vk == VK_VOLUME_DOWN) return "Vol-";
        if (b.vk == VK_VOLUME_MUTE) return "Mute";
        if (b.vk == VK_BROWSER_BACK) return "Back";
        if (b.vk == VK_BROWSER_FORWARD) return "Fwd";
        std::string s = vk_name(b.vk);
        if (s.size() > 10) s.resize(10);
        return s;
    }
    case BindType::Copy:        return "Ctrl+C";
    case BindType::Paste:       return "Ctrl+V";
    case BindType::DpiUp:       return "DPI+";
    case BindType::DpiDown:     return "DPI-";
    case BindType::Cut:         return "Ctrl+X";
    case BindType::Undo:        return "Ctrl+Z";
    case BindType::AltTab:      return "Alt+Tab";
    case BindType::ShowDesktop: return "Win+D";
    case BindType::Macro:       return "Macro " + std::to_string(b.vk + 1);
    }
    return "default";
}

static std::string resolve_ini(const std::string& path) {
    if (path.find('\\') == std::string::npos && path.find('/') == std::string::npos) {
        return ".\\" + path;
    }
    return path;
}

void ButtonRemapper::load(const std::string& path) {
    const std::string p = resolve_ini(path);
    for (int i = 0; i < kButtonCount; ++i) {
        std::string sec = "Btn" + std::to_string(i);
        bindings_[i].type = static_cast<BindType>(GetPrivateProfileIntA(sec.c_str(), "Type", 0, p.c_str()));
        bindings_[i].vk = static_cast<uint16_t>(GetPrivateProfileIntA(sec.c_str(), "VK", 0, p.c_str()));
    }
}

void ButtonRemapper::save(const std::string& path) const {
    const std::string p = resolve_ini(path);
    for (int i = 0; i < kButtonCount; ++i) {
        std::string sec = "Btn" + std::to_string(i);
        WritePrivateProfileStringA(sec.c_str(), "Type", std::to_string(static_cast<int>(bindings_[i].type)).c_str(), p.c_str());
        WritePrivateProfileStringA(sec.c_str(), "VK", std::to_string(bindings_[i].vk).c_str(), p.c_str());
    }
}

static bool is_extended_vk(uint16_t vk) {
    switch (vk) {
    case VK_UP: case VK_DOWN: case VK_LEFT: case VK_RIGHT:
    case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
    case VK_PRIOR: case VK_NEXT:
    case VK_RCONTROL: case VK_RMENU: case VK_LWIN: case VK_RWIN:
    case VK_DIVIDE:
        return true;
    default:
        return false;
    }
}

static void send_key_event(uint16_t vk, bool down) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyA(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (is_extended_vk(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &in, sizeof(INPUT));
}

static void send_chord(uint16_t mod_vk, uint16_t vk) {
    INPUT ins[4]{};
    ins[0].type = INPUT_KEYBOARD; ins[0].ki.wVk = mod_vk;
    ins[1].type = INPUT_KEYBOARD; ins[1].ki.wVk = vk;
    ins[2].type = INPUT_KEYBOARD; ins[2].ki.wVk = vk; ins[2].ki.dwFlags = KEYEVENTF_KEYUP;
    ins[3].type = INPUT_KEYBOARD; ins[3].ki.wVk = mod_vk; ins[3].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(4, ins, sizeof(INPUT));
}

bool ButtonRemapper::trigger_button(int btn_id, bool is_down, bool is_up, bool is_hwheel) {
    if (btn_id < 0 || btn_id >= kButtonCount) return false;
    const auto b = get_binding(btn_id);
    if (b.type == BindType::Default) return false;

    if (is_down) {
        Logger::info("Remapper", "Trigger btn=" + std::to_string(btn_id) + " -> " + binding_label(btn_id));
    }
    if (b.type == BindType::Key && b.vk != 0) {
        if (is_down) send_key_event(b.vk, true);
        if (is_up || is_hwheel) send_key_event(b.vk, false);
    } else if (b.type == BindType::Macro) {
        if (is_down || is_up) {
            MacroEngine::instance().trigger_macro_slot(static_cast<int>(b.vk), is_down);
        }
    } else if (is_down) {
        if (b.type == BindType::Copy) send_chord(VK_CONTROL, 'C');
        else if (b.type == BindType::Paste) send_chord(VK_CONTROL, 'V');
        else if (b.type == BindType::Cut) send_chord(VK_CONTROL, 'X');
        else if (b.type == BindType::Undo) send_chord(VK_CONTROL, 'Z');
        else if (b.type == BindType::AltTab) send_chord(VK_MENU, VK_TAB);
        else if (b.type == BindType::ShowDesktop) send_chord(VK_LWIN, 'D');
        else if (b.type == BindType::DpiUp && dpi_cb_) dpi_cb_(+100);
        else if (b.type == BindType::DpiDown && dpi_cb_) dpi_cb_(-100);
    }
    return true;
}

long long __stdcall ButtonRemapper::ll_mouse_proc(int nCode, unsigned long long wParam, long long lParam) {
    if (nCode == HC_ACTION) {
        auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        if ((ms->flags & LLMHF_INJECTED) == 0) {
            int btn_id = -1;
            bool is_down = false;
            bool is_up = false;

            if (wParam == WM_LBUTTONDOWN) { btn_id = 0; is_down = true; }
            else if (wParam == WM_LBUTTONUP) { btn_id = 0; is_up = true; }
            else if (wParam == WM_RBUTTONDOWN) { btn_id = 1; is_down = true; }
            else if (wParam == WM_RBUTTONUP) { btn_id = 1; is_up = true; }
            else if (wParam == WM_MBUTTONDOWN) { btn_id = 2; is_down = true; }
            else if (wParam == WM_MBUTTONUP) { btn_id = 2; is_up = true; }
            else if (wParam == WM_XBUTTONDOWN || wParam == WM_XBUTTONUP) {
                WORD xb = HIWORD(ms->mouseData);
                btn_id = (xb == XBUTTON1) ? 9 : 8; // 9=G4 Back, 8=G5 Forward
                is_down = (wParam == WM_XBUTTONDOWN);
                is_up = (wParam == WM_XBUTTONUP);
            } else if (wParam == WM_MOUSEHWHEEL) {
                short delta = static_cast<short>(HIWORD(ms->mouseData));
                btn_id = (delta < 0) ? 3 : 4; // 3=Wheel Left, 4=Wheel Right
                is_down = true;
            }

            if (btn_id == 0) {
                HWND fg = GetForegroundWindow();
                DWORD fg_pid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fg_pid);
                if (fg_pid == GetCurrentProcessId()) {
                    return CallNextHookEx(nullptr, nCode, wParam, lParam);
                }
            }

            if (btn_id >= 0 && instance().trigger_button(btn_id, is_down, is_up, wParam == WM_MOUSEHWHEEL)) {
                return 1; // Block original mouse event
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

// PS/2 Set 1 scancode (0x01..0x58) -> USB HID Keyboard Usage ID
static constexpr uint8_t kScancodeToHid[0x59] = {
    0x00, 0x29, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E, 0x2A, 0x2B,
    0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x28, 0xE0, 0x04, 0x16,
    0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34, 0x35, 0xE1, 0x31, 0x1D, 0x1B, 0x06, 0x19,
    0x05, 0x11, 0x10, 0x36, 0x37, 0x38, 0xE5, 0x55, 0xE2, 0x2C, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E,
    0x3F, 0x40, 0x41, 0x42, 0x43, 0x53, 0x47, 0x5F, 0x60, 0x61, 0x56, 0x5C, 0x5D, 0x5E, 0x57, 0x59,
    0x5A, 0x5B, 0x62, 0x63, 0x00, 0x00, 0x64, 0x44, 0x45
};

uint8_t ButtonRemapper::vk_to_hid(uint16_t vk) {
    if (vk >= VK_F13 && vk <= VK_F24) return static_cast<uint8_t>(0x68 + (vk - VK_F13));
    if (vk == VK_INSERT) return 0x49;
    if (vk == VK_HOME) return 0x4A;
    if (vk == VK_PRIOR) return 0x4B;
    if (vk == VK_DELETE) return 0x4C;
    if (vk == VK_END) return 0x4D;
    if (vk == VK_NEXT) return 0x4E;
    if (vk == VK_RIGHT) return 0x4F;
    if (vk == VK_LEFT) return 0x50;
    if (vk == VK_DOWN) return 0x51;
    if (vk == VK_UP) return 0x52;
    if (vk == VK_ESCAPE) return 0x29;
    if (vk == VK_BACK) return 0x2A;
    if (vk == VK_LWIN) return 0xE3;
    if (vk == VK_RCONTROL) return 0xE4;
    if (vk == VK_RSHIFT) return 0xE5;
    if (vk == VK_RMENU) return 0xE6;
    UINT scan = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
    if (scan > 0 && scan < 0x59 && kScancodeToHid[scan] != 0) {
        return kScancodeToHid[scan];
    }
    if (vk >= 'A' && vk <= 'Z') return static_cast<uint8_t>(0x04 + (vk - 'A'));
    if (vk >= '1' && vk <= '9') return static_cast<uint8_t>(0x1E + (vk - '1'));
    if (vk == '0') return 0x27;
    return 0x00;
}

static uint16_t hid_to_vk(uint8_t usage) {
    if (usage >= 0x68 && usage <= 0x73) return static_cast<uint16_t>(VK_F13 + (usage - 0x68));
    if (usage == 0x49) return VK_INSERT;
    if (usage == 0x4A) return VK_HOME;
    if (usage == 0x4B) return VK_PRIOR;
    if (usage == 0x4C) return VK_DELETE;
    if (usage == 0x4D) return VK_END;
    if (usage == 0x4E) return VK_NEXT;
    if (usage == 0x4F) return VK_RIGHT;
    if (usage == 0x50) return VK_LEFT;
    if (usage == 0x51) return VK_DOWN;
    if (usage == 0x52) return VK_UP;
    if (usage == 0x29) return VK_ESCAPE;
    if (usage == 0x2A) return VK_BACK;
    if (usage == 0xE3) return VK_LWIN;
    for (UINT scan = 1; scan < 0x59; ++scan) {
        if (kScancodeToHid[scan] == usage) {
            UINT vk = MapVirtualKeyA(scan, MAPVK_VSC_TO_VK);
            if (vk != 0) return static_cast<uint16_t>(vk);
        }
    }
    return 0;
}

static constexpr std::array<std::array<uint8_t, 4>, 11> kRomDefaults = {{
    { 0x80, 0x01, 0x00, 0x01 }, // 0: LMB (ui id 0)
    { 0x80, 0x01, 0x00, 0x02 }, // 1: RMB (ui id 1)
    { 0x80, 0x01, 0x00, 0x04 }, // 2: MMB (ui id 2)
    { 0x80, 0x01, 0x00, 0x08 }, // 3: G4  (ui id 9)
    { 0x90, 0x07, 0x00, 0x00 }, // 4: SHIFT (ui id 10)
    { 0x80, 0x01, 0x00, 0x10 }, // 5: G5  (ui id 8)
    { 0x90, 0x01, 0x00, 0x00 }, // 6: WL  (ui id 3) - Tilt Left
    { 0x90, 0x02, 0x00, 0x00 }, // 7: WR  (ui id 4) - Tilt Right
    { 0x90, 0x0A, 0x00, 0x00 }, // 8: G9  (ui id 7)
    { 0x90, 0x03, 0x00, 0x00 }, // 9: G8  (ui id 5) - DPI -
    { 0x90, 0x04, 0x00, 0x00 }, // 10: G7 (ui id 6) - DPI +
}};
static constexpr int kSlotToUiId[11] = { 0, 1, 2, 9, 10, 8, 3, 4, 7, 5, 6 };

std::array<std::array<uint8_t, 4>, 11> ButtonRemapper::build_hw_button_table() const {
    std::array<std::array<uint8_t, 4>, 11> tbl = kRomDefaults;
    for (int slot = 0; slot < 11; ++slot) {
        const auto b = get_binding(kSlotToUiId[slot]);
        switch (b.type) {
        case BindType::Default:     break;
        case BindType::Disabled:    tbl[slot] = { 0x80, 0x00, 0x00, 0x00 }; break;
        case BindType::Copy:        tbl[slot] = { 0x80, 0x02, 0x01, vk_to_hid('C') }; break;
        case BindType::Paste:       tbl[slot] = { 0x80, 0x02, 0x01, vk_to_hid('V') }; break;
        case BindType::Cut:         tbl[slot] = { 0x80, 0x02, 0x01, vk_to_hid('X') }; break;
        case BindType::Undo:        tbl[slot] = { 0x80, 0x02, 0x01, vk_to_hid('Z') }; break;
        case BindType::AltTab:      tbl[slot] = { 0x80, 0x02, 0x04, 0x2B }; break;
        case BindType::ShowDesktop: tbl[slot] = { 0x80, 0x02, 0x08, vk_to_hid('D') }; break;
        case BindType::DpiUp:       tbl[slot] = { 0x90, 0x04, 0x00, 0x00 }; break;
        case BindType::DpiDown:     tbl[slot] = { 0x90, 0x03, 0x00, 0x00 }; break;
        case BindType::Macro:       tbl[slot] = { 0x00, static_cast<uint8_t>(0x06 + (b.vk % 10)), 0x00, 0x00 }; break; // Native 0x8100 macro sector 0x0006..0x000F
        case BindType::Key: {
            uint16_t cons = 0;
            if (b.vk == VK_MEDIA_PLAY_PAUSE) cons = 0x00CD;
            else if (b.vk == VK_MEDIA_NEXT_TRACK) cons = 0x00B5;
            else if (b.vk == VK_MEDIA_PREV_TRACK) cons = 0x00B6;
            else if (b.vk == VK_MEDIA_STOP) cons = 0x00B7;
            else if (b.vk == VK_VOLUME_UP) cons = 0x00E9;
            else if (b.vk == VK_VOLUME_DOWN) cons = 0x00EA;
            else if (b.vk == VK_VOLUME_MUTE) cons = 0x00E2;
            else if (b.vk == VK_BROWSER_BACK) cons = 0x0224;
            else if (b.vk == VK_BROWSER_FORWARD) cons = 0x0225;
            if (cons != 0) {
                tbl[slot] = { 0x80, 0x03, static_cast<uint8_t>((cons >> 8) & 0xFF), static_cast<uint8_t>(cons & 0xFF) };
            } else {
                uint8_t mod_mask = 0;
                if (b.vk == VK_LCONTROL || b.vk == VK_CONTROL) mod_mask = 0x01;
                else if (b.vk == VK_LSHIFT || b.vk == VK_SHIFT) mod_mask = 0x02;
                else if (b.vk == VK_LMENU || b.vk == VK_MENU) mod_mask = 0x04;
                else if (b.vk == VK_LWIN) mod_mask = 0x08;
                else if (b.vk == VK_RCONTROL) mod_mask = 0x10;
                else if (b.vk == VK_RSHIFT) mod_mask = 0x20;
                else if (b.vk == VK_RMENU) mod_mask = 0x40;
                if (mod_mask != 0) {
                    tbl[slot] = { 0x80, 0x02, mod_mask, 0x00 };
                } else {
                    uint8_t usage = vk_to_hid(b.vk);
                    if (usage != 0) tbl[slot] = { 0x80, 0x02, 0x00, usage };
                }
            }
            break;
        }
        }
    }
    return tbl;
}

void ButtonRemapper::sync_from_hw_table(const std::array<std::array<uint8_t, 4>, 11>& hw_buttons) {
    for (int slot = 0; slot < 11; ++slot) {
        int ui_id = kSlotToUiId[slot];
        const auto& e = hw_buttons[slot];
        if (e == kRomDefaults[slot]) {
            bindings_[ui_id] = { BindType::Default, 0 };
        } else if (e[0] == 0x80 && e[1] == 0x00) {
            bindings_[ui_id] = { BindType::Disabled, 0 };
        } else if (e[0] == 0x90 && e[1] == 0x04) {
            bindings_[ui_id] = { BindType::DpiUp, 0 };
        } else if (e[0] == 0x90 && e[1] == 0x03) {
            bindings_[ui_id] = { BindType::DpiDown, 0 };
        } else if (e[0] == 0x00 && e[1] >= 0x06 && e[1] <= 0x0F) {
            bindings_[ui_id] = { BindType::Macro, static_cast<uint16_t>(e[1] - 0x06) };
        } else if (e[0] == 0x80 && e[1] == 0x03) {
            uint16_t cons = static_cast<uint16_t>((e[2] << 8) | e[3]);
            uint16_t vk = 0;
            if (cons == 0x00CD) vk = VK_MEDIA_PLAY_PAUSE;
            else if (cons == 0x00B5) vk = VK_MEDIA_NEXT_TRACK;
            else if (cons == 0x00B6) vk = VK_MEDIA_PREV_TRACK;
            else if (cons == 0x00B7) vk = VK_MEDIA_STOP;
            else if (cons == 0x00E9) vk = VK_VOLUME_UP;
            else if (cons == 0x00EA) vk = VK_VOLUME_DOWN;
            else if (cons == 0x00E2) vk = VK_VOLUME_MUTE;
            else if (cons == 0x0224) vk = VK_BROWSER_BACK;
            else if (cons == 0x0225) vk = VK_BROWSER_FORWARD;
            bindings_[ui_id] = { BindType::Key, vk };
        } else if (e[0] == 0x80 && e[1] == 0x02) {
            if (e[2] == 0x01 && e[3] == vk_to_hid('C')) bindings_[ui_id] = { BindType::Copy, 0 };
            else if (e[2] == 0x01 && e[3] == vk_to_hid('V')) bindings_[ui_id] = { BindType::Paste, 0 };
            else if (e[2] == 0x01 && e[3] == vk_to_hid('X')) bindings_[ui_id] = { BindType::Cut, 0 };
            else if (e[2] == 0x01 && e[3] == vk_to_hid('Z')) bindings_[ui_id] = { BindType::Undo, 0 };
            else if (e[2] == 0x04 && e[3] == 0x2B) bindings_[ui_id] = { BindType::AltTab, 0 };
            else if (e[2] == 0x08 && e[3] == vk_to_hid('D')) bindings_[ui_id] = { BindType::ShowDesktop, 0 };
            else if (e[2] == 0x00 && e[3] >= 0x68 && e[3] <= 0x71) bindings_[ui_id] = { BindType::Macro, static_cast<uint16_t>(e[3] - 0x68) };
            else if (e[2] != 0 && e[3] == 0x00) {
                uint16_t mvk = 0;
                if (e[2] & 0x01) mvk = VK_LCONTROL;
                else if (e[2] & 0x02) mvk = VK_LSHIFT;
                else if (e[2] & 0x04) mvk = VK_LMENU;
                else if (e[2] & 0x08) mvk = VK_LWIN;
                else if (e[2] & 0x10) mvk = VK_RCONTROL;
                else if (e[2] & 0x20) mvk = VK_RSHIFT;
                else if (e[2] & 0x40) mvk = VK_RMENU;
                bindings_[ui_id] = { BindType::Key, mvk };
            } else bindings_[ui_id] = { BindType::Key, hid_to_vk(e[3]) };
        }
    }
}

int ButtonRemapper::ui_id_to_hw_slot(int ui_id) {
    for (int slot = 0; slot < 11; ++slot) {
        if (kSlotToUiId[slot] == ui_id) return slot;
    }
    return -1;
}

std::array<uint8_t, 4> ButtonRemapper::encode_single_button(int ui_id) const {
    auto tbl = build_hw_button_table();
    int slot = ui_id_to_hw_slot(ui_id);
    if (slot >= 0 && slot < 11) return tbl[slot];
    return { 0x80, 0x00, 0x00, 0x00 };
}

} // namespace om
