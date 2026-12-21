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
#include <iomanip>
#include <sstream>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace audiohub {

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR TIMER_GAME_POLL = 1001;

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
    IDM_TOGGLE_THEME = 3200,
    IDM_SWITCH_LANG,
    IDM_EXIT
};

struct ThemePalette {
    ImVec4 winBg;
    ImVec4 sidebarBg;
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
        return {
            ImVec4(0.067f, 0.082f, 0.114f, 1.0f), // #11151D winBg
            ImVec4(0.086f, 0.106f, 0.145f, 1.0f), // #161B25 sidebarBg
            ImVec4(0.110f, 0.133f, 0.180f, 1.0f), // #1C222E cardBg
            ImVec4(0.082f, 0.102f, 0.141f, 1.0f), // #151A24 cardSubBg
            ImVec4(0.196f, 0.235f, 0.310f, 1.0f), // #323C4F cardBorder
            ImVec4(0.149f, 0.180f, 0.243f, 1.0f), // #262E3E inputBg
            ImVec4(0.212f, 0.255f, 0.341f, 1.0f), // #364157 inputHover
            ImVec4(0.953f, 0.969f, 0.988f, 1.0f), // #F3F7FC textPrimary
            ImVec4(0.600f, 0.663f, 0.753f, 1.0f), // #99A9C0 textSecondary

            ImVec4(0.055f, 0.647f, 0.914f, 1.0f), // #0EA5E9 vivid sky blue
            ImVec4(0.220f, 0.741f, 0.973f, 1.0f), // #38BDF8 brighter hover!
            ImVec4(0.008f, 0.518f, 0.780f, 1.0f), // #0284C7 punchy active

            ImVec4(0.976f, 0.451f, 0.086f, 1.0f), // #F97316 vivid orange
            ImVec4(0.984f, 0.573f, 0.235f, 1.0f), // #FB923C brighter hover!
            ImVec4(0.918f, 0.345f, 0.047f, 1.0f), // #EA580C active

            ImVec4(0.133f, 0.773f, 0.369f, 1.0f), // #22C55E vivid green
            ImVec4(0.290f, 0.871f, 0.502f, 1.0f), // #4ADE80 brighter hover!
            ImVec4(0.086f, 0.639f, 0.290f, 1.0f), // #16A34A active

            ImVec4(0.937f, 0.267f, 0.267f, 1.0f), // #EF4444 vivid red
            ImVec4(0.973f, 0.443f, 0.443f, 1.0f), // #F87171 brighter hover!
            ImVec4(0.863f, 0.149f, 0.149f, 1.0f), // #DC2626 active

            ImVec4(0.055f, 0.071f, 0.102f, 1.0f), // #0E121A graphBg
            ImVec4(0.145f, 0.184f, 0.251f, 1.0f), // graphGrid
            ImVec4(0.300f, 0.365f, 0.460f, 1.0f), // graphZero
            ImVec4(0.086f, 0.106f, 0.145f, 0.0f), // transparent scrollBg
            ImVec4(0.270f, 0.320f, 0.410f, 0.85f) // soft slate scrollGrab
        };
    }
    return {
        ImVec4(0.949f, 0.961f, 0.976f, 1.0f), // #F2F5F9 winBg (Apple/Fluent soft canvas)
        ImVec4(1.000f, 1.000f, 1.000f, 1.0f), // #FFFFFF sidebarBg
        ImVec4(1.000f, 1.000f, 1.000f, 1.0f), // #FFFFFF cardBg
        ImVec4(0.965f, 0.976f, 0.988f, 1.0f), // #F6F9FC cardSubBg
        ImVec4(0.855f, 0.886f, 0.925f, 1.0f), // #DAE2EC cardBorder
        ImVec4(0.945f, 0.961f, 0.980f, 1.0f), // #F1F5F9 inputBg
        ImVec4(0.875f, 0.914f, 0.965f, 1.0f), // #DFE9F6 crisp sky-tinted hover
        ImVec4(0.071f, 0.102f, 0.165f, 1.0f), // #121A2A textPrimary
        ImVec4(0.365f, 0.431f, 0.525f, 1.0f), // #5D6E86 textSecondary

        ImVec4(0.008f, 0.518f, 0.855f, 1.0f), // #0284DA rich vivid blue
        ImVec4(0.078f, 0.620f, 0.980f, 1.0f), // #149EFA bright high-saturation hover!
        ImVec4(0.008f, 0.412f, 0.690f, 1.0f), // #0269B0 deep pressed

        ImVec4(0.945f, 0.380f, 0.055f, 1.0f), // #F1610E vivid orange
        ImVec4(0.992f, 0.494f, 0.145f, 1.0f), // #FD7E25 bright high-saturation hover!
        ImVec4(0.808f, 0.302f, 0.035f, 1.0f), // #CE4D09 pressed

        ImVec4(0.086f, 0.639f, 0.290f, 1.0f), // #16A34A vivid emerald
        ImVec4(0.133f, 0.773f, 0.369f, 1.0f), // #22C55E bright high-saturation hover!
        ImVec4(0.063f, 0.525f, 0.235f, 1.0f), // #10863C pressed

        ImVec4(0.863f, 0.149f, 0.149f, 1.0f), // #DC2626 vivid crimson
        ImVec4(0.953f, 0.275f, 0.275f, 1.0f), // #F34646 bright high-saturation hover!
        ImVec4(0.725f, 0.110f, 0.110f, 1.0f), // #B91C1C pressed

        ImVec4(0.976f, 0.984f, 0.996f, 1.0f), // #F9FBFE graphBg
        ImVec4(0.875f, 0.906f, 0.945f, 1.0f), // graphGrid
        ImVec4(0.670f, 0.730f, 0.810f, 1.0f), // graphZero
        ImVec4(0.949f, 0.961f, 0.976f, 0.0f), // transparent scrollBg
        ImVec4(0.760f, 0.805f, 0.865f, 0.85f) // clean light silver scrollGrab
    };
}

ImU32 bandNodeColor(size_t idx) {
    static const ImU32 kCols[10] = {
        IM_COL32(147, 51, 234, 255),  // Vivid Purple
        IM_COL32(37, 99, 235, 255),   // Vivid Blue
        IM_COL32(219, 39, 119, 255),  // Vivid Pink
        IM_COL32(225, 29, 72, 255),   // Vivid Rose
        IM_COL32(234, 88, 12, 255),   // Vivid Orange
        IM_COL32(202, 138, 4, 255),   // Rich Gold
        IM_COL32(101, 163, 13, 255),  // Vivid Lime
        IM_COL32(13, 148, 136, 255),  // Vivid Teal
        IM_COL32(8, 145, 178, 255),   // Vivid Cyan
        IM_COL32(2, 132, 199, 255)    // Vivid Sky
    };
    return kCols[idx % 10];
}

// High-contrast, high-saturation primary/action button (NEVER washes out to grey on hover!)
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

// NVIDIA Broadcast / SteelSeries style crisp capsule toggle switch
bool drawToggleSwitch(const char* strId, bool* v, const ImVec4& onCol, const ThemePalette& th, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float height = std::round(22.0f * scale);
    const float width = std::round(42.0f * scale);
    const float radius = height * 0.5f;

    ImGui::InvisibleButton(strId, ImVec2(width, height));
    bool clicked = ImGui::IsItemClicked();
    bool hovered = ImGui::IsItemHovered();
    if (clicked) *v = !(*v);

    ImVec4 bg = *v ? onCol : (hovered ? th.inputHover : th.cardBorder);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(bg), radius);

    float knobX = *v ? (p.x + width - radius) : (p.x + radius);
    dl->AddCircleFilled(ImVec2(knobX, p.y + radius), radius - std::round(2.5f * scale), IM_COL32(255, 255, 255, 255), 24);
    return clicked;
}

// Realtek Audio Console inspired glowing vertical fader with:
// - 100% full-width equal-column alignment
// - Mouse wheel = exact +/-0.1 dB (Shift+Wheel = +/-0.5 dB)
// - Shift+Drag = 5x ultra-fine 0.1 dB precision mode
// - Double-click = instant 0.0 dB reset
bool drawPrecisionFader(const char* id, float* val, float minV, float maxV,
                        const char* bottomLabel, const ImVec4& glowCol,
                        bool selected, bool enabled, const ThemePalette& th,
                        float colWidth, float trackBoxHeight, float scale,
                        bool* outClicked = nullptr) {
    ImGui::BeginGroup();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::InvisibleButton(id, ImVec2(colWidth, trackBoxHeight));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    if (outClicked && ImGui::IsItemClicked()) *outClicked = true;

    bool changed = false;
    const float padTop = std::round(22.0f * scale);
    const float padBot = std::round(10.0f * scale);
    const float trackTop = pos.y + padTop;
    const float trackBot = pos.y + trackBoxHeight - padBot;
    const float trackH = std::max(20.0f, trackBot - trackTop);
    const float centerX = std::floor(pos.x + colWidth * 0.5f);

    const ImGuiIO& io = ImGui::GetIO();

    // Drag handling (normal OR Shift ultra-fine 0.1 dB drag)
    if (active) {
        float newVal = *val;
        if (io.KeyShift) {
            // Precision relative drag: 5x slower sensitivity so 0.1 dB is effortless!
            float deltaDb = (-io.MouseDelta.y / trackH) * (maxV - minV) * 0.20f;
            newVal = std::clamp(*val + deltaDb, minV, maxV);
            newVal = std::round(newVal * 10.0f) / 10.0f;
        } else {
            float norm = 1.0f - std::clamp((io.MousePos.y - trackTop) / trackH, 0.0f, 1.0f);
            newVal = minV + norm * (maxV - minV);
            newVal = std::round(newVal * 10.0f) / 10.0f;
            if (std::fabs(newVal) < 0.2f) newVal = 0.0f;
        }
        if (std::fabs(newVal - *val) >= 0.05f) {
            *val = newVal;
            changed = true;
        }
    }

    // Mouse wheel exact +/-0.1 dB step on hover! (Shift + wheel = +/-0.5 dB)
    if (hovered && std::fabs(io.MouseWheel) > 0.01f) {
        float step = io.KeyShift ? 0.5f : 0.1f;
        float delta = (io.MouseWheel > 0.0f ? step : -step);
        float newVal = std::clamp(std::round((*val + delta) * 10.0f) / 10.0f, minV, maxV);
        if (std::fabs(newVal - *val) >= 0.05f) {
            *val = newVal;
            changed = true;
            if (outClicked) *outClicked = true;
        }
    }

    // Double-click -> 0.0 dB
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *val = 0.0f;
        changed = true;
    }

    // Subtle selection highlight card
    const float cardMargin = std::round(3.0f * scale);
    if (selected) {
        dl->AddRectFilled(
            ImVec2(pos.x + cardMargin, pos.y + std::round(2.0f * scale)),
            ImVec2(pos.x + colWidth - cardMargin, pos.y + trackBoxHeight),
            ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.11f)),
            std::round(8.0f * scale));
        dl->AddRect(
            ImVec2(pos.x + cardMargin, pos.y + std::round(2.0f * scale)),
            ImVec2(pos.x + colWidth - cardMargin, pos.y + trackBoxHeight),
            ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.55f)),
            std::round(8.0f * scale), 0, 1.2f);
    } else if (hovered) {
        dl->AddRectFilled(
            ImVec2(pos.x + cardMargin, pos.y + std::round(2.0f * scale)),
            ImVec2(pos.x + colWidth - cardMargin, pos.y + trackBoxHeight),
            ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.06f)),
            std::round(8.0f * scale));
    }

    // Center vertical rail
    const float railHalfW = std::max(2.0f, std::round(2.2f * scale));
    dl->AddRectFilled(ImVec2(centerX - railHalfW, trackTop), ImVec2(centerX + railHalfW, trackBot),
                      ImGui::GetColorU32(th.graphGrid), railHalfW);

    float normVal = std::clamp((*val - minV) / (maxV - minV), 0.0f, 1.0f);
    float normZero = std::clamp((0.0f - minV) / (maxV - minV), 0.0f, 1.0f);
    float thumbY = std::floor(trackBot - normVal * trackH);
    float zeroY = std::floor(trackBot - normZero * trackH);

    // Crisp 0 dB center notch
    dl->AddLine(ImVec2(centerX - std::round(9.0f * scale), zeroY),
                ImVec2(centerX + std::round(9.0f * scale), zeroY),
                ImGui::GetColorU32(th.graphZero), 1.0f);

    // Glowing bar from 0 dB to thumb
    ImVec4 activeCol = enabled ? glowCol : th.textSecondary;
    float fillTop = std::min(thumbY, zeroY);
    float fillBot = std::max(thumbY, zeroY);
    if (fillBot - fillTop > 1.0f) {
        dl->AddRectFilled(ImVec2(centerX - railHalfW - 0.5f, fillTop),
                          ImVec2(centerX + railHalfW + 0.5f, fillBot),
                          ImGui::GetColorU32(activeCol), railHalfW);
    }

    // Realtek-style sleek horizontal pill thumb
    float thumbW = std::round((active ? 26.0f : 22.0f) * scale);
    float thumbH = std::round(8.5f * scale);
    dl->AddRectFilled(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                      ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                      ImGui::GetColorU32(activeCol), thumbH * 0.5f);
    dl->AddRect(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                IM_COL32(255, 255, 255, 190), thumbH * 0.5f);

    // Always-visible clean dB readout pill at top of fader column (highlighted when selected/hovered/active!)
    char valBuf[16];
    std::snprintf(valBuf, sizeof(valBuf), "%+.1f", *val);
    ImVec2 txtSz = ImGui::CalcTextSize(valBuf);
    float topLabelY = pos.y + std::round(4.0f * scale);
    if (hovered || active) {
        float bx = centerX - txtSz.x * 0.5f - std::round(5.0f * scale);
        float by = topLabelY - 1.0f;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + txtSz.x + std::round(10.0f * scale), by + txtSz.y + 2.0f),
                          ImGui::GetColorU32(activeCol), std::round(4.0f * scale));
        dl->AddText(ImVec2(centerX - txtSz.x * 0.5f, topLabelY), IM_COL32(255, 255, 255, 255), valBuf);
    } else {
        dl->AddText(ImVec2(centerX - txtSz.x * 0.5f, topLabelY),
                    ImGui::GetColorU32(selected ? activeCol : th.textSecondary), valBuf);
    }

    // Bottom frequency label neatly centered under fader
    ImVec2 lblSz = ImGui::CalcTextSize(bottomLabel);
    dl->AddText(ImVec2(centerX - lblSz.x * 0.5f, pos.y + trackBoxHeight + std::round(3.0f * scale)),
                ImGui::GetColorU32(selected ? th.textPrimary : th.textSecondary), bottomLabel);
    ImGui::Dummy(ImVec2(colWidth, std::round(20.0f * scale)));
    ImGui::EndGroup();
    return changed;
}

