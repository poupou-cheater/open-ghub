#include "platform/win_hid.hpp"
#include "utils/logger.hpp"

#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>
#include <vector>
#include <cstring>

namespace om {

WinHidDevice::~WinHidDevice() {
    close();
}

std::vector<HidDeviceInfo> WinHidDevice::enumerate_logitech() {
    std::vector<HidDeviceInfo> result;
    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    HDEVINFO dev_info = SetupDiGetClassDevsA(
        &hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (dev_info == INVALID_HANDLE_VALUE) {
        Logger::error("WinHid", "SetupDiGetClassDevsA failed");
        return result;
    }

    SP_DEVICE_INTERFACE_DATA if_data{};
    if_data.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(dev_info, nullptr, &hid_guid, idx, &if_data); ++idx) {
        DWORD req_size = 0;
        SetupDiGetDeviceInterfaceDetailA(dev_info, &if_data, nullptr, 0, &req_size, nullptr);
        if (req_size == 0) continue;

        std::vector<uint8_t> buf(req_size);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_A*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);

        if (!SetupDiGetDeviceInterfaceDetailA(dev_info, &if_data, detail, req_size, nullptr, nullptr)) {
            continue;
        }

        HANDLE h = CreateFileA(
            detail->DevicePath,
            0,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr);

        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(HIDD_ATTRIBUTES);
        if (HidD_GetAttributes(h, &attrs) && attrs.VendorID == 0x046D) {
            HidDeviceInfo info;
            info.path = detail->DevicePath;
            info.vendor_id = attrs.VendorID;
            info.product_id = attrs.ProductID;

            PHIDP_PREPARSED_DATA preparsed = nullptr;
            if (HidD_GetPreparsedData(h, &preparsed)) {
                HIDP_CAPS caps{};
                if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                    info.usage_page = caps.UsagePage;
                    info.usage = caps.Usage;
                }
                HidD_FreePreparsedData(preparsed);
            }

            wchar_t wname[128]{};
            if (HidD_GetProductString(h, wname, sizeof(wname))) {
                int len = WideCharToMultiByte(CP_UTF8, 0, wname, -1, nullptr, 0, nullptr, nullptr);
                if (len > 1) {
                    info.product_name.resize(len - 1);
                    WideCharToMultiByte(CP_UTF8, 0, wname, -1, info.product_name.data(), len, nullptr, nullptr);
                }
            }
            result.push_back(std::move(info));
        }
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(dev_info);
    return result;
}

bool WinHidDevice::open(const std::string& path) {
    close();
    handle_ = CreateFileA(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);

    if (handle_ == INVALID_HANDLE_VALUE) {
        return false;
    }
    path_ = path;
    return true;
}

void WinHidDevice::close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    path_.clear();
}

bool WinHidDevice::write_report(const uint8_t* data, size_t len) {
    last_error_ = 0;
    if (!is_open()) {
        last_error_ = ERROR_INVALID_HANDLE;
        return false;
    }

    OVERLAPPED ov{};
    ov.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) {
        last_error_ = GetLastError();
        return false;
    }

    DWORD written = 0;
    BOOL ok = WriteFile(handle_, data, static_cast<DWORD>(len), &written, &ov);
    if (!ok) {
        DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            DWORD wait = WaitForSingleObject(ov.hEvent, 500);
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(handle_, &ov, &written, FALSE);
                if (!ok) {
                    last_error_ = GetLastError();
                }
            } else {
                last_error_ = ERROR_TIMEOUT;
                CancelIoEx(handle_, &ov);
                WaitForSingleObject(ov.hEvent, 100);
                ok = FALSE;
            }
        } else {
            last_error_ = err;
        }
    }
    CloseHandle(ov.hEvent);
    if (ok && written != len && last_error_ == 0) {
        last_error_ = ERROR_WRITE_FAULT;
    }
    return ok && written == len;
}

bool WinHidDevice::read_report(uint8_t* buf, size_t buf_len, size_t& out_len, uint32_t timeout_ms) {
    out_len = 0;
    last_error_ = 0;
    if (!is_open()) {
        last_error_ = ERROR_INVALID_HANDLE;
        return false;
    }

    OVERLAPPED ov{};
    ov.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) {
        last_error_ = GetLastError();
        return false;
    }

    DWORD read_bytes = 0;
    BOOL ok = ReadFile(handle_, buf, static_cast<DWORD>(buf_len), &read_bytes, &ov);
    if (!ok) {
        DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            DWORD wait = WaitForSingleObject(ov.hEvent, timeout_ms);
            if (wait == WAIT_OBJECT_0) {
                ok = GetOverlappedResult(handle_, &ov, &read_bytes, FALSE);
                if (!ok) {
                    last_error_ = GetLastError();
                }
            } else {
                last_error_ = ERROR_TIMEOUT;
                CancelIoEx(handle_, &ov);
                WaitForSingleObject(ov.hEvent, 100);
                ok = FALSE;
            }
        } else {
            last_error_ = err;
        }
    }
    CloseHandle(ov.hEvent);
    if (ok && read_bytes > 0) {
        out_len = read_bytes;
        return true;
    }
    return false;
}

} // namespace om
