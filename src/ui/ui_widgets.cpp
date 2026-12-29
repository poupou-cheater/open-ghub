#include "ui/ui_widgets.hpp"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>

namespace menu::ui {

namespace {

Theme g_theme{};
Fonts g_fonts{};
std::unordered_map<ImGuiID, float> g_anims;

ImVec4 U32ToVec4(ImU32 c) {
    return ImGui::ColorConvertU32ToFloat4(c);
}

} // namespace

const Theme& GetTheme() { return g_theme; }
const Fonts& GetFonts() { return g_fonts; }

void InitFonts(float dpiScale) {
    ImGuiIO& io = ImGui::GetIO();
    const float s = (dpiScale > 0.5f) ? dpiScale : 1.0f;

    const char* regularPath = "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* boldPath    = "C:\\Windows\\Fonts\\segoeuib.ttf";
    std::error_code ec;
    const bool hasRegular = std::filesystem::exists(regularPath, ec);
    const bool hasBold    = std::filesystem::exists(boldPath, ec);

    if (hasRegular) {
        static const ImWchar kExtendedRanges[] = {
            0x0020, 0x024F,
            0x2000, 0x206F,
            0x2100, 0x21FF,
            0x2500, 0x27BF,
            0,
        };
        g_fonts.regular   = io.Fonts->AddFontFromFileTTF(regularPath, 15.5f * s, nullptr, kExtendedRanges);
        g_fonts.smallFont = io.Fonts->AddFontFromFileTTF(regularPath, 13.0f * s, nullptr, kExtendedRanges);
    }
    if (hasBold) {
        g_fonts.bold  = io.Fonts->AddFontFromFileTTF(boldPath, 17.5f * s);
        g_fonts.title = io.Fonts->AddFontFromFileTTF(boldPath, 24.0f * s);
    } else if (hasRegular) {
        g_fonts.bold  = io.Fonts->AddFontFromFileTTF(regularPath, 17.5f * s);
        g_fonts.title = io.Fonts->AddFontFromFileTTF(regularPath, 24.0f * s);
    }

    if (!g_fonts.regular) g_fonts.regular = io.Fonts->AddFontDefault();
    if (!g_fonts.smallFont) g_fonts.smallFont = g_fonts.regular;
    if (!g_fonts.bold)      g_fonts.bold      = g_fonts.regular;
    if (!g_fonts.title)     g_fonts.title     = g_fonts.bold;

    io.FontDefault = g_fonts.regular;
}

void ApplyTheme() {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowPadding     = ImVec2(12.0f, 12.0f);
    st.FramePadding      = ImVec2(10.0f, 6.0f);
    st.CellPadding       = ImVec2(6.0f, 4.0f);
    st.ItemSpacing       = ImVec2(8.0f, 8.0f);
    st.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    st.ScrollbarSize     = 7.0f;
    st.GrabMinSize       = 10.0f;

    st.WindowRounding    = 12.0f;
    st.ChildRounding     = 10.0f;
    st.FrameRounding     = 7.0f;
    st.PopupRounding     = 8.0f;
    st.ScrollbarRounding = 6.0f;
    st.GrabRounding      = 6.0f;
    st.TabRounding       = 7.0f;

    st.WindowBorderSize  = 1.0f;
    st.ChildBorderSize   = 1.0f;
    st.PopupBorderSize   = 1.0f;
    st.FrameBorderSize   = 1.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text]                 = U32ToVec4(g_theme.text);
    c[ImGuiCol_TextDisabled]         = U32ToVec4(g_theme.textDim);
    c[ImGuiCol_WindowBg]             = U32ToVec4(g_theme.mainBg);
    c[ImGuiCol_ChildBg]              = U32ToVec4(g_theme.sidebarBg);
    c[ImGuiCol_PopupBg]              = U32ToVec4(IM_COL32(22, 22, 26, 250));
    c[ImGuiCol_Border]               = U32ToVec4(g_theme.border);
    c[ImGuiCol_BorderShadow]         = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg]              = U32ToVec4(g_theme.contentBg);
    c[ImGuiCol_FrameBgHovered]       = U32ToVec4(g_theme.cardHover);
    c[ImGuiCol_FrameBgActive]        = U32ToVec4(g_theme.cardSelected);
    c[ImGuiCol_TitleBg]              = U32ToVec4(g_theme.sidebarBg);
    c[ImGuiCol_TitleBgActive]        = U32ToVec4(g_theme.sidebarBg);
    c[ImGuiCol_TitleBgCollapsed]     = U32ToVec4(g_theme.sidebarBg);
    c[ImGuiCol_ScrollbarBg]          = U32ToVec4(IM_COL32(16, 16, 18, 120));
    c[ImGuiCol_ScrollbarGrab]        = U32ToVec4(IM_COL32(60, 60, 72, 220));
    c[ImGuiCol_ScrollbarGrabHovered] = U32ToVec4(g_theme.accent);
    c[ImGuiCol_ScrollbarGrabActive]  = U32ToVec4(g_theme.accentHover);
    c[ImGuiCol_CheckMark]            = U32ToVec4(g_theme.accent);
    c[ImGuiCol_SliderGrab]           = U32ToVec4(g_theme.accent);
    c[ImGuiCol_SliderGrabActive]     = U32ToVec4(g_theme.accentHover);
    c[ImGuiCol_Button]               = U32ToVec4(g_theme.contentBg);
    c[ImGuiCol_ButtonHovered]        = U32ToVec4(g_theme.cardHover);
    c[ImGuiCol_ButtonActive]         = U32ToVec4(g_theme.accent);
    c[ImGuiCol_Header]               = U32ToVec4(g_theme.cardSelected);
    c[ImGuiCol_HeaderHovered]        = U32ToVec4(g_theme.cardHover);
    c[ImGuiCol_HeaderActive]         = U32ToVec4(g_theme.accent);
    c[ImGuiCol_Separator]            = U32ToVec4(g_theme.separator);
    c[ImGuiCol_TextSelectedBg]       = U32ToVec4(IM_COL32(100, 100, 255, 110));
}

