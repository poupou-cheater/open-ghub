#include "ui/vulkan_gui.hpp"
#include "ui/ui_widgets.hpp"
#include "features/macro_engine.hpp"
#include "features/button_remapper.hpp"
#include "utils/logger.hpp"

#define STB_IMAGE_IMPLEMENTATION
#include "utils/stb_image.h"

#include <volk.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_vulkan.h>
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace om {

static ImGui_ImplVulkanH_Window g_MainWindowData;
static VkInstance g_Instance = VK_NULL_HANDLE;
static VkPhysicalDevice g_PhysicalDevice = VK_NULL_HANDLE;
static VkDevice g_Device = VK_NULL_HANDLE;
static uint32_t g_QueueFamily = static_cast<uint32_t>(-1);
static VkQueue g_Queue = VK_NULL_HANDLE;
static VkDescriptorPool g_DescriptorPool = VK_NULL_HANDLE;
static bool g_SwapChainRebuild = false;
static int g_MinImageCount = 2;

struct PollingRateMeter {
    enum class State { Idle, Warmup, Measuring, Done };
    static constexpr size_t kCap = 4096;
    static constexpr int kHist = 80;
    static constexpr double kWarmupSec = 2.0;
    static constexpr double kMeasureSec = 8.0;

    LARGE_INTEGER freq{};
    State state = State::Idle;
    uint64_t test_start_ts = 0;
    uint64_t first_meas_ts = 0;
    uint64_t last_meas_ts = 0;
    uint64_t total_events = 0;

    uint64_t ts[kCap]{};
    size_t head = 0;
    size_t count = 0;
    float current_hz = 0.0f;
    float peak_hz = 0.0f;
    float avg_hz = 0.0f;
    float history[kHist]{};
    uint64_t last_ui_ts = 0;
    double elapsed_sec = 0.0;

    void init() {
        if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    }
    bool is_measuring() const { return state == State::Measuring; }
    bool is_running() const { return state == State::Warmup || state == State::Measuring; }

    void reset() {
        state = State::Idle;
        test_start_ts = 0;
        first_meas_ts = 0;
        last_meas_ts = 0;
        total_events = 0;
        count = 0;
        head = 0;
        current_hz = 0.0f;
        peak_hz = 0.0f;
        avg_hz = 0.0f;
        last_ui_ts = 0;
        elapsed_sec = 0.0;
        for (int i = 0; i < kHist; ++i) history[i] = 0.0f;
    }

    void start() {
        init();
        reset();
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        test_start_ts = static_cast<uint64_t>(now.QuadPart);
        state = State::Warmup;
    }

    void stop() {
        if (state == State::Measuring && total_events >= 2 && last_meas_ts > first_meas_ts) {
            double span_s = static_cast<double>(last_meas_ts - first_meas_ts) / static_cast<double>(freq.QuadPart);
            avg_hz = static_cast<float>((total_events - 1) / span_s);
            state = State::Done;
        } else {
            state = State::Idle;
        }
    }

    void on_mouse_move() {
        if (state != State::Measuring) return;
        init();
        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        uint64_t t = static_cast<uint64_t>(now.QuadPart);
        if (total_events == 0) first_meas_ts = t;
        last_meas_ts = t;
        ++total_events;
        ts[head] = t;
        head = (head + 1) % kCap;
        if (count < kCap) ++count;
    }

    void update() {
        if (!is_running()) return;
        init();
        LARGE_INTEGER now_li{};
        QueryPerformanceCounter(&now_li);
        const uint64_t now = static_cast<uint64_t>(now_li.QuadPart);
        elapsed_sec = static_cast<double>(now - test_start_ts) / static_cast<double>(freq.QuadPart);

        if (state == State::Warmup) {
            if (elapsed_sec >= kWarmupSec) {
                state = State::Measuring;
                first_meas_ts = 0;
                last_meas_ts = 0;
                total_events = 0;
                count = 0;
                head = 0;
                last_ui_ts = 0;
            }
            return;
        }

        if (elapsed_sec >= (kWarmupSec + kMeasureSec)) {
            if (total_events >= 2 && last_meas_ts > first_meas_ts) {
                double span_s = static_cast<double>(last_meas_ts - first_meas_ts) / static_cast<double>(freq.QuadPart);
                avg_hz = static_cast<float>((total_events - 1) / span_s);
            }
            state = State::Done;
            return;
        }

        const uint64_t step_ticks = static_cast<uint64_t>(freq.QuadPart / 10); // 100ms UI update
        if (last_ui_ts != 0 && (now - last_ui_ts) < step_ticks) return;
        last_ui_ts = now;

        const uint64_t win_ticks = static_cast<uint64_t>(freq.QuadPart / 4); // 250ms window
        size_t in_win = 0;
        uint64_t oldest = 0, newest = 0;
        for (size_t i = 0; i < count; ++i) {
            size_t idx = (head + kCap - 1 - i) % kCap;
            uint64_t t = ts[idx];
            if (now - t > win_ticks) break;
            if (in_win == 0) newest = t;
            oldest = t;
            ++in_win;
        }
        if (in_win >= 10 && newest > oldest) {
            double span_s = static_cast<double>(newest - oldest) / static_cast<double>(freq.QuadPart);
            if (span_s >= 0.15) {
                current_hz = static_cast<float>((in_win - 1) / span_s);
                if (current_hz > peak_hz) peak_hz = current_hz;
            }
        } else {
            current_hz = 0.0f;
        }
        if (total_events >= 2 && last_meas_ts > first_meas_ts) {
            double span_s = static_cast<double>(last_meas_ts - first_meas_ts) / static_cast<double>(freq.QuadPart);
            avg_hz = static_cast<float>((total_events - 1) / span_s);
        }
        for (int i = 0; i < kHist - 1; ++i) history[i] = history[i + 1];
        history[kHist - 1] = current_hz;
    }
};
static PollingRateMeter g_polling_meter;
static bool g_force_quit = false;

static bool is_startup_minimized_enabled() {
    HKEY hkey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, sz = 0;
    bool exists = (RegQueryValueExA(hkey, "OpenGHub", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS && sz > 1);
    RegCloseKey(hkey);
    return exists;
}

static bool set_startup_minimized_enabled(bool enable) {
    HKEY hkey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hkey) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        char exe_path[MAX_PATH]{};
        GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
        std::string val = std::string("\"") + exe_path + "\" --minimized";
        ok = (RegSetValueExA(hkey, "OpenGHub", 0, REG_SZ,
            reinterpret_cast<const BYTE*>(val.c_str()), static_cast<DWORD>(val.size() + 1)) == ERROR_SUCCESS);
    } else {
        LSTATUS st = RegDeleteValueA(hkey, "OpenGHub");
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hkey);
    return ok;
}

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
    case WM_CLOSE:
        if (!g_force_quit) {
            ShowWindow(hWnd, SW_HIDE);
            return 0;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_MINIMIZE) {
            ShowWindow(hWnd, SW_HIDE);
            return 0;
        }
        break;
    case WM_INPUT: {
        if (!g_polling_meter.is_measuring()) break;
        UINT sz = 0;
        GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &sz, sizeof(RAWINPUTHEADER));
        if (sz > 0 && sz <= 128) {
            uint8_t buf[128]{};
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buf, &sz, sizeof(RAWINPUTHEADER)) == sz) {
                auto* raw = reinterpret_cast<RAWINPUT*>(buf);
                if (raw->header.dwType == RIM_TYPEMOUSE &&
                    (raw->data.mouse.lLastX != 0 || raw->data.mouse.lLastY != 0)) {
                    g_polling_meter.on_mouse_move();
                }
            }
        }
        break;
    }
    case WM_SIZE:
        if (g_Device != VK_NULL_HANDLE && wParam != SIZE_MINIMIZED) {
            g_MainWindowData.Width = LOWORD(lParam);
            g_MainWindowData.Height = HIWORD(lParam);
            g_SwapChainRebuild = true;
        }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hWnd, msg, wParam, lParam);
}

