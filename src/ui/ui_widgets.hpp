#pragma once

#include <imgui.h>
#include <string>

namespace menu::ui {

struct Theme {
    ImU32 mainBg       = IM_COL32(12, 12, 12, 250);
    ImU32 sidebarBg    = IM_COL32(20, 20, 20, 255);
    ImU32 contentBg    = IM_COL32(30, 30, 30, 255);
    ImU32 cardHover    = IM_COL32(38, 38, 44, 255);
    ImU32 cardSelected = IM_COL32(44, 44, 54, 255);
    ImU32 listBoxBg    = IM_COL32(16, 16, 18, 255);
    ImU32 border       = IM_COL32(45, 45, 45, 255);
    ImU32 borderSubtle = IM_COL32(38, 38, 44, 255);
    ImU32 separator    = IM_COL32(40, 40, 40, 255);
    ImU32 accent       = IM_COL32(100, 100, 255, 255);
    ImU32 accentHover  = IM_COL32(124, 124, 255, 255);
    ImU32 accentDim    = IM_COL32(100, 100, 255, 55);
    ImU32 text         = IM_COL32(255, 255, 255, 255);
    ImU32 textDim      = IM_COL32(150, 150, 150, 255);
    ImU32 green        = IM_COL32(80, 220, 100, 255);
    ImU32 red          = IM_COL32(235, 75, 75, 255);
};

struct Fonts {
    ImFont* regular   = nullptr;
    ImFont* bold      = nullptr;
    ImFont* smallFont = nullptr;
    ImFont* title     = nullptr;
};

const Theme& GetTheme();
const Fonts& GetFonts();

void InitFonts(float dpiScale = 1.0f);
void ApplyTheme();

ImU32 LerpColor(ImU32 c1, ImU32 c2, float t);
float Animate(ImGuiID id, float target, float speed = 12.0f);

bool NavTabButton(const char* id, const char* label, bool active, float height = 34.0f);
bool MasterToggleBar(const char* id, bool* value, float width = -1.0f, float height = 38.0f);
bool ToggleSwitch(const char* id, const char* label, bool* value);
bool ModernSliderFloat(const char* id, const char* label, float* value, float minVal, float maxVal,
                       const char* fmt = "%.2f", bool centerLabel = false);
bool ModernSliderInt(const char* id, const char* label, int* value, int minVal, int maxVal,
                     const char* fmt = "%d");
bool ModernColorEdit4(const char* id, const char* label, float col[4]);
bool StyledButton(const char* id, const char* label, const ImVec2& size = ImVec2(0, 30.0f),
                  bool selected = false, bool danger = false);
bool SegmentedControl3(const char* id, const char* opt0, const char* opt1, const char* opt2,
                       int* currentIdx, float width = -1.0f, float height = 32.0f);
bool SegmentedControl4(const char* id, const char* opt0, const char* opt1, const char* opt2, const char* opt3,
                       int* currentIdx, float width = -1.0f, float height = 32.0f);
bool StyledInputText(const char* id, const char* hint, char* buf, size_t bufSize, float width = -1.0f);
bool SidebarRowButton(const char* id, const char* label, bool selected, bool equippedDot = false,
                      float height = 30.0f);
void SubtleSeparator(float padY = 6.0f);

} // namespace menu::ui
