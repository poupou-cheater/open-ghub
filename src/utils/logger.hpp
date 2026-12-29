#pragma once
#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace om {

enum class LogLevel { Info, Warn, Error, Debug };

class Logger {
public:
    static void set_hid_raw_enabled(bool enabled) {
        hid_raw_enabled_.store(enabled, std::memory_order_relaxed);
    }
    static bool is_hid_raw_enabled() {
        return hid_raw_enabled_.load(std::memory_order_relaxed);
    }

    static void log(LogLevel lvl, const char* tag, const std::string& msg) {
        std::lock_guard<std::mutex> lock(mutex_());
        const char* prefix = "[INFO]";
        if (lvl == LogLevel::Warn) prefix = "[WARN]";
        else if (lvl == LogLevel::Error) prefix = "[ERR ]";
        else if (lvl == LogLevel::Debug) prefix = "[DBG ]";

        std::string line = std::string(prefix) + " [" + tag + "] " + msg;
        std::fprintf(stderr, "%s\n", line.c_str());
        if (lvl == LogLevel::Warn || lvl == LogLevel::Error) {
            std::fflush(stderr);
        }

        auto& buf = buffer_();
        buf.push_back(std::move(line));
        if (buf.size() > 500) {
            buf.pop_front();
        }
    }

    static void hid_hex(const char* dir, const uint8_t* data, size_t len) {
        if (!hid_raw_enabled_.load(std::memory_order_relaxed)) return;
        std::string hex;
        hex.reserve(len * 3 + 16);
        char tmp[8]{};
        std::snprintf(tmp, sizeof(tmp), "%s [%zu]: ", dir, len);
        hex += tmp;
        for (size_t i = 0; i < len; ++i) {
            std::snprintf(tmp, sizeof(tmp), "%02x ", data[i]);
            hex += tmp;
        }
        log(LogLevel::Debug, "HID_RAW", hex);
    }

    static std::vector<std::string> recent_lines() {
        std::lock_guard<std::mutex> lock(mutex_());
        return { buffer_().begin(), buffer_().end() };
    }

    static void clear() {
        std::lock_guard<std::mutex> lock(mutex_());
        buffer_().clear();
    }

    static void info(const char* tag, const std::string& msg) { log(LogLevel::Info, tag, msg); }
    static void warn(const char* tag, const std::string& msg) { log(LogLevel::Warn, tag, msg); }
    static void error(const char* tag, const std::string& msg) { log(LogLevel::Error, tag, msg); }
    static void debug(const char* tag, const std::string& msg) { log(LogLevel::Debug, tag, msg); }

private:
    static inline std::atomic<bool> hid_raw_enabled_{ false };
    static std::mutex& mutex_() {
        static std::mutex mtx;
        return mtx;
    }
    static std::deque<std::string>& buffer_() {
        static std::deque<std::string> buf;
        return buf;
    }
};

} // namespace om