ImU32 LerpColor(ImU32 c1, ImU32 c2, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 v1 = ImGui::ColorConvertU32ToFloat4(c1);
    ImVec4 v2 = ImGui::ColorConvertU32ToFloat4(c2);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        v1.x + (v2.x - v1.x) * t,
        v1.y + (v2.y - v1.y) * t,
        v1.z + (v2.z - v1.z) * t,
        v1.w + (v2.w - v1.w) * t
    ));
}

float Animate(ImGuiID id, float target, float speed) {
    float& cur = g_anims[id];
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.1f);
    cur += (target - cur) * std::clamp(dt * speed, 0.0f, 1.0f);
    if (std::fabs(cur - target) < 0.002f) cur = target;
    return cur;
}

bool NavTabButton(const char* id, const char* label, bool active, float height) {
    ImFont* font = active && g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    const float fontSize = font->FontSize;
    const ImVec2 textSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
    const float w = (std::max)(74.0f, textSz.x + 28.0f);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 sz(w, height);
    const bool clicked = ImGui::InvisibleButton(id, sz);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID gid = ImGui::GetItemID();

    const float hoverAnim = Animate(gid, (hovered || active) ? 1.0f : 0.0f, 14.0f);
    const float activeAnim = Animate(gid + 0x9E3779B9u, active ? 1.0f : 0.0f, 14.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pMax(pos.x + sz.x, pos.y + sz.y);

    const ImU32 bg = LerpColor(IM_COL32(24, 24, 28, 255),
                               active ? IM_COL32(36, 36, 48, 255) : IM_COL32(34, 34, 40, 255),
                               hoverAnim);
    const ImU32 brd = LerpColor(g_theme.border,
                                active ? g_theme.accent : IM_COL32(75, 75, 88, 255),
                                active ? 1.0f : hoverAnim);

    dl->AddRectFilled(pos, pMax, bg, 8.0f);
    dl->AddRect(pos, pMax, brd, 8.0f, 0, active ? 1.5f : 1.0f);

    const ImU32 txtCol = LerpColor(g_theme.textDim, g_theme.text, hoverAnim);
    const ImVec2 txtPos(pos.x + (sz.x - textSz.x) * 0.5f, pos.y + (sz.y - textSz.y) * 0.5f);
    dl->AddText(font, fontSize, txtPos, txtCol, label);

    if (activeAnim > 0.02f) {
        const float barW = (sz.x - 14.0f) * activeAnim;
        const float bx0 = pos.x + (sz.x - barW) * 0.5f;
        const float by0 = pMax.y + 3.0f;
        dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + barW, by0 + 2.5f), g_theme.accent, 1.5f);
    }

    return clicked;
}