static bool init_vulkan(HWND hwnd) {
    if (volkInitialize() != VK_SUCCESS) {
        Logger::error("Vulkan", "volkInitialize failed (vulkan-1.dll missing?)");
        return false;
    }

    const char* extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
    VkApplicationInfo app_info{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app_info.pApplicationName = "Open Mouse";
    app_info.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo inst_info{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    inst_info.pApplicationInfo = &app_info;
    inst_info.enabledExtensionCount = 2;
    inst_info.ppEnabledExtensionNames = extensions;

    if (vkCreateInstance(&inst_info, nullptr, &g_Instance) != VK_SUCCESS) return false;
    volkLoadInstance(g_Instance);

    uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(g_Instance, &gpu_count, nullptr);
    if (gpu_count == 0) return false;
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    vkEnumeratePhysicalDevices(g_Instance, &gpu_count, gpus.data());
    g_PhysicalDevice = gpus[0];

    uint32_t q_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_PhysicalDevice, &q_count, nullptr);
    std::vector<VkQueueFamilyProperties> qprops(q_count);
    vkGetPhysicalDeviceQueueFamilyProperties(g_PhysicalDevice, &q_count, qprops.data());
    for (uint32_t i = 0; i < q_count; ++i) {
        if (qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            g_QueueFamily = i;
            break;
        }
    }
    if (g_QueueFamily == static_cast<uint32_t>(-1)) return false;

    const float prio = 1.0f;
    VkDeviceQueueCreateInfo q_info{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    q_info.queueFamilyIndex = g_QueueFamily;
    q_info.queueCount = 1;
    q_info.pQueuePriorities = &prio;

    const char* dev_exts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dev_info{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dev_info.queueCreateInfoCount = 1;
    dev_info.pQueueCreateInfos = &q_info;
    dev_info.enabledExtensionCount = 1;
    dev_info.ppEnabledExtensionNames = dev_exts;

    if (vkCreateDevice(g_PhysicalDevice, &dev_info, nullptr, &g_Device) != VK_SUCCESS) return false;
    volkLoadDevice(g_Device);
    vkGetDeviceQueue(g_Device, g_QueueFamily, 0, &g_Queue);

    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 100 }
    };
    VkDescriptorPoolCreateInfo pool_info{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 100;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = pool_sizes;
    if (vkCreateDescriptorPool(g_Device, &pool_info, nullptr, &g_DescriptorPool) != VK_SUCCESS) return false;

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkWin32SurfaceCreateInfoKHR surf_info{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    surf_info.hinstance = GetModuleHandleA(nullptr);
    surf_info.hwnd = hwnd;
    if (vkCreateWin32SurfaceKHR(g_Instance, &surf_info, nullptr, &surface) != VK_SUCCESS) return false;

    g_MainWindowData.Surface = surface;
    const VkFormat formats[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    g_MainWindowData.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
        g_PhysicalDevice, surface, formats, 2, VK_COLORSPACE_SRGB_NONLINEAR_KHR);
    VkPresentModeKHR present_modes[] = { VK_PRESENT_MODE_FIFO_KHR };
    g_MainWindowData.PresentMode = ImGui_ImplVulkanH_SelectPresentMode(
        g_PhysicalDevice, surface, present_modes, 1);

    RECT rc{};
    GetClientRect(hwnd, &rc);
    ImGui_ImplVulkanH_CreateOrResizeWindow(
        g_Instance, g_PhysicalDevice, g_Device, &g_MainWindowData,
        g_QueueFamily, nullptr, rc.right - rc.left, rc.bottom - rc.top, g_MinImageCount);

    return true;
}

static void frame_render(ImDrawData* draw_data) {
    VkSemaphore image_acquired = g_MainWindowData.FrameSemaphores[g_MainWindowData.SemaphoreIndex].ImageAcquiredSemaphore;
    VkSemaphore render_complete = g_MainWindowData.FrameSemaphores[g_MainWindowData.SemaphoreIndex].RenderCompleteSemaphore;
    VkResult err = vkAcquireNextImageKHR(g_Device, g_MainWindowData.Swapchain, UINT64_MAX, image_acquired, VK_NULL_HANDLE, &g_MainWindowData.FrameIndex);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) {
        g_SwapChainRebuild = true;
        return;
    }

    ImGui_ImplVulkanH_Frame* fd = &g_MainWindowData.Frames[g_MainWindowData.FrameIndex];
    vkWaitForFences(g_Device, 1, &fd->Fence, VK_TRUE, UINT64_MAX);
    vkResetFences(g_Device, 1, &fd->Fence);
    vkResetCommandPool(g_Device, fd->CommandPool, 0);

    VkCommandBufferBeginInfo begin_info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(fd->CommandBuffer, &begin_info);

    VkRenderPassBeginInfo rp_info{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rp_info.renderPass = g_MainWindowData.RenderPass;
    rp_info.framebuffer = fd->Framebuffer;
    rp_info.renderArea.extent.width = g_MainWindowData.Width;
    rp_info.renderArea.extent.height = g_MainWindowData.Height;
    VkClearValue clear_val = { {{ 0.047f, 0.047f, 0.047f, 1.0f }} };
    rp_info.clearValueCount = 1;
    rp_info.pClearValues = &clear_val;
    vkCmdBeginRenderPass(fd->CommandBuffer, &rp_info, VK_SUBPASS_CONTENTS_INLINE);
    ImGui_ImplVulkan_RenderDrawData(draw_data, fd->CommandBuffer);
    vkCmdEndRenderPass(fd->CommandBuffer);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &image_acquired;
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &fd->CommandBuffer;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &render_complete;
    vkEndCommandBuffer(fd->CommandBuffer);
    vkQueueSubmit(g_Queue, 1, &submit, fd->Fence);

    VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &render_complete;
    present.swapchainCount = 1;
    present.pSwapchains = &g_MainWindowData.Swapchain;
    present.pImageIndices = &g_MainWindowData.FrameIndex;
    err = vkQueuePresentKHR(g_Queue, &present);
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) g_SwapChainRebuild = true;
    g_MainWindowData.SemaphoreIndex = (g_MainWindowData.SemaphoreIndex + 1) % g_MainWindowData.SemaphoreCount;
}

struct MouseHotspot {
    int id;
    const char* short_name;
    const char* name;
    float nx; // button dot on mouse
    float ny;
    float lx; // callout pill label position (non-overlapping!)
    float ly;
    int view; // 0 = top, 1 = side
};

static const MouseHotspot kG502XHotspots[] = {
    { 0,  "LMB",   "Clic Gauche (1)",    0.40f,  0.17f,  0.12f, 0.14f, 0 },
    { 5,  "G8",    "G8 (DPI +)",         0.24f,  0.22f,  0.12f, 0.27f, 0 },
    { 6,  "G7",    "G7 (DPI -)",         0.22f,  0.31f,  0.12f, 0.40f, 0 },
    { 3,  "WL",    "Molette Gauche",     0.47f,  0.27f,  0.12f, 0.53f, 0 },
    { 1,  "RMB",   "Clic Droit (2)",     0.74f,  0.19f,  0.88f, 0.14f, 0 },
    { 2,  "MMB",   "Molette Clic (3)",   0.565f, 0.25f,  0.88f, 0.27f, 0 },
    { 4,  "WR",    "Molette Droite",     0.655f, 0.29f,  0.88f, 0.40f, 0 },
    { 7,  "G9",    "G9 (Profil)",        0.565f, 0.46f,  0.88f, 0.53f, 0 },
    { 8,  "G5",    "G5 (Suivant)",       0.49f,  0.46f,  0.22f, 0.16f, 1 },
    { 9,  "G4",    "G4 (Precedent)",     0.62f,  0.44f,  0.78f, 0.16f, 1 },
    { 10, "SHIFT", "DPI Shift (Sniper)", 0.39f,  0.69f,  0.22f, 0.82f, 1 },
};

static const MouseHotspot* find_hotspot(int id) {
    for (const auto& hs : kG502XHotspots) {
        if (hs.id == id) return &hs;
    }
    return &kG502XHotspots[0];
}

struct VulkanTex {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSet ds = VK_NULL_HANDLE;
    int width = 0;
    int height = 0;
};

static uint32_t find_mem_type(uint32_t type_filter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mem_props{};
    vkGetPhysicalDeviceMemoryProperties(g_PhysicalDevice, &mem_props);
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((type_filter & (1u << i)) && (mem_props.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return 0;
}

static VulkanTex load_vulkan_texture(const char* path) {
    VulkanTex tex{};
    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(path, &w, &h, &ch, 4);
    if (!pixels) {
        Logger::warn("Vulkan", std::string("Failed to load image: ") + path);
        return tex;
    }
    tex.width = w;
    tex.height = h;
    VkDeviceSize size = static_cast<VkDeviceSize>(w) * h * 4;

    VkBuffer staging_buf = VK_NULL_HANDLE;
    VkDeviceMemory staging_mem = VK_NULL_HANDLE;
    VkBufferCreateInfo b_info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    b_info.size = size;
    b_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    b_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateBuffer(g_Device, &b_info, nullptr, &staging_buf);

    VkMemoryRequirements mem_req{};
    vkGetBufferMemoryRequirements(g_Device, staging_buf, &mem_req);
    VkMemoryAllocateInfo a_info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    a_info.allocationSize = mem_req.size;
    a_info.memoryTypeIndex = find_mem_type(mem_req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkAllocateMemory(g_Device, &a_info, nullptr, &staging_mem);
    vkBindBufferMemory(g_Device, staging_buf, staging_mem, 0);

    void* mapped = nullptr;
    vkMapMemory(g_Device, staging_mem, 0, size, 0, &mapped);
    std::memcpy(mapped, pixels, size);
    vkUnmapMemory(g_Device, staging_mem);
    stbi_image_free(pixels);

    VkImageCreateInfo img_info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    img_info.imageType = VK_IMAGE_TYPE_2D;
    img_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    img_info.extent = { static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1 };
    img_info.mipLevels = 1;
    img_info.arrayLayers = 1;
    img_info.samples = VK_SAMPLE_COUNT_1_BIT;
    img_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    img_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    img_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    vkCreateImage(g_Device, &img_info, nullptr, &tex.image);

    vkGetImageMemoryRequirements(g_Device, tex.image, &mem_req);
    a_info.allocationSize = mem_req.size;
    a_info.memoryTypeIndex = find_mem_type(mem_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(g_Device, &a_info, nullptr, &tex.memory);
    vkBindImageMemory(g_Device, tex.image, tex.memory, 0);

    VkCommandPool cmd_pool = g_MainWindowData.Frames[0].CommandPool;
    VkCommandBufferAllocateInfo cb_alloc{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    cb_alloc.commandPool = cmd_pool;
    cb_alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cb_alloc.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(g_Device, &cb_alloc, &cmd);

    VkCommandBufferBeginInfo begin_i{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin_i.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &begin_i);

    VkImageMemoryBarrier barrier1{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier1.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier1.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier1.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier1.image = tex.image;
    barrier1.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier1);

    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1 };
    vkCmdCopyBufferToImage(cmd, staging_buf, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier barrier2{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier2.image = tex.image;
    barrier2.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier2);

    vkEndCommandBuffer(cmd);
    VkSubmitInfo sub{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    sub.commandBufferCount = 1;
    sub.pCommandBuffers = &cmd;
    vkQueueSubmit(g_Queue, 1, &sub, VK_NULL_HANDLE);
    vkQueueWaitIdle(g_Queue);
    vkFreeCommandBuffers(g_Device, cmd_pool, 1, &cmd);
    vkDestroyBuffer(g_Device, staging_buf, nullptr);
    vkFreeMemory(g_Device, staging_mem, nullptr);

    VkImageViewCreateInfo iv_info{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv_info.image = tex.image;
    iv_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    iv_info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCreateImageView(g_Device, &iv_info, nullptr, &tex.view);

    VkSamplerCreateInfo samp_info{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samp_info.magFilter = VK_FILTER_LINEAR;
    samp_info.minFilter = VK_FILTER_LINEAR;
    samp_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samp_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(g_Device, &samp_info, nullptr, &tex.sampler);

    tex.ds = ImGui_ImplVulkan_AddTexture(tex.sampler, tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return tex;
}

VulkanGui::VulkanGui(HidppDevice& dev, ProfileManager& pm, OverlayTray& tray, OverlayConfig& ov_cfg)
    : dev_(dev), pm_(pm), tray_(tray), ov_cfg_(ov_cfg) {}

int VulkanGui::run(bool start_minimized) {
    g_force_quit = false;
    int win_w = GetPrivateProfileIntA("GUI", "WinW", 1060, ".\\config.ini");
    int win_h = GetPrivateProfileIntA("GUI", "WinH", 680, ".\\config.ini");
    if (win_w < 720) win_w = 1060;
    if (win_h < 480) win_h = 680;

    WNDCLASSEXA wc{ sizeof(WNDCLASSEXA), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandleA(nullptr), nullptr, nullptr, nullptr, nullptr, "OpenMouseVulkanWnd", nullptr };
    RegisterClassExA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "Open Mouse (C++20 + Vulkan)", WS_OVERLAPPEDWINDOW, 100, 100, win_w, win_h, nullptr, nullptr, wc.hInstance, nullptr);

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));

    BOOL dark_mode = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark_mode, sizeof(dark_mode));
    COLORREF cap_col = RGB(18, 18, 22);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &cap_col, sizeof(cap_col));

    if (!init_vulkan(hwnd)) {
        Logger::error("Vulkan", "Failed to initialize Vulkan GUI");
        return 1;
    }

    if (!start_minimized) {
        ShowWindow(hwnd, SW_SHOWDEFAULT);
        UpdateWindow(hwnd);
    } else {
        ShowWindow(hwnd, SW_HIDE);
    }

    tray_.set_callbacks(
        [hwnd]() {
            ShowWindow(hwnd, SW_SHOW);
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        },
        [hwnd]() {
            g_force_quit = true;
            PostMessageA(hwnd, WM_CLOSE, 0, 0);
        });

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    menu::ui::InitFonts(1.0f);
    menu::ui::ApplyTheme();
    ImGui_ImplWin32_Init(hwnd);

    ImGui_ImplVulkan_LoadFunctions([](const char* name, void*) {
        return vkGetInstanceProcAddr(g_Instance, name);
    });

    ImGui_ImplVulkan_InitInfo init_info{};
    init_info.Instance = g_Instance;
    init_info.PhysicalDevice = g_PhysicalDevice;
    init_info.Device = g_Device;
    init_info.QueueFamily = g_QueueFamily;
    init_info.Queue = g_Queue;
    init_info.DescriptorPool = g_DescriptorPool;
    init_info.RenderPass = g_MainWindowData.RenderPass;
    init_info.MinImageCount = g_MinImageCount;
    init_info.ImageCount = g_MainWindowData.ImageCount;
    init_info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&init_info);

    VulkanTex g502x_tex = load_vulkan_texture("ui/assets/g502x_top.png");
    if (!g502x_tex.ds) g502x_tex = load_vulkan_texture("build/Release/ui/assets/g502x_top.png");
    VulkanTex g502x_side_tex = load_vulkan_texture("ui/assets/g502x_side.png");
    if (!g502x_side_tex.ds) g502x_side_tex = load_vulkan_texture("build/Release/ui/assets/g502x_side.png");

    auto& remapper = ButtonRemapper::instance();
    remapper.load(".\\bindings.ini");

    // Strictly confirmed hardware state
    std::optional<uint16_t> hw_dpi;
    std::optional<uint16_t> hw_hz;
    std::optional<bool> hw_onboard;
    std::optional<uint8_t> hw_profile;
    BatteryStatus bat{};
    std::string dev_name = dev_.get_device_name();
    std::vector<FirmwareEntity> fw_entities = dev_.get_firmware_info();
    HardwareCapabilities caps = dev_.scan_capabilities();
    if (auto hw_tbl = dev_.read_onboard_profile0_buttons()) {
        remapper.sync_from_hw_table(*hw_tbl);
    }
    std::string fw_check_status = "Up to date";

    auto& macro_eng = MacroEngine::instance();
    macro_eng.load(".\\macros.ini");
    macro_eng.install_hook();
    if (!dev_.is_connected() && dev_.is_passthrough_only()) {
        remapper.install_hook(nullptr);
        Logger::info("GUI", "Passthrough mode active: WH_MOUSE_LL software remapper enabled");
    }

    int selected_macro = 0;
    char macro_name_buf[48] = "Macro 1";
    if (!macro_eng.macros().empty()) {
        std::snprintf(macro_name_buf, sizeof(macro_name_buf), "%s", macro_eng.macros()[0].name.c_str());
    }
    int macro_delay_ms = 50;
    int macro_hold_ms = 20;
    int macro_gap_ms = 20;
    bool macro_add_key_capturing = false;
    char macro_test_buf[256] = "";
    std::string macro_bind_msg;

    OnboardDpiConfig dpi_cfg{};
    int dpi_view_mode = GetPrivateProfileIntA("GUI", "DpiViewMode", 0, ".\\config.ini"); // 0 = Slots, 1 = Single
    int active_tab = GetPrivateProfileIntA("GUI", "ActiveTab", 0, ".\\config.ini");
    if (active_tab < 0 || active_tab > 5) active_tab = 0;
    int mouse_view = GetPrivateProfileIntA("GUI", "MouseView", 0, ".\\config.ini");
    if (mouse_view < 0 || mouse_view > 1) mouse_view = 0;

    auto save_gui_state = [&]() {
        WritePrivateProfileStringA("GUI", "DpiViewMode", std::to_string(dpi_view_mode).c_str(), ".\\config.ini");
        WritePrivateProfileStringA("GUI", "ActiveTab", std::to_string(active_tab).c_str(), ".\\config.ini");
        WritePrivateProfileStringA("GUI", "MouseView", std::to_string(mouse_view).c_str(), ".\\config.ini");
    };

    int edit_dpi = 1300;
    auto refresh_hw = [&]() {
        auto b = dev_.get_battery();
        if (b.valid) {
            bat = b;
            tray_.update_battery(bat.percentage, bat.charging, dev_name);
        }
        hw_dpi = dev_.get_dpi();
        if (hw_dpi) edit_dpi = *hw_dpi;
        if (auto stages = dev_.read_onboard_dpi_stages()) {
            dpi_cfg = *stages;
        }
        hw_hz = dev_.get_report_rate_hz();
        hw_onboard = dev_.get_onboard_mode();
        hw_profile = dev_.get_active_onboard_profile();
        Logger::info("GUI", "Hardware refresh: bat=" + (bat.valid ? std::to_string(bat.percentage) + "%" : "N/A") +
            " dpi=" + (hw_dpi ? std::to_string(*hw_dpi) : "N/A") +
            " hz=" + (hw_hz ? std::to_string(*hw_hz) : "N/A"));
    };
    refresh_hw();

    DWORD last_poll = GetTickCount();
    int selected_btn = -1; // -1 = none selected until user clicks a button
    ImVec2 bind_popup_pos{};
    bool open_bind_popup = false;
    bool capturing_key = false;
    float rgb_col[4] = { 0.39f, 0.39f, 1.0f, 1.0f };
    std::string write_status;

    int ov_act_idx = 0; // 0=sound, 1=notify, 2=none
    if (ov_cfg_.low_battery_action == "notify") ov_act_idx = 1;
    else if (ov_cfg_.low_battery_action == "none") ov_act_idx = 2;

    char wav_path_buf[256]{};
    std::snprintf(wav_path_buf, sizeof(wav_path_buf), "%s", ov_cfg_.low_battery_command.c_str());

    char prof_name_buf[64] = "Gaming";
    char prof_exe_buf[128] = "";

    MSG msg{};
    bool done = false;
    while (!done) {
        while (PeekMessageA(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        tray_.pump_messages();
        if (done) break;

        if (GetTickCount() - last_poll > 10000) {
            last_poll = GetTickCount();
            auto new_bat = dev_.get_battery();
            if (new_bat.valid) {
                bat = new_bat;
                tray_.update_battery(bat.percentage, bat.charging, dev_name);
            }
        }

        if (!IsWindowVisible(hwnd)) {
            Sleep(16);
            continue;
        }

        if (g_SwapChainRebuild) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) {
                ImGui_ImplVulkan_SetMinImageCount(g_MinImageCount);
                ImGui_ImplVulkanH_CreateOrResizeWindow(
                    g_Instance, g_PhysicalDevice, g_Device, &g_MainWindowData,
                    g_QueueFamily, nullptr, w, h, g_MinImageCount);
                g_MainWindowData.FrameIndex = 0;
                g_SwapChainRebuild = false;
            }
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        const auto& theme = menu::ui::GetTheme();
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(disp);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::Begin("OpenMouseRoot", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar();

        // Top Navigation Bar
        constexpr float kNavH = 54.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
        if (ImGui::BeginChild("TopNav", ImVec2(disp.x, kNavH), false, ImGuiWindowFlags_NoScrollbar)) {
            ImGui::SetCursorPos(ImVec2(14.0f, 10.0f));
            const char* tab_labels[] = { "souris", "macros", "settings", "tray & son", "profils", "debug" };
            for (int i = 0; i < 6; ++i) {
                if (i > 0) ImGui::SameLine(0.0f, 8.0f);
                char tid[32]{};
                std::snprintf(tid, sizeof(tid), "##nav_%d", i);
                if (menu::ui::NavTabButton(tid, tab_labels[i], active_tab == i, 32.0f)) {
                    active_tab = i;
                    save_gui_state();
                }
            }

            // Right status telemetry (strictly real readback)
            char status_buf[160]{};
            std::snprintf(status_buf, sizeof(status_buf), "%s  |  Bat: %s  |  DPI: %s  |  %s",
                dev_name.c_str(),
                bat.valid ? (std::to_string(bat.percentage) + "%" + (bat.charging ? "+" : "")).c_str() : "N/A",
                hw_dpi ? std::to_string(*hw_dpi).c_str() : "N/A",
                hw_hz ? (std::to_string(*hw_hz) + " Hz").c_str() : "N/A");
            const ImVec2 ssz = ImGui::CalcTextSize(status_buf);
            ImGui::SetCursorPos(ImVec2((std::max)(460.0f, disp.x - ssz.x - 16.0f), 18.0f));
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "%s", status_buf);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Main Body
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 12.0f));
        if (ImGui::BeginChild("Body", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding)) {
            if (active_tab == 0) {
                // LEFT: Interactive Mouse View (Top / Side)
                const float leftW = 360.0f;
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("MouseViewPanel", ImVec2(leftW, 0), true)) {
                    if (menu::ui::StyledButton("##view_top", "Vue Haut", ImVec2((leftW - 32.0f) * 0.5f, 30.0f), mouse_view == 0)) {
                        mouse_view = 0;
                        save_gui_state();
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    if (menu::ui::StyledButton("##view_side", "Vue Cote Gauche", ImVec2((leftW - 32.0f) * 0.5f, 30.0f), mouse_view == 1)) {
                        mouse_view = 1;
                        save_gui_state();
                    }
                    menu::ui::SubtleSeparator(6.0f);

                    const ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    const ImVec2 canvas_sz = ImVec2(leftW - 24.0f, ImGui::GetContentRegionAvail().y - 36.0f);
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_sz.x, canvas_pos.y + canvas_sz.y), theme.listBoxBg, 10.0f);
                    dl->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_sz.x, canvas_pos.y + canvas_sz.y), theme.border, 10.0f);

                    const float cx = canvas_pos.x + canvas_sz.x * 0.5f;
                    const float cy = canvas_pos.y + canvas_sz.y * 0.5f;
                    float img_x0 = cx - 90.0f, img_y0 = cy - 150.0f, iw = 180.0f, ih = 300.0f;
                    if (mouse_view == 0) {
                        if (g502x_tex.ds) {
                            float scale = (std::min)((canvas_sz.x * 0.56f) / g502x_tex.width, (canvas_sz.y * 0.88f) / g502x_tex.height);
                            iw = g502x_tex.width * scale;
                            ih = g502x_tex.height * scale;
                            img_x0 = cx - iw * 0.5f;
                            img_y0 = cy - ih * 0.5f;
                            dl->AddImage(reinterpret_cast<ImTextureID>(g502x_tex.ds),
                                ImVec2(img_x0, img_y0),
                                ImVec2(img_x0 + iw, img_y0 + ih));
                        } else {
                            dl->AddRectFilled(ImVec2(img_x0, img_y0), ImVec2(img_x0 + iw, img_y0 + ih), IM_COL32(32, 34, 42, 255), 54.0f);
                            dl->AddRect(ImVec2(img_x0, img_y0), ImVec2(img_x0 + iw, img_y0 + ih), theme.border, 54.0f, 0, 2.0f);
                        }
                    } else {
                        if (g502x_side_tex.ds) {
                            float scale = (std::min)((canvas_sz.x * 0.88f) / g502x_side_tex.width, (canvas_sz.y * 0.45f) / g502x_side_tex.height);
                            iw = g502x_side_tex.width * scale;
                            ih = g502x_side_tex.height * scale;
                            img_x0 = cx - iw * 0.5f;
                            img_y0 = cy - ih * 0.5f;
                            dl->AddImage(reinterpret_cast<ImTextureID>(g502x_side_tex.ds),
                                ImVec2(img_x0, img_y0),
                                ImVec2(img_x0 + iw, img_y0 + ih));
                        } else {
                            img_x0 = cx - 135.0f; img_y0 = cy - 65.0f; iw = 270.0f; ih = 130.0f;
                            dl->AddRectFilled(ImVec2(img_x0, img_y0), ImVec2(img_x0 + iw, img_y0 + ih), IM_COL32(34, 36, 44, 255), 24.0f);
                            dl->AddRect(ImVec2(img_x0, img_y0), ImVec2(img_x0 + iw, img_y0 + ih), theme.border, 24.0f, 0, 2.0f);
                        }
                    }

                    for (const auto& hs : kG502XHotspots) {
                        if (hs.view != mouse_view) continue;
                        const float hx = img_x0 + iw * hs.nx;
                        const float hy = img_y0 + ih * hs.ny;
                        const float lx = canvas_pos.x + canvas_sz.x * hs.lx;
                        const float ly = canvas_pos.y + canvas_sz.y * hs.ly;
                        const bool sel = (selected_btn == hs.id);

                        const float pw = 76.0f, ph = 24.0f;
                        ImVec2 p0(lx - pw * 0.5f, ly - ph * 0.5f);
                        ImVec2 p1(lx + pw * 0.5f, ly + ph * 0.5f);
                        const bool is_bound = (remapper.get_binding(hs.id).type != BindType::Default);
                        std::string pill_lbl = is_bound ? remapper.short_binding_label(hs.id) : hs.short_name;

                        // Elbow callout line from inner edge of pill -> horizontal stub -> mouse dot
                        const bool on_left = (hs.lx < 0.5f);
                        const float edge_x = on_left ? p1.x : p0.x;
                        const float stub_x = on_left ? (p1.x + 14.0f) : (p0.x - 14.0f);
                        const ImU32 line_col = sel ? theme.accent : (is_bound ? theme.accentHover : IM_COL32(152, 162, 184, 225));
                        const float line_w = sel ? 2.2f : 1.5f;
                        dl->AddLine(ImVec2(edge_x, ly), ImVec2(stub_x, ly), line_col, line_w);
                        dl->AddLine(ImVec2(stub_x, ly), ImVec2(hx, hy), line_col, line_w);
                        dl->AddCircleFilled(ImVec2(hx, hy), sel ? 5.5f : 4.2f, sel ? theme.accent : (is_bound ? theme.accentHover : IM_COL32(235, 238, 245, 240)));
                        dl->AddCircle(ImVec2(hx, hy), sel ? 6.5f : 5.2f, IM_COL32(16, 16, 18, 220), 0, 1.5f);

                        // Clickable pill label
                        ImGui::SetCursorScreenPos(p0);
                        char bid[32]{};
                        std::snprintf(bid, sizeof(bid), "##hs_%d", hs.id);
                        if (ImGui::InvisibleButton(bid, ImVec2(pw, ph))) {
                            selected_btn = hs.id;
                            capturing_key = false;
                            bind_popup_pos = ImVec2(p1.x + 10.0f, p0.y);
                            open_bind_popup = true;
                        }
                        const bool hov = ImGui::IsItemHovered();
                        dl->AddRectFilled(p0, p1, sel ? theme.accent : (hov ? theme.cardHover : theme.contentBg), 6.0f);
                        dl->AddRect(p0, p1, sel ? theme.accentHover : (is_bound ? theme.accent : theme.border), 6.0f);
                        ImVec2 tsz = ImGui::CalcTextSize(pill_lbl.c_str());
                        dl->AddText(ImVec2(lx - tsz.x * 0.5f, ly - tsz.y * 0.5f), theme.text, pill_lbl.c_str());
                    }

                    ImGui::SetCursorScreenPos(ImVec2(canvas_pos.x + 6.0f, canvas_pos.y + canvas_sz.y + 8.0f));
                    if (selected_btn >= 0) {
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "Selection: %s", find_hotspot(selected_btn)->name);
                    } else {
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "Cliquez sur un bouton pour le configurer");
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::SameLine(0.0f, 12.0f);

                // Native ImGui Popup for Button Binding (positioned next to clicked pill, closes on outside click)
                const float pop_w = 280.0f, pop_h = 380.0f;
                if (open_bind_popup && selected_btn >= 0) {
                    bind_popup_pos.x = (std::min)(bind_popup_pos.x, (std::max)(8.0f, disp.x - pop_w - 12.0f));
                    bind_popup_pos.y = (std::min)(bind_popup_pos.y, (std::max)(8.0f, disp.y - pop_h - 12.0f));
                    ImGui::SetNextWindowPos(bind_popup_pos, ImGuiCond_Always);
                    ImGui::OpenPopup("BindKeyPopup");
                    open_bind_popup = false;
                }
                ImGui::SetNextWindowSize(ImVec2(pop_w, pop_h), ImGuiCond_Always);

                if (ImGui::BeginPopup("BindKeyPopup", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize)) {
                    if (selected_btn >= 0) {
                        ImGui::PushFont(menu::ui::GetFonts().bold);
                        ImGui::Text("%s", find_hotspot(selected_btn)->name);
                        ImGui::PopFont();
                        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 24.0f);
                        if (ImGui::SmallButton("X")) {
                            selected_btn = -1;
                            capturing_key = false;
                            ImGui::CloseCurrentPopup();
                        }
                    }

                    if (selected_btn >= 0) {
                        ImDrawList* mdl = ImGui::GetWindowDrawList();
                        ImVec2 bp0 = ImGui::GetCursorScreenPos();
                        float bw = ImGui::GetContentRegionAvail().x;
                        ImVec2 bp1(bp0.x + bw, bp0.y + 38.0f);
                        mdl->AddRectFilled(bp0, bp1, theme.contentBg, 8.0f);
                        mdl->AddRect(bp0, bp1, theme.border, 8.0f);
                        std::string cur_lbl = remapper.binding_label(selected_btn);
                        ImGui::PushFont(menu::ui::GetFonts().bold);
                        ImVec2 csz = ImGui::CalcTextSize(cur_lbl.c_str());
                        mdl->AddText(ImVec2(bp0.x + 12.0f, bp0.y + (38.0f - csz.y) * 0.5f), theme.text, cur_lbl.c_str());
                        ImGui::PopFont();
                        ImGui::Dummy(ImVec2(bw, 42.0f));

                        auto apply_hw_binds = [&]() {
                            remapper.save(".\\bindings.ini");
                            if (!dev_.is_connected()) {
                                write_status = "Bind actif en mode Passthrough (logiciel)";
                                Logger::info("GUI", "Bind saved & active in Passthrough mode (software hook)");
                                return;
                            }
                            int hw_slot = ButtonRemapper::ui_id_to_hw_slot(selected_btn);
                            if (dev_.write_onboard_profile0_single_button(hw_slot, remapper.encode_single_button(selected_btn))) {
                                hw_onboard = dev_.get_onboard_mode();
                                hw_profile = dev_.get_active_onboard_profile();
                                write_status = "Bouton ecrit dans la souris (0x8100)";
                                Logger::info("GUI", "Single button slot written to onboard flash (0x8100)");
                            } else {
                                write_status = "Erreur ecriture binds 0x8100";
                                Logger::warn("GUI", "Failed to write hardware bind (0x8100)");
                            }
                        };

                        std::string cap_lbl = capturing_key ? "Appuyez sur une touche..." : "pick key bind";
                        float avail_w = ImGui::GetContentRegionAvail().x;
                        if (menu::ui::StyledButton("##bind_key_cap", cap_lbl.c_str(), ImVec2(avail_w - 154.0f, 28.0f), capturing_key)) {
                            capturing_key = !capturing_key;
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        bool is_dis = (remapper.get_binding(selected_btn).type == BindType::Disabled);
                        if (menu::ui::StyledButton("##bind_disable", "Desactiver", ImVec2(80.0f, 28.0f), is_dis, true)) {
                            remapper.set_binding(selected_btn, { BindType::Disabled, 0 });
                            apply_hw_binds();
                            capturing_key = false;
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        bool is_def = (remapper.get_binding(selected_btn).type == BindType::Default);
                        if (menu::ui::StyledButton("##reset_default", "Reset", ImVec2(62.0f, 28.0f), is_def)) {
                            remapper.set_binding(selected_btn, { BindType::Default, 0 });
                            apply_hw_binds();
                            capturing_key = false;
                        }
                        if (capturing_key) {
                            for (int k = 8; k < 255; ++k) {
                                if (k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON) continue;
                                if (GetAsyncKeyState(k) & 0x8000) {
                                    if (k != VK_ESCAPE) {
                                        remapper.set_binding(selected_btn, { BindType::Key, static_cast<uint16_t>(k) });
                                        apply_hw_binds();
                                    }
                                    capturing_key = false;
                                    break;
                                }
                            }
                        }

                        ImGui::Separator();
                        if (ImGui::BeginChild("BindPopupScroll", ImVec2(0, 0), false)) {
                            auto bind_sel_vk = [&](const char* lbl, uint16_t vk) {
                                auto cur = remapper.get_binding(selected_btn);
                                bool active = (cur.type == BindType::Key && cur.vk == vk);
                                if (ImGui::Selectable(lbl, active)) {
                                    remapper.set_binding(selected_btn, { BindType::Key, vk });
                                    apply_hw_binds();
                                    capturing_key = false;
                                }
                            };
                            auto bind_sel_type = [&](const char* lbl, BindType t) {
                                bool active = (remapper.get_binding(selected_btn).type == t);
                                if (ImGui::Selectable(lbl, active)) {
                                    remapper.set_binding(selected_btn, { t, 0 });
                                    apply_hw_binds();
                                    capturing_key = false;
                                }
                            };

                            if (ImGui::CollapsingHeader("Lettres (A - Z)")) {
                                for (char c = 'A'; c <= 'Z'; ++c) {
                                    char klbl[8]{ c, 0 };
                                    bind_sel_vk(klbl, static_cast<uint16_t>(c));
                                }
                            }
                            if (ImGui::CollapsingHeader("Chiffres (0 - 9 & Numpad)")) {
                                for (char c = '0'; c <= '9'; ++c) {
                                    char klbl[8]{ c, 0 };
                                    bind_sel_vk(klbl, static_cast<uint16_t>(c));
                                }
                                for (int n = 0; n <= 9; ++n) {
                                    char klbl[16]{};
                                    std::snprintf(klbl, sizeof(klbl), "NUM %d", n);
                                    bind_sel_vk(klbl, static_cast<uint16_t>(VK_NUMPAD0 + n));
                                }
                            }
                            if (ImGui::CollapsingHeader("Touches Fonction (F1 - F24)")) {
                                for (int f = 0; f < 24; ++f) {
                                    char flbl[16]{};
                                    std::snprintf(flbl, sizeof(flbl), "F%d", f + 1);
                                    bind_sel_vk(flbl, static_cast<uint16_t>(VK_F1 + f));
                                }
                            }
                            if (ImGui::CollapsingHeader("Controle & Modificateurs")) {
                                bind_sel_vk("Espace", VK_SPACE);
                                bind_sel_vk("Entree", VK_RETURN);
                                bind_sel_vk("Tab", VK_TAB);
                                bind_sel_vk("Echap (ESC)", VK_ESCAPE);
                                bind_sel_vk("Retour (Backspace)", VK_BACK);
                                bind_sel_vk("Shift", VK_LSHIFT);
                                bind_sel_vk("Ctrl", VK_LCONTROL);
                                bind_sel_vk("Alt", VK_LMENU);
                                bind_sel_vk("Win", VK_LWIN);
                            }
                            if (ImGui::CollapsingHeader("Fleches & Edition")) {
                                bind_sel_vk("Haut", VK_UP);
                                bind_sel_vk("Bas", VK_DOWN);
                                bind_sel_vk("Gauche", VK_LEFT);
                                bind_sel_vk("Droite", VK_RIGHT);
                                bind_sel_vk("Inser", VK_INSERT);
                                bind_sel_vk("Suppr", VK_DELETE);
                                bind_sel_vk("Debut (Home)", VK_HOME);
                                bind_sel_vk("Fin (End)", VK_END);
                                bind_sel_vk("Page Haut", VK_PRIOR);
                                bind_sel_vk("Page Bas", VK_NEXT);
                            }
                            if (ImGui::CollapsingHeader("Media")) {
                                bind_sel_vk("Pause / Play", VK_MEDIA_PLAY_PAUSE);
                                bind_sel_vk("Next", VK_MEDIA_NEXT_TRACK);
                                bind_sel_vk("Previous", VK_MEDIA_PREV_TRACK);
                                bind_sel_vk("Volume +", VK_VOLUME_UP);
                                bind_sel_vk("Volume -", VK_VOLUME_DOWN);
                                bind_sel_vk("Mute", VK_VOLUME_MUTE);
                            }
                            if (ImGui::CollapsingHeader("Souris & DPI")) {
                                bind_sel_type("Default", BindType::Default);
                                bind_sel_type("Desactive", BindType::Disabled);
                                bind_sel_type("DPI +", BindType::DpiUp);
                                bind_sel_type("DPI -", BindType::DpiDown);
                            }
                            if (ImGui::CollapsingHeader("Navigation")) {
                                bind_sel_vk("Page Precedente", VK_BROWSER_BACK);
                                bind_sel_vk("Page Suivante", VK_BROWSER_FORWARD);
                            }
                            if (ImGui::CollapsingHeader("Macros")) {
                                const char* mtype_short[] = { "1x", "Hold", "Toggle", "Seq" };
                                const auto& mlist = macro_eng.macros();
                                for (int mi = 0; mi < static_cast<int>(mlist.size()) && mi < 10; ++mi) {
                                    auto cur = remapper.get_binding(selected_btn);
                                    bool active = (cur.type == BindType::Macro && cur.vk == static_cast<uint16_t>(mi));
                                    char mlbl[96]{};
                                    std::snprintf(mlbl, sizeof(mlbl), "%s [%s]", mlist[mi].name.c_str(), mtype_short[mlist[mi].type % 4]);
                                    if (ImGui::Selectable(mlbl, active)) {
                                        auto bc = MacroEngine::compile_onboard_bytecode(mlist[mi]);
                                        dev_.write_onboard_macro(static_cast<uint16_t>(0x0006 + mi), bc);
                                        remapper.set_binding(selected_btn, { BindType::Macro, static_cast<uint16_t>(mi) });
                                        apply_hw_binds();
                                        capturing_key = false;
                                    }
                                }
                            }
                        }
                        ImGui::EndChild();
                    }
                    ImGui::EndPopup();
                } else if (selected_btn >= 0 && !open_bind_popup) {
                    selected_btn = -1;
                    capturing_key = false;
                }

                // RIGHT: DPI & Polling Rate (OpenMouse Sensitivity Style)
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("MouseControlsPanel", ImVec2(0, 0), true)) {
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Sensitivity  |  %s DPI", hw_dpi ? std::to_string(*hw_dpi).c_str() : "N/A");
                    ImGui::PopFont();
                    ImGui::SameLine(ImGui::GetContentRegionAvail().x - 140.0f);
                    if (menu::ui::StyledButton("##dpi_slots", "Slots", ImVec2(66.0f, 24.0f), dpi_view_mode == 0)) {
                        dpi_view_mode = 0;
                        save_gui_state();
                    }
                    ImGui::SameLine(0.0f, 6.0f);
                    if (menu::ui::StyledButton("##dpi_single", "Single", ImVec2(66.0f, 24.0f), dpi_view_mode == 1)) {
                        dpi_view_mode = 1;
                        save_gui_state();
                    }
                    menu::ui::SubtleSeparator(6.0f);

                    if (dpi_view_mode == 0) {
                        for (int s = 0; s < 5; ++s) {
                            bool is_act = (dpi_cfg.active_stage == s);
                            char sbtn[24]{};
                            std::snprintf(sbtn, sizeof(sbtn), "##stg_%d", s);
                            if (menu::ui::StyledButton(sbtn, std::to_string(s + 1).c_str(), ImVec2(30.0f, 26.0f), is_act)) {
                                dpi_cfg.active_stage = static_cast<uint8_t>(s);
                                bool ok = dev_.write_onboard_dpi_stages(dpi_cfg);
                                hw_dpi = dev_.get_dpi();
                                if (hw_dpi) edit_dpi = *hw_dpi;
                                write_status = ok ? "Stage DPI actif mis a jour." : "Echec changement stage DPI.";
                            }
                            ImGui::SameLine(0.0f, 8.0f);
                            int val = static_cast<int>(dpi_cfg.stages[s]);
                            ImGui::SetNextItemWidth(74.0f);
                            char inid[24]{};
                            std::snprintf(inid, sizeof(inid), "##dpin_%d", s);
                            if (ImGui::InputInt(inid, &val, 0, 0)) {
                                dpi_cfg.stages[s] = static_cast<uint16_t>(std::clamp(val, 100, 25600));
                            }
                            ImGui::SameLine(0.0f, 8.0f);
                            ImGui::SetNextItemWidth(-1.0f);
                            char slid[24]{};
                            std::snprintf(slid, sizeof(slid), "##dpsl_%d", s);
                            int slv = static_cast<int>(dpi_cfg.stages[s]);
                            if (ImGui::SliderInt(slid, &slv, 100, 25600, "")) {
                                dpi_cfg.stages[s] = static_cast<uint16_t>(slv);
                            }
                        }
                        ImGui::Spacing();
                        if (menu::ui::StyledButton("##apply_slots_dpi", "Appliquer DPI (Slots 1-5)", ImVec2(210.0f, 30.0f), true)) {
                            bool ok = dev_.write_onboard_dpi_stages(dpi_cfg);
                            hw_dpi = dev_.get_dpi();
                            if (hw_dpi) edit_dpi = *hw_dpi;
                            write_status = ok ? "Stages DPI ecrits dans la souris." : "Echec ecriture stages DPI.";
                        }
                    } else {
                        menu::ui::ModernSliderInt("##dpi_slider", "DPI Cible", &edit_dpi, 100, 25600);
                        if (menu::ui::StyledButton("##apply_dpi", "Appliquer DPI", ImVec2(140.0f, 30.0f), true)) {
                            bool ok = dev_.set_dpi(static_cast<uint16_t>(edit_dpi));
                            hw_dpi = dev_.get_dpi();
                            if (hw_dpi) edit_dpi = *hw_dpi;
                            if (auto st = dev_.read_onboard_dpi_stages()) dpi_cfg = *st;
                            write_status = ok ? "DPI applique." : "Echec DPI.";
                        }
                        const int presets[] = { 400, 800, 1300, 1600, 3200 };
                        for (int p : presets) {
                            ImGui::SameLine(0.0f, 6.0f);
                            char pid[24]{};
                            std::snprintf(pid, sizeof(pid), "##dp_%d", p);
                            if (menu::ui::StyledButton(pid, std::to_string(p).c_str(), ImVec2(64.0f, 30.0f), hw_dpi && *hw_dpi == p)) {
                                bool ok = dev_.set_dpi(static_cast<uint16_t>(p));
                                hw_dpi = dev_.get_dpi();
                                if (hw_dpi) edit_dpi = *hw_dpi;
                                if (auto st = dev_.read_onboard_dpi_stages()) dpi_cfg = *st;
                                write_status = ok ? "DPI applique." : "Echec DPI.";
                            }
                        }
                    }

                    menu::ui::SubtleSeparator(8.0f);
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Polling Rate (Reel souris: %s)", hw_hz ? (std::to_string(*hw_hz) + " Hz").c_str() : "N/A");
                    ImGui::PopFont();
                    menu::ui::SubtleSeparator(4.0f);

                    const int rates[] = { 125, 250, 500, 1000 };
                    for (int i = 0; i < 4; ++i) {
                        if (i > 0) ImGui::SameLine(0.0f, 8.0f);
                        char rid[24]{};
                        std::snprintf(rid, sizeof(rid), "##hz_%d", rates[i]);
                        if (menu::ui::StyledButton(rid, (std::to_string(rates[i]) + " Hz").c_str(), ImVec2(95.0f, 32.0f), hw_hz && *hw_hz == rates[i])) {
                            bool ok = dev_.set_report_rate_hz(static_cast<uint16_t>(rates[i]));
                            hw_hz = dev_.get_report_rate_hz();
                            write_status = ok ? "Polling Rate applique." : "Echec Polling (passez en mode Host dans Firmware & RGB).";
                        }
                    }
                    ImGui::SameLine(0.0f, 12.0f);
                    if (menu::ui::StyledButton("##refresh_hw", "Refresh Souris", ImVec2(130.0f, 32.0f))) {
                        refresh_hw();
                        write_status.clear();
                    }
                    if (!write_status.empty()) {
                        ImGui::Spacing();
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.accentHover), "%s", write_status.c_str());
                    }

                    menu::ui::SubtleSeparator(8.0f);
                    g_polling_meter.update();
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Testeur Polling Rate (10s, 2s prep ignorees)");
                    ImGui::PopFont();

                    const bool is_run = g_polling_meter.is_running();
                    if (menu::ui::StyledButton("##poll_toggle", is_run ? "Arreter" : "Demarrer Test (10s)", ImVec2(170.0f, 26.0f), !is_run, is_run)) {
                        if (is_run) g_polling_meter.stop();
                        else g_polling_meter.start();
                    }
                    ImGui::SameLine(0.0f, 10.0f);
                    if (g_polling_meter.state == PollingRateMeter::State::Warmup) {
                        double rem_w = (std::max)(0.0, PollingRateMeter::kWarmupSec - g_polling_meter.elapsed_sec);
                        ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.20f, 1.0f),
                            "Preparation... %.1fs (bougez la souris en cercle)", rem_w);
                    } else if (g_polling_meter.state == PollingRateMeter::State::Measuring) {
                        double rem_m = (std::max)(0.0, (PollingRateMeter::kWarmupSec + PollingRateMeter::kMeasureSec) - g_polling_meter.elapsed_sec);
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.accentHover),
                            "Mesure %.1fs | Live: %.0f Hz | Moy: %.0f Hz | Pic: %.0f Hz",
                            rem_m, g_polling_meter.current_hz, g_polling_meter.avg_hz, g_polling_meter.peak_hz);
                    } else if (g_polling_meter.state == PollingRateMeter::State::Done) {
                        ImGui::TextColored(ImVec4(0.23f, 0.82f, 0.44f, 1.0f),
                            "Resultat: Moy %.0f Hz | Pic %.0f Hz (%llu echantillons)",
                            g_polling_meter.avg_hz, g_polling_meter.peak_hz,
                            static_cast<unsigned long long>(g_polling_meter.total_events));
                    } else {
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim),
                            "Cliquez Demarrer puis bougez la souris en cercle pendant 10s.");
                    }

                    if (is_run) {
                        float prog = static_cast<float>(g_polling_meter.elapsed_sec / (PollingRateMeter::kWarmupSec + PollingRateMeter::kMeasureSec));
                        ImGui::ProgressBar((std::min)(1.0f, prog), ImVec2(-1.0f, 6.0f), "");
                    }
                    float max_plot = (std::max)(1200.0f, g_polling_meter.peak_hz * 1.15f);
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.08f, 0.08f, 0.11f, 1.0f));
                    ImGui::PushStyleColor(ImGuiCol_PlotLines, ImGui::ColorConvertU32ToFloat4(theme.accent));
                    ImGui::PlotLines("##poll_plot", g_polling_meter.history, PollingRateMeter::kHist, 0,
                        nullptr, 0.0f, max_plot, ImVec2(-1.0f, 52.0f));
                    ImGui::PopStyleColor(2);
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else if (active_tab == 1) {
                // G HUB-STYLE HORIZONTAL CARD MACROS TAB
                auto& mlist = macro_eng.macros();
                if (selected_macro >= static_cast<int>(mlist.size())) selected_macro = 0;

                const char* mtype_badges[] = { "1x", "Hold", "Toggle", "Seq" };

                // Left sidebar: Macro list + 0x8100 status
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("MacroListSidebar", ImVec2(220.0f, 0), true)) {
                    if (menu::ui::StyledButton("##add_macro_btn", "+ Nouvelle Macro", ImVec2(-1.0f, 34.0f), true)) {
                        if (mlist.size() < MacroEngine::kMaxMacros) {
                            int nidx = static_cast<int>(mlist.size());
                            mlist.push_back({ "Macro " + std::to_string(nidx + 1), 0, false, true, 50, {} });
                            selected_macro = nidx;
                            std::snprintf(macro_name_buf, sizeof(macro_name_buf), "%s", mlist[nidx].name.c_str());
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }
                    }
                    menu::ui::SubtleSeparator(6.0f);

                    float list_h = (std::max)(120.0f, ImGui::GetContentRegionAvail().y - 54.0f);
                    if (ImGui::BeginChild("MacroListItems", ImVec2(0, list_h), false)) {
                        int del_macro_idx = -1;
                        for (int mi = 0; mi < static_cast<int>(mlist.size()); ++mi) {
                            char mb[96]{};
                            std::snprintf(mb, sizeof(mb), "%s [%s]##mlist_%d",
                                mlist[mi].name.c_str(),
                                mtype_badges[mlist[mi].type % 4], mi);
                            float btn_w = (mlist.size() > 1) ? (ImGui::GetContentRegionAvail().x - 28.0f) : -1.0f;
                            if (menu::ui::StyledButton(mb, mb, ImVec2(btn_w, 30.0f), selected_macro == mi)) {
                                selected_macro = mi;
                                std::snprintf(macro_name_buf, sizeof(macro_name_buf), "%s", mlist[mi].name.c_str());
                            }
                            if (mlist.size() > 1) {
                                ImGui::SameLine(0.0f, 4.0f);
                                char xmid[24]{};
                                std::snprintf(xmid, sizeof(xmid), "X##mdel_%d", mi);
                                if (menu::ui::StyledButton(xmid, "X", ImVec2(24.0f, 30.0f), false, true)) {
                                    del_macro_idx = mi;
                                }
                            }
                        }
                        if (del_macro_idx >= 0 && mlist.size() > 1) {
                            mlist.erase(mlist.begin() + del_macro_idx);
                            if (selected_macro >= static_cast<int>(mlist.size())) {
                                selected_macro = static_cast<int>(mlist.size()) - 1;
                            }
                            std::snprintf(macro_name_buf, sizeof(macro_name_buf), "%s", mlist[selected_macro].name.c_str());
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }
                    }
                    ImGui::EndChild();

                    menu::ui::SubtleSeparator(4.0f);
                    ImGui::TextColored(ImVec4(0.23f, 0.82f, 0.44f, 1.0f), "Memoire Souris 0x8100");
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "Secteurs 0x06..0x0F");
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::SameLine(0.0f, 12.0f);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("MacroEditorCanvas", ImVec2(0, 0), true)) {
                    if (selected_macro >= 0 && selected_macro < static_cast<int>(mlist.size())) {
                        auto& cur_m = mlist[selected_macro];

                        static const int kAssignUiIds[] = { -1, 9, 8, 6, 5, 7, 10, 3, 4, 2 };
                        static const char* kAssignLabels[] = {
                            "Aucun bouton", "G4 (Precedent)", "G5 (Suivant)",
                            "G7", "G8", "G9 (Profil)", "SHIFT (Sniper)",
                            "WL (Molette G)", "WR (Molette D)", "MMB (Clic Mol)"
                        };

                        // Row 1: Name + Mouse Button Assignment + Flash + Test + Clear
                        ImGui::Text("Nom:");
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::SetNextItemWidth(155.0f);
                        if (ImGui::InputText("##med_name", macro_name_buf, sizeof(macro_name_buf))) {
                            cur_m.name = macro_name_buf;
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }
                        ImGui::SameLine(0.0f, 10.0f);
                        int cur_assign = 0;
                        for (int ai = 1; ai < 10; ++ai) {
                            auto b = remapper.get_binding(kAssignUiIds[ai]);
                            if (b.type == BindType::Macro && b.vk == static_cast<uint16_t>(selected_macro)) {
                                cur_assign = ai;
                                break;
                            }
                        }
                        ImGui::Text("Bouton:");
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::SetNextItemWidth(145.0f);
                        if (ImGui::Combo("##macro_assign_btn", &cur_assign, kAssignLabels, 10)) {
                            for (int ai = 1; ai < 10; ++ai) {
                                int uid = kAssignUiIds[ai];
                                auto b = remapper.get_binding(uid);
                                if (b.type == BindType::Macro && b.vk == static_cast<uint16_t>(selected_macro) && ai != cur_assign) {
                                    remapper.set_binding(uid, { BindType::Default, 0 });
                                    int hs = ButtonRemapper::ui_id_to_hw_slot(uid);
                                    dev_.write_onboard_profile0_single_button(hs, remapper.encode_single_button(uid));
                                }
                            }
                            if (cur_assign > 0) {
                                int uid = kAssignUiIds[cur_assign];
                                auto bc = MacroEngine::compile_onboard_bytecode(cur_m);
                                bool m_ok = dev_.write_onboard_macro(static_cast<uint16_t>(0x0006 + selected_macro), bc);
                                remapper.set_binding(uid, { BindType::Macro, static_cast<uint16_t>(selected_macro) });
                                int hs = ButtonRemapper::ui_id_to_hw_slot(uid);
                                bool ok = dev_.write_onboard_profile0_single_button(hs, remapper.encode_single_button(uid));
                                remapper.save(".\\bindings.ini");
                                macro_bind_msg = (m_ok && ok)
                                    ? (std::string("Flashee -> ") + kAssignLabels[cur_assign])
                                    : "Erreur flash 0x8100";
                            } else {
                                remapper.save(".\\bindings.ini");
                                macro_bind_msg = "Assignation retiree.";
                            }
                        }
                        ImGui::SameLine(0.0f, 10.0f);
                        if (menu::ui::StyledButton("##macro_flash_btn", "Flasher Souris", ImVec2(115.0f, 28.0f), true)) {
                            auto bc = MacroEngine::compile_onboard_bytecode(cur_m);
                            bool fok = dev_.write_onboard_macro(static_cast<uint16_t>(0x0006 + selected_macro), bc);
                            for (int ai = 1; ai < 10; ++ai) {
                                int uid = kAssignUiIds[ai];
                                auto b = remapper.get_binding(uid);
                                if (b.type == BindType::Macro && b.vk == static_cast<uint16_t>(selected_macro)) {
                                    int hs = ButtonRemapper::ui_id_to_hw_slot(uid);
                                    dev_.write_onboard_profile0_single_button(hs, remapper.encode_single_button(uid));
                                }
                            }
                            char fmsg[96]{};
                            std::snprintf(fmsg, sizeof(fmsg), fok ? "Flash 0x%04X OK (%zu o)" : "Echec flash 0x%04X",
                                0x0006 + selected_macro, bc.size());
                            macro_bind_msg = fmsg;
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        if (menu::ui::StyledButton("##macro_test_btn", "Tester", ImVec2(62.0f, 28.0f))) {
                            macro_eng.sync_snapshot();
                            macro_eng.test_macro(selected_macro);
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        if (menu::ui::StyledButton("##macro_clr_ev", "Vider", ImVec2(58.0f, 28.0f), false, true)) {
                            cur_m.events.clear();
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }

                        menu::ui::SubtleSeparator(6.0f);

                        // Row 2: 4 Logitech Macro Mode Cards (No Repeat / Hold / Toggle / Sequence)
                        const char* mode_cards[] = {
                            "No Repeat (1x)",
                            "Repeat While Holding",
                            "Toggle (Bascule)",
                            "Sequence (Hold->Rel)"
                        };
                        float card_w = (std::max)(110.0f, (ImGui::GetContentRegionAvail().x - 24.0f) * 0.25f);
                        for (int mt = 0; mt < 4; ++mt) {
                            if (mt > 0) ImGui::SameLine(0.0f, 8.0f);
                            char mcid[32]{};
                            std::snprintf(mcid, sizeof(mcid), "##mcard_%d", mt);
                            if (menu::ui::StyledButton(mcid, mode_cards[mt], ImVec2(card_w, 36.0f), cur_m.type == mt)) {
                                cur_m.type = mt;
                                macro_eng.sync_snapshot();
                                macro_eng.save(".\\macros.ini");
                            }
                        }

                        menu::ui::SubtleSeparator(6.0f);

                        // Row 3: G HUB Options (Use Standard Delays + ms | Show Key Down / Key Up | status)
                        if (ImGui::Checkbox("Use Standard Delays", &cur_m.use_standard_delay)) {
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }
                        if (cur_m.use_standard_delay) {
                            ImGui::SameLine(0.0f, 8.0f);
                            ImGui::SetNextItemWidth(72.0f);
                            if (ImGui::DragInt("##std_ms", &cur_m.standard_delay_ms, 1.0f, 1, 5000, "%d ms")) {
                                cur_m.standard_delay_ms = std::clamp(cur_m.standard_delay_ms, 1, 5000);
                                macro_eng.sync_snapshot();
                                macro_eng.save(".\\macros.ini");
                            }
                        }
                        ImGui::SameLine(0.0f, 18.0f);
                        if (ImGui::Checkbox("Show Key Down / Key Up", &cur_m.advanced_delay)) {
                            macro_eng.sync_snapshot();
                            macro_eng.save(".\\macros.ini");
                        }
                        if (!macro_bind_msg.empty()) {
                            ImGui::SameLine(0.0f, 14.0f);
                            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.accentHover), "%s", macro_bind_msg.c_str());
                        }

                        // Recording / Key-capture banner when active
                        if (macro_eng.is_recording()) {
                            auto rec = macro_eng.take_recorded_events();
                            if (!rec.empty()) {
                                cur_m.events.insert(cur_m.events.end(), rec.begin(), rec.end());
                                macro_eng.sync_snapshot();
                                macro_eng.save(".\\macros.ini");
                            }
                            if (menu::ui::StyledButton("##stop_rec", "STOP ENREGISTREMENT (tapez vos touches puis cliquez ici)", ImVec2(-1.0f, 30.0f), true, true)) {
                                macro_eng.stop_recording();
                            }
                        } else if (macro_add_key_capturing) {
                            if (menu::ui::StyledButton("##cap_k_wait", "Appuyez sur une touche du clavier (ESC annuler)...", ImVec2(-1.0f, 30.0f), true)) {
                                macro_add_key_capturing = false;
                            }
                            for (int k = 8; k < 255; ++k) {
                                if (k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON) continue;
                                if (GetAsyncKeyState(k) & 0x8000) {
                                    if (k != VK_ESCAPE) {
                                        int d_ms = cur_m.use_standard_delay ? cur_m.standard_delay_ms : macro_hold_ms;
                                        if (!cur_m.events.empty() && cur_m.events.back().kind != MacroEvent::Kind::Delay) {
                                            cur_m.events.push_back({ MacroEvent::Kind::Delay, 0, d_ms });
                                        }
                                        cur_m.events.push_back({ MacroEvent::Kind::KeyDown, static_cast<uint16_t>(k), 0 });
                                        cur_m.events.push_back({ MacroEvent::Kind::Delay, 0, d_ms });
                                        cur_m.events.push_back({ MacroEvent::Kind::KeyUp, static_cast<uint16_t>(k), 0 });
                                        macro_eng.sync_snapshot();
                                        macro_eng.save(".\\macros.ini");
                                    }
                                    macro_add_key_capturing = false;
                                    break;
                                }
                            }
                        }

                        menu::ui::SubtleSeparator(6.0f);

                        // Row 4: Horizontal Wrapping Card Timeline (G HUB style)
                        float tl_h = (std::max)(150.0f, ImGui::GetContentRegionAvail().y - 48.0f);
                        if (ImGui::BeginChild("MacroTimeline", ImVec2(0, tl_h), true)) {
                            const float avail_x = ImGui::GetContentRegionAvail().x;
                            float cur_x = 0.0f;
                            int del_idx = -1;
                            int drag_src = -1, drag_dst = -1;

                            auto place_next = [&](float item_w) {
                                if (cur_x > 0.0f && (cur_x + item_w) <= avail_x) {
                                    ImGui::SameLine(0.0f, 6.0f);
                                    cur_x += 6.0f + item_w;
                                } else {
                                    cur_x = item_w;
                                }
                            };

                            for (size_t i = 0; i < cur_m.events.size(); ++i) {
                                auto& ev = cur_m.events[i];
                                if (ev.kind == MacroEvent::Kind::Delay) {
                                    if (cur_m.use_standard_delay && !cur_m.advanced_delay) continue;
                                    place_next(62.0f);
                                    ImGui::PushID(static_cast<int>(i));
                                    ImGui::SetNextItemWidth(62.0f);
                                    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
                                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 13.0f));
                                    if (ImGui::DragInt("##d_pill", &ev.delay_ms, 1.0f, 1, 5000, "%d ms")) {
                                        ev.delay_ms = std::clamp(ev.delay_ms, 1, 5000);
                                        cur_m.use_standard_delay = false;
                                        macro_eng.sync_snapshot();
                                        macro_eng.save(".\\macros.ini");
                                    }
                                    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                                        del_idx = static_cast<int>(i);
                                    }
                                    ImGui::PopStyleVar(2);
                                    ImGui::PopID();
                                    continue;
                                }

                                if (!cur_m.advanced_delay && ev.kind == MacroEvent::Kind::KeyUp) continue;

                                std::string kname = (ev.vk == VK_LBUTTON) ? "Clic G"
                                                  : (ev.vk == VK_RBUTTON) ? "Clic D"
                                                  : (ev.vk == VK_MBUTTON) ? "Clic M"
                                                  : ButtonRemapper::vk_name(ev.vk);
                                std::string card_lbl = kname;
                                if (cur_m.advanced_delay) {
                                    card_lbl += (ev.kind == MacroEvent::Kind::KeyDown) ? " v" : " ^";
                                }
                                float cw = (std::max)(64.0f, ImGui::CalcTextSize(card_lbl.c_str()).x + 22.0f);
                                place_next(cw);

                                ImGui::PushID(static_cast<int>(i));
                                ImVec4 bg = (ev.kind == MacroEvent::Kind::KeyUp && cur_m.advanced_delay)
                                    ? ImVec4(0.16f, 0.17f, 0.23f, 1.0f)
                                    : ImVec4(0.22f, 0.23f, 0.30f, 1.0f);
                                ImGui::PushStyleColor(ImGuiCol_Button, bg);
                                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.30f, 0.32f, 0.42f, 1.0f));
                                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
                                ImGui::Button(card_lbl.c_str(), ImVec2(cw, 44.0f));
                                ImGui::PopStyleVar();
                                ImGui::PopStyleColor(2);

                                if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                                    del_idx = static_cast<int>(i);
                                }
                                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                                    int src_idx = static_cast<int>(i);
                                    ImGui::SetDragDropPayload("MACRO_EV", &src_idx, sizeof(int));
                                    ImGui::Text("%s", card_lbl.c_str());
                                    ImGui::EndDragDropSource();
                                }
                                if (ImGui::BeginDragDropTarget()) {
                                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MACRO_EV")) {
                                        drag_src = *static_cast<const int*>(payload->Data);
                                        drag_dst = static_cast<int>(i);
                                    }
                                    ImGui::EndDragDropTarget();
                                }
                                ImGui::PopID();
                            }

                            // '+' square card at the end of the flow
                            place_next(44.0f);
                            if (menu::ui::StyledButton("##macro_plus_card", "+", ImVec2(44.0f, 44.0f), true)) {
                                ImGui::OpenPopup("MacroPlusCardPopup");
                            }
                            if (ImGui::BeginPopup("MacroPlusCardPopup")) {
                                if (ImGui::Selectable("Enregistrer (Record)")) {
                                    cur_m.use_standard_delay = false;
                                    macro_eng.sync_snapshot();
                                    macro_eng.save(".\\macros.ini");
                                    macro_eng.start_recording(selected_macro);
                                    ImGui::CloseCurrentPopup();
                                }
                                if (ImGui::Selectable("+ Touche clavier")) {
                                    macro_add_key_capturing = true;
                                    ImGui::CloseCurrentPopup();
                                }
                                ImGui::Separator();
                                auto add_mouse_click = [&](uint16_t vk) {
                                    int d_ms = cur_m.use_standard_delay ? cur_m.standard_delay_ms : macro_hold_ms;
                                    if (!cur_m.events.empty() && cur_m.events.back().kind != MacroEvent::Kind::Delay) {
                                        cur_m.events.push_back({ MacroEvent::Kind::Delay, 0, d_ms });
                                    }
                                    cur_m.events.push_back({ MacroEvent::Kind::KeyDown, vk, 0 });
                                    cur_m.events.push_back({ MacroEvent::Kind::Delay, 0, d_ms });
                                    cur_m.events.push_back({ MacroEvent::Kind::KeyUp, vk, 0 });
                                    macro_eng.sync_snapshot();
                                    macro_eng.save(".\\macros.ini");
                                    ImGui::CloseCurrentPopup();
                                };
                                if (ImGui::Selectable("+ Clic Gauche")) add_mouse_click(VK_LBUTTON);
                                if (ImGui::Selectable("+ Clic Droit"))  add_mouse_click(VK_RBUTTON);
                                if (ImGui::Selectable("+ Clic Milieu")) add_mouse_click(VK_MBUTTON);
                                ImGui::Separator();
                                if (ImGui::Selectable("+ Delai (50 ms)")) {
                                    cur_m.use_standard_delay = false;
                                    cur_m.events.push_back({ MacroEvent::Kind::Delay, 0, 50 });
                                    macro_eng.sync_snapshot();
                                    macro_eng.save(".\\macros.ini");
                                    ImGui::CloseCurrentPopup();
                                }
                                ImGui::EndPopup();
                            }

                            ImGui::Spacing();
                            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim),
                                "Glisser-deposer pour deplacer une carte | Glisser sur ms pour ajuster un delai | Clic droit pour supprimer");

                            if (drag_src >= 0 && drag_dst >= 0 && drag_src != drag_dst &&
                                drag_src < static_cast<int>(cur_m.events.size()) &&
                                drag_dst < static_cast<int>(cur_m.events.size())) {
                                auto item = cur_m.events[drag_src];
                                cur_m.events.erase(cur_m.events.begin() + drag_src);
                                cur_m.events.insert(cur_m.events.begin() + drag_dst, item);
                                macro_eng.sync_snapshot();
                                macro_eng.save(".\\macros.ini");
                            } else if (del_idx >= 0) {
                                if (!cur_m.advanced_delay && cur_m.events[del_idx].kind == MacroEvent::Kind::KeyDown) {
                                    uint16_t target_vk = cur_m.events[del_idx].vk;
                                    size_t end_erase = static_cast<size_t>(del_idx) + 1;
                                    if (end_erase < cur_m.events.size() && cur_m.events[end_erase].kind == MacroEvent::Kind::Delay) ++end_erase;
                                    if (end_erase < cur_m.events.size() && cur_m.events[end_erase].kind == MacroEvent::Kind::KeyUp && cur_m.events[end_erase].vk == target_vk) ++end_erase;
                                    cur_m.events.erase(cur_m.events.begin() + del_idx, cur_m.events.begin() + end_erase);
                                } else {
                                    cur_m.events.erase(cur_m.events.begin() + del_idx);
                                }
                                macro_eng.sync_snapshot();
                                macro_eng.save(".\\macros.ini");
                            }
                        }
                        ImGui::EndChild();

                        // Row 5: Built-in live test box
                        menu::ui::SubtleSeparator(6.0f);
                        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 86.0f);
                        ImGui::InputTextWithHint("##macro_test_box", "Zone de test : cliquez ici puis appuyez sur votre bouton souris...", macro_test_buf, sizeof(macro_test_buf));
                        ImGui::SameLine(0.0f, 6.0f);
                        if (menu::ui::StyledButton("##macro_test_clr", "Effacer", ImVec2(80.0f, 26.0f))) {
                            macro_test_buf[0] = '\0';
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else if (active_tab == 2) {
                static int settings_subtab = 0;
                const char* sub_labels[] = {
                    "General & Demarrage",
                    "Memoire & Reset",
                    "RGB & Eclairage",
                    "Firmware (0x0003)"
                };

                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("SettingsSidebar", ImVec2(220.0f, 0), true)) {
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Parametres");
                    ImGui::PopFont();
                    menu::ui::SubtleSeparator(6.0f);
                    for (int si = 0; si < 4; ++si) {
                        char sid[32]{};
                        std::snprintf(sid, sizeof(sid), "##set_sub_%d", si);
                        if (menu::ui::StyledButton(sid, sub_labels[si], ImVec2(-1.0f, 34.0f), settings_subtab == si)) {
                            settings_subtab = si;
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::SameLine(0.0f, 12.0f);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("SettingsContent", ImVec2(0, 0), true)) {
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("%s", sub_labels[settings_subtab]);
                    ImGui::PopFont();
                    menu::ui::SubtleSeparator(8.0f);

                    if (settings_subtab == 0) {
                        static bool startup_min = is_startup_minimized_enabled();
                        if (ImGui::Checkbox("Lancer au demarrage de Windows (minimise dans le tray)", &startup_min)) {
                            set_startup_minimized_enabled(startup_min);
                            startup_min = is_startup_minimized_enabled();
                        }
                        ImGui::Spacing();
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim),
                            "Comportement de la fenetre :");
                        ImGui::BulletText("Les boutons '-' (Reduire) et 'X' (Fermer) cachent l'application dans le systray.");
                        ImGui::BulletText("Clic droit sur l'icone batterie en bas a droite -> Ouvrir Open G HUB / Quitter.");
                    } else if (settings_subtab == 1) {
                        bool ob = hw_onboard.value_or(false);
                        if (menu::ui::ToggleSwitch("##ob_mode", "Memoire Interne (Onboard 0x8100)", &ob)) {
                            dev_.set_onboard_mode(ob);
                            hw_onboard = dev_.get_onboard_mode();
                        }
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim),
                            "Etat reel firmware : %s | Profil actif : %s",
                            hw_onboard ? (*hw_onboard ? "Onboard" : "Host") : "N/A",
                            hw_profile ? std::to_string(*hw_profile).c_str() : "N/A");
                        menu::ui::SubtleSeparator(10.0f);
                        if (menu::ui::StyledButton("##factory_reset_btn", "Reset Usine Souris (ROM -> Profil 0)", ImVec2(300.0f, 34.0f), false, true)) {
                            if (dev_.factory_reset_onboard_profile0()) {
                                DeleteFileA(".\\bindings.ini");
                                if (auto tbl = dev_.read_onboard_profile0_buttons()) {
                                    remapper.sync_from_hw_table(*tbl);
                                    remapper.save(".\\bindings.ini");
                                }
                                refresh_hw();
                                write_status = "Souris reinitialisee aux parametres d'usine (ROM).";
                            } else {
                                write_status = "Echec du Reset Usine.";
                            }
                        }
                        if (!write_status.empty()) {
                            ImGui::Spacing();
                            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.accentHover), "%s", write_status.c_str());
                        }
                    } else if (settings_subtab == 2) {
                        if (dev_.has_rgb()) {
                            menu::ui::ModernColorEdit4("##rgb_col", "Couleur RGB", rgb_col);
                        } else {
                            ImGui::TextWrapped("Ce modele (%s) n'a pas de LED RGB materielle (0x8070/0x8071 absent du firmware). Seule la G502 X Plus dispose du RGB.", dev_name.c_str());
                        }
                    } else if (settings_subtab == 3) {
                        ImGui::Text("Modele : %s", dev_name.c_str());
                        ImGui::SameLine(260.0f);
                        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "[%s]", fw_check_status.c_str());
                        ImGui::SameLine(380.0f);
                        if (menu::ui::StyledButton("##fw_check", "Check", ImVec2(90.0f, 26.0f), true)) {
                            fw_entities = dev_.get_firmware_info();
                            fw_check_status = fw_entities.empty() ? "Erreur lecture" : "Up to date";
                        }
                        menu::ui::SubtleSeparator(8.0f);
                        for (const auto& e : fw_entities) {
                            if (e.type == 0x08 || (e.prefix.empty() && e.rev == 0 && e.build == 0)) {
                                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim), "00.00");
                            } else {
                                char fw_line[64]{};
                                std::snprintf(fw_line, sizeof(fw_line), "%s %02X.%02X", e.prefix.c_str(), e.rev, e.build);
                                ImGui::Text("%s", fw_line);
                            }
                        }
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else if (active_tab == 3) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("OverlayPanel", ImVec2(520.0f, 0), true)) {
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Icone Barre des Taches (Bas Droite)");
                    ImGui::PopFont();
                    menu::ui::SubtleSeparator(6.0f);

                    menu::ui::ToggleSwitch("##ov_en", "Afficher l'icone batterie (barre des taches)", &ov_cfg_.enabled);
                    menu::ui::ToggleSwitch("##ov_pct", "Afficher le chiffre (%) dans l'icone", &ov_cfg_.show_percentage);

                    menu::ui::SubtleSeparator(8.0f);
                    ImGui::PushFont(menu::ui::GetFonts().bold);
                    ImGui::Text("Alerte Sonore Batterie Faible");
                    ImGui::PopFont();
                    menu::ui::SubtleSeparator(6.0f);

                    int thresh = ov_cfg_.low_battery_threshold;
                    if (menu::ui::ModernSliderInt("##ov_thresh", "Seuil batterie faible (%)", &thresh, 5, 50)) {
                        ov_cfg_.low_battery_threshold = static_cast<uint8_t>(thresh);
                    }
                    const char* act_items[] = { "Son (Bip / WAV)", "Notification + Son", "Aucune" };
                    const char* act_vals[] = { "sound", "notify", "none" };
                    if (ImGui::Combo("Alerte batterie faible", &ov_act_idx, act_items, 3)) {
                        ov_cfg_.low_battery_action = act_vals[ov_act_idx];
                    }
                    menu::ui::StyledInputText("##wav_path", "Fichier son .wav (optionnel)", wav_path_buf, sizeof(wav_path_buf));
                    ov_cfg_.low_battery_command = wav_path_buf;

                    if (menu::ui::StyledButton("##test_snd", "Tester le son", ImVec2(150.0f, 30.0f))) {
                        tray_.apply_config(ov_cfg_);
                        tray_.play_low_battery_sound();
                    }
                    ImGui::SameLine(0.0f, 10.0f);
                    if (menu::ui::StyledButton("##ov_save", "Sauvegarder & Appliquer", ImVec2(-1.0f, 30.0f), true)) {
                        pm_.save_overlay_config(".\\config.ini", ov_cfg_);
                        tray_.apply_config(ov_cfg_);
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else if (active_tab == 4) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("ProfilesPanel", ImVec2(520.0f, 0), true)) {
                    menu::ui::StyledInputText("##p_name", "Nom du profil", prof_name_buf, sizeof(prof_name_buf));
                    menu::ui::StyledInputText("##p_exe", "Executable cible (.exe)", prof_exe_buf, sizeof(prof_exe_buf));
                    if (menu::ui::StyledButton("##p_save", "Sauvegarder Profil INI", ImVec2(-1.0f, 32.0f), true)) {
                        MouseProfile p;
                        p.name = prof_name_buf;
                        p.target_exe = prof_exe_buf;
                        p.dpi = hw_dpi.value_or(1300);
                        p.polling_rate_hz = hw_hz.value_or(1000);
                        pm_.save_profile("profiles", p);
                        pm_.load_all("profiles");
                    }
                    menu::ui::SubtleSeparator(6.0f);
                    for (const auto& pr : pm_.profiles()) {
                        ImGui::Text("- %s (%s) : %u DPI @ %u Hz", pr.name.c_str(),
                            pr.target_exe.empty() ? "Global" : pr.target_exe.c_str(), pr.dpi, pr.polling_rate_hz);
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            } else if (active_tab == 5) {
                // DEBUG CONSOLE
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.sidebarBg));
                if (ImGui::BeginChild("DebugTelemetry", ImVec2(0, 118.0f), true)) {
                    ImGui::Text("Device: %s (PID=0x%04X, DevIdx=%u) | Features: %zu",
                        dev_name.c_str(), dev_.product_id(), dev_.device_index(), dev_.features().size());
                    ImGui::Text("Readback Reel -> Batterie: %s | DPI: %s | Polling: %s | Onboard: %s",
                        bat.valid ? (std::to_string(bat.percentage) + "%").c_str() : "N/A",
                        hw_dpi ? std::to_string(*hw_dpi).c_str() : "N/A",
                        hw_hz ? (std::to_string(*hw_hz) + " Hz").c_str() : "N/A",
                        hw_onboard ? (*hw_onboard ? "ON" : "OFF") : "N/A");
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme.textDim),
                        "Scan Capacites -> Bat:%s DPI:%s Hz:%s Flash(0x8100):%s[%u prof, %u btns, %u sec] Macros:%s RGB:%s FW:%s",
                        caps.has_battery ? "OK" : "-",
                        caps.has_dpi ? "OK" : "-",
                        caps.has_polling ? "OK" : "-",
                        caps.has_onboard ? "OK" : "-", caps.profile_count, caps.button_count, caps.sector_count,
                        caps.has_macros ? "OK" : "-",
                        caps.has_rgb ? "OK" : "-",
                        caps.has_firmware_info ? "OK" : "-");
                    if (menu::ui::StyledButton("##dbg_ref", "Refresh Data", ImVec2(120.0f, 26.0f), true)) {
                        caps = dev_.scan_capabilities();
                        refresh_hw();
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    if (menu::ui::StyledButton("##dbg_hwtest", "Run Hardware Test", ImVec2(145.0f, 26.0f))) {
                        om::run_hardware_test(dev_);
                        refresh_hw();
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    if (menu::ui::StyledButton("##dbg_cpy", "Copy Log", ImVec2(110.0f, 26.0f))) {
                        std::string all;
                        for (const auto& l : Logger::recent_lines()) { all += l; all += "\r\n"; }
                        ImGui::SetClipboardText(all.c_str());
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    if (menu::ui::StyledButton("##dbg_clr", "Clear Log", ImVec2(110.0f, 26.0f), false, true)) {
                        Logger::clear();
                    }
                    ImGui::SameLine(0.0f, 12.0f);
                    bool hid_raw = Logger::is_hid_raw_enabled();
                    if (menu::ui::ToggleSwitch("##dbg_hidraw", "Logs HID_RAW", &hid_raw)) {
                        Logger::set_hid_raw_enabled(hid_raw);
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(theme.listBoxBg));
                if (ImGui::BeginChild("DebugConsoleScroll", ImVec2(0, 0), true)) {
                    ImGui::PushFont(menu::ui::GetFonts().smallFont);
                    for (const auto& line : Logger::recent_lines()) {
                        ImGui::TextUnformatted(line.c_str());
                    }
                    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                        ImGui::SetScrollHereY(1.0f);
                    }
                    ImGui::PopFont();
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        ImGui::End();
        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();
        if (draw_data->DisplaySize.x > 0.0f && draw_data->DisplaySize.y > 0.0f) {
            frame_render(draw_data);
        }
    }

    RECT exit_rc{};
    if (GetWindowRect(hwnd, &exit_rc)) {
        int ew = exit_rc.right - exit_rc.left;
        int eh = exit_rc.bottom - exit_rc.top;
        if (ew >= 720 && eh >= 480) {
            WritePrivateProfileStringA("GUI", "WinW", std::to_string(ew).c_str(), ".\\config.ini");
            WritePrivateProfileStringA("GUI", "WinH", std::to_string(eh).c_str(), ".\\config.ini");
        }
    }
    save_gui_state();
    remapper.uninstall_hook();
    macro_eng.uninstall_hook();
    vkDeviceWaitIdle(g_Device);
    if (g502x_tex.ds) ImGui_ImplVulkan_RemoveTexture(g502x_tex.ds);
    if (g502x_tex.sampler) vkDestroySampler(g_Device, g502x_tex.sampler, nullptr);
    if (g502x_tex.view) vkDestroyImageView(g_Device, g502x_tex.view, nullptr);
    if (g502x_tex.image) vkDestroyImage(g_Device, g502x_tex.image, nullptr);
    if (g502x_tex.memory) vkFreeMemory(g_Device, g502x_tex.memory, nullptr);
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    ImGui_ImplVulkanH_DestroyWindow(g_Instance, g_Device, &g_MainWindowData, nullptr);
    vkDestroyDescriptorPool(g_Device, g_DescriptorPool, nullptr);
    vkDestroyDevice(g_Device, nullptr);
    vkDestroyInstance(g_Instance, nullptr);
    DestroyWindow(hwnd);
    UnregisterClassA(wc.lpszClassName, wc.hInstance);
    return 0;
}

} // namespace om
