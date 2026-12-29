#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace om {

enum class BindType : int {
    Default = 0,
    Disabled = 1,
    Key = 2,
    Copy = 3,
    Paste = 4,
    DpiUp = 5,
    DpiDown = 6,
    Cut = 7,
    Undo = 8,
    AltTab = 9,
    ShowDesktop = 10,
    Macro = 11
};

struct ButtonBinding {
    BindType type = BindType::Default;
    uint16_t vk = 0;
};

class ButtonRemapper {
public:
    static constexpr int kButtonCount = 11;

    static ButtonRemapper& instance();

    void install_hook(std::function<void(int)> dpi_step_cb);
    void uninstall_hook();

    ButtonBinding get_binding(int btn_id) const;
    void set_binding(int btn_id, const ButtonBinding& b);
    std::string binding_label(int btn_id) const;
    std::string short_binding_label(int btn_id) const;
    static std::string vk_name(uint16_t vk);
    bool trigger_button(int btn_id, bool is_down, bool is_up, bool is_hwheel = false);
    std::array<std::array<uint8_t, 4>, 11> build_hw_button_table() const;
    std::array<uint8_t, 4> encode_single_button(int ui_id) const;
    static int ui_id_to_hw_slot(int ui_id);
    void sync_from_hw_table(const std::array<std::array<uint8_t, 4>, 11>& hw_buttons);
    static uint8_t vk_to_hid(uint16_t vk);

    void load(const std::string& path);
    void save(const std::string& path) const;

private:
    ButtonRemapper() = default;
    static long long __stdcall ll_mouse_proc(int nCode, unsigned long long wParam, long long lParam);

    ButtonBinding bindings_[kButtonCount]{};
    std::function<void(int)> dpi_cb_;
    void* hook_ = nullptr;
};

} // namespace om