bool MasterToggleBar(const char* id, bool* value, float width, float height) {
    const float w = (width > 0.0f) ? width : ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 sz(w, height);

    const bool clicked = ImGui::InvisibleButton(id, sz);
    if (clicked) *value = !(*value);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID gid = ImGui::GetItemID();

    const float anim = Animate(gid, *value ? 1.0f : 0.0f, 14.0f);
    const float hov  = Animate(gid + 0x517CC1B7u, hovered ? 1.0f : 0.0f, 14.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pMax(pos.x + sz.x, pos.y + sz.y);

    const ImU32 bgOff = LerpColor(IM_COL32(28, 28, 32, 255), IM_COL32(36, 36, 42, 255), hov);
    const ImU32 bgOn  = LerpColor(IM_COL32(34, 34, 62, 255), IM_COL32(42, 42, 76, 255), hov);
    const ImU32 bg    = LerpColor(bgOff, bgOn, anim);
    const ImU32 brd   = LerpColor(g_theme.border, g_theme.accent, anim);

    dl->AddRectFilled(pos, pMax, bg, 10.0f);
    dl->AddRect(pos, pMax, brd, 10.0f, 0, anim > 0.5f ? 1.5f : 1.0f);

    const float pad = 4.0f;
    const float knobH = sz.y - pad * 2.0f;
    const float knobW = knobH + 4.0f;
    const float knobX = pos.x + pad + (sz.x - pad * 2.0f - knobW) * anim;
    const float knobY = pos.y + pad;
    const ImU32 knobCol = LerpColor(IM_COL32(190, 190, 200, 255), g_theme.accent, anim);
    dl->AddRectFilled(ImVec2(knobX, knobY), ImVec2(knobX + knobW, knobY + knobH), knobCol, 7.0f);

    const char* label = *value ? "enabled" : "disabled";
    ImFont* font = g_fonts.bold ? g_fonts.bold : ImGui::GetFont();
    const ImVec2 tsz = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, label);
    const ImU32 tcol = LerpColor(g_theme.textDim, g_theme.text, anim);
    dl->AddText(font, font->FontSize,
                ImVec2(pos.x + (sz.x - tsz.x) * 0.5f, pos.y + (sz.y - tsz.y) * 0.5f),
                tcol, label);

    return clicked;
}

bool ToggleSwitch(const char* id, const char* label, bool* value) {
    const float fullW = ImGui::GetContentRegionAvail().x;
    const float rowH = 26.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 sz(fullW, rowH);

    const bool clicked = ImGui::InvisibleButton(id, sz);
    if (clicked) *value = !(*value);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID gid = ImGui::GetItemID();

    const float anim = Animate(gid, *value ? 1.0f : 0.0f, 16.0f);
    const float hov  = Animate(gid + 0x2F6E2B1u, hovered ? 1.0f : 0.0f, 16.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 lblCol = LerpColor(g_theme.textDim, g_theme.text, (std::max)(anim, hov * 0.8f));
    const ImVec2 tsz = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(pos.x + 4.0f, pos.y + (rowH - tsz.y) * 0.5f), lblCol, label);

    const float swW = 36.0f;
    const float swH = 18.0f;
    const float sx = pos.x + fullW - swW - 4.0f;
    const float sy = pos.y + (rowH - swH) * 0.5f;

    dl->AddRectFilled(ImVec2(sx, sy), ImVec2(sx + swW, sy + swH), g_theme.listBoxBg, swH * 0.5f);
    if (anim > 0.01f) {
        const ImVec4 ac = U32ToVec4(g_theme.accent);
        const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(ac.x, ac.y, ac.z, anim * 0.18f));
        dl->AddRectFilled(ImVec2(sx, sy), ImVec2(sx + swW, sy + swH), tint, swH * 0.5f);
    }
    const ImU32 borderCol = LerpColor(g_theme.border, g_theme.accent, anim * 0.6f);
    dl->AddRect(ImVec2(sx, sy), ImVec2(sx + swW, sy + swH), borderCol, swH * 0.5f, 0, 1.0f);

    const float knobD = swH - 6.0f;
    const float kx = sx + 3.0f + (swW - knobD - 6.0f) * anim;
    const float ky = sy + 3.0f;
    const ImU32 knobCol = LerpColor(g_theme.textDim, g_theme.accent, anim);
    dl->AddCircleFilled(ImVec2(kx + knobD * 0.5f, ky + knobD * 0.5f), knobD * 0.5f, knobCol);

    return clicked;
}

