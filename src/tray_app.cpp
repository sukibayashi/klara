#include "tray_app.h"
#include "ui_glyphs.h"

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <imm.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace audiohub {

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR TIMER_GAME_POLL = 1001;
constexpr UINT_PTR TIMER_MIC_RETRY = 1002;
constexpr UINT_PTR TIMER_GAME_DEBOUNCE = 1003;

enum TrayMenuId : int {
    IDM_OPEN_WINDOW = 3001,
    IDM_MODE_OFF,
    IDM_MODE_AUTO,
    IDM_MODE_NORMAL,
    IDM_MODE_GAME,
    IDM_TOGGLE_MIC,
    IDM_TOGGLE_MONITOR,
    IDM_TOGGLE_AI,
    IDM_TOGGLE_FX,
    IDM_FUN_BASE = 3100, // 3100..3107
    IDM_TOGGLE_AUTORUN = 3199,
    IDM_TOGGLE_THEME = 3200,
    IDM_SWITCH_LANG,
    IDM_EXIT
};

struct ThemePalette {
    ImVec4 winBg;
    ImVec4 headerBg;
    ImVec4 cardBg;
    ImVec4 cardSubBg;
    ImVec4 cardBorder;
    ImVec4 inputBg;
    ImVec4 inputHover;
    ImVec4 textPrimary;
    ImVec4 textSecondary;

    // High-contrast, high-saturation interactive accent colors
    ImVec4 accent;
    ImVec4 accentHover;
    ImVec4 accentActive;

    ImVec4 accentOrange;
    ImVec4 accentOrangeHover;
    ImVec4 accentOrangeActive;

    ImVec4 accentGreen;
    ImVec4 accentGreenHover;
    ImVec4 accentGreenActive;

    ImVec4 accentDanger;
    ImVec4 accentDangerHover;
    ImVec4 accentDangerActive;

    ImVec4 graphBg;
    ImVec4 graphGrid;
    ImVec4 graphZero;
    ImVec4 scrollBg;
    ImVec4 scrollGrab;
};

ThemePalette getTheme(bool dark) {
    if (dark) {
        // Eye-friendly Apple macOS / Linear Obsidian Slate (warm soft contrast, zero glare, high-legibility secondary text!)
        return {
            ImVec4(0.078f, 0.090f, 0.122f, 1.0f), // #14171F winBg (calm slate, never harsh pitch-black)
            ImVec4(0.110f, 0.125f, 0.169f, 1.0f), // #1C202B headerBg
            ImVec4(0.110f, 0.125f, 0.169f, 1.0f), // #1C202B cardBg
            ImVec4(0.090f, 0.106f, 0.141f, 1.0f), // #171B24 cardSubBg
            ImVec4(1.000f, 1.000f, 1.000f, 0.090f), // crisp subtle hairline border
            ImVec4(0.145f, 0.165f, 0.220f, 1.0f), // #252A38 inputBg
            ImVec4(0.184f, 0.212f, 0.278f, 1.0f), // #2F3647 inputHover
            ImVec4(0.910f, 0.925f, 0.957f, 1.0f), // #E8ECF4 textPrimary (soft warm white, zero glare!)
            ImVec4(0.659f, 0.706f, 0.784f, 1.0f), // #A8B4C8 textSecondary (WCAG AA >= 5.5:1!)

            ImVec4(0.220f, 0.600f, 1.000f, 1.0f), // #3899FF gentle vivid Apple Blue
            ImVec4(0.353f, 0.678f, 1.000f, 1.0f), // hover
            ImVec4(0.129f, 0.502f, 0.929f, 1.0f), // active

            ImVec4(1.000f, 0.655f, 0.149f, 1.0f), // #FFA726 warm readable orange
            ImVec4(1.000f, 0.741f, 0.349f, 1.0f), // hover
            ImVec4(0.902f, 0.541f, 0.059f, 1.0f), // active

            ImVec4(0.247f, 0.839f, 0.427f, 1.0f), // #3FD66D readable Apple Green
            ImVec4(0.369f, 0.890f, 0.525f, 1.0f), // hover
            ImVec4(0.173f, 0.718f, 0.341f, 1.0f), // active

            ImVec4(1.000f, 0.369f, 0.341f, 1.0f), // #FF5E57 clear Apple Red
            ImVec4(1.000f, 0.490f, 0.467f, 1.0f), // hover
            ImVec4(0.878f, 0.251f, 0.224f, 1.0f), // active

            ImVec4(0.090f, 0.106f, 0.141f, 1.0f), // #171B24 graphBg
            ImVec4(1.000f, 1.000f, 1.000f, 0.080f), // crisp visible graphGrid
            ImVec4(1.000f, 1.000f, 1.000f, 0.220f), // clear graphZero
            ImVec4(0.078f, 0.090f, 0.122f, 0.0f),
            ImVec4(0.380f, 0.435f, 0.535f, 0.80f)
        };
    }
    // Apple macOS Ceramic White (OKLCH-harmonized cool ceramic — zero pure #fff glare, soft depth!)
    return {
        ImVec4(0.949f, 0.957f, 0.973f, 1.0f), // #F2F4F8 winBg (cool ceramic canvas)
        ImVec4(0.988f, 0.992f, 1.000f, 1.0f), // #FCFDFF headerBg (lifted ceramic)
        ImVec4(0.988f, 0.992f, 1.000f, 1.0f), // #FCFDFF cardBg (lifted ceramic)
        ImVec4(0.953f, 0.965f, 0.980f, 1.0f), // #F3F6FA cardSubBg (soft recessed well)
        ImVec4(0.059f, 0.090f, 0.165f, 0.065f), // whisper-thin hairline border (kills 1px cage!)
        ImVec4(0.925f, 0.937f, 0.961f, 1.0f), // #ECEFF5 inputBg (soft macOS pill fill)
        ImVec4(0.886f, 0.906f, 0.945f, 1.0f), // #E2E7F1 inputHover
        ImVec4(0.075f, 0.094f, 0.133f, 1.0f), // #131822 textPrimary (crisp obsidian ink)
        ImVec4(0.392f, 0.439f, 0.518f, 1.0f), // #647084 textSecondary (calm slate)

        ImVec4(0.000f, 0.478f, 1.000f, 1.0f), // #007AFF Apple System Blue
        ImVec4(0.000f, 0.400f, 0.878f, 1.0f), // #0066E0 hover
        ImVec4(0.000f, 0.322f, 0.722f, 1.0f), // #0052B8 active

        ImVec4(0.961f, 0.486f, 0.000f, 1.0f), // #F57C00 Refined Focus Orange
        ImVec4(0.878f, 0.431f, 0.000f, 1.0f), // hover
        ImVec4(0.753f, 0.357f, 0.000f, 1.0f), // active

        ImVec4(0.133f, 0.694f, 0.357f, 1.0f), // #22B15B Apple System Green
        ImVec4(0.106f, 0.608f, 0.306f, 1.0f), // hover
        ImVec4(0.082f, 0.514f, 0.255f, 1.0f), // active

        ImVec4(0.898f, 0.224f, 0.208f, 1.0f), // #E53935 Apple System Red
        ImVec4(0.820f, 0.180f, 0.165f, 1.0f), // hover
        ImVec4(0.710f, 0.137f, 0.125f, 1.0f), // active

        ImVec4(0.953f, 0.965f, 0.980f, 1.0f), // #F3F6FA graphBg (seamless recessed well)
        ImVec4(0.059f, 0.090f, 0.165f, 0.060f), // whisper-thin graphGrid
        ImVec4(0.059f, 0.090f, 0.165f, 0.165f), // calm graphZero
        ImVec4(0.949f, 0.957f, 0.973f, 0.0f),
        ImVec4(0.680f, 0.725f, 0.800f, 0.72f)
    };
}

// Soft multi-layer Apple macOS elevation shadow (replaces heavy 1px borders!)
void drawSoftCardShadow(ImDrawList* dl, const ImVec2& pMin, const ImVec2& pMax, float rounding, bool isDark, float scale) {
    if (isDark) {
        dl->AddRectFilled(ImVec2(pMin.x - 1.0f * scale, pMin.y + 2.0f * scale),
                          ImVec2(pMax.x + 1.0f * scale, pMax.y + 4.0f * scale),
                          IM_COL32(0, 0, 0, 55), rounding + 1.0f);
        return;
    }
    // 3-layer ultra-soft diffuse drop shadow (authentic macOS elevated card look)
    const float r = rounding;
    dl->AddRectFilled(ImVec2(pMin.x - 1.0f * scale, pMin.y + 1.0f * scale),
                      ImVec2(pMax.x + 1.0f * scale, pMax.y + 2.5f * scale),
                      IM_COL32(15, 23, 42, 11), r + 1.0f * scale);
    dl->AddRectFilled(ImVec2(pMin.x - 2.5f * scale, pMin.y + 3.0f * scale),
                      ImVec2(pMax.x + 2.5f * scale, pMax.y + 5.5f * scale),
                      IM_COL32(15, 23, 42, 7), r + 2.5f * scale);
    dl->AddRectFilled(ImVec2(pMin.x - 4.0f * scale, pMin.y + 5.0f * scale),
                      ImVec2(pMax.x + 4.0f * scale, pMax.y + 9.0f * scale),
                      IM_COL32(15, 23, 42, 4), r + 4.0f * scale);
}

// True per-vertex GPU vertical gradient quad (Apple Stocks / Logic Pro curve glow with ZERO seams!)
void addVertGradientQuad(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, float zeroY, ImU32 colTop, ImU32 colBot) {
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    const ImDrawIdx idxBase = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimReserve(6, 4);
    dl->PrimWriteVtx(p0, uv, colTop);
    dl->PrimWriteVtx(p1, uv, colTop);
    dl->PrimWriteVtx(ImVec2(p1.x, zeroY), uv, colBot);
    dl->PrimWriteVtx(ImVec2(p0.x, zeroY), uv, colBot);
    dl->PrimWriteIdx(idxBase + 0); dl->PrimWriteIdx(idxBase + 1); dl->PrimWriteIdx(idxBase + 2);
    dl->PrimWriteIdx(idxBase + 0); dl->PrimWriteIdx(idxBase + 2); dl->PrimWriteIdx(idxBase + 3);
}

// Mathematically symmetric vector Klara headphone emblem (centered around exact (cx, cy))
void drawKlaraEmblem(ImDrawList* dl, float cx, float cy, float radius, ImU32 bgCol) {
    dl->AddCircleFilled(ImVec2(cx, cy), radius, bgCol, 32);
    const float arcR = radius * 0.50f;
    const float arcY = cy + radius * 0.04f;
    const float strokeW = std::max(1.4f, radius * 0.165f);
    dl->PathClear();
    dl->PathArcTo(ImVec2(cx, arcY), arcR, 3.14159265f, 6.28318530f, 20);
    dl->PathStroke(IM_COL32(255, 255, 255, 245), ImDrawFlags_None, strokeW);

    const float cupW = radius * 0.25f;
    const float cupH = radius * 0.44f;
    const float cupTop = arcY - radius * 0.04f;
    const float cupRad = std::max(1.0f, cupW * 0.48f);
    const float cupOff = arcR;
    dl->AddRectFilled(ImVec2(cx - cupOff - cupW * 0.42f, cupTop),
                      ImVec2(cx - cupOff + cupW * 0.58f, cupTop + cupH),
                      IM_COL32(255, 255, 255, 255), cupRad);
    dl->AddRectFilled(ImVec2(cx + cupOff - cupW * 0.58f, cupTop),
                      ImVec2(cx + cupOff + cupW * 0.42f, cupTop + cupH),
                      IM_COL32(255, 255, 255, 255), cupRad);
}

// Crisp macOS rounded menu item (S(6) rounded blue highlight pill + optional vector checkmark, ZERO sharp-corner boxes!)
bool drawAppleMenuItem(const char* id, const char* label, bool selected, float width,
                       const ThemePalette& th, bool isDark, float scale, bool showCheck = false) {
    const float rowH = std::round(30.0f * scale);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(id, ImVec2(width, rowH));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    if (hovered || selected || active) {
        float bgA = active ? (isDark ? 0.34f : 0.24f)
                           : (hovered ? (isDark ? 0.24f : 0.16f) : (isDark ? 0.16f : 0.11f));
        dl->AddRectFilled(p, ImVec2(p.x + width, p.y + rowH),
                          ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, bgA)),
                          std::round(6.0f * scale));
    }

    const float padL = std::round(10.0f * scale);
    const float padR = showCheck ? std::round(26.0f * scale) : std::round(10.0f * scale);
    ImVec2 tSz = ImGui::CalcTextSize(label);
    const float ty = std::floor(p.y + (rowH - tSz.y) * 0.5f);
    ImVec4 tCol = (selected && !hovered) ? th.accent : th.textPrimary;
    dl->PushClipRect(ImVec2(p.x + padL, p.y), ImVec2(p.x + width - padR, p.y + rowH), true);
    dl->AddText(ImVec2(p.x + padL, ty), ImGui::GetColorU32(tCol), label);
    dl->PopClipRect();

    if (showCheck && selected) {
        const float cx = p.x + width - std::round(14.0f * scale);
        const float cy = p.y + rowH * 0.5f;
        const ImU32 ckCol = ImGui::GetColorU32(th.accent);
        const float st = std::max(1.4f, 1.5f * scale);
        dl->AddLine(ImVec2(cx - 3.6f * scale, cy + 0.2f * scale), ImVec2(cx - 1.0f * scale, cy + 3.0f * scale), ckCol, st);
        dl->AddLine(ImVec2(cx - 1.0f * scale, cy + 3.0f * scale), ImVec2(cx + 4.0f * scale, cy - 3.0f * scale), ckCol, st);
    }
    return clicked;
}

// Unified Apple macOS Dropdown:
// - Seamless single-tone rounded pill (ZERO split right-box, ZERO clunky black triangle!)
// - Delicate SF-style vector down chevron
// - Auto-flips upward near window bottom with generous padding & S(6) rounded blue selection highlights!
bool drawAppleDropdown(const char* id, const char* previewText,
                       const std::vector<std::string>& items, int currentIdx,
                       float width, float height,
                       const ThemePalette& th, bool isDark, float scale,
                       int& outNewIdx) {
    outNewIdx = currentIdx;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::string popId = std::string(id) + "_pop";

    static std::unordered_map<std::string, ImVec2> sAnchorPos;
    static std::unordered_map<std::string, float>  sAnchorW;
    static std::unordered_map<std::string, bool>   sOpenUp;

    bool isOpen = ImGui::IsPopupOpen(popId.c_str());
    bool clicked = ImGui::InvisibleButton(id, ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    const float rad = std::round(8.0f * scale);
    ImVec4 bg = (active || isOpen) ? th.inputHover : (hovered ? th.inputHover : th.inputBg);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(bg), rad);
    if (isOpen) {
        dl->AddRect(p, ImVec2(p.x + width, p.y + height),
                    ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, isDark ? 0.55f : 0.48f)),
                    rad, 0, 1.2f);
    }

    const float padL = std::round(10.0f * scale);
    const float chevZoneW = std::round(24.0f * scale);
    const float availTxtW = std::max(10.0f, width - padL - chevZoneW);
    std::string disp = previewText ? previewText : "";
    if (ImGui::CalcTextSize(disp.c_str()).x > availTxtW) {
        // Clip cleanly with ellipsis
        const float ellW = ImGui::CalcTextSize("...").x;
        std::string cut;
        size_t i = 0;
        while (i < disp.size()) {
            size_t len = 1;
            unsigned char ch = static_cast<unsigned char>(disp[i]);
            if ((ch & 0xE0) == 0xC0) len = 2;
            else if ((ch & 0xF0) == 0xE0) len = 3;
            else if ((ch & 0xF8) == 0xF0) len = 4;
            if (i + len > disp.size()) len = disp.size() - i;
            std::string next = cut + disp.substr(i, len);
            if (ImGui::CalcTextSize(next.c_str()).x + ellW > availTxtW) break;
            cut = std::move(next);
            i += len;
        }
        disp = cut + "...";
    }
    ImVec2 tSz = ImGui::CalcTextSize(disp.c_str());
    dl->PushClipRect(ImVec2(p.x + padL, p.y), ImVec2(p.x + width - chevZoneW, p.y + height), true);
    dl->AddText(ImVec2(p.x + padL, std::floor(p.y + (height - tSz.y) * 0.5f)), ImGui::GetColorU32(th.textPrimary), disp.c_str());
    dl->PopClipRect();

    // Crisp Apple SF-style vector chevron (rotates cleanly when open!)
    const float cx = p.x + width - std::round(13.0f * scale);
    const float cy = p.y + height * 0.5f + (isOpen ? -0.5f : 0.5f) * scale;
    const ImU32 chevCol = ImGui::GetColorU32(isOpen ? th.accent : th.textSecondary);
    const float st = std::max(1.3f, 1.35f * scale);
    const float dx = 3.4f * scale;
    const float dy = 1.8f * scale;
    if (isOpen) {
        dl->AddLine(ImVec2(cx - dx, cy + dy), ImVec2(cx, cy - dy), chevCol, st);
        dl->AddLine(ImVec2(cx, cy - dy), ImVec2(cx + dx, cy + dy), chevCol, st);
    } else {
        dl->AddLine(ImVec2(cx - dx, cy - dy), ImVec2(cx, cy + dy), chevCol, st);
        dl->AddLine(ImVec2(cx, cy + dy), ImVec2(cx + dx, cy - dy), chevCol, st);
    }

    if (clicked) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const float estItemH = std::round(30.0f * scale) + std::round(2.0f * scale);
        const float estPopH = std::min(std::round(280.0f * scale),
                                       static_cast<float>(items.size()) * estItemH + std::round(18.0f * scale));
        bool flipUp = (p.y + height + std::round(6.0f * scale) + estPopH > vp->Pos.y + vp->Size.y - std::round(12.0f * scale)) &&
                      (p.y - estPopH > vp->Pos.y + std::round(12.0f * scale));
        sOpenUp[popId] = flipUp;
        sAnchorPos[popId] = flipUp ? ImVec2(p.x, p.y - std::round(5.0f * scale))
                                   : ImVec2(p.x, p.y + height + std::round(5.0f * scale));
        float maxW = width;
        for (const auto& it : items) {
            float iw = ImGui::CalcTextSize(it.c_str()).x + std::round(48.0f * scale);
            if (iw > maxW) maxW = iw;
        }
        sAnchorW[popId] = std::min(maxW, vp->Size.x * 0.48f);
        ImGui::OpenPopup(popId.c_str());
    }

    bool changed = false;
    if (ImGui::IsPopupOpen(popId.c_str())) {
        ImVec2 anc = sAnchorPos[popId];
        float popW = sAnchorW[popId];
        bool up = sOpenUp[popId];
        const float maxPopH = std::round(280.0f * scale);
        const float estItemH = std::round(30.0f * scale) + std::round(2.0f * scale);
        const float wantH = std::min(maxPopH, static_cast<float>(items.size()) * estItemH + std::round(16.0f * scale));

        ImGui::SetNextWindowPos(anc, ImGuiCond_Always, up ? ImVec2(0.0f, 1.0f) : ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(popW, wantH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(7.0f * scale), std::round(7.0f * scale)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, std::round(2.0f * scale)));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, std::round(10.0f * scale));
        if (ImGui::BeginPopup(popId.c_str(), ImGuiWindowFlags_NoMove)) {
            const float itemW = ImGui::GetContentRegionAvail().x;
            for (size_t i = 0; i < items.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (drawAppleMenuItem("##ddItem", items[i].c_str(), static_cast<int>(i) == currentIdx,
                                      itemW, th, isDark, scale, true)) {
                    outNewIdx = static_cast<int>(i);
                    changed = true;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(3);
    }
    return changed;
}

// Apple-style calm tinted status pill (soft translucent fill + optional glowing dot + crisp tinted text!)
bool drawSoftStatusPill(const char* id, const char* label, const ImVec2& size,
                        const ImVec4& accentCol, bool isDark, float scale,
                        bool showDot = true, const ImVec4* hoverOverrideCol = nullptr) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();

    ImVec4 c = (hovered && hoverOverrideCol) ? *hoverOverrideCol : accentCol;
    float bgA = isDark ? (active ? 0.28f : (hovered ? 0.22f : 0.15f))
                       : (active ? 0.20f : (hovered ? 0.16f : 0.105f));
    float bdA = isDark ? (hovered ? 0.34f : 0.20f) : (hovered ? 0.24f : 0.14f);
    float rad = std::round(8.0f * scale);

    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                      ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, bgA)), rad);
    dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y),
                ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, bdA)), rad, 0, 1.0f);

    // Darken text slightly in Light mode for >= 6:1 crisp legibility on tinted background
    ImVec4 txtCol = isDark ? ImVec4(std::min(1.0f, c.x * 0.85f + 0.25f),
                                    std::min(1.0f, c.y * 0.85f + 0.25f),
                                    std::min(1.0f, c.z * 0.85f + 0.25f), 1.0f)
                           : ImVec4(c.x * 0.72f, c.y * 0.72f, c.z * 0.72f, 1.0f);
    ImVec2 tsz = ImGui::CalcTextSize(label);
    const float dotR = showDot ? std::round(3.4f * scale) : 0.0f;
    const float dotGap = showDot ? std::round(6.5f * scale) : 0.0f;
    const float contentW = (showDot ? (dotR * 2.0f + dotGap) : 0.0f) + tsz.x;
    const float startX = std::floor(p.x + (size.x - contentW) * 0.5f);
    const float cy = p.y + size.y * 0.5f;

    if (showDot) {
        dl->AddCircleFilled(ImVec2(startX + dotR, cy), dotR + std::round(2.0f * scale),
                            ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, 0.24f)), 16);
        dl->AddCircleFilled(ImVec2(startX + dotR, cy), dotR, ImGui::GetColorU32(c), 16);
    }
    dl->AddText(ImVec2(startX + (showDot ? (dotR * 2.0f + dotGap) : 0.0f),
                       std::floor(cy - tsz.y * 0.5f)),
                ImGui::GetColorU32(txtCol), label);
    return clicked;
}

// Authentic macOS Sonoma Segmented Control with ease-out sliding elevated thumb!
int drawSegmentedControl(const char* id, const char* const* labels, int count, int currentIdx,
                         float& animPos, float width, float height,
                         const ThemePalette& th, bool isDark, float scale,
                         const ImVec4& activeTextCol) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rad = std::round(10.0f * scale);
    const float pad = std::round(3.0f * scale);
    const float segW = (width - pad * 2.0f) / static_cast<float>(count);
    const float innerH = height - pad * 2.0f;

    // Ease-out exponential glide (Emil Kowalski ~120ms tactile settle)
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    float target = static_cast<float>(currentIdx);
    animPos += (target - animPos) * (1.0f - std::exp(-20.0f * dt));
    if (std::fabs(target - animPos) < 0.004f) animPos = target;

    // Recessed capsule track
    ImVec4 trackCol = isDark ? ImVec4(0.055f, 0.071f, 0.102f, 1.0f) : ImVec4(0.902f, 0.918f, 0.949f, 1.0f);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(trackCol), rad);

    // Subtle vertical dividers between non-adjacent inactive segments
    for (int i = 1; i < count; ++i) {
        if (i == currentIdx || i == currentIdx + 1) continue;
        float dx = std::floor(p.x + pad + i * segW) + 0.5f;
        dl->AddLine(ImVec2(dx, p.y + std::round(8.0f * scale)),
                    ImVec2(dx, p.y + height - std::round(8.0f * scale)),
                    ImGui::GetColorU32(th.graphGrid), 1.0f);
    }

    // Elevated floating sliding thumb
    const float thumbX = p.x + pad + animPos * segW;
    const ImVec2 tMin(std::floor(thumbX), std::floor(p.y + pad));
    const ImVec2 tMax(std::floor(thumbX + segW), std::floor(p.y + pad + innerH));
    const float tRad = std::round(7.5f * scale);
    if (!isDark) {
        dl->AddRectFilled(ImVec2(tMin.x, tMin.y + 1.0f * scale), ImVec2(tMax.x, tMax.y + 2.0f * scale),
                          IM_COL32(15, 23, 42, 22), tRad);
        dl->AddRectFilled(tMin, tMax, IM_COL32(255, 255, 255, 255), tRad);
        dl->AddRect(tMin, tMax, IM_COL32(15, 23, 42, 16), tRad, 0, 1.0f);
    } else {
        dl->AddRectFilled(tMin, tMax, ImGui::GetColorU32(ImVec4(0.176f, 0.216f, 0.294f, 1.0f)), tRad);
        dl->AddRect(tMin, tMax, IM_COL32(255, 255, 255, 24), tRad, 0, 1.0f);
    }

    int clickedIdx = -1;
    for (int i = 0; i < count; ++i) {
        ImVec2 sMin(p.x + pad + i * segW, p.y + pad);
        ImGui::SetCursorScreenPos(sMin);
        std::string segId = std::string(id) + "_" + std::to_string(i);
        if (ImGui::InvisibleButton(segId.c_str(), ImVec2(segW, innerH))) {
            clickedIdx = i;
        }
        bool hov = ImGui::IsItemHovered();
        bool isCur = (i == currentIdx);
        ImVec4 txtCol = isCur ? activeTextCol : (hov ? th.textPrimary : th.textSecondary);
        ImVec2 sz = ImGui::CalcTextSize(labels[i]);
        dl->AddText(ImVec2(std::floor(sMin.x + (segW - sz.x) * 0.5f),
                           std::floor(sMin.y + (innerH - sz.y) * 0.5f)),
                    ImGui::GetColorU32(txtCol), labels[i]);
    }
    // Restore cursor below the segmented control
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
    ImGui::Dummy(ImVec2(width, 0.0f));
    return clickedIdx;
}

// Apple Control Center Capsule Slider: left-aligned label, right-aligned crisp value, smooth full-height tinted fill!
bool drawAppleCapsuleSlider(const char* id, int* val, int minV, int maxV,
                            const char* label, const char* valueFmt,
                            const ImVec4& accentCol, float width, float height,
                            const ThemePalette& th, bool isDark, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rad = std::round(8.5f * scale);

    ImGui::InvisibleButton(id, ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    bool changed = false;

    const ImGuiIO& io = ImGui::GetIO();
    if (active) {
        float norm = std::clamp((io.MousePos.x - p.x) / std::max(1.0f, width), 0.0f, 1.0f);
        int nv = static_cast<int>(std::round(minV + norm * (maxV - minV)));
        nv = std::clamp(nv, minV, maxV);
        if (nv != *val) { *val = nv; changed = true; }
    }
    if (hovered && std::fabs(io.MouseWheel) > 0.01f) {
        int step = io.KeyShift ? 5 : 1;
        int nv = std::clamp(*val + (io.MouseWheel > 0.0f ? step : -step), minV, maxV);
        if (nv != *val) { *val = nv; changed = true; }
    }

    float norm = std::clamp(static_cast<float>(*val - minV) / static_cast<float>(std::max(1, maxV - minV)), 0.0f, 1.0f);

    // Track background
    ImVec4 bg = hovered || active ? th.inputHover : th.inputBg;
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(bg), rad);

    // Smooth filled capsule bar (clamped to clip inside track rounding!)
    float fillW = norm * width;
    if (fillW > 2.0f) {
        float fillAlpha = isDark ? (active ? 0.36f : (hovered ? 0.30f : 0.24f))
                                 : (active ? 0.24f : (hovered ? 0.20f : 0.155f));
        dl->PushClipRect(p, ImVec2(p.x + fillW, p.y + height), true);
        dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height),
                          ImGui::GetColorU32(ImVec4(accentCol.x, accentCol.y, accentCol.z, fillAlpha)), rad);
        dl->PopClipRect();

        // Pure Apple Control Center fill (no vertical line cutting across label text; subtle specular edge only when clear of text & hovered/active!)
        if ((active || hovered) && fillW > std::round(80.0f * scale) && fillW < width - std::round(44.0f * scale)) {
            float barX = std::floor(p.x + fillW - std::round(3.0f * scale));
            float barPadY = std::round(7.0f * scale);
            dl->AddRectFilled(ImVec2(barX, p.y + barPadY),
                              ImVec2(barX + std::round(2.0f * scale), p.y + height - barPadY),
                              ImGui::GetColorU32(ImVec4(accentCol.x, accentCol.y, accentCol.z, active ? 0.75f : 0.45f)),
                              std::round(1.0f * scale));
        }
    }

    // Left-aligned label + Right-aligned crisp value (ZERO text/knob collision!)
    const float padX = std::round(10.0f * scale);
    ImVec2 lsz = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(std::floor(p.x + padX), std::floor(p.y + (height - lsz.y) * 0.5f)),
                ImGui::GetColorU32(th.textPrimary), label);

    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), valueFmt, *val);
    ImVec2 vsz = ImGui::CalcTextSize(valBuf);
    ImVec4 valCol = (active || hovered) ? accentCol : th.textSecondary;
    dl->AddText(ImVec2(std::floor(p.x + width - padX - vsz.x), std::floor(p.y + (height - vsz.y) * 0.5f)),
                ImGui::GetColorU32(valCol), valBuf);
    return changed;
}

ImU32 bandNodeColor(size_t idx) {
    static const ImU32 kCols[10] = {
        IM_COL32(0, 122, 255, 255),
        IM_COL32(245, 124, 0, 255),
        IM_COL32(34, 177, 91, 255),
        IM_COL32(175, 82, 222, 255),
        IM_COL32(255, 59, 48, 255),
        IM_COL32(90, 200, 250, 255),
        IM_COL32(255, 149, 0, 255),
        IM_COL32(48, 176, 199, 255),
        IM_COL32(88, 86, 214, 255),
        IM_COL32(255, 45, 85, 255)
    };
    return kCols[idx % 10];
}

// High-contrast, high-saturation primary CTA button (Apple System Blue / Danger)
bool drawSolidButton(const char* label, const ImVec2& size,
                     const ImVec4& baseCol, const ImVec4& hoverCol, const ImVec4& activeCol) {
    ImGui::PushStyleColor(ImGuiCol_Button, baseCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hoverCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, activeCol);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return clicked;
}

// Apple iOS/macOS Toggle Switch with 120ms ease-out smooth knob animation & micro drop shadow!
bool drawToggleSwitch(const char* strId, bool* v, const ImVec4& onCol, const ThemePalette& th, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float height = std::round(21.0f * scale);
    const float width = std::round(38.0f * scale);
    const float radius = height * 0.5f;

    ImGui::InvisibleButton(strId, ImVec2(width, height));
    ImGuiID myId = ImGui::GetItemID();
    bool clicked = ImGui::IsItemClicked();
    bool hovered = ImGui::IsItemHovered();
    if (clicked) *v = !(*v);

    static std::unordered_map<ImGuiID, float> sAnim;
    float& t = sAnim.try_emplace(myId, *v ? 1.0f : 0.0f).first->second;
    float target = *v ? 1.0f : 0.0f;
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
    t += (target - t) * (1.0f - std::exp(-22.0f * dt));
    if (std::fabs(target - t) < 0.004f) t = target;

    ImVec4 offBg = hovered ? th.inputHover : ImVec4(th.textSecondary.x, th.textSecondary.y, th.textSecondary.z, 0.28f);
    ImVec4 bg(offBg.x + (onCol.x - offBg.x) * t,
              offBg.y + (onCol.y - offBg.y) * t,
              offBg.z + (onCol.z - offBg.z) * t,
              offBg.w + (onCol.w - offBg.w) * t);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(bg), radius);

    float knobX = (p.x + radius) + t * (width - height);
    float knobR = radius - std::round(2.5f * scale);
    dl->AddCircleFilled(ImVec2(knobX, p.y + radius + 1.0f * scale), knobR, IM_COL32(15, 23, 42, 34), 24);
    dl->AddCircleFilled(ImVec2(knobX, p.y + radius), knobR, IM_COL32(255, 255, 255, 255), 24);
    return clicked;
}

// Helper: detect click on dimmed backdrop strictly outside the active modal & any child combo popup
bool clickedOutsideModal() {
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return false;
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    ImVec2 m = ImGui::GetIO().MousePos;
    bool insideThis = (m.x >= wp.x && m.x <= wp.x + ws.x && m.y >= wp.y && m.y <= wp.y + ws.y);
    return !insideThis && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
}

// Truncate display name with "..." ellipsis so it fits neatly inside maxWidth
std::string truncateWithEllipsis(const std::string& utf8, float maxWidth) {
    if (ImGui::CalcTextSize(utf8.c_str()).x <= maxWidth) return utf8;
    const std::string dots = "...";
    float dotsW = ImGui::CalcTextSize(dots.c_str()).x;
    std::string out;
    size_t i = 0;
    while (i < utf8.size()) {
        unsigned char c = static_cast<unsigned char>(utf8[i]);
        size_t charLen = 1;
        if ((c & 0xE0) == 0xC0) charLen = 2;
        else if ((c & 0xF0) == 0xE0) charLen = 3;
        else if ((c & 0xF8) == 0xF0) charLen = 4;
        if (i + charLen > utf8.size()) break;
        std::string next = out + utf8.substr(i, charLen);
        if (ImGui::CalcTextSize(next.c_str()).x + dotsW > maxWidth) break;
        out = std::move(next);
        i += charLen;
    }
    return out + dots;
}

// Convert HICON into 32x32 RGBA pixel buffer
bool extractHiconToRgba32(HICON hIcon, std::vector<uint8_t>& outRgba) {
    if (!hIcon) return false;
    constexpr int kSz = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = kSz;
    bi.bV5Height = -kSz; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (dib && bits) {
        std::memset(bits, 0, kSz * kSz * 4);
        HGDIOBJ old = SelectObject(memDc, dib);
        if (DrawIconEx(memDc, 0, 0, hIcon, kSz, kSz, 0, nullptr, DI_NORMAL)) {
            outRgba.resize(kSz * kSz * 4);
            const auto* src = static_cast<const uint8_t*>(bits);
            bool anyNonZeroAlpha = false;
            for (int i = 0; i < kSz * kSz; ++i) {
                uint8_t b = src[i * 4 + 0];
                uint8_t g = src[i * 4 + 1];
                uint8_t r = src[i * 4 + 2];
                uint8_t a = src[i * 4 + 3];
                if (a != 0) anyNonZeroAlpha = true;
                outRgba[i * 4 + 0] = r;
                outRgba[i * 4 + 1] = g;
                outRgba[i * 4 + 2] = b;
                outRgba[i * 4 + 3] = a;
            }
            if (!anyNonZeroAlpha) {
                // Legacy icon without alpha channel: make non-black pixels opaque
                for (int i = 0; i < kSz * kSz; ++i) {
                    if (outRgba[i * 4 + 0] || outRgba[i * 4 + 1] || outRgba[i * 4 + 2]) {
                        outRgba[i * 4 + 3] = 255;
                    }
                }
            }
            ok = true;
        }
        SelectObject(memDc, old);
    }
    if (dib) DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
    return ok;
}

// Draw text mathematically centered vertically inside [rowScreenY, rowScreenY + rowH],
// completely immune to ImGui SameLine() CurrLineTextBaseOffset drift.
void drawCenteredRowText(const char* text, const ImVec4& col, float rowScreenY, float rowH) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 cur = ImGui::GetCursorScreenPos();
    ImVec2 sz = ImGui::CalcTextSize(text);
    float ty = std::floor(rowScreenY + (rowH - sz.y) * 0.5f);
    dl->AddText(ImVec2(std::floor(cur.x), ty), ImGui::GetColorU32(col), text);
    ImGui::Dummy(ImVec2(sz.x, rowH));
}

// Draw a mathematically pixel-symmetric white X inside an integer-snapped rounded badge.
void drawCenteredCloseX(ImDrawList* dl, float boxX, float boxY, float boxSz, float armHalf, float strokeHalf, ImU32 col) {
    const float cx = boxX + boxSz * 0.5f;
    const float cy = boxY + boxSz * 0.5f;
    const float d = armHalf;
    const float t = strokeHalf * 0.70710678f;
    // Arm 1: top-left to bottom-right
    dl->AddQuadFilled(
        ImVec2(cx - d + t, cy - d - t),
        ImVec2(cx + d + t, cy + d - t),
        ImVec2(cx + d - t, cy + d + t),
        ImVec2(cx - d - t, cy - d + t),
        col);
    // Arm 2: top-right to bottom-left
    dl->AddQuadFilled(
        ImVec2(cx + d + t, cy - d + t),
        ImVec2(cx - d + t, cy + d + t),
        ImVec2(cx - d - t, cy + d - t),
        ImVec2(cx + d - t, cy - d - t),
        col);
}

std::wstring findExeInSteamLibraries(const std::wstring& exeLower) {
    // Passive read-only Steam libraryfolders.vdf lookup (ZERO OpenProcess!)
    HKEY hSteam = nullptr;
    std::wstring steamPath;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &hSteam) == ERROR_SUCCESS) {
        wchar_t buf[MAX_PATH] = {};
        DWORD cb = sizeof(buf);
        if (RegQueryValueExW(hSteam, L"SteamPath", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS) {
            steamPath = buf;
        }
        RegCloseKey(hSteam);
    }
    if (steamPath.empty()) return {};
    std::replace(steamPath.begin(), steamPath.end(), L'/', L'\\');

    std::vector<std::filesystem::path> libRoots;
    libRoots.emplace_back(steamPath);

    std::filesystem::path vdfPath = std::filesystem::path(steamPath) / L"steamapps" / L"libraryfolders.vdf";
    std::ifstream in(vdfPath);
    if (in.is_open()) {
        std::string line;
        while (std::getline(in, line)) {
            if (line.find("\"path\"") != std::string::npos) {
                size_t pKey = line.find("\"path\"");
                size_t q1 = line.find('"', pKey + 6);
                size_t q2 = (q1 != std::string::npos) ? line.find('"', q1 + 1) : std::string::npos;
                if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                    std::string raw = line.substr(q1 + 1, q2 - q1 - 1);
                    std::string unesc;
                    for (size_t i = 0; i < raw.size(); ++i) {
                        if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') {
                            unesc.push_back('\\');
                            ++i;
                        } else {
                            unesc.push_back(raw[i]);
                        }
                    }
                    libRoots.emplace_back(ConfigStore::utf8ToWide(unesc));
                }
            }
        }
    }

    std::error_code ec;
    for (const auto& root : libRoots) {
        std::filesystem::path commonDir = root / L"steamapps" / L"common";
        if (!std::filesystem::is_directory(commonDir, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(commonDir, ec)) {
            if (!entry.is_directory(ec)) continue;
            std::filesystem::path candidate = entry.path() / exeLower;
            if (std::filesystem::exists(candidate, ec)) return candidate.wstring();
            std::filesystem::path binSub = entry.path() / L"Binaries" / L"Win64" / exeLower;
            if (std::filesystem::exists(binSub, ec)) return binSub.wstring();
        }
    }
    return {};
}

