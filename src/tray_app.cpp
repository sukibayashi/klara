#include "tray_app.h"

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
    ImVec4 headerBg;
    ImVec4 cardBg;
    ImVec4 cardBorder;
    ImVec4 inputBg;
    ImVec4 inputHover;
    ImVec4 textPrimary;
    ImVec4 textSecondary;
    ImVec4 accent;       // Primary Cyan/Sky Blue
    ImVec4 accentGame;   // Vibrant Orange (Game / Realtek Faders)
    ImVec4 accentGreen;  // Success / NVIDIA Toggle / Active Game Badge
    ImVec4 accentDanger;
    ImVec4 graphBg;
    ImVec4 graphGrid;
    ImVec4 graphZero;
};

ThemePalette getTheme(bool dark) {
    if (dark) {
        return {
            ImVec4(0.071f, 0.086f, 0.122f, 1.0f), // #12161F winBg
            ImVec4(0.094f, 0.114f, 0.157f, 1.0f), // #181D28 headerBg
            ImVec4(0.114f, 0.133f, 0.180f, 1.0f), // #1D222E cardBg
            ImVec4(0.180f, 0.212f, 0.282f, 1.0f), // #2E3648 cardBorder
            ImVec4(0.145f, 0.173f, 0.235f, 1.0f), // #252C3C inputBg
            ImVec4(0.195f, 0.231f, 0.314f, 1.0f), // #323B50 inputHover
            ImVec4(0.945f, 0.961f, 0.980f, 1.0f), // #F1F5F9 textPrimary
            ImVec4(0.580f, 0.639f, 0.722f, 1.0f), // #94A3B8 textSecondary
            ImVec4(0.133f, 0.827f, 0.933f, 1.0f), // #22D3EE accent cyan
            ImVec4(0.976f, 0.451f, 0.086f, 1.0f), // #F97316 accentGame orange
            ImVec4(0.133f, 0.773f, 0.369f, 1.0f), // #22C55E accentGreen
            ImVec4(0.937f, 0.267f, 0.267f, 1.0f), // #EF4444 accentDanger
            ImVec4(0.055f, 0.075f, 0.106f, 1.0f), // #0E131B graphBg
            ImVec4(0.140f, 0.180f, 0.240f, 1.0f), // graphGrid
            ImVec4(0.280f, 0.340f, 0.430f, 1.0f), // graphZero
        };
    }
    return {
        ImVec4(0.933f, 0.949f, 0.969f, 1.0f), // #EEF2F7 winBg
        ImVec4(1.000f, 1.000f, 1.000f, 1.0f), // #FFFFFF headerBg
        ImVec4(1.000f, 1.000f, 1.000f, 1.0f), // #FFFFFF cardBg
        ImVec4(0.835f, 0.867f, 0.910f, 1.0f), // #D5DDE8 cardBorder
        ImVec4(0.945f, 0.961f, 0.980f, 1.0f), // #F1F5F9 inputBg
        ImVec4(0.886f, 0.914f, 0.949f, 1.0f), // #E2E8F0 inputHover
        ImVec4(0.059f, 0.090f, 0.165f, 1.0f), // #0F172A textPrimary
        ImVec4(0.320f, 0.390f, 0.490f, 1.0f), // #52637D textSecondary
        ImVec4(0.008f, 0.518f, 0.780f, 1.0f), // #0284C7 accent sky blue
        ImVec4(0.918f, 0.345f, 0.047f, 1.0f), // #EA580C accentGame warm orange
        ImVec4(0.086f, 0.639f, 0.290f, 1.0f), // #16A34A accentGreen
        ImVec4(0.863f, 0.149f, 0.149f, 1.0f), // #DC2626 accentDanger
        ImVec4(0.969f, 0.980f, 0.992f, 1.0f), // #F7FAFD graphBg
        ImVec4(0.860f, 0.895f, 0.935f, 1.0f), // graphGrid
        ImVec4(0.680f, 0.740f, 0.810f, 1.0f), // graphZero
    };
}

ImU32 bandNodeColor(size_t idx) {
    static const ImU32 kCols[10] = {
        IM_COL32(168, 85, 247, 255),  // Purple
        IM_COL32(59, 130, 246, 255),  // Blue
        IM_COL32(236, 72, 153, 255),  // Pink
        IM_COL32(244, 63, 94, 255),   // Rose
        IM_COL32(249, 115, 22, 255),  // Orange
        IM_COL32(234, 179, 8, 255),   // Gold
        IM_COL32(132, 204, 22, 255),  // Lime
        IM_COL32(20, 184, 166, 255),  // Teal
        IM_COL32(34, 211, 238, 255),  // Cyan
        IM_COL32(56, 189, 248, 255)   // Sky
    };
    return kCols[idx % 10];
}

// NVIDIA Broadcast / SteelSeries style capsule toggle switch
bool drawToggleSwitch(const char* strId, bool* v, const ImVec4& onCol, const ThemePalette& th) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float height = 20.0f;
    const float width = 38.0f;
    const float radius = height * 0.5f;

    ImGui::InvisibleButton(strId, ImVec2(width, height));
    bool clicked = ImGui::IsItemClicked();
    if (clicked) *v = !(*v);

    ImU32 bgCol = *v ? ImGui::GetColorU32(onCol) : ImGui::GetColorU32(th.cardBorder);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), bgCol, radius);

    float knobX = *v ? (p.x + width - radius) : (p.x + radius);
    dl->AddCircleFilled(ImVec2(knobX, p.y + radius), radius - 2.5f, IM_COL32(255, 255, 255, 255));
    return clicked;
}

// Realtek Audio Console style glowing vertical fader with hover value bubble
bool drawRealtekFader(const char* id, float* val, float minV, float maxV,
                      const char* bottomLabel, const ImVec4& glowCol,
                      bool selected, bool enabled, const ThemePalette& th,
                      float width = 44.0f, float height = 112.0f, bool* outClicked = nullptr) {
    ImGui::BeginGroup();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImGui::InvisibleButton(id, ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    if (outClicked && ImGui::IsItemClicked()) *outClicked = true;

    bool changed = false;
    const float padY = 8.0f;
    const float trackTop = pos.y + padY;
    const float trackBot = pos.y + height - padY;
    const float trackH = trackBot - trackTop;
    const float centerX = pos.x + width * 0.5f;

    if (active) {
        float mouseY = ImGui::GetIO().MousePos.y;
        float norm = 1.0f - std::clamp((mouseY - trackTop) / trackH, 0.0f, 1.0f);
        float newVal = minV + norm * (maxV - minV);
        // Snap cleanly to 0.1 dB increments (0.0 dB sticky snap within 0.25dB)
        newVal = std::round(newVal * 10.0f) / 10.0f;
        if (std::fabs(newVal) < 0.25f) newVal = 0.0f;
        if (std::fabs(newVal - *val) > 0.01f) {
            *val = newVal;
            changed = true;
        }
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        *val = 0.0f;
        changed = true;
    }

    // Subtle highlight card behind selected fader
    if (selected) {
        dl->AddRectFilled(ImVec2(pos.x + 2, pos.y), ImVec2(pos.x + width - 2, pos.y + height),
                          ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.12f)), 6.0f);
        dl->AddRect(ImVec2(pos.x + 2, pos.y), ImVec2(pos.x + width - 2, pos.y + height),
                    ImGui::GetColorU32(ImVec4(glowCol.x, glowCol.y, glowCol.z, 0.45f)), 6.0f);
    }

    // Center vertical rail
    dl->AddRectFilled(ImVec2(centerX - 2.0f, trackTop), ImVec2(centerX + 2.0f, trackBot),
                      ImGui::GetColorU32(th.graphGrid), 2.0f);

    float normVal = std::clamp((*val - minV) / (maxV - minV), 0.0f, 1.0f);
    float normZero = std::clamp((0.0f - minV) / (maxV - minV), 0.0f, 1.0f);
    float thumbY = trackBot - normVal * trackH;
    float zeroY = trackBot - normZero * trackH;

    // 0 dB tick mark
    dl->AddLine(ImVec2(centerX - 8.0f, zeroY), ImVec2(centerX + 8.0f, zeroY),
                ImGui::GetColorU32(th.graphZero), 1.0f);

    // Realtek-style glowing orange/cyan bar from 0 dB to thumb
    ImVec4 activeCol = enabled ? glowCol : th.textSecondary;
    float fillTop = std::min(thumbY, zeroY);
    float fillBot = std::max(thumbY, zeroY);
    if (fillBot - fillTop > 1.0f) {
        dl->AddRectFilled(ImVec2(centerX - 2.5f, fillTop), ImVec2(centerX + 2.5f, fillBot),
                          ImGui::GetColorU32(activeCol), 2.0f);
    }

    // Sleek horizontal pill thumb (Realtek Audio Console signature look!)
    float thumbW = active ? 22.0f : 19.0f;
    float thumbH = 7.5f;
    dl->AddRectFilled(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                      ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                      ImGui::GetColorU32(activeCol), 3.5f);
    dl->AddRect(ImVec2(centerX - thumbW * 0.5f, thumbY - thumbH * 0.5f),
                ImVec2(centerX + thumbW * 0.5f, thumbY + thumbH * 0.5f),
                IM_COL32(255, 255, 255, 160), 3.5f);

    // Floating numeric bubble on hover or drag (like Realtek's "6.4" callout!)
    if (hovered || active) {
        char valBuf[16];
        std::snprintf(valBuf, sizeof(valBuf), "%+.1f", *val);
        ImVec2 txtSz = ImGui::CalcTextSize(valBuf);
        float bx = centerX - txtSz.x * 0.5f - 4.0f;
        float by = std::max(pos.y - 2.0f, thumbY - 26.0f);
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + txtSz.x + 8.0f, by + txtSz.y + 4.0f),
                          ImGui::GetColorU32(th.cardBg), 4.0f);
        dl->AddRect(ImVec2(bx, by), ImVec2(bx + txtSz.x + 8.0f, by + txtSz.y + 4.0f),
                    ImGui::GetColorU32(activeCol), 4.0f);
        dl->AddText(ImVec2(bx + 4.0f, by + 2.0f), ImGui::GetColorU32(th.textPrimary), valBuf);
    }

    // Bottom frequency label centered under fader
    ImVec2 lblSz = ImGui::CalcTextSize(bottomLabel);
    dl->AddText(ImVec2(centerX - lblSz.x * 0.5f, pos.y + height + 2.0f),
                ImGui::GetColorU32(selected ? th.textPrimary : th.textSecondary), bottomLabel);
    ImGui::Dummy(ImVec2(width, 16.0f));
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
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL levels[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
        D3D11_SDK_VERSION, &sd, &swapChain_, &d3dDevice_, &featureLevel, &d3dContext_);
    if (FAILED(hr)) {
        // Software WARP fallback if no DX11 hardware device
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
            D3D11_SDK_VERSION, &sd, &swapChain_, &d3dDevice_, &featureLevel, &d3dContext_);
    }
    if (FAILED(hr)) return false;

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
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (Win10 20H1+ & Win11)
    DwmSetWindowAttribute(hwnd_, 20, &useDark, sizeof(useDark));
}