std::string formatFreqShort(float hz) {
    char buf[16];
    if (hz >= 1000.0f) {
        float khz = hz / 1000.0f;
        if (std::fabs(khz - std::round(khz)) < 0.05f) std::snprintf(buf, sizeof(buf), "%.0fk", khz);
        else std::snprintf(buf, sizeof(buf), "%.1fk", khz);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f", hz);
    }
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

TrayApp::TrayApp(HINSTANCE hInstance)
    : hInstance_(hInstance) {}

TrayApp::~TrayApp() {
    router_.stop();
    removeTrayIcon();
    if (imguiReady_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        imguiReady_ = false;
    }
    cleanupDeviceD3D();
    if (currentIcon_) DestroyIcon(currentIcon_);
}

bool TrayApp::createDeviceD3D() {
    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};

    // Try 4x MSAA hardware device first for razor-sharp EQ curves and UI primitives!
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
    cleanupRenderTarget();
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
    st.ChildRounding = std::round(10.0f * uiScale_);
    st.FrameRounding = std::round(7.0f * uiScale_);
    st.PopupRounding = std::round(10.0f * uiScale_);
    st.GrabRounding = std::round(6.0f * uiScale_);
    st.ScrollbarRounding = std::round(6.0f * uiScale_);
    st.ScrollbarSize = std::round(9.0f * uiScale_);
    st.TabRounding = std::round(7.0f * uiScale_);
    st.WindowPadding = ImVec2(std::round(14.0f * uiScale_), std::round(12.0f * uiScale_));
    st.FramePadding = ImVec2(std::round(11.0f * uiScale_), std::round(6.0f * uiScale_));
    st.ItemSpacing = ImVec2(std::round(8.0f * uiScale_), std::round(8.0f * uiScale_));
    st.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = config_.darkTheme ? 0.0f : 1.0f;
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
    c[ImGuiCol_ButtonActive]     = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.28f);
    c[ImGuiCol_Header]           = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.16f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.26f);
    c[ImGuiCol_HeaderActive]     = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.36f);
    c[ImGuiCol_SliderGrab]       = th.accent;
    c[ImGuiCol_SliderGrabActive] = th.accentHover;
    c[ImGuiCol_CheckMark]        = th.accent;
    c[ImGuiCol_Separator]        = th.cardBorder;
    c[ImGuiCol_TitleBg]          = th.sidebarBg;
    c[ImGuiCol_TitleBgActive]    = th.sidebarBg;
    c[ImGuiCol_ScrollbarBg]      = th.scrollBg;
    c[ImGuiCol_ScrollbarGrab]    = th.scrollGrab;
    c[ImGuiCol_ScrollbarGrabHovered] = th.accent;
    c[ImGuiCol_ScrollbarGrabActive]  = th.accentActive;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.0f, 0.0f, 0.0f, config_.darkTheme ? 0.62f : 0.32f);

    applyWindowTitlebarTheme();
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

    if (!config_.normalEqFile.empty()) {
        loadProfileIntoEditor(config_.normalEqFile);
    } else if (!eqProfiles_.empty()) {
        loadProfileIntoEditor(eqProfiles_.front());
    } else {
        editorEq_ = EqProfile::makeDefaultFlat(L"custom_eq.txt");
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = TrayApp::staticWndProc;
    wc.hInstance = hInstance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClassName;
    wc.hIcon = buildStatusIcon(EqSwitchMode::ForceNormal, false);
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) return false;

    HDC screenDc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);
    uiScale_ = std::clamp(static_cast<float>(dpi_) / 96.0f, 1.0f, 2.25f);

    int winW = static_cast<int>(std::round(1040.0f * uiScale_));
    int winH = static_cast<int>(std::round(650.0f * uiScale_));
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);

    hwnd_ = CreateWindowExW(
        0, kWindowClassName, L"Klara",
        WS_OVERLAPPEDWINDOW,
        (screenW - winW) / 2, (screenH - winH) / 2, winW, winH,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return false;

    if (!createDeviceD3D()) {
        cleanupDeviceD3D();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    // Crisp 2x2 oversampled Microsoft YaHei with optical vertical baseline alignment
    // AND 100% auto-extracted UI glyphs -> ZERO '?' missing characters guaranteed!
    ImFontConfig fontCfg;
    fontCfg.OversampleH = 2;
    fontCfg.OversampleV = 2;
    fontCfg.PixelSnapH = true;
    fontCfg.GlyphOffset.y = -std::round(1.5f * uiScale_);

    static ImVector<ImWchar> fullUiRanges;
    if (fullUiRanges.empty()) {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        builder.AddText(kKlaraUiExtraGlyphsUtf8);
        builder.BuildRanges(&fullUiRanges);
    }

    const float fontPx = std::round(15.5f * uiScale_);
    const char* fontPaths[3] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf"
    };
    bool fontLoaded = false;
    for (const char* fp : fontPaths) {
        if (std::filesystem::exists(fp)) {
            if (io.Fonts->AddFontFromFileTTF(fp, fontPx, &fontCfg, fullUiRanges.Data)) {
                fontLoaded = true;
                break;
            }
        }
    }
    if (!fontLoaded) io.Fonts->AddFontDefault();

    applyImGuiTheme();

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(d3dDevice_, d3dContext_);
    imguiReady_ = true;

    pushDspParams();
    refreshApoStatus();
    addOrUpdateTrayIcon();
    evaluateEqState(true);

    if (config_.micAutoStart && !config_.captureDeviceId.empty() && !config_.renderDeviceId.empty()) {
        toggleMicEngine(true);
    } else {
        config_.monitorEnabled = false;
    }

    SetTimer(hwnd_, TIMER_GAME_POLL, 1500, nullptr);

    if (!startMinimized && !config_.startMinimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        hideToTray();
    }
    return true;
}

int TrayApp::runMessageLoop() {
    MSG msg{};
    while (!quitRequested_) {
        if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
            BOOL res = GetMessageW(&msg, nullptr, 0, 0);
            if (res <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quitRequested_ = true;
                break;
            }
            if (openCalibModal_ && calibUiPhase_ == CalibPhase::KeyboardStep) {
                if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                    msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP ||
                    msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1 << 30))) {
                        ++calibKeyHits_;
                    }
                    continue;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quitRequested_) break;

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
    }
    return 0;
}