std::wstring findExeIconPathInRegistry(const std::wstring& exeLower) {
    // Passive read-only lookup in Windows Uninstall, App Paths & Steam libraries (ZERO OpenProcess on games!)
    std::wstring stem = std::filesystem::path(exeLower).stem().wstring();
    std::vector<std::wstring> matchKeys;
    matchKeys.push_back(exeLower);
    matchKeys.push_back(stem);
    size_t dash = stem.find(L'-');
    if (dash != std::wstring::npos && dash >= 3) matchKeys.push_back(stem.substr(0, dash));
    size_t under = stem.find(L'_');
    if (under != std::wstring::npos && under >= 3) matchKeys.push_back(stem.substr(0, under));
    if (stem.find(L"r5apex") != std::wstring::npos) matchKeys.push_back(L"apex legends");
    if (stem.find(L"valorant") != std::wstring::npos) matchKeys.push_back(L"valorant");

    auto matchesAnyKey = [&](const std::wstring& haystack) -> bool {
        if (haystack.empty()) return false;
        for (const auto& k : matchKeys) {
            if (k.size() >= 3 && haystack.find(k) != std::wstring::npos) return true;
        }
        return false;
    };

    auto isNoisePath = [](const std::wstring& lowPath) -> bool {
        return lowPath.find(L"anticheat") != std::wstring::npos ||
               lowPath.find(L"ace-setup") != std::wstring::npos ||
               lowPath.find(L"aclos") != std::wstring::npos ||
               lowPath.find(L"vanguard") != std::wstring::npos ||
               lowPath.find(L"unins") != std::wstring::npos ||
               lowPath.find(L"crash") != std::wstring::npos ||
               lowPath.find(L"updater") != std::wstring::npos ||
               lowPath.find(L"neacloader") != std::wstring::npos;
    };

    auto cleanIconPath = [](std::wstring raw) -> std::wstring {
        if (!raw.empty() && raw.front() == L'"') {
            size_t q2 = raw.find(L'"', 1);
            if (q2 != std::wstring::npos) raw = raw.substr(1, q2 - 1);
        }
        size_t comma = raw.rfind(L',');
        if (comma != std::wstring::npos) raw = raw.substr(0, comma);
        while (!raw.empty() && (raw.back() == L' ' || raw.back() == L'"')) raw.pop_back();
        // Critical: Riot Games stores forward slashes (C:/ProgramData/...), which Win32 SHGetFileInfoW rejects!
        std::replace(raw.begin(), raw.end(), L'/', L'\\');
        return raw;
    };

    // 1. Check App Paths\<exe>
    {
        std::wstring apKey = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + exeLower;
        HKEY h = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, apKey.c_str(), 0, KEY_READ, &h) == ERROR_SUCCESS) {
            wchar_t buf[MAX_PATH] = {};
            DWORD cb = sizeof(buf);
            if (RegQueryValueExW(h, nullptr, nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS && buf[0]) {
                RegCloseKey(h);
                std::wstring p = cleanIconPath(buf);
                if (!isNoisePath(ConfigStore::toLower(p)) && std::filesystem::exists(p)) return p;
            }
            RegCloseKey(h);
        }
    }

    // 2. Scan Uninstall keys matching DisplayIcon, DisplayName, OR InstallLocation (skips anti-cheat/uninstaller entries!)
    const struct { HKEY root; const wchar_t* path; } roots[3] = {
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"},
        {HKEY_CURRENT_USER,  L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"}
    };
    std::wstring bestCandidate;
    int bestScore = 0;

    for (const auto& r : roots) {
        HKEY hRoot = nullptr;
        if (RegOpenKeyExW(r.root, r.path, 0, KEY_READ, &hRoot) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD idx = 0; ; ++idx) {
            DWORD len = 256;
            if (RegEnumKeyExW(hRoot, idx, sub, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            HKEY hSub = nullptr;
            if (RegOpenKeyExW(hRoot, sub, 0, KEY_READ, &hSub) != ERROR_SUCCESS) continue;
            auto readStr = [&](const wchar_t* val) -> std::wstring {
                wchar_t b[512] = {};
                DWORD cb = sizeof(b);
                DWORD t = 0;
                if (RegQueryValueExW(hSub, val, nullptr, &t, reinterpret_cast<LPBYTE>(b), &cb) == ERROR_SUCCESS &&
                    (t == REG_SZ || t == REG_EXPAND_SZ)) {
                    return b;
                }
                return {};
            };
            std::wstring dispName = ConfigStore::toLower(readStr(L"DisplayName"));
            std::wstring dispIconRaw = readStr(L"DisplayIcon");
            std::wstring instLoc = cleanIconPath(readStr(L"InstallLocation"));
            RegCloseKey(hSub);

            std::wstring dispIcon = cleanIconPath(dispIconRaw);
            std::wstring dispIconLow = ConfigStore::toLower(dispIcon);
            std::wstring instLocLow = ConfigStore::toLower(instLoc);

            if (isNoisePath(dispName) || isNoisePath(dispIconLow)) continue;

            bool matched = matchesAnyKey(dispIconLow) || matchesAnyKey(dispName) || matchesAnyKey(instLocLow);
            if (!matched) continue;

            // Prefer direct .ico files (like Steam/Riot official icons) or exact matching .exe!
            std::error_code ec;
            if (!dispIcon.empty() && std::filesystem::exists(dispIcon, ec)) {
                int score = (dispIconLow.size() >= 4 && dispIconLow.substr(dispIconLow.size() - 4) == L".ico") ? 100 : 70;
                if (dispIconLow.find(exeLower) != std::wstring::npos) score = 110;
                if (score > bestScore) {
                    bestScore = score;
                    bestCandidate = dispIcon;
                }
            }
            if (!instLoc.empty() && std::filesystem::is_directory(instLoc, ec)) {
                std::filesystem::path directExe = std::filesystem::path(instLoc) / exeLower;
                if (std::filesystem::exists(directExe, ec) && 90 > bestScore) {
                    bestScore = 90;
                    bestCandidate = directExe.wstring();
                }
            }
        }
        RegCloseKey(hRoot);
    }

    if (!bestCandidate.empty()) return bestCandidate;

    // 3. Passive Steam libraryfolders.vdf fallback (finds r5apex_dx12.exe, etc. across all Steam drives!)
    return findExeInSteamLibraries(exeLower);
}

// Inline click-to-edit action returned by drawPrecisionFader
enum class FaderInlineClick { None = 0, EditDb = 1, EditHz = 2, EditQ = 3 };

// Realtek Audio Console glowing vertical fader:
// - Generous top margin above +dB pill
// - Smooth continuous fluid vertical dragging + wheel +/-0.1 dB + Shift fine drag + double-click 0.0 dB
// - Click top dB readout, bottom Hz label, or Q value label to trigger pixel-centered inline keyboard editing!
bool drawPrecisionFader(const char* id, float* val, float minV, float maxV,
                        const char* bottomLabel, const ImVec4& glowCol,
                        bool selected, bool enabled, bool allowEditHz,
                        bool showQ, float qVal,
                        const ThemePalette& th, ImFont* fontSmall,
                        float colWidth, float trackBoxHeight, float scale,
                        bool* outClicked = nullptr,
                        FaderInlineClick* outInlineClick = nullptr,
                        ImVec2* outTopBadgeRectMin = nullptr,
                        ImVec2* outBotLblRectMin = nullptr,
                        ImVec2* outQLblRectMin = nullptr,
                        bool* outBeginDrag = nullptr,
                        bool* outWheelOrDblClick = nullptr) {
    ImGui::BeginGroup();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float cardTop = std::floor(pos.y + std::round(2.0f * scale));
    const float badgeTop = std::floor(cardTop + std::round(7.0f * scale));
    const float padTop = std::round(34.0f * scale);
    const float padBot = std::round(10.0f * scale);
    const float trackTop = std::floor(pos.y + padTop);
    const float trackBot = std::floor(pos.y + trackBoxHeight - padBot);
    const float trackH = std::max(24.0f, trackBot - trackTop);
    const float centerX = std::floor(pos.x + colWidth * 0.5f);
    const float lblY = std::floor(pos.y + trackBoxHeight + std::round(3.0f * scale));
    const float qRowY = std::floor(lblY + ImGui::GetTextLineHeight() + std::round(5.0f * scale));

    if (outTopBadgeRectMin) *outTopBadgeRectMin = ImVec2(centerX, badgeTop - std::round(2.0f * scale));
    if (outBotLblRectMin) *outBotLblRectMin = ImVec2(centerX, lblY - std::round(2.0f * scale));
    if (outQLblRectMin) *outQLblRectMin = ImVec2(centerX, qRowY - std::round(2.0f * scale));

    // Top dB readout clickable zone (for direct keyboard typing!)
    std::string topId = std::string(id) + "_top";
    ImGui::SetCursorScreenPos(ImVec2(pos.x + std::round(4.0f * scale), cardTop));
    ImGui::InvisibleButton(topId.c_str(), ImVec2(colWidth - std::round(8.0f * scale), padTop - std::round(5.0f * scale)));
    bool topHovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (outClicked) *outClicked = true;
        if (outInlineClick) *outInlineClick = FaderInlineClick::EditDb;
    }

    // Main fader rail interactive area
    ImGui::SetCursorScreenPos(ImVec2(pos.x, trackTop - std::round(4.0f * scale)));
    ImGui::InvisibleButton(id, ImVec2(colWidth, trackBoxHeight - (padTop - std::round(4.0f * scale))));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    if (outClicked && ImGui::IsItemClicked()) *outClicked = true;

    bool changed = false;
    const ImGuiIO& io = ImGui::GetIO();

    static ImGuiID sActiveFaderId = 0;
    static float sDragFloatVal = 0.0f;
    const ImGuiID myId = ImGui::GetItemID();

    if (ImGui::IsItemActivated()) {
        sActiveFaderId = myId;
        sDragFloatVal = *val;
        if (outBeginDrag) *outBeginDrag = true;
    }
    if (active && sActiveFaderId == myId) {
        // Velocity-sensitive precision drag: slow micro-movement steps ~3.5px per 0.1 dB effortlessly;
        // fast drag glides smoothly across the full range!
        float dy = io.MouseDelta.y;
        if (std::fabs(dy) > 0.0f) {
            float absDy = std::fabs(dy);
            float sens = io.KeyShift ? 0.12f : ((absDy <= 2.5f) ? 0.24f : (absDy <= 6.0f ? 0.55f : 0.90f));
            float deltaDb = (-dy / trackH) * (maxV - minV) * sens;
            sDragFloatVal = std::clamp(sDragFloatVal + deltaDb, minV, maxV);
            float quantized = std::round(sDragFloatVal * 10.0f) / 10.0f;
            if (std::fabs(quantized - *val) >= 0.05f) {
                *val = quantized;
                changed = true;
            }
        }
    }

    if ((hovered || topHovered) && std::fabs(io.MouseWheel) > 0.01f) {
        float step = io.KeyShift ? 0.5f : 0.1f;
        float delta = (io.MouseWheel > 0.0f ? step : -step);
        float newVal = std::clamp(std::round((*val + delta) * 10.0f) / 10.0f, minV, maxV);
        if (std::fabs(newVal - *val) >= 0.05f) {
            if (outWheelOrDblClick) *outWheelOrDblClick = true;
            *val = newVal;
            changed = true;
            if (outClicked) *outClicked = true;
        }
    }

    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        if (std::fabs(*val) >= 0.05f && outWheelOrDblClick) *outWheelOrDblClick = true;
        *val = 0.0f;
        sDragFloatVal = 0.0f;
        changed = true;
    }

    // Bottom Hz clickable zone (for direct keyboard typing!)
    bool botHovered = false;
    ImGui::SetCursorScreenPos(ImVec2(pos.x + std::round(4.0f * scale), pos.y + trackBoxHeight));
    std::string botId = std::string(id) + "_bot";
    ImGui::InvisibleButton(botId.c_str(), ImVec2(colWidth - std::round(8.0f * scale), std::round(20.0f * scale)));
    if (allowEditHz) {
        botHovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            if (outClicked) *outClicked = true;
            if (outInlineClick) *outInlineClick = FaderInlineClick::EditHz;
        }
    }

    // Optional HiFi Q-Factor clickable zone right below Hz!
    bool qHovered = false;
    if (showQ && allowEditHz) {
        ImGui::SetCursorScreenPos(ImVec2(pos.x + std::round(4.0f * scale), qRowY - std::round(1.0f * scale)));
        std::string qId = std::string(id) + "_q";
        ImGui::InvisibleButton(qId.c_str(), ImVec2(colWidth - std::round(8.0f * scale), std::round(18.0f * scale)));
        qHovered = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            if (outClicked) *outClicked = true;
            if (outInlineClick) *outInlineClick = FaderInlineClick::EditQ;
        }
    }

    const float cardMargin = std::round(3.0f * scale);
    const bool isColHighlighted = hovered || active || topHovered || botHovered || qHovered;

    static std::unordered_map<ImGuiID, float> sHoverAnim;
    float& hAnim = sHoverAnim.try_emplace(myId, 0.0f).first->second;
    float hTarget = isColHighlighted ? 1.0f : 0.0f;
    float dt = std::clamp(io.DeltaTime, 0.001f, 0.05f);
    hAnim += (hTarget - hAnim) * (1.0f - std::exp(-22.0f * dt));
    if (std::fabs(hTarget - hAnim) < 0.004f) hAnim = hTarget;

    // Persistent soft selection highlight so the active band is always unmistakable (elevates on hover!)
    const float frameVis = std::max(hAnim, selected ? 0.62f : 0.0f);
    if (frameVis > 0.01f) {
        dl->AddRectFilled(
            ImVec2(pos.x + cardMargin, cardTop),
            ImVec2(pos.x + colWidth - cardMargin, pos.y + trackBoxHeight),
            ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.095f * frameVis)),
            std::round(10.0f * scale));
        dl->AddRect(
            ImVec2(pos.x + cardMargin, cardTop),
            ImVec2(pos.x + colWidth - cardMargin, pos.y + trackBoxHeight),
            ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.42f * frameVis)),
            std::round(10.0f * scale), 0, selected ? 1.25f : 1.0f);
    }

    const float railHalfW = std::max(2.0f, std::round(2.0f * scale));
    dl->AddRectFilled(ImVec2(centerX - railHalfW, trackTop), ImVec2(centerX + railHalfW, trackBot),
                      ImGui::GetColorU32(th.graphGrid), railHalfW);

    float displayVal = (active && sActiveFaderId == myId) ? sDragFloatVal : *val;
    float normVal = std::clamp((displayVal - minV) / (maxV - minV), 0.0f, 1.0f);
    float normZero = std::clamp((0.0f - minV) / (maxV - minV), 0.0f, 1.0f);
    float thumbY = trackBot - normVal * trackH;
    float zeroY = std::floor(trackBot - normZero * trackH);

    dl->AddLine(ImVec2(centerX - std::round(7.0f * scale), zeroY),
                ImVec2(centerX + std::round(7.0f * scale), zeroY),
                ImGui::GetColorU32(th.graphZero), 1.0f);

    ImVec4 activeCol = enabled ? glowCol : th.textSecondary;
    float fillTop = std::min(thumbY, zeroY);
    float fillBot = std::max(thumbY, zeroY);
    if (fillBot - fillTop > 1.0f) {
        dl->AddRectFilled(ImVec2(centerX - railHalfW - 0.5f, fillTop),
                          ImVec2(centerX + railHalfW + 0.5f, fillBot),
                          ImGui::GetColorU32(activeCol), railHalfW);
    }

    // Apple tactile pill thumb with micro drop shadow
    float thumbW = std::round((active ? 24.0f : (20.0f + 2.0f * hAnim)) * scale);
    float thumbH = std::round(10.0f * scale);
    dl->AddRectFilled(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f + 1.5f * scale),
                      ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f + 1.5f * scale),
                      IM_COL32(15, 23, 42, 34), thumbH * 0.5f);
    dl->AddRectFilled(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                      ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                      ImGui::GetColorU32(activeCol), thumbH * 0.5f);
    dl->AddRect(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                IM_COL32(255, 255, 255, 220), thumbH * 0.5f);

    // Use crisp standard Regular font (never tiny blurry 12.5px!) with dead-level baseline across all columns!
    (void)fontSmall;
    char valBuf[16];
    std::snprintf(valBuf, sizeof(valBuf), "%+.1f", *val);
    ImVec2 txtSz = ImGui::CalcTextSize(valBuf);
    const float topTxtY = std::floor(badgeTop);
    if (hAnim > 0.25f) {
        float padX = std::round(6.0f * scale);
        float padY = std::round(2.0f * scale);
        float bx = std::floor(centerX - txtSz.x * 0.5f - padX);
        float by = std::floor(topTxtY - padY);
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + txtSz.x + padX * 2.0f, by + txtSz.y + padY * 2.0f),
                          ImGui::GetColorU32(ImVec4(activeCol.x, activeCol.y, activeCol.z, hAnim)),
                          std::round(6.0f * scale));
        dl->AddText(ImVec2(std::floor(centerX - txtSz.x * 0.5f), topTxtY),
                    ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, hAnim)), valBuf);
    } else {
        dl->AddText(ImVec2(std::floor(centerX - txtSz.x * 0.5f), topTxtY),
                    ImGui::GetColorU32(th.textSecondary), valBuf);
    }

    ImVec2 lblSz = ImGui::CalcTextSize(bottomLabel);
    float lblX = std::floor(centerX - lblSz.x * 0.5f);
    if (botHovered || selected) {
        ImVec4 lblBg = botHovered ? th.inputHover : ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.14f);
        dl->AddRectFilled(ImVec2(lblX - std::round(5.0f * scale), lblY - 1.0f),
                          ImVec2(lblX + lblSz.x + std::round(5.0f * scale), lblY + lblSz.y + 1.0f),
                          ImGui::GetColorU32(lblBg), std::round(5.0f * scale));
    }
    dl->AddText(ImVec2(lblX, lblY),
                ImGui::GetColorU32(selected ? glowCol : (isColHighlighted ? th.textPrimary : th.textSecondary)), bottomLabel);

    if (showQ && allowEditHz) {
        char qBuf[16];
        std::snprintf(qBuf, sizeof(qBuf), "Q %.2f", qVal);
        if (fontSmall) ImGui::PushFont(fontSmall);
        ImVec2 qSz = ImGui::CalcTextSize(qBuf);
        float qx = std::floor(centerX - qSz.x * 0.5f);
        if (qHovered) {
            dl->AddRectFilled(ImVec2(qx - std::round(5.0f * scale), qRowY - 1.0f),
                              ImVec2(qx + qSz.x + std::round(5.0f * scale), qRowY + qSz.y + 1.0f),
                              ImGui::GetColorU32(th.inputHover), std::round(5.0f * scale));
        }
        dl->AddText(ImVec2(qx, qRowY),
                    ImGui::GetColorU32(qHovered ? th.accent : th.textSecondary), qBuf);
        if (fontSmall) ImGui::PopFont();
    }

    ImGui::EndGroup();
    return changed;
}

std::string formatFreqFull(float hz) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.0f", std::round(hz));
    return buf;
}

const char* funModeName(int idx, bool isEn) {
    static const char* kZh[8] = {
        "关闭 (正常人声)", "战术对讲机 (Radio)", "低沉大叔 (Deep)", "恶魔低音 (Demon)",
        "轻量女声 (整活)", "搞怪花栗鼠 (Chipmunk)", "赛博机器人 (Robot)", "扩音大喇叭 (Megaphone)"
    };
    static const char* kEn[8] = {
        "Off (Normal Voice)", "Tactical Radio", "Deep Voice", "Demon Bass",
        "Light Female (Fun)", "Chipmunk (Funny)", "Cyber Robot", "Megaphone"
    };
    idx = std::clamp(idx, 0, 7);
    return isEn ? kEn[idx] : kZh[idx];
}

} // namespace

TrayApp* TrayApp::sInstance_ = nullptr;

TrayApp::TrayApp(HINSTANCE hInstance)
    : hInstance_(hInstance) {
    sInstance_ = this;
}

TrayApp::~TrayApp() {
    updateDownloadCancel_.store(true);
    if (updateThread_.joinable()) updateThread_.join();
    if (updateDlThread_.joinable()) updateDlThread_.join();
    if (autoEqThread_.joinable()) autoEqThread_.join();
    if (fgEventHook_) {
        UnhookWinEvent(fgEventHook_);
        fgEventHook_ = nullptr;
    }
    if (sInstance_ == this) sInstance_ = nullptr;
    hearingTuner_.stopSession();
    router_.stop();
    removeTrayIcon();
    releaseUiResources();
    if (currentIcon_) DestroyIcon(currentIcon_);
}

void CALLBACK TrayApp::winEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    // Passive WINEVENT_OUTOFCONTEXT callback (ZERO DLL injection, ZERO OpenProcess!):
    // Arm a short debounce timer to evaluate game state once when foreground window switches.
    if (sInstance_ && sInstance_->hwnd_) {
        SetTimer(sInstance_->hwnd_, TIMER_GAME_DEBOUNCE, 600, nullptr);
    }
}

void TrayApp::releaseUiResources() {
    if (imguiReady_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        imguiReady_ = false;
    }
    fontRegular_ = nullptr;
    fontBold_ = nullptr;
    fontSmall_ = nullptr;
    cleanupDeviceD3D();
    // Hint DXGI/NVIDIA driver to flush deferred GPU objects cleanly
    resizeWidth_ = 0;
    resizeHeight_ = 0;
}

bool TrayApp::createDeviceD3D() {
    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};

    auto tryCreate = [&](D3D_DRIVER_TYPE drv, UINT msaaCount) -> bool {
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Width = 0;
        sd.BufferDesc.Height = 0;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferDesc.RefreshRate.Numerator = 60;
        sd.BufferDesc.RefreshRate.Denominator = 1;
        sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd_;
        sd.SampleDesc.Count = msaaCount;
        sd.SampleDesc.Quality = 0;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, drv, nullptr, 0, levels, 2,
            D3D11_SDK_VERSION, &sd, &swapChain_, &d3dDevice_, &featureLevel, &d3dContext_);
        return SUCCEEDED(hr);
    };

    if (!tryCreate(D3D_DRIVER_TYPE_HARDWARE, 4)) {
        if (!tryCreate(D3D_DRIVER_TYPE_HARDWARE, 1)) {
            if (!tryCreate(D3D_DRIVER_TYPE_WARP, 1)) {
                return false;
            }
        }
    }

    createRenderTarget();
    return true;
}

void TrayApp::cleanupDeviceD3D() {
    clearGameIconCache();
    cleanupRenderTarget();
    if (d3dContext_) {
        d3dContext_->ClearState();
        d3dContext_->Flush();
    }
    if (swapChain_) { swapChain_->Release(); swapChain_ = nullptr; }
    if (d3dContext_) { d3dContext_->Release(); d3dContext_ = nullptr; }
    if (d3dDevice_) { d3dDevice_->Release(); d3dDevice_ = nullptr; }
}

void TrayApp::createRenderTarget() {
    ID3D11Texture2D* backBuf = nullptr;
    if (swapChain_ && SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuf))) && backBuf) {
        d3dDevice_->CreateRenderTargetView(backBuf, nullptr, &mainRtv_);
        backBuf->Release();
    }
}

void TrayApp::cleanupRenderTarget() {
    if (mainRtv_) { mainRtv_->Release(); mainRtv_ = nullptr; }
}

void TrayApp::applyWindowTitlebarTheme() {
    if (!hwnd_) return;
    BOOL useDark = config_.darkTheme ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20, &useDark, sizeof(useDark));
}

void TrayApp::applyImGuiTheme() {
    ThemePalette th = getTheme(config_.darkTheme);
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 0.0f;
    st.ChildRounding = std::round(14.0f * uiScale_);
    st.FrameRounding = std::round(8.0f * uiScale_);
    st.PopupRounding = std::round(12.0f * uiScale_);
    st.GrabRounding = std::round(7.0f * uiScale_);
    st.ScrollbarRounding = std::round(6.0f * uiScale_);
    st.ScrollbarSize = std::round(8.0f * uiScale_);
    st.TabRounding = std::round(8.0f * uiScale_);
    st.WindowPadding = ImVec2(std::round(14.0f * uiScale_), std::round(12.0f * uiScale_));
    st.FramePadding = ImVec2(std::round(10.0f * uiScale_), std::round(5.0f * uiScale_));
    st.ItemSpacing = ImVec2(std::round(8.0f * uiScale_), std::round(8.0f * uiScale_));
    st.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    // Apple macOS surface hierarchy: NO heavy 1px cage borders around buttons/inputs/combos!
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    st.PopupBorderSize = 1.0f;
    st.AntiAliasedLines = true;
    st.AntiAliasedFill = true;

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]         = th.winBg;
    c[ImGuiCol_ChildBg]          = th.cardBg;
    c[ImGuiCol_PopupBg]          = th.cardBg;
    c[ImGuiCol_Border]           = th.cardBorder;
    c[ImGuiCol_Text]             = th.textPrimary;
    c[ImGuiCol_TextDisabled]     = th.textSecondary;
    c[ImGuiCol_FrameBg]          = th.inputBg;
    c[ImGuiCol_FrameBgHovered]   = th.inputHover;
    c[ImGuiCol_FrameBgActive]    = th.inputHover;
    c[ImGuiCol_Button]           = th.inputBg;
    c[ImGuiCol_ButtonHovered]    = th.inputHover;
    c[ImGuiCol_ButtonActive]     = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.22f);
    c[ImGuiCol_Header]           = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.14f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.22f);
    c[ImGuiCol_HeaderActive]     = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.32f);
    c[ImGuiCol_SliderGrab]       = th.accent;
    c[ImGuiCol_SliderGrabActive] = th.accentHover;
    c[ImGuiCol_CheckMark]        = th.accent;
    c[ImGuiCol_Separator]        = th.cardBorder;
    c[ImGuiCol_TitleBg]          = th.headerBg;
    c[ImGuiCol_TitleBgActive]    = th.headerBg;
    c[ImGuiCol_ScrollbarBg]      = th.scrollBg;
    c[ImGuiCol_ScrollbarGrab]    = th.scrollGrab;
    c[ImGuiCol_ScrollbarGrabHovered] = th.accent;
    c[ImGuiCol_ScrollbarGrabActive]  = th.accentActive;
    c[ImGuiCol_PlotHistogram]        = th.accent;
    c[ImGuiCol_PlotHistogramHovered] = th.accentHover;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.04f, 0.06f, 0.10f, config_.darkTheme ? 0.62f : 0.28f);

    applyWindowTitlebarTheme();
}

bool TrayApp::ensureUiInitialized() {
    if (imguiReady_) return true;
    if (!hwnd_) return false;

    if (!createDeviceD3D()) {
        cleanupDeviceD3D();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    static ImVector<ImWchar> compactUiRanges;
    static ImVector<ImWchar> fullCjkRanges;
    if (compactUiRanges.empty()) {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        builder.AddText(kKlaraUiExtraGlyphsUtf8);
        builder.BuildRanges(&compactUiRanges);
    }
    if (fullCjkRanges.empty()) {
        // Lightweight Full Simplified (GB2312 L1 3,755 chars) + Full Traditional (Big5 L1 5,401 chars) + CJK punctuation!
        // Covers 100% of Simplified & Traditional Chinese window titles & release notes at ~1/8th the RAM of GetGlyphRangesChineseFull()!
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        builder.AddText(kKlaraUiExtraGlyphsUtf8);
        static const ImWchar kCjkPunct[] = {0x3000, 0x303F, 0xFF00, 0xFFEF, 0};
        builder.AddRanges(kCjkPunct);

        // Add all GB2312 Level-1 common Simplified Chinese (CP936: 0xB0..0xD7 x 0xA1..0xFE)
        for (int b1 = 0xB0; b1 <= 0xD7; ++b1) {
            for (int b2 = 0xA1; b2 <= 0xFE; ++b2) {
                char mb[2] = {static_cast<char>(b1), static_cast<char>(b2)};
                wchar_t wc = 0;
                if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, mb, 2, &wc, 1) == 1 && wc >= 0x4E00 && wc <= 0x9FFF) {
                    builder.AddChar(static_cast<ImWchar>(wc));
                }
            }
        }
        // Add all Big5 Level-1 common Traditional Chinese (CP950: 0xA4..0xC6 x 0x40..0x7E & 0xA1..0xFE)
        for (int b1 = 0xA4; b1 <= 0xC6; ++b1) {
            for (int b2 = 0x40; b2 <= 0xFE; ++b2) {
                if (b2 > 0x7E && b2 < 0xA1) continue;
                char mb[2] = {static_cast<char>(b1), static_cast<char>(b2)};
                wchar_t wc = 0;
                if (MultiByteToWideChar(950, MB_ERR_INVALID_CHARS, mb, 2, &wc, 1) == 1 && wc >= 0x4E00 && wc <= 0x9FFF) {
                    builder.AddChar(static_cast<ImWchar>(wc));
                }
            }
        }
        builder.BuildRanges(&fullCjkRanges);
    }

    auto makeCfg = [&](float yOff, int overH) {
        ImFontConfig cfg;
        cfg.OversampleH = overH;
        cfg.OversampleV = 1; // Halves CJK atlas RAM/VRAM & doubles open speed with identical crispness!
        cfg.PixelSnapH = true;
        cfg.GlyphOffset.y = -std::round(yOff * uiScale_);
        return cfg;
    };

    const char* regPath = nullptr;
    for (const char* fp : {"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\msyh.ttf", "C:\\Windows\\Fonts\\simhei.ttf"}) {
        if (std::filesystem::exists(fp)) { regPath = fp; break; }
    }
    const char* boldPath = std::filesystem::exists("C:\\Windows\\Fonts\\msyhbd.ttc") ? "C:\\Windows\\Fonts\\msyhbd.ttc" : regPath;

    if (regPath) {
        // Strictly 3 crisp legible tiers across 1080p / 2K / 4K: 16px Bold / 14.5px Regular (Full CJK) / 13px Small
        ImFontConfig regCfg = makeCfg(1.5f, 1);
        fontRegular_ = io.Fonts->AddFontFromFileTTF(regPath, std::round(14.5f * uiScale_), &regCfg, fullCjkRanges.Data);

        ImFontConfig boldCfg = makeCfg(1.5f, 2);
        fontBold_ = io.Fonts->AddFontFromFileTTF(boldPath, std::round(16.0f * uiScale_), &boldCfg, compactUiRanges.Data);

        ImFontConfig smCfg = makeCfg(1.2f, 2);
        fontSmall_ = io.Fonts->AddFontFromFileTTF(regPath, std::round(13.0f * uiScale_), &smCfg, compactUiRanges.Data);
    }
    if (!fontRegular_) fontRegular_ = io.Fonts->AddFontDefault();
    if (!fontBold_) fontBold_ = fontRegular_;
    if (!fontSmall_) fontSmall_ = fontRegular_;

    eqModeAnimPos_ = static_cast<float>(config_.eqMode);
    applyImGuiTheme();

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(d3dDevice_, d3dContext_);
    imguiReady_ = true;
    refreshApoStatus();
    if (!updateCheckedOnce_) {
        updateCheckedOnce_ = true;
        startUpdateCheckAsync(false);
    }
    return true;
}

bool TrayApp::init(bool startMinimized) {
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    ConfigStore::load(config_);
    autoRunEnabled_ = ConfigStore::isAutoRunEnabled();
    eapo_.setDirectories(ConfigStore::getLocalEqProfilesDir(), config_.eapoConfigDir);

    if (config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 && !DeepFilterLoader::isDllAvailable()) {
        config_.aiEngine = AiDenoiseEngine::Rnnoise;
    }

    refreshEqProfiles();
    refreshAudioDevices();
    refreshApoStatus();
    syncActiveOutputDevice(true);

    if (!config_.normalEqFile.empty()) {
        loadProfileIntoEditor(config_.normalEqFile);
    } else if (!eqProfiles_.empty()) {
        loadProfileIntoEditor(eqProfiles_.front());
    } else {
        editorEq_ = EqProfile::makeDefaultFlat(L"custom_eq.txt");
    }
    loadEqDraftCacheIfAny();
    if (!config_.onboardingDone) {
        onboardingActive_ = true;
        onboardingStep_ = 0;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = TrayApp::staticWndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr; // Prevents white background erase flicker on tray restore!
    wc.lpszClassName = kWindowClassName;
    wc.hIcon = buildStatusIcon(EqSwitchMode::ForceNormal, false);
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) return false;

    // Use GetDpiForSystem / Monitor DPI cleanly under Per-Monitor DPI Awareness V2
    HDC screenDc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);
    uiScale_ = std::clamp(static_cast<float>(dpi_) / 96.0f, 1.0f, 2.25f);

    int winW = static_cast<int>(std::round(1240.0f * uiScale_));
    int winH = static_cast<int>(std::round(716.0f * uiScale_));
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    winW = std::min(winW, screenW - 40);
    winH = std::min(winH, screenH - 60);

    // Fixed golden-ratio studio window (no maximize/resize distortion, scales cleanly via Per-Monitor DPI V2!)
    std::wstring winTitle = L"Klara v" + ConfigStore::utf8ToWide(effectiveVersion());
    hwnd_ = CreateWindowExW(
        0, kWindowClassName, winTitle.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        (screenW - winW) / 2, (screenH - winH) / 2, winW, winH,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return false;

    // Seamless Win11 native rounded corners + drop shadow with custom Antigravity-style borderless titlebar!
    {
        MARGINS m = {0, 0, 0, 1};
        DwmExtendFrameIntoClientArea(hwnd_, &m);
        DWORD cornerPref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    }

    // Passive out-of-context foreground hook (ZERO injection, ZERO OpenProcess -> replaces rapid 1.5s kernel polling!)
    fgEventHook_ = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, &TrayApp::winEventProc, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // Instant lightweight boot: push DSP params, show tray icon, and apply EQ immediately (<50 ms)!
    pushDspParams();
    addOrUpdateTrayIcon();
    evaluateEqState(true);

    const bool launchHidden = startMinimized;
    if (!launchHidden) {
        if (!ensureUiInitialized()) return false;
        // Pre-render the very first DX11 frame into the backbuffer BEFORE ShowWindow so there is ZERO white/black flicker!
        renderFrame();
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        startUpdateCheckAsync(false);
    } else {
        // Lazy UI mode: ZERO DX11 device creation & ZERO 25MB font rasterization until user opens the window!
        SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    }

    // Defer mic auto-start slightly so tray icon appears instantly and USB audio devices finish mounting after boot!
    if (config_.micAutoStart) {
        micBootRetryCount_ = 0;
        SetTimer(hwnd_, TIMER_MIC_RETRY, launchHidden ? 400 : 120, nullptr);
    } else {
        config_.monitorEnabled = false;
    }

    // Gentle 10-second safety-net poll (6.7x fewer kernel snapshots than 1.5s!) paired with instant foreground event hook
    SetTimer(hwnd_, TIMER_GAME_POLL, 10000, nullptr);
    return true;
}

int TrayApp::runMessageLoop() {
    MSG msg{};
    while (!quitRequested_) {
        if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
            // If window was minimized via titlebar '_', still keep GPU completely idle via blocking GetMessageW
            BOOL res = GetMessageW(&msg, nullptr, 0, 0);
            if (res <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        if (!imguiReady_) {
            if (!ensureUiInitialized()) break;
        }

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quitRequested_ = true;
                break;
            }
            if (openCalibModal_ && calibUiPhase_ == CalibPhase::KeyboardStep && !calibKeyReadyWait_) {
                // Only silence key-down & char (NEVER swallow WM_KEYUP, so ImGui never gets a stuck Enter key!)
                if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                    msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1 << 30))) {
                        ++calibKeyHits_;
                    }
                    continue;
                }
            }
            if (hearingTuner_.isRunning()) {
                // Capture Y / Space / N / R directly at Win32 level & silence WM_CHAR so IME NEVER pops up and N NEVER drops!
                if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
                    if (!(msg.lParam & (1 << 30))) {
                        if (msg.wParam == 'Y' || msg.wParam == VK_SPACE) {
                            hearingPendingKeyAction_ = 1;
                            continue;
                        } else if (msg.wParam == 'N') {
                            hearingPendingKeyAction_ = 2;
                            continue;
                        } else if (msg.wParam == 'R') {
                            hearingPendingKeyAction_ = 3;
                            continue;
                        }
                    }
                } else if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quitRequested_) break;

        if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_) || !imguiReady_) {
            continue;
        }

        // If user Alt-Tabbed into a game without hiding Klara to tray, throttle background rendering to ~4 FPS
        // (and zero GPU contention with fullscreen games!) instead of spinning DX11 at 60 FPS!
        const bool isFocused = (GetForegroundWindow() == hwnd_);
        if (!isFocused) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 250, QS_ALLINPUT);
            if (PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) continue;
        }

        if (dpiDirty_) {
            dpiDirty_ = false;
            releaseUiResources();
            if (!ensureUiInitialized()) break;
        }

        if (resizeWidth_ != 0 && resizeHeight_ != 0) {
            cleanupRenderTarget();
            swapChain_->ResizeBuffers(0, resizeWidth_, resizeHeight_, DXGI_FORMAT_UNKNOWN, 0);
            resizeWidth_ = resizeHeight_ = 0;
            createRenderTarget();
        }

        if (editorPreviewPending_ && (GetTickCount64() - lastLiveApplyTick_ >= 65)) {
            livePreviewEditorEq();
            editorPreviewPending_ = false;
            lastLiveApplyTick_ = GetTickCount64();
        }

        renderFrame();

        if (hideToTrayPending_) {
            hideToTrayPending_ = false;
            hideToTray();
        }
    }
    return 0;
}