void TrayApp::applyImGuiTheme() {
    ThemePalette th = getTheme(config_.darkTheme);
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 0.0f;
    st.ChildRounding = 10.0f;
    st.FrameRounding = 6.0f;
    st.PopupRounding = 8.0f;
    st.GrabRounding = 6.0f;
    st.ScrollbarRounding = 6.0f;
    st.TabRounding = 6.0f;
    st.WindowPadding = ImVec2(14.0f, 10.0f);
    st.FramePadding = ImVec2(9.0f, 5.0f);
    st.ItemSpacing = ImVec2(8.0f, 7.0f);
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = config_.darkTheme ? 0.0f : 1.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]        = th.winBg;
    c[ImGuiCol_ChildBg]         = th.cardBg;
    c[ImGuiCol_PopupBg]         = th.cardBg;
    c[ImGuiCol_Border]          = th.cardBorder;
    c[ImGuiCol_Text]            = th.textPrimary;
    c[ImGuiCol_TextDisabled]    = th.textSecondary;
    c[ImGuiCol_FrameBg]         = th.inputBg;
    c[ImGuiCol_FrameBgHovered]  = th.inputHover;
    c[ImGuiCol_FrameBgActive]   = th.inputHover;
    c[ImGuiCol_Button]          = th.inputBg;
    c[ImGuiCol_ButtonHovered]   = th.inputHover;
    c[ImGuiCol_ButtonActive]    = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.35f);
    c[ImGuiCol_Header]          = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.22f);
    c[ImGuiCol_HeaderHovered]   = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.34f);
    c[ImGuiCol_HeaderActive]    = ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.48f);
    c[ImGuiCol_SliderGrab]      = th.accent;
    c[ImGuiCol_SliderGrabActive]= th.accentGame;
    c[ImGuiCol_CheckMark]       = th.accent;
    c[ImGuiCol_Separator]       = th.cardBorder;
    c[ImGuiCol_TitleBg]         = th.headerBg;
    c[ImGuiCol_TitleBgActive]   = th.headerBg;
    c[ImGuiCol_ModalWindowDimBg]= ImVec4(0.0f, 0.0f, 0.0f, config_.darkTheme ? 0.62f : 0.35f);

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

    // Load initial EQ profile into graphical editor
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

    const float scale = static_cast<float>(dpi_) / 96.0f;
    int winW = static_cast<int>(1120.0f * scale);
    int winH = static_cast<int>(690.0f * scale);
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
    io.IniFilename = nullptr; // Don't clutter Desktop with imgui.ini!

    // Load crisp native Windows Microsoft YaHei font with compact Simplified Chinese + UI symbols
    // (Using ChineseSimplifiedCommon instead of ChineseFull cuts ~100 MB of font atlas RAM!)
    ImFontConfig fontCfg;
    fontCfg.OversampleH = 1;
    fontCfg.OversampleV = 1;
    fontCfg.PixelSnapH = true;

    static ImVector<ImWchar> compactRanges;
    if (compactRanges.empty()) {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
        builder.AddText("●·。「」（），！—、：±↔→←↑↓…～“”‘’【】"
                        "清风徐来水波不兴举酒属客诵明月之诗歌窈窕之章"
                        "啪塔齿音磁性暖声混响环绕门控滞回推子滤衰减增益"
                        "花栗鼠赛博恶魔战术对讲扩音喇叭浅色暗色托盘校准"
                        "擎噪辑拟屏晰聊独脱卸备载管线重启验证原卡态棚报陪");
        builder.BuildRanges(&compactRanges);
    }

    const float fontPx = std::round(16.5f * scale);
    const char* fontPaths[3] = {
        "C:\\Windows\\Fonts\\msyh.ttc",
        "C:\\Windows\\Fonts\\msyh.ttf",
        "C:\\Windows\\Fonts\\simhei.ttf"
    };
    bool fontLoaded = false;
    for (const char* fp : fontPaths) {
        if (std::filesystem::exists(fp)) {
            if (io.Fonts->AddFontFromFileTTF(fp, fontPx, &fontCfg, compactRanges.Data)) {
                fontLoaded = true;
                break;
            }
        }
    }
    if (!fontLoaded) io.Fonts->AddFontDefault();

    ImGui::GetStyle().ScaleAllSizes(scale);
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
        // When hidden in tray or minimized: block peacefully in GetMessageW -> 0% GPU & ~0% CPU!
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
            // During Step 1 keyboard calibration: swallow keys so IME & Windows error beep NEVER trigger!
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

        // Handle DX11 swapchain resize cleanly
        if (resizeWidth_ != 0 && resizeHeight_ != 0) {
            cleanupRenderTarget();
            swapChain_->ResizeBuffers(0, resizeWidth_, resizeHeight_, DXGI_FORMAT_UNKNOWN, 0);
            resizeWidth_ = resizeHeight_ = 0;
            createRenderTarget();
        }

        // Throttled live EQ preview apply (~75ms) when user drags EQ sliders
        if (editorPreviewPending_ && (GetTickCount64() - lastLiveApplyTick_ >= 75)) {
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
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
    ImGui::Begin("##KlaraRoot", nullptr, rootFlags);
    ImGui::PopStyleVar();

    drawTopHeader();
    ImGui::Spacing();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = 12.0f;
    const float leftW = std::floor((avail.x - gap) * 0.545f);
    const float rightW = avail.x - gap - leftW;

    drawLeftEqPane(leftW, avail.y);
    ImGui::SameLine(0.0f, gap);
    drawRightMicPane(rightW, avail.y);

    // Modals (rendered cleanly inside Klara -> main window NEVER loses foreground focus!)
    drawCalibWizardModal();
    drawWindowPickerModal();
    drawSaveAsEqModal();
    drawApoEngineModal();

    if (openNoticeModal_) {
        ImGui::OpenPopup("##NoticePopup");
        openNoticeModal_ = false;
    }
    if (ImGui::BeginPopupModal("##NoticePopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextWrapped("%s", noticePopupText_.c_str());
        ImGui::Spacing();
        if (ImGui::Button(config_.language == AppLang::EnUS ? "OK" : "确定", ImVec2(100, 0))) {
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

    swapChain_->Present(1, 0); // Smooth 60 FPS VSync
}

void TrayApp::drawTopHeader() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.headerBg);
    ImGui::BeginChild("##TopHeader", ImVec2(0, 44.0f), ImGuiChildFlags_Border, ImGuiWindowFlags_NoScrollbar);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 cur = ImGui::GetCursorScreenPos();

    // Minimalist Klara glowing emblem dot + waveform bars
    ImU32 brandCol = ImGui::GetColorU32(isGameModeActive_ ? th.accentGame : th.accent);
    dl->AddCircleFilled(ImVec2(cur.x + 12, cur.y + 13), 10.0f, brandCol);
    dl->AddLine(ImVec2(cur.x + 8, cur.y + 15), ImVec2(cur.x + 8, cur.y + 11), IM_COL32(255, 255, 255, 240), 2.0f);
    dl->AddLine(ImVec2(cur.x + 12, cur.y + 17), ImVec2(cur.x + 12, cur.y + 9), IM_COL32(255, 255, 255, 255), 2.2f);
    dl->AddLine(ImVec2(cur.x + 16, cur.y + 15), ImVec2(cur.x + 16, cur.y + 11), IM_COL32(255, 255, 255, 240), 2.0f);

    ImGui::Dummy(ImVec2(26, 1));
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3.0f);
    ImGui::TextColored(th.textPrimary, "Klara");
    ImGui::SameLine();
    ImGui::TextColored(th.textSecondary, "v1.1.10");

    // Standalone KlaraAPO Engine Status & Manager Button
    ImGui::SameLine(0.0f, 10.0f);
    {
        bool klaraOn = apoStatus_.anyEndpointInstalled;
        ImVec4 btnBg = klaraOn
            ? (apoStatus_.engineActiveInAudiodg ? th.accentGreen : th.accent)
            : th.accentGame;
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(btnBg.x, btnBg.y, btnBg.z, 0.22f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(btnBg.x, btnBg.y, btnBg.z, 0.36f));
        ImGui::PushStyleColor(ImGuiCol_Text, btnBg);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);
        const char* apoBtnTxt = klaraOn
            ? (apoStatus_.engineActiveInAudiodg ? L("● KlaraAPO 独立运行", "● KlaraAPO Active")
                                                : L("● KlaraAPO 已就绪", "● KlaraAPO Ready"))
            : L("安装独立 KlaraAPO", "Install KlaraAPO");
        if (ImGui::Button(apoBtnTxt, ImVec2(0, 26.0f))) {
            refreshApoStatus();
            openApoModal_ = true;
        }
        ImGui::PopStyleColor(3);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3.0f);
    }

    // Live EQ + Game Status Pill
    ImGui::SameLine(0.0f, 16.0f);
    std::string eqBadge;
    ImVec4 pillCol = th.accent;
    if (isEqBypassed_) {
        eqBadge = L("● 耳机原声 (EQ关闭)", "● Raw Audio (EQ Off)");
        pillCol = th.textSecondary;
    } else if (isGameModeActive_) {
        eqBadge = std::string(L("● 游戏模式: ", "● Game Mode: ")) + ConfigStore::wideToUtf8(config_.gameEqFile);
        if (!activeGameName_.empty()) eqBadge += " [" + ConfigStore::wideToUtf8(activeGameName_) + "]";
        pillCol = th.accentGame;
    } else {
        eqBadge = std::string(L("● 一般模式: ", "● Normal EQ: ")) + ConfigStore::wideToUtf8(config_.normalEqFile);
        pillCol = th.accent;
    }
    ImGui::TextColored(pillCol, "%s", eqBadge.c_str());

    if (router_.isRunning()) {
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::TextColored(th.accentGreen, "%s", L("● 麦克风运行中", "● Mic Active"));
    }
    if (config_.funVoiceMode != FunVoiceMode::Off) {
        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(th.accentGame, "[FX: %s]", funModeName(static_cast<int>(config_.funVoiceMode), en));
    }

    // Right-aligned Theme / Language / Hide to Tray buttons
    const float btnW1 = 78.0f, btnW2 = 72.0f, btnW3 = 94.0f;
    float rightStart = ImGui::GetWindowWidth() - (btnW1 + btnW2 + btnW3 + 32.0f);
    if (rightStart > ImGui::GetCursorPosX() + 10.0f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(rightStart);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - 3.0f);

        if (ImGui::Button(config_.darkTheme ? L("浅色主题", "Light") : L("暗色主题", "Dark"), ImVec2(btnW1, 26.0f))) {
            config_.darkTheme = !config_.darkTheme;
            themeDirty_ = true;
            saveConfig();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button(en ? "简体中文" : "English", ImVec2(btnW2, 26.0f))) {
            config_.language = en ? AppLang::ZhCN : AppLang::EnUS;
            saveConfig();
            addOrUpdateTrayIcon();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Button(L("缩至托盘", "To Tray"), ImVec2(btnW3, 26.0f))) {
            hideToTray();
        }
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void TrayApp::drawLeftEqPane(float paneWidth, float paneHeight) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::BeginChild("##LeftEqPane", ImVec2(paneWidth, paneHeight), ImGuiChildFlags_Border);

    // --- Section Title & Mode Segmented Bar ---
    ImGui::TextColored(th.textPrimary, "%s", L("耳机 EQ 图形调音台", "Headphone Parametric EQ Studio"));
    ImGui::SameLine();
    if (editorDirty_) {
        ImGui::TextColored(th.accentGame, "%s", L("● 实时试听中 (未保存)", "● Live Preview (Unsaved)"));
    } else if (!lastErrorText_.empty()) {
        ImGui::TextColored(th.accentDanger, "%s", ConfigStore::wideToUtf8(lastErrorText_).c_str());
    }

    // 4 Mode Pills ("EQ Off" FIRST!)
    const char* modeLabels[4] = {
        L("关闭 EQ (原声)", "EQ Off (Raw)"),
        L("自动检测游戏", "Auto Game"),
        L("强制一般 EQ", "Normal EQ"),
        L("强制游戏 EQ", "Game EQ")
    };
    float pillW = (ImGui::GetContentRegionAvail().x - 18.0f) * 0.25f;
    for (int m = 0; m < 4; ++m) {
        if (m > 0) ImGui::SameLine(0.0f, 6.0f);
        bool active = (static_cast<int>(config_.eqMode) == m);
        ImVec4 activeBg = (m == 0) ? th.textSecondary : ((m == 3 || (m == 1 && isGameModeActive_)) ? th.accentGame : th.accent);
        if (active) {
            ImGui::PushStyleColor(ImGuiCol_Button, activeBg);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, activeBg);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        }
        if (ImGui::Button(modeLabels[m], ImVec2(pillW, 26.0f))) {
            config_.eqMode = static_cast<EqSwitchMode>(m);
            saveConfig();
            evaluateEqState(true);
            if (m == 2 && !config_.normalEqFile.empty()) loadProfileIntoEditor(config_.normalEqFile);
            if (m == 3 && !config_.gameEqFile.empty()) loadProfileIntoEditor(config_.gameEqFile);
        }
        if (active) ImGui::PopStyleColor(3);
    }

    // Normal EQ & Game EQ selectors + Edit / Save / New / Save As / Delete
    const float comboW = 148.0f;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textSecondary, "%s", L("一般:", "Normal:"));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(comboW);
    std::string normalUtf8 = ConfigStore::wideToUtf8(config_.normalEqFile);
    if (ImGui::BeginCombo("##NormalEqCmb", normalUtf8.c_str())) {
        for (const auto& p : eqProfiles_) {
            std::string u = ConfigStore::wideToUtf8(p);
            bool sel = (ConfigStore::toLower(p) == ConfigStore::toLower(config_.normalEqFile));
            if (ImGui::Selectable(u.c_str(), sel)) {
                config_.normalEqFile = p;
                saveConfig();
                loadProfileIntoEditor(p);
                evaluateEqState(true);
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine(0.0f, 8.0f);
    ImGui::TextColored(th.textSecondary, "%s", L("游戏:", "Game:"));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(comboW);
    std::string gameUtf8 = ConfigStore::wideToUtf8(config_.gameEqFile);
    if (ImGui::BeginCombo("##GameEqCmb", gameUtf8.c_str())) {
        for (const auto& p : eqProfiles_) {
            std::string u = ConfigStore::wideToUtf8(p);
            bool sel = (ConfigStore::toLower(p) == ConfigStore::toLower(config_.gameEqFile));
            if (ImGui::Selectable(u.c_str(), sel)) {
                config_.gameEqFile = p;
                saveConfig();
                loadProfileIntoEditor(p);
                evaluateEqState(true);
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button(L("刷新", "Reload"))) {
        refreshEqProfiles();
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(L("目录", "Dir"))) {
        ShellExecuteW(hwnd_, L"open", eapo_.localProfilesDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    // Currently Editing File Bar + New / Save / Save As / Delete
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textSecondary, "%s", L("正在编辑:", "Editing:"));
    ImGui::SameLine(0.0f, 4.0f);
    ImGui::SetNextItemWidth(165.0f);
    std::string editingUtf8 = ConfigStore::wideToUtf8(editorEq_.fileName);
    if (ImGui::BeginCombo("##EditingEqCmb", editingUtf8.c_str())) {
        for (const auto& p : eqProfiles_) {
            std::string u = ConfigStore::wideToUtf8(p);
            bool sel = (ConfigStore::toLower(p) == ConfigStore::toLower(editorEq_.fileName));
            if (ImGui::Selectable(u.c_str(), sel)) {
                loadProfileIntoEditor(p);
                livePreviewEditorEq();
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button(L("+新建", "+New"))) {
        saveAsIsNew_ = true;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "my_eq.txt");
        openSaveAsModal_ = true;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (editorDirty_) {
        ImGui::PushStyleColor(ImGuiCol_Button, th.accent);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    }
    if (ImGui::Button(L("保存", "Save"))) {
        saveEditorEq(editorEq_.fileName);
    }
    if (editorDirty_) ImGui::PopStyleColor(2);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(L("另存为", "Save As"))) {
        saveAsIsNew_ = false;
        std::string cur = ConfigStore::wideToUtf8(editorEq_.fileName);
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "%s", cur.c_str());
        openSaveAsModal_ = true;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(L("删除", "Del"))) {
        deleteEditorEq();
    }

    // ================= SteelSeries GG Style Parametric EQ Graph =================
    {
        const float graphW = ImGui::GetContentRegionAvail().x;
        const float graphH = 166.0f;
        ImVec2 gPos = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImGui::InvisibleButton("##EqGraphCanvas", ImVec2(graphW, graphH));
        bool gHovered = ImGui::IsItemHovered();

        dl->AddRectFilled(gPos, ImVec2(gPos.x + graphW, gPos.y + graphH), ImGui::GetColorU32(th.graphBg), 8.0f);
        dl->AddRect(gPos, ImVec2(gPos.x + graphW, gPos.y + graphH), ImGui::GetColorU32(th.cardBorder), 8.0f);

        const float padL = 36.0f, padR = 12.0f, padT = 18.0f, padB = 20.0f;
        const float plotL = gPos.x + padL, plotR = gPos.x + graphW - padR;
        const float plotT = gPos.y + padT, plotB = gPos.y + graphH - padB;
        const float plotW = plotR - plotL, plotH = plotB - plotT;

        auto freqToX = [&](float f) {
            float t = (std::log10(std::clamp(f, 20.0f, 20000.0f)) - std::log10(20.0f)) / (std::log10(20000.0f) - std::log10(20.0f));
            return plotL + t * plotW;
        };
        auto xToFreq = [&](float x) {
            float t = std::clamp((x - plotL) / plotW, 0.0f, 1.0f);
            return 20.0f * std::pow(1000.0f, t);
        };
        auto dbToY = [&](float db) {
            float t = (12.0f - std::clamp(db, -12.0f, 12.0f)) / 24.0f;
            return plotT + t * plotH;
        };
        auto yToDb = [&](float y) {
            float t = std::clamp((y - plotT) / plotH, 0.0f, 1.0f);
            return 12.0f - t * 24.0f;
        };

        // Top acoustic zone headers (SteelSeries GG Sonar touch!)
        const char* zones[6] = {"SUB", "BASS", "LOW MIDS", "MID", "UPPER MIDS", "HIGHS"};
        const float zoneFreqs[6] = {32.0f, 100.0f, 300.0f, 1000.0f, 3200.0f, 11000.0f};
        for (int z = 0; z < 6; ++z) {
            float zx = freqToX(zoneFreqs[z]);
            ImVec2 sz = ImGui::CalcTextSize(zones[z]);
            dl->AddText(ImVec2(zx - sz.x * 0.5f, gPos.y + 2.0f), ImGui::GetColorU32(th.textSecondary), zones[z]);
        }

        // Horizontal dB grid lines (+12, +6, 0, -6, -12)
        const float dbLines[5] = {12.0f, 6.0f, 0.0f, -6.0f, -12.0f};
        for (float db : dbLines) {
            float y = dbToY(db);
            dl->AddLine(ImVec2(plotL, y), ImVec2(plotR, y),
                        ImGui::GetColorU32(db == 0.0f ? th.graphZero : th.graphGrid), db == 0.0f ? 1.4f : 1.0f);
            char lbl[12];
            std::snprintf(lbl, sizeof(lbl), "%+.0f", db);
            if (db == 0.0f) std::snprintf(lbl, sizeof(lbl), " 0");
            dl->AddText(ImVec2(gPos.x + 5.0f, y - 7.0f), ImGui::GetColorU32(th.textSecondary), lbl);
        }

        // Vertical log frequency grid lines
        const float fTicks[10] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000};
        for (float f : fTicks) {
            float x = freqToX(f);
            dl->AddLine(ImVec2(x, plotT), ImVec2(x, plotB), ImGui::GetColorU32(th.graphGrid), 1.0f);
            std::string fl = formatFreqShort(f);
            ImVec2 sz = ImGui::CalcTextSize(fl.c_str());
            dl->AddText(ImVec2(x - sz.x * 0.5f, plotB + 3.0f), ImGui::GetColorU32(th.textSecondary), fl.c_str());
        }

        // Evaluate & draw summed Biquad frequency response curve (200 log samples)
        constexpr int kCurvePts = 200;
        ImVec2 pts[kCurvePts];
        ImVec2 selPts[kCurvePts];
        const float zeroY = dbToY(0.0f);
        const bool hasSel = (selectedBandIdx_ >= 0 && static_cast<size_t>(selectedBandIdx_) < editorEq_.bands.size());

        for (int i = 0; i < kCurvePts; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kCurvePts - 1);
            float f = 20.0f * std::pow(1000.0f, t);
            float totalDb = editorEq_.totalMagnitudeDb(f, false);
            pts[i] = ImVec2(plotL + t * plotW, dbToY(totalDb));

            if (hasSel) {
                float sDb = EqProfile::bandMagnitudeDb(editorEq_.bands[selectedBandIdx_], f);
                selPts[i] = ImVec2(plotL + t * plotW, dbToY(sDb));
            }
        }

        // Soft translucent shaded area under summed curve
        ImU32 fillCol = ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.16f : 0.14f));
        for (int i = 0; i < kCurvePts - 1; ++i) {
            dl->AddQuadFilled(pts[i], pts[i + 1], ImVec2(pts[i + 1].x, zeroY), ImVec2(pts[i].x, zeroY), fillCol);
        }

        // Subtle individual curve for currently selected band
        if (hasSel && editorEq_.bands[selectedBandIdx_].enabled) {
            ImU32 sc = bandNodeColor(static_cast<size_t>(selectedBandIdx_));
            ImU32 scSoft = (sc & 0x00FFFFFFu) | 0x88000000u;
            dl->AddPolyline(selPts, kCurvePts, scSoft, ImDrawFlags_None, 1.5f);
        }

        // Glowing summed response curve (outer soft glow + crisp inner line)
        dl->AddPolyline(pts, kCurvePts, ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.35f)), ImDrawFlags_None, 5.0f);
        dl->AddPolyline(pts, kCurvePts, ImGui::GetColorU32(th.accent), ImDrawFlags_None, 2.2f);

        // Interactive draggable band nodes (SteelSeries GG glowing colored dots!)
        ImVec2 mouse = ImGui::GetIO().MousePos;
        int hoveredNode = -1;
        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            auto& b = editorEq_.bands[i];
            ImVec2 np(freqToX(b.freqHz), dbToY(b.gainDb));
            ImU32 col = b.enabled ? bandNodeColor(i) : ImGui::GetColorU32(th.textSecondary);

            float dist = std::hypot(mouse.x - np.x, mouse.y - np.y);
            if (gHovered && dist <= 12.0f) hoveredNode = static_cast<int>(i);

            bool isSel = (static_cast<int>(i) == selectedBandIdx_);
            if (b.enabled) {
                ImU32 halo = (col & 0x00FFFFFFu) | (isSel ? 0x55000000u : 0x33000000u);
                dl->AddCircleFilled(np, isSel ? 11.5f : 8.5f, halo);
            }
            dl->AddCircleFilled(np, isSel ? 6.2f : 5.0f, col);
            dl->AddCircle(np, isSel ? 6.2f : 5.0f, IM_COL32(255, 255, 255, isSel ? 230 : 120), 0, 1.4f);
        }

        // Mouse drag & wheel interaction on graph nodes
        if (hoveredNode >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            selectedBandIdx_ = hoveredNode;
            draggingGraphBand_ = hoveredNode;
        }
        if (hoveredNode >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            editorEq_.bands[hoveredNode].enabled = !editorEq_.bands[hoveredNode].enabled;
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        if (hoveredNode >= 0 && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
            auto& b = editorEq_.bands[hoveredNode];
            b.q = std::clamp(b.q + ImGui::GetIO().MouseWheel * 0.15f, 0.2f, 10.0f);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        if (draggingGraphBand_ >= 0) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && static_cast<size_t>(draggingGraphBand_) < editorEq_.bands.size()) {
                auto& b = editorEq_.bands[draggingGraphBand_];
                b.freqHz = std::round(xToFreq(mouse.x));
                b.gainDb = std::round(yToDb(mouse.y) * 10.0f) / 10.0f;
                editorDirty_ = true;
                editorPreviewPending_ = true;
            } else {
                draggingGraphBand_ = -1;
            }
        }
        int tipBand = (draggingGraphBand_ >= 0) ? draggingGraphBand_ : hoveredNode;
        if (tipBand >= 0 && static_cast<size_t>(tipBand) < editorEq_.bands.size()) {
            const auto& b = editorEq_.bands[tipBand];
            ImGui::SetTooltip("F%d (%s)  %.0f Hz   %+.1f dB   Q %.2f\n%s",
                              tipBand + 1, EqProfile::filterTypeCode(b.type), b.freqHz, b.gainDb, b.q,
                              L("拖拽改频率/增益 · 滚轮调Q值 · 右键开关", "Drag Hz/Gain · Wheel Q · Right-click On/Off"));
        }
    }

    ImGui::Spacing();

    // ================= Realtek Audio Console Style Vertical Faders =================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
    ImGui::BeginChild("##RealtekFaders", ImVec2(0, 146.0f), ImGuiChildFlags_Border, ImGuiWindowFlags_HorizontalScrollbar);
    {
        // Preamp fader (leftmost)
        if (drawRealtekFader("##PreampFader", &editorEq_.preampDb, -15.0f, 12.0f,
                             "Preamp", th.accent, false, true, th, 48.0f, 106.0f)) {
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }

        for (size_t i = 0; i < editorEq_.bands.size(); ++i) {
            ImGui::SameLine(0.0f, 4.0f);
            auto& b = editorEq_.bands[i];
            char fid[32];
            std::snprintf(fid, sizeof(fid), "##BandFader%zu", i);
            std::string fl = formatFreqShort(b.freqHz);
            bool clicked = false;
            if (drawRealtekFader(fid, &b.gainDb, -12.0f, 12.0f, fl.c_str(), th.accentGame,
                                 static_cast<int>(i) == selectedBandIdx_, b.enabled, th, 44.0f, 106.0f, &clicked)) {
                selectedBandIdx_ = static_cast<int>(i);
                editorDirty_ = true;
                editorPreviewPending_ = true;
            }
            if (clicked) selectedBandIdx_ = static_cast<int>(i);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // ================= Selected Band Precision Controls (Custom Hz / dB / Q / Type) =================
    if (selectedBandIdx_ >= static_cast<int>(editorEq_.bands.size())) {
        selectedBandIdx_ = editorEq_.bands.empty() ? -1 : static_cast<int>(editorEq_.bands.size()) - 1;
    }
    if (selectedBandIdx_ >= 0) {
        auto& b = editorEq_.bands[selectedBandIdx_];
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(th.accentGame, "F%d", selectedBandIdx_ + 1);
        ImGui::SameLine(0.0f, 6.0f);
        if (ImGui::Checkbox("##BandOn", &b.enabled)) {
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        const char* types[5] = {"PK", "LS", "HS", "LP", "HP"};
        int curType = static_cast<int>(b.type);
        ImGui::SetNextItemWidth(54.0f);
        if (ImGui::Combo("##BandType", &curType, types, 5)) {
            b.type = static_cast<EqFilterType>(curType);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(th.textSecondary, "Hz:");
        ImGui::SameLine(0.0f, 3.0f);
        ImGui::SetNextItemWidth(66.0f);
        if (ImGui::DragFloat("##BandHz", &b.freqHz, 5.0f, 20.0f, 20000.0f, "%.0f")) {
            b.freqHz = std::clamp(b.freqHz, 20.0f, 20000.0f);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(th.textSecondary, "dB:");
        ImGui::SameLine(0.0f, 3.0f);
        ImGui::SetNextItemWidth(56.0f);
        if (ImGui::DragFloat("##BandGain", &b.gainDb, 0.1f, -12.0f, 12.0f, "%+.1f")) {
            b.gainDb = std::clamp(b.gainDb, -12.0f, 12.0f);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(th.textSecondary, "Q:");
        ImGui::SameLine(0.0f, 3.0f);
        ImGui::SetNextItemWidth(52.0f);
        if (ImGui::DragFloat("##BandQ", &b.q, 0.05f, 0.2f, 10.0f, "%.2f")) {
            b.q = std::clamp(b.q, 0.2f, 10.0f);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }

        ImGui::SameLine(0.0f, 8.0f);
        if (ImGui::Button("+") && editorEq_.bands.size() < 10) {
            editorEq_.bands.push_back({true, EqFilterType::PK, 1500.0f, 0.0f, 1.0f});
            selectedBandIdx_ = static_cast<int>(editorEq_.bands.size()) - 1;
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", L("添加新频段", "Add EQ Band"));
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button("-") && editorEq_.bands.size() > 1) {
            editorEq_.bands.erase(editorEq_.bands.begin() + selectedBandIdx_);
            selectedBandIdx_ = std::max(0, selectedBandIdx_ - 1);
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", L("删除当前频段", "Remove Band"));
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::Button(L("归零", "Flat"))) {
            editorEq_.preampDb = 0.0f;
            for (auto& band : editorEq_.bands) band.gainDb = 0.0f;
            editorDirty_ = true;
            editorPreviewPending_ = true;
        }
    }

    ImGui::Separator();

    // ================= Game Process Monitor Chips (Mode A · SteelSeries Badge Style) =================
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("自动切换游戏名单 (.exe)", "Monitored Games (.exe)"));
    ImGui::SameLine();
    if (ImGui::Button(L("+ 从运行中窗口添加", "+ From Running Windows"))) {
        runningWindows_ = ProcessMonitor::listVisibleWindows();
        pickerFilter_[0] = '\0';
        openPickerModal_ = true;
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (ImGui::Button(L("+ 选择 .exe", "+ Browse .exe"))) {
        browseExeFile();
    }

    ImGui::BeginChild("##GameChipsArea", ImVec2(0, 0), ImGuiChildFlags_None);
    if (config_.gameProcesses.empty()) {
        ImGui::TextColored(th.textSecondary, "%s",
            L("尚未添加游戏。开启游戏后点击上方「+ 从运行中窗口添加」即可一键识别（反作弊安全）。",
              "No games added yet. Launch a game and click '+ From Running Windows' (anti-cheat safe)."));
    } else {
        int removeIdx = -1;
        float lineX = 0.0f;
        float maxW = ImGui::GetContentRegionAvail().x;
        for (size_t i = 0; i < config_.gameProcesses.size(); ++i) {
            std::string name = ConfigStore::wideToUtf8(config_.gameProcesses[i]);
            bool isRunningNow = (!activeGameName_.empty() && config_.gameProcesses[i] == activeGameName_);
            std::string chipLbl = name + "  x##chip" + std::to_string(i);
            float chipW = ImGui::CalcTextSize((name + "  x").c_str()).x + 18.0f;
            if (lineX > 0.0f && lineX + chipW > maxW) {
                lineX = 0.0f;
            } else if (lineX > 0.0f) {
                ImGui::SameLine(0.0f, 6.0f);
            }
            lineX += chipW + 6.0f;

            if (isRunningNow) {
                ImGui::PushStyleColor(ImGuiCol_Button, th.accentGreen);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            }
            if (ImGui::Button(chipLbl.c_str())) {
                removeIdx = static_cast<int>(i);
            }
            if (isRunningNow) ImGui::PopStyleColor(2);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", L("点击移除此游戏", "Click to remove game"));
        }
        if (removeIdx >= 0) {
            config_.gameProcesses.erase(config_.gameProcesses.begin() + removeIdx);
            saveConfig();
            evaluateEqState(true);
        }
    }
    ImGui::EndChild();

    ImGui::EndChild();
}

void TrayApp::drawRightMicPane(float paneWidth, float paneHeight) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    ImGui::BeginChild("##RightMicPane", ImVec2(paneWidth, paneHeight), ImGuiChildFlags_Border);

    // ================= Card 1: Mic Routing & Real-Time Waveform =================
    ImGui::TextColored(th.textPrimary, "%s", L("麦克风处理引擎", "Microphone Studio Engine"));
    ImGui::SameLine();
    float startBtnW = 112.0f;
    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - startBtnW - 14.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, router_.isRunning() ? th.accentDanger : th.accentGreen);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(router_.isRunning() ? L("停止引擎", "Stop Mic") : L("启动引擎", "Start Mic"), ImVec2(startBtnW, 24.0f))) {
        toggleMicEngine(!router_.isRunning());
    }
    ImGui::PopStyleColor(2);

    // Input Mic + Channel Mode
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textSecondary, "%s", L("输入麦:", "Mic In:"));
    ImGui::SameLine(0.0f, 6.0f);
    std::string curInName = L("(未选择)", "(None)");
    for (const auto& d : captureDevices_) {
        if (d.id == config_.captureDeviceId) { curInName = ConfigStore::wideToUtf8(d.name); break; }
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 102.0f);
    if (ImGui::BeginCombo("##MicInCmb", curInName.c_str())) {
        for (const auto& d : captureDevices_) {
            std::string u = ConfigStore::wideToUtf8(d.name);
            if (ImGui::Selectable(u.c_str(), d.id == config_.captureDeviceId)) {
                config_.captureDeviceId = d.id;
                saveConfig();
                if (router_.isRunning()) toggleMicEngine(true);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.0f, 6.0f);
    const char* chModes[3] = {L("混合L+R", "Mix L+R"), L("左声道Ch1", "Left Ch1"), L("右声道Ch2", "Right Ch2")};
    int chIdx = static_cast<int>(config_.inputChannelMode);
    ImGui::SetNextItemWidth(96.0f);
    if (ImGui::Combo("##ChModeCmb", &chIdx, chModes, 3)) {
        config_.inputChannelMode = static_cast<InputChannelMode>(chIdx);
        pushDspParams();
        saveConfig();
    }

    // Virtual Output + Reload + Sound CPL
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textSecondary, "%s", L("虚拟出:", "Virtual:"));
    ImGui::SameLine(0.0f, 6.0f);
    std::string curOutName = L("(无 / 仅监听测试)", "(None / Monitor Only)");
    for (const auto& d : virtualRenderDevices_) {
        if (d.id == config_.renderDeviceId) { curOutName = ConfigStore::wideToUtf8(d.name); break; }
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 122.0f);
    if (ImGui::BeginCombo("##VirtualOutCmb", curOutName.c_str())) {
        if (ImGui::Selectable(L("(无 / 仅监听测试)", "(None / Monitor Only)"), config_.renderDeviceId.empty())) {
            config_.renderDeviceId.clear();
            saveConfig();
            if (router_.isRunning()) {
                if (!config_.monitorEnabled) toggleMicEngine(false);
                else toggleMicEngine(true);
            }
        }
        for (const auto& d : virtualRenderDevices_) {
            std::string u = ConfigStore::wideToUtf8(d.name);
            if (ImGui::Selectable(u.c_str(), d.id == config_.renderDeviceId)) {
                config_.renderDeviceId = d.id;
                saveConfig();
                if (router_.isRunning()) toggleMicEngine(true);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(L("刷新##aud", "Ref##aud"))) refreshAudioDevices();
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button(L("声音面板", "Sound"))) {
        ShellExecuteW(hwnd_, L"open", L"control.exe", L"mmsys.cpl sounds", nullptr, SW_SHOWNORMAL);
    }

    // Monitor (Instant Sidetone) Capsule Toggle + Headphone Selector
    bool mon = config_.monitorEnabled;
    if (drawToggleSwitch("##MonitorToggle", &mon, th.accentGreen, th)) {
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
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("监听耳返:", "Monitor:"));
    ImGui::SameLine(0.0f, 6.0f);
    std::string curMonName = L("(默认耳机)", "(Default)");
    for (const auto& d : renderDevices_) {
        if (d.id == config_.monitorDeviceId) { curMonName = ConfigStore::wideToUtf8(d.name); break; }
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##MonitorDevCmb", curMonName.c_str())) {
        for (const auto& d : renderDevices_) {
            std::string u = ConfigStore::wideToUtf8(d.name);
            if (ImGui::Selectable(u.c_str(), d.id == config_.monitorDeviceId)) {
                config_.monitorDeviceId = d.id;
                saveConfig();
                if (router_.isRunning() && config_.monitorEnabled) {
                    router_.updateMonitor(true, config_.monitorDeviceId);
                }
            }
        }
        ImGui::EndCombo();
    }

    // SteelSeries ClearCast-style Live Waveform + NVIDIA Broadcast Segmented LED Bar
    {
        const float w = ImGui::GetContentRegionAvail().x;
        const float h = 38.0f;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImGui::Dummy(ImVec2(w, h));

        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(th.graphBg), 6.0f);
        dl->AddRect(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(th.cardBorder), 6.0f);

        const auto& tel = router_.dsp().telemetry();
        float peak = router_.isRunning() ? tel.outputPeak.load(std::memory_order_relaxed) : 0.0f;
        int vadPct = router_.isRunning() ? static_cast<int>(std::round(tel.vadProb.load(std::memory_order_relaxed) * 100.0f)) : 0;
        bool gateOpen = router_.isRunning() && tel.gateOpen.load(std::memory_order_relaxed);

        // Left half: live glowing ClearCast waveform
        const float waveW = w * 0.48f;
        ImVec2 wavePts[DspTelemetry::kScopeSize];
        int wIdx = tel.scopeWriteIdx.load(std::memory_order_relaxed);
        float midY = p.y + h * 0.5f;
        for (int i = 0; i < DspTelemetry::kScopeSize; ++i) {
            int idx = (wIdx + i) % DspTelemetry::kScopeSize;
            float s = router_.isRunning() ? tel.scopeSamples[idx].load(std::memory_order_relaxed) : 0.0f;
            float px = p.x + 8.0f + (static_cast<float>(i) / static_cast<float>(DspTelemetry::kScopeSize - 1)) * (waveW - 14.0f);
            float py = midY - std::clamp(s * 1.4f, -0.9f, 0.9f) * (h * 0.40f);
            wavePts[i] = ImVec2(px, py);
        }
        dl->AddPolyline(wavePts, DspTelemetry::kScopeSize, ImGui::GetColorU32(th.accent), ImDrawFlags_None, 1.8f);

        // Right half top: 18-segment NVIDIA Broadcast LED level bar
        const float ledL = p.x + waveW + 8.0f;
        const float ledW = w - waveW - 16.0f;
        float dbNorm = (peak > 1e-4f) ? std::clamp((20.0f * std::log10(peak) + 56.0f) / 56.0f, 0.0f, 1.0f) : 0.0f;
        constexpr int kSegs = 18;
        int lit = static_cast<int>(std::round(dbNorm * kSegs));
        float segW = (ledW - (kSegs - 1) * 2.0f) / kSegs;
        for (int s = 0; s < kSegs; ++s) {
            float sx = ledL + s * (segW + 2.0f);
            ImU32 scol = ImGui::GetColorU32(th.graphGrid);
            if (s < lit) {
                if (s >= 15) scol = ImGui::GetColorU32(th.accentDanger);
                else if (s >= 11) scol = ImGui::GetColorU32(th.accentGame);
                else scol = ImGui::GetColorU32(th.accentGreen);
            }
            dl->AddRectFilled(ImVec2(sx, p.y + 6.0f), ImVec2(sx + segW, p.y + 15.0f), scol, 2.0f);
        }

        // Right half bottom: crisp VAD + Gate status text
        char vadBuf[64];
        if (!router_.isRunning()) {
            std::snprintf(vadBuf, sizeof(vadBuf), "%s", L("已停止 · 勾选「监听耳返」立即试听", "Stopped · Toggle Monitor to test"));
        } else {
            std::snprintf(vadBuf, sizeof(vadBuf), L("人声(VAD) %d%% · %s", "Voice VAD %d%% · %s"),
                          vadPct, gateOpen ? L("收音中", "Open") : L("屏蔽噪音", "Muted"));
        }
        dl->AddText(ImVec2(ledL, p.y + 19.0f), ImGui::GetColorU32(gateOpen ? th.accentGreen : th.textSecondary), vadBuf);
    }

    ImGui::Separator();

    // ================= Card 2: AI Denoise + Room De-Reverb + Calibration Wizard =================
    bool aiOn = config_.aiDenoiseEnabled;
    if (drawToggleSwitch("##AiToggle", &aiOn, th.accentGreen, th)) {
        config_.aiDenoiseEnabled = aiOn;
        pushDspParams();
        saveConfig();
    }
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("AI 降噪", "AI Denoise"));

    ImGui::SameLine(0.0f, 8.0f);
    const char* engItems[2] = {
        DeepFilterLoader::isDllAvailable() ? L("DeepFilterNet3 (48kHz)", "DeepFilterNet3 (48kHz)")
                                           : L("DeepFilterNet3 (缺少DLL)", "DeepFilterNet3 (No DLL)"),
        L("RNNoise (极简 3MB)", "RNNoise (3MB Lite)")
    };
    int engIdx = static_cast<int>(config_.aiEngine);
    ImGui::SetNextItemWidth(164.0f);
    if (ImGui::Combo("##AiEngCmb", &engIdx, engItems, 2)) {
        config_.aiEngine = static_cast<AiDenoiseEngine>(engIdx);
        pushDspParams();
        saveConfig();
    }
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.20f));
    if (ImGui::Button(L("校准向导...", "Calibrate..."), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
        // Start temp capture if stopped, then open clean 2-step ImGui wizard modal
        calibTempCapture_ = false;
        if (!router_.isRunning()) {
            std::wstring err;
            if (!router_.start(config_.captureDeviceId, L"", false, L"",
                               config_.inputChannelMode, en, err, true)) {
                noticePopupText_ = ConfigStore::wideToUtf8(err);
                openNoticeModal_ = true;
            } else {
                calibTempCapture_ = true;
            }
        }
        if (router_.isRunning()) {
            calibKeyHits_ = 0;
            calibNeedMoreVoice_ = false;
            calibUiPhase_ = CalibPhase::KeyboardStep;
            router_.dsp().params().calibStartRequested.store(true, std::memory_order_relaxed);
            ImmAssociateContext(hwnd_, nullptr); // Disable IME during Step 1 keyboard test!
            openCalibModal_ = true;
        }
    }
    ImGui::PopStyleColor();

    // 2x2 compact clean sliders: AI Strength, Keyboard Gate, Input Gain, Room De-Reverb
    const float halfSld = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
    ImGui::SetNextItemWidth(halfSld);
    int aiPct = static_cast<int>(std::round(config_.aiDenoiseStrength * 100.0f));
    if (ImGui::SliderInt("##AiStr", &aiPct, 0, 100, L("AI降噪 %d%%", "AI Level %d%%"))) {
        config_.aiDenoiseStrength = aiPct / 100.0f;
        pushDspParams(); saveConfig();
    }
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(halfSld);
    int vadPctCfg = static_cast<int>(std::round(config_.vadGateThreshold * 100.0f));
    if (ImGui::SliderInt("##VadGate", &vadPctCfg, 0, 95, L("键盘过滤 %d%%", "Key Gate %d%%"))) {
        config_.vadGateThreshold = vadPctCfg / 100.0f;
        pushDspParams(); saveConfig();
    }

    ImGui::SetNextItemWidth(halfSld);
    int gainInt = static_cast<int>(std::round(config_.inputGainDb));
    if (ImGui::SliderInt("##InGain", &gainInt, -12, 24, L("输入增益 %+d dB", "Input Gain %+d dB"))) {
        config_.inputGainDb = static_cast<float>(gainInt);
        pushDspParams(); saveConfig();
    }
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::SetNextItemWidth(halfSld);
    int drPct = static_cast<int>(std::round(config_.dereverbAmount * 100.0f));
    if (ImGui::SliderInt("##Dereverb", &drPct, 0, 100, L("房间去回声 %d%%", "De-Reverb %d%%"))) {
        config_.dereverbAmount = drPct / 100.0f;
        pushDspParams(); saveConfig();
    }

    ImGui::Separator();

    // ================= Card 3: Unified Studio Voice Color 2D Pad + Warmth/DeEsser/Comp =================
    bool fxOn = config_.voiceFxEnabled;
    if (drawToggleSwitch("##FxToggle", &fxOn, th.accentGreen, th)) {
        config_.voiceFxEnabled = fxOn;
        pushDspParams(); saveConfig();
    }
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("专业人声美化", "Studio Voice FX"));

    // 5 One-Click Scene Presets right on the header row
    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::SmallButton(L("原声", "Dry")))     applyVoicePreset( 0.00f, -0.50f, 0.00f, 0.00f, 0.00f);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton(L("磁性电台", "Radio"))) applyVoicePreset(-0.45f, -0.35f, 0.55f, 0.45f, 0.50f);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton(L("唱见棚感", "Vocal"))) applyVoicePreset(-0.10f,  0.55f, 0.35f, 0.55f, 0.55f);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton(L("清晰报点", "Comms"))) applyVoicePreset( 0.35f, -0.50f, 0.15f, 0.40f, 0.45f);
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::SmallButton(L("温柔陪聊", "Soft")))  applyVoicePreset(-0.25f,  0.18f, 0.45f, 0.50f, 0.35f);

    // Left: Visually Unified 2D Voice Color Pad (matches Dark/Light EQ Graph!)
    {
        const float padW = 162.0f;
        const float padH = 122.0f;
        ImVec2 pp = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        ImGui::InvisibleButton("##VoiceColorPad", ImVec2(padW, padH));
        bool active = ImGui::IsItemActive();
        bool hovered = ImGui::IsItemHovered();

        if (active) {
            ImVec2 m = ImGui::GetIO().MousePos;
            const float mg = 12.0f;
            float nx = std::clamp((m.x - (pp.x + mg)) / (padW - mg * 2.0f), 0.0f, 1.0f);
            float ny = std::clamp((m.y - (pp.y + mg)) / (padH - mg * 2.0f), 0.0f, 1.0f);
            config_.colorX = nx * 2.0f - 1.0f;
            config_.colorY = 1.0f - ny * 2.0f;
            pushDspParams();
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) saveConfig();
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            config_.colorX = 0.0f;
            config_.colorY = 0.0f;
            pushDspParams(); saveConfig();
        }

        dl->AddRectFilled(pp, ImVec2(pp.x + padW, pp.y + padH), ImGui::GetColorU32(th.graphBg), 8.0f);
        dl->AddRect(pp, ImVec2(pp.x + padW, pp.y + padH), ImGui::GetColorU32(th.cardBorder), 8.0f);

        // Soft crosshair grid
        dl->AddLine(ImVec2(pp.x + padW * 0.5f, pp.y + 18.0f), ImVec2(pp.x + padW * 0.5f, pp.y + padH - 18.0f), ImGui::GetColorU32(th.graphGrid), 1.0f);
        dl->AddLine(ImVec2(pp.x + 12.0f, pp.y + padH * 0.5f), ImVec2(pp.x + padW - 12.0f, pp.y + padH * 0.5f), ImGui::GetColorU32(th.graphGrid), 1.0f);

        const char* topLbl = L("空间环绕 FX", "Space / FX");
        ImVec2 tSz = ImGui::CalcTextSize(topLbl);
        dl->AddText(ImVec2(pp.x + (padW - tSz.x) * 0.5f, pp.y + 3.0f), ImGui::GetColorU32(th.textSecondary), topLbl);
        dl->AddText(ImVec2(pp.x + 6.0f, pp.y + padH - 18.0f), ImGui::GetColorU32(th.textSecondary), L("浑厚 Lo", "Warm Lo"));
        const char* rLbl = L("清亮 Hi", "Bright Hi");
        ImVec2 rSz = ImGui::CalcTextSize(rLbl);
        dl->AddText(ImVec2(pp.x + padW - rSz.x - 6.0f, pp.y + padH - 18.0f), ImGui::GetColorU32(th.textSecondary), rLbl);

        // Glowing draggable Voice Color dot
        const float mg = 14.0f;
        float dx = pp.x + mg + (config_.colorX + 1.0f) * 0.5f * (padW - mg * 2.0f);
        float dy = pp.y + mg + (1.0f - config_.colorY) * 0.5f * (padH - mg * 2.0f);
        ImVec4 dotCol = config_.voiceFxEnabled ? th.accentGame : th.textSecondary;
        if (config_.voiceFxEnabled) {
            dl->AddCircleFilled(ImVec2(dx, dy), 13.0f, ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, 0.25f)));
        }
        dl->AddCircleFilled(ImVec2(dx, dy), 6.5f, ImGui::GetColorU32(dotCol));
        dl->AddCircle(ImVec2(dx, dy), 6.5f, IM_COL32(255, 255, 255, 210), 0, 1.4f);
        if (hovered) ImGui::SetTooltip("X: %.2f  Y: %.2f (%s)", config_.colorX, config_.colorY, L("双击复位", "Double-click reset"));
    }

    // Right of 2D Pad: Warmth / De-Esser / Compressor sliders
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::BeginGroup();
    const float fxSldW = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(fxSldW);
    int wPct = static_cast<int>(std::round(config_.warmthAmount * 100.0f));
    if (ImGui::SliderInt("##Warmth", &wPct, 0, 100, L("磁性暖声 %d%%", "Warmth %d%%"))) {
        config_.warmthAmount = wPct / 100.0f;
        pushDspParams(); saveConfig();
    }
    ImGui::SetNextItemWidth(fxSldW);
    int dePct = static_cast<int>(std::round(config_.deEsserAmount * 100.0f));
    if (ImGui::SliderInt("##DeEsser", &dePct, 0, 100, L("齿音消除 %d%%", "De-Esser %d%%"))) {
        config_.deEsserAmount = dePct / 100.0f;
        pushDspParams(); saveConfig();
    }
    ImGui::SetNextItemWidth(fxSldW);
    int cpPct = static_cast<int>(std::round(config_.compAmount * 100.0f));
    if (ImGui::SliderInt("##Comp", &cpPct, 0, 100, L("人声压缩 %d%%", "Comp %d%%"))) {
        config_.compAmount = cpPct / 100.0f;
        pushDspParams(); saveConfig();
    }
    ImGui::TextColored(th.textSecondary, L("坐标 X: %.2f  空间 Y: %.2f", "Tone X: %.2f  Space Y: %.2f"), config_.colorX, config_.colorY);
    ImGui::EndGroup();

    ImGui::Separator();

    // ================= Fun Voice Effects & Auto-Start Footer =================
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(th.textPrimary, "%s", L("趣味变声:", "Voice FX:"));
    ImGui::SameLine(0.0f, 6.0f);
    int funIdx = static_cast<int>(config_.funVoiceMode);
    ImGui::SetNextItemWidth(175.0f);
    if (ImGui::BeginCombo("##FunVoiceCmb", funModeName(funIdx, en))) {
        for (int i = 0; i < 8; ++i) {
            if (ImGui::Selectable(funModeName(i, en), funIdx == i)) {
                config_.funVoiceMode = static_cast<FunVoiceMode>(i);
                pushDspParams(); saveConfig();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    int funPct = static_cast<int>(std::round(config_.funVoiceAmount * 100.0f));
    if (ImGui::SliderInt("##FunAmt", &funPct, 10, 100, L("程度 %d%%", "Mix %d%%"))) {
        config_.funVoiceAmount = funPct / 100.0f;
        pushDspParams(); saveConfig();
    }

    ImGui::Spacing();
    if (ImGui::Checkbox(L("开机自动启动并隐藏至右下角托盘", "Run at Windows startup (minimized to tray)"), &autoRunEnabled_)) {
        ConfigStore::setAutoRunEnabled(autoRunEnabled_);
        config_.startMinimized = autoRunEnabled_;
        saveConfig();
    }

    ImGui::EndChild();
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
    ImGui::SetNextWindowSize(ImVec2(540.0f, 245.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##CalibWizard", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        const auto& tel = router_.dsp().telemetry();
        auto phase = static_cast<CalibPhase>(tel.calibPhase.load(std::memory_order_acquire));
        if (phase != calibUiPhase_ && phase != CalibPhase::Idle) {
            calibUiPhase_ = phase;
            if (phase == CalibPhase::VoiceStep) {
                // Re-enable IME only after Step 1 finishes if needed (Enter still works cleanly)
                ImmAssociateContextEx(hwnd_, nullptr, IACE_DEFAULT);
            }
        }

        if (calibUiPhase_ == CalibPhase::KeyboardStep) {
            ImGui::TextColored(th.accent, "%s", L("步骤 1 / 2 · 键盘与环境噪音校准（4 秒）", "Step 1 / 2 · Keyboard & Ambient Noise (4s)"));
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextWrapped("%s", L("请保持安静不要说话，按平时打游戏的力度随意敲击键盘！", "Stay silent and type on your keyboard normally!"));
            ImGui::TextColored(th.textSecondary, "%s", L("已自动屏蔽中文输入法与按键提示音 · 纯内存分析，不保存任何录音文件", "IME & key beeps disabled · RAM-only analysis, zero audio files saved"));
            ImGui::Spacing();

            int left = tel.calibKeyFramesLeft.load(std::memory_order_relaxed);
            float frac = std::clamp(static_cast<float>(400 - left) / 400.0f, 0.0f, 1.0f);
            ImGui::ProgressBar(frac, ImVec2(-1.0f, 20.0f));
            int vadPct = static_cast<int>(std::round(tel.vadProb.load(std::memory_order_relaxed) * 100.0f));
            ImGui::Text(L("剩余 %.1f 秒   |   已检测按键: %d 次   |   实时噪音波动: %d%%",
                          "%.1fs left   |   Key hits: %d   |   Live noise VAD: %d%%"),
                        std::max(0.0f, left * 0.01f), calibKeyHits_, vadPct);

            ImGui::Spacing();
            if (ImGui::Button(L("取消", "Cancel"), ImVec2(100, 30))) {
                router_.dsp().params().calibCancelRequested.store(true, std::memory_order_relaxed);
                ImmAssociateContextEx(hwnd_, nullptr, IACE_DEFAULT);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        } else if (calibUiPhase_ == CalibPhase::VoiceStep) {
            ImGui::TextColored(th.accentGreen, "%s", L("步骤 2 / 2 · 自由节奏人声朗读校准（不限时）", "Step 2 / 2 · Read Aloud at Your Own Pace (No Timer)"));
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::BeginChild("##PoemBox", ImVec2(0, 56.0f), ImGuiChildFlags_Border);
            ImGui::SetCursorPosY(16.0f);
            const char* poem = L("「 床前明月光，疑是地上霜，举头望明月，低头思故乡。 」",
                                 "\" The quick brown fox jumps over the lazy dog near the quiet river. \"");
            float tw = ImGui::CalcTextSize(poem).x;
            ImGui::SetCursorPosX(std::max(10.0f, (ImGui::GetWindowWidth() - tw) * 0.5f));
            ImGui::TextColored(th.textPrimary, "%s", poem);
            ImGui::EndChild();
            ImGui::PopStyleColor();

            float peak = tel.calibVoiceLevel.load(std::memory_order_relaxed);
            float barFrac = (peak > 1e-4f) ? std::clamp((20.0f * std::log10(peak) + 60.0f) / 60.0f, 0.0f, 1.0f) : 0.0f;
            ImGui::ProgressBar(barFrac, ImVec2(-1.0f, 16.0f), "");

            float vSec = tel.calibVoiceSec.load(std::memory_order_relaxed);
            if (calibNeedMoreVoice_) {
                ImGui::TextColored(th.accentDanger, "%s", L("未检测到有效人声，请确认麦克风未静音并朗读诗句后再确认！", "No voice detected yet, please read aloud first!"));
            } else {
                ImGui::Text(L("已采集有效人声: %.1f 秒   —   慢慢念完后按 Enter 或点击下方按钮",
                              "Voice captured: %.1fs   —   Press Enter or click Done when finished"), vSec);
            }

            ImGui::Spacing();
            bool finishPressed = ImGui::Button(L("我念完了 (Enter)", "I'm Done (Enter)"), ImVec2(160, 30)) ||
                                 ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
            if (finishPressed) {
                if (vSec < 0.15f) {
                    calibNeedMoreVoice_ = true;
                } else {
                    calibNeedMoreVoice_ = false;
                    router_.dsp().params().calibFinishVoiceRequested.store(true, std::memory_order_relaxed);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button(L("取消", "Cancel"), ImVec2(90, 30)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                router_.dsp().params().calibCancelRequested.store(true, std::memory_order_relaxed);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
        } else if (calibUiPhase_ == CalibPhase::Done) {
            float gainDb = tel.calibRecommendedGainDb.load(std::memory_order_relaxed);
            float aiStr  = tel.calibRecommendedAi.load(std::memory_order_relaxed);
            float vadG   = tel.calibRecommendedVad.load(std::memory_order_relaxed);
            float drAmt  = tel.calibRecommendedDereverb.load(std::memory_order_relaxed);

            ImGui::TextColored(th.accentGreen, "%s", L("校准完成！已自动优化全部麦克风参数", "Calibration Complete! Optimal settings ready."));
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextWrapped("%s", L("已根据你的键盘噪音、人声响度与房间回响完成标定（已启用双阈值防啪嗒门控）：",
                                       "Tuned for your keyboard, voice loudness & room echo (Hysteresis gate active):"));
            ImGui::Spacing();
            ImGui::TextColored(th.accent, L("输入增益: %+.0f dB   |   AI降噪: %d%%   |   键盘过滤: %d%%   |   去回声: %d%%",
                                            "Gain: %+.0f dB   |   AI: %d%%   |   Key Gate: %d%%   |   De-Reverb: %d%%"),
                               gainDb, static_cast<int>(std::round(aiStr * 100.0f)),
                               static_cast<int>(std::round(vadG * 100.0f)),
                               static_cast<int>(std::round(drAmt * 100.0f)));
            ImGui::Spacing();
            if (ImGui::Button(L("应用并完成 (Enter)", "Apply & Done (Enter)"), ImVec2(180, 32)) ||
                ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {
                config_.aiDenoiseEnabled = true;
                config_.inputGainDb = gainDb;
                config_.aiDenoiseStrength = aiStr;
                config_.vadGateThreshold = vadG;
                config_.dereverbAmount = drAmt;
                pushDspParams();
                saveConfig();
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
    ImGui::SetNextWindowSize(ImVec2(520.0f, 380.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##WindowPicker", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(th.textPrimary, "%s", L("从当前运行中的窗口一键添加游戏", "Add Game From Running Windows"));
        ImGui::Separator();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 86.0f);
        ImGui::InputTextWithHint("##FilterWin", L("搜索窗口标题或 .exe...", "Filter window or .exe..."), pickerFilter_, sizeof(pickerFilter_));
        ImGui::SameLine();
        if (ImGui::Button(L("刷新", "Refresh"), ImVec2(78.0f, 0.0f))) {
            runningWindows_ = ProcessMonitor::listVisibleWindows();
        }

        std::string flt = pickerFilter_;
        std::transform(flt.begin(), flt.end(), flt.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        ImGui::BeginChild("##WinListScroll", ImVec2(0, -38.0f), ImGuiChildFlags_Border);
        for (const auto& e : runningWindows_) {
            std::string title = ConfigStore::wideToUtf8(e.windowTitle);
            std::string exe = ConfigStore::wideToUtf8(e.processName);
            std::string combined = title + "   [" + exe + "]";
            if (!flt.empty()) {
                std::string low = combined;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (low.find(flt) == std::string::npos) continue;
            }
            if (ImGui::Selectable(combined.c_str())) {
                addGameProcess(e.processName);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndChild();

        if (ImGui::Button(L("关闭", "Close"), ImVec2(100.0f, 28.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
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
    ImGui::SetNextWindowSize(ImVec2(400.0f, 150.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##SaveAsEq", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(th.textPrimary, "%s",
            saveAsIsNew_ ? L("新建本地 EQ 配置文件", "Create New Local EQ Profile")
                         : L("另存 EQ 配置到 eq_profiles\\", "Save EQ Profile As"));
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::SetNextItemWidth(-1.0f);
        bool enterPressed = ImGui::InputText("##EqNameIn", saveAsNameBuf_, sizeof(saveAsNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Spacing();

        if (ImGui::Button(L("保存", "Save"), ImVec2(100.0f, 28.0f)) || enterPressed) {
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
        ImGui::SameLine();
        if (ImGui::Button(L("取消", "Cancel"), ImVec2(90.0f, 28.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void TrayApp::refreshApoStatus() {
    apoEndpoints_ = KlaraApoInstaller::enumerateRenderEndpoints();
    apoStatus_ = KlaraApoInstaller::queryStatus();
}

void TrayApp::drawApoEngineModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [en](const char* zh, const char* e) { return en ? e : zh; };

    if (openApoModal_) {
        ImGui::OpenPopup("##KlaraApoModal");
        openApoModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(600.0f, 410.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("##KlaraApoModal", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::TextColored(th.textPrimary, "%s", L("KlaraAPO 独立音频引擎管理（完全脱离 Equalizer APO）",
                                                   "KlaraAPO Standalone Engine Manager (No Equalizer APO Required)"));
        ImGui::Separator();
        ImGui::Spacing();

        // Live Engine Status Summary Box
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::BeginChild("##ApoStatusCard", ImVec2(0, 62.0f), ImGuiChildFlags_Border);
        if (apoStatus_.engineActiveInAudiodg) {
            char buf[256];
            if (en) {
                std::snprintf(buf, sizeof(buf),
                    "● Verified Active in Windows Audio Engine (audiodg.exe)\n"
                    "   Format: %d Hz · %d ch  |  Filters: %d  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [Bypass]" : "");
            } else {
                std::snprintf(buf, sizeof(buf),
                    "● KlaraAPO 独立引擎已在 Windows 音频管线 (audiodg.exe) 中实时运行！\n"
                    "   当前采样率: %d Hz · %d 声道  |  生效频段: %d 段  |  Preamp: %+.1f dB%s",
                    apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                    apoStatus_.preampDb, apoStatus_.bypassed ? "  [原声直通]" : "");
            }
            ImGui::TextColored(th.accentGreen, "%s", buf);
        } else if (apoStatus_.anyEndpointInstalled) {
            ImGui::TextColored(th.accent, "%s",
                L("● KlaraAPO 已安装到播放设备！播放任意音乐/视频后将自动接管并显示采样率。\n"
                  "   已完全脱离 Equalizer APO，日常切 EQ 与实时调音无需管理员权限。",
                  "● KlaraAPO is installed! Play any audio to verify live audiodg.exe attachment.\n"
                  "   Zero Equalizer APO dependency; everyday EQ switching needs no Admin."));
        } else if (eapo_.isEapoAvailable()) {
            ImGui::TextColored(th.accentGame, "%s",
                L("● 当前正使用 Equalizer APO 兼容模式。\n"
                  "   在下方为你的耳机点击「安装 KlaraAPO」，即可彻底独立运行（可随时无损还原）。",
                  "● Currently using Equalizer APO compatibility mode.\n"
                  "   Click 'Install KlaraAPO' on your headphones below to run 100% standalone."));
        } else {
            ImGui::TextColored(th.accentDanger, "%s",
                L("● 尚未安装独立 KlaraAPO 引擎。\n"
                  "   请在下方选择你的耳机或音箱，点击「安装 KlaraAPO」即可生效（仅安装时需一次 UAC 授权）。",
                  "● KlaraAPO is not installed yet.\n"
                  "   Click 'Install KlaraAPO' on your playback device below (one-time UAC)."));
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::Spacing();
        ImGui::TextColored(th.textSecondary, "%s",
            L("选择要接管的播放设备（安装前自动二进制备份原始 FxProperties，卸载可 100% 还原）：",
              "Playback endpoints (original FxProperties are backed up losslessly before install):"));

        ImGui::BeginChild("##ApoEndpointList", ImVec2(0, 220.0f), ImGuiChildFlags_Border);
        for (size_t i = 0; i < apoEndpoints_.size(); ++i) {
            const auto& ep = apoEndpoints_[i];
            ImGui::PushID(static_cast<int>(i));

            std::string nameUtf8 = ConfigStore::wideToUtf8(ep.friendlyName);
            if (ep.isDefault) nameUtf8 += en ? "  [Default]" : "  [默认设备]";

            const char* stateTxt = L("系统默认/OEM", "System / OEM");
            ImVec4 stateCol = th.textSecondary;
            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                stateTxt = L("KlaraAPO 已接管", "KlaraAPO Active");
                stateCol = th.accentGreen;
            } else if (ep.apoState == EndpointApoState::EqualizerApoInstalled) {
                stateTxt = L("Equalizer APO", "Equalizer APO");
                stateCol = th.accentGame;
            }

            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(th.textPrimary, "%s", nameUtf8.c_str());
            ImGui::TextColored(stateCol, "  [%s]", stateTxt);
            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 135.0f);

            if (ep.apoState == EndpointApoState::KlaraInstalled) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, 0.22f));
                if (ImGui::Button(L("卸载并还原", "Uninstall"), ImVec2(130.0f, 26.0f))) {
                    bool micWasRunning = router_.isRunning();
                    if (micWasRunning) router_.stop();
                    std::wstring msg;
                    KlaraApoInstaller::runElevatedUninstall(ep.guid, en, msg);
                    eapo_.clearCache();
                    refreshApoStatus();
                    evaluateEqState(true);
                    if (micWasRunning) toggleMicEngine(true);
                    noticePopupText_ = ConfigStore::wideToUtf8(msg);
                    openNoticeModal_ = true;
                }
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Button, th.accent);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                if (ImGui::Button(L("安装 KlaraAPO", "Install KlaraAPO"), ImVec2(130.0f, 26.0f))) {
                    bool micWasRunning = router_.isRunning();
                    if (micWasRunning) router_.stop();
                    std::wstring msg;
                    KlaraApoInstaller::runElevatedInstall(ep.guid, en, msg);
                    eapo_.clearCache();
                    refreshApoStatus();
                    evaluateEqState(true);
                    if (micWasRunning) toggleMicEngine(true);
                    noticePopupText_ = ConfigStore::wideToUtf8(msg);
                    openNoticeModal_ = true;
                }
                ImGui::PopStyleColor(2);
            }

            if (i + 1 < apoEndpoints_.size()) ImGui::Separator();
            ImGui::PopID();
        }
        ImGui::EndChild();

        ImGui::Spacing();
        if (ImGui::Button(L("刷新状态", "Refresh"), ImVec2(100.0f, 28.0f))) {
            refreshApoStatus();
        }
        ImGui::SameLine();
        if (ImGui::Button(L("关闭", "Close"), ImVec2(100.0f, 28.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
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
    // Serialize in memory and hot-apply to Equalizer APO without overwriting the user's .txt yet!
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
        // Immediately force-apply if this file is currently active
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
    auto exists = [&](const std::wstring& name) {
        std::wstring ln = ConfigStore::toLower(name);
        for (const auto& p : eqProfiles_) {
            if (ConfigStore::toLower(p) == ln) return true;
        }
        return false;
    };
    if (!exists(config_.normalEqFile) && !eqProfiles_.empty()) {
        config_.normalEqFile = eqProfiles_.front();
        for (const auto& p : eqProfiles_) {
            if (ConfigStore::toLower(p).find(L"normal") != std::wstring::npos) { config_.normalEqFile = p; break; }
        }
    }
    if (!exists(config_.gameEqFile) && !eqProfiles_.empty()) {
        config_.gameEqFile = eqProfiles_.back();
        for (const auto& p : eqProfiles_) {
            std::wstring lp = ConfigStore::toLower(p);
            if (lp.find(L"e9") != std::wstring::npos || lp.find(L"game") != std::wstring::npos) { config_.gameEqFile = p; break; }
        }
    }
}

void TrayApp::refreshAudioDevices() {
    captureDevices_ = WasapiRouter::enumerateDevices(true);
    renderDevices_ = WasapiRouter::enumerateDevices(false);
    virtualRenderDevices_.clear();
    for (const auto& d : renderDevices_) {
        if (d.isVirtual) virtualRenderDevices_.push_back(d);
    }

    auto hasCap = [&](const std::wstring& id) {
        for (const auto& d : captureDevices_) if (d.id == id) return true;
        return false;
    };
    if (!hasCap(config_.captureDeviceId) && !captureDevices_.empty()) {
        config_.captureDeviceId = captureDevices_.front().id;
        for (const auto& d : captureDevices_) {
            std::wstring ln = ConfigStore::toLower(d.name);
            if (ln.find(L"focusrite") != std::wstring::npos || ln.find(L"analogue") != std::wstring::npos) {
                config_.captureDeviceId = d.id;
                break;
            }
        }
    }

    auto hasVirt = [&](const std::wstring& id) {
        for (const auto& d : virtualRenderDevices_) if (d.id == id) return true;
        return false;
    };
    if (!config_.renderDeviceId.empty() && !hasVirt(config_.renderDeviceId)) {
        config_.renderDeviceId.clear();
    }
    if (config_.renderDeviceId.empty() && !virtualRenderDevices_.empty()) {
        for (const auto& d : virtualRenderDevices_) {
            std::wstring ln = ConfigStore::toLower(d.name);
            if (ln.find(L"cable input") != std::wstring::npos || ln.find(L"voicemeeter input") != std::wstring::npos) {
                config_.renderDeviceId = d.id;
                break;
            }
        }
    }

    auto hasRen = [&](const std::wstring& id) {
        for (const auto& d : renderDevices_) if (d.id == id) return true;
        return false;
    };
    if (!hasRen(config_.monitorDeviceId) && !renderDevices_.empty()) {
        config_.monitorDeviceId = renderDevices_.front().id;
        for (const auto& d : renderDevices_) {
            if (!d.isVirtual) { config_.monitorDeviceId = d.id; break; }
        }
    }
}

void TrayApp::pushDspParams() {
    auto& p = router_.dsp().params();
    p.aiDenoiseEnabled.store(config_.aiDenoiseEnabled, std::memory_order_relaxed);
    p.aiEngine.store(static_cast<int>(config_.aiEngine), std::memory_order_relaxed);
    p.aiDenoiseStrength.store(config_.aiDenoiseStrength, std::memory_order_relaxed);
    p.vadGateThreshold.store(config_.vadGateThreshold, std::memory_order_relaxed);
    p.dereverbAmount.store(config_.dereverbAmount, std::memory_order_relaxed);
    p.inputGainDb.store(config_.inputGainDb, std::memory_order_relaxed);

    p.voiceFxEnabled.store(config_.voiceFxEnabled, std::memory_order_relaxed);
    p.colorX.store(config_.colorX, std::memory_order_relaxed);
    p.colorY.store(config_.colorY, std::memory_order_relaxed);
    p.warmthAmount.store(config_.warmthAmount, std::memory_order_relaxed);
    p.deEsserAmount.store(config_.deEsserAmount, std::memory_order_relaxed);
    p.compAmount.store(config_.compAmount, std::memory_order_relaxed);
    p.funVoiceMode.store(static_cast<int>(config_.funVoiceMode), std::memory_order_relaxed);
    p.funVoiceAmount.store(config_.funVoiceAmount, std::memory_order_relaxed);

    router_.setChannelMode(config_.inputChannelMode);
}

void TrayApp::evaluateEqState(bool forceApply) {
    const bool isEn = (config_.language == AppLang::EnUS);

    if (config_.eqMode == EqSwitchMode::Off) {
        const bool changed = !isEqBypassed_;
        isEqBypassed_ = true;
        isGameModeActive_ = false;
        activeGameName_.clear();
        if (forceApply || changed) {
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
        uint32_t bg = 0xFF1F8A9Eu;
        if (activeEqVisual == EqSwitchMode::Off) bg = 0xFF6B7280u;
        else if (activeEqVisual == EqSwitchMode::ForceGame) bg = 0xFFE8532Au;

        const uint32_t fg = 0xFFFFFFFFu;
        const uint32_t micDot = 0xFF34E067u;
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
            float scale = static_cast<float>(dpi_) / 96.0f;
            mmi->ptMinTrackSize.x = static_cast<LONG>(980.0f * scale);
            mmi->ptMinTrackSize.y = static_cast<LONG>(620.0f * scale);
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