void TrayApp::renderFrame() {
    if (themeDirty_) {
        applyImGuiTheme();
        themeDirty_ = false;
    }
    ThemePalette th = getTheme(config_.darkTheme);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    ImGuiWindowFlags rootFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##KlaraRoot", nullptr, rootFlags);
    ImGui::PopStyleVar();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float sidebarW = std::round(S(196.0f));
    const float contentW = std::max(S(500.0f), avail.x - sidebarW);

    drawSidebar(sidebarW, avail.y);
    ImGui::SameLine(0.0f, 0.0f);

    // Main Right Content Area with generous, clean breathing padding
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.winBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(18.0f), S(14.0f)));
    ImGui::BeginChild("##ContentHost", ImVec2(contentW, avail.y), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 pageAvail = ImGui::GetContentRegionAvail();

    switch (activeTab_) {
        case NavTab::EqStudio:       drawEqStudioPage(pageAvail.x, pageAvail.y); break;
        case NavTab::MicStudio:      drawMicStudioPage(pageAvail.x, pageAvail.y); break;
        case NavTab::GameAutoSwitch: drawGameAutoSwitchPage(pageAvail.x, pageAvail.y); break;
        case NavTab::EngineSettings: drawEngineSettingsPage(pageAvail.x, pageAvail.y); break;
    }

    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // Modals (always crisp & centered inside Klara)
    drawCalibWizardModal();
    drawWindowPickerModal();
    drawSaveAsEqModal();

    if (openNoticeModal_) {
        ImGui::OpenPopup("##NoticePopup");
        openNoticeModal_ = false;
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(420.0f), 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("##NoticePopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextWrapped("%s", noticePopupText_.c_str());
        ImGui::Dummy(ImVec2(1, S(10)));
        if (drawSolidButton(config_.language == AppLang::EnUS ? "OK" : "确定",
                            ImVec2(S(104), S(32)), th.accent, th.accentHover, th.accentActive)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();

    ImGui::Render();
    const float clearCol[4] = {th.winBg.x, th.winBg.y, th.winBg.z, 1.0f};
    d3dContext_->OMSetRenderTargets(1, &mainRtv_, nullptr);
    d3dContext_->ClearRenderTargetView(mainRtv_, clearCol);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    swapChain_->Present(1, 0);
}

void TrayApp::drawSidebar(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.sidebarBg);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(16)));
    ImGui::BeginChild("##Sidebar", ImVec2(width, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 sp = ImGui::GetWindowPos();
    // Crisp 1px right divider line
    dl->AddLine(ImVec2(sp.x + width - 1.0f, sp.y), ImVec2(sp.x + width - 1.0f, sp.y + height),
                ImGui::GetColorU32(th.cardBorder), 1.0f);

    // Brand Header (Klara Emblem + Title + Version)
    ImVec2 cur = ImGui::GetCursorScreenPos();
    ImVec4 brandCol = isGameModeActive_ ? th.accentOrange : th.accent;
    const float r = S(13.0f);
    dl->AddCircleFilled(ImVec2(cur.x + r, cur.y + r), r, ImGui::GetColorU32(brandCol), 32);
    dl->AddLine(ImVec2(cur.x + r - S(5), cur.y + r + S(3)), ImVec2(cur.x + r - S(5), cur.y + r - S(3)), IM_COL32(255, 255, 255, 235), S(2.0f));
    dl->AddLine(ImVec2(cur.x + r,        cur.y + r + S(6)), ImVec2(cur.x + r,        cur.y + r - S(6)), IM_COL32(255, 255, 255, 255), S(2.3f));
    dl->AddLine(ImVec2(cur.x + r + S(5), cur.y + r + S(3)), ImVec2(cur.x + r + S(5), cur.y + r - S(3)), IM_COL32(255, 255, 255, 235), S(2.0f));

    ImGui::SetCursorPos(ImVec2(S(14) + r * 2.0f + S(10), S(16) + S(4)));
    ImGui::TextColored(th.textPrimary, "Klara");
    ImGui::SameLine(0.0f, S(6));
    ImGui::TextColored(th.textSecondary, "v1.2");

    ImGui::SetCursorPosY(S(64));

    // 4 Clean Navigation Items (SteelSeries GG / NVIDIA Broadcast / 小黑盒 inspired)
    struct NavItem { NavTab tab; const char* zh; const char* en; };
    const NavItem items[4] = {
        {NavTab::EqStudio,       "耳机 EQ 调音", "Headphone EQ"},
        {NavTab::MicStudio,      "麦克风工作室", "Mic Studio"},
        {NavTab::GameAutoSwitch, "游戏自动切换", "Auto Switch"},
        {NavTab::EngineSettings, "引擎与设置",   "Engine & Setup"}
    };

    const float navW = width - S(28);
    const float navH = S(40);
    for (const auto& it : items) {
        bool isActive = (activeTab_ == it.tab);
        ImVec2 itemPos = ImGui::GetCursorScreenPos();

        if (isActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.22f : 0.14f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.30f : 0.20f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.34f));
            ImGui::PushStyleColor(ImGuiCol_Text, th.accent);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, th.inputHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.16f));
            ImGui::PushStyleColor(ImGuiCol_Text, th.textPrimary);
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.14f, 0.5f));
        if (ImGui::Button(L(it.zh, it.en), ImVec2(navW, navH))) {
            activeTab_ = it.tab;
            if (activeTab_ == NavTab::EngineSettings) refreshApoStatus();
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(4);

        // Sleek glowing left indicator bar on active tab (like SteelSeries GG!)
        if (isActive) {
            dl->AddRectFilled(
                ImVec2(itemPos.x, itemPos.y + S(8)),
                ImVec2(itemPos.x + S(3.5f), itemPos.y + navH - S(8)),
                ImGui::GetColorU32(th.accent), S(2.0f));
        }

        // Small warning dot on Engine tab if KlaraAPO not yet active
        if (it.tab == NavTab::EngineSettings && !apoStatus_.engineActiveInAudiodg) {
            ImVec4 dotCol = apoStatus_.anyEndpointInstalled ? th.accent : th.accentOrange;
            dl->AddCircleFilled(ImVec2(itemPos.x + navW - S(14), itemPos.y + navH * 0.5f), S(4.0f),
                                ImGui::GetColorU32(dotCol), 16);
        }
        ImGui::Dummy(ImVec2(1, S(2)));
    }

    // Bottom Pinned Live Status & Quick Controls
    const float footerH = S(162);
    float footerY = height - footerH - S(14);
    if (footerY > ImGui::GetCursorPosY() + S(12)) {
        ImGui::SetCursorPosY(footerY);
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(10)));
    ImGui::BeginChild("##SideStatus", ImVec2(navW, S(116)), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    // EQ Live Status
    ImVec4 eqCol = isEqBypassed_ ? th.textSecondary : (isGameModeActive_ ? th.accentOrange : th.accent);
    std::string eqLine = isEqBypassed_
        ? L("● 耳机原声 (关EQ)", "● Raw Audio (Off)")
        : (isGameModeActive_ ? L("● 游戏 EQ 生效中", "● Game EQ Active")
                             : L("● 一般 EQ 生效中", "● Normal EQ Active"));
    ImGui::TextColored(eqCol, "%s", eqLine.c_str());

    // APO Engine Status
    if (apoStatus_.engineActiveInAudiodg) {
        ImGui::TextColored(th.accentGreen, "%s", L("● KlaraAPO 独立运行", "● KlaraAPO Active"));
    } else if (apoStatus_.anyEndpointInstalled) {
        ImGui::TextColored(th.accent, "%s", L("● KlaraAPO 已就绪", "● KlaraAPO Ready"));
    } else {
        ImGui::TextColored(th.accentOrange, "%s", L("● 需安装 KlaraAPO", "● Install KlaraAPO"));
    }

    ImGui::Dummy(ImVec2(1, S(4)));
    // Quick Mic Engine Toggle Button
    bool micOn = router_.isRunning();
    if (drawSolidButton(micOn ? L("● 麦克风运行中", "● Mic Active") : L("启动麦克风引擎", "Start Mic Engine"),
                        ImVec2(-1.0f, S(32)),
                        micOn ? th.accentGreen : th.accent,
                        micOn ? th.accentGreenHover : th.accentHover,
                        micOn ? th.accentGreenActive : th.accentActive)) {
        toggleMicEngine(!micOn);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(1, S(6)));

    // Bottom Quick Row: Theme Toggle + Hide to Tray
    const float halfW = std::floor((navW - S(6)) * 0.5f);
    if (ImGui::Button(config_.darkTheme ? L("浅色", "Light") : L("暗色", "Dark"), ImVec2(halfW, S(30)))) {
        config_.darkTheme = !config_.darkTheme;
        themeDirty_ = true;
        saveConfig();
    }
    ImGui::SameLine(0.0f, S(6));
    if (ImGui::Button(L("托盘", "Tray"), ImVec2(navW - halfW - S(6), S(30)))) {
        hideToTray();
    }

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

void TrayApp::drawEqStudioPage(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    // 1. Page Header + 4-Mode Segmented Control Bar
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("耳机参数均衡器 (EQ Studio)", "Headphone Parametric EQ Studio"));
    if (editorDirty_) {
        ImGui::SameLine(0.0f, S(12));
        ImGui::TextColored(th.accentOrange, "%s", L("● 实时试听中（未保存）", "● Live Preview (Unsaved)"));
    } else if (!lastErrorText_.empty()) {
        ImGui::SameLine(0.0f, S(12));
        ImGui::TextColored(th.accentDanger, "%s", ConfigStore::wideToUtf8(lastErrorText_).c_str());
    }

    const char* modeLabels[4] = {
        L("关闭 EQ (耳机原声)", "EQ Off (Raw)"),
        L("自动检测游戏",       "Auto Detect Game"),
        L("强制一般 EQ",        "Force Normal EQ"),
        L("强制游戏 EQ",        "Force Game EQ")
    };
    const float modeGap = S(8);
    const float modeBtnW = std::floor((width - modeGap * 3.0f) * 0.25f);
    const float modeBtnH = S(34);
    for (int m = 0; m < 4; ++m) {
        if (m > 0) ImGui::SameLine(0.0f, modeGap);
        bool active = (static_cast<int>(config_.eqMode) == m);
        bool clicked = false;
        if (active) {
            ImVec4 bCol = (m == 0) ? th.textSecondary : ((m == 3 || (m == 1 && isGameModeActive_)) ? th.accentOrange : th.accent);
            ImVec4 hCol = (m == 0) ? th.textSecondary : ((m == 3 || (m == 1 && isGameModeActive_)) ? th.accentOrangeHover : th.accentHover);
            ImVec4 aCol = (m == 0) ? th.textSecondary : ((m == 3 || (m == 1 && isGameModeActive_)) ? th.accentOrangeActive : th.accentActive);
            clicked = drawSolidButton(modeLabels[m], ImVec2(modeBtnW, modeBtnH), bCol, hCol, aCol);
        } else {
            clicked = ImGui::Button(modeLabels[m], ImVec2(modeBtnW, modeBtnH));
        }
        if (clicked) {
            config_.eqMode = static_cast<EqSwitchMode>(m);
            saveConfig();
            evaluateEqState(true);
            if (m == 2 && !config_.normalEqFile.empty()) loadProfileIntoEditor(config_.normalEqFile);
            if (m == 3 && !config_.gameEqFile.empty()) loadProfileIntoEditor(config_.gameEqFile);
        }
    }

    ImGui::Dummy(ImVec2(1, S(2)));

    // 2. Preset Toolbar (Clean single row, zero truncation!)
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textSecondary, "%s", L("当前预设:", "Profile:"));
    ImGui::SameLine(0.0f, S(8));
    ImGui::SetNextItemWidth(S(240));
    std::string edName = ConfigStore::wideToUtf8(editorEq_.fileName);
    if (ImGui::BeginCombo("##EditEqCmb", edName.c_str())) {
        for (const auto& p : eqProfiles_) {
            std::string u = ConfigStore::wideToUtf8(p);
            bool sel = (ConfigStore::toLower(p) == ConfigStore::toLower(editorEq_.fileName));
            if (ImGui::Selectable(u.c_str(), sel)) {
                loadProfileIntoEditor(p);
                if (!isEqBypassed_) {
                    editorPreviewPending_ = true;
                }
            }
        }
        ImGui::EndCombo();
    }

    const float actH = S(30);
    ImGui::SameLine(0.0f, S(8));
    if (ImGui::Button(L("+ 新建", "+ New"), ImVec2(S(74), actH))) {
        saveAsIsNew_ = true;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "custom_eq.txt");
        openSaveAsModal_ = true;
    }
    ImGui::SameLine(0.0f, S(6));
    if (editorDirty_) {
        if (drawSolidButton(L("保存修改", "Save"), ImVec2(S(84), actH), th.accent, th.accentHover, th.accentActive)) {
            saveEditorEq(editorEq_.fileName);
        }
    } else {
        if (ImGui::Button(L("保存", "Save"), ImVec2(S(68), actH))) {
            saveEditorEq(editorEq_.fileName);
        }
    }
    ImGui::SameLine(0.0f, S(6));
    if (ImGui::Button(L("另存为", "Save As"), ImVec2(S(74), actH))) {
        saveAsIsNew_ = false;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "%s", edName.c_str());
        openSaveAsModal_ = true;
    }
    ImGui::SameLine(0.0f, S(6));
    ImGui::BeginDisabled(eqProfiles_.size() <= 1);
    if (ImGui::Button(L("删除", "Delete"), ImVec2(S(62), actH))) {
        deleteEditorEq();
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, S(6));
    if (ImGui::Button(L("打开目录", "Folder"), ImVec2(S(84), actH))) {
        ShellExecuteW(hwnd_, L"open", eapo_.localProfilesDir().c_str(), nullptr, nullptr, SW_SHOW);
    }

    ImGui::Dummy(ImVec2(1, S(4)));

    // Compute exact remaining vertical budget so TOP CURVE + BOTTOM FADERS + INSPECTOR fit 100% with ZERO scrollbars!
    const float inspectorH = S(50);
    const float gapY = S(10);
    const float remainingH = std::max(S(310), height - (ImGui::GetCursorPosY()) - inspectorH - gapY * 2.0f);
    const float graphCardH = std::floor(remainingH * 0.50f);
    const float faderCardH = remainingH - graphCardH;

    // 3. TOP CARD: Razor-Sharp 4x MSAA SteelSeries GG Frequency Response Graph (100% full width)
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##EqGraphCard", ImVec2(width, graphCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 gPos = ImGui::GetWindowPos();
        const ImVec2 gSize = ImGui::GetWindowSize();

        const float padL = std::floor(S(46));
        const float padR = std::floor(S(18));
        const float padT = std::floor(S(24));
        const float padB = std::floor(S(26));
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
        auto xToFreq = [&](float x) -> float {
            float t = std::clamp((x - plotX0) / plotW, 0.0f, 1.0f);
            return std::pow(10.0f, logMin + t * (logMax - logMin));
        };
        auto dbToY = [&](float db) -> float {
            float t = (kMaxDb - std::clamp(db, -kMaxDb, kMaxDb)) / (2.0f * kMaxDb);
            return plotY0 + t * plotH;
        };
        auto yToDb = [&](float y) -> float {
            float t = std::clamp((y - plotY0) / plotH, 0.0f, 1.0f);
            return kMaxDb - t * (2.0f * kMaxDb);
        };

        // Top band zone labels
        const struct { const char* name; float hz; } zones[6] = {
            {"SUB", 34.0f}, {"BASS", 92.0f}, {"LOW MIDS", 260.0f},
            {"MID", 900.0f}, {"UPPER MIDS", 3200.0f}, {"HIGHS", 11000.0f}
        };
        for (const auto& z : zones) {
            ImVec2 sz = ImGui::CalcTextSize(z.name);
            dl->AddText(ImVec2(std::floor(freqToX(z.hz) - sz.x * 0.5f), std::floor(gPos.y + S(4))),
                        ImGui::GetColorU32(th.textSecondary), z.name);
        }

        // Crisp integer-snapped vertical log-frequency grid lines
        const float gridHz[10] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000};
        for (float f : gridHz) {
            float x = std::floor(freqToX(f)) + 0.5f;
            dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1), ImGui::GetColorU32(th.graphGrid), 1.0f);
            std::string lbl = formatFreqShort(f);
            ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
            float tx = std::clamp(x - sz.x * 0.5f, gPos.x + 2.0f, gPos.x + gSize.x - sz.x - 2.0f);
            dl->AddText(ImVec2(std::floor(tx), std::floor(plotY1 + S(4))), ImGui::GetColorU32(th.textSecondary), lbl.c_str());
        }

        // Crisp horizontal dB grid lines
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
            dl->AddText(ImVec2(std::floor(plotX0 - sz.x - S(8)), std::floor(y - sz.y * 0.5f)),
                        ImGui::GetColorU32(th.textSecondary), dbLbl);
        }

        // Smooth total EQ frequency response curve + smooth anti-aliased quad gradient fill!
        constexpr int kCurvePts = 220;
        ImVec2 curvePts[kCurvePts];
        const float zeroY = dbToY(0.0f);
        ImVec4 curveCol = isEqBypassed_ ? th.textSecondary : (isGameModeActive_ ? th.accentOrange : th.accent);

        ImU32 fillTopCol = ImGui::GetColorU32(ImVec4(curveCol.x, curveCol.y, curveCol.z, config_.darkTheme ? 0.24f : 0.18f));
        ImU32 fillZeroCol = ImGui::GetColorU32(ImVec4(curveCol.x, curveCol.y, curveCol.z, 0.02f));

        for (int i = 0; i < kCurvePts; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
            float hz = std::pow(10.0f, logMin + t * (logMax - logMin));
            float db = isEqBypassed_ ? 0.0f : editorEq_.totalMagnitudeDb(hz, false);
            curvePts[i] = ImVec2(plotX0 + t * plotW, dbToY(db));
        }

        // Smooth quad strip fill under curve (zero jagged vertical scanlines!)
        for (int i = 0; i + 1 < kCurvePts; ++i) {
            dl->AddQuadFilled(
                curvePts[i],
                curvePts[i + 1],
                ImVec2(curvePts[i + 1].x, zeroY),
                ImVec2(curvePts[i].x, zeroY),
                fillTopCol);
        }
        (void)fillZeroCol;

        // Selected single-band contribution preview curve
        if (!isEqBypassed_ && selectedBandIdx_ >= 0 && selectedBandIdx_ < static_cast<int>(editorEq_.bands.size())) {
            const auto& sb = editorEq_.bands[selectedBandIdx_];
            if (sb.enabled) {
                ImVec2 bandPts[kCurvePts];
                for (int i = 0; i < kCurvePts; ++i) {
                    float t = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
                    float hz = std::pow(10.0f, logMin + t * (logMax - logMin));
                    bandPts[i] = ImVec2(plotX0 + t * plotW, dbToY(EqProfile::bandMagnitudeDb(sb, hz)));
                }
                ImU32 sc = bandNodeColor(selectedBandIdx_);
                ImU32 scSoft = (sc & 0x00FFFFFF) | 0x78000000;
                dl->AddPolyline(bandPts, kCurvePts, scSoft, ImDrawFlags_None, 1.5f);
            }
        }

        // Crisp main total EQ response polyline
        dl->AddPolyline(curvePts, kCurvePts, ImGui::GetColorU32(curveCol), ImDrawFlags_None, 2.5f);

        // Interactive Canvas Overlay for Dragging Band Nodes + Mouse Wheel Q
        ImGui::SetCursorScreenPos(ImVec2(plotX0, plotY0));
        ImGui::InvisibleButton("##EqPlotCanvas", ImVec2(plotW, plotH));
        bool canvasHovered = ImGui::IsItemHovered();
        const ImVec2 mouse = ImGui::GetIO().MousePos;

        int hoveredNode = -1;
        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            const auto& b = editorEq_.bands[i];
            float nx = freqToX(b.freqHz);
            float ny = dbToY((b.type == EqFilterType::LP || b.type == EqFilterType::HP) ? 0.0f : b.gainDb);
            float dx = mouse.x - nx;
            float dy = mouse.y - ny;
            if (dx * dx + dy * dy <= S(16.0f) * S(16.0f)) {
                hoveredNode = static_cast<int>(i);
            }
        }

        if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredNode >= 0) {
            selectedBandIdx_ = hoveredNode;
            draggingGraphBand_ = hoveredNode;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            draggingGraphBand_ = -1;
        }
        if (draggingGraphBand_ >= 0 && draggingGraphBand_ < static_cast<int>(editorEq_.bands.size())) {
            auto& b = editorEq_.bands[draggingGraphBand_];
            float newHz = std::round(xToFreq(mouse.x));
            if (newHz >= 1000.0f) newHz = std::round(newHz / 10.0f) * 10.0f;
            b.freqHz = std::clamp(newHz, 20.0f, 20000.0f);
            if (b.type == EqFilterType::PK || b.type == EqFilterType::LS || b.type == EqFilterType::HS) {
                float newDb = std::round(yToDb(mouse.y) * 10.0f) / 10.0f;
                if (std::fabs(newDb) < 0.2f) newDb = 0.0f;
                b.gainDb = std::clamp(newDb, -15.0f, 15.0f);
            }
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        if (canvasHovered && hoveredNode >= 0 && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
            auto& b = editorEq_.bands[hoveredNode];
            selectedBandIdx_ = hoveredNode;
            float step = ImGui::GetIO().MouseWheel > 0.0f ? 0.1f : -0.1f;
            b.q = std::clamp(std::round((b.q + step) * 100.0f) / 100.0f, 0.2f, 10.0f);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }

        // Draw crisp glowing band nodes
        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            const auto& b = editorEq_.bands[i];
            float nx = freqToX(b.freqHz);
            float ny = dbToY((b.type == EqFilterType::LP || b.type == EqFilterType::HP) ? 0.0f : b.gainDb);
            ImU32 ncol = b.enabled ? bandNodeColor(i) : ImGui::GetColorU32(th.textSecondary);
            bool isSel = (static_cast<int>(i) == selectedBandIdx_);
            bool isHov = (static_cast<int>(i) == hoveredNode || static_cast<int>(i) == draggingGraphBand_);

            ImU32 haloCol = (ncol & 0x00FFFFFF) | (isSel || isHov ? 0x55000000 : 0x26000000);
            dl->AddCircleFilled(ImVec2(nx, ny), isSel || isHov ? S(11.5f) : S(8.5f), haloCol, 28);
            dl->AddCircleFilled(ImVec2(nx, ny), isSel || isHov ? S(6.0f) : S(4.8f), ncol, 24);
            dl->AddCircle(ImVec2(nx, ny), isSel || isHov ? S(6.0f) : S(4.8f), IM_COL32(255, 255, 255, 230), 24, 1.5f);

            if (isHov) {
                char tip[64];
                std::snprintf(tip, sizeof(tip), "F%d · %s Hz · %+.1f dB · Q %.2f",
                              static_cast<int>(i) + 1, formatFreqShort(b.freqHz).c_str(), b.gainDb, b.q);
                ImGui::SetTooltip("%s", tip);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::Dummy(ImVec2(1, S(2)));

    // 4. BOTTOM CARD: 100% Equal-Width Aligned Realtek Fader Deck (ZERO blank space, ZERO scrollbar!)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(10), S(8)));
    ImGui::BeginChild("##EqFaderDeck", ImVec2(width, faderCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const ImVec2 inner = ImGui::GetContentRegionAvail();
        const int totalCols = 1 + static_cast<int>(editorEq_.bands.size());
        const float colW = std::floor(inner.x / static_cast<float>(std::max(1, totalCols)));
        const float faderTrackH = std::max(S(96), inner.y - S(24));

        // Column 0: Preamp Fader
        if (drawPrecisionFader("##PreampFdr", &editorEq_.preampDb, -15.0f, 15.0f,
                               "Preamp", th.accent, selectedBandIdx_ == -1, true, th,
                               colW, faderTrackH, uiScale_)) {
            selectedBandIdx_ = -1;
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }

        // Columns 1..N: Filter Band Faders evenly spanning 100% of the deck width!
        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            ImGui::SameLine(0.0f, 0.0f);
            auto& b = editorEq_.bands[i];
            std::string fId = "##BandFdr_" + std::to_string(i);
            std::string lbl = formatFreqShort(b.freqHz);
            bool clicked = false;
            if (drawPrecisionFader(fId.c_str(), &b.gainDb, -15.0f, 15.0f,
                                   lbl.c_str(), th.accentOrange,
                                   selectedBandIdx_ == static_cast<int>(i), b.enabled, th,
                                   colW, faderTrackH, uiScale_, &clicked)) {
                selectedBandIdx_ = static_cast<int>(i);
                editorDirty_ = true;
                editorPreviewPending_ = true;
            }
            if (clicked) selectedBandIdx_ = static_cast<int>(i);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(1, S(2)));

    // 5. Precision Inspector Bar (with explicit -0.1 / +0.1 dB micro-step buttons!)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(9)));
    ImGui::BeginChild("##EqInspectorBar", ImVec2(width, inspectorH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float ctrlH = S(30);
        if (selectedBandIdx_ >= 0 && selectedBandIdx_ < static_cast<int>(editorEq_.bands.size())) {
            auto& b = editorEq_.bands[selectedBandIdx_];
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(th.accentOrange, "F%d", selectedBandIdx_ + 1);
            ImGui::SameLine(0.0f, S(8));
            if (ImGui::Checkbox("##BandOn", &b.enabled)) {
                editorDirty_ = true; editorPreviewPending_ = true;
            }

            ImGui::SameLine(0.0f, S(8));
            const char* types[5] = {"PK", "LS", "HS", "LP", "HP"};
            int tIdx = static_cast<int>(b.type);
            ImGui::SetNextItemWidth(S(64));
            if (ImGui::Combo("##TypeCmb", &tIdx, types, 5)) {
                b.type = static_cast<EqFilterType>(tIdx);
                editorDirty_ = true; editorPreviewPending_ = true;
            }

            ImGui::SameLine(0.0f, S(10));
            ImGui::TextColored(th.textSecondary, "Hz:");
            ImGui::SameLine(0.0f, S(4));
            ImGui::SetNextItemWidth(S(74));
            if (ImGui::InputFloat("##HzIn", &b.freqHz, 0.0f, 0.0f, "%.0f")) {
                b.freqHz = std::clamp(b.freqHz, 20.0f, 20000.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }

            ImGui::SameLine(0.0f, S(10));
            ImGui::TextColored(th.textSecondary, "dB:");
            ImGui::SameLine(0.0f, S(4));
            if (ImGui::Button("-0.1##DbMinus", ImVec2(S(42), ctrlH))) {
                b.gainDb = std::clamp(std::round((b.gainDb - 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::SameLine(0.0f, S(3));
            ImGui::SetNextItemWidth(S(64));
            if (ImGui::InputFloat("##DbIn", &b.gainDb, 0.0f, 0.0f, "%+.1f")) {
                b.gainDb = std::clamp(std::round(b.gainDb * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::SameLine(0.0f, S(3));
            if (ImGui::Button("+0.1##DbPlus", ImVec2(S(42), ctrlH))) {
                b.gainDb = std::clamp(std::round((b.gainDb + 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }

            ImGui::SameLine(0.0f, S(10));
            ImGui::TextColored(th.textSecondary, "Q:");
            ImGui::SameLine(0.0f, S(4));
            ImGui::SetNextItemWidth(S(62));
            if (ImGui::InputFloat("##QIn", &b.q, 0.0f, 0.0f, "%.2f")) {
                b.q = std::clamp(b.q, 0.2f, 10.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }

            // Right-aligned Add / Remove / Flat buttons
            float rightNeed = S(64 + 6 + 64 + 6 + 56);
            float rightX = ImGui::GetWindowWidth() - rightNeed - S(12);
            if (rightX > ImGui::GetCursorPosX() + S(8)) {
                ImGui::SameLine();
                ImGui::SetCursorPosX(rightX);
            } else {
                ImGui::SameLine(0.0f, S(8));
            }

            ImGui::BeginDisabled(editorEq_.bands.size() >= 12);
            if (ImGui::Button(L("+ 频段", "+ Band"), ImVec2(S(64), ctrlH))) {
                EqBand nb;
                nb.freqHz = 1000.0f;
                nb.gainDb = 0.0f;
                nb.q = 1.0f;
                editorEq_.bands.push_back(nb);
                selectedBandIdx_ = static_cast<int>(editorEq_.bands.size()) - 1;
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::EndDisabled();

            ImGui::SameLine(0.0f, S(6));
            ImGui::BeginDisabled(editorEq_.bands.size() <= 1);
            if (ImGui::Button(L("- 删除", "- Del"), ImVec2(S(64), ctrlH))) {
                editorEq_.bands.erase(editorEq_.bands.begin() + selectedBandIdx_);
                selectedBandIdx_ = std::min(selectedBandIdx_, static_cast<int>(editorEq_.bands.size()) - 1);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::EndDisabled();

            ImGui::SameLine(0.0f, S(6));
            if (ImGui::Button(L("归零", "Flat"), ImVec2(S(56), ctrlH))) {
                editorEq_.preampDb = 0.0f;
                for (auto& band : editorEq_.bands) band.gainDb = 0.0f;
                editorDirty_ = true; editorPreviewPending_ = true;
            }
        } else {
            // Preamp selected
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(th.accent, "%s", L("全局前置增益 (Preamp):", "Global Preamp:"));
            ImGui::SameLine(0.0f, S(8));
            if (ImGui::Button("-0.1##PreMinus", ImVec2(S(46), ctrlH))) {
                editorEq_.preampDb = std::clamp(std::round((editorEq_.preampDb - 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::SameLine(0.0f, S(4));
            ImGui::SetNextItemWidth(S(74));
            if (ImGui::InputFloat("##PreDbIn", &editorEq_.preampDb, 0.0f, 0.0f, "%+.1f")) {
                editorEq_.preampDb = std::clamp(std::round(editorEq_.preampDb * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::SameLine(0.0f, S(4));
            if (ImGui::Button("+0.1##PrePlus", ImVec2(S(46), ctrlH))) {
                editorEq_.preampDb = std::clamp(std::round((editorEq_.preampDb + 0.1f) * 10.0f) / 10.0f, -15.0f, 15.0f);
                editorDirty_ = true; editorPreviewPending_ = true;
            }
            ImGui::SameLine(0.0f, S(16));
            ImGui::TextColored(th.textSecondary, "%s", L("提示：滚轮悬停推子精确 ±0.1 dB，按住 Shift 拖动可超精细微调",
                                                         "Tip: Hover fader + Wheel = ±0.1 dB, Shift+Drag for fine control"));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::drawMicStudioPage(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::TextColored(th.textPrimary, "%s", L("麦克风实时处理工作室 (WASAPI 48 kHz)", "Microphone Studio Engine (WASAPI 48 kHz)"));
    ImGui::Dummy(ImVec2(1, S(2)));

    // 1. TOP CARD: Devices, Monitor Sidetone & Live Waveform + LED Meter
    const float topCardH = S(168);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##MicTopCard", ImVec2(width, topCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float innerW = ImGui::GetContentRegionAvail().x;
        const float lblW = S(76);
        const float rightBtnW = S(126);

        // Row 1: Input Mic + Channel + Start/Stop Engine
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textSecondary, "%s", L("输入麦克风", "Input Mic"));
        ImGui::SameLine(lblW);

        std::string curCapName = L("(未选择)", "(None)");
        for (const auto& d : captureDevices_) {
            if (d.id == config_.captureDeviceId) { curCapName = ConfigStore::wideToUtf8(d.name); break; }
        }
        const float chW = S(120);
        const float micComboW = std::max(S(160), innerW - lblW - chW - rightBtnW - S(20));
        ImGui::SetNextItemWidth(micComboW);
        if (ImGui::BeginCombo("##CapCmb", curCapName.c_str())) {
            for (const auto& d : captureDevices_) {
                std::string u = ConfigStore::wideToUtf8(d.name);
                if (ImGui::Selectable(u.c_str(), d.id == config_.captureDeviceId)) {
                    config_.captureDeviceId = d.id;
                    saveConfig();
                    if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
                }
            }
            ImGui::EndCombo();
        }

        ImGui::SameLine(0.0f, S(8));
        const char* chItems[3] = {L("混合 L+R", "Mix L+R"), L("声道1(左)", "Ch 1 (L)"), L("声道2(右)", "Ch 2 (R)")};
        int chIdx = static_cast<int>(config_.inputChannelMode);
        ImGui::SetNextItemWidth(chW);
        if (ImGui::Combo("##ChCmb", &chIdx, chItems, 3)) {
            config_.inputChannelMode = static_cast<InputChannelMode>(chIdx);
            saveConfig();
            if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
        }

        ImGui::SameLine(0.0f, S(10));
        bool running = router_.isRunning();
        if (drawSolidButton(running ? L("停止引擎", "Stop Engine") : L("启动引擎", "Start Engine"),
                            ImVec2(rightBtnW, S(30)),
                            running ? th.accentDanger : th.accentGreen,
                            running ? th.accentDangerHover : th.accentGreenHover,
                            running ? th.accentDangerActive : th.accentGreenActive)) {
            toggleMicEngine(!running);
        }

        // Row 2: Virtual Output + Refresh + Sound Panel
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textSecondary, "%s", L("虚拟输出", "Virtual Out"));
        ImGui::SameLine(lblW);

        std::string curVirtName = L("(无 / 仅监听测试)", "(None / Monitor Only)");
        for (const auto& d : virtualRenderDevices_) {
            if (d.id == config_.renderDeviceId) { curVirtName = ConfigStore::wideToUtf8(d.name); break; }
        }
        const float bRefW = S(68), bSndW = S(90);
        ImGui::SetNextItemWidth(std::max(S(160), innerW - lblW - bRefW - bSndW - S(16)));
        if (ImGui::BeginCombo("##VirtCmb", curVirtName.c_str())) {
            if (ImGui::Selectable(L("(无 / 仅监听测试)", "(None / Monitor Only)"), config_.renderDeviceId.empty())) {
                config_.renderDeviceId.clear();
                saveConfig();
                if (router_.isRunning()) { toggleMicEngine(false); if (config_.monitorEnabled) toggleMicEngine(true); }
            }
            for (const auto& d : virtualRenderDevices_) {
                std::string u = ConfigStore::wideToUtf8(d.name);
                if (ImGui::Selectable(u.c_str(), d.id == config_.renderDeviceId)) {
                    config_.renderDeviceId = d.id;
                    saveConfig();
                    if (router_.isRunning()) { toggleMicEngine(false); toggleMicEngine(true); }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(L("刷新", "Refresh"), ImVec2(bRefW, S(30)))) refreshAudioDevices();
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(L("声音面板", "Sound Cpl"), ImVec2(bSndW, S(30)))) {
            ShellExecuteW(hwnd_, L"open", L"control.exe", L"mmsys.cpl,,0", nullptr, SW_SHOW);
        }

        // Row 3: Sidetone Monitor + Live Waveform + 18-Segment LED Meter
        bool mon = config_.monitorEnabled;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(4));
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
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("监听耳返", "Sidetone"));
        ImGui::SameLine(0.0f, S(8));
        std::string curMonName = L("(默认耳机)", "(Default Output)");
        for (const auto& d : renderDevices_) {
            if (d.id == config_.monitorDeviceId) { curMonName = ConfigStore::wideToUtf8(d.name); break; }
        }
        ImGui::SetNextItemWidth(S(240));
        if (ImGui::BeginCombo("##MonDevCmb", curMonName.c_str())) {
            for (const auto& d : renderDevices_) {
                std::string u = ConfigStore::wideToUtf8(d.name);
                if (ImGui::Selectable(u.c_str(), d.id == config_.monitorDeviceId)) {
                    config_.monitorDeviceId = d.id;
                    saveConfig();
                    if (router_.isRunning() && config_.monitorEnabled) router_.updateMonitor(true, config_.monitorDeviceId);
                }
            }
            ImGui::EndCombo();
        }

        // Right side of Row 3: Compact ClearCast Live Waveform + 18-Segment LED Bar
        ImGui::SameLine(0.0f, S(12));
        const float meterW = std::max(S(160), ImGui::GetContentRegionAvail().x);
        const float meterH = S(30);
        ImVec2 mp = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(mp, ImVec2(mp.x + meterW, mp.y + meterH), ImGui::GetColorU32(th.graphBg), S(7));
        dl->AddRect(mp, ImVec2(mp.x + meterW, mp.y + meterH), ImGui::GetColorU32(th.cardBorder), S(7));

        const DspTelemetry& tel = router_.dsp().telemetry();
        float waveW = meterW * 0.44f;
        ImVec2 wPts[64];
        float midY = mp.y + meterH * 0.5f;
        int wIdx = tel.scopeWriteIdx.load(std::memory_order_relaxed);
        for (int i = 0; i < 64; ++i) {
            float tx = static_cast<float>(i) / 63.0f;
            float raw = tel.scopeSamples[(wIdx + i) % 64].load(std::memory_order_relaxed);
            float s = running ? std::clamp(raw * 2.4f, -1.0f, 1.0f) : 0.0f;
            wPts[i] = ImVec2(mp.x + S(8) + tx * (waveW - S(12)), midY - s * (meterH * 0.36f));
        }
        dl->AddPolyline(wPts, 64, ImGui::GetColorU32(running ? th.accent : th.textSecondary), ImDrawFlags_None, 1.8f);

        // 18-Segment LED Meter + VAD text
        const int segs = 18;
        float ledX0 = mp.x + waveW + S(8);
        float ledTotalW = meterW - waveW - S(16);
        float segGap = S(2.0f);
        float segW = std::max(2.0f, (ledTotalW - segGap * (segs - 1)) / segs);
        float level = running ? std::clamp(tel.outputPeak.load(std::memory_order_relaxed) * 1.45f, 0.0f, 1.0f) : 0.0f;
        int lit = static_cast<int>(std::round(level * segs));
        for (int s = 0; s < segs; ++s) {
            float sx = ledX0 + s * (segW + segGap);
            ImU32 scol = ImGui::GetColorU32(th.graphGrid);
            if (s < lit) {
                scol = (s < 12) ? ImGui::GetColorU32(th.accentGreen)
                                : ((s < 15) ? ImGui::GetColorU32(th.accentOrange) : ImGui::GetColorU32(th.accentDanger));
            }
            dl->AddRectFilled(ImVec2(sx, mp.y + S(6)), ImVec2(sx + segW, mp.y + S(14)), scol, S(2));
        }

        const bool gateIsOpen = tel.gateOpen.load(std::memory_order_relaxed);
        char statusBuf[64];
        if (!running) {
            std::snprintf(statusBuf, sizeof(statusBuf), "%s", L("待机中", "Idle"));
        } else {
            int vadPct = static_cast<int>(std::round(tel.vadProb.load(std::memory_order_relaxed) * 100.0f));
            std::snprintf(statusBuf, sizeof(statusBuf), "VAD %d%% · %s",
                          vadPct, gateIsOpen ? L("收音中", "Voice") : L("静音门控", "Gated"));
        }
        dl->AddText(ImVec2(ledX0, mp.y + S(15)),
                    ImGui::GetColorU32(running && gateIsOpen ? th.accentGreen : th.textSecondary), statusBuf);

        ImGui::Dummy(ImVec2(meterW, meterH));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(1, S(4)));

    // 2. BOTTOM SPLIT: Left = AI Denoise & De-Reverb, Right = Studio Voice FX & Fun FX
    const float cardGap = S(12);
    const float leftCardW = std::floor((width - cardGap) * 0.48f);
    const float rightCardW = width - cardGap - leftCardW;
    const float bottomCardH = std::max(S(310), height - ImGui::GetCursorPosY());

    // --- LEFT CARD: AI Denoise + De-Reverb + Calibration ---
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##MicAiCard", ImVec2(leftCardW, bottomCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        bool aiOn = config_.aiDenoiseEnabled;
        if (drawToggleSwitch("##AiOn", &aiOn, th.accentGreen, th, uiScale_)) {
            config_.aiDenoiseEnabled = aiOn;
            pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("AI 智能降噪与去回声", "AI Denoise & Room De-Reverb"));

        ImGui::Dummy(ImVec2(1, S(4)));

        // AI Engine selector + 2-Step Calibration button
        const bool dfAvail = DeepFilterLoader::isDllAvailable();
        const char* engItems[2] = {
            dfAvail ? "DeepFilterNet3 (48kHz)" : "DeepFilterNet3 (未下载)",
            "RNNoise (极轻量 ~3MB)"
        };
        int engIdx = (config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 && dfAvail) ? 0 : 1;
        const float calBtnW = S(124);
        ImGui::SetNextItemWidth(std::max(S(120), ImGui::GetContentRegionAvail().x - calBtnW - S(8)));
        if (ImGui::Combo("##AiEngCmb", &engIdx, engItems, 2)) {
            if (engIdx == 0 && !dfAvail) {
                noticePopupText_ = en ? "deep_filter_ladspa.dll not found next to Klara.exe."
                                      : "未在 Klara.exe 同目录找到 deep_filter_ladspa.dll。";
                openNoticeModal_ = true;
            } else {
                config_.aiEngine = (engIdx == 0) ? AiDenoiseEngine::DeepFilterNet3 : AiDenoiseEngine::Rnnoise;
                pushDspParams(); saveConfig();
            }
        }
        ImGui::SameLine(0.0f, S(8));
        if (drawSolidButton(L("两步校准向导", "Calibrate Mic"), ImVec2(calBtnW, S(30)),
                            th.accent, th.accentHover, th.accentActive)) {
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
                calibKeyHits_ = 0;
                calibNeedMoreVoice_ = false;
                router_.dsp().params().calibCancelRequested.store(false);
                router_.dsp().params().calibFinishVoiceRequested.store(false);
                router_.dsp().params().calibStartRequested.store(true);
                ImmAssociateContext(hwnd_, nullptr);
            }
        }

        ImGui::Dummy(ImVec2(1, S(8)));

        // 4 Spacious, Easy-to-Read Sliders with crisp left labels + right value text
        auto drawLabeledSliderInt = [&](const char* title, const char* id, int* val, int minV, int maxV, const char* fmt) -> bool {
            ImGui::TextColored(th.textSecondary, "%s", title);
            ImGui::SameLine();
            char vbuf[32];
            std::snprintf(vbuf, sizeof(vbuf), fmt, *val);
            float tw = ImGui::CalcTextSize(vbuf).x;
            ImGui::SetCursorPosX(ImGui::GetWindowWidth() - tw - S(14));
            ImGui::TextColored(th.textPrimary, "%s", vbuf);
            ImGui::SetNextItemWidth(-1.0f);
            bool ch = ImGui::SliderInt(id, val, minV, maxV, "");
            ImGui::Dummy(ImVec2(1, S(3)));
            return ch;
        };

        int aiPct = static_cast<int>(std::round(config_.aiDenoiseStrength * 100.0f));
        if (drawLabeledSliderInt(L("AI 降噪强度", "AI Denoise Strength"), "##SlAi", &aiPct, 0, 100, "%d%%")) {
            config_.aiDenoiseStrength = aiPct / 100.0f; pushDspParams(); saveConfig();
        }
        int vadPct = static_cast<int>(std::round(config_.vadGateThreshold * 100.0f));
        if (drawLabeledSliderInt(L("键盘过滤门控 (防打字声)", "Keyboard Gate (Hysteresis)"), "##SlVad", &vadPct, 0, 95, "%d%%")) {
            config_.vadGateThreshold = vadPct / 100.0f; pushDspParams(); saveConfig();
        }
        int drPct = static_cast<int>(std::round(config_.dereverbAmount * 100.0f));
        if (drawLabeledSliderInt(L("房间去回声 (De-Reverb)", "Room Echo Removal"), "##SlDr", &drPct, 0, 100, "%d%%")) {
            config_.dereverbAmount = drPct / 100.0f; pushDspParams(); saveConfig();
        }
        int gainDb = static_cast<int>(std::round(config_.inputGainDb));
        if (drawLabeledSliderInt(L("麦克风输入增益", "Mic Input Gain"), "##SlGain", &gainDb, -12, 24, "%+d dB")) {
            config_.inputGainDb = static_cast<float>(gainDb); pushDspParams(); saveConfig();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::SameLine(0.0f, cardGap);

    // --- RIGHT CARD: Studio Voice FX (2D Pad + Presets + Polish) & Fun FX ---
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##MicFxCard", ImVec2(rightCardW, bottomCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        bool fxOn = config_.voiceFxEnabled;
        if (drawToggleSwitch("##FxOn", &fxOn, th.accentGreen, th, uiScale_)) {
            config_.voiceFxEnabled = fxOn; pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("专业人声美化 (Voice Studio)", "Studio Voice FX"));

        ImGui::Dummy(ImVec2(1, S(4)));

        // 5 Clean Evenly-Spaced Voice Preset Pills
        const struct { const char* zh; const char* en; float x, y, w, d, c; } presets[5] = {
            {"原声",     "Flat",   0.00f, -0.50f, 0.00f, 0.00f, 0.00f},
            {"磁性电台", "Radio", -0.35f, -0.55f, 0.45f, 0.45f, 0.55f},
            {"唱见棚感", "Singer", 0.25f,  0.42f, 0.25f, 0.40f, 0.45f},
            {"清晰报点", "Comms",  0.35f, -0.50f, 0.15f, 0.40f, 0.45f},
            {"温柔陪聊", "Warm",  -0.15f,  0.22f, 0.35f, 0.50f, 0.35f}
        };
        const float pGap = S(6);
        const float pBtnW = std::floor((ImGui::GetContentRegionAvail().x - pGap * 4.0f) * 0.20f);
        for (int i = 0; i < 5; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, pGap);
            if (ImGui::Button(L(presets[i].zh, presets[i].en), ImVec2(pBtnW, S(28)))) {
                applyVoicePreset(presets[i].x, presets[i].y, presets[i].w, presets[i].d, presets[i].c);
            }
        }

        ImGui::Dummy(ImVec2(1, S(6)));

        // 2D Voice Color Pad (Left) + 3 Studio Sliders (Right)
        const float padW = S(156);
        const float padH = S(146);
        ImVec2 padPos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##Voice2DPad", ImVec2(padW, padH));
        bool padActive = ImGui::IsItemActive();
        bool padHov = ImGui::IsItemHovered();
        if (padActive) {
            ImVec2 mp = ImGui::GetIO().MousePos;
            config_.colorX = std::clamp(((mp.x - padPos.x) / padW) * 2.0f - 1.0f, -1.0f, 1.0f);
            config_.colorY = std::clamp(1.0f - ((mp.y - padPos.y) / padH) * 2.0f, -1.0f, 1.0f);
            config_.voiceFxEnabled = true;
            pushDspParams();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) saveConfig();
        if (padHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            config_.colorX = 0.0f; config_.colorY = -0.5f;
            pushDspParams(); saveConfig();
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.graphBg), S(8));
        dl->AddRect(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.cardBorder), S(8));
        float cx = std::floor(padPos.x + padW * 0.5f) + 0.5f;
        float cy = std::floor(padPos.y + padH * 0.5f) + 0.5f;
        dl->AddLine(ImVec2(padPos.x + S(10), cy), ImVec2(padPos.x + padW - S(10), cy), ImGui::GetColorU32(th.graphGrid), 1.0f);
        dl->AddLine(ImVec2(cx, padPos.y + S(20)), ImVec2(cx, padPos.y + padH - S(20)), ImGui::GetColorU32(th.graphGrid), 1.0f);

        const char* topLbl = L("空间环绕 FX", "Space FX");
        ImVec2 topSz = ImGui::CalcTextSize(topLbl);
        dl->AddText(ImVec2(cx - topSz.x * 0.5f, padPos.y + S(4)), ImGui::GetColorU32(th.textSecondary), topLbl);
        dl->AddText(ImVec2(padPos.x + S(6), padPos.y + padH - S(18)), ImGui::GetColorU32(th.textSecondary), L("浑厚 Lo", "Warm"));
        const char* hiLbl = L("清亮 Hi", "Bright");
        dl->AddText(ImVec2(padPos.x + padW - ImGui::CalcTextSize(hiLbl).x - S(6), padPos.y + padH - S(18)),
                    ImGui::GetColorU32(th.textSecondary), hiLbl);

        float dotX = padPos.x + (config_.colorX + 1.0f) * 0.5f * (padW - S(22)) + S(11);
        float dotY = padPos.y + (1.0f - (config_.colorY + 1.0f) * 0.5f) * (padH - S(28)) + S(14);
        ImVec4 dotCol = config_.voiceFxEnabled ? th.accentOrange : th.textSecondary;
        dl->AddCircleFilled(ImVec2(dotX, dotY), S(11.0f), ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, 0.25f)), 24);
        dl->AddCircleFilled(ImVec2(dotX, dotY), S(6.0f), ImGui::GetColorU32(dotCol), 20);
        dl->AddCircle(ImVec2(dotX, dotY), S(6.0f), IM_COL32(255, 255, 255, 230), 20, 1.5f);

        // Right column beside 2D pad: 3 studio polish sliders
        ImGui::SameLine(0.0f, S(12));
        ImGui::BeginGroup();
        const float slW = std::max(S(110), ImGui::GetContentRegionAvail().x);
        auto drawSmallSlider = [&](const char* title, const char* id, int* v) -> bool {
            ImGui::TextColored(th.textSecondary, "%s  %d%%", title, *v);
            ImGui::SetNextItemWidth(slW);
            bool ch = ImGui::SliderInt(id, v, 0, 100, "");
            ImGui::Dummy(ImVec2(1, S(2)));
            return ch;
        };
        int wPct = static_cast<int>(std::round(config_.warmthAmount * 100.0f));
        if (drawSmallSlider(L("磁性暖声", "Warmth"), "##SlWarm", &wPct)) {
            config_.warmthAmount = wPct / 100.0f; pushDspParams(); saveConfig();
        }
        int dPct = static_cast<int>(std::round(config_.deEsserAmount * 100.0f));
        if (drawSmallSlider(L("齿音消除", "De-Esser"), "##SlDeEss", &dPct)) {
            config_.deEsserAmount = dPct / 100.0f; pushDspParams(); saveConfig();
        }
        int cPct = static_cast<int>(std::round(config_.compAmount * 100.0f));
        if (drawSmallSlider(L("人声压缩", "Compressor"), "##SlComp", &cPct)) {
            config_.compAmount = cPct / 100.0f; pushDspParams(); saveConfig();
        }
        ImGui::EndGroup();

        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(6)));

        // Fun Voice Effects row
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textSecondary, "%s", L("趣味变声", "Fun Voice"));
        ImGui::SameLine(0.0f, S(8));
        int funIdx = static_cast<int>(config_.funVoiceMode);
        ImGui::SetNextItemWidth(S(182));
        if (ImGui::BeginCombo("##FunCmb", funModeName(funIdx, en))) {
            for (int i = 0; i < 8; ++i) {
                if (ImGui::Selectable(funModeName(i, en), i == funIdx)) {
                    config_.funVoiceMode = static_cast<FunVoiceMode>(i);
                    pushDspParams(); saveConfig();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, S(8));
        int funAmt = static_cast<int>(std::round(config_.funVoiceAmount * 100.0f));
        ImGui::SetNextItemWidth(std::max(S(60), ImGui::GetContentRegionAvail().x));
        if (ImGui::SliderInt("##SlFunAmt", &funAmt, 0, 100, L("程度 %d%%", "%d%%"))) {
            config_.funVoiceAmount = funAmt / 100.0f; pushDspParams(); saveConfig();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::drawGameAutoSwitchPage(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::TextColored(th.textPrimary, "%s", L("游戏自动切换 EQ（模式 A · 仅枚举进程名，反作弊完全安全）",
                                               "Auto Game EQ Switching (Mode A · Process-Name Only, Anti-Cheat Safe)"));
    ImGui::Dummy(ImVec2(1, S(4)));

    // 1. Top Card: Normal EQ & Game EQ Binding
    const float bindH = S(112);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
    ImGui::BeginChild("##GameBindCard", ImVec2(width, bindH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float halfW = std::floor((ImGui::GetContentRegionAvail().x - S(16)) * 0.5f);

        // Left: Normal EQ
        ImGui::BeginGroup();
        ImGui::TextColored(th.accent, "%s", L("● 日常 / 一般模式 EQ", "● Normal Mode EQ"));
        ImGui::Dummy(ImVec2(1, S(4)));
        ImGui::SetNextItemWidth(halfW);
        std::string normUtf8 = ConfigStore::wideToUtf8(config_.normalEqFile);
        if (ImGui::BeginCombo("##BindNormalEq", normUtf8.c_str())) {
            for (const auto& p : eqProfiles_) {
                std::string u = ConfigStore::wideToUtf8(p);
                if (ImGui::Selectable(u.c_str(), ConfigStore::toLower(p) == ConfigStore::toLower(config_.normalEqFile))) {
                    config_.normalEqFile = p;
                    saveConfig();
                    evaluateEqState(true);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndGroup();

        ImGui::SameLine(0.0f, S(16));

        // Right: Game EQ
        ImGui::BeginGroup();
        ImGui::TextColored(th.accentOrange, "%s", L("● 游戏运行中自动切换 EQ", "● Auto-Switched Game EQ"));
        ImGui::Dummy(ImVec2(1, S(4)));
        ImGui::SetNextItemWidth(halfW);
        std::string gameUtf8 = ConfigStore::wideToUtf8(config_.gameEqFile);
        if (ImGui::BeginCombo("##BindGameEq", gameUtf8.c_str())) {
            for (const auto& p : eqProfiles_) {
                std::string u = ConfigStore::wideToUtf8(p);
                if (ImGui::Selectable(u.c_str(), ConfigStore::toLower(p) == ConfigStore::toLower(config_.gameEqFile))) {
                    config_.gameEqFile = p;
                    saveConfig();
                    evaluateEqState(true);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndGroup();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(1, S(6)));

    // 2. Bottom Card: Monitored Game Process List
    const float listCardH = std::max(S(260), height - ImGui::GetCursorPosY());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
    ImGui::BeginChild("##GameListCard", ImVec2(width, listCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("已监控的游戏程序名单 (.exe)", "Monitored Game Executables (.exe)"));
        ImGui::SameLine();
        const float btn1W = S(176), btn2W = S(128);
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - btn1W - btn2W - S(24));
        if (drawSolidButton(L("+ 从运行中窗口添加", "+ From Running Window"), ImVec2(btn1W, S(32)),
                            th.accent, th.accentHover, th.accentActive)) {
            runningWindows_ = ProcessMonitor::listVisibleWindows();
            pickerFilter_[0] = '\0';
            openPickerModal_ = true;
        }
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(L("+ 手动选择 .exe", "+ Browse .exe"), ImVec2(btn2W, S(32)))) {
            browseExeFile();
        }

        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(8)));

        if (config_.gameProcesses.empty()) {
            ImGui::TextColored(th.textSecondary, "%s",
                L("尚未添加任何游戏。你可以打开游戏后点击上方「+ 从运行中窗口添加」一键加入。",
                  "No games added yet. Launch a game and click '+ From Running Window' above."));
        } else {
            int removeIdx = -1;
            const float rowW = ImGui::GetContentRegionAvail().x;
            for (size_t i = 0; i < config_.gameProcesses.size(); ++i) {
                const auto& gp = config_.gameProcesses[i];
                bool isRunningNow = (!activeGameName_.empty() && ConfigStore::toLower(gp) == ConfigStore::toLower(activeGameName_));
                ImGui::PushID(static_cast<int>(i));

                ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(10)));
                ImGui::BeginChild("##GameRow", ImVec2(rowW, S(48)), ImGuiChildFlags_Border,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(isRunningNow ? th.accentGreen : th.textPrimary, "%s", ConfigStore::wideToUtf8(gp).c_str());
                if (isRunningNow) {
                    ImGui::SameLine(0.0f, S(10));
                    ImGui::TextColored(th.accentGreen, "%s", L("● 运行中（已切至游戏 EQ）", "● Running (Game EQ Active)"));
                }
                ImGui::SameLine();
                ImGui::SetCursorPosX(rowW - S(92));
                if (drawSolidButton(L("移除", "Remove"), ImVec2(S(76), S(28)),
                                    th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                    removeIdx = static_cast<int>(i);
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
            if (removeIdx >= 0) {
                config_.gameProcesses.erase(config_.gameProcesses.begin() + removeIdx);
                saveConfig();
                evaluateEqState(true);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::runApoAction(bool isInstall, const std::wstring& targetGuid) {
    const bool en = (config_.language == AppLang::EnUS);
    bool micWasRunning = router_.isRunning();
    if (micWasRunning) router_.stop();

    std::wstring msg;
    if (isInstall) {
        KlaraApoInstaller::runElevatedInstall(targetGuid, en, msg);
    } else {
        KlaraApoInstaller::runElevatedUninstall(targetGuid, en, msg);
    }

    eapo_.clearCache();
    refreshApoStatus();
    evaluateEqState(true);
    if (micWasRunning) toggleMicEngine(true);

    noticePopupText_ = ConfigStore::wideToUtf8(msg);
    openNoticeModal_ = true;
}

void TrayApp::drawEngineSettingsPage(float width, float height) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::TextColored(th.textPrimary, "%s", L("独立音频引擎与偏好设置", "Standalone Audio Engine & Preferences"));
    ImGui::Dummy(ImVec2(1, S(4)));

    // 1. TOP CARD: KlaraAPO Standalone Audio Engine (Full-page, zero cramped modal!)
    const float prefCardH = S(132);
    const float apoCardH = std::max(S(310), height - ImGui::GetCursorPosY() - prefCardH - S(12));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
    ImGui::BeginChild("##ApoEngineCard", ImVec2(width, apoCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("KlaraAPO 独立音频引擎（完全脱离 Equalizer APO 依赖）",
                                                   "KlaraAPO Standalone Engine (Zero Equalizer APO Dependency)"));
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - S(104));
        if (ImGui::Button(L("刷新状态", "Refresh"), ImVec2(S(88), S(28)))) {
            refreshApoStatus();
        }

        ImGui::Dummy(ImVec2(1, S(4)));

        // Live Verified Status Banner
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(10)));
        ImGui::BeginChild("##ApoBanner", ImVec2(-1.0f, S(64)), ImGuiChildFlags_Border,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (apoStatus_.engineActiveInAudiodg) {
            char buf[256];
            if (en) {
                std::snprintf(buf, sizeof(buf),
                    "● KlaraAPO Verified Running in Windows Audio Engine (audiodg.exe)\n"
                    "   Stream: %d Hz · %d ch  |  Active Filters: %d  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [Bypass]" : "");
            } else {
                std::snprintf(buf, sizeof(buf),
                    "● KlaraAPO 独立音频引擎已在 Windows 音频管线 (audiodg.exe) 中实时生效！\n"
                    "   当前格式: %d Hz · %d 声道  |  生效频段: %d 段  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [原声直通]" : "");
            }
            ImGui::TextColored(th.accentGreen, "%s", buf);
        } else if (apoStatus_.anyEndpointInstalled) {
            ImGui::TextColored(th.accent, "%s",
                L("● KlaraAPO 已安装到耳机！请播放任意音乐/视频，若仍未变绿请点击下方「重装修复」重启音频管线。\n"
                  "   已支持自动停止依赖服务并完整冷重启 Windows 音频引擎，日常切换 EQ 无需管理员权限。",
                  "● KlaraAPO is installed! Play any audio to verify, or click 'Reinstall' below to reload Audiosrv.\n"
                  "   Everyday EQ switching runs without Administrator privileges."));
        } else if (eapo_.isEapoAvailable()) {
            ImGui::TextColored(th.accentOrange, "%s",
                L("● 当前处于 Equalizer APO 兼容模式。\n"
                  "   在下方为你的耳机点击「安装 KlaraAPO」，即可彻底脱离 Equalizer APO 独立运行（卸载可 100% 还原）。",
                  "● Currently in Equalizer APO compatibility mode.\n"
                  "   Click 'Install KlaraAPO' on your headphones below to run 100% standalone."));
        } else {
            ImGui::TextColored(th.accentDanger, "%s",
                L("● 尚未安装 KlaraAPO 独立引擎。\n"
                  "   在下方选择你的耳机或音箱并点击「安装 KlaraAPO」（仅安装时需一次管理员授权）。",
                  "● KlaraAPO is not installed yet. Click 'Install KlaraAPO' on your playback device below."));
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(1, S(6)));

        // Spacious Playback Endpoints List
        ImGui::BeginChild("##ApoDevList", ImVec2(-1.0f, ImGui::GetContentRegionAvail().y), ImGuiChildFlags_None);
        for (size_t i = 0; i < apoEndpoints_.size(); ++i) {
            const auto& ep = apoEndpoints_[i];
            ImGui::PushID(static_cast<int>(i));

            std::string nameUtf8 = ConfigStore::wideToUtf8(ep.friendlyName);
            if (ep.isDefault) nameUtf8 += en ? "   [Default]" : "   [默认设备]";

            const char* stateTxt = L("系统默认 / OEM", "System / OEM");
            ImVec4 stateCol = th.textSecondary;
            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                stateTxt = L("● KlaraAPO 已接管", "● KlaraAPO Installed");
                stateCol = th.accentGreen;
            } else if (ep.apoState == EndpointApoState::EqualizerApoInstalled) {
                stateTxt = L("● Equalizer APO", "● Equalizer APO");
                stateCol = th.accentOrange;
            }

            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(10)));
            ImGui::BeginChild("##EpRow", ImVec2(-1.0f, S(56)), ImGuiChildFlags_Border,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            const float rowW = ImGui::GetContentRegionAvail().x;

            ImGui::BeginGroup();
            ImGui::TextColored(th.textPrimary, "%s", nameUtf8.c_str());
            ImGui::TextColored(stateCol, "%s", stateTxt);
            ImGui::EndGroup();

            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                const float b1 = S(96), b2 = S(104);
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(rowW - b1 - b2 - S(8) + S(14), S(12)));
                if (drawSolidButton(L("重装修复", "Reinstall"), ImVec2(b1, S(32)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    runApoAction(true, ep.guid);
                }
                ImGui::SameLine(0.0f, S(8));
                if (drawSolidButton(L("卸载并还原", "Uninstall"), ImVec2(b2, S(32)),
                                    th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                    runApoAction(false, ep.guid);
                }
            } else {
                const float bW = S(136);
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(rowW - bW + S(14), S(12)));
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
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::Dummy(ImVec2(1, S(4)));

    // 2. BOTTOM CARD: Theme, Language & Auto-Start
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
    ImGui::BeginChild("##PrefsCard", ImVec2(width, prefCardH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Row 1: Theme + Language
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textSecondary, "%s", L("界面主题:", "Theme:"));
        ImGui::SameLine(0.0f, S(10));
        if (!config_.darkTheme) {
            drawSolidButton(L("浅色主题 (当前)", "Light (Active)"), ImVec2(S(136), S(32)),
                            th.accent, th.accentHover, th.accentActive);
        } else if (ImGui::Button(L("浅色主题", "Light"), ImVec2(S(112), S(32)))) {
            config_.darkTheme = false; themeDirty_ = true; saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        if (config_.darkTheme) {
            drawSolidButton(L("暗色主题 (当前)", "Dark (Active)"), ImVec2(S(136), S(32)),
                            th.accent, th.accentHover, th.accentActive);
        } else if (ImGui::Button(L("暗色主题", "Dark"), ImVec2(S(112), S(32)))) {
            config_.darkTheme = true; themeDirty_ = true; saveConfig();
        }

        ImGui::SameLine(0.0f, S(28));
        ImGui::TextColored(th.textSecondary, "%s", L("语言:", "Language:"));
        ImGui::SameLine(0.0f, S(10));
        if (!en) {
            drawSolidButton("简体中文", ImVec2(S(96), S(32)), th.accent, th.accentHover, th.accentActive);
        } else if (ImGui::Button("简体中文", ImVec2(S(96), S(32)))) {
            config_.language = AppLang::ZhCN; saveConfig(); addOrUpdateTrayIcon();
        }
        ImGui::SameLine(0.0f, S(8));
        if (en) {
            drawSolidButton("English", ImVec2(S(96), S(32)), th.accent, th.accentHover, th.accentActive);
        } else if (ImGui::Button("English", ImVec2(S(96), S(32)))) {
            config_.language = AppLang::EnUS; saveConfig(); addOrUpdateTrayIcon();
        }

        ImGui::Dummy(ImVec2(1, S(10)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(8)));

        // Row 2: Auto-Start toggle
        bool autoRun = autoRunEnabled_;
        if (drawToggleSwitch("##AutoRunToggle", &autoRun, th.accentGreen, th, uiScale_)) {
            autoRunEnabled_ = autoRun;
            config_.startMinimized = autoRun;
            ConfigStore::setAutoRunEnabled(autoRun);
            saveConfig();
        }
        ImGui::SameLine(0.0f, S(10));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.textPrimary, "%s", L("开机自动启动并静默隐藏至右下角托盘（零 GPU 占用）",
                                                   "Start with Windows minimized to tray (0% GPU usage)"));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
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
    ImGui::SetNextWindowSize(ImVec2(S(540), S(320)), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##CalibWizard", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        const DspTelemetry& tel = router_.dsp().telemetry();
        const auto dspPhase = static_cast<CalibPhase>(tel.calibPhase.load(std::memory_order_relaxed));

        if (calibUiPhase_ == CalibPhase::KeyboardStep) {
            ImGui::TextColored(th.accent, "%s", L("第 1/2 步 · 键盘与环境噪音采样（纯内存，绝不保存录音）",
                                                  "Step 1/2 · Keyboard & Room Noise Profile (RAM-Only)"));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(1, S(8)));
            ImGui::TextWrapped("%s", L("请保持安静不要说话，用力连续敲击键盘任意按键（已自动屏蔽输入法与按键提示音）。",
                                       "Stay silent and type firmly on your keyboard (IME & system key beeps are silenced)."));
            ImGui::Dummy(ImVec2(1, S(12)));

            int framesLeft = tel.calibKeyFramesLeft.load(std::memory_order_relaxed);
            float prog = std::clamp(1.0f - static_cast<float>(framesLeft) / 400.0f, 0.0f, 1.0f);
            ImGui::ProgressBar(prog, ImVec2(-1.0f, S(24)));
            ImGui::Dummy(ImVec2(1, S(8)));

            char stat[128];
            std::snprintf(stat, sizeof(stat), L("已捕获敲击: %d 次  |  实时噪音峰值: %.0f%%", "Keystrokes: %d  |  Noise Peak: %.0f%%"),
                          calibKeyHits_, std::clamp(tel.inputPeak.load(std::memory_order_relaxed) * 100.0f, 0.0f, 100.0f));
            ImGui::TextColored(th.textSecondary, "%s", stat);

            if (dspPhase == CalibPhase::VoiceStep) {
                calibUiPhase_ = CalibPhase::VoiceStep;
                calibNeedMoreVoice_ = false;
            }

            ImGui::SetCursorPosY(S(268));
            if (ImGui::Button(L("取消校准", "Cancel"), ImVec2(S(110), S(32)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        } else if (calibUiPhase_ == CalibPhase::VoiceStep) {
            ImGui::TextColored(th.accentGreen, "%s", L("第 2/2 步 · 自由节奏人声校准（不限时，读完按回车确认）",
                                                       "Step 2/2 · User-Paced Voice Calibration (Press Enter When Done)"));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(1, S(8)));
            ImGui::TextWrapped("%s", L("请用平时打游戏/语音时的正常语速和音量，从容朗读下面诗句：",
                                       "Read the sentence below at your normal speaking voice & pace:"));

            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::BeginChild("##PoemBox", ImVec2(-1.0f, S(68)), ImGuiChildFlags_Border, ImGuiWindowFlags_NoScrollbar);
            ImGui::Dummy(ImVec2(1, S(6)));
            ImGui::TextColored(th.textPrimary, "%s",
                L("  「清风徐来，水波不兴。举酒属客，诵明月之诗，歌窈窕之章。」",
                  "  \"The quick brown fox jumps over the lazy dog, loud and clear.\""));
            ImGui::EndChild();
            ImGui::PopStyleColor();

            ImGui::Dummy(ImVec2(1, S(8)));
            float voiceSec = tel.calibVoiceSec.load(std::memory_order_relaxed);
            char vstat[128];
            std::snprintf(vstat, sizeof(vstat), L("已采集有效语音: %.1f 秒  |  当前麦克风电平: %.0f%%",
                                                  "Voice captured: %.1f s  |  Mic level: %.0f%%"),
                          voiceSec, std::clamp(tel.inputPeak.load(std::memory_order_relaxed) * 100.0f, 0.0f, 100.0f));
            ImGui::TextColored(voiceSec >= 0.3f ? th.accentGreen : th.textSecondary, "%s", vstat);

            if (calibNeedMoreVoice_) {
                ImGui::TextColored(th.accentDanger, "%s", L("还没收到清晰人声，请对着麦克风再念一句后再按确认。",
                                                            "No clear voice detected yet. Please speak once more."));
            }

            if (dspPhase == CalibPhase::Done) {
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
                    L("校准完成！已自动优化参数：\n输入增益 %+.0f dB | AI 降噪 %.0f%% | 键盘门控 %.0f%% | 去回声 %.0f%%",
                      "Calibration Complete!\nGain %+.0f dB | AI Denoise %.0f%% | Gate %.0f%% | De-Reverb %.0f%%"),
                    gain, aiStr * 100.0f, vadG * 100.0f, drAmt * 100.0f);
                noticePopupText_ = doneMsg;
                openNoticeModal_ = true;
            }

            ImGui::SetCursorPosY(S(268));
            bool enterPressed = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
            if (drawSolidButton(L("念完了，确认校准 (Enter)", "Done, Finish (Enter)"), ImVec2(S(220), S(32)),
                                th.accentGreen, th.accentGreenHover, th.accentGreenActive) || enterPressed) {
                if (voiceSec < 0.15f) {
                    calibNeedMoreVoice_ = true;
                } else {
                    router_.dsp().params().calibFinishVoiceRequested.store(true);
                }
            }
            ImGui::SameLine(0.0f, S(10));
            if (ImGui::Button(L("取消", "Cancel"), ImVec2(S(96), S(32)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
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
    ImGui::SetNextWindowSize(ImVec2(S(560), S(390)), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##WindowPicker", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(th.textPrimary, "%s", L("从当前运行中窗口一键添加游戏 (.exe)", "Add Game from Running Windows (.exe)"));
        ImGui::Separator();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##PickFilter", L("输入关键字过滤窗口或进程名...", "Filter windows or process names..."),
                                 pickerFilter_, sizeof(pickerFilter_));
        std::string flt = pickerFilter_;
        std::transform(flt.begin(), flt.end(), flt.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        ImGui::BeginChild("##WinList", ImVec2(0, S(268)), ImGuiChildFlags_Border);
        for (const auto& e : runningWindows_) {
            std::string title = ConfigStore::wideToUtf8(e.windowTitle);
            std::string exe = ConfigStore::wideToUtf8(e.processName);
            std::string combined = title + "   [" + exe + "]";
            if (!flt.empty()) {
                std::string low = combined;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (low.find(flt) == std::string::npos) continue;
            }
            if (ImGui::Selectable(combined.c_str(), false, 0, ImVec2(0, S(26)))) {
                addGameProcess(e.processName);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndChild();

        ImGui::Dummy(ImVec2(1, S(4)));
        if (ImGui::Button(L("关闭", "Close"), ImVec2(S(100), S(32))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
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
    ImGui::SetNextWindowSize(ImVec2(S(420), S(162)), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##SaveAsEq", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(th.textPrimary, "%s",
            saveAsIsNew_ ? L("新建本地 EQ 配置文件 (.txt)", "Create New Local EQ Profile (.txt)")
                         : L("另存 EQ 配置到 eq_profiles\\", "Save EQ Profile As"));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::SetNextItemWidth(-1.0f);
        bool enterPressed = ImGui::InputText("##EqNameIn", saveAsNameBuf_, sizeof(saveAsNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(1, S(10)));

        if (drawSolidButton(L("保存", "Save"), ImVec2(S(104), S(32)), th.accent, th.accentHover, th.accentActive) || enterPressed) {
            std::string raw = saveAsNameBuf_;
            if (!raw.empty()) {
                if (raw.size() < 4 || raw.substr(raw.size() - 4) != ".txt") raw += ".txt";
                std::wstring wname = ConfigStore::utf8ToWide(raw);
                if (saveAsIsNew_) {
                    editorEq_ = EqProfile::makeDefaultFlat(wname);
                }
                saveEditorEq(wname);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(L("取消", "Cancel"), ImVec2(S(92), S(32))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void TrayApp::refreshApoStatus() {
    apoEndpoints_ = KlaraApoInstaller::enumerateRenderEndpoints();
    apoStatus_ = KlaraApoInstaller::queryStatus();
}

void TrayApp::loadProfileIntoEditor(const std::wstring& fileName) {
    namespace fs = std::filesystem;
    fs::path full = fs::path(eapo_.localProfilesDir()) / fileName;
    if (!EqProfile::loadFromFile(full.wstring(), editorEq_)) {
        editorEq_ = EqProfile::makeDefaultFlat(fileName);
    }
    selectedBandIdx_ = editorEq_.bands.empty() ? -1 : 0;
    editorDirty_ = false;
    editorPreviewPending_ = false;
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
    editorEq_.fileName = targetName;
    if (editorEq_.saveToFile(full.wstring())) {
        editorDirty_ = false;
        editorPreviewPending_ = false;
        refreshEqProfiles();
        std::wstring err;
        const std::wstring& activeFile = isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile;
        if (!isEqBypassed_ && ConfigStore::toLower(activeFile) == ConfigStore::toLower(targetName)) {
            eapo_.applyLocalProfile(targetName, config_.language == AppLang::EnUS, err, true);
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
    std::wstring matchedGame;
    if (config_.eqMode == EqSwitchMode::ForceGame) wantGame = true;
    else if (config_.eqMode == EqSwitchMode::ForceNormal) wantGame = false;
    else {
        matchedGame = ProcessMonitor::findRunningGame(config_.gameProcesses);
        wantGame = !matchedGame.empty();
    }

    const bool stateChanged = isEqBypassed_ || (wantGame != isGameModeActive_) || (matchedGame != activeGameName_);
    isEqBypassed_ = false;
    isGameModeActive_ = wantGame;
    activeGameName_ = matchedGame;

    const std::wstring& targetFile = wantGame ? config_.gameEqFile : config_.normalEqFile;
    if (forceApply || stateChanged) {
        std::wstring err;
        if (!targetFile.empty()) {
            if (!eapo_.applyLocalProfile(targetFile, isEn, err, forceApply)) lastErrorText_ = err;
            else lastErrorText_.clear();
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

void TrayApp::applyVoicePreset(float x, float y, float warmth, float deEsser, float comp) {
    config_.voiceFxEnabled = true;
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
        addGameProcess(std::filesystem::path(fileBuf).filename().wstring());
    }
}

void TrayApp::saveConfig() {
    ConfigStore::save(config_);
}

void TrayApp::hideToTray() {
    ShowWindow(hwnd_, SW_HIDE);
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void TrayApp::showFromTray() {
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
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                resizeWidth_ = LOWORD(lParam);
                resizeHeight_ = HIWORD(lParam);
            }
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::round(960.0f * uiScale_));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::round(600.0f * uiScale_));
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
                evaluateEqState(false);
                if (IsWindowVisible(hwnd_)) {
                    apoStatus_ = KlaraApoInstaller::queryStatus();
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