void TrayApp::drawCustomTitlebar(float width) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    // Exact 1:1 optical symmetry: 6px above brand pill + 26px pill + 6px below pill to top header card = 38px!
    const float barH = std::round(S(38.0f));
    const float pillPadY = std::round(S(6.0f));
    const float pillH = barH - pillPadY * 2.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Seamless titlebar blending directly into the window canvas
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + barH), ImGui::GetColorU32(th.winBg));

    // Measure exact brand contents first so blue hover pill has mathematically 1:1 symmetrical left & right padding!
    const float iconSz = std::round(S(18.0f));
    if (fontBold_) ImGui::PushFont(fontBold_);
    ImVec2 kSz = ImGui::CalcTextSize("Klara");
    if (fontBold_) ImGui::PopFont();

    std::string verStr = "v" + effectiveVersion();
    if (fontSmall_) ImGui::PushFont(fontSmall_);
    ImVec2 vSz = ImGui::CalcTextSize(verStr.c_str());
    if (fontSmall_) ImGui::PopFont();

    const float vPadX = std::round(S(6.0f));
    const float vPadY = std::round(S(2.0f));
    const float vBoxW = vSz.x + vPadX * 2.0f;
    const float vBoxH = vSz.y + vPadY * 2.0f;
    const float pillPadX = std::round(S(8.0f));
    const float gap1 = std::round(S(7.0f));
    const float gap2 = std::round(S(7.0f));
    const float pillX = std::floor(p.x + S(12.0f));
    const float pillY = std::floor(p.y + pillPadY);
    const float pillW = std::ceil(pillPadX + iconSz + gap1 + kSz.x + gap2 + vBoxW + pillPadX);

    ImGui::SetCursorScreenPos(ImVec2(pillX, pillY));
    if (ImGui::InvisibleButton("##TitleAboutHit", ImVec2(pillW, pillH))) {
        openAboutModal_ = true;
    }
    if (ImGui::IsItemHovered()) {
        dl->AddRectFilled(ImVec2(pillX, pillY), ImVec2(pillX + pillW, pillY + pillH),
                          ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.16f : 0.09f)),
                          std::round(S(7.0f)));
        ImGui::SetTooltip("%s", L("关于 Klara", "About Klara"));
    }

    // Mathematically symmetric mini Klara headphone emblem + optically dead-level "Klara" & version badge!
    const float ix = pillX + pillPadX;
    const float icx = ix + iconSz * 0.5f;
    const float icy = std::floor(pillY + pillH * 0.5f) + 0.5f;
    ImVec4 brandCol = isGameModeActive_ ? th.accentOrange : th.accent;
    drawKlaraEmblem(dl, icx, icy, iconSz * 0.5f, ImGui::GetColorU32(brandCol));

    // Bold "Klara" optically aligned with circle center icy (Latin cap-height center == icy!)
    const float kx = std::floor(ix + iconSz + gap1);
    if (fontBold_) ImGui::PushFont(fontBold_);
    dl->AddText(ImVec2(kx, std::floor(icy - kSz.y * 0.5f + std::round(2.0f * uiScale_))),
                ImGui::GetColorU32(th.textPrimary), "Klara");
    if (fontBold_) ImGui::PopFont();

    // Version badge centered on exact same icy horizontal axis
    const float vx = std::floor(kx + kSz.x + gap2);
    const float vy = std::floor(icy - vBoxH * 0.5f);
    dl->AddRectFilled(ImVec2(vx, vy), ImVec2(vx + vBoxW, vy + vBoxH),
                      ImGui::GetColorU32(th.inputBg), std::round(S(5.0f)));
    if (fontSmall_) ImGui::PushFont(fontSmall_);
    dl->AddText(ImVec2(vx + vPadX, std::floor(icy - vSz.y * 0.5f + std::round(0.5f * uiScale_))),
                ImGui::GetColorU32(th.textSecondary), verStr.c_str());
    if (fontSmall_) ImGui::PopFont();

    // Right: Minimalist vector window controls (Minimize + Hide-to-Tray Close — no Maximize button to keep golden ratio!)
    const float ctlW = S(42);
    const float ctlStartX = p.x + width - ctlW * 2.0f;

    // 1) Minimize
    ImGui::SetCursorScreenPos(ImVec2(ctlStartX, p.y));
    if (ImGui::InvisibleButton("##WinMinBtn", ImVec2(ctlW, barH))) {
        ShowWindow(hwnd_, SW_MINIMIZE);
    }
    if (ImGui::IsItemHovered()) {
        dl->AddRectFilled(ImVec2(ctlStartX, p.y), ImVec2(ctlStartX + ctlW, p.y + barH),
                          ImGui::GetColorU32(th.inputHover));
    }
    {
        float cx = std::floor(ctlStartX + ctlW * 0.5f);
        float cy = std::floor(p.y + barH * 0.5f) + 0.5f;
        dl->AddLine(ImVec2(cx - S(5.5f), cy), ImVec2(cx + S(5.5f), cy), ImGui::GetColorU32(th.textPrimary), S(1.3f));
    }

    // 2) Close (Hide to Tray -> 0% GPU!)
    const float clsX = ctlStartX + ctlW;
    ImGui::SetCursorScreenPos(ImVec2(clsX, p.y));
    if (ImGui::InvisibleButton("##WinCloseBtn", ImVec2(ctlW, barH))) {
        hideToTrayPending_ = true;
    }
    bool clsHov = ImGui::IsItemHovered();
    if (clsHov) {
        dl->AddRectFilled(ImVec2(clsX, p.y), ImVec2(clsX + ctlW, p.y + barH), ImGui::GetColorU32(th.accentDanger));
        ImGui::SetTooltip("%s", L("隐藏至右下角托盘（零 GPU 占用）", "Hide to system tray (0% GPU)"));
    }
    drawCenteredCloseX(dl, clsX + (ctlW - barH) * 0.5f, p.y, barH, S(4.8f), S(0.75f),
                       clsHov ? IM_COL32(255, 255, 255, 255) : ImGui::GetColorU32(th.textPrimary));

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + barH));
    ImGui::Dummy(ImVec2(width, 0.0f));
}

void TrayApp::renderFrame() {
    if (themeDirty_) {
        applyImGuiTheme();
        themeDirty_ = false;
    }
    ThemePalette th = getTheme(config_.darkTheme);

    if (updateCheckDoneNotify_.exchange(false)) {
        bool hasUpd = false;
        {
            std::lock_guard<std::mutex> lk(updateMutex_);
            hasUpd = updateInfo_.hasUpdate;
        }
        if (hasUpd) {
            openUpdateModal_ = true;
        } else {
            const bool en = (config_.language == AppLang::EnUS);
            noticePopupText_ = en ? ("You are already on the latest version (v" + effectiveVersion() + ").")
                                  : ("当前已是最新版本 (v" + effectiveVersion() + ")。");
            openNoticeModal_ = true;
        }
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    // Zero root padding so custom borderless titlebar touches window edges seamlessly, then strict 12px uniform Apple grid!
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##KlaraRoot", nullptr, rootFlags);
    ImGui::PopStyleVar(2);

    const float winW = vp->Size.x;
    const float winH = vp->Size.y;
    drawCustomTitlebar(winW);

    // Strict Apple uniform 12px spacing grid + 1:1 optical titlebar symmetry (6px top == 6px bottom!)
    const float kGap = std::round(S(12.0f));
    const float contentX = kGap;
    const float contentY = std::round(S(38.0f));
    const float fullW = std::max(S(400), winW - kGap * 2.0f);
    const float headerH = std::round(S(48.0f));
    const float cardRad = std::round(14.0f * uiScale_);
    ImDrawList* rootDl = ImGui::GetWindowDrawList();

    ImGui::SetCursorPos(ImVec2(contentX, contentY));
    {
        ImVec2 hPos = ImGui::GetCursorScreenPos();
        drawSoftCardShadow(rootDl, hPos, ImVec2(hPos.x + fullW, hPos.y + headerH), cardRad, config_.darkTheme, uiScale_);
    }
    drawTopHeader(fullW);

    const float panesY = contentY + headerH + kGap;
    const float panesH = std::max(S(320), winH - panesY - kGap);
    const float leftW = std::floor((fullW - kGap) * 0.525f);
    const float rightW = fullW - kGap - leftW;

    ImGui::SetCursorPos(ImVec2(contentX, panesY));
    {
        ImVec2 lPos = ImGui::GetCursorScreenPos();
        rectLeftEq_[0] = lPos.x; rectLeftEq_[1] = lPos.y;
        rectLeftEq_[2] = lPos.x + leftW; rectLeftEq_[3] = lPos.y + panesH;
        drawSoftCardShadow(rootDl, lPos, ImVec2(lPos.x + leftW, lPos.y + panesH), cardRad, config_.darkTheme, uiScale_);
        drawSoftCardShadow(rootDl, ImVec2(lPos.x + leftW + kGap, lPos.y),
                           ImVec2(lPos.x + leftW + kGap + rightW, lPos.y + panesH), cardRad, config_.darkTheme, uiScale_);
    }

    drawLeftEqPane(leftW, panesH);
    ImGui::SetCursorPos(ImVec2(contentX + leftW + kGap, panesY));
    drawRightMicPane(rightW, panesH);

    // Clicking blank background anywhere outside interactive items & popups clears EQ band selection cleanly!
    if (selectedBandIdx_ >= -1 && !onboardingActive_ &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) {
        selectedBandIdx_ = -99;
    }

    // Modals (always centered inside main window)
    drawApoEngineModal();
    drawGameManagerModal();
    drawCalibWizardModal();
    drawWindowPickerModal();
    drawSaveAsEqModal();
    drawAboutModal();
    drawUpdateModal();
    drawHeadphoneMatchModal();

    if (openNoticeModal_) {
        ImGui::OpenPopup("##NoticePopup");
        openNoticeModal_ = false;
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(460), 0.0f), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(20)));
    if (ImGui::BeginPopupModal("##NoticePopup", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float wrapX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::PushTextWrapPos(wrapX);
        ImGui::TextUnformatted(noticePopupText_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(1, S(14)));
        float okW = S(104);
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - okW - S(22));
        if (drawSolidButton(config_.language == AppLang::EnUS ? "OK" : "确定",
                            ImVec2(okW, S(34)), th.accent, th.accentHover, th.accentActive) ||
            clickedOutsideModal() || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);

    ImGui::End();

    // Top-level dimmed spotlight backdrop rendered AFTER ##KlaraRoot (dims all child cards!) and BEFORE ##KlaraOnboardingCard!
    if (onboardingActive_) {
        drawOnboardingBackdrop(nullptr);
        drawOnboardingCard();
    }

    ImGui::Render();
    const float clearCol[4] = {th.winBg.x, th.winBg.y, th.winBg.z, 1.0f};
    d3dContext_->OMSetRenderTargets(1, &mainRtv_, nullptr);
    d3dContext_->ClearRenderTargetView(mainRtv_, clearCol);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    swapChain_->Present(1, 0);
}

