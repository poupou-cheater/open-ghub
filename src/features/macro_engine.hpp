#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace om {

enum class MacroStepType { KeyDown, KeyUp, DelayMs };

struct MacroStep {
    MacroStepType type = MacroStepType::KeyDown;
    uint16_t vk = 0;
    uint32_t delay_ms = 0;
};

struct MacroEvent {
    enum class Kind { KeyDown = 0, KeyUp = 1, Delay = 2 };
    Kind kind = Kind::KeyDown;
    uint16_t vk = 0;
    int delay_ms = 20;
};

struct MacroDef {
    std::string name = "Macro 1";
    int type = 0; // 0 = No Repeat, 1 = Repeat While Holding, 2 = Toggle, 3 = Sequence
    bool advanced_delay = false; // Show Key Down / Key Up
    bool use_standard_delay = true;
    int standard_delay_ms = 50;
    std::vector<MacroEvent> events;
};

class MacroEngine {
public:
    static constexpr int kMaxMacros = 10;

    static MacroEngine& instance();

    void install_hook();
    void uninstall_hook();

    void load(const std::string& path = "macros.ini");
    void save(const std::string& path = "macros.ini") const;

    std::vector<MacroDef>& macros() { return macros_; }
    const std::vector<MacroDef>& macros() const { return macros_; }
    void sync_snapshot();

    // Live keyboard recording
    void start_recording(int macro_idx);
    void stop_recording();
    bool is_recording() const { return recording_.load(); }
    std::vector<MacroEvent> take_recorded_events();
    void test_macro(int slot);
    void trigger_macro_slot(int slot, bool is_down) { trigger_slot(slot, is_down); }
    bool is_hook_installed() const { return hook_ != nullptr; }
    std::string last_trigger_status() const;

    static void play(const std::vector<MacroStep>& steps);
    static std::vector<uint8_t> compile_onboard_bytecode(const MacroDef& m);

private:
    MacroEngine() = default;
    ~MacroEngine();

    static long long __stdcall ll_keyboard_proc(int nCode, unsigned long long wParam, long long lParam);
    void worker_loop();
    void trigger_slot(int slot, bool is_down);

    std::vector<MacroDef> macros_;
    std::vector<MacroDef> snapshot_;
    mutable std::mutex mtx_;

    void* hook_ = nullptr;
    std::thread worker_;
    std::mutex work_mtx_;
    std::condition_variable work_cv_;
    bool quit_worker_ = false;
    std::atomic<int> active_slot_{ -1 };
    std::atomic<int> active_type_{ 0 };
    std::atomic<uint64_t> run_gen_{ 0 };
    bool key_held_[kMaxMacros]{};

    std::atomic<bool> recording_{ false };
    bool rec_has_first_key_ = false;
    int record_target_idx_ = -1;
    uint64_t last_rec_tick_ = 0;
    std::vector<MacroEvent> recorded_;
    std::string last_status_ = "En attente (appuyez sur un bouton assigne)";
};

} // namespace om