bool ModernSliderFloat(const char* id, const char* label, float* value, float minVal, float maxVal,
                       const char* fmt, bool centerLabel) {
    (void)centerLabel;
    const float fullW = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (label && label[0]) {
        char valBuf[64]{};
        std::snprintf(valBuf, sizeof(valBuf), fmt, *value);
        const ImVec2 lpos = ImGui::GetCursorScreenPos();
        const ImVec2 vsz = ImGui::CalcTextSize(valBuf);
        const float pillPadX = 6.0f;
        const float pillH = ImGui::GetTextLineHeight() + 2.0f;
        const float pillW = (std::max)(42.0f, vsz.x + pillPadX * 2.0f);
        const ImVec2 pillMin(lpos.x + fullW - pillW - 4.0f, lpos.y);
        const ImVec2 pillMax(lpos.x + fullW - 4.0f, lpos.y + pillH);
        dl->AddText(ImVec2(lpos.x + 4.0f, lpos.y + 1.0f), g_theme.text, label);

        static ImGuiID s_editingSliderId = 0;
        static char s_editBuf[64] = "";
        const ImGuiID editId = ImGui::GetID(id) ^ 0x9E3779B9u;

        if (s_editingSliderId == editId) {
            ImGui::SetCursorScreenPos(pillMin);
            ImGui::SetNextItemWidth(pillW);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, U32ToVec4(g_theme.listBoxBg));
            char inId[64]{};
            std::snprintf(inId, sizeof(inId), "##edit_%s", id);
            if (ImGui::InputText(inId, s_editBuf, sizeof(s_editBuf),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                char* endp = nullptr;
                const float parsed = std::strtof(s_editBuf, &endp);
                if (endp != s_editBuf) {
                    *value = std::clamp(parsed, minVal, maxVal);
                }
                s_editingSliderId = 0;
            }
            if (!ImGui::IsItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsItemHovered()) {
                s_editingSliderId = 0;
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        } else {
            ImGui::SetCursorScreenPos(pillMin);
            char btnId[64]{};
            std::snprintf(btnId, sizeof(btnId), "##valbtn_%s", id);
            if (ImGui::InvisibleButton(btnId, ImVec2(pillW, pillH))) {
                s_editingSliderId = editId;
                std::snprintf(s_editBuf, sizeof(s_editBuf), fmt, *value);
            }
            dl->AddRectFilled(pillMin, pillMax, g_theme.listBoxBg, 4.0f);
            dl->AddText(ImVec2(pillMin.x + (pillW - vsz.x) * 0.5f, lpos.y + 1.0f), g_theme.accent, valBuf);
        }
        ImGui::SetCursorScreenPos(ImVec2(lpos.x, lpos.y + pillH + 3.0f));
    }

    const float sliderH = 20.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(fullW, sliderH));

    bool changed = false;
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    if (active) {
        const float mx = ImGui::GetIO().MousePos.x;
        const float t = std::clamp((mx - pos.x) / (std::max)(1.0f, fullW), 0.0f, 1.0f);
        const float nv = minVal + t * (maxVal - minVal);
        if (nv != *value) {
            *value = nv;
            changed = true;
        }
    }

    const float ratio = std::clamp((*value - minVal) / (std::max)(0.0001f, maxVal - minVal), 0.0f, 1.0f);
    const float trackX0 = pos.x + 4.0f;
    const float trackW = (std::max)(1.0f, fullW - 8.0f);
    const float railH = 8.0f;
    const float railY = pos.y + (sliderH - railH) * 0.5f;

    dl->AddRectFilled(ImVec2(trackX0, railY), ImVec2(trackX0 + trackW, railY + railH),
                      g_theme.listBoxBg, railH * 0.5f);
    if (ratio > 0.002f) {
        dl->AddRectFilled(ImVec2(trackX0, railY), ImVec2(trackX0 + trackW * ratio, railY + railH),
                          g_theme.accent, railH * 0.5f);
    }

    const float knobR = (hovered || active) ? 7.5f : 6.5f;
    const float kx = std::clamp(pos.x + fullW * ratio, pos.x + knobR, pos.x + fullW - knobR);
    const float ky = pos.y + sliderH * 0.5f;
    dl->AddCircleFilled(ImVec2(kx, ky), knobR, IM_COL32(255, 255, 255, 255));
    dl->AddCircle(ImVec2(kx, ky), knobR, g_theme.accent, 0, 1.8f);

    return changed;
}