void TrayApp::drawTopHeader(float width) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    const float headerH = std::round(S(48.0f));
    const float btnH = std::round(S(30.0f));
    const float rowStartY = std::floor((headerH - btnH) * 0.5f); // EXACT 1:1 top & bottom symmetry!

    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.headerBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), 0.0f));
    ImGui::BeginChild("##TopHeader", ImVec2(width, headerH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::SetCursorPosY(rowStartY);
    const float rowScreenY = ImGui::GetWindowPos().y + rowStartY;

    // Left Status Anchor: Standalone KlaraAPO Engine Status Pill
    {
        ImVec2 ap = ImGui::GetCursorScreenPos();
        rectApo_[0] = ap.x; rectApo_[1] = ap.y;
        rectApo_[2] = ap.x + S(154); rectApo_[3] = ap.y + btnH;
        bool klaraOn = apoStatus_.anyEndpointInstalled;
        bool verified = apoStatus_.engineActiveInAudiodg;
        bool clicked = false;
        if (verified) {
            clicked = drawSoftStatusPill("##ApoPill", L("KlaraAPO 独立运行", "KlaraAPO Active"),
                                         ImVec2(S(154), btnH), th.accentGreen, config_.darkTheme, uiScale_, true);
        } else if (klaraOn) {
            clicked = drawSoftStatusPill("##ApoPill", L("KlaraAPO 已就绪", "KlaraAPO Ready"),
                                         ImVec2(S(154), btnH), th.accent, config_.darkTheme, uiScale_, true);
        } else {
            clicked = drawSolidButton(L("安装独立 KlaraAPO", "Install KlaraAPO"),
                                      ImVec2(S(154), btnH), th.accent, th.accentHover, th.accentActive);
        }
        if (clicked) {
            refreshApoStatus();
            openApoModal_ = true;
        }
    }

    // Live EQ Badge — mathematically dead-level horizontal center with KlaraAPO pill!
    ImGui::SameLine(0.0f, S(14));
    ImGui::SetCursorPosY(rowStartY);
    std::string eqBadge;
    ImVec4 pillCol = th.accent;
    if (isEqBypassed_) {
        eqBadge = L("● 耳机原声 (关EQ)", "● Raw Audio (EQ Off)");
        pillCol = th.textSecondary;
    } else if (isGameModeActive_) {
        eqBadge = std::string(L("● 游戏EQ: ", "● Game EQ: ")) + ConfigStore::wideToUtf8(config_.gameEqFile);
        if (!activeGameName_.empty()) eqBadge += " [" + ConfigStore::wideToUtf8(activeGameName_) + "]";
        pillCol = th.accentOrange;
    } else {
        eqBadge = std::string(L("● 一般EQ: ", "● Normal EQ: ")) + ConfigStore::wideToUtf8(config_.normalEqFile);
        pillCol = th.accent;
    }
    drawCenteredRowText(eqBadge.c_str(), pillCol, rowScreenY, btnH);

    // Check if an Antigravity-style calm Apple Blue update pill should appear
    bool showUpdatePill = false;
    std::string latestTag;
    {
        std::lock_guard<std::mutex> lk(updateMutex_);
        if (updateInfo_.hasUpdate && !updateInfo_.tagName.empty()) {
            showUpdatePill = true;
            latestTag = updateInfo_.tagName;
        }
    }

    // Right Utility Actions: [Optional Solid Blue Update Pill] / Game Auto-Switch / Theme / Language / Auto-Start / Config Menu
    char gameBtnLbl[48];
    std::snprintf(gameBtnLbl, sizeof(gameBtnLbl), L("游戏自动切换 (%d)", "Auto Games (%d)"),
                  static_cast<int>(config_.gameProcesses.size()));
    std::string updLbl = showUpdatePill ? (std::string(L("新版本 ", "Update ")) + latestTag) : "";
    const float wUpd = showUpdatePill ? std::max(S(102), ImGui::CalcTextSize(updLbl.c_str()).x + S(22)) : 0.0f;
    const float updGap = showUpdatePill ? S(6) : 0.0f;
    const float wGame = S(130), wTheme = S(78), wLang = S(74), wAuto = S(64), wCfg = S(74);
    const float totalRight = wUpd + updGap + wGame + wTheme + wLang + wAuto + wCfg + S(24);
    float rightX = width - totalRight - S(14);
    if (rightX > ImGui::GetCursorPosX() + S(10)) {
        ImGui::SameLine();
        ImGui::SetCursorPos(ImVec2(rightX, rowStartY));
        if (showUpdatePill) {
            if (drawSolidButton(updLbl.c_str(), ImVec2(wUpd, btnH), th.accent, th.accentHover, th.accentActive)) {
                openUpdateModal_ = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("发现新版本，点击查看并一键重启更新",
                                          "New release available — click to download & restart"));
            }
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(rowStartY);
        }
        if (ImGui::Button(gameBtnLbl, ImVec2(wGame, btnH))) {
            openGameModal_ = true;
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        if (ImGui::Button(config_.darkTheme ? L("浅色主题", "Light") : L("暗色主题", "Dark"), ImVec2(wTheme, btnH))) {
            config_.darkTheme = !config_.darkTheme;
            themeDirty_ = true;
            saveConfig();
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        if (ImGui::Button(en ? "简体中文" : "English", ImVec2(wLang, btnH))) {
            config_.language = en ? AppLang::ZhCN : AppLang::EnUS;
            saveConfig();
            addOrUpdateTrayIcon();
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        bool autoClicked = autoRunEnabled_
            ? drawSoftStatusPill("##AutoRunPill", L("自启", "Auto"), ImVec2(wAuto, btnH),
                                 th.accentGreen, config_.darkTheme, uiScale_, true)
            : ImGui::Button(L("自启", "Auto"), ImVec2(wAuto, btnH));
        if (autoClicked) {
            autoRunEnabled_ = !autoRunEnabled_;
            config_.startMinimized = autoRunEnabled_;
            ConfigStore::setAutoRunEnabled(autoRunEnabled_);
            saveConfig();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", autoRunEnabled_
                ? L("开机自启已开启（静默隐藏至右下角托盘，零 GPU 占用）\n点击关闭",
                    "Launch at Windows startup minimized to tray (0% GPU) — ON\nClick to disable")
                : L("开机自启已关闭 — 点击开启开机自动启动至托盘",
                    "Launch at startup — OFF\nClick to enable"));
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        {
            const char* cfgTxt = L("配置", "Menu");
            ImVec2 bp = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##ConfigMenuBtn", ImVec2(wCfg, btnH))) {
                cfgMenuAnchorX_ = bp.x + wCfg;
                cfgMenuAnchorY_ = bp.y + btnH + S(6);
                ImGui::OpenPopup("##ConfigBackupMenu");
            }
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            ImVec2 tSz = ImGui::CalcTextSize(cfgTxt);
            const float chevW = S(8.0f);
            const float gapX = S(5.0f);
            const float totalW = tSz.x + gapX + chevW;
            const float tx = std::floor(bp.x + (wCfg - totalW) * 0.5f);
            const float ty = std::floor(bp.y + (btnH - tSz.y) * 0.5f);
            bdl->AddText(ImVec2(tx, ty), ImGui::GetColorU32(th.textPrimary), cfgTxt);
            const float cx = tx + tSz.x + gapX + chevW * 0.5f;
            const float cy = bp.y + btnH * 0.5f + S(0.5f);
            const ImU32 chevCol = ImGui::GetColorU32(th.textSecondary);
            bdl->AddLine(ImVec2(cx - S(3.2f), cy - S(1.6f)), ImVec2(cx, cy + S(1.8f)), chevCol, S(1.4f));
            bdl->AddLine(ImVec2(cx, cy + S(1.8f)), ImVec2(cx + S(3.2f), cy - S(1.6f)), chevCol, S(1.4f));
        }

        // Anchored directly below the "配置 v" button, right-aligned, with macOS S(6) rounded menu items!
        ImGui::SetNextWindowPos(ImVec2(cfgMenuAnchorX_, cfgMenuAnchorY_), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(S(196), 0.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(7), S(7)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, S(2)));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, S(10.0f));
        if (ImGui::BeginPopup("##ConfigBackupMenu")) {
            const float mW = ImGui::GetContentRegionAvail().x;
            if (drawAppleMenuItem("##CfgExp", L("导出全套配置 (.klara)...", "Export Full Config (.klara)..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                exportFullConfig();
            }
            if (drawAppleMenuItem("##CfgImp", L("导入全套配置 (.klara)...", "Import Full Config (.klara)..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                importFullConfig();
            }
            ImGui::Dummy(ImVec2(1, S(2)));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(1, S(2)));
            if (drawAppleMenuItem("##CfgGuide", L("新手指引", "Quick Start Guide"),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                onboardingActive_ = true;
                onboardingStep_ = 0;
            }
            if (drawAppleMenuItem("##CfgUpd", L("检查新版本...", "Check for Updates..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                startUpdateCheckAsync(true);
            }
            if (drawAppleMenuItem("##CfgAbt", L("关于 Klara", "About Klara"),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                openAboutModal_ = true;
            }
            ImGui::Dummy(ImVec2(1, S(2)));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(1, S(2)));
            // Direct full exit (does NOT hide to tray!)
            {
                const float rowH = std::round(30.0f * uiScale_);
                ImVec2 ep = ImGui::GetCursorScreenPos();
                ImDrawList* edl = ImGui::GetWindowDrawList();
                bool exClk = ImGui::InvisibleButton("##CfgExit", ImVec2(mW, rowH));
                bool exHov = ImGui::IsItemHovered();
                if (exHov) {
                    edl->AddRectFilled(ep, ImVec2(ep.x + mW, ep.y + rowH),
                                       ImGui::GetColorU32(ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, config_.darkTheme ? 0.22f : 0.12f)),
                                       std::round(6.0f * uiScale_));
                }
                const char* exLbl = L("退出 Klara", "Exit Klara");
                ImVec2 esz = ImGui::CalcTextSize(exLbl);
                edl->AddText(ImVec2(ep.x + std::round(10.0f * uiScale_), std::floor(ep.y + (rowH - esz.y) * 0.5f)),
                             ImGui::GetColorU32(th.accentDanger), exLbl);
                if (exClk) {
                    ImGui::CloseCurrentPopup();
                    PostMessageW(hwnd_, WM_COMMAND, IDM_EXIT, 0);
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(3);
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void TrayApp::drawLeftEqPane(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##LeftEqPane", ImVec2(width, height), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const float innerW = ImGui::GetContentRegionAvail().x;
    const float paneOriginY = ImGui::GetCursorPosY();

    // 1. Section Header — locked to EXACT same S(30) row height as Right Pane's header for 100% horizontal alignment!
    const float titleRowH = S(30);
    const float headerRowY = ImGui::GetCursorPosY();
    const float headerScrY = ImGui::GetCursorScreenPos().y;
    const float peakDb = isEqBypassed_ ? 0.0f : editorEq_.peakGainDb();
    const bool isClipping = (!isEqBypassed_ && peakDb > 0.05f);

    if (fontBold_) ImGui::PushFont(fontBold_);
    drawCenteredRowText(L("耳机 EQ 调音台", "Headphone EQ Studio"), th.textPrimary, headerScrY, titleRowH);
    if (fontBold_) ImGui::PopFont();
    if (editorDirty_) {
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(headerRowY);
        drawCenteredRowText(L("● 实时试听中", "● Live Preview"), th.accentOrange, headerScrY, titleRowH);
    } else if (!lastErrorText_.empty()) {
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(headerRowY);
        drawCenteredRowText(ConfigStore::wideToUtf8(lastErrorText_).c_str(), th.accentDanger, headerScrY, titleRowH);
    }

    // Right-aligned Peak Gain readout + Auto Anti-Clip pill (vertically centered in titleRowH!)
    {
        char peakBuf[48];
        std::snprintf(peakBuf, sizeof(peakBuf), L("峰值增益 %+.1f dB", "Peak %+.1f dB"), peakDb);
        if (fontSmall_) ImGui::PushFont(fontSmall_);
        const float peakTxtW = ImGui::CalcTextSize(peakBuf).x;
        const float fixBtnW = isClipping ? S(64) : 0.0f;
        const float fixGap = isClipping ? S(6) : 0.0f;
        const float rightEdgeX = S(14) + innerW;
        const float startX = rightEdgeX - peakTxtW - fixGap - fixBtnW;
        if (startX > ImGui::GetCursorPosX() + S(8)) {
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(startX, headerRowY));
            drawCenteredRowText(peakBuf,
                                isClipping ? th.accentDanger : (isEqBypassed_ ? th.textSecondary : th.accentGreen),
                                headerScrY, titleRowH);
            if (isClipping) {
                ImGui::SameLine(0.0f, fixGap);
                ImGui::SetCursorPosY(headerRowY + std::floor((titleRowH - S(22)) * 0.5f));
                if (drawSolidButton(L("一键防爆", "Auto"), ImVec2(fixBtnW, S(22)),
                                    th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                    pushEqUndoSnapshot();
                    editorEq_.preampDb = std::clamp(std::floor((editorEq_.preampDb - peakDb - 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
                    editorDirty_ = true;
                    editorPreviewPending_ = true;
                    saveEqDraftCache();
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", L("自动调低总增益，使峰值增益保持在 -0.1 dB（防止削波爆音）",
                                              "Auto-adjust Preamp so Peak gain stays at -0.1 dB (zero clipping)"));
                }
            }
        }
        if (fontSmall_) ImGui::PopFont();
    }

    // 2. macOS Sonoma Animated Segmented Control ("EQ Off" FIRST!)
    const char* modeLabels[4] = {
        L("关闭 EQ (原声)", "EQ Off (Raw)"),
        L("自动检测游戏",   "Auto Game"),
        L("强制一般 EQ",    "Normal EQ"),
        L("强制游戏 EQ",    "Game EQ")
    };
    const int curModeIdx = static_cast<int>(config_.eqMode);
    ImVec4 segActiveCol = (curModeIdx == 0) ? th.textSecondary
                                            : ((curModeIdx == 3 || (curModeIdx == 1 && isGameModeActive_)) ? th.accentOrange : th.accent);
    int segClicked = drawSegmentedControl("##EqModeSeg", modeLabels, 4, curModeIdx, eqModeAnimPos_,
                                          innerW, S(34), th, config_.darkTheme, uiScale_, segActiveCol);
    if (segClicked >= 0) {
        config_.eqMode = static_cast<EqSwitchMode>(segClicked);
        saveConfig();
        evaluateEqState(true);
        if (segClicked == 1) {
            const std::wstring& activeFile = isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile;
            if (!activeFile.empty()) loadProfileIntoEditor(activeFile);
        } else if (segClicked == 2 && !config_.normalEqFile.empty()) {
            loadProfileIntoEditor(config_.normalEqFile);
        } else if (segClicked == 3 && !config_.gameEqFile.empty()) {
            loadProfileIntoEditor(config_.gameEqFile);
        }
    }

    // Zero-cost clipboard sequence check + Global Ctrl+V / Ctrl+Z / Ctrl+Y EQ shortcuts (when not typing in a text field)
    refreshClipboardEqAvailability();
    if (!ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) && ImGui::GetIO().KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            tryPasteEqFromClipboard(false);
        } else if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (ImGui::GetIO().KeyShift) redoEqEdit();
            else undoEqEdit();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            redoEqEdit();
        }
    }

    // 3. Output Playback Device Switcher (Per-Device Independent EQ Memory + Inline Install APO Pill!)
    const float actH = ImGui::GetFrameHeight();
    const char* outLbl = L("输出:", "Out:");
    const char* presetLbl = L("预设:", "EQ:");
    const float sharedLblW = std::max(ImGui::CalcTextSize(outLbl).x, ImGui::CalcTextSize(presetLbl).x);
    {
        const float outRowY = ImGui::GetCursorPosY();
        const float outRowScrY = ImGui::GetCursorScreenPos().y;
        drawCenteredRowText(outLbl, th.textSecondary, outRowScrY, actH);
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPos(ImVec2(S(14) + sharedLblW + S(6), outRowY));

        std::vector<const RenderEndpointInfo*> physEps;
        physEps.reserve(apoEndpoints_.size());
        for (const auto& ep : apoEndpoints_) {
            if (!WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) {
                physEps.push_back(&ep);
            }
        }
        if (physEps.empty()) {
            for (const auto& ep : apoEndpoints_) physEps.push_back(&ep);
        }

        std::vector<std::string> outNames;
        outNames.reserve(physEps.size());
        int curOutIdx = -1;
        for (size_t i = 0; i < physEps.size(); ++i) {
            outNames.push_back(ConfigStore::wideToUtf8(physEps[i]->friendlyName));
            if (physEps[i]->isDefault || (!activeOutputGuid_.empty() && physEps[i]->guid == activeOutputGuid_)) {
                if (curOutIdx < 0 || physEps[i]->isDefault) curOutIdx = static_cast<int>(i);
            }
        }
        if (curOutIdx < 0 && !physEps.empty()) curOutIdx = 0;

        const bool curHasApo = (curOutIdx >= 0 && curOutIdx < static_cast<int>(physEps.size()) &&
                                physEps[curOutIdx]->apoState == EndpointApoState::KlaraInstalled);
        const float wInstApo = (!curHasApo && curOutIdx >= 0) ? S(82) : 0.0f;
        const float instGap = (wInstApo > 0.0f) ? S(6) : 0.0f;
        const float outCmbW = std::max(S(160), innerW - sharedLblW - S(6) - wInstApo - instGap);
        std::string curOutLabel = (curOutIdx >= 0) ? outNames[curOutIdx] : L("(未检测到输出设备)", "(No Playback Device)");
        int newOutIdx = curOutIdx;
        if (drawAppleDropdown("##OutPlayCmb", curOutLabel.c_str(), outNames, curOutIdx, outCmbW, actH,
                              th, config_.darkTheme, uiScale_, newOutIdx) &&
            newOutIdx >= 0 && newOutIdx < static_cast<int>(physEps.size()) && newOutIdx != curOutIdx) {
            persistCurrentDeviceEqBinding();
            KlaraApoInstaller::setDefaultPlaybackEndpoint(physEps[newOutIdx]->fullId);
            refreshApoStatus();
            syncActiveOutputDevice(true);
            evaluateEqState(true);
        }
        if (wInstApo > 0.0f && curOutIdx >= 0) {
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(outRowY);
            if (drawSoftStatusPill("##QuickInstApo", L("安装 APO", "Install APO"), ImVec2(wInstApo, actH),
                                   th.accent, config_.darkTheme, uiScale_, false)) {
                runApoAction(true, physEps[curOutIdx]->guid);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("当前输出设备尚未挂载 KlaraAPO，点击一键安装",
                                          "KlaraAPO is not installed on this output device yet — click to install"));
            }
        }
    }

    // 4. Clean Single-Row Preset Bar + Seamless Dropdown + Independent Normal/Game Lock-In + Highlighted Save-As on Draft!
    const float wHp = en ? S(88) : S(62), wNew = S(52), wSave = S(48), wAs = S(48), wDel = S(46), wDir = S(46);
    const float rightBtnsW = wHp + wNew + wSave + wAs + wDel + wDir + S(20);
    const float row3Y = ImGui::GetCursorPosY();
    const float row3ScreenY = ImGui::GetCursorScreenPos().y;

    drawCenteredRowText(presetLbl, th.textSecondary, row3ScreenY, actH);
    ImGui::SameLine(0.0f, S(6));
    ImGui::SetCursorPos(ImVec2(S(14) + sharedLblW + S(6), row3Y));
    float comboW = std::max(S(110), innerW - sharedLblW - S(6) - rightBtnsW - S(6));
    std::string edName = ConfigStore::wideToUtf8(editorEq_.fileName);
    std::string dispEqName = hasUnsavedPasteDraft_
        ? (std::string(L("[草稿] ", "[Draft] ")) + ConfigStore::wideToUtf8(pasteDraftSuggestedName_.empty() ? editorEq_.fileName : pasteDraftSuggestedName_))
        : edName;
    {
        std::vector<std::string> profNames;
        profNames.reserve(eqProfiles_.size());
        int curProfIdx = -1;
        for (size_t i = 0; i < eqProfiles_.size(); ++i) {
            profNames.push_back(ConfigStore::wideToUtf8(eqProfiles_[i]));
            if (!hasUnsavedPasteDraft_ && ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(editorEq_.fileName)) {
                curProfIdx = static_cast<int>(i);
            }
        }
        int newProfIdx = curProfIdx;
        if (drawAppleDropdown("##EditEqCmb", dispEqName.c_str(), profNames, curProfIdx, comboW, actH,
                              th, config_.darkTheme, uiScale_, newProfIdx) &&
            newProfIdx >= 0 && newProfIdx < static_cast<int>(eqProfiles_.size())) {
            const std::wstring& picked = eqProfiles_[newProfIdx];
            clearEqDraftCache();
            loadProfileIntoEditor(picked);
            // Independent Normal EQ vs Game EQ lock-in + Per-Device Memory!
            const bool editingGameSlot = (config_.eqMode == EqSwitchMode::ForceGame) ||
                                         (config_.eqMode == EqSwitchMode::Auto && isGameModeActive_);
            if (editingGameSlot) config_.gameEqFile = picked;
            else config_.normalEqFile = picked;
            persistCurrentDeviceEqBinding();
            saveConfig();
            evaluateEqState(true);
        }
    }

    ImGui::SameLine(0.0f, S(6));
    ImGui::SetCursorPosY(row3Y);
    if (drawSoftStatusPill("##AutoEqBtn", L("耳机库", "Headphones"), ImVec2(wHp, actH),
                           th.accent, config_.darkTheme, uiScale_, false)) {
        openAutoEqModal_ = true;
        startAutoEqLoadAsync(false);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", L("打开耳机库 (5,000+ AutoEq) 与「听感调音」个性化纯音测听",
                                  "Open Headphone Library (5,000+ AutoEq) & Personalized Hearing Tune"));
    }
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    if (ImGui::Button(L("+新建", "+New"), ImVec2(wNew, actH))) {
        saveAsIsNew_ = true;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "custom_eq.txt");
        openSaveAsModal_ = true;
    }
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    ImGui::BeginDisabled(hasUnsavedPasteDraft_);
    if (editorDirty_ && !hasUnsavedPasteDraft_) {
        if (drawSolidButton(L("保存", "Save"), ImVec2(wSave, actH), th.accent, th.accentHover, th.accentActive)) {
            saveEditorEq(editorEq_.fileName);
        }
    } else if (ImGui::Button(L("保存", "Save"), ImVec2(wSave, actH))) {
        saveEditorEq(editorEq_.fileName);
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    bool openSaveAsClicked = hasUnsavedPasteDraft_
        ? drawSolidButton(L("另存", "As"), ImVec2(wAs, actH), th.accent, th.accentHover, th.accentActive)
        : ImGui::Button(L("另存", "As"), ImVec2(wAs, actH));
    if (openSaveAsClicked) {
        saveAsIsNew_ = false;
        std::string sug = hasUnsavedPasteDraft_ && !pasteDraftSuggestedName_.empty()
            ? ConfigStore::wideToUtf8(pasteDraftSuggestedName_) : edName;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "%s", sug.c_str());
        openSaveAsModal_ = true;
    }
    if (hasUnsavedPasteDraft_ && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", L("当前为剪贴板粘贴草稿，请点击另存为正式 .txt 预设",
                                  "Unsaved pasted draft — click to save as a permanent .txt profile"));
    }
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    ImGui::BeginDisabled(eqProfiles_.size() <= 1);
    if (ImGui::Button(L("删除", "Del"), ImVec2(wDel, actH))) deleteEditorEq();
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    if (ImGui::Button(L("目录", "Dir"), ImVec2(wDir, actH))) {
        ShellExecuteW(hwnd_, L"open", eapo_.localProfilesDir().c_str(), nullptr, nullptr, SW_SHOW);
    }

    // Dynamic vertical budget -> guarantees ZERO bottom clipping & 100% baseline match with Right Pane!
    const float inspectorH = S(46);
    const float usedSoFar = ImGui::GetCursorPosY() - paneOriginY;
    const float totalInnerH = height - S(24);
    const float deckBudget = std::max(S(220), totalInnerH - usedSoFar - inspectorH - S(14));
    const float graphH = std::floor(deckBudget * 0.46f);
    const float faderH = deckBudget - graphH;

    // 4. TOP GRAPH: Clean 0-dB-Centered Waveform (Plan A) — NO dots, X-axis aligned to actual bands, RED clipping caps!
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##EqGraphCard", ImVec2(innerW, graphH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 gPos = ImGui::GetWindowPos();
        const ImVec2 gSize = ImGui::GetWindowSize();

        const float padL = std::floor(S(42));
        const float padR = std::floor(S(16));
        const float padT = std::floor(S(28)); // Generous top breathing room for zone labels!
        const float padB = std::floor(S(24));
        const float plotX0 = gPos.x + padL;
        const float plotY0 = gPos.y + padT;
        const float plotW = std::max(80.0f, gSize.x - padL - padR);
        const float plotH = std::max(60.0f, gSize.y - padT - padB);
        const float plotX1 = plotX0 + plotW;
        const float plotY1 = plotY0 + plotH;

        constexpr float kMinHz = 20.0f;
        constexpr float kMaxHz = 20000.0f;
        constexpr float kMaxDb = 15.0f;
        const float logMin = std::log10(kMinHz);
        const float logMax = std::log10(kMaxHz);

        auto freqToX = [&](float hz) -> float {
            float t = (std::log10(std::clamp(hz, kMinHz, kMaxHz)) - logMin) / (logMax - logMin);
            return plotX0 + t * plotW;
        };
        auto dbToY = [&](float db) -> float {
            float t = (kMaxDb - std::clamp(db, -kMaxDb, kMaxDb)) / (2.0f * kMaxDb);
            return plotY0 + t * plotH;
        };

        if (fontSmall_) ImGui::PushFont(fontSmall_);

        const struct { const char* zh; const char* en; float hz; } zones[6] = {
            {"超低音", "SUB",        34.0f},
            {"低音",   "BASS",       92.0f},
            {"中低频", "LOW MIDS",   260.0f},
            {"中频",   "MID",        900.0f},
            {"中高频", "UPPER MIDS", 3200.0f},
            {"高频",   "HIGHS",      11000.0f}
        };
        for (const auto& z : zones) {
            const char* zTxt = en ? z.en : z.zh;
            ImVec2 sz = ImGui::CalcTextSize(zTxt);
            dl->AddText(ImVec2(std::floor(freqToX(z.hz) - sz.x * 0.5f), std::floor(gPos.y + S(8))),
                        ImGui::GetColorU32(th.textSecondary), zTxt);
        }

        // X-axis vertical gridlines & labels aligned directly to the active EQ bands (e.g. 75, 220, 1000, 3000, 5500, 14000)!
        std::vector<float> bandTicks;
        bandTicks.reserve(editorEq_.bands.size());
        for (const auto& b : editorEq_.bands) bandTicks.push_back(b.freqHz);
        std::sort(bandTicks.begin(), bandTicks.end());

        // Outer boundary lines at 20 Hz and 20000 Hz
        dl->AddLine(ImVec2(std::floor(plotX0) + 0.5f, plotY0), ImVec2(std::floor(plotX0) + 0.5f, plotY1),
                    ImGui::GetColorU32(th.graphGrid), 1.0f);
        dl->AddLine(ImVec2(std::floor(plotX1) + 0.5f, plotY0), ImVec2(std::floor(plotX1) + 0.5f, plotY1),
                    ImGui::GetColorU32(th.graphGrid), 1.0f);

        float lastLblRight = -1e9f;
        if (bandTicks.empty() || freqToX(bandTicks.front()) - plotX0 > S(30)) {
            std::string lbl = "20";
            ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
            float tx = std::floor(plotX0 - sz.x * 0.5f);
            dl->AddText(ImVec2(tx, std::floor(plotY1 + S(4))), ImGui::GetColorU32(th.textSecondary), lbl.c_str());
            lastLblRight = tx + sz.x + S(6);
        }
        for (float f : bandTicks) {
            float x = std::floor(freqToX(f)) + 0.5f;
            dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1), ImGui::GetColorU32(th.graphGrid), 1.0f);
            std::string lbl = formatFreqFull(f);
            ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
            float tx = std::floor(std::clamp(x - sz.x * 0.5f, gPos.x + 2.0f, gPos.x + gSize.x - sz.x - 2.0f));
            if (tx >= lastLblRight) {
                dl->AddText(ImVec2(tx, std::floor(plotY1 + S(4))), ImGui::GetColorU32(th.textPrimary), lbl.c_str());
                lastLblRight = tx + sz.x + S(6);
            }
        }
        if (bandTicks.empty() || plotX1 - freqToX(bandTicks.back()) > S(38)) {
            std::string lbl = "20000";
            ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
            float tx = std::floor(std::min(plotX1 - sz.x * 0.5f, gPos.x + gSize.x - sz.x - S(4)));
            if (tx >= lastLblRight) {
                dl->AddText(ImVec2(tx, std::floor(plotY1 + S(4))), ImGui::GetColorU32(th.textSecondary), lbl.c_str());
            }
        }

        const float gridDb[5] = {12.0f, 6.0f, 0.0f, -6.0f, -12.0f};
        for (float d : gridDb) {
            float y = std::floor(dbToY(d)) + 0.5f;
            bool isZero = (std::fabs(d) < 0.1f);
            dl->AddLine(ImVec2(plotX0, y), ImVec2(plotX1, y),
                        ImGui::GetColorU32(isZero ? th.graphZero : th.graphGrid), isZero ? 1.5f : 1.0f);
            char dbLbl[12];
            if (isZero) std::snprintf(dbLbl, sizeof(dbLbl), "0");
            else std::snprintf(dbLbl, sizeof(dbLbl), "%+.0f", d);
            ImVec2 sz = ImGui::CalcTextSize(dbLbl);
            dl->AddText(ImVec2(std::floor(plotX0 - sz.x - S(7)), std::floor(y - sz.y * 0.5f)),
                        ImGui::GetColorU32(th.textSecondary), dbLbl);
        }
        if (fontSmall_) ImGui::PopFont();

        // Plan A Curve + Apple Audio/Stocks Per-Vertex Vertical Gradient Fade (ZERO vertical stripes!)
        constexpr int kCurvePts = 220;
        ImVec2 curvePts[kCurvePts];
        float actualOutDb[kCurvePts];
        const float zeroY = dbToY(0.0f);
        ImVec4 curveCol = isEqBypassed_ ? th.textSecondary : (isGameModeActive_ ? th.accentOrange : th.accent);
        ImU32 curveColU32 = ImGui::GetColorU32(curveCol);
        ImU32 fillTopCol = ImGui::GetColorU32(ImVec4(curveCol.x, curveCol.y, curveCol.z, config_.darkTheme ? 0.34f : 0.24f));
        ImU32 fillBotCol = ImGui::GetColorU32(ImVec4(curveCol.x, curveCol.y, curveCol.z, 0.0f));
        ImU32 clipLineCol = ImGui::GetColorU32(th.accentDanger);
        ImU32 clipTopCol = ImGui::GetColorU32(ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z,
                                                     config_.darkTheme ? 0.42f : 0.32f));
        ImU32 clipBotCol = ImGui::GetColorU32(ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, 0.0f));

        for (int i = 0; i < kCurvePts; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
            float hz = std::pow(10.0f, logMin + t * (logMax - logMin));
            float rawDb = isEqBypassed_ ? 0.0f : editorEq_.totalMagnitudeDb(hz, false);
            actualOutDb[i] = isEqBypassed_ ? 0.0f : (rawDb + editorEq_.preampDb);
            curvePts[i] = ImVec2(plotX0 + t * plotW, dbToY(rawDb));
        }

        // True hardware-interpolated vertical gradient fade from curve line down to 0% alpha at 0 dB!
        for (int i = 0; i + 1 < kCurvePts; ++i) {
            const float a0 = actualOutDb[i];
            const float a1 = actualOutDb[i + 1];
            const ImVec2 p0 = curvePts[i];
            const ImVec2 p1 = curvePts[i + 1];
            if (a0 <= 0.05f && a1 <= 0.05f) {
                addVertGradientQuad(dl, p0, p1, zeroY, fillTopCol, fillBotCol);
            } else if (a0 > 0.05f && a1 > 0.05f) {
                addVertGradientQuad(dl, p0, p1, zeroY, clipTopCol, clipBotCol);
            } else {
                float frac = (a0 - 0.05f) / (a0 - a1);
                ImVec2 pc(p0.x + (p1.x - p0.x) * frac, p0.y + (p1.y - p0.y) * frac);
                addVertGradientQuad(dl, p0, pc, zeroY, (a0 > 0.05f) ? clipTopCol : fillTopCol, (a0 > 0.05f) ? clipBotCol : fillBotCol);
                addVertGradientQuad(dl, pc, p1, zeroY, (a1 > 0.05f) ? clipTopCol : fillTopCol, (a1 > 0.05f) ? clipBotCol : fillBotCol);
            }
        }

        // Crisp 2.5px pure EQ curve (no dots!) — clipping peak caps glow RED!
        for (int i = 0; i + 1 < kCurvePts; ++i) {
            const float a0 = actualOutDb[i];
            const float a1 = actualOutDb[i + 1];
            const ImVec2 p0 = curvePts[i];
            const ImVec2 p1 = curvePts[i + 1];
            if (a0 <= 0.05f && a1 <= 0.05f) {
                dl->AddLine(p0, p1, curveColU32, 2.5f);
            } else if (a0 > 0.05f && a1 > 0.05f) {
                dl->AddLine(p0, p1, clipLineCol, 2.6f);
            } else {
                float frac = (a0 - 0.05f) / (a0 - a1);
                ImVec2 pc(p0.x + (p1.x - p0.x) * frac, p0.y + (p1.y - p0.y) * frac);
                dl->AddLine(p0, pc, (a0 > 0.05f) ? clipLineCol : curveColU32, 2.5f);
                dl->AddLine(pc, p1, (a1 > 0.05f) ? clipLineCol : curveColU32, 2.5f);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 5. BOTTOM FADERS: Recessed Ceramic Well + Apple Tactile Hover Faders + Direct Click-to-Type dB & Hz!
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), S(8)));
    ImGui::BeginChild("##EqFaderDeck", ImVec2(innerW, faderH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const ImVec2 inner = ImGui::GetContentRegionAvail();
        const int totalCols = 1 + static_cast<int>(editorEq_.bands.size());
        const float colW = std::floor(inner.x / static_cast<float>(std::max(1, totalCols)));
        const float faderTrackH = std::max(S(70), inner.y - (config_.showQFactor ? S(44) : S(22)));
        const ImVec2 deckOrigin = ImGui::GetCursorScreenPos();
        const float deckOriginX = std::floor(deckOrigin.x + (inner.x - colW * totalCols) * 0.5f);
        const float deckOriginY = std::floor(deckOrigin.y);

        ImVec2 inlineEditAnchor{}; // (centerX, topY)
        bool inlineEditPosValid = false;

        // Column -1: Preamp / 总增益 (all columns locked to exact shared deckOriginY -> zero vertical drift!)
        {
            ImGui::SetCursorScreenPos(ImVec2(deckOriginX, deckOriginY));
            bool clicked = false;
            bool beginDrag = false, wheelOrDbl = false;
            FaderInlineClick ic = FaderInlineClick::None;
            ImVec2 topAnchor{}, botAnchor{}, qAnchor{};
            GlobalUndoSnapshot preSnapshot = captureGlobalSnapshot();
            bool changed = drawPrecisionFader("##PreampFdr", &editorEq_.preampDb, -15.0f, 15.0f,
                                   L("总增益", "Preamp"), th.accent, selectedBandIdx_ == -1, true, false,
                                   false, 1.0f, th, fontSmall_,
                                   colW, faderTrackH, uiScale_, &clicked, &ic, &topAnchor, &botAnchor, &qAnchor,
                                   &beginDrag, &wheelOrDbl);
            if (beginDrag) {
                undoStack_.push_back(preSnapshot);
                if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
                redoStack_.clear();
            } else if (wheelOrDbl) {
                ULONGLONG now = GetTickCount64();
                if (lastWheelUndoCol_ != -1 || now - lastWheelUndoTick_ > 600) {
                    undoStack_.push_back(preSnapshot);
                    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
                    redoStack_.clear();
                }
                lastWheelUndoCol_ = -1;
                lastWheelUndoTick_ = now;
            }
            if (changed) {
                selectedBandIdx_ = -1;
                editorDirty_ = true; editorPreviewPending_ = true;
                saveEqDraftCache();
            }
            if (clicked) selectedBandIdx_ = -1;
            if (ic == FaderInlineClick::EditDb) {
                inlineEditCol_ = -1;
                inlineEditField_ = 0;
                inlineEditVal_ = editorEq_.preampDb;
                std::snprintf(inlineEditBuf_, sizeof(inlineEditBuf_), "%+.1f", editorEq_.preampDb);
                inlineEditFocus_ = true;
            }
            if (inlineEditCol_ == -1) {
                inlineEditAnchor = topAnchor;
                inlineEditPosValid = true;
            }
        }

        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            ImGui::SetCursorScreenPos(ImVec2(deckOriginX + static_cast<float>(i + 1) * colW, deckOriginY));
            auto& b = editorEq_.bands[i];
            std::string fId = "##BandFdr_" + std::to_string(i);
            std::string lbl = formatFreqFull(b.freqHz);
            bool clicked = false;
            bool beginDrag = false, wheelOrDbl = false;
            FaderInlineClick ic = FaderInlineClick::None;
            ImVec2 topAnchor{}, botAnchor{}, qAnchor{};
            GlobalUndoSnapshot preSnapshot = captureGlobalSnapshot();
            bool changed = drawPrecisionFader(fId.c_str(), &b.gainDb, -15.0f, 15.0f,
                                   lbl.c_str(), th.accentOrange,
                                   selectedBandIdx_ == static_cast<int>(i), b.enabled, true,
                                   config_.showQFactor, b.q, th, fontSmall_,
                                   colW, faderTrackH, uiScale_, &clicked, &ic, &topAnchor, &botAnchor, &qAnchor,
                                   &beginDrag, &wheelOrDbl);
            if (beginDrag) {
                undoStack_.push_back(preSnapshot);
                if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
                redoStack_.clear();
            } else if (wheelOrDbl) {
                ULONGLONG now = GetTickCount64();
                if (lastWheelUndoCol_ != static_cast<int>(i) || now - lastWheelUndoTick_ > 600) {
                    undoStack_.push_back(preSnapshot);
                    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
                    redoStack_.clear();
                }
                lastWheelUndoCol_ = static_cast<int>(i);
                lastWheelUndoTick_ = now;
            }
            if (changed) {
                selectedBandIdx_ = static_cast<int>(i);
                editorDirty_ = true; editorPreviewPending_ = true;
                saveEqDraftCache();
            }
            if (clicked) selectedBandIdx_ = static_cast<int>(i);
            if (ic == FaderInlineClick::EditDb) {
                inlineEditCol_ = static_cast<int>(i);
                inlineEditField_ = 0;
                inlineEditVal_ = b.gainDb;
                std::snprintf(inlineEditBuf_, sizeof(inlineEditBuf_), "%+.1f", b.gainDb);
                inlineEditFocus_ = true;
            } else if (ic == FaderInlineClick::EditHz) {
                inlineEditCol_ = static_cast<int>(i);
                inlineEditField_ = 1;
                inlineEditVal_ = b.freqHz;
                std::snprintf(inlineEditBuf_, sizeof(inlineEditBuf_), "%.0f", b.freqHz);
                inlineEditFocus_ = true;
            } else if (ic == FaderInlineClick::EditQ) {
                inlineEditCol_ = static_cast<int>(i);
                inlineEditField_ = 2;
                inlineEditVal_ = b.q;
                std::snprintf(inlineEditBuf_, sizeof(inlineEditBuf_), "%.2f", b.q);
                inlineEditFocus_ = true;
            }
            if (inlineEditCol_ == static_cast<int>(i)) {
                inlineEditAnchor = (inlineEditField_ == 0) ? topAnchor : ((inlineEditField_ == 1) ? botAnchor : qAnchor);
                inlineEditPosValid = true;
            }
        }

        // Pixel-centered inline keyboard input capsule right on top of the fader center rail (supports dB / Hz / Q + auto-sort + Undo!)
        if (inlineEditPosValid && inlineEditCol_ >= -1 && inlineEditCol_ < static_cast<int>(editorEq_.bands.size())) {
            const float boxW = std::min(S(60), std::max(S(50), colW - S(8)));
            const float txtW = ImGui::CalcTextSize(inlineEditBuf_).x;
            const float dynPadX = std::max(S(4), std::floor((boxW - txtW) * 0.5f));
            const float centeredX = std::floor(inlineEditAnchor.x - boxW * 0.5f);
            ImGui::SetCursorScreenPos(ImVec2(centeredX, std::floor(inlineEditAnchor.y)));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(dynPadX, S(2)));
            ImGui::SetNextItemWidth(boxW);
            if (inlineEditFocus_) {
                ImGui::SetKeyboardFocusHere();
                inlineEditFocus_ = false;
            }
            bool enterPressed = ImGui::InputText("##InlineFdrEdit", inlineEditBuf_, sizeof(inlineEditBuf_),
                                                 ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue |
                                                 ImGuiInputTextFlags_AutoSelectAll);
            bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape);
            bool deactivated = ImGui::IsItemDeactivated();
            bool committed = enterPressed || ImGui::IsItemDeactivatedAfterEdit();
            ImGui::PopStyleVar();

            if (escPressed) {
                inlineEditCol_ = -99;
            } else if (committed) {
                char* endPtr = nullptr;
                float parsed = std::strtof(inlineEditBuf_, &endPtr);
                if (endPtr && endPtr != inlineEditBuf_) {
                    pushEqUndoSnapshot();
                    if (inlineEditField_ == 0) {
                        float v = std::clamp(std::round(parsed * 10.0f) / 10.0f, -15.0f, 15.0f);
                        if (inlineEditCol_ == -1) editorEq_.preampDb = v;
                        else editorEq_.bands[inlineEditCol_].gainDb = v;
                    } else if (inlineEditField_ == 1 && inlineEditCol_ >= 0) {
                        editorEq_.bands[inlineEditCol_].freqHz = std::clamp(std::round(parsed), 20.0f, 20000.0f);
                        selectedBandIdx_ = inlineEditCol_;
                        sortEqBandsKeepSelection();
                    } else if (inlineEditField_ == 2 && inlineEditCol_ >= 0) {
                        editorEq_.bands[inlineEditCol_].q = std::clamp(std::round(parsed * 100.0f) / 100.0f, 0.20f, 10.0f);
                    }
                    editorDirty_ = true;
                    editorPreviewPending_ = true;
                    saveEqDraftCache();
                }
                inlineEditCol_ = -99;
            } else if (deactivated) {
                inlineEditCol_ = -99;
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 6. Plan 9A: Minimalist Symmetrical EQ Toolbar — exact S(46) height aligned with Right Pane's Fun FX bar!
    ImGui::SetCursorPosY(height - S(12) - inspectorH);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), 0.0f));
    ImGui::BeginChild("##EqInspectorBar", ImVec2(innerW, inspectorH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float ctrlH = ImGui::GetFrameHeight();
        const float rowY = std::floor((inspectorH - ctrlH) * 0.5f);
        ImGui::SetCursorPos(ImVec2(S(12), rowY));

        ImGui::BeginDisabled(editorEq_.bands.size() >= 12);
        if (ImGui::Button(L("+ 添加频段", "+ Add Band"), ImVec2(S(94), ctrlH))) {
            pushEqUndoSnapshot();
            EqBand nb;
            nb.gainDb = 0.0f; nb.q = 1.41f;
            // Pick a clean geometric midpoint next to the selected band (or 1000 Hz) and sort ascending!
            float newHz = 1000.0f;
            if (!editorEq_.bands.empty()) {
                int ref = std::clamp(selectedBandIdx_, 0, static_cast<int>(editorEq_.bands.size()) - 1);
                if (ref + 1 < static_cast<int>(editorEq_.bands.size())) {
                    newHz = std::round(std::sqrt(editorEq_.bands[ref].freqHz * editorEq_.bands[ref + 1].freqHz));
                } else if (editorEq_.bands[ref].freqHz < 12000.0f) {
                    newHz = std::round(std::min(16000.0f, editorEq_.bands[ref].freqHz * 1.6f));
                } else {
                    newHz = std::round(std::max(30.0f, editorEq_.bands[ref].freqHz * 0.65f));
                }
            }
            nb.freqHz = std::clamp(newHz, 20.0f, 20000.0f);
            editorEq_.bands.push_back(nb);
            selectedBandIdx_ = static_cast<int>(editorEq_.bands.size()) - 1;
            sortEqBandsKeepSelection();
            editorDirty_ = true; editorPreviewPending_ = true;
            saveEqDraftCache();
        }
        ImGui::EndDisabled();

        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowY);
        const bool canDelBand = (editorEq_.bands.size() > 1 && selectedBandIdx_ >= 0 &&
                                 selectedBandIdx_ < static_cast<int>(editorEq_.bands.size()));
        ImGui::BeginDisabled(!canDelBand);
        if (ImGui::Button(L("- 删除选中", "- Remove"), ImVec2(S(94), ctrlH))) {
            pushEqUndoSnapshot();
            editorEq_.bands.erase(editorEq_.bands.begin() + selectedBandIdx_);
            selectedBandIdx_ = std::min(selectedBandIdx_, static_cast<int>(editorEq_.bands.size()) - 1);
            editorDirty_ = true; editorPreviewPending_ = true;
            saveEqDraftCache();
        }
        ImGui::EndDisabled();

        // Smart Context-Aware "粘贴 EQ": ONLY appears when clipboard contains valid EQ parameters, styled identically to Q pill!
        if (clipboardHasValidEq_) {
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(rowY);
            if (drawSoftStatusPill("##PasteEqPill", L("粘贴 EQ", "Paste EQ"), ImVec2(S(82), ctrlH),
                                   th.accent, config_.darkTheme, uiScale_, false)) {
                tryPasteEqFromClipboard(true);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("检测到剪贴板中有 EQ 参数，点击导入（也支持 Ctrl+V）",
                                          "EQ parameters detected in clipboard — click to import (or Ctrl+V)"));
            }
        }

        // Right-aligned controls: optional [重置 EQ] (only when unsaved changes exist!) + [Q Toggle] + [归零]
        const bool showResetBtn = (editorDirty_ || hasUnsavedPasteDraft_);
        const float wReset = showResetBtn ? S(82) : 0.0f;
        const float resetGap = showResetBtn ? S(6) : 0.0f;
        const float wQ = S(84), wFlat = S(60);
        const float rightStart = innerW - wReset - resetGap - wQ - wFlat - S(6) - S(12);
        if (rightStart > ImGui::GetCursorPosX() + S(8)) {
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(rightStart, rowY));
        } else {
            ImGui::SameLine(0.0f, S(8));
            ImGui::SetCursorPosY(rowY);
        }
        if (showResetBtn) {
            if (drawSoftStatusPill("##ResetEqPill", L("重置 EQ", "Reset EQ"), ImVec2(wReset, ctrlH),
                                   th.accentOrange, config_.darkTheme, uiScale_, false)) {
                resetEditorToSavedFile();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("放弃未保存的修改，还原回原始 .txt 文件内容",
                                          "Discard unsaved edits and restore original .txt profile"));
            }
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(rowY);
        }
        const char* qLbl = config_.showQFactor ? L("隐藏 Q 值", "Hide Q") : L("显示 Q 值", "Show Q");
        bool qClicked = config_.showQFactor
            ? drawSoftStatusPill("##ToggleQPill", qLbl, ImVec2(wQ, ctrlH),
                                 th.accent, config_.darkTheme, uiScale_, false)
            : ImGui::Button(qLbl, ImVec2(wQ, ctrlH));
        if (qClicked) {
            config_.showQFactor = !config_.showQFactor;
            saveConfig();
        }

        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowY);
        if (ImGui::Button(L("归零", "Flat"), ImVec2(wFlat, ctrlH))) {
            pushEqUndoSnapshot();
            editorEq_.preampDb = 0.0f;
            for (auto& band : editorEq_.bands) band.gainDb = 0.0f;
            editorDirty_ = true; editorPreviewPending_ = true;
            saveEqDraftCache();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::drawRightMicPane(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##RightMicPane", ImVec2(width, height), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const float innerW = ImGui::GetContentRegionAvail().x;
    const float ctrlH = ImGui::GetFrameHeight();
    const float btnH = S(30);
    const ImVec2 rightPanePos = ImGui::GetWindowPos();
    rectMicTop_[0] = rightPanePos.x; rectMicTop_[1] = rightPanePos.y;
    rectMicTop_[2] = rightPanePos.x + width; rectMicTop_[3] = rightPanePos.y + S(190);

    // 1. Header (Bold Apple typography) + Calm Running Status Pill (turns soft crimson on hover!) / Blue Start CTA
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        if (fontBold_) ImGui::PushFont(fontBold_);
        drawCenteredRowText(L("麦克风处理引擎", "Microphone Studio"), th.textPrimary, rScrY, btnH);
        if (fontBold_) ImGui::PopFont();
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);
        if (fontSmall_) ImGui::PushFont(fontSmall_);
        drawCenteredRowText("WASAPI 48 kHz", th.textSecondary, rScrY, btnH);
        if (fontSmall_) ImGui::PopFont();

        ImGui::SameLine();
        bool running = router_.isRunning();
        const float startBtnW = S(118);
        ImGui::SetCursorPos(ImVec2(width - startBtnW - S(14), rY));
        bool toggleClicked = running
            ? drawSoftStatusPill("##MicRunPill", L("运行中 · 停止", "Active · Stop"), ImVec2(startBtnW, btnH),
                                 th.accentGreen, config_.darkTheme, uiScale_, true, &th.accentDanger)
            : drawSolidButton(L("启动引擎", "Start Mic"), ImVec2(startBtnW, btnH),
                              th.accent, th.accentHover, th.accentActive);
        if (toggleClicked) {
            toggleMicEngine(!running);
        }
    }
    const bool running = router_.isRunning();

    // 2. Device Rows (Pixel-centered labels aligned identically with Combo & Button!)
    const float lblW = S(68);

    // Input Mic + Channel (Apple Seamless Dropdowns!)
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        drawCenteredRowText(L("输入麦:", "Input:"), th.textSecondary, rScrY, ctrlH);
        ImGui::SameLine(lblW);
        ImGui::SetCursorPosY(rY);
        std::vector<std::string> capNames;
        int curCapIdx = -1;
        std::string curCapName = L("(未选择)", "(None)");
        for (size_t i = 0; i < captureDevices_.size(); ++i) {
            std::string u = ConfigStore::wideToUtf8(captureDevices_[i].name);
            capNames.push_back(u);
            if (captureDevices_[i].id == config_.captureDeviceId) { curCapName = u; curCapIdx = static_cast<int>(i); }
        }
        const float chW = S(104);
        const float capW = std::max(S(140), innerW - lblW - chW - S(6));
        int newCapIdx = curCapIdx;
        if (drawAppleDropdown("##CapCmb", curCapName.c_str(), capNames, curCapIdx, capW, ctrlH,
                              th, config_.darkTheme, uiScale_, newCapIdx) &&
            newCapIdx >= 0 && newCapIdx < static_cast<int>(captureDevices_.size())) {
            config_.captureDeviceId = captureDevices_[newCapIdx].id;
            saveConfig();
            if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rY);
        std::vector<std::string> chItems = {L("混合 L+R", "Mix L+R"), L("声道1(左)", "Ch 1 (L)"), L("声道2(右)", "Ch 2 (R)")};
        int chIdx = static_cast<int>(config_.inputChannelMode);
        int newChIdx = chIdx;
        if (drawAppleDropdown("##ChCmb", chItems[std::clamp(chIdx, 0, 2)].c_str(), chItems, chIdx, chW, ctrlH,
                              th, config_.darkTheme, uiScale_, newChIdx)) {
            config_.inputChannelMode = static_cast<InputChannelMode>(newChIdx);
            saveConfig();
            if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
        }
    }

    // Virtual Out + Refresh + Sound Cpl
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        drawCenteredRowText(L("虚拟出:", "Virtual:"), th.textSecondary, rScrY, ctrlH);
        ImGui::SameLine(lblW);
        ImGui::SetCursorPosY(rY);
        std::vector<std::string> virtNames;
        virtNames.push_back(L("(无 / 仅监听测试)", "(None / Monitor Only)"));
        int curVirtIdx = 0;
        for (size_t i = 0; i < virtualRenderDevices_.size(); ++i) {
            virtNames.push_back(ConfigStore::wideToUtf8(virtualRenderDevices_[i].name));
            if (virtualRenderDevices_[i].id == config_.renderDeviceId) curVirtIdx = static_cast<int>(i) + 1;
        }
        const float wRef = S(56), wCpl = S(78);
        const float virtW = std::max(S(140), innerW - lblW - wRef - wCpl - S(12));
        int newVirtIdx = curVirtIdx;
        if (drawAppleDropdown("##VirtCmb", virtNames[curVirtIdx].c_str(), virtNames, curVirtIdx, virtW, ctrlH,
                              th, config_.darkTheme, uiScale_, newVirtIdx)) {
            if (newVirtIdx == 0) {
                config_.renderDeviceId.clear();
                saveConfig();
                if (router_.isRunning()) { toggleMicEngine(false); if (config_.monitorEnabled) toggleMicEngine(true); }
            } else if (newVirtIdx - 1 < static_cast<int>(virtualRenderDevices_.size())) {
                config_.renderDeviceId = virtualRenderDevices_[newVirtIdx - 1].id;
                saveConfig();
                if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
            }
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rY);
        if (ImGui::Button(L("刷新", "Ref"), ImVec2(wRef, ctrlH))) refreshAudioDevices();
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rY);
        if (ImGui::Button(L("声音面板", "Sound"), ImVec2(wCpl, ctrlH))) {
            ShellExecuteW(hwnd_, L"open", L"control.exe", L"mmsys.cpl,,0", nullptr, SW_SHOW);
        }
    }

    // Sidetone Monitor Toggle + Output (Apple Seamless Dropdown!)
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        const float swH = std::round(21.0f * uiScale_);
        bool mon = config_.monitorEnabled;
        ImGui::SetCursorPosY(rY + std::floor((ctrlH - swH) * 0.5f));
        if (drawToggleSwitch("##MonToggle", &mon, th.accent, th, uiScale_)) {
            config_.monitorEnabled = mon;
            saveConfig();
            if (mon) {
                if (!router_.isRunning()) toggleMicEngine(true);
                else router_.updateMonitor(true, config_.monitorDeviceId);
            } else if (router_.isRunning()) {
                if (config_.renderDeviceId.empty()) toggleMicEngine(false);
                else router_.updateMonitor(false, config_.monitorDeviceId);
            }
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);
        drawCenteredRowText(L("监听耳返:", "Sidetone:"), th.textPrimary, rScrY, ctrlH);
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rY);
        std::vector<std::string> monNames;
        int curMonIdx = -1;
        std::string curMonName = L("(默认耳机)", "(Default)");
        for (size_t i = 0; i < renderDevices_.size(); ++i) {
            std::string u = ConfigStore::wideToUtf8(renderDevices_[i].name);
            monNames.push_back(u);
            if (renderDevices_[i].id == config_.monitorDeviceId) { curMonName = u; curMonIdx = static_cast<int>(i); }
        }
        const float monW = std::max(S(140), ImGui::GetContentRegionAvail().x);
        int newMonIdx = curMonIdx;
        if (drawAppleDropdown("##MonDevCmb", curMonName.c_str(), monNames, curMonIdx, monW, ctrlH,
                              th, config_.darkTheme, uiScale_, newMonIdx) &&
            newMonIdx >= 0 && newMonIdx < static_cast<int>(renderDevices_.size())) {
            config_.monitorDeviceId = renderDevices_[newMonIdx].id;
            saveConfig();
            if (router_.isRunning() && config_.monitorEnabled) router_.updateMonitor(true, config_.monitorDeviceId);
        }
    }

    // 3. Live ClearCast Waveform + 18-Segment LED Meter Bar
    const float meterH = S(38);
    ImVec2 mp = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(mp, ImVec2(mp.x + innerW, mp.y + meterH), ImGui::GetColorU32(th.graphBg), S(8));
    dl->AddRect(mp, ImVec2(mp.x + innerW, mp.y + meterH), ImGui::GetColorU32(th.cardBorder), S(8));

    const DspTelemetry& tel = router_.dsp().telemetry();
    const float waveW = innerW * 0.44f;
    ImVec2 wPts[64];
    float midY = mp.y + meterH * 0.5f;
    int wIdx = tel.scopeWriteIdx.load(std::memory_order_relaxed);
    for (int i = 0; i < 64; ++i) {
        float tx = static_cast<float>(i) / 63.0f;
        float raw = tel.scopeSamples[(wIdx + i) % 64].load(std::memory_order_relaxed);
        float s = running ? std::clamp(raw * 2.4f, -1.0f, 1.0f) : 0.0f;
        wPts[i] = ImVec2(mp.x + S(8) + tx * (waveW - S(14)), midY - s * (meterH * 0.36f));
    }
    dl->AddPolyline(wPts, 64, ImGui::GetColorU32(running ? th.accent : th.textSecondary), ImDrawFlags_None, 1.8f);

    const int segs = 18;
    float ledX0 = mp.x + waveW + S(8);
    float ledW = innerW - waveW - S(16);
    float segGap = S(2.5f);
    float segW = std::max(2.0f, (ledW - segGap * (segs - 1)) / segs);
    float level = running ? std::clamp(tel.outputPeak.load(std::memory_order_relaxed) * 1.45f, 0.0f, 1.0f) : 0.0f;
    int lit = static_cast<int>(std::round(level * segs));
    for (int s = 0; s < segs; ++s) {
        float sx = ledX0 + s * (segW + segGap);
        ImU32 scol = ImGui::GetColorU32(th.graphGrid);
        if (s < lit) {
            scol = (s < 12) ? ImGui::GetColorU32(th.accentGreen)
                            : ((s < 15) ? ImGui::GetColorU32(th.accentOrange) : ImGui::GetColorU32(th.accentDanger));
        }
        dl->AddRectFilled(ImVec2(sx, mp.y + S(7)), ImVec2(sx + segW, mp.y + S(16)), scol, S(2));
    }

    const bool gateIsOpen = tel.gateOpen.load(std::memory_order_relaxed);
    const bool isSleeping = tel.silenceSleeping.load(std::memory_order_relaxed);
    const bool isGameEco = tel.gameEcoActive.load(std::memory_order_relaxed);
    char statusBuf[96];
    if (!running) {
        std::snprintf(statusBuf, sizeof(statusBuf), "%s", L("引擎待机中", "Engine Idle"));
    } else {
        int vadPct = static_cast<int>(std::round(tel.vadProb.load(std::memory_order_relaxed) * 100.0f));
        const char* stateStr = gateIsOpen ? L("正常收音", "Voice Open")
                                          : (isSleeping ? L("静音休眠", "Idle Sleep") : L("屏蔽噪音", "Noise Gated"));
        if (isGameEco) {
            std::snprintf(statusBuf, sizeof(statusBuf), L("人声 %d%% · %s · 游戏极轻", "VAD %d%% · %s · Game Eco"),
                          vadPct, stateStr);
        } else {
            std::snprintf(statusBuf, sizeof(statusBuf), L("人声(VAD) %d%% · %s", "Voice(VAD) %d%% · %s"),
                          vadPct, stateStr);
        }
    }
    if (fontSmall_) ImGui::PushFont(fontSmall_);
    dl->AddText(ImVec2(ledX0, mp.y + S(19)),
                ImGui::GetColorU32(running && gateIsOpen ? th.accentGreen : th.textSecondary), statusBuf);
    if (fontSmall_) ImGui::PopFont();
    ImGui::Dummy(ImVec2(innerW, meterH));

    ImGui::Dummy(ImVec2(1, S(2)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(1, S(2)));

    // 4. AI Denoise + De-Reverb + 2-Step Calibration (pixel-centered row!)
    {
        ImVec2 botStart = ImGui::GetCursorScreenPos();
        rectMicBot_[0] = rightPanePos.x; rectMicBot_[1] = botStart.y - S(6);
        rectMicBot_[2] = rightPanePos.x + width; rectMicBot_[3] = rightPanePos.y + height;

        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        const float swH = std::round(21.0f * uiScale_);
        bool aiOn = config_.aiDenoiseEnabled;
        ImGui::SetCursorPosY(rY + std::floor((ctrlH - swH) * 0.5f));
        if (drawToggleSwitch("##AiOn", &aiOn, th.accentGreen, th, uiScale_)) {
            pushEqUndoSnapshot();
            config_.aiDenoiseEnabled = aiOn; pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);
        drawCenteredRowText(L("AI 降噪", "AI Denoise"), th.textPrimary, rScrY, ctrlH);
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);

        const bool dfAvail = DeepFilterLoader::isDllAvailable();
        std::vector<std::string> engItems = {
            dfAvail ? L("DeepFilterNet3 (游戏自动切极轻)", "DeepFilterNet3 (Game Auto-Eco)")
                    : L("DeepFilterNet3 (未下载)", "DeepFilterNet3 (Missing)"),
            dfAvail ? L("DeepFilterNet3 (全程开启)", "DeepFilterNet3 (Always On)")
                    : L("DeepFilterNet3 (未下载)", "DeepFilterNet3 (Missing)"),
            L("RNNoise (全程极轻 ~1% CPU)", "RNNoise (Ultra-Light ~1% CPU)")
        };
        int engIdx = 2;
        if (config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 && dfAvail) {
            engIdx = config_.gameLightweightMic ? 0 : 1;
        }
        const float calBtnW = S(116);
        const float engW = std::max(S(140), ImGui::GetContentRegionAvail().x - calBtnW - S(8));
        int newEngIdx = engIdx;
        if (drawAppleDropdown("##AiEngCmb", engItems[engIdx].c_str(), engItems, engIdx, engW, ctrlH,
                              th, config_.darkTheme, uiScale_, newEngIdx)) {
            if ((newEngIdx == 0 || newEngIdx == 1) && !dfAvail) {
                noticePopupText_ = en ? "deep_filter_ladspa.dll not found next to Klara.exe."
                                      : "未在 Klara.exe 同目录找到 deep_filter_ladspa.dll。";
                openNoticeModal_ = true;
            } else {
                if (newEngIdx == 0) {
                    config_.aiEngine = AiDenoiseEngine::DeepFilterNet3;
                    config_.gameLightweightMic = true;
                } else if (newEngIdx == 1) {
                    config_.aiEngine = AiDenoiseEngine::DeepFilterNet3;
                    config_.gameLightweightMic = false;
                } else {
                    config_.aiEngine = AiDenoiseEngine::Rnnoise;
                    config_.gameLightweightMic = false;
                }
                pushDspParams(); saveConfig();
            }
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);
        if (drawSoftStatusPill("##CalibBtn", L("两步校准向导", "Calibrate"), ImVec2(calBtnW, ctrlH),
                               th.accent, config_.darkTheme, uiScale_, false)) {
            if (!router_.isRunning()) {
                std::wstring err;
                if (router_.start(config_.captureDeviceId, L"", false, L"", config_.inputChannelMode, en, err)) {
                    calibTempCapture_ = true;
                } else {
                    noticePopupText_ = ConfigStore::wideToUtf8(err);
                    openNoticeModal_ = true;
                }
            }
            if (router_.isRunning()) {
                openCalibModal_ = true;
                calibUiPhase_ = CalibPhase::KeyboardStep;
                calibKeyReadyWait_ = true;
                calibKeyHits_ = 0;
                calibNeedMoreVoice_ = false;
                router_.dsp().params().calibCancelRequested.store(false);
                router_.dsp().params().calibFinishVoiceRequested.store(false);
            }
        }
    }

    // 2x2 Grid of Capsule Sliders (all connected to Global Ctrl+Z / Ctrl+Y Undo!)
    const float halfSlW = std::floor((innerW - S(10)) * 0.5f);
    const float rightSlW = innerW - halfSlW - S(10);
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int aiPct = static_cast<int>(std::round(config_.aiDenoiseStrength * 100.0f));
        bool ch = drawAppleCapsuleSlider("##SlAi", &aiPct, 0, 100, L("AI 降噪", "AI Denoise"), "%d%%",
                                         th.accent, halfSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.aiDenoiseStrength = aiPct / 100.0f; pushDspParams(); saveConfig(); }
    }
    ImGui::SameLine(0.0f, S(10));
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int vadPct = static_cast<int>(std::round(config_.vadGateThreshold * 100.0f));
        bool ch = drawAppleCapsuleSlider("##SlVad", &vadPct, 0, 95, L("键盘过滤", "Key Gate"), "%d%%",
                                         th.accent, rightSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.vadGateThreshold = vadPct / 100.0f; pushDspParams(); saveConfig(); }
    }
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int gainDb = static_cast<int>(std::round(config_.inputGainDb));
        bool ch = drawAppleCapsuleSlider("##SlGain", &gainDb, -12, 24, L("输入增益", "Input Gain"), "%+d dB",
                                         th.accent, halfSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.inputGainDb = static_cast<float>(gainDb); pushDspParams(); saveConfig(); }
    }
    ImGui::SameLine(0.0f, S(10));
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int drPct = static_cast<int>(std::round(config_.dereverbAmount * 100.0f));
        bool ch = drawAppleCapsuleSlider("##SlDr", &drPct, 0, 100, L("房间去回声", "De-Reverb"), "%d%%",
                                         th.accent, rightSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.dereverbAmount = drPct / 100.0f; pushDspParams(); saveConfig(); }
    }

    ImGui::Dummy(ImVec2(1, S(2)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(1, S(2)));

    // 5. Studio Voice FX (Header + 6 Highlighted Presets incl. Custom + iPhone Color-Gradient 2D Pad + 3 Sliders)
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        const float swH = std::round(21.0f * uiScale_);
        bool fxOn = config_.voiceFxEnabled;
        ImGui::SetCursorPosY(rY + std::floor((ctrlH - swH) * 0.5f));
        if (drawToggleSwitch("##FxOn", &fxOn, th.accentGreen, th, uiScale_)) {
            pushEqUndoSnapshot();
            config_.voiceFxEnabled = fxOn; pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rY);
        drawCenteredRowText(L("专业人声美化", "Voice Studio"), th.textPrimary, rScrY, ctrlH);

        const struct { const char* zh; const char* en; float x, y, w, d, c; } presets[5] = {
            {"原声",     "Flat",   0.00f, -0.50f, 0.00f, 0.00f, 0.00f},
            {"磁性电台", "Radio", -0.35f, -0.55f, 0.45f, 0.45f, 0.55f},
            {"唱见棚感", "Singer", 0.25f,  0.42f, 0.25f, 0.40f, 0.45f},
            {"清晰报点", "Comms",  0.35f, -0.50f, 0.15f, 0.40f, 0.45f},
            {"温柔陪聊", "Warm",  -0.15f,  0.22f, 0.35f, 0.50f, 0.35f}
        };
        const float pGap = S(4);
        ImGui::SameLine(0.0f, S(8));
        const float availPresetW = std::max(S(240), ImGui::GetContentRegionAvail().x);
        const float pBtnW = std::floor((availPresetW - pGap * 5.0f) / 6.0f);
        for (int i = 0; i < 6; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, pGap);
            ImGui::SetCursorPosY(rY);
            float thisW = (i == 5) ? (availPresetW - pBtnW * 5.0f - pGap * 5.0f) : pBtnW;
            const char* lbl = (i < 5) ? L(presets[i].zh, presets[i].en) : L("自定义", "Custom");
            bool isSel = (config_.voiceFxEnabled && config_.voicePresetIdx == i);
            bool clicked = false;
            if (isSel) {
                std::string pid = "##VPreset_" + std::to_string(i);
                clicked = drawSoftStatusPill(pid.c_str(), lbl, ImVec2(thisW, ctrlH),
                                             (i == 5) ? th.accentOrange : th.accent,
                                             config_.darkTheme, uiScale_, false);
            } else {
                clicked = ImGui::Button(lbl, ImVec2(thisW, ctrlH));
            }
            if (clicked) {
                pushEqUndoSnapshot();
                if (i < 5) {
                    applyVoicePreset(i, presets[i].x, presets[i].y, presets[i].w, presets[i].d, presets[i].c);
                } else {
                    applyVoicePreset(5, config_.customColorX, config_.customColorY,
                                     config_.customWarmth, config_.customDeEsser, config_.customComp);
                }
            }
        }
    }

    // Reserve exact bottom baseline matching Left Pane's F1 bar (height - S(12) - S(46))!
    const float funBarH = S(46);
    const float targetFunY = height - S(12) - funBarH;
    const float availForPad = std::max(S(112), targetFunY - ImGui::GetCursorPosY() - S(10));

    // Helper: intelligently couple 2D radar acoustics (Tone X, Space Y) + Master Polish Intensity -> Warmth / De-Esser / Comp!
    auto applyCoupledVoiceRadar = [&]() {
        const float k = std::clamp(voiceMasterIntensity_, 0.0f, 1.0f);
        config_.warmthAmount  = std::clamp((0.36f - 0.34f * config_.colorX) * k, 0.0f, 1.0f);
        config_.deEsserAmount = std::clamp((0.46f + 0.30f * config_.colorX) * k, 0.0f, 1.0f);
        config_.compAmount    = std::clamp((0.38f + 0.16f * std::max(0.0f, config_.colorY) + 0.12f * std::fabs(config_.colorX)) * k, 0.0f, 1.0f);
    };

    // Plan A: Clean Minimalist 2D Voice Radar (full height -> ZERO dead whitespace!) + Master Intensity & Collapsible Fine-Tune
    const float padH = availForPad;
    const float padW = std::min(S(210), std::max(S(172), std::floor(padH * 1.38f)));
    ImVec2 padPos = ImGui::GetCursorScreenPos();
    GlobalUndoSnapshot padPre = captureGlobalSnapshot();
    ImGui::InvisibleButton("##Voice2DPad", ImVec2(padW, padH));
    bool padActive = ImGui::IsItemActive();
    bool padHov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
        undoStack_.push_back(padPre);
        if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
        redoStack_.clear();
    }
    if (padActive) {
        ImVec2 mp2 = ImGui::GetIO().MousePos;
        config_.colorX = std::clamp(((mp2.x - padPos.x) / padW) * 2.0f - 1.0f, -1.0f, 1.0f);
        config_.colorY = std::clamp(1.0f - ((mp2.y - padPos.y) / padH) * 2.0f, -1.0f, 1.0f);
        config_.voiceFxEnabled = true;
        applyCoupledVoiceRadar();
        markVoiceCustom();
        pushDspParams();
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) saveConfig();
    if (padHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        pushEqUndoSnapshot();
        config_.colorX = 0.0f; config_.colorY = -0.5f;
        applyCoupledVoiceRadar();
        markVoiceCustom();
        pushDspParams(); saveConfig();
    }

    // Crisp pure crosshair 2D Voice Pad (NO concentric rings, NO dot-matrix clutter!)
    const float padRad = S(10);
    dl->AddRectFilled(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.graphBg), padRad);

    const float cx = std::floor(padPos.x + padW * 0.5f) + 0.5f;
    const float cy = std::floor(padPos.y + padH * 0.5f) + 0.5f;
    const ImU32 axisCol  = ImGui::GetColorU32(ImVec4(th.textSecondary.x, th.textSecondary.y, th.textSecondary.z, config_.darkTheme ? 0.24f : 0.20f));
    dl->AddLine(ImVec2(padPos.x + S(14), cy), ImVec2(padPos.x + padW - S(14), cy), axisCol, 1.0f);
    dl->AddLine(ImVec2(cx, padPos.y + S(24)), ImVec2(cx, padPos.y + padH - S(24)), axisCol, 1.0f);

    float dotX = padPos.x + (config_.colorX + 1.0f) * 0.5f * (padW - S(30)) + S(15);
    float dotY = padPos.y + (1.0f - (config_.colorY + 1.0f) * 0.5f) * (padH - S(42)) + S(21);

    ImVec4 dotCol = config_.voiceFxEnabled ? th.accentOrange : th.textSecondary;
    dl->PushClipRect(ImVec2(padPos.x + 2.0f, padPos.y + 2.0f),
                     ImVec2(padPos.x + padW - 2.0f, padPos.y + padH - 2.0f), true);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(24.0f), ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, config_.darkTheme ? 0.14f : 0.10f)), 32);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(13.0f), ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, 0.22f)), 24);
    dl->PopClipRect();

    dl->AddRect(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.cardBorder), padRad);

    if (fontSmall_) ImGui::PushFont(fontSmall_);
    const char* topLbl = L("空间环绕 FX", "Space FX");
    dl->AddText(ImVec2(cx - ImGui::CalcTextSize(topLbl).x * 0.5f, padPos.y + S(5)), ImGui::GetColorU32(th.textSecondary), topLbl);
    dl->AddText(ImVec2(padPos.x + S(10), padPos.y + padH - S(20)), ImGui::GetColorU32(th.textSecondary), L("浑厚 Lo", "Warm"));
    const char* hiLbl = L("清亮 Hi", "Bright");
    dl->AddText(ImVec2(padPos.x + padW - ImGui::CalcTextSize(hiLbl).x - S(10), padPos.y + padH - S(20)),
                ImGui::GetColorU32(th.textSecondary), hiLbl);
    if (fontSmall_) ImGui::PopFont();
    if (padHov) {
        ImGui::SetTooltip(L("音色 X: %+.2f  ·  空间混响 Y: %+.2f（双击归中）", "Tone X: %+.2f  ·  Space Y: %+.2f (Double-click reset)"),
                          config_.colorX, config_.colorY);
    }

    dl->AddCircleFilled(ImVec2(dotX, dotY + 1.5f * uiScale_), S(6.8f), IM_COL32(15, 23, 42, 48), 20);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(6.8f), IM_COL32(255, 255, 255, 255), 20);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(4.5f), ImGui::GetColorU32(dotCol), 20);

    // Right of 2D Pad: Zero submenus! 4 evenly spaced Apple capsule sliders flush top-to-bottom with padH!
    ImGui::SameLine(0.0f, S(12));
    const float rightColW = std::max(S(160), innerW - padW - S(12));
    const float rightTopY = ImGui::GetCursorPosY();
    const float slGap = std::max(S(6), std::floor((padH - ctrlH * 4.0f) / 3.0f));
    const float slH = std::min(ctrlH, std::floor((padH - slGap * 3.0f) / 4.0f));
    ImGui::BeginGroup();
    {
        // 1) Master Polish Intensity (auto-couples all 3 below!)
        ImGui::SetCursorPosY(rightTopY);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int mPct = static_cast<int>(std::round(voiceMasterIntensity_ * 100.0f));
            bool ch = drawAppleCapsuleSlider("##SlMasterFx", &mPct, 0, 100, L("美化总强度", "Studio Polish"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) {
                voiceMasterIntensity_ = mPct / 100.0f;
                config_.voiceFxEnabled = true;
                applyCoupledVoiceRadar();
                markVoiceCustom();
                pushDspParams();
                saveConfig();
            }
        }
        // 2) Tube Warmth
        ImGui::SetCursorPosY(rightTopY + (slH + slGap) * 1.0f);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int wPct = static_cast<int>(std::round(config_.warmthAmount * 100.0f));
            bool ch = drawAppleCapsuleSlider("##SlWarm", &wPct, 0, 100, L("磁性暖声", "Warmth"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) { config_.warmthAmount = wPct / 100.0f; markVoiceCustom(); pushDspParams(); saveConfig(); }
        }
        // 3) De-Esser
        ImGui::SetCursorPosY(rightTopY + (slH + slGap) * 2.0f);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int dPct = static_cast<int>(std::round(config_.deEsserAmount * 100.0f));
            bool ch = drawAppleCapsuleSlider("##SlDeEss", &dPct, 0, 100, L("齿音消除", "De-Esser"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) { config_.deEsserAmount = dPct / 100.0f; markVoiceCustom(); pushDspParams(); saveConfig(); }
        }
        // 4) Vocal Compressor (flush with bottom of 2D Pad!)
        ImGui::SetCursorPosY(rightTopY + padH - slH);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int cPct = static_cast<int>(std::round(config_.compAmount * 100.0f));
            bool ch = drawAppleCapsuleSlider("##SlComp", &cPct, 0, 100, L("人声压缩", "Compressor"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) { config_.compAmount = cPct / 100.0f; markVoiceCustom(); pushDspParams(); saveConfig(); }
        }
    }
    ImGui::EndGroup();

    // 6. Fun Voice FX Bar — locked onto the EXACT same bottom pixel Y & inner centering as Left Pane's toolbar!
    ImGui::SetCursorPosY(targetFunY);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), 0.0f));
    ImGui::BeginChild("##MicFunBar", ImVec2(innerW, funBarH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float rowY = std::floor((funBarH - ctrlH) * 0.5f);
        const float rowScreenY = ImGui::GetWindowPos().y + rowY;
        ImGui::SetCursorPos(ImVec2(S(12), rowY));
        drawCenteredRowText(L("趣味变声:", "Fun FX:"), th.textSecondary, rowScreenY, ctrlH);
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rowY);
        int funIdx = static_cast<int>(config_.funVoiceMode);
        std::vector<std::string> funNames;
        funNames.reserve(8);
        for (int i = 0; i < 8; ++i) funNames.emplace_back(funModeName(i, en));
        int newFunIdx = funIdx;
        if (drawAppleDropdown("##FunCmb", funNames[std::clamp(funIdx, 0, 7)].c_str(), funNames, funIdx,
                              S(186), ctrlH, th, config_.darkTheme, uiScale_, newFunIdx)) {
            pushEqUndoSnapshot();
            config_.funVoiceMode = static_cast<FunVoiceMode>(newFunIdx);
            pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rowY);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int funAmt = static_cast<int>(std::round(config_.funVoiceAmount * 100.0f));
            float funSlW = std::max(S(80), ImGui::GetContentRegionAvail().x);
            bool ch = drawAppleCapsuleSlider("##SlFunAmt", &funAmt, 0, 100, L("程度", "Intensity"), "%d%%",
                                             th.accentOrange, funSlW, ctrlH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) { config_.funVoiceAmount = funAmt / 100.0f; pushDspParams(); saveConfig(); }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::runApoAction(bool isInstall, const std::wstring& targetGuid) {
    const bool en = (config_.language == AppLang::EnUS);
    bool micWasRunning = router_.isRunning();
    if (micWasRunning) router_.stop();

    std::wstring msg;
    if (isInstall) KlaraApoInstaller::runElevatedInstall(targetGuid, en, msg);
    else KlaraApoInstaller::runElevatedUninstall(targetGuid, en, msg);

    eapo_.clearCache();
    refreshApoStatus();
    evaluateEqState(true);
    if (micWasRunning) toggleMicEngine(true);

    noticePopupText_ = ConfigStore::wideToUtf8(msg);
    openNoticeModal_ = true;
}

void TrayApp::drawApoEngineModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openApoModal_) {
        ImGui::OpenPopup("##KlaraApoModal");
        openApoModal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(650), vp->Size.x - S(40));
    const float modalH = std::min(S(460), vp->Size.y - S(40));
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
    if (ImGui::BeginPopupModal("##KlaraApoModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("KlaraAPO 独立音频引擎管理",
                                                   "KlaraAPO Standalone Audio Engine"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(4)));

        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(10)));
        ImGui::BeginChild("##ApoStatusCard", ImVec2(-1.0f, S(68)), ImGuiChildFlags_Border, ImGuiWindowFlags_NoScrollbar);
        if (apoStatus_.engineActiveInAudiodg) {
            char buf[256];
            if (en) {
                std::snprintf(buf, sizeof(buf),
                    "● KlaraAPO Verified Running in Windows Audio Engine (audiodg.exe)\n"
                    "   Format: %d Hz · %d ch  |  Filters: %d  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [Bypass]" : "");
            } else {
                std::snprintf(buf, sizeof(buf),
                    "● KlaraAPO 独立音频引擎已在 Windows 音频管线 (audiodg.exe) 中实时生效！\n"
                    "   采样率: %d Hz · %d 声道  |  生效频段: %d 段  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [原声直通]" : "");
            }
            ImGui::TextColored(th.accentGreen, "%s", buf);
        } else if (apoStatus_.anyEndpointInstalled) {
            ImGui::TextColored(th.accent, "%s",
                L("● KlaraAPO 已安装！请播放任意音乐/视频验证实时接管；若刚升级请点击下方「重装修复」。\n"
                  "   已部署至受信任目录 C:\\Program Files\\Klara\\KlaraAPO.dll 并支持完整 COM 聚合。",
                  "● KlaraAPO is installed! Play any audio to verify, or click 'Reinstall' to refresh Audiosrv.\n"
                  "   Installed in trusted C:\\Program Files\\Klara\\KlaraAPO.dll with COM aggregation."));
        } else {
            ImGui::TextColored(th.accentOrange, "%s",
                L("● 尚未安装独立 KlaraAPO 引擎（当前为 Equalizer APO 兼容或未启用状态）。\n"
                  "   点击下方耳机的「安装 KlaraAPO」即可完全脱离 Equalizer APO 独立运行（卸载可 100% 还原）。",
                  "● KlaraAPO is not installed yet.\n"
                  "   Click 'Install KlaraAPO' on your headphones below (100% lossless uninstall backup)."));
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(1, S(6)));

        const float footerGap = S(16);
        const float footerBtnH = S(34);
        const float listH = std::max(S(140), ImGui::GetWindowHeight() - ImGui::GetCursorPosY() - footerGap * 2.0f - footerBtnH);
        ImGui::BeginChild("##ApoEndpointList", ImVec2(-1.0f, listH), ImGuiChildFlags_None);
        for (size_t i = 0; i < apoEndpoints_.size(); ++i) {
            const auto& ep = apoEndpoints_[i];
            ImGui::PushID(static_cast<int>(i));

            std::string nameUtf8 = ConfigStore::wideToUtf8(ep.friendlyName);
            if (ep.isDefault) nameUtf8 += en ? "  [Default]" : "  [默认设备]";

            const char* stateTxt = L("系统默认 / OEM", "System / OEM");
            ImVec4 stateCol = th.textSecondary;
            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                stateTxt = L("● KlaraAPO 已接管", "● KlaraAPO Active");
                stateCol = th.accentGreen;
            } else if (ep.apoState == EndpointApoState::EqualizerApoInstalled) {
                stateTxt = L("● Equalizer APO", "● Equalizer APO");
                stateCol = th.accentOrange;
            }

            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(10)));
            ImGui::BeginChild("##EpRow", ImVec2(-1.0f, S(58)), ImGuiChildFlags_Border, ImGuiWindowFlags_NoScrollbar);
            const float rowW = ImGui::GetContentRegionAvail().x;

            ImGui::BeginGroup();
            ImGui::TextColored(th.textPrimary, "%s", nameUtf8.c_str());
            ImGui::TextColored(stateCol, "%s", stateTxt);
            ImGui::EndGroup();

            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                const float b1 = S(92), b2 = S(104);
                const float btnY = std::floor((S(58) - S(32)) * 0.5f);
                const float x1 = std::floor(rowW - b1 - b2 - S(8) + S(12));
                const float x2 = std::floor(x1 + b1 + S(8));
                ImGui::SetCursorPos(ImVec2(x1, btnY));
                if (drawSolidButton(L("重装修复", "Reinstall"), ImVec2(b1, S(32)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    runApoAction(true, ep.guid);
                }
                ImGui::SetCursorPos(ImVec2(x2, btnY));
                if (drawSolidButton(L("卸载并还原", "Uninstall"), ImVec2(b2, S(32)),
                                    th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                    runApoAction(false, ep.guid);
                }
            } else {
                const float bW = S(136);
                const float btnY = std::floor((S(58) - S(32)) * 0.5f);
                ImGui::SetCursorPos(ImVec2(std::floor(rowW - bW + S(12)), btnY));
                if (drawSolidButton(L("安装 KlaraAPO", "Install KlaraAPO"), ImVec2(bW, S(32)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    runApoAction(true, ep.guid);
                }
            }

            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::Dummy(ImVec2(1, S(2)));
            ImGui::PopID();
        }
        ImGui::EndChild();

        const float apoFootY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImGui::SetCursorPosY(apoFootY);
        if (ImGui::Button(L("刷新状态", "Refresh"), ImVec2(S(104), S(34)))) refreshApoStatus();
        ImGui::SameLine();
        const float closeW = S(104);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - closeW - S(20), apoFootY));
        if (drawSolidButton(L("完成", "Done"), ImVec2(closeW, S(34)), th.accent, th.accentHover, th.accentActive) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawGameManagerModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openGameModal_) {
        ImGui::OpenPopup("##GameAutoModal");
        openGameModal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(640), vp->Size.x - S(40));
    const float modalH = std::min(S(472), vp->Size.y - S(40));
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));
    if (ImGui::BeginPopupModal("##GameAutoModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("游戏自动切换 EQ 配置",
                                                   "Auto Game EQ Switching"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(4)));

        // 2-column table -> mathematically 100% horizontally aligned Normal EQ & Game EQ dropdowns!
        if (ImGui::BeginTable("##EqBindTbl", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(th.accent, "%s", L("● 日常 / 一般模式 EQ", "● Normal Mode EQ"));
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(th.accentOrange, "%s", L("● 游戏运行中自动切换 EQ", "● Game Mode EQ"));

            ImGui::TableNextRow();
            std::vector<std::string> profU;
            profU.reserve(eqProfiles_.size());
            int normIdx = -1, gameIdx = -1;
            for (size_t i = 0; i < eqProfiles_.size(); ++i) {
                profU.push_back(ConfigStore::wideToUtf8(eqProfiles_[i]));
                if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.normalEqFile)) normIdx = static_cast<int>(i);
                if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.gameEqFile)) gameIdx = static_cast<int>(i);
            }
            const float cmbH = ImGui::GetFrameHeight();

            ImGui::TableSetColumnIndex(0);
            std::string normUtf8 = ConfigStore::wideToUtf8(config_.normalEqFile);
            int newNormIdx = normIdx;
            if (drawAppleDropdown("##ModalNormEq", normUtf8.c_str(), profU, normIdx,
                                  std::max(S(140), ImGui::GetContentRegionAvail().x - S(6)), cmbH,
                                  th, config_.darkTheme, uiScale_, newNormIdx) &&
                newNormIdx >= 0 && newNormIdx < static_cast<int>(eqProfiles_.size())) {
                config_.normalEqFile = eqProfiles_[newNormIdx];
                persistCurrentDeviceEqBinding();
                saveConfig();
                evaluateEqState(true);
                if (!isGameModeActive_ && !hasUnsavedPasteDraft_) loadProfileIntoEditor(config_.normalEqFile);
            }

            ImGui::TableSetColumnIndex(1);
            std::string gameUtf8 = ConfigStore::wideToUtf8(config_.gameEqFile);
            int newGameIdx = gameIdx;
            if (drawAppleDropdown("##ModalGameEq", gameUtf8.c_str(), profU, gameIdx,
                                  std::max(S(140), ImGui::GetContentRegionAvail().x), cmbH,
                                  th, config_.darkTheme, uiScale_, newGameIdx) &&
                newGameIdx >= 0 && newGameIdx < static_cast<int>(eqProfiles_.size())) {
                config_.gameEqFile = eqProfiles_[newGameIdx];
                persistCurrentDeviceEqBinding();
                saveConfig();
                evaluateEqState(true);
                if (isGameModeActive_ && !hasUnsavedPasteDraft_) loadProfileIntoEditor(config_.gameEqFile);
            }
            ImGui::EndTable();
        }

        ImGui::Dummy(ImVec2(1, S(8)));

        if (drawSolidButton(L("+ 从运行中窗口添加", "+ From Running Window"), ImVec2(S(172), S(32)),
                            th.accent, th.accentHover, th.accentActive)) {
            runningWindows_ = ProcessMonitor::listVisibleWindows();
            pickerFilter_[0] = '\0';
            openPickerModal_ = true;
        }
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(L("+ 手动选择 .exe", "+ Browse .exe"), ImVec2(S(136), S(32)))) {
            browseExeFile();
        }

        ImGui::Dummy(ImVec2(1, S(6)));

        // Responsive 4-Column Icon Card Grid (leaves EXACT 1:1 symmetrical 16px above & 16px below "完成"!)
        const float footerGap = S(16);
        const float footerBtnH = S(34);
        const float gridH = std::max(S(160), ImGui::GetWindowHeight() - ImGui::GetCursorPosY() - footerGap * 2.0f - footerBtnH);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(12)));
        ImGui::BeginChild("##ModalGameGrid", ImVec2(-1.0f, gridH), ImGuiChildFlags_Border);
        if (config_.gameProcesses.empty()) {
            ImGui::TextColored(th.textSecondary, "%s",
                L("尚未添加任何游戏程序，点击上方按钮即可一键加入。", "No games monitored yet. Click a button above to add."));
        } else {
            const float availGridW = ImGui::GetContentRegionAvail().x;
            const int cols = std::max(2, std::min(4, static_cast<int>(availGridW / S(130))));
            const float cardGap = S(10);
            const float cardW = std::floor((availGridW - cardGap * (cols - 1)) / static_cast<float>(cols));
            const float cardH = S(104);
            int removeIdx = -1;

            for (size_t i = 0; i < config_.gameProcesses.size(); ++i) {
                if (i % cols != 0) ImGui::SameLine(0.0f, cardGap);
                const auto& gp = config_.gameProcesses[i];
                bool isRun = (!activeGameName_.empty() && ConfigStore::toLower(gp) == ConfigStore::toLower(activeGameName_));
                ImGui::PushID(static_cast<int>(i));

                ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardBg);
                ImGui::PushStyleColor(ImGuiCol_Border, isRun ? th.accentGreen : th.cardBorder);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), S(8)));
                ImGui::BeginChild("##GameTile", ImVec2(cardW, cardH), ImGuiChildFlags_Border,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                ImDrawList* tdl = ImGui::GetWindowDrawList();
                ImVec2 tp = ImGui::GetWindowPos();
                bool tileHov = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

                // Top-left live running green dot
                if (isRun) {
                    tdl->AddCircleFilled(ImVec2(tp.x + S(12), tp.y + S(12)), S(4.2f), ImGui::GetColorU32(th.accentGreen), 16);
                }

                // Centered 40x40 real .exe icon (or crisp styled monogram fallback)
                const float icoSz = S(40);
                const float icoX = tp.x + std::floor((cardW - icoSz) * 0.5f);
                const float icoY = tp.y + S(16);
                ID3D11ShaderResourceView* iconSrv = getOrLoadGameIcon(gp);
                if (iconSrv) {
                    tdl->AddImage(reinterpret_cast<ImTextureID>(iconSrv),
                                  ImVec2(icoX, icoY), ImVec2(icoX + icoSz, icoY + icoSz));
                } else {
                    // Clean high-craft monogram tile when exe isn't installed locally
                    ImU32 badgeBg = bandNodeColor(i);
                    tdl->AddRectFilled(ImVec2(icoX, icoY), ImVec2(icoX + icoSz, icoY + icoSz), badgeBg, S(10));
                    std::string stemUtf8 = ConfigStore::wideToUtf8(std::filesystem::path(gp).stem().wstring());
                    std::string initials;
                    for (char ch : stemUtf8) {
                        if (std::isalnum(static_cast<unsigned char>(ch))) {
                            initials.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
                            if (initials.size() == 2) break;
                        }
                    }
                    if (initials.empty()) initials = "EX";
                    ImVec2 isz = ImGui::CalcTextSize(initials.c_str());
                    tdl->AddText(ImVec2(icoX + (icoSz - isz.x) * 0.5f, icoY + (icoSz - isz.y) * 0.5f),
                                 IM_COL32(255, 255, 255, 255), initials.c_str());
                }

                // Centered truncated game name below icon (with "..." for long names, full name in tooltip!)
                std::string fullExeUtf8 = ConfigStore::wideToUtf8(gp);
                std::string cleanStem = ConfigStore::wideToUtf8(std::filesystem::path(gp).stem().wstring());
                if (!cleanStem.empty()) cleanStem[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(cleanStem[0])));
                std::string dispName = truncateWithEllipsis(cleanStem, cardW - S(16));
                ImVec2 nsz = ImGui::CalcTextSize(dispName.c_str());
                tdl->AddText(ImVec2(tp.x + std::floor((cardW - nsz.x) * 0.5f), icoY + icoSz + S(10)),
                             ImGui::GetColorU32(isRun ? th.accentGreen : th.textPrimary), dispName.c_str());

                // Top-right crisp remove button (integer-snapped even box + mathematically symmetric quad X!)
                if (tileHov) {
                    const int evenSz = std::max(18, static_cast<int>(std::round(20.0f * uiScale_)) & ~1);
                    const float xBtnSz = static_cast<float>(evenSz);
                    const float bx = std::floor(tp.x + cardW - xBtnSz - S(6));
                    const float by = std::floor(tp.y + S(6));
                    const ImVec2 xMin(bx, by);
                    const ImVec2 xMax(bx + xBtnSz, by + xBtnSz);
                    ImGui::SetCursorScreenPos(xMin);
                    if (ImGui::InvisibleButton("##RmTile", ImVec2(xBtnSz, xBtnSz))) {
                        removeIdx = static_cast<int>(i);
                    }
                    bool xHov = ImGui::IsItemHovered();
                    bool xAct = ImGui::IsItemActive();
                    ImVec4 xBg = xAct ? th.accentDangerActive : (xHov ? th.accentDangerHover : th.accentDanger);
                    tdl->AddRectFilled(xMin, xMax, ImGui::GetColorU32(xBg), std::round(5.5f * uiScale_));
                    drawCenteredCloseX(tdl, bx, by, xBtnSz, xBtnSz * 0.21f, std::max(0.85f, 0.9f * uiScale_),
                                       IM_COL32(255, 255, 255, 250));
                    if (xHov) {
                        ImGui::SetTooltip("%s", L("移除此游戏", "Remove game"));
                    } else {
                        ImGui::SetTooltip("%s%s", fullExeUtf8.c_str(), isRun ? L(" (运行中)", " (Running)") : "");
                    }
                }

                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
                ImGui::PopID();
            }

            if (removeIdx >= 0) {
                config_.gameProcesses.erase(config_.gameProcesses.begin() + removeIdx);
                saveConfig();
                evaluateEqState(true);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // Exact 1:1 symmetrical footer (16px above button == 16px below button to modal bottom!)
        const float doneW = S(104);
        const float doneY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), doneY));
        if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawCalibWizardModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openCalibModal_ && !ImGui::IsPopupOpen("##CalibWizard")) {
        ImGui::OpenPopup("##CalibWizard");
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(540), S(310)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##CalibWizard", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const DspTelemetry& tel = router_.dsp().telemetry();
        const auto dspPhase = static_cast<CalibPhase>(tel.calibPhase.load(std::memory_order_relaxed));
        const float winW = ImGui::GetWindowWidth();
        const float winH = ImGui::GetWindowHeight();
        const float innerW = ImGui::GetContentRegionAvail().x;
        const float footerY = winH - S(16) - S(34); // Strict 1:1 symmetrical bottom margin (16px above == 16px below!)

        if (calibUiPhase_ == CalibPhase::KeyboardStep) {
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.accent, "%s", L("第 1/2 步 · 键盘与环境噪音采样",
                                                  "Step 1/2 · Keyboard & Room Noise Profile"));
            if (fontBold_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(4)));
            ImGui::Separator();

            const char* promptTxt = L("请保持安静不要说话，用力连续敲击键盘任意按键",
                                      "Stay silent and type firmly on your keyboard");
            const float bodyTopY = ImGui::GetCursorPosY() + S(12);
            const float bodyBotY = footerY - S(16);
            const float bodyCenterY = bodyTopY + (bodyBotY - bodyTopY) * 0.5f;

            // Center prompt + 6-second progress bar + live telemetry symmetrically in the modal body!
            const float pSzW = ImGui::CalcTextSize(promptTxt).x;
            const float barH = S(24);
            const float blockH = ImGui::GetTextLineHeight() + S(14) + barH + S(14) + ImGui::GetTextLineHeight();
            const float startY = std::floor(bodyCenterY - blockH * 0.5f);

            ImGui::SetCursorPos(ImVec2(std::floor((winW - pSzW) * 0.5f), startY));
            ImGui::TextColored(th.textPrimary, "%s", promptTxt);

            float prog = 0.0f;
            if (!calibKeyReadyWait_) {
                int framesLeft = tel.calibKeyFramesLeft.load(std::memory_order_relaxed);
                prog = std::clamp(1.0f - static_cast<float>(framesLeft) / 600.0f, 0.0f, 1.0f);
            }
            ImGui::SetCursorPos(ImVec2(S(20), startY + ImGui::GetTextLineHeight() + S(14)));
            char barOverlay[32];
            if (calibKeyReadyWait_) {
                std::snprintf(barOverlay, sizeof(barOverlay), "%s", L("准备就绪 · 6 秒采样", "Ready · 6s Sample"));
            } else {
                std::snprintf(barOverlay, sizeof(barOverlay), "%.0f%%", prog * 100.0f);
            }
            ImGui::ProgressBar(prog, ImVec2(innerW, barH), barOverlay);

            char stat[128];
            if (calibKeyReadyWait_) {
                std::snprintf(stat, sizeof(stat), "%s", L("准备好双手放在键盘上，点击下方按钮即可开始",
                                                          "Place your hands on the keyboard and click Start below"));
            } else {
                std::snprintf(stat, sizeof(stat), L("已捕获敲击: %d 次   |   实时噪音峰值: %.0f%%",
                                                    "Keystrokes: %d   |   Noise Peak: %.0f%%"),
                              calibKeyHits_, std::clamp(tel.inputPeak.load(std::memory_order_relaxed) * 100.0f, 0.0f, 100.0f));
            }
            const float sW = ImGui::CalcTextSize(stat).x;
            ImGui::SetCursorPos(ImVec2(std::floor((winW - sW) * 0.5f), startY + ImGui::GetTextLineHeight() + S(14) + barH + S(14)));
            ImGui::TextColored(th.textSecondary, "%s", stat);

            if (!calibKeyReadyWait_ && dspPhase == CalibPhase::VoiceStep) {
                calibUiPhase_ = CalibPhase::VoiceStep;
                calibVoiceStepEnteredTick_ = GetTickCount64();
                calibVoiceWaitEnterRelease_ = ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter);
                calibNeedMoreVoice_ = false;
            }

            // Symmetrical Footer Buttons (Start + Cancel)
            ImGui::SetCursorPos(ImVec2(S(20), footerY));
            if (ImGui::Button(L("取消校准", "Cancel"), ImVec2(S(108), S(34)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                calibKeyReadyWait_ = false;
                ImGui::CloseCurrentPopup();
            }
            if (calibKeyReadyWait_) {
                const float goW = S(168);
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(winW - goW - S(20), footerY));
                bool enterGo = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
                if (drawSolidButton(L("开始采样 (Enter)", "Start Sampling (Enter)"), ImVec2(goW, S(34)),
                                    th.accent, th.accentHover, th.accentActive) || enterGo) {
                    calibKeyReadyWait_ = false;
                    calibKeyHits_ = 0;
                    router_.dsp().params().calibStartRequested.store(true);
                    ImmAssociateContext(hwnd_, nullptr);
                }
            }
        } else if (calibUiPhase_ == CalibPhase::VoiceStep) {
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.accentGreen, "%s", L("第 2/2 步 · 自由节奏人声校准",
                                                       "Step 2/2 · User-Paced Voice Calibration"));
            if (fontBold_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(4)));
            ImGui::Separator();

            const float bodyTopY = ImGui::GetCursorPosY() + S(12);
            const float bodyBotY = footerY - S(16);
            const float poemH = S(68);
            const float blockH = ImGui::GetTextLineHeight() + S(12) + poemH + S(12) + ImGui::GetTextLineHeight();
            const float startY = std::floor(bodyTopY + std::max(0.0f, (bodyBotY - bodyTopY - blockH) * 0.5f));

            const char* guideTxt = L("请用平时打游戏/语音时的正常语速和音量，从容朗读下面诗句：",
                                     "Read the sentence below at your normal speaking voice & pace:");
            const float gW = ImGui::CalcTextSize(guideTxt).x;
            ImGui::SetCursorPos(ImVec2(std::floor((winW - gW) * 0.5f), startY));
            ImGui::TextColored(th.textPrimary, "%s", guideTxt);

            // Horizontally AND vertically dead-centered ancient poem card!
            ImGui::SetCursorPos(ImVec2(S(20), startY + ImGui::GetTextLineHeight() + S(12)));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::BeginChild("##PoemBox", ImVec2(innerW, poemH), ImGuiChildFlags_Border,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                const char* poem = L("「清风徐来，水波不兴。举酒属客，诵明月之诗，歌窈窕之章。」",
                                     "\"The quick brown fox jumps over the lazy dog, loud and clear.\"");
                ImVec2 pp = ImGui::GetWindowPos();
                ImVec2 ps = ImGui::GetWindowSize();
                ImVec2 tSz = ImGui::CalcTextSize(poem);
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(std::floor(pp.x + (ps.x - tSz.x) * 0.5f), std::floor(pp.y + (ps.y - tSz.y) * 0.5f)),
                    ImGui::GetColorU32(th.textPrimary), poem);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            float voiceSec = tel.calibVoiceSec.load(std::memory_order_relaxed);
            char vstat[128];
            std::snprintf(vstat, sizeof(vstat), L("已采集有效语音: %.1f 秒   |   当前麦克风电平: %.0f%%",
                                                  "Voice captured: %.1f s   |   Mic level: %.0f%%"),
                          voiceSec, std::clamp(tel.inputPeak.load(std::memory_order_relaxed) * 100.0f, 0.0f, 100.0f));
            const float vsW = ImGui::CalcTextSize(vstat).x;
            ImGui::SetCursorPos(ImVec2(std::floor((winW - vsW) * 0.5f), startY + ImGui::GetTextLineHeight() + S(12) + poemH + S(12)));
            ImGui::TextColored(calibNeedMoreVoice_ ? th.accentDanger : (voiceSec >= 0.3f ? th.accentGreen : th.textSecondary), "%s",
                               calibNeedMoreVoice_ ? L("还没收到清晰人声，请对着麦克风再念一句后再按确认",
                                                       "No clear voice detected yet. Please speak once more.") : vstat);

            if (dspPhase == CalibPhase::Done) {
                pushEqUndoSnapshot(); // Allows Ctrl+Z right after calibration to restore pre-calibration parameters!
                float gain = tel.calibRecommendedGainDb.load(std::memory_order_relaxed);
                float aiStr = tel.calibRecommendedAi.load(std::memory_order_relaxed);
                float vadG = tel.calibRecommendedVad.load(std::memory_order_relaxed);
                float drAmt = tel.calibRecommendedDereverb.load(std::memory_order_relaxed);
                config_.inputGainDb = gain;
                config_.aiDenoiseStrength = aiStr;
                config_.vadGateThreshold = vadG;
                config_.dereverbAmount = drAmt;
                pushDspParams();
                saveConfig();
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                calibUiPhase_ = CalibPhase::Idle;
                ImGui::CloseCurrentPopup();
                char doneMsg[256];
                std::snprintf(doneMsg, sizeof(doneMsg),
                    L("校准完成，已应用推荐参数（不满意可按 Ctrl+Z 还原）：\n输入增益 %+.0f dB  |  AI 降噪 %.0f%%  |  键盘过滤 %.0f%%  |  去回声 %.0f%%",
                      "Calibration complete (press Ctrl+Z anytime to revert):\nGain %+.0f dB  |  AI Denoise %.0f%%  |  Key Gate %.0f%%  |  De-Reverb %.0f%%"),
                    gain, aiStr * 100.0f, vadG * 100.0f, drAmt * 100.0f);
                noticePopupText_ = doneMsg;
                openNoticeModal_ = true;
            }

            // Symmetrical Footer Buttons (Cancel left, Confirm right — repeat=false + release guard prevents premature finish!)
            ImGui::SetCursorPos(ImVec2(S(20), footerY));
            if (ImGui::Button(L("取消校准", "Cancel"), ImVec2(S(108), S(34)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            const float okW = S(210);
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(winW - okW - S(20), footerY));
            const bool enterDown = ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter);
            if (calibVoiceWaitEnterRelease_ && !enterDown) {
                calibVoiceWaitEnterRelease_ = false;
            }
            const bool cooldownPassed = !calibVoiceWaitEnterRelease_ && ((GetTickCount64() - calibVoiceStepEnteredTick_) >= 1000);
            bool enterPressed = cooldownPassed && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
            if (drawSolidButton(L("念完了，确认校准 (Enter)", "Done, Finish (Enter)"), ImVec2(okW, S(34)),
                                th.accentGreen, th.accentGreenHover, th.accentGreenActive) || enterPressed) {
                if (voiceSec < 0.8f) calibNeedMoreVoice_ = true;
                else router_.dsp().params().calibFinishVoiceRequested.store(true);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawWindowPickerModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openPickerModal_) {
        ImGui::OpenPopup("##WindowPicker");
        openPickerModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(560), S(400)), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));

    if (ImGui::BeginPopupModal("##WindowPicker", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("从当前运行中窗口添加游戏", "Add Game from Running Windows"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##PickFilter", L("输入关键字过滤窗口或进程名...", "Filter windows or process names..."),
                                 pickerFilter_, sizeof(pickerFilter_));
        std::string flt = pickerFilter_;
        std::transform(flt.begin(), flt.end(), flt.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        const float winListH = std::max(S(180), ImGui::GetWindowHeight() - ImGui::GetCursorPosY() - S(16) * 2.0f - S(34));
        ImGui::BeginChild("##WinList", ImVec2(0, winListH), ImGuiChildFlags_Border);
        for (const auto& e : runningWindows_) {
            std::string title = ConfigStore::wideToUtf8(e.windowTitle);
            std::string exe = ConfigStore::wideToUtf8(e.processName);
            std::string combined = title + "   [" + exe + "]";
            if (!flt.empty()) {
                std::string low = combined;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (low.find(flt) == std::string::npos) continue;
            }
            if (ImGui::Selectable(combined.c_str(), false, 0, ImVec2(0, S(28)))) {
                // Grab real window icon safely via WM_GETICON / GCLP_HICON (ZERO OpenProcess!)
                if (e.windowHandle) {
                    HWND wh = reinterpret_cast<HWND>(e.windowHandle);
                    DWORD_PTR res = 0;
                    HICON hi = nullptr;
                    if (SendMessageTimeoutW(wh, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 120, &res) && res) {
                        hi = reinterpret_cast<HICON>(res);
                    }
                    if (!hi) hi = reinterpret_cast<HICON>(GetClassLongPtrW(wh, GCLP_HICON));
                    if (!hi) hi = reinterpret_cast<HICON>(GetClassLongPtrW(wh, GCLP_HICONSM));
                    if (hi) cacheIconFromHicon(ConfigStore::toLower(e.processName), hi);
                }
                addGameProcess(e.processName);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndChild();

        const float closeW = S(104);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - closeW - S(20), ImGui::GetWindowHeight() - S(16) - S(34)));
        if (ImGui::Button(L("关闭", "Close"), ImVec2(closeW, S(34))) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawSaveAsEqModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openSaveAsModal_) {
        ImGui::OpenPopup("##SaveAsEq");
        openSaveAsModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(420), S(178)), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##SaveAsEq", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s",
            saveAsIsNew_ ? L("新建本地 EQ 配置 (.txt)", "New Local EQ Profile (.txt)")
                         : L("另存 EQ 配置到 eq_profiles\\", "Save EQ Profile As"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::SetNextItemWidth(-1.0f);
        bool enterPressed = ImGui::InputText("##EqNameIn", saveAsNameBuf_, sizeof(saveAsNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(1, S(10)));

        const float wCancel = S(96), wSave = S(104);
        const float footY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - wCancel - wSave - S(28), footY));
        if (ImGui::Button(L("取消", "Cancel"), ImVec2(wCancel, S(34))) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(footY);
        if (drawSolidButton(L("保存", "Save"), ImVec2(wSave, S(34)), th.accent, th.accentHover, th.accentActive) || enterPressed) {
            std::string raw = saveAsNameBuf_;
            if (!raw.empty()) {
                if (raw.size() < 4 || raw.substr(raw.size() - 4) != ".txt") raw += ".txt";
                std::wstring wname = ConfigStore::utf8ToWide(raw);
                if (saveAsIsNew_) editorEq_ = EqProfile::makeDefaultFlat(wname);
                saveEditorEq(wname);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawAboutModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openAboutModal_) {
        ImGui::OpenPopup("##AboutKlara");
        openAboutModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(460), S(308)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##AboutKlara", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float innerW = ImGui::GetContentRegionAvail().x;
        const float footerY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Top Symmetric Brand Emblem + Klara + Artistic Subtitle
        ImVec2 topP = ImGui::GetCursorScreenPos();
        const float icoSz = S(42);
        drawKlaraEmblem(dl, topP.x + icoSz * 0.5f, topP.y + icoSz * 0.5f, icoSz * 0.5f, ImGui::GetColorU32(th.accent));

        ImGui::SetCursorScreenPos(ImVec2(topP.x + icoSz + S(14), topP.y + S(1)));
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "Klara  v%s", effectiveVersion().c_str());
        if (fontBold_) ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(topP.x + icoSz + S(14), topP.y + S(23)));
        if (fontSmall_) ImGui::PushFont(fontSmall_);
        ImGui::TextColored(th.textSecondary, "%s",
            L("让声音回归清澈，让调音归于纯粹。",
              "Pure clarity for your voice, effortless craft for your ears."));
        if (fontSmall_) ImGui::PopFont();

        ImGui::SetCursorScreenPos(ImVec2(topP.x, topP.y + icoSz + S(16)));

        // Author Attribution Card (exact vertical fill -> 1:1 symmetrical 16px above & 16px below footer buttons!)
        const float cardH = std::max(S(124), footerY - ImGui::GetCursorPosY() - S(16));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
        ImGui::BeginChild("##AboutCard", ImVec2(innerW, cardH), ImGuiChildFlags_Border,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.textPrimary, "%s", L("设计 & 开发：潘潘大熊猫", "Designed & Built by panpanda318"));
            if (fontBold_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(6)));
            // Explicit full inner width wrap + crisp Regular 14.5px font (never truncated early on the right!)
            const float aboutWrapX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            ImGui::PushTextWrapPos(aboutWrapX);
            ImGui::TextColored(th.textSecondary, "%s",
                L("独立音频引擎 KlaraAPO、5,000+ 开源耳机调音库与实时 AI 降噪。",
                  "Standalone KlaraAPO audio engine, 5,000+ open headphone profiles & real-time AI denoise."));
            ImGui::PopTextWrapPos();

            ImGui::SetCursorPosY(cardH - S(14) - S(34));
            if (en) {
                if (drawSoftStatusPill("##AboutGhBtn", "GitHub Repository",
                                       ImVec2(ImGui::GetContentRegionAvail().x, S(34)), th.accent, config_.darkTheme, uiScale_, false)) {
                    ShellExecuteW(hwnd_, L"open", AppUpdater::kGithubRepoUrl, nullptr, nullptr, SW_SHOW);
                }
            } else {
                const float linkW = std::floor((ImGui::GetContentRegionAvail().x - S(10)) * 0.5f);
                if (drawSoftStatusPill("##AboutGhBtn", "GitHub 开源项目",
                                       ImVec2(linkW, S(34)), th.accent, config_.darkTheme, uiScale_, false)) {
                    ShellExecuteW(hwnd_, L"open", AppUpdater::kGithubRepoUrl, nullptr, nullptr, SW_SHOW);
                }
                ImGui::SameLine(0.0f, S(10));
                if (drawSoftStatusPill("##AboutBiliBtn", "哔哩哔哩 · 潘潘大熊猫",
                                       ImVec2(linkW, S(34)), ImVec4(0.95f, 0.42f, 0.56f, 1.0f), config_.darkTheme, uiScale_, false)) {
                    ShellExecuteW(hwnd_, L"open", AppUpdater::kBilibiliUrl, nullptr, nullptr, SW_SHOW);
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::SetCursorPos(ImVec2(S(20), footerY));
        const bool checking = updateCheckRunning_.load(std::memory_order_relaxed);
        ImGui::BeginDisabled(checking);
        if (ImGui::Button(checking ? L("正在检查更新...", "Checking...") : L("检查新版本", "Check for Updates"),
                          ImVec2(S(134), S(34)))) {
            startUpdateCheckAsync(true);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        const float doneW = S(104);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), footerY));
        if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawUpdateModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openUpdateModal_) {
        ImGui::OpenPopup("##UpdateKlaraModal");
        openUpdateModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(500), S(360)), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##UpdateKlaraModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        UpdateReleaseInfo info;
        std::string dlErr;
        {
            std::lock_guard<std::mutex> lk(updateMutex_);
            info = updateInfo_;
            dlErr = updateDownloadErr_;
        }
        const bool downloading = updateDownloading_.load(std::memory_order_relaxed);
        const float dlProg = updateDownloadProgress_.load(std::memory_order_relaxed);

        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.accent, "%s %s", L("发现 Klara 新版本", "Klara Update Available"),
                           info.tagName.empty() ? "" : info.tagName.c_str());
        if (fontBold_) ImGui::PopFont();

        if (fontSmall_) ImGui::PushFont(fontSmall_);
        ImGui::TextColored(th.textSecondary, L("当前版本 v%s   →   最新版本 %s（点击下方即可自动下载并重启替换）",
                                               "Current v%s   →   Latest %s (auto-downloads & swaps on restart)"),
                           effectiveVersion().c_str(), info.tagName.c_str());
        if (fontSmall_) ImGui::PopFont();
        ImGui::Dummy(ImVec2(1, S(6)));

        // Release notes box (auto-selects matching language section from bilingual release notes & strips markdown tokens!)
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
        const float notesH = downloading || !dlErr.empty() ? S(146) : S(186);
        ImGui::BeginChild("##UpdNotesBox", ImVec2(-1.0f, notesH), ImGuiChildFlags_Border);
        if (info.releaseNotes.empty()) {
            ImGui::TextColored(th.textSecondary, "%s", L("包含性能、音频体验与界面细节优化。", "Includes audio, performance, and UI polish."));
        } else {
            std::string body = info.releaseNotes;
            const std::string enMark = "## English";
            const std::string zhMark = "## 简体中文";
            size_t enPos = body.find(enMark);
            size_t zhPos = body.find(zhMark);
            if (enPos != std::string::npos && zhPos != std::string::npos) {
                if (en) {
                    body = body.substr(enPos + enMark.size());
                } else {
                    size_t start = zhPos + zhMark.size();
                    body = (enPos > start) ? body.substr(start, enPos - start) : body.substr(start);
                }
            }
            // Strip lightweight markdown formatting (**, ###, ---) for clean plain typography inside ImGui
            std::string clean;
            std::istringstream nss(body);
            std::string ln;
            while (std::getline(nss, ln)) {
                if (!ln.empty() && ln.back() == '\r') ln.pop_back();
                if (ln == "---" || ln == "***") continue;
                while (ln.rfind("#", 0) == 0) ln.erase(0, 1);
                while (!ln.empty() && ln[0] == ' ' && clean.empty()) ln.erase(0, 1);
                size_t p;
                while ((p = ln.find("**")) != std::string::npos) ln.erase(p, 2);
                while ((p = ln.find("`")) != std::string::npos) ln.erase(p, 1);
                if (ln.rfind("- ", 0) == 0) ln = "• " + ln.substr(2);
                if (!clean.empty() || !ln.empty()) {
                    if (!clean.empty()) clean += "\n";
                    clean += ln;
                }
            }
            while (!clean.empty() && (clean.back() == '\n' || clean.back() == ' ')) clean.pop_back();
            ImGui::TextWrapped("%s", clean.empty() ? info.releaseNotes.c_str() : clean.c_str());
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(1, S(8)));

        if (downloading) {
            char progLbl[64];
            std::snprintf(progLbl, sizeof(progLbl), L("正在下载 Klara.exe ... %.0f%%", "Downloading Klara.exe ... %.0f%%"),
                          std::clamp(dlProg * 100.0f, 0.0f, 100.0f));
            ImGui::ProgressBar(std::clamp(dlProg, 0.0f, 1.0f), ImVec2(-1.0f, S(24)), progLbl);
            ImGui::Dummy(ImVec2(1, S(4)));
        } else if (!dlErr.empty()) {
            ImGui::TextColored(th.accentDanger, "%s", dlErr.c_str());
            ImGui::Dummy(ImVec2(1, S(4)));
        }

        // Bottom actions — exact 1:1 symmetrical 16px above & 16px below!
        const float bottomY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImGui::SetCursorPosY(bottomY);
        if (ImGui::Button(L("在 GitHub 查看", "Open GitHub"), ImVec2(S(118), S(34)))) {
            std::wstring url = info.releaseUrl.empty() ? std::wstring(AppUpdater::kGithubRepoUrl)
                                                       : ConfigStore::utf8ToWide(info.releaseUrl);
            ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOW);
        }

        if (downloading) {
            const float cancelW = S(112);
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - cancelW - S(20), bottomY));
            if (ImGui::Button(L("取消下载", "Cancel"), ImVec2(cancelW, S(34)))) {
                updateDownloadCancel_.store(true);
            }
        } else {
            const float laterW = S(96);
            const float actW = S(162);
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - laterW - actW - S(28), bottomY));
            if (ImGui::Button(L("稍后再说", "Later"), ImVec2(laterW, S(34))) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(8));
            if (!info.exeDownloadUrl.empty()) {
                if (drawSolidButton(L("下载并重启更新", "Download & Restart"), ImVec2(actW, S(34)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    startUpdateDownloadAsync();
                }
            } else {
                if (drawSolidButton(L("前往下载新版", "Get Release"), ImVec2(actW, S(34)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    std::wstring url = info.releaseUrl.empty() ? std::wstring(AppUpdater::kGithubRepoUrl)
                                                               : ConfigStore::utf8ToWide(info.releaseUrl);
                    ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOW);
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawHeadphoneMatchModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    auto cleanupHearingSession = [&]() {
        setHearingImeSuppressed(false);
        hearingPendingKeyAction_ = 0;
        hearingTuner_.resetSession();
        if (hearingBypassActive_) {
            hearingBypassActive_ = false;
            evaluateEqState(true);
        }
    };

    auto startFreshHearingSession = [&]() {
        std::string err;
        hearingTuner_.resetSession();
        hearingResultReady_ = false;
        hearingBarSpringPos_ = 0.0f;
        hearingBarSpringVel_ = 0.0f;
        hearingStepPulse_ = 1.0f;
        hearingLastBandIdx_ = 0;
        hearingPendingKeyAction_ = 0;
        hearingStepHint_ = en ? "Listen closely for 3 gentle beeps..." : "请仔细听耳边 3 声轻柔提示音...";
        hearingStepHintKind_ = 0;
        if (!isEqBypassed_ && !hearingBypassActive_) {
            std::wstring bypassErr;
            eapo_.applyBypass(en, bypassErr);
            hearingBypassActive_ = true;
        }
        if (hearingTuner_.startSession(err)) {
            setHearingImeSuppressed(true);
        } else {
            cleanupHearingSession();
            noticePopupText_ = en ? ("Unable to start pure-tone output: " + err)
                                  : ("无法启动纯音输出：" + err);
            openNoticeModal_ = true;
        }
    };

    if (openAutoEqModal_) {
        ImGui::OpenPopup("##AutoEqModal");
        openAutoEqModal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(650), vp->Size.x - S(40));
    const float modalH = std::min(S(520), vp->Size.y - S(40));
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##AutoEqModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float innerW = ImGui::GetContentRegionAvail().x;
        const bool isLoading = autoEqLoading_.load(std::memory_order_relaxed);
        const float aeFootY = ImGui::GetWindowHeight() - S(16) - S(34);

        // Top Header + Dual-Tab Segmented Switch: "耳机库 | 听感调音" ("Headphones | Hearing Tune")
        const char* tabLabels[2] = {
            L("耳机库 (5,000+ AutoEq)", "Headphones (5,000+ AutoEq)"),
            L("听感调音 (纯音测听)",    "Hearing Tune (Pure-Tone)")
        };
        int tabClicked = drawSegmentedControl("##HpModalTabs", tabLabels, 2, autoEqModalTab_, autoEqTabAnimPos_,
                                              innerW, S(36), th, config_.darkTheme, uiScale_, th.accent);
        if (tabClicked >= 0 && tabClicked != autoEqModalTab_) {
            if (autoEqModalTab_ == 1) {
                cleanupHearingSession();
                hearingResultReady_ = false;
            }
            autoEqModalTab_ = tabClicked;
        }
        ImGui::Dummy(ImVec2(1, S(6)));

        if (autoEqModalTab_ == 0) {
            // ================= TAB 0: 5,000+ AutoEq Headphone Library =================
            std::vector<AutoEqEntry> entriesCopy;
            std::wstring devNameCopy;
            int detIdxCopy = -1;
            std::string statusCopy;
            bool onlineLoadedCopy = false;
            {
                std::lock_guard<std::mutex> lk(autoEqMutex_);
                entriesCopy = autoEqEntries_;
                devNameCopy = detectedPlaybackDevName_;
                detIdxCopy = detectedAutoEqIdx_;
                statusCopy = autoEqStatusMsg_;
                onlineLoadedCopy = autoEqOnlineLoaded_;
            }

            // Auto-detected Windows default playback device banner
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(10)));
            const bool hasAutoMatch = (detIdxCopy >= 0 && detIdxCopy < static_cast<int>(entriesCopy.size()));
            ImGui::BeginChild("##AutoEqDetBox", ImVec2(-1.0f, hasAutoMatch ? S(72) : S(56)),
                              ImGuiChildFlags_Border, ImGuiWindowFlags_NoScrollbar);
            {
                std::string devUtf8 = devNameCopy.empty() ? L("未检测到默认播放设备", "No default playback device")
                                                          : ConfigStore::wideToUtf8(devNameCopy);
                if (hasAutoMatch) {
                    const auto& m = entriesCopy[detIdxCopy];
                    ImGui::TextColored(th.accentGreen, L("● 已自动识别到你的耳机：%s  →  匹配 %s (%s)",
                                                         "● Auto-Detected: %s  →  Matched %s (%s)"),
                                       devUtf8.c_str(), m.displayName.c_str(), m.source.c_str());
                    ImGui::Dummy(ImVec2(1, S(3)));
                    if (drawSolidButton(L("一键导入日常 + 自动生成游戏 EQ", "Apply Normal + Auto Game EQ"),
                                        ImVec2(S(246), S(28)), th.accentGreen, th.accentGreenHover, th.accentGreenActive)) {
                        applyAutoEqSelection(m);
                        ImGui::CloseCurrentPopup();
                    }
                } else {
                    ImGui::TextColored(th.textPrimary, L("当前播放输出：%s", "Current Output: %s"), devUtf8.c_str());
                    if (fontSmall_) ImGui::PushFont(fontSmall_);
                    ImGui::TextColored(th.textSecondary, "%s",
                        L("外置声卡/3.5mm 模拟耳机无法自动识别型号，请在下方搜索，或切换到「听感调音」专属定制。",
                          "Analog/DAC outputs don't expose headphone model — search below or switch to Hearing Tune."));
                    if (fontSmall_) ImGui::PopFont();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            ImGui::Dummy(ImVec2(1, S(6)));

            // Search bar + online sync button + model count
            const float syncW = S(104);
            ImGui::SetNextItemWidth(innerW - syncW - S(8));
            ImGui::InputTextWithHint("##AutoEqSearch",
                L("搜索耳机型号，例如：HyperX Cloud II / HD 600 / G Pro X / Moondrop...",
                  "Search headphone model (e.g. HyperX Cloud II, HD 600, G Pro X, Moondrop...)"),
                autoEqSearch_, sizeof(autoEqSearch_));
            ImGui::SameLine(0.0f, S(8));
            ImGui::BeginDisabled(isLoading);
            if (ImGui::Button(isLoading ? L("同步中...", "Syncing") : L("刷新在线库", "Sync DB"), ImVec2(syncW, ImGui::GetFrameHeight()))) {
                startAutoEqLoadAsync(true);
            }
            ImGui::EndDisabled();

            ImGui::Dummy(ImVec2(1, S(4)));

            // Parse lowercase search tokens (multi-keyword AND search!)
            std::vector<std::string> tokens;
            {
                std::string raw = autoEqSearch_;
                std::transform(raw.begin(), raw.end(), raw.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                std::istringstream iss(raw);
                std::string tok;
                while (iss >> tok) tokens.push_back(tok);
            }

            const float listH = std::max(S(150), aeFootY - ImGui::GetCursorPosY() - S(16));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::BeginChild("##AutoEqList", ImVec2(-1.0f, listH), ImGuiChildFlags_Border);
            int shown = 0;
            const int maxShow = 80;
            int pickedIdx = -1;
            for (size_t i = 0; i < entriesCopy.size(); ++i) {
                const auto& e = entriesCopy[i];
                if (!tokens.empty()) {
                    std::string lowName = e.displayName + " " + e.source;
                    std::transform(lowName.begin(), lowName.end(), lowName.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    bool ok = true;
                    for (const auto& t : tokens) {
                        if (lowName.find(t) == std::string::npos) { ok = false; break; }
                    }
                    if (!ok) continue;
                }
                if (++shown > maxShow) break;

                ImGui::PushID(static_cast<int>(i));
                const float rowW = ImGui::GetContentRegionAvail().x;
                const float rowH = S(36);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                ImDrawList* rdl = ImGui::GetWindowDrawList();
                if (shown % 2 == 0) {
                    rdl->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + rowH),
                                       ImGui::GetColorU32(ImVec4(th.cardBg.x, th.cardBg.y, th.cardBg.z, 0.55f)));
                }
                ImGui::SetCursorScreenPos(ImVec2(rp.x + S(10), rp.y));
                drawCenteredRowText(e.displayName.c_str(), th.textPrimary, rp.y, rowH);

                if (fontSmall_) ImGui::PushFont(fontSmall_);
                float srcW = ImGui::CalcTextSize(e.source.c_str()).x;
                const float impW = S(84);
                ImGui::SetCursorScreenPos(ImVec2(rp.x + rowW - impW - srcW - S(18), rp.y));
                drawCenteredRowText(e.source.c_str(), th.textSecondary, rp.y, rowH);
                if (fontSmall_) ImGui::PopFont();

                ImGui::SetCursorScreenPos(ImVec2(rp.x + rowW - impW - S(8), rp.y + std::floor((rowH - S(26)) * 0.5f)));
                if (drawSoftStatusPill("##ImpAutoEq", L("一键导入", "Import"), ImVec2(impW, S(26)),
                                       th.accent, config_.darkTheme, uiScale_, false)) {
                    pickedIdx = static_cast<int>(i);
                }
                ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + rowH));
                ImGui::Dummy(ImVec2(rowW, 0.0f));
                ImGui::PopID();
            }
            if (shown == 0) {
                ImGui::Dummy(ImVec2(1, S(18)));
                ImGui::TextColored(th.textSecondary, "%s",
                    L("  未找到匹配的耳机型号。可尝试缩短关键词，或切换到「听感调音」直接定制。",
                      "  No matching headphone found. Try a shorter keyword or use Hearing Tune."));
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            if (pickedIdx >= 0 && pickedIdx < static_cast<int>(entriesCopy.size())) {
                applyAutoEqSelection(entriesCopy[pickedIdx]);
                ImGui::CloseCurrentPopup();
            }

            // Bottom bar: exact 1:1 symmetrical 16px above & 16px below!
            ImGui::SetCursorPos(ImVec2(S(20), aeFootY));
            if (ImGui::Button(L("恢复 Klara 默认调音", "Restore Klara Defaults"), ImVec2(S(168), S(34)))) {
                config_.normalEqFile = L"Klara_normal.txt";
                config_.gameEqFile = L"Klara_game.txt";
                persistCurrentDeviceEqBinding();
                refreshEqProfiles();
                saveConfig();
                evaluateEqState(true);
                loadProfileIntoEditor(isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(10));
            if (fontSmall_) ImGui::PushFont(fontSmall_);
            char cntBuf[64];
            std::snprintf(cntBuf, sizeof(cntBuf), L("已载入 %d 款%s", "%d models%s"),
                          static_cast<int>(entriesCopy.size()),
                          isLoading ? L(" · 同步中...", " · Syncing...") : (onlineLoadedCopy ? L(" · 在线库", " · Online") : L(" · 离线", " · Offline")));
            drawCenteredRowText(statusCopy.empty() ? cntBuf : statusCopy.c_str(), th.textSecondary,
                                ImGui::GetWindowPos().y + aeFootY, S(34));
            if (fontSmall_) ImGui::PopFont();

            ImGui::SameLine();
            const float doneW = S(104);
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), aeFootY));
            if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
                cleanupHearingSession();
                ImGui::CloseCurrentPopup();
            }
        } else {
            // ================= TAB 1: Personalized Pure-Tone Hearing Tune (听感调音) =================
            const bool isTesting = hearingTuner_.isRunning();
            if (!isTesting && hearingTuner_.isFinished() && !hearingResultReady_) {
                setHearingImeSuppressed(false);
                hearingPendingKeyAction_ = 0;
                hearingResultEq_ = hearingTuner_.buildPersonalizedEq(L"My_Hearing.txt");
                hearingResultReady_ = true;
                if (hearingBypassActive_) {
                    hearingBypassActive_ = false;
                    evaluateEqState(true);
                }
            }

            const float bodyH = std::max(S(240), aeFootY - ImGui::GetCursorPosY() - S(16));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
            ImGui::BeginChild("##HearingBody", ImVec2(-1.0f, bodyH), ImGuiChildFlags_Border,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            const float hInnerW = ImGui::GetContentRegionAvail().x;

            if (!isTesting && !hearingResultReady_) {
                // --- STATE A: Ready / Introduction ---
                if (fontBold_) ImGui::PushFont(fontBold_);
                ImGui::TextColored(th.textPrimary, "%s", L("个性化听感调音", "Personalized Hearing Tune"));
                if (fontBold_) ImGui::PopFont();
                ImGui::Dummy(ImVec2(1, S(6)));

                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + hInnerW);
                ImGui::TextColored(th.textSecondary, "%s",
                    L("通过 6 个频段（125 / 250 / 1000 / 2500 / 5000 / 10000 Hz）的轻柔纯音，测出当前耳机与双耳听觉曲线，自动生成平滑防爆音的专属 EQ。",
                      "Plays gentle pure-tone pulses across 6 frequencies (125 / 250 / 1000 / 2500 / 5000 / 10000 Hz) to craft a smooth, clipping-free personalized EQ."));
                ImGui::PopTextWrapPos();
                ImGui::Dummy(ImVec2(1, S(14)));

                // 3-Step Clean Guidance Card
                ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardBg);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
                ImGui::BeginChild("##HearingTips", ImVec2(hInnerW, S(116)), ImGuiChildFlags_Border,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
                ImGui::TextColored(th.accent, "%s", L("开始前的小提示", "Before You Begin"));
                ImGui::Dummy(ImVec2(1, S(4)));
                ImGui::TextColored(th.textPrimary, "%s", L("1. 安静环境戴好耳机，将音量调至平时听歌的舒适大小。",
                                                           "1. Wear your headphones in a quiet room at your normal comfortable volume."));
                ImGui::TextColored(th.textPrimary, "%s", L("2. 测试期间自动临时关闭 EQ 并屏蔽输入法，结束后自动恢复。",
                                                           "2. EQ is temporarily bypassed and IME is paused during the test."));
                ImGui::TextColored(th.textPrimary, "%s", L("3. 听到「哔—哔—哔」按空格或 Y，没听到按 N，重听按 R。",
                                                           "3. Press Space/Y if you hear the 3-beep tone, N if silent, R to replay."));
                ImGui::PopTextWrapPos();
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();

                ImGui::Dummy(ImVec2(1, S(24)));
                const float startW = S(210);
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - startW) * 0.5f));
                if (drawSolidButton(L("开始听感调音", "Start Hearing Tune"), ImVec2(startW, S(40)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    startFreshHearingSession();
                }
            } else if (isTesting) {
                // --- STATE B: Active Pure-Tone Staircase Test + Springy Q-Elastic Feedback ---
                const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
                const float targetProg = hearingTuner_.progress01();

                // Second-order damped spring ("duang-duang" elastic overshoot!)
                const float stiffness = 170.0f;
                const float damping = 13.5f;
                float accel = (targetProg - hearingBarSpringPos_) * stiffness - hearingBarSpringVel_ * damping;
                hearingBarSpringVel_ += accel * dt;
                hearingBarSpringPos_ = std::clamp(hearingBarSpringPos_ + hearingBarSpringVel_ * dt, 0.0f, 1.0f);
                hearingStepPulse_ = std::max(0.0f, hearingStepPulse_ - dt * 2.2f);

                auto submitAnswer = [&](bool heard) {
                    const int prevBand = hearingTuner_.currentBandIndex();
                    const float prevHz = hearingTuner_.currentFreqHz();
                    hearingTuner_.submitResponse(heard);
                    const int nextBand = hearingTuner_.currentBandIndex();

                    // Kick elastic spring impulse + ripple pulse!
                    hearingBarSpringVel_ += (nextBand != prevBand) ? 1.55f : 0.72f;
                    hearingStepPulse_ = 1.0f;
                    hearingLastBandIdx_ = nextBand;

                    char hintBuf[96];
                    if (nextBand != prevBand) {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("✓ 已锁定 %.0f Hz，切换至下一频段！",
                                                                  "Locked %.0f Hz — moving to next band!"), prevHz);
                        hearingStepHint_ = hintBuf;
                        hearingStepHintKind_ = 3;
                    } else if (heard) {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("↓ 音量已微降 (%.0f dB)，继续聆听新提示音",
                                                                  "↓ Quieter tone (%.0f dB) — listen closely"),
                                      hearingTuner_.currentLevelDb());
                        hearingStepHint_ = hintBuf;
                        hearingStepHintKind_ = 1;
                    } else {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("↑ 音量已微升 (%.0f dB)，再听一次",
                                                                  "↑ Louder tone (%.0f dB) — try listening again"),
                                      hearingTuner_.currentLevelDb());
                        hearingStepHint_ = hintBuf;
                        hearingStepHintKind_ = 2;
                    }
                };

                // Consume Win32 IME-proof key action captured in runMessageLoop()!
                const int pendingKey = hearingPendingKeyAction_;
                hearingPendingKeyAction_ = 0;
                if (pendingKey == 1) submitAnswer(true);
                else if (pendingKey == 2) submitAnswer(false);
                else if (pendingKey == 3) {
                    hearingTuner_.replayTone();
                    hearingStepPulse_ = 0.85f;
                    hearingStepHint_ = L("↻ 已重播当前纯音提示", "Replaying current tone...");
                    hearingStepHintKind_ = 0;
                }

                const int bIdx = hearingTuner_.currentBandIndex();
                const float hz = hearingTuner_.currentFreqHz();
                const float lvl = hearingTuner_.currentLevelDb();

                char stepHead[96];
                std::snprintf(stepHead, sizeof(stepHead), L("正在测试第 %d / %d 频段   ·   %.0f Hz",
                                                            "Testing Band %d / %d   ·   %.0f Hz"),
                              bIdx + 1, HearingTuner::kNumBands, hz);
                if (fontBold_) ImGui::PushFont(fontBold_);
                ImGui::TextColored(th.accent, "%s", stepHead);
                if (fontBold_) ImGui::PopFont();

                ImGui::SameLine();
                char lvlBuf[48];
                std::snprintf(lvlBuf, sizeof(lvlBuf), L("当前音强: %.0f dB", "Level: %.0f dB"), lvl);
                if (fontSmall_) ImGui::PushFont(fontSmall_);
                float lw = ImGui::CalcTextSize(lvlBuf).x;
                ImGui::SetCursorPosX(S(20) + hInnerW - lw);
                ImGui::TextColored(th.textSecondary, "%s", lvlBuf);
                if (fontSmall_) ImGui::PopFont();

                ImGui::Dummy(ImVec2(1, S(8)));

                // Custom Springy "Duang-Duang" Elastic Progress Bar with Luminous Tip Glow & Shimmer!
                {
                    const float barH = S(13);
                    const float barRad = barH * 0.5f;
                    ImVec2 bp = ImGui::GetCursorScreenPos();
                    ImDrawList* bdl = ImGui::GetWindowDrawList();
                    bdl->AddRectFilled(bp, ImVec2(bp.x + hInnerW, bp.y + barH),
                                       ImGui::GetColorU32(th.inputBg), barRad);
                    const float fillW = std::max(barH, std::min(hInnerW, hInnerW * std::max(0.03f, hearingBarSpringPos_)));
                    ImVec4 fillCol = (hearingStepHintKind_ == 3) ? th.accentGreen
                                   : ((hearingStepHintKind_ == 2) ? th.accentOrange : th.accent);
                    // Elastic vertical breath on pulse!
                    const float popY = std::sin(hearingStepPulse_ * 3.14159f) * S(1.6f);
                    ImVec2 fMin(bp.x, bp.y - popY);
                    ImVec2 fMax(bp.x + fillW, bp.y + barH + popY);
                    if (hearingStepPulse_ > 0.02f) {
                        bdl->AddRectFilled(ImVec2(fMin.x - S(2), fMin.y - S(2)), ImVec2(fMax.x + S(2), fMax.y + S(2)),
                                           ImGui::GetColorU32(ImVec4(fillCol.x, fillCol.y, fillCol.z, 0.28f * hearingStepPulse_)),
                                           barRad + S(2));
                    }
                    bdl->AddRectFilled(fMin, fMax, ImGui::GetColorU32(fillCol), barRad + popY);
                    // Traveling specular highlight wave across fill on every keypress!
                    if (hearingStepPulse_ > 0.05f && fillW > S(26)) {
                        float tWave = 1.0f - hearingStepPulse_;
                        float wx = bp.x + tWave * (fillW - S(20));
                        bdl->AddRectFilled(ImVec2(wx, fMin.y + S(2)), ImVec2(wx + S(20), fMax.y - S(2)),
                                           IM_COL32(255, 255, 255, static_cast<int>(135.0f * hearingStepPulse_)), barRad);
                    }
                    // Elastic glowing bead at the leading tip of the progress bar
                    const float tipX = std::clamp(bp.x + fillW - barRad, bp.x + barRad, bp.x + hInnerW - barRad);
                    const float tipY = bp.y + barRad;
                    const float beadR = S(4.2f) + popY * 1.1f;
                    bdl->AddCircleFilled(ImVec2(tipX, tipY), beadR, IM_COL32(255, 255, 255, 235), 16);
                    ImGui::Dummy(ImVec2(hInnerW, barH));
                }

                ImGui::Dummy(ImVec2(1, S(10)));

                // 6 Frequency Pill Indicators (Active pill bounces elastically with expanding glow ring on step change!)
                const float pillGap = S(6);
                const float pillW = std::floor((hInnerW - pillGap * 5.0f) / 6.0f);
                const float pillH = S(30);
                for (int i = 0; i < HearingTuner::kNumBands; ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, pillGap);
                    char fLbl[24];
                    std::snprintf(fLbl, sizeof(fLbl), "%.0f Hz", HearingTuner::kBandFreqs[i]);
                    ImVec2 pp = ImGui::GetCursorScreenPos();
                    ImDrawList* pdl = ImGui::GetWindowDrawList();
                    ImVec4 bg = th.cardBg;
                    ImVec4 fg = th.textSecondary;
                    ImVec4 bd = th.cardBorder;
                    float pop = 0.0f;
                    if (i < bIdx) {
                        bg = ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z, config_.darkTheme ? 0.20f : 0.12f);
                        fg = th.accentGreen;
                        bd = ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z, 0.45f);
                    } else if (i == bIdx) {
                        bg = ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.26f : 0.15f);
                        fg = th.accent;
                        bd = th.accent;
                        pop = std::sin(hearingStepPulse_ * 3.14159f) * S(2.4f);
                        if (hearingStepPulse_ > 0.02f) {
                            float ring = (1.0f - hearingStepPulse_) * S(7.5f);
                            pdl->AddRect(ImVec2(pp.x - ring, pp.y - ring), ImVec2(pp.x + pillW + ring, pp.y + pillH + ring),
                                         ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.48f * hearingStepPulse_)),
                                         S(8) + ring * 0.5f, 0, S(2.0f));
                        }
                    }
                    pdl->AddRectFilled(ImVec2(pp.x - pop * 0.5f, pp.y - pop * 0.5f),
                                       ImVec2(pp.x + pillW + pop * 0.5f, pp.y + pillH + pop * 0.5f),
                                       ImGui::GetColorU32(bg), S(8));
                    pdl->AddRect(ImVec2(pp.x - pop * 0.5f, pp.y - pop * 0.5f),
                                 ImVec2(pp.x + pillW + pop * 0.5f, pp.y + pillH + pop * 0.5f),
                                 ImGui::GetColorU32(bd), S(8), 0, i == bIdx ? 1.6f : 1.0f);
                    ImVec2 tsz = ImGui::CalcTextSize(fLbl);
                    pdl->AddText(ImVec2(std::floor(pp.x + (pillW - tsz.x) * 0.5f), std::floor(pp.y + (pillH - tsz.y) * 0.5f)),
                                 ImGui::GetColorU32(fg), fLbl);
                    ImGui::Dummy(ImVec2(pillW, pillH));
                }

                ImGui::Dummy(ImVec2(1, S(16)));
                const char* qTxt = L("你刚刚听到耳边轻柔的「哔—哔—哔」提示音了吗？",
                                     "Did you hear the gentle 3-beep tone just now?");
                float qw = ImGui::CalcTextSize(qTxt).x;
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - qw) * 0.5f));
                ImGui::TextColored(th.textPrimary, "%s", qTxt);

                // Live immediate feedback line (confirms every single keypress!)
                ImGui::Dummy(ImVec2(1, S(4)));
                {
                    ImVec4 hCol = (hearingStepHintKind_ == 3) ? th.accentGreen
                                : ((hearingStepHintKind_ == 2) ? th.accentOrange
                                : ((hearingStepHintKind_ == 1) ? th.accent : th.textSecondary));
                    if (fontSmall_) ImGui::PushFont(fontSmall_);
                    float hw = ImGui::CalcTextSize(hearingStepHint_.c_str()).x;
                    ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - hw) * 0.5f));
                    ImGui::TextColored(hCol, "%s", hearingStepHint_.c_str());
                    if (fontSmall_) ImGui::PopFont();
                }

                ImGui::Dummy(ImVec2(1, S(14)));

                // Primary Answer Buttons: "没听到 (N)" | "听到了 (Y / 空格)"
                const float ansBtnW = S(188);
                const float ansGap = S(18);
                const float ansStartX = S(20) + std::floor((hInnerW - ansBtnW * 2.0f - ansGap) * 0.5f);
                ImGui::SetCursorPosX(ansStartX);
                if (ImGui::Button(L("没听到  (N)", "No, Silent  (N)"), ImVec2(ansBtnW, S(44)))) {
                    submitAnswer(false);
                }
                ImGui::SameLine(0.0f, ansGap);
                if (drawSolidButton(L("听到了  (Y / 空格)", "Yes, Heard  (Y)"), ImVec2(ansBtnW, S(44)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    submitAnswer(true);
                }

                ImGui::Dummy(ImVec2(1, S(14)));
                const float repW = S(132);
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - repW) * 0.5f));
                if (drawSoftStatusPill("##ReplayToneBtn", L("重播提示音 (R)", "Replay Tone (R)"),
                                       ImVec2(repW, S(30)), th.accent, config_.darkTheme, uiScale_, false)) {
                    hearingTuner_.replayTone();
                    hearingStepPulse_ = 0.85f;
                    hearingStepHint_ = L("↻ 已重播当前纯音提示", "Replaying current tone...");
                    hearingStepHintKind_ = 0;
                }
            } else {
                // --- STATE C: Finished -> Review Curve + Custom .txt Naming + Save! ---
                if (fontBold_) ImGui::PushFont(fontBold_);
                ImGui::TextColored(th.accentGreen, "%s", L("● 听感测听完成！已为你生成专属曲线",
                                                           "● Hearing Tune Complete! Personalized EQ Ready"));
                if (fontBold_) ImGui::PopFont();
                ImGui::Dummy(ImVec2(1, S(10)));

                // Display 6-band generated EQ summary cards
                const float bandGap = S(6);
                const float bandW = std::floor((hInnerW - bandGap * 5.0f) / 6.0f);
                const float bandH = S(66);
                for (size_t i = 0; i < hearingResultEq_.bands.size() && i < 6; ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, bandGap);
                    const auto& b = hearingResultEq_.bands[i];
                    ImVec2 bp = ImGui::GetCursorScreenPos();
                    ImDrawList* bdl = ImGui::GetWindowDrawList();
                    bdl->AddRectFilled(bp, ImVec2(bp.x + bandW, bp.y + bandH), ImGui::GetColorU32(th.cardBg), S(10));
                    bdl->AddRect(bp, ImVec2(bp.x + bandW, bp.y + bandH), ImGui::GetColorU32(th.cardBorder), S(10));

                    char gStr[16];
                    std::snprintf(gStr, sizeof(gStr), "%+.1f dB", b.gainDb);
                    ImVec4 gCol = (b.gainDb > 0.2f) ? th.accentOrange : ((b.gainDb < -0.2f) ? th.accent : th.textSecondary);
                    if (fontBold_) ImGui::PushFont(fontBold_);
                    ImVec2 gsz = ImGui::CalcTextSize(gStr);
                    bdl->AddText(ImVec2(std::floor(bp.x + (bandW - gsz.x) * 0.5f), bp.y + S(12)),
                                 ImGui::GetColorU32(gCol), gStr);
                    if (fontBold_) ImGui::PopFont();

                    char fStr[16];
                    std::snprintf(fStr, sizeof(fStr), "%.0f Hz", b.freqHz);
                    if (fontSmall_) ImGui::PushFont(fontSmall_);
                    ImVec2 fsz = ImGui::CalcTextSize(fStr);
                    bdl->AddText(ImVec2(std::floor(bp.x + (bandW - fsz.x) * 0.5f), bp.y + S(40)),
                                 ImGui::GetColorU32(th.textSecondary), fStr);
                    if (fontSmall_) ImGui::PopFont();
                    ImGui::Dummy(ImVec2(bandW, bandH));
                }

                ImGui::Dummy(ImVec2(1, S(6)));
                if (fontSmall_) ImGui::PushFont(fontSmall_);
                ImGui::TextColored(th.textSecondary, L("自动防爆音总增益: %+.1f dB  （峰值增益 %.1f dB，安全无削波）",
                                                       "Auto Anti-Clip Preamp: %+.1f dB  (Peak %.1f dB, zero clipping)"),
                                   hearingResultEq_.preampDb, hearingResultEq_.peakGainDb());
                if (fontSmall_) ImGui::PopFont();

                ImGui::Dummy(ImVec2(1, S(16)));
                ImGui::TextColored(th.textPrimary, "%s", L("为这份专属调音命名（自动保存至 eq_profiles\\）：",
                                                           "Name your personalized EQ profile (saved to eq_profiles\\):"));
                ImGui::Dummy(ImVec2(1, S(4)));
                ImGui::SetNextItemWidth(hInnerW - S(48));
                ImGui::InputText("##HearingNameIn", hearingNameBuf_, sizeof(hearingNameBuf_));
                ImGui::SameLine(0.0f, S(6));
                drawCenteredRowText(".txt", th.textSecondary, ImGui::GetCursorScreenPos().y, ImGui::GetFrameHeight());

                ImGui::Dummy(ImVec2(1, S(10)));
                ImGui::Checkbox(L("同时自动衍生一份配套游戏 EQ（增强脚步与人声清晰度）",
                                  "Also generate a matching Game EQ (enhanced footsteps & voice clarity)"),
                                &hearingAlsoGenGame_);
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();

            // Tab 1 Bottom Symmetrical Footer (Green Retest | Gray Close | Solid Blue Save!)
            ImGui::SetCursorPos(ImVec2(S(20), aeFootY));
            if (isTesting) {
                if (ImGui::Button(L("取消测听", "Cancel Test"), ImVec2(S(112), S(34)))) {
                    cleanupHearingSession();
                }
            } else if (hearingResultReady_) {
                if (drawSoftStatusPill("##HearingRetestBtn", L("重新测听", "Retest"), ImVec2(S(112), S(34)),
                                       th.accentGreen, config_.darkTheme, uiScale_, false)) {
                    startFreshHearingSession();
                }
            }

            if (hearingResultReady_) {
                const float saveW = S(138);
                const float closeW = S(88);
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - saveW - closeW - S(28), aeFootY));
                if (ImGui::Button(L("关闭", "Close"), ImVec2(closeW, S(34))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    cleanupHearingSession();
                    hearingResultReady_ = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, S(8));
                ImGui::SetCursorPosY(aeFootY);
                if (drawSolidButton(L("保存并立即启用", "Save & Apply"), ImVec2(saveW, S(34)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    std::string rawStem = hearingNameBuf_;
                    while (!rawStem.empty() && (rawStem.back() == ' ' || rawStem.back() == '\t')) rawStem.pop_back();
                    if (rawStem.size() >= 4 && rawStem.substr(rawStem.size() - 4) == ".txt") {
                        rawStem.resize(rawStem.size() - 4);
                    }
                    if (rawStem.empty()) rawStem = "My_Hearing";
                    std::wstring safeStem = AutoEqDb::makeSafeFileStem(rawStem);
                    std::wstring normName = safeStem + L".txt";
                    std::wstring gameName = safeStem + L"_game.txt";

                    namespace fs = std::filesystem;
                    fs::path dir(eapo_.localProfilesDir());
                    hearingResultEq_.fileName = normName;
                    bool okN = hearingResultEq_.saveToFile((dir / normName).wstring());
                    bool okG = true;
                    if (hearingAlsoGenGame_) {
                        EqProfile gEq = AutoEqDb::deriveGameEqFromNormal(hearingResultEq_, gameName);
                        okG = gEq.saveToFile((dir / gameName).wstring());
                    }
                    if (okN && okG) {
                        clearEqDraftCache();
                        config_.normalEqFile = normName;
                        if (hearingAlsoGenGame_) config_.gameEqFile = gameName;
                        persistCurrentDeviceEqBinding();
                        refreshEqProfiles();
                        saveConfig();
                        evaluateEqState(true);
                        loadProfileIntoEditor(isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile);
                        hearingResultReady_ = false;
                        ImGui::CloseCurrentPopup();
                        noticePopupText_ = en
                            ? ("Saved and applied personalized EQ: " + ConfigStore::wideToUtf8(normName) +
                               (hearingAlsoGenGame_ ? ("\nMatching Game EQ: " + ConfigStore::wideToUtf8(gameName)) : ""))
                            : ("已保存并启用你的专属听感调音：" + ConfigStore::wideToUtf8(normName) +
                               (hearingAlsoGenGame_ ? ("\n配套游戏 EQ：" + ConfigStore::wideToUtf8(gameName)) : ""));
                        openNoticeModal_ = true;
                    }
                }
            } else {
                const float doneW = S(104);
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), aeFootY));
                if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) ||
                    ImGui::IsKeyPressed(ImGuiKey_Escape) || (!isTesting && clickedOutsideModal())) {
                    cleanupHearingSession();
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawOnboardingBackdrop(void* /*rootDrawList*/) {
    if (!onboardingActive_) return;
    ThemePalette th = getTheme(config_.darkTheme);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winX = vp->Pos.x, winY = vp->Pos.y;
    const float winW = vp->Size.x, winH = vp->Size.y;

    const int step = std::clamp(onboardingStep_, 0, 3);
    const float* targetRects[4] = {rectApo_, rectLeftEq_, rectMicTop_, rectMicBot_};
    const float* tr = targetRects[step];
    const float pad = S(6);
    const float rx0 = std::clamp(tr[0] - pad, winX, winX + winW);
    const float ry0 = std::clamp(tr[1] - pad, winY, winY + winH);
    const float rx1 = std::clamp(tr[2] + pad, rx0 + S(40), winX + winW);
    const float ry1 = std::clamp(tr[3] + pad, ry0 + S(24), winY + winH);

    // Transparent fullscreen backdrop window rendered AFTER ##KlaraRoot (so it dims ALL child cards!)
    // and BEFORE ##KlaraOnboardingCard (so the floating guide card stays 100% pure bright & clickable on top!).
    ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::Begin("##KlaraOnboardingBackdrop", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoNav)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 dimCol = IM_COL32(8, 12, 22, config_.darkTheme ? 185 : 138);
        const float cornerR = std::min(S(11.0f), std::min((rx1 - rx0) * 0.45f, (ry1 - ry0) * 0.45f));

        // Disable AA fringe strictly for touching translucent mask polygons so shared seams have ZERO alpha stacking!
        const ImDrawListFlags prevFlags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;

        // 4 outer dimming strips
        dl->AddRectFilled(ImVec2(winX, winY), ImVec2(winX + winW, ry0), dimCol);
        dl->AddRectFilled(ImVec2(winX, ry1), ImVec2(winX + winW, winY + winH), dimCol);
        dl->AddRectFilled(ImVec2(winX, ry0), ImVec2(rx0, ry1), dimCol);
        dl->AddRectFilled(ImVec2(rx1, ry0), ImVec2(winX + winW, ry1), dimCol);

        // Fill the 4 exterior rounded-corner spandrels cleanly -> ZERO sharp white corners & ZERO corner seams!
        auto fillCornerSpandrel = [&](ImVec2 outerCorner, ImVec2 arcCenter, float a0, float a1) {
            constexpr int kSegs = 12;
            for (int i = 0; i < kSegs; ++i) {
                float t0 = a0 + (a1 - a0) * (static_cast<float>(i) / static_cast<float>(kSegs));
                float t1 = a0 + (a1 - a0) * (static_cast<float>(i + 1) / static_cast<float>(kSegs));
                ImVec2 p0(arcCenter.x + std::cos(t0) * cornerR, arcCenter.y + std::sin(t0) * cornerR);
                ImVec2 p1(arcCenter.x + std::cos(t1) * cornerR, arcCenter.y + std::sin(t1) * cornerR);
                dl->AddTriangleFilled(outerCorner, p0, p1, dimCol);
            }
        };
        constexpr float kPiF = 3.14159265f;
        fillCornerSpandrel(ImVec2(rx0, ry0), ImVec2(rx0 + cornerR, ry0 + cornerR), kPiF, 1.5f * kPiF);
        fillCornerSpandrel(ImVec2(rx1, ry0), ImVec2(rx1 - cornerR, ry0 + cornerR), 1.5f * kPiF, 2.0f * kPiF);
        fillCornerSpandrel(ImVec2(rx1, ry1), ImVec2(rx1 - cornerR, ry1 - cornerR), 0.0f, 0.5f * kPiF);
        fillCornerSpandrel(ImVec2(rx0, ry1), ImVec2(rx0 + cornerR, ry1 - cornerR), 0.5f * kPiF, kPiF);

        dl->Flags = prevFlags;

        // Smooth antialiased luminous blue spotlight border right over the rounded edge
        dl->AddRect(ImVec2(rx0 - 2.0f, ry0 - 2.0f), ImVec2(rx1 + 2.0f, ry1 + 2.0f),
                    ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.35f)), cornerR + 2.0f, 0, S(4.5f));
        dl->AddRect(ImVec2(rx0, ry0), ImVec2(rx1, ry1), ImGui::GetColorU32(th.accent), cornerR, 0, S(2.0f));
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void TrayApp::drawOnboardingCard() {
    if (!onboardingActive_) return;
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winX = vp->Pos.x, winY = vp->Pos.y;
    const float winW = vp->Size.x, winH = vp->Size.y;

    const int step = std::clamp(onboardingStep_, 0, 3);
    const float* targetRects[4] = {rectApo_, rectLeftEq_, rectMicTop_, rectMicBot_};
    const float* tr = targetRects[step];
    const float pad = S(6);
    const float rx0 = std::clamp(tr[0] - pad, winX, winX + winW);
    const float ry0 = std::clamp(tr[1] - pad, winY, winY + winH);
    const float rx1 = std::clamp(tr[2] + pad, rx0 + S(40), winX + winW);
    const float ry1 = std::clamp(tr[3] + pad, ry0 + S(24), winY + winH);

    // Compact, scannable guide card (short 1-2 line friendly copy, zero wall-of-text!)
    const float cardW = S(380);
    const float cardH = S(162);
    float cx = winX + (winW - cardW) * 0.5f;
    float cy = winY + (winH - cardH) * 0.5f;
    if (step == 0) {
        cx = std::clamp(rx0, winX + S(18), winX + winW - cardW - S(18));
        cy = std::min(winY + winH - cardH - S(18), ry1 + S(14));
    } else if (step == 1) {
        cx = std::min(winX + winW - cardW - S(18), rx1 + S(16));
        cy = std::clamp(ry0 + S(60), winY + S(50), winY + winH - cardH - S(18));
    } else if (step == 2) {
        cx = std::max(winX + S(18), rx0 - cardW - S(16));
        cy = std::clamp(ry0 + S(12), winY + S(50), winY + winH - cardH - S(18));
    } else {
        cx = std::max(winX + S(18), rx0 - cardW - S(16));
        cy = std::clamp(ry0 + S(48), winY + S(50), winY + winH - cardH - S(18));
    }

    const bool apoReady = apoStatus_.anyEndpointInstalled;
    const char* titles[4] = {
        apoReady ? L("1/4 · 独立驱动已就绪", "1/4 · KlaraAPO Ready")
                 : L("1/4 · 安装独立驱动", "1/4 · Install KlaraAPO"),
        L("2/4 · 耳机调音与切换", "2/4 · Headphone EQ Studio"),
        L("3/4 · 麦克风与虚拟声卡", "3/4 · Mic & Virtual Cable"),
        L("4/4 · 降噪美化与撤销", "4/4 · Denoise & Voice Studio")
    };
    const char* bodies[4] = {
        apoReady
            ? L("你的耳机已装好驱动，EQ已生效，直接点「下一步」即可。",
                "KlaraAPO is already active on your headphones. Click Next to continue.")
            : L("点左上角安装KlaraAPO，调音才会生效（卸载可无损还原）。",
                "Click top-left to install KlaraAPO so EQ takes effect (lossless uninstall)."),
        L("可切换耳机并独立记住EQ，点「耳机库」匹配型号或做「听感调音」。",
          "Switch devices with per-device EQ, match AutoEq models, or try Hearing Tune."),
        L("这里选物理麦与CABLE Input，游戏里把麦克风选为CABLE Output。",
          "Pick your mic & CABLE Input here, then choose CABLE Output in games/apps."),
        L("支持一键校准降噪与人声美化，调坏了随时按Ctrl+Z撤销。",
          "Calibrate denoise or shape voice here. Press Ctrl+Z anytime to undo.")
    };

    ImGui::SetNextWindowPos(ImVec2(std::floor(cx), std::floor(cy)), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(cardW, cardH), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, th.cardBg);
    ImGui::PushStyleColor(ImGuiCol_Border, th.accent);

    if (ImGui::Begin("##KlaraOnboardingCard", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.accent, "%s", titles[step]);
        if (fontBold_) ImGui::PopFont();
        ImGui::Dummy(ImVec2(1, S(8)));

        ImGui::PushTextWrapPos(cardW - S(20));
        ImGui::TextColored(th.textPrimary, "%s", bodies[step]);
        ImGui::PopTextWrapPos();

        const float footY = cardH - S(16) - S(34);
        ImGui::SetCursorPos(ImVec2(S(20), footY));
        if (ImGui::Button(L("跳过指引", "Skip"), ImVec2(S(88), S(34))) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            onboardingActive_ = false;
            config_.onboardingDone = true;
            saveConfig();
        }

        const float nextW = S(96);
        const float prevW = S(82);
        if (step > 0) {
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(cardW - nextW - prevW - S(28), footY));
            if (ImGui::Button(L("上一步", "Back"), ImVec2(prevW, S(34)))) {
                --onboardingStep_;
            }
        }
        ImGui::SameLine();
        ImGui::SetCursorPos(ImVec2(cardW - nextW - S(20), footY));
        const char* nextLbl = (step < 3) ? L("下一步", "Next") : L("开始使用", "Got It");
        if (drawSolidButton(nextLbl, ImVec2(nextW, S(34)), th.accent, th.accentHover, th.accentActive)) {
            if (step < 3) {
                ++onboardingStep_;
            } else {
                onboardingActive_ = false;
                config_.onboardingDone = true;
                saveConfig();
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

void TrayApp::startUpdateCheckAsync(bool userTriggered) {
    if (updateCheckRunning_.exchange(true)) return;
    updateCheckedOnce_ = true;
    updateCheckUserTriggered_.store(userTriggered);
    if (updateThread_.joinable()) updateThread_.join();
    std::string curVer = effectiveVersion();
    updateThread_ = std::thread([this, curVer, userTriggered]() {
        UpdateReleaseInfo info;
        bool ok = AppUpdater::checkLatestRelease(curVer, info);
        {
            std::lock_guard<std::mutex> lk(updateMutex_);
            if (ok) {
                updateInfo_ = info;
                updateDownloadErr_.clear();
            }
        }
        updateCheckRunning_.store(false);
        if (userTriggered) {
            updateCheckDoneNotify_.store(true);
        }
    });
}

void TrayApp::startUpdateDownloadAsync() {
    if (updateDownloading_.exchange(true)) return;
    updateDownloadCancel_.store(false);
    updateDownloadProgress_.store(0.0f);

    std::string urlUtf8;
    {
        std::lock_guard<std::mutex> lk(updateMutex_);
        urlUtf8 = updateInfo_.exeDownloadUrl;
        updateDownloadErr_.clear();
    }
    if (urlUtf8.empty()) {
        updateDownloading_.store(false);
        return;
    }

    if (updateDlThread_.joinable()) updateDlThread_.join();
    updateDlThread_ = std::thread([this, urlUtf8]() {
        wchar_t tmpDir[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmpDir);
        std::filesystem::path dlDir = std::filesystem::path(tmpDir) / L"Klara_update";
        std::error_code ec;
        std::filesystem::create_directories(dlDir, ec);
        std::filesystem::path destExe = dlDir / L"Klara_new.exe";

        std::wstring err;
        bool ok = AppUpdater::downloadExeWithProgress(
            ConfigStore::utf8ToWide(urlUtf8), destExe.wstring(),
            updateDownloadProgress_, updateDownloadCancel_, err);

        updateDownloading_.store(false);
        if (!ok) {
            if (!updateDownloadCancel_.load()) {
                std::lock_guard<std::mutex> lk(updateMutex_);
                updateDownloadErr_ = ConfigStore::wideToUtf8(err);
            }
            return;
        }

        if (AppUpdater::launchRestartAndApplyUpdate(destExe.wstring(), GetCurrentProcessId())) {
            PostMessageW(hwnd_, WM_COMMAND, IDM_EXIT, 0);
        } else {
            std::lock_guard<std::mutex> lk(updateMutex_);
            updateDownloadErr_ = (config_.language == AppLang::EnUS)
                ? "Failed to start update helper." : "无法启动自动更新脚本，请手动前往 GitHub 下载。";
        }
    });
}

void TrayApp::startAutoEqLoadAsync(bool forceOnline) {
    // Populate offline presets & default playback device name immediately so modal is responsive on frame 1!
    std::wstring devName = AutoEqDb::getDefaultPlaybackDeviceName();
    {
        std::lock_guard<std::mutex> lk(autoEqMutex_);
        detectedPlaybackDevName_ = devName;
        if (autoEqEntries_.empty()) {
            autoEqEntries_ = AutoEqDb::getBuiltinFallbackEntries();
        }
        detectedAutoEqIdx_ = AutoEqDb::detectMatchingHeadphone(devName, autoEqEntries_);
    }

    if (!forceOnline && autoEqOnlineLoaded_) return;
    if (autoEqLoading_.exchange(true)) return;
    if (autoEqThread_.joinable()) autoEqThread_.join();

    autoEqThread_ = std::thread([this, forceOnline, devName]() {
        std::vector<AutoEqEntry> loaded;
        bool ok = AutoEqDb::loadOrFetchIndex(loaded, forceOnline);
        {
            std::lock_guard<std::mutex> lk(autoEqMutex_);
            if (ok && !loaded.empty()) {
                autoEqEntries_ = std::move(loaded);
                autoEqOnlineLoaded_ = (autoEqEntries_.size() > 50);
                detectedAutoEqIdx_ = AutoEqDb::detectMatchingHeadphone(devName, autoEqEntries_);
            }
        }
        autoEqLoading_.store(false);
    });
}

void TrayApp::applyAutoEqSelection(const AutoEqEntry& entry) {
    const bool en = (config_.language == AppLang::EnUS);
    EqProfile normalEq;
    std::string err;
    if (!AutoEqDb::fetchProfile(entry, normalEq, err)) {
        noticePopupText_ = en ? ("Failed to download AutoEq profile (" + err + "). Using Klara default presets.")
                              : ("下载该耳机 AutoEq 曲线失败（" + err + "），已保留原有预设。");
        openNoticeModal_ = true;
        return;
    }

    std::wstring stem = AutoEqDb::makeSafeFileStem(entry.displayName);
    std::wstring normName = stem + L"_normal.txt";
    std::wstring gameName = stem + L"_game.txt";
    normalEq.fileName = normName;
    EqProfile gameEq = AutoEqDb::deriveGameEqFromNormal(normalEq, gameName);

    namespace fs = std::filesystem;
    fs::path dir(eapo_.localProfilesDir());
    bool okN = normalEq.saveToFile((dir / normName).wstring());
    bool okG = gameEq.saveToFile((dir / gameName).wstring());
    if (!okN || !okG) {
        noticePopupText_ = en ? "Failed to save EQ profile files to eq_profiles\\."
                              : "保存 EQ 配置文件到 eq_profiles\\ 失败。";
        openNoticeModal_ = true;
        return;
    }

    config_.normalEqFile = normName;
    config_.gameEqFile = gameName;
    persistCurrentDeviceEqBinding();
    refreshEqProfiles();
    saveConfig();
    evaluateEqState(true);
    loadProfileIntoEditor(isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile);

    std::string normU = ConfigStore::wideToUtf8(normName);
    std::string gameU = ConfigStore::wideToUtf8(gameName);
    noticePopupText_ = en
        ? ("Imported " + entry.displayName + " (" + entry.source + ")!\nNormal EQ: " + normU + "\nAuto-Derived Game EQ: " + gameU)
        : ("已成功导入 " + entry.displayName + "（" + entry.source + "）！\n日常 EQ：" + normU + "\n自动衍生游戏 EQ：" + gameU + "\n（已自动防爆音，峰值增益 ≤ -0.1 dB）");
    openNoticeModal_ = true;
}

void TrayApp::exportFullConfig() {
    const bool en = (config_.language == AppLang::EnUS);
    wchar_t fileBuf[MAX_PATH] = L"Klara_Backup.klara";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Klara Config Bundle (*.klara)\0*.klara\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"klara";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = en ? L"Export Full Klara Config" : L"导出 Klara 全套配置（含 EQ 与麦克风参数）";
    if (!GetSaveFileNameW(&ofn)) return;

    saveConfig();
    if (ConfigStore::exportBundle(config_, eapo_.localProfilesDir(), fileBuf)) {
        noticePopupText_ = en ? ("Exported Klara config to:\n" + ConfigStore::wideToUtf8(fileBuf))
                              : ("已成功导出全套 Klara 配置：\n" + ConfigStore::wideToUtf8(fileBuf));
    } else {
        noticePopupText_ = en ? "Export failed. Please check write permission for the target path."
                              : "导出失败，请检查目标路径是否可写。";
    }
    openNoticeModal_ = true;
}

void TrayApp::importFullConfig() {
    const bool en = (config_.language == AppLang::EnUS);
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Klara Config Bundle (*.klara)\0*.klara\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = en ? L"Import Full Klara Config" : L"导入 Klara 全套配置文件 (.klara)";
    if (!GetOpenFileNameW(&ofn)) return;

    if (ConfigStore::importBundle(config_, eapo_.localProfilesDir(), fileBuf)) {
        refreshEqProfiles();
        refreshAudioDevices();
        themeDirty_ = true;
        pushDspParams();
        evaluateEqState(true);
        loadProfileIntoEditor(isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile);
        addOrUpdateTrayIcon();
        noticePopupText_ = en ? "Imported Klara configuration and applied immediately!"
                              : "已成功导入全套 Klara 配置并立即生效！";
    } else {
        noticePopupText_ = en ? "Import failed: invalid or corrupted .klara bundle."
                              : "导入失败：所选 .klara 配置文件格式无效或已损坏。";
    }
    openNoticeModal_ = true;
}

void TrayApp::markVoiceCustom() {
    config_.voicePresetIdx = 5;
    config_.customColorX = config_.colorX;
    config_.customColorY = config_.colorY;
    config_.customWarmth = config_.warmthAmount;
    config_.customDeEsser = config_.deEsserAmount;
    config_.customComp = config_.compAmount;
}

void TrayApp::clearGameIconCache() {
    for (auto& kv : gameIconCache_) {
        if (kv.second) kv.second->Release();
    }
    gameIconCache_.clear();
}

void TrayApp::cacheIconFromHicon(const std::wstring& exeLower, HICON hIcon) {
    if (!d3dDevice_ || exeLower.empty() || !hIcon) return;
    std::vector<uint8_t> rgba;
    if (!extractHiconToRgba32(hIcon, rgba) || rgba.size() != 32 * 32 * 4) return;

    // Persist 4KB icon cache under %APPDATA%\Klara\icons\<exe>_v3.rgba
    std::error_code ec;
    std::filesystem::path iconDir = std::filesystem::path(ConfigStore::getConfigFilePath()).parent_path() / L"icons";
    std::filesystem::create_directories(iconDir, ec);
    std::ofstream out(iconDir / (exeLower + L"_v3.rgba"), std::ios::binary | std::ios::trunc);
    if (out.is_open()) out.write(reinterpret_cast<const char*>(rgba.data()), rgba.size());

    // Upload to DX11 texture
    D3D11_TEXTURE2D_DESC td{};
    td.Width = 32; td.Height = 32; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{rgba.data(), 32 * 4, 0};

    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(d3dDevice_->CreateTexture2D(&td, &sd, &tex)) && tex) {
        ID3D11ShaderResourceView* srv = nullptr;
        if (SUCCEEDED(d3dDevice_->CreateShaderResourceView(tex, nullptr, &srv)) && srv) {
            auto it = gameIconCache_.find(exeLower);
            if (it != gameIconCache_.end() && it->second) it->second->Release();
            gameIconCache_[exeLower] = srv;
        }
        tex->Release();
    }
}

void TrayApp::cacheIconFromExePath(const std::wstring& exeLower, const std::wstring& fullExePath) {
    std::wstring normPath = fullExePath;
    std::replace(normPath.begin(), normPath.end(), L'/', L'\\');
    std::wstring low = ConfigStore::toLower(normPath);

    // Direct 32x32 native load for .ico files (Riot Games / Steam official game icons!)
    if (low.size() >= 4 && low.substr(low.size() - 4) == L".ico") {
        HICON hIco = static_cast<HICON>(LoadImageW(nullptr, normPath.c_str(), IMAGE_ICON, 32, 32, LR_LOADFROMFILE));
        if (hIco) {
            cacheIconFromHicon(exeLower, hIco);
            DestroyIcon(hIco);
            return;
        }
    }

    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(normPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
        cacheIconFromHicon(exeLower, sfi.hIcon);
        DestroyIcon(sfi.hIcon);
    }
}

ID3D11ShaderResourceView* TrayApp::getOrLoadGameIcon(const std::wstring& exeLower) {
    std::wstring key = ConfigStore::toLower(exeLower);
    auto it = gameIconCache_.find(key);
    if (it != gameIconCache_.end()) return it->second;

    // Insert nullptr sentinel first so we only try disk/registry lookup once per session
    gameIconCache_[key] = nullptr;

    auto loadRgbaFile = [&](const std::filesystem::path& p) -> bool {
        std::ifstream in(p, std::ios::binary);
        if (!in.is_open() || !d3dDevice_) return false;
        std::vector<uint8_t> rgba(32 * 32 * 4);
        in.read(reinterpret_cast<char*>(rgba.data()), rgba.size());
        if (in.gcount() != static_cast<std::streamsize>(rgba.size())) return false;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = 32; td.Height = 32; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA sd{rgba.data(), 32 * 4, 0};
        ID3D11Texture2D* tex = nullptr;
        if (SUCCEEDED(d3dDevice_->CreateTexture2D(&td, &sd, &tex)) && tex) {
            ID3D11ShaderResourceView* srv = nullptr;
            if (SUCCEEDED(d3dDevice_->CreateShaderResourceView(tex, nullptr, &srv)) && srv) {
                gameIconCache_[key] = srv;
            }
            tex->Release();
        }
        return gameIconCache_[key] != nullptr;
    };

    const std::filesystem::path iconDir = std::filesystem::path(ConfigStore::getConfigFilePath()).parent_path() / L"icons";

    // 1. Try fresh v3 disk cache
    if (loadRgbaFile(iconDir / (key + L"_v3.rgba"))) return gameIconCache_[key];

    // 2. Passive registry + Steam library lookup (normalized backslashes + direct .ico loader — ZERO OpenProcess!)
    std::wstring regExe = findExeIconPathInRegistry(key);
    if (!regExe.empty()) {
        cacheIconFromExePath(key, regExe);
        if (gameIconCache_[key]) return gameIconCache_[key];
    }

    // 3. Fallback: preserve previously captured real window icons (e.g. Apex Legends) from legacy cache
    if (key.find(L"valorant") == std::wstring::npos && key.find(L"overwatch") == std::wstring::npos) {
        if (loadRgbaFile(iconDir / (key + L".rgba"))) return gameIconCache_[key];
    }

    return nullptr;
}

void TrayApp::refreshApoStatus() {
    apoEndpoints_ = KlaraApoInstaller::enumerateRenderEndpoints();
    apoStatus_ = KlaraApoInstaller::queryStatus();
}

void TrayApp::persistCurrentDeviceEqBinding() {
    if (activeOutputGuid_.empty()) return;
    std::wstring lowGuid = ConfigStore::toLower(activeOutputGuid_);
    config_.deviceEqBindings[lowGuid] = DeviceEqBinding{config_.normalEqFile, config_.gameEqFile};
}

void TrayApp::syncActiveOutputDevice(bool loadSavedBinding) {
    std::wstring defGuid;
    for (const auto& ep : apoEndpoints_) {
        if (ep.isDefault && !WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) {
            defGuid = ep.guid;
            break;
        }
    }
    if (defGuid.empty()) {
        for (const auto& ep : apoEndpoints_) {
            if (ep.isDefault) { defGuid = ep.guid; break; }
        }
    }
    if (defGuid.empty() || ConfigStore::toLower(defGuid) == ConfigStore::toLower(activeOutputGuid_)) {
        return;
    }

    const bool hadPrev = !activeOutputGuid_.empty();
    if (hadPrev) {
        persistCurrentDeviceEqBinding();
    }
    activeOutputGuid_ = defGuid;

    if (!loadSavedBinding) return;

    auto profileExists = [&](const std::wstring& fn) {
        for (const auto& p : eqProfiles_) {
            if (ConfigStore::toLower(p) == ConfigStore::toLower(fn)) return true;
        }
        return false;
    };

    std::wstring lowGuid = ConfigStore::toLower(defGuid);
    auto it = config_.deviceEqBindings.find(lowGuid);
    if (it != config_.deviceEqBindings.end()) {
        if (!it->second.normalEq.empty() && profileExists(it->second.normalEq)) config_.normalEqFile = it->second.normalEq;
        if (!it->second.gameEq.empty() && profileExists(it->second.gameEq)) config_.gameEqFile = it->second.gameEq;
    } else if (hadPrev) {
        // Brand-new playback device never configured before -> default cleanly to Klara_normal / Klara_game
        if (profileExists(L"Klara_normal.txt")) config_.normalEqFile = L"Klara_normal.txt";
        if (profileExists(L"Klara_game.txt")) config_.gameEqFile = L"Klara_game.txt";
        persistCurrentDeviceEqBinding();
    } else {
        persistCurrentDeviceEqBinding();
    }

    saveConfig();
    if (!hasUnsavedPasteDraft_) {
        const std::wstring& activeFile = isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile;
        if (!activeFile.empty()) loadProfileIntoEditor(activeFile);
    }
}

TrayApp::GlobalUndoSnapshot TrayApp::captureGlobalSnapshot() const {
    GlobalUndoSnapshot s;
    s.eq = editorEq_;
    s.hasUnsavedDraft = hasUnsavedPasteDraft_;
    s.draftName = pasteDraftSuggestedName_;
    s.aiDenoiseEnabled = config_.aiDenoiseEnabled;
    s.aiEngine = config_.aiEngine;
    s.gameLightweightMic = config_.gameLightweightMic;
    s.aiDenoiseStrength = config_.aiDenoiseStrength;
    s.vadGateThreshold = config_.vadGateThreshold;
    s.dereverbAmount = config_.dereverbAmount;
    s.inputGainDb = config_.inputGainDb;
    s.voiceFxEnabled = config_.voiceFxEnabled;
    s.voicePresetIdx = config_.voicePresetIdx;
    s.voiceMasterIntensity = voiceMasterIntensity_;
    s.colorX = config_.colorX;
    s.colorY = config_.colorY;
    s.warmthAmount = config_.warmthAmount;
    s.deEsserAmount = config_.deEsserAmount;
    s.compAmount = config_.compAmount;
    s.funVoiceMode = config_.funVoiceMode;
    s.funVoiceAmount = config_.funVoiceAmount;
    return s;
}

void TrayApp::restoreGlobalSnapshot(const GlobalUndoSnapshot& s) {
    editorEq_ = s.eq;
    hasUnsavedPasteDraft_ = s.hasUnsavedDraft;
    pasteDraftSuggestedName_ = s.draftName;
    if (selectedBandIdx_ >= static_cast<int>(editorEq_.bands.size())) {
        selectedBandIdx_ = -99;
    }
    config_.aiDenoiseEnabled = s.aiDenoiseEnabled;
    config_.aiEngine = s.aiEngine;
    config_.gameLightweightMic = s.gameLightweightMic;
    config_.aiDenoiseStrength = s.aiDenoiseStrength;
    config_.vadGateThreshold = s.vadGateThreshold;
    config_.dereverbAmount = s.dereverbAmount;
    config_.inputGainDb = s.inputGainDb;
    config_.voiceFxEnabled = s.voiceFxEnabled;
    config_.voicePresetIdx = s.voicePresetIdx;
    voiceMasterIntensity_ = s.voiceMasterIntensity;
    config_.colorX = s.colorX;
    config_.colorY = s.colorY;
    config_.warmthAmount = s.warmthAmount;
    config_.deEsserAmount = s.deEsserAmount;
    config_.compAmount = s.compAmount;
    config_.funVoiceMode = s.funVoiceMode;
    config_.funVoiceAmount = s.funVoiceAmount;

    inlineEditCol_ = -99;
    editorDirty_ = true;
    editorPreviewPending_ = true;
    pushDspParams();
    saveConfig();
    livePreviewEditorEq();
    saveEqDraftCache();
}

void TrayApp::loadProfileIntoEditor(const std::wstring& fileName) {
    namespace fs = std::filesystem;
    fs::path full = fs::path(eapo_.localProfilesDir()) / fileName;
    if (!EqProfile::loadFromFile(full.wstring(), editorEq_)) {
        editorEq_ = EqProfile::makeDefaultFlat(fileName);
    }
    selectedBandIdx_ = -99; // Clean unselected state on open until user clicks a band!
    editorDirty_ = false;
    editorPreviewPending_ = false;
    undoStack_.clear();
    redoStack_.clear();
}

void TrayApp::pushEqUndoSnapshot() {
    undoStack_.push_back(captureGlobalSnapshot());
    if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

bool TrayApp::undoEqEdit() {
    if (undoStack_.empty()) return false;
    redoStack_.push_back(captureGlobalSnapshot());
    GlobalUndoSnapshot prev = std::move(undoStack_.back());
    undoStack_.pop_back();
    restoreGlobalSnapshot(prev);
    return true;
}

bool TrayApp::redoEqEdit() {
    if (redoStack_.empty()) return false;
    undoStack_.push_back(captureGlobalSnapshot());
    GlobalUndoSnapshot next = std::move(redoStack_.back());
    redoStack_.pop_back();
    restoreGlobalSnapshot(next);
    return true;
}

void TrayApp::sortEqBandsKeepSelection() {
    if (editorEq_.bands.size() <= 1) return;
    const int n = static_cast<int>(editorEq_.bands.size());
    std::vector<int> order(n);
    for (int i = 0; i < n; ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return editorEq_.bands[a].freqHz < editorEq_.bands[b].freqHz;
    });
    std::vector<EqBand> sorted;
    sorted.reserve(n);
    int newSel = selectedBandIdx_;
    for (int i = 0; i < n; ++i) {
        sorted.push_back(editorEq_.bands[order[i]]);
        if (order[i] == selectedBandIdx_) newSel = i;
    }
    editorEq_.bands = std::move(sorted);
    selectedBandIdx_ = newSel;
}

void TrayApp::refreshClipboardEqAvailability() {
    DWORD seq = GetClipboardSequenceNumber();
    if (seq == lastClipboardSeq_) return;
    lastClipboardSeq_ = seq;
    clipboardHasValidEq_ = false;

    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return;
    if (!OpenClipboard(hwnd_)) return;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* wstr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (wstr) {
            std::wstring s(wstr, wcsnlen(wstr, 4096));
            GlobalUnlock(hData);
            if (s.find(L"Filter") != std::wstring::npos &&
                s.find(L"Fc") != std::wstring::npos &&
                s.find(L"Hz") != std::wstring::npos) {
                clipboardHasValidEq_ = true;
            }
        }
    }
    CloseClipboard();
}

void TrayApp::livePreviewEditorEq() {
    if (isEqBypassed_) return;
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1) << "Preamp: " << editorEq_.preampDb << " dB\r\n";
    for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
        const auto& b = editorEq_.bands[i];
        ss << "Filter " << (i + 1) << ": " << (b.enabled ? "ON" : "OFF") << " "
           << EqProfile::filterTypeCode(b.type) << " Fc "
           << std::setprecision(b.freqHz < 100.0f ? 1 : 0) << b.freqHz << " Hz";
        if (b.type == EqFilterType::PK || b.type == EqFilterType::LS || b.type == EqFilterType::HS) {
            ss << " Gain " << std::setprecision(1) << b.gainDb << " dB";
        }
        ss << " Q " << std::setprecision(2) << b.q << "\r\n";
    }
    std::wstring err;
    if (!eapo_.applyLiveContent(editorEq_.fileName, ss.str(), config_.language == AppLang::EnUS, err)) {
        lastErrorText_ = err;
    } else {
        lastErrorText_.clear();
    }
}

