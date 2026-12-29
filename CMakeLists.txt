cmake_minimum_required(VERSION 3.20)
project(OpenMouse LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

FetchContent_Declare(
    vulkan_headers
    GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
    GIT_TAG v1.3.296
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    volk
    GIT_REPOSITORY https://github.com/zeux/volk.git
    GIT_TAG vulkan-sdk-1.3.296.0
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.5
    GIT_SHALLOW TRUE
)

set(VOLK_STATIC_DEFINES VK_USE_PLATFORM_WIN32_KHR CACHE STRING "" FORCE)
FetchContent_MakeAvailable(vulkan_headers)
set(VULKAN_HEADERS_INCLUDE_DIR "${vulkan_headers_SOURCE_DIR}/include" CACHE PATH "" FORCE)
FetchContent_MakeAvailable(volk imgui)
target_include_directories(volk PUBLIC "${vulkan_headers_SOURCE_DIR}/include")

if(MSVC)
    add_compile_options(/W3 /utf-8 /EHsc)
    add_definitions(-D_CRT_SECURE_NO_WARNINGS -DNOMINMAX -DWIN32_LEAN_AND_MEAN -DVK_USE_PLATFORM_WIN32_KHR -DIMGUI_IMPL_VULKAN_USE_VOLK)
endif()

add_library(imgui_vk STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui_vk PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${vulkan_headers_SOURCE_DIR}/include
)
target_link_libraries(imgui_vk PUBLIC volk)

add_executable(OpenMouse
    src/main.cpp
    src/platform/win_hid.cpp
    src/core/hidpp.cpp
    src/features/profile_manager.cpp
    src/features/macro_engine.cpp
    src/features/button_remapper.cpp
    src/platform/overlay_tray.cpp
    src/ui/ui_widgets.cpp
    src/ui/vulkan_gui.cpp
    src/api/local_server.cpp
)

target_include_directories(OpenMouse PRIVATE
    src
    ${vulkan_headers_SOURCE_DIR}/include
)

target_link_libraries(OpenMouse PRIVATE
    imgui_vk
    volk
    hid
    setupapi
    user32
    shell32
    gdi32
    winmm
    dwmapi
    ws2_32
)

if(MSVC)
    target_link_options(OpenMouse PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()

add_custom_command(TARGET OpenMouse POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_SOURCE_DIR}/ui"
    "$<TARGET_FILE_DIR:OpenMouse>/ui"
)