bool ModernSliderInt(const char* id, const char* label, int* value, int minVal, int maxVal, const char* fmt) {
    (void)fmt;
    float f = static_cast<float>(*value);
    const bool ch = ModernSliderFloat(id, label, &f, static_cast<float>(minVal), static_cast<float>(maxVal), "%.0f", false);
    const int iv = static_cast<int>(std::lround(f));
    if (iv != *value) {
        *value = iv;
        return true;
    }
    return ch;
}

bool StyledButton(const char* id, const char* label, const ImVec2& size, bool selected, bool danger) {
    ImVec2 sz = size;
    if (sz.x <= 0.0f) sz.x = ImGui::GetContentRegionAvail().x;
    if (sz.y <= 0.0f) sz.y = 30.0f;

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, sz);
    const bool hovered = ImGui::IsItemHovered();
    const ImGuiID gid = ImGui::GetItemID();

    const float anim = Animate(gid, (hovered || selected) ? 1.0f : 0.0f, 15.0f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pMax(pos.x + sz.x, pos.y + sz.y);

    ImU32 baseCol  = g_theme.contentBg;
    ImU32 hoverCol = danger ? IM_COL32(160, 48, 48, 255) : IM_COL32(52, 52, 62, 255);
    ImU32 bg       = selected ? g_theme.accent : LerpColor(baseCol, hoverCol, anim);
    ImU32 brd      = selected ? g_theme.accentHover : LerpColor(g_theme.border, danger ? g_theme.red : g_theme.accent, anim);

    dl->AddRectFilled(pos, pMax, bg, 7.0f);
    dl->AddRect(pos, pMax, brd, 7.0f, 0, 1.0f);

    const ImVec2 tsz = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(pos.x + (sz.x - tsz.x) * 0.5f, pos.y + (sz.y - tsz.y) * 0.5f),
                g_theme.text, label);

    return clicked;
}

static bool SegmentedControlN(const char* id, const char* const* labels, int count,
                              int* currentIdx, float width, float height) {
    const float w = (width > 0.0f) ? width : ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + height), g_theme.listBoxBg, 8.0f);
    dl->AddRect(pos, ImVec2(pos.x + w, pos.y + height), g_theme.border, 8.0f, 0, 1.0f);

    const float pad = 3.0f;
    const float segW = (w - pad * 2.0f) / static_cast<float>(count);
    const float segH = height - pad * 2.0f;
    bool changed = false;

    for (int i = 0; i < count; ++i) {
        const ImVec2 sp(pos.x + pad + segW * i, pos.y + pad);
        ImGui::SetCursorScreenPos(sp);
        char sid[64]{};
        std::snprintf(sid, sizeof(sid), "%s_%d", id, i);
        const bool clicked = ImGui::InvisibleButton(sid, ImVec2(segW, segH));
        const bool hovered = ImGui::IsItemHovered();
        const bool sel = (*currentIdx == i);
        if (clicked && !sel) {
            *currentIdx = i;
            changed = true;
        }
        const float anim = Animate(ImGui::GetItemID(), (sel || hovered) ? 1.0f : 0.0f, 16.0f);
        if (sel) {
            dl->AddRectFilled(sp, ImVec2(sp.x + segW, sp.y + segH), g_theme.accent, 6.0f);
        } else if (anim > 0.02f) {
            dl->AddRectFilled(sp, ImVec2(sp.x + segW, sp.y + segH),
                              LerpColor(IM_COL32(0, 0, 0, 0), IM_COL32(42, 42, 52, 255), anim), 6.0f);
        }
        const ImVec2 tsz = ImGui::CalcTextSize(labels[i]);
        const ImU32 tcol = sel ? g_theme.text : LerpColor(g_theme.textDim, g_theme.text, anim);
        dl->AddText(ImVec2(sp.x + (segW - tsz.x) * 0.5f, sp.y + (segH - tsz.y) * 0.5f), tcol, labels[i]);
    }

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height + ImGui::GetStyle().ItemSpacing.y));
    return changed;
}

bool SegmentedControl3(const char* id, const char* opt0, const char* opt1, const char* opt2,
                       int* currentIdx, float width, float height) {
    const char* labels[3] = {opt0, opt1, opt2};
    return SegmentedControlN(id, labels, 3, currentIdx, width, height);
}

bool SegmentedControl4(const char* id, const char* opt0, const char* opt1, const char* opt2, const char* opt3,
                       int* currentIdx, float width, float height) {
    const char* labels[4] = {opt0, opt1, opt2, opt3};
    return SegmentedControlN(id, labels, 4, currentIdx, width, height);
}