void TrayApp::saveEditorEq(const std::wstring& targetName) {
    if (targetName.empty()) return;
    namespace fs = std::filesystem;
    fs::path full = fs::path(eapo_.localProfilesDir()) / targetName;
    const bool wasDraft = hasUnsavedPasteDraft_;
    editorEq_.fileName = targetName;
    if (editorEq_.saveToFile(full.wstring())) {
        editorDirty_ = false;
        editorPreviewPending_ = false;
        clearEqDraftCache();
        if (wasDraft) {
            const bool editingGameSlot = (config_.eqMode == EqSwitchMode::ForceGame) ||
                                         (config_.eqMode == EqSwitchMode::Auto && isGameModeActive_);
            if (editingGameSlot) config_.gameEqFile = targetName;
            else config_.normalEqFile = targetName;
            persistCurrentDeviceEqBinding();
            saveConfig();
        }
        refreshEqProfiles();
        std::wstring err;
        const std::wstring& activeFile = isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile;
        if (!isEqBypassed_ && ConfigStore::toLower(activeFile) == ConfigStore::toLower(targetName)) {
            eapo_.applyLocalProfile(targetName, config_.language == AppLang::EnUS, err, true);
        }
    }
}

bool TrayApp::tryPasteEqFromClipboard(bool showErrorNotice) {
    const bool en = (config_.language == AppLang::EnUS);
    if (!OpenClipboard(hwnd_)) return false;
    std::string clipUtf8;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* wstr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (wstr) {
            clipUtf8 = ConfigStore::wideToUtf8(wstr);
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();

    if (clipUtf8.empty()) {
        if (showErrorNotice) {
            noticePopupText_ = en ? "Clipboard is empty." : "剪贴板为空，请先复制 Equalizer APO 参数文本。";
            openNoticeModal_ = true;
        }
        return false;
    }

    EqProfile parsed;
    parsed.preampDb = 0.0f;
    std::string suggested;
    std::istringstream iss(clipUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        line = line.substr(first);
        if (line[0] == '#') {
            if (suggested.empty()) {
                std::string comment = line.substr(1);
                size_t c1 = comment.find_first_not_of(" \t-");
                if (c1 != std::string::npos) {
                    comment = comment.substr(c1);
                    size_t dotTxt = comment.find(".txt");
                    if (dotTxt != std::string::npos) comment = comment.substr(0, dotTxt + 4);
                    else {
                        size_t sep = comment.find(" - ");
                        if (sep != std::string::npos) comment = comment.substr(0, sep);
                    }
                    // Strip invalid filename chars
                    std::string clean;
                    for (char ch : comment) {
                        if (ch == '\\' || ch == '/' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
                            clean.push_back('_');
                        else clean.push_back(ch);
                    }
                    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
                    if (!clean.empty()) suggested = clean;
                }
            }
            continue;
        }
        if (line.rfind("Preamp:", 0) == 0) {
            float v = 0.0f;
            if (std::sscanf(line.c_str() + 7, "%f", &v) == 1) {
                parsed.preampDb = std::clamp(std::round(v * 10.0f) / 10.0f, -15.0f, 15.0f);
            }
            continue;
        }
        if (line.rfind("Filter", 0) == 0) {
            size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::istringstream fs(line.substr(colon + 1));
            std::string tok;
            EqBand b;
            bool hasFc = false;
            while (fs >> tok) {
                if (tok == "ON") b.enabled = true;
                else if (tok == "OFF") b.enabled = false;
                else if (tok == "PK") b.type = EqFilterType::PK;
                else if (tok == "LS" || tok == "LSC") b.type = EqFilterType::LS;
                else if (tok == "HS" || tok == "HSC") b.type = EqFilterType::HS;
                else if (tok == "LP" || tok == "LPQ") b.type = EqFilterType::LP;
                else if (tok == "HP" || tok == "HPQ") b.type = EqFilterType::HP;
                else if (tok == "Fc") { if (fs >> b.freqHz) hasFc = true; }
                else if (tok == "Gain") { fs >> b.gainDb; }
                else if (tok == "Q") { fs >> b.q; }
            }
            if (hasFc) {
                b.freqHz = std::clamp(b.freqHz, 20.0f, 20000.0f);
                b.gainDb = std::clamp(std::round(b.gainDb * 10.0f) / 10.0f, -15.0f, 15.0f);
                b.q = std::clamp(b.q, 0.2f, 10.0f);
                parsed.bands.push_back(b);
            }
        }
    }

    if (parsed.bands.empty()) {
        if (showErrorNotice) {
            noticePopupText_ = en ? "No valid Equalizer APO Filter lines found in clipboard."
                                  : "剪贴板中未检测到有效的 EQ 参数（需包含 Filter ... Fc ... Hz 行）。";
            openNoticeModal_ = true;
        }
        return false;
    }

    if (parsed.bands.size() > 12) parsed.bands.resize(12);
    if (suggested.empty()) suggested = "pasted_eq.txt";
    if (suggested.size() < 4 || suggested.substr(suggested.size() - 4) != ".txt") suggested += ".txt";

    pushEqUndoSnapshot();
    pasteDraftSuggestedName_ = ConfigStore::utf8ToWide(suggested);
    parsed.fileName = pasteDraftSuggestedName_;
    editorEq_ = std::move(parsed);
    selectedBandIdx_ = 0;
    sortEqBandsKeepSelection();
    hasUnsavedPasteDraft_ = true;
    editorDirty_ = true;
    editorPreviewPending_ = true;
    saveEqDraftCache();
    livePreviewEditorEq();
    return true;
}

void TrayApp::saveEqDraftCache() {
    namespace fs = std::filesystem;
    fs::path draftPath = fs::path(ConfigStore::getConfigFilePath()).parent_path() / L"eq_draft.txt";
    std::error_code ec;
    fs::create_directories(draftPath.parent_path(), ec);
    std::ofstream out(draftPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    std::wstring baseName = hasUnsavedPasteDraft_
        ? (pasteDraftSuggestedName_.empty() ? editorEq_.fileName : pasteDraftSuggestedName_)
        : editorEq_.fileName;
    out << "# klara_draft|" << (hasUnsavedPasteDraft_ ? "1" : "0") << "|" << ConfigStore::wideToUtf8(baseName) << "\r\n";
    out << std::fixed << std::setprecision(1) << "Preamp: " << editorEq_.preampDb << " dB\r\n";
    for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
        const auto& b = editorEq_.bands[i];
        out << "Filter " << (i + 1) << ": " << (b.enabled ? "ON" : "OFF") << " "
            << EqProfile::filterTypeCode(b.type) << " Fc "
            << std::setprecision(b.freqHz < 100.0f ? 1 : 0) << b.freqHz << " Hz";
        if (b.type == EqFilterType::PK || b.type == EqFilterType::LS || b.type == EqFilterType::HS) {
            out << " Gain " << std::setprecision(1) << b.gainDb << " dB";
        }
        out << " Q " << std::setprecision(2) << b.q << "\r\n";
    }
}

void TrayApp::loadEqDraftCacheIfAny() {
    namespace fs = std::filesystem;
    fs::path dir = fs::path(ConfigStore::getConfigFilePath()).parent_path();
    fs::path draftPath = dir / L"eq_draft.txt";
    if (!fs::exists(draftPath)) {
        // Legacy paste_draft.txt compatibility
        draftPath = dir / L"paste_draft.txt";
        if (!fs::exists(draftPath)) return;
    }

    std::ifstream in(draftPath, std::ios::binary);
    if (!in.is_open()) return;
    std::string firstLine;
    std::getline(in, firstLine);
    if (!firstLine.empty() && firstLine.back() == '\r') firstLine.pop_back();
    in.close();

    EqProfile loaded;
    if (!EqProfile::loadFromFile(draftPath.wstring(), loaded) || loaded.bands.empty()) return;

    bool isPaste = true;
    std::wstring origName = L"pasted_eq.txt";
    const std::string tag = "# klara_draft|";
    if (firstLine.rfind(tag, 0) == 0) {
        std::string rest = firstLine.substr(tag.size());
        size_t sep = rest.find('|');
        if (sep != std::string::npos) {
            isPaste = (rest.substr(0, sep) == "1");
            std::string nm = rest.substr(sep + 1);
            if (!nm.empty()) origName = ConfigStore::utf8ToWide(nm);
        }
    } else if (firstLine.size() > 2 && firstLine[0] == '#') {
        std::string nm = firstLine.substr(1);
        size_t s1 = nm.find_first_not_of(" \t");
        if (s1 != std::string::npos) origName = ConfigStore::utf8ToWide(nm.substr(s1));
    }

    hasUnsavedPasteDraft_ = isPaste;
    pasteDraftSuggestedName_ = isPaste ? origName : L"";
    loaded.fileName = origName;
    editorEq_ = std::move(loaded);
    selectedBandIdx_ = -99;
    editorDirty_ = true;
    editorPreviewPending_ = true;
}

void TrayApp::clearEqDraftCache() {
    hasUnsavedPasteDraft_ = false;
    pasteDraftSuggestedName_.clear();
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::path(ConfigStore::getConfigFilePath()).parent_path();
    fs::remove(dir / L"eq_draft.txt", ec);
    fs::remove(dir / L"paste_draft.txt", ec);
}

void TrayApp::resetEditorToSavedFile() {
    pushEqUndoSnapshot();
    const bool wasPaste = hasUnsavedPasteDraft_;
    const std::wstring restoreName = wasPaste
        ? (isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile)
        : editorEq_.fileName;
    clearEqDraftCache();
    if (!restoreName.empty()) {
        namespace fs = std::filesystem;
        fs::path full = fs::path(eapo_.localProfilesDir()) / restoreName;
        if (!EqProfile::loadFromFile(full.wstring(), editorEq_)) {
            editorEq_ = EqProfile::makeDefaultFlat(restoreName);
        }
    }
    selectedBandIdx_ = -99;
    editorDirty_ = false;
    editorPreviewPending_ = false;
    evaluateEqState(true);
}

void TrayApp::setHearingImeSuppressed(bool suppress) {
    if (!hwnd_) return;
    if (suppress) {
        if (!hearingImeSuppressed_) {
            savedHearingHimc_ = ImmAssociateContext(hwnd_, nullptr);
            hearingImeSuppressed_ = true;
        }
    } else {
        if (hearingImeSuppressed_) {
            ImmAssociateContext(hwnd_, savedHearingHimc_);
            savedHearingHimc_ = nullptr;
            hearingImeSuppressed_ = false;
        }
    }
}

void TrayApp::deleteEditorEq() {
    if (eqProfiles_.size() <= 1 || editorEq_.fileName.empty()) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove(fs::path(eapo_.localProfilesDir()) / editorEq_.fileName, ec);
    refreshEqProfiles();
    if (!eqProfiles_.empty()) {
        loadProfileIntoEditor(eqProfiles_.front());
        evaluateEqState(true);
    }
}

void TrayApp::refreshEqProfiles() {
    eqProfiles_ = eapo_.listLocalProfileFiles();
    auto existsInList = [&](const std::wstring& name) {
        for (const auto& p : eqProfiles_) {
            if (ConfigStore::toLower(p) == ConfigStore::toLower(name)) return true;
        }
        return false;
    };
    if (!eqProfiles_.empty()) {
        if (!existsInList(config_.normalEqFile)) config_.normalEqFile = eqProfiles_.front();
        if (!existsInList(config_.gameEqFile)) config_.gameEqFile = eqProfiles_.back();
    }
}

void TrayApp::refreshAudioDevices() {
    captureDevices_ = WasapiRouter::enumerateDevices(true);
    renderDevices_ = WasapiRouter::enumerateDevices(false);
    virtualRenderDevices_.clear();
    for (const auto& d : renderDevices_) {
        if (d.isVirtual || WasapiRouter::isVirtualAudioDeviceName(d.name)) virtualRenderDevices_.push_back(d);
    }

    auto hasId = [](const std::vector<AudioDeviceInfo>& list, const std::wstring& id) {
        for (const auto& d : list) if (d.id == id) return true;
        return false;
    };
    if (!hasId(captureDevices_, config_.captureDeviceId)) {
        config_.captureDeviceId.clear();
        for (const auto& d : captureDevices_) {
            if (!d.isVirtual && !WasapiRouter::isVirtualAudioDeviceName(d.name)) { config_.captureDeviceId = d.id; break; }
        }
        if (config_.captureDeviceId.empty() && !captureDevices_.empty()) config_.captureDeviceId = captureDevices_.front().id;
    }
    if (!config_.renderDeviceId.empty() && !hasId(virtualRenderDevices_, config_.renderDeviceId)) {
        config_.renderDeviceId.clear();
    }
    if (config_.renderDeviceId.empty() && !virtualRenderDevices_.empty()) {
        config_.renderDeviceId = virtualRenderDevices_.front().id;
    }
    if (!hasId(renderDevices_, config_.monitorDeviceId)) {
        config_.monitorDeviceId.clear();
        for (const auto& d : renderDevices_) {
            if (!d.isVirtual && !WasapiRouter::isVirtualAudioDeviceName(d.name)) { config_.monitorDeviceId = d.id; break; }
        }
        if (config_.monitorDeviceId.empty() && !renderDevices_.empty()) config_.monitorDeviceId = renderDevices_.front().id;
    }
}

void TrayApp::pushDspParams() {
    auto& p = router_.dsp().params();
    p.aiDenoiseEnabled.store(config_.aiDenoiseEnabled);
    p.aiEngine.store(static_cast<int>(config_.aiEngine));
    const bool ecoNow = config_.gameLightweightMic && (isAnyGameRunning_ || config_.eqMode == EqSwitchMode::ForceGame);
    p.forceLightweightRnnoise.store(ecoNow);
    p.aiDenoiseStrength.store(config_.aiDenoiseStrength);
    p.vadGateThreshold.store(config_.vadGateThreshold);
    p.dereverbAmount.store(config_.dereverbAmount);
    p.inputGainDb.store(config_.inputGainDb);
    p.voiceFxEnabled.store(config_.voiceFxEnabled);
    p.colorX.store(config_.colorX);
    p.colorY.store(config_.colorY);
    p.warmthAmount.store(config_.warmthAmount);
    p.deEsserAmount.store(config_.deEsserAmount);
    p.compAmount.store(config_.compAmount);
    p.funVoiceMode.store(static_cast<int>(config_.funVoiceMode));
    p.funVoiceAmount.store(config_.funVoiceAmount);
}

void TrayApp::evaluateEqState(bool forceApply) {
    const bool isEn = (config_.language == AppLang::EnUS);

    // Only scan process snapshot if Auto EQ OR Game-Eco Mic auto-switch needs to know whether a game is running!
    std::wstring matchedGame;
    const bool needGameScan = !config_.gameProcesses.empty() &&
                              (config_.eqMode == EqSwitchMode::Auto ||
                               (config_.gameLightweightMic && config_.aiEngine == AiDenoiseEngine::DeepFilterNet3));
    if (needGameScan) {
        matchedGame = ProcessMonitor::findRunningGame(config_.gameProcesses);
    }
    const bool prevGameRunning = isAnyGameRunning_;
    isAnyGameRunning_ = !matchedGame.empty();
    if (isAnyGameRunning_ != prevGameRunning || forceApply) {
        pushDspParams();
    }

    if (config_.eqMode == EqSwitchMode::Off) {
        const bool stateChanged = !isEqBypassed_ || isGameModeActive_ || !activeGameName_.empty();
        isEqBypassed_ = true;
        isGameModeActive_ = false;
        activeGameName_.clear();
        if (forceApply || stateChanged) {
            std::wstring err;
            if (!eapo_.applyBypass(isEn, err)) lastErrorText_ = err;
            else lastErrorText_.clear();
            addOrUpdateTrayIcon();
        }
        return;
    }

    bool wantGame = false;
    if (config_.eqMode == EqSwitchMode::ForceGame) wantGame = true;
    else if (config_.eqMode == EqSwitchMode::ForceNormal) wantGame = false;
    else wantGame = isAnyGameRunning_;

    const bool stateChanged = isEqBypassed_ || (wantGame != isGameModeActive_) || (matchedGame != activeGameName_);
    isEqBypassed_ = false;
    isGameModeActive_ = wantGame;
    activeGameName_ = matchedGame;

    const std::wstring& targetFile = wantGame ? config_.gameEqFile : config_.normalEqFile;
    if (forceApply || stateChanged) {
        const bool applyCachedDraft = (hasUnsavedPasteDraft_ && !wantGame) ||
            (editorDirty_ && !targetFile.empty() &&
             ConfigStore::toLower(editorEq_.fileName) == ConfigStore::toLower(targetFile));
        if (applyCachedDraft) {
            livePreviewEditorEq();
        } else if (!targetFile.empty()) {
            std::wstring err;
            if (!eapo_.applyLocalProfile(targetFile, isEn, err, forceApply)) lastErrorText_ = err;
            else lastErrorText_.clear();
            if ((stateChanged || forceApply) && !editorDirty_ && !hasUnsavedPasteDraft_ &&
                ConfigStore::toLower(editorEq_.fileName) != ConfigStore::toLower(targetFile)) {
                loadProfileIntoEditor(targetFile);
            }
        }
        addOrUpdateTrayIcon();
    }
}

void TrayApp::toggleMicEngine(bool enable) {
    const bool en = (config_.language == AppLang::EnUS);
    if (enable) {
        std::wstring err;
        if (router_.start(config_.captureDeviceId, config_.renderDeviceId,
                          config_.monitorEnabled, config_.monitorDeviceId,
                          config_.inputChannelMode, en, err)) {
            config_.micAutoStart = !config_.renderDeviceId.empty();
            lastErrorText_.clear();
        } else {
            config_.micAutoStart = false;
            noticePopupText_ = ConfigStore::wideToUtf8(err);
            openNoticeModal_ = true;
        }
    } else {
        router_.stop();
        config_.micAutoStart = false;
        config_.monitorEnabled = false;
    }
    saveConfig();
    addOrUpdateTrayIcon();
}

void TrayApp::applyVoicePreset(int idx, float x, float y, float warmth, float deEsser, float comp) {
    config_.voiceFxEnabled = true;
    config_.voicePresetIdx = idx;
    config_.colorX = x;
    config_.colorY = y;
    config_.warmthAmount = warmth;
    config_.deEsserAmount = deEsser;
    config_.compAmount = comp;
    pushDspParams();
    saveConfig();
}

void TrayApp::addGameProcess(const std::wstring& exeName) {
    std::wstring lower = ConfigStore::toLower(exeName);
    if (lower.empty()) return;
    if (std::find(config_.gameProcesses.begin(), config_.gameProcesses.end(), lower) == config_.gameProcesses.end()) {
        config_.gameProcesses.push_back(lower);
        std::sort(config_.gameProcesses.begin(), config_.gameProcesses.end());
        saveConfig();
        evaluateEqState(true);
    }
}

void TrayApp::browseExeFile() {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = (config_.language == AppLang::EnUS) ? L"Select Game Executable (.exe)" : L"选择游戏可执行文件 (.exe)";
    if (GetOpenFileNameW(&ofn)) {
        std::wstring exeName = std::filesystem::path(fileBuf).filename().wstring();
        cacheIconFromExePath(ConfigStore::toLower(exeName), fileBuf);
        addGameProcess(exeName);
    }
}

void TrayApp::saveConfig() {
    ConfigStore::save(config_);
}

void TrayApp::hideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
    // Completely release DX11 device & SwapChain so NVIDIA driver / ShadowPlay threads exit & GPU (C+G) drops to ZERO!
    releaseUiResources();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void TrayApp::showFromTray() {
    if (!imguiReady_) {
        ensureUiInitialized();
    }
    refreshApoStatus();
    const std::wstring prevGuid = activeOutputGuid_;
    syncActiveOutputDevice(true);
    if (ConfigStore::toLower(prevGuid) != ConfigStore::toLower(activeOutputGuid_)) {
        evaluateEqState(true);
    }
    if (!updateCheckedOnce_) {
        startUpdateCheckAsync(false);
    }
    // Pre-render a complete DX11 frame into the SwapChain BEFORE revealing the window -> ZERO white/black flicker!
    if (imguiReady_) {
        renderFrame();
    }
    ShowWindow(hwnd_, SW_SHOW);
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

HICON TrayApp::buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicRunning) {
    const int size = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = size;
    bi.bV5Height = -size;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC screenDc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP colorBmp = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, nullptr);

    if (bits) {
        auto* px = reinterpret_cast<uint32_t*>(bits);
        uint32_t bg = 0xFF0284DAu;
        if (activeEqVisual == EqSwitchMode::Off) bg = 0xFF6B7280u;
        else if (activeEqVisual == EqSwitchMode::ForceGame) bg = 0xFFF1610Eu;

        const uint32_t fg = 0xFFFFFFFFu;
        const uint32_t micDot = 0xFF22C55Eu;
        const float cx = 15.5f, cy = 15.5f;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                float dx = static_cast<float>(x) - cx;
                float dy = static_cast<float>(y) - cy;
                float r = std::sqrt(dx * dx + dy * dy);
                uint32_t col = 0x00000000u;

                if (r <= 14.5f) {
                    col = bg;
                    bool isBand = (y <= 17 && r >= 6.8f && r <= 9.6f);
                    bool isLeftCup = (x >= 6 && x <= 10 && y >= 15 && y <= 23);
                    bool isRightCup = (x >= 21 && x <= 25 && y >= 15 && y <= 23);
                    if (isBand || isLeftCup || isRightCup) col = fg;
                }
                if (isMicRunning) {
                    float mdx = static_cast<float>(x) - 25.0f;
                    float mdy = static_cast<float>(y) - 25.0f;
                    float mr = std::sqrt(mdx * mdx + mdy * mdy);
                    if (mr <= 5.2f) col = (mr <= 3.8f) ? micDot : 0xFF102018u;
                }
                px[y * size + x] = col;
            }
        }
    }

    ReleaseDC(nullptr, screenDc);
    ICONINFO ii{TRUE, 0, 0, maskBmp, colorBmp};
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(colorBmp);
    DeleteObject(maskBmp);
    return icon;
}

