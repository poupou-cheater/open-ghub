#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <windows.h>

namespace om {

struct HidDeviceInfo {
    std::string path;
    uint16_t vendor_id = 0;
    uint16_t product_id = 0;
    uint16_t usage_page = 0;
    uint16_t usage = 0;
    std::string product_name;
};

class WinHidDevice {
public:
    WinHidDevice() = default;
    ~WinHidDevice();

    WinHidDevice(const WinHidDevice&) = delete;
    WinHidDevice& operator=(const WinHidDevice&) = delete;

    static std::vector<HidDeviceInfo> enumerate_logitech();

    bool open(const std::string& path);
    void close();
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }

    bool write_report(const uint8_t* data, size_t len);
    bool read_report(uint8_t* buf, size_t buf_len, size_t& out_len, uint32_t timeout_ms = 500);
    DWORD last_error() const { return last_error_; }

    const std::string& path() const { return path_; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::string path_;
    DWORD last_error_ = 0;
};

} // namespace om