bool StyledInputText(const char* id, const char* hint, char* buf, size_t bufSize, float width) {
    if (width > 0.0f) ImGui::SetNextItemWidth(width);
    else ImGui::SetNextItemWidth(-1.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, U32ToVec4(g_theme.contentBg));
    ImGui::PushStyleColor(ImGuiCol_Border, U32ToVec4(g_theme.border));
    const bool changed = ImGui::InputTextWithHint(id, hint, buf, bufSize);
    ImGui::PopStyleColor(2);
    return changed;
}

bool SidebarRowButton(const char* id, const char* label, bool selected, bool equippedDot, float height) {
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 sz(w, height);

    const bool clicked = ImGui::InvisibleButton(id, sz);
    const bool hovered = ImGui::IsItemHovered();
    const float anim = Animate(ImGui::GetItemID(), (hovered || selected) ? 1.0f : 0.0f, 16.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pMax(pos.x + sz.x, pos.y + sz.y);

    if (selected || anim > 0.01f) {
        const ImU32 bg = selected
            ? IM_COL32(42, 42, 54, 255)
            : LerpColor(IM_COL32(0, 0, 0, 0), IM_COL32(32, 32, 40, 255), anim);
        dl->AddRectFilled(pos, pMax, bg, 6.0f);
    }

    if (selected) {
        dl->AddRectFilled(ImVec2(pos.x + 2.0f, pos.y + 6.0f),
                          ImVec2(pos.x + 5.0f, pMax.y - 6.0f),
                          g_theme.accent, 1.5f);
    }

    const ImU32 txtCol = selected ? g_theme.text : LerpColor(g_theme.textDim, g_theme.text, anim);
    const ImVec2 tsz = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(pos.x + 12.0f, pos.y + (sz.y - tsz.y) * 0.5f), txtCol, label);

    if (equippedDot) {
        dl->AddCircleFilled(ImVec2(pMax.x - 10.0f, pos.y + sz.y * 0.5f), 3.5f, g_theme.green);
    }

    return clicked;
}

void SubtleSeparator(float padY) {
    ImGui::Dummy(ImVec2(0.0f, padY));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + w, p.y), g_theme.separator, 1.0f);
    ImGui::Dummy(ImVec2(0.0f, padY));
}

bool ModernColorEdit4(const char* id, const char* label, float col[4]) {
    const float w = ImGui::GetContentRegionAvail().x;
    const float rowH = 26.0f;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float swatchW = 38.0f;
    const float swatchH = 18.0f;
    const ImVec2 swatchPos(pos.x + w - swatchW - 4.0f, pos.y + (rowH - swatchH) * 0.5f);

    if (label && label[0]) {
        const ImVec2 tsz = ImGui::CalcTextSize(label);
        dl->AddText(ImVec2(pos.x + 4.0f, pos.y + (rowH - tsz.y) * 0.5f), g_theme.text, label);
    }

    ImGui::SetCursorScreenPos(swatchPos);
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(swatchW, swatchH));
    const bool hovered = ImGui::IsItemHovered();
    const float hov = Animate(ImGui::GetItemID(), hovered ? 1.0f : 0.0f, 16.0f);

    const ImU32 fillCol = ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], col[3]));
    const ImU32 borderCol = LerpColor(g_theme.border, g_theme.accent, hov);
    dl->AddRectFilled(swatchPos, ImVec2(swatchPos.x + swatchW, swatchPos.y + swatchH), IM_COL32(36, 36, 42, 255), 5.0f);
    dl->AddRectFilled(swatchPos, ImVec2(swatchPos.x + swatchW, swatchPos.y + swatchH), fillCol, 5.0f);
    dl->AddRect(swatchPos, ImVec2(swatchPos.x + swatchW, swatchPos.y + swatchH), borderCol, 5.0f, 0, 1.2f);

    char popId[96]{};
    std::snprintf(popId, sizeof(popId), "%s_popup", id);
    if (clicked) ImGui::OpenPopup(popId);

    bool changed = false;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, U32ToVec4(g_theme.sidebarBg));
    ImGui::PushStyleColor(ImGuiCol_Border, U32ToVec4(g_theme.border));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    if (ImGui::BeginPopup(popId)) {
        char pickerId[96]{};
        std::snprintf(pickerId, sizeof(pickerId), "%s_picker", id);
        if (ImGui::ColorPicker4(pickerId, col,
                                ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel |
                                ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview |
                                ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_PickerHueBar)) {
            changed = true;
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + rowH + ImGui::GetStyle().ItemSpacing.y));
    return changed;
}

} // namespace menu::ui