void TrayApp::addOrUpdateTrayIcon() {
    const bool en = (config_.language == AppLang::EnUS);
    EqSwitchMode vis = isEqBypassed_ ? EqSwitchMode::Off
                                     : (isGameModeActive_ ? EqSwitchMode::ForceGame : EqSwitchMode::ForceNormal);
    HICON newIcon = buildStatusIcon(vis, router_.isRunning());
    if (currentIcon_) DestroyIcon(currentIcon_);
    currentIcon_ = newIcon;

    SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(currentIcon_));
    SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(currentIcon_));

    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = currentIcon_;

    std::wstring eqPart = isEqBypassed_
        ? (en ? L"EQ Off" : L"原声(无EQ)")
        : ((isGameModeActive_ ? (en ? L"Game EQ" : L"游戏EQ") : (en ? L"Normal EQ" : L"一般EQ")) +
           std::wstring(L" (") + (isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile) + L")");
    std::wstring tip = L"Klara | " + eqPart + L" | Mic:" + (router_.isRunning() ? (en ? L"ON" : L"开") : (en ? L"OFF" : L"关"));
    if (tip.size() >= 127) tip.resize(127);
    wcscpy_s(nid_.szTip, tip.c_str());

    if (!trayAdded_) trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    else Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayApp::removeTrayIcon() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

void TrayApp::showTrayContextMenu() {
    const bool en = (config_.language == AppLang::EnUS);
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_OPEN_WINDOW, en ? L"Open Klara" : L"打开 Klara 主窗口");
    SetMenuDefaultItem(menu, IDM_OPEN_WINDOW, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::Off ? MF_CHECKED : 0),
                IDM_MODE_OFF, en ? L"EQ Mode: Off (Raw Audio)" : L"EQ 模式：关闭 EQ (耳机原声)");
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::Auto ? MF_CHECKED : 0),
                IDM_MODE_AUTO, en ? L"EQ Mode: Auto Detect Game" : L"EQ 模式：自动检测游戏");
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::ForceNormal ? MF_CHECKED : 0),
                IDM_MODE_NORMAL, en ? L"EQ Mode: Force Normal EQ" : L"EQ 模式：强制一般 EQ");
    AppendMenuW(menu, MF_STRING | (config_.eqMode == EqSwitchMode::ForceGame ? MF_CHECKED : 0),
                IDM_MODE_GAME, en ? L"EQ Mode: Force Game EQ" : L"EQ 模式：强制游戏 EQ");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (router_.isRunning() ? MF_CHECKED : 0),
                IDM_TOGGLE_MIC, en ? L"Mic Engine (On/Off)" : L"麦克风处理引擎 (开/关)");
    AppendMenuW(menu, MF_STRING | (config_.monitorEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_MONITOR, en ? L"Monitor / Sidetone (On/Off)" : L"监听测试 / 耳返 (开/关)");
    AppendMenuW(menu, MF_STRING | (config_.aiDenoiseEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_AI, en ? L"AI Denoise" : L"AI 降噪");
    AppendMenuW(menu, MF_STRING | (config_.voiceFxEnabled ? MF_CHECKED : 0),
                IDM_TOGGLE_FX, en ? L"Studio Voice FX" : L"专业人声美化");

    HMENU funSub = CreatePopupMenu();
    for (int i = 0; i < 8; ++i) {
        std::wstring lbl = ConfigStore::utf8ToWide(funModeName(i, en));
        AppendMenuW(funSub, MF_STRING | (static_cast<int>(config_.funVoiceMode) == i ? MF_CHECKED : 0),
                    IDM_FUN_BASE + i, lbl.c_str());
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(funSub), en ? L"Fun Voice Effects" : L"趣味变声 / 特殊音效");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (autoRunEnabled_ ? MF_CHECKED : 0),
                IDM_TOGGLE_AUTORUN, en ? L"Launch at Startup (Tray)" : L"开机自动启动 (托盘静默)");
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_THEME,
                config_.darkTheme ? (en ? L"Switch Theme: Light" : L"切换外观：浅色主题")
                                  : (en ? L"Switch Theme: Dark" : L"切换外观：暗色主题"));
    AppendMenuW(menu, MF_STRING, IDM_SWITCH_LANG, en ? L"Language: 简体中文" : L"切换语言：English");
    AppendMenuW(menu, MF_STRING, IDM_EXIT, en ? L"Exit Klara" : L"退出 Klara");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK TrayApp::staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = reinterpret_cast<TrayApp*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->wndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayApp::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (imguiReady_ && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return TRUE;
    }

    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        trayAdded_ = false;
        addOrUpdateTrayIcon();
        return 0;
    }

    switch (msg) {
        case WM_ERASEBKGND:
            // DX11 SwapChain paints the entire client area; suppressing GDI erase eliminates restore flicker!
            return 1;

        case WM_NCLBUTTONDBLCLK:
            // Fixed golden-ratio studio window: ignore titlebar double-click maximize
            return 0;

        case WM_NCCALCSIZE:
            if (wParam == TRUE) {
                return 0;
            }
            break;

        case WM_NCHITTEST: {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = rc.right - rc.left;

            const int titleH = static_cast<int>(std::round(38.0f * uiScale_));
            const int leftExclude = static_cast<int>(std::round(138.0f * uiScale_));
            const int rightExclude = static_cast<int>(std::round(86.0f * uiScale_));
            if (pt.y >= 0 && pt.y < titleH && pt.x >= leftExclude && pt.x < w - rightExclude) {
                if (!onboardingActive_ && (!imguiReady_ || !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))) {
                    return HTCAPTION;
                }
            }
            return HTCLIENT;
        }

        case WM_DPICHANGED: {
            UINT newDpi = HIWORD(wParam);
            if (newDpi >= 96 && newDpi != dpi_) {
                dpi_ = newDpi;
                uiScale_ = std::clamp(static_cast<float>(dpi_) / 96.0f, 1.0f, 2.25f);
                const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
                int newW = static_cast<int>(std::round(1240.0f * uiScale_));
                int newH = static_cast<int>(std::round(716.0f * uiScale_));
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, newW, newH,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                dpiDirty_ = true;
            }
            return 0;
        }

        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                resizeWidth_ = LOWORD(lParam);
                resizeHeight_ = HIWORD(lParam);
            }
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::round(1120.0f * uiScale_));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::round(640.0f * uiScale_));
            return 0;
        }

        case WM_TRAYICON:
            if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
                showFromTray();
            } else if (lParam == WM_RBUTTONUP) {
                showTrayContextMenu();
            }
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_GAME_POLL) {
                const std::wstring prevGuid = activeOutputGuid_;
                refreshApoStatus();
                syncActiveOutputDevice(true);
                const bool devSwitched = (ConfigStore::toLower(prevGuid) != ConfigStore::toLower(activeOutputGuid_));
                evaluateEqState(devSwitched);
            } else if (wParam == TIMER_GAME_DEBOUNCE) {
                KillTimer(hwnd_, TIMER_GAME_DEBOUNCE);
                evaluateEqState(false);
            } else if (wParam == TIMER_MIC_RETRY) {
                KillTimer(hwnd_, TIMER_MIC_RETRY);
                if (config_.micAutoStart && !router_.isRunning()) {
                    refreshAudioDevices();
                    if (!config_.captureDeviceId.empty() && !config_.renderDeviceId.empty()) {
                        std::wstring err;
                        if (router_.start(config_.captureDeviceId, config_.renderDeviceId,
                                          config_.monitorEnabled, config_.monitorDeviceId,
                                          config_.inputChannelMode, config_.language == AppLang::EnUS, err)) {
                            lastErrorText_.clear();
                            addOrUpdateTrayIcon();
                        } else if (++micBootRetryCount_ < 5) {
                            SetTimer(hwnd_, TIMER_MIC_RETRY, 2000, nullptr);
                        }
                    } else if (++micBootRetryCount_ < 5) {
                        SetTimer(hwnd_, TIMER_MIC_RETRY, 2000, nullptr);
                    }
                }
            }
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            switch (id) {
                case IDM_OPEN_WINDOW: showFromTray(); break;
                case IDM_MODE_OFF:    config_.eqMode = EqSwitchMode::Off; saveConfig(); evaluateEqState(true); break;
                case IDM_MODE_AUTO:   config_.eqMode = EqSwitchMode::Auto; saveConfig(); evaluateEqState(true); break;
                case IDM_MODE_NORMAL: config_.eqMode = EqSwitchMode::ForceNormal; saveConfig(); evaluateEqState(true); break;
                case IDM_MODE_GAME:   config_.eqMode = EqSwitchMode::ForceGame; saveConfig(); evaluateEqState(true); break;
                case IDM_TOGGLE_MIC:  toggleMicEngine(!router_.isRunning()); break;
                case IDM_TOGGLE_MONITOR:
                    config_.monitorEnabled = !config_.monitorEnabled;
                    saveConfig();
                    if (config_.monitorEnabled) {
                        if (!router_.isRunning()) toggleMicEngine(true);
                        else router_.updateMonitor(true, config_.monitorDeviceId);
                    } else if (router_.isRunning()) {
                        if (config_.renderDeviceId.empty()) toggleMicEngine(false);
                        else router_.updateMonitor(false, config_.monitorDeviceId);
                    }
                    break;
                case IDM_TOGGLE_AI:
                    config_.aiDenoiseEnabled = !config_.aiDenoiseEnabled;
                    pushDspParams(); saveConfig();
                    break;
                case IDM_TOGGLE_FX:
                    config_.voiceFxEnabled = !config_.voiceFxEnabled;
                    pushDspParams(); saveConfig();
                    break;
                case IDM_TOGGLE_AUTORUN:
                    autoRunEnabled_ = !autoRunEnabled_;
                    config_.startMinimized = autoRunEnabled_;
                    ConfigStore::setAutoRunEnabled(autoRunEnabled_);
                    saveConfig();
                    break;
                case IDM_TOGGLE_THEME:
                    config_.darkTheme = !config_.darkTheme;
                    themeDirty_ = true; saveConfig();
                    break;
                case IDM_SWITCH_LANG:
                    config_.language = (config_.language == AppLang::ZhCN) ? AppLang::EnUS : AppLang::ZhCN;
                    saveConfig(); addOrUpdateTrayIcon();
                    break;
                case IDM_EXIT:
                    KillTimer(hwnd_, TIMER_GAME_POLL);
                    KillTimer(hwnd_, TIMER_MIC_RETRY);
                    KillTimer(hwnd_, TIMER_GAME_DEBOUNCE);
                    if (fgEventHook_) {
                        UnhookWinEvent(fgEventHook_);
                        fgEventHook_ = nullptr;
                    }
                    router_.stop();
                    removeTrayIcon();
                    quitRequested_ = true;
                    DestroyWindow(hwnd_);
                    break;
                default:
                    if (id >= IDM_FUN_BASE && id < IDM_FUN_BASE + 8) {
                        config_.funVoiceMode = static_cast<FunVoiceMode>(id - IDM_FUN_BASE);
                        pushDspParams(); saveConfig();
                    }
                    break;
            }
            return 0;
        }

        case WM_CLOSE:
            hideToTray();
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace audiohub
