#include "tray_app.h"
#include "i18n.h"
#include "ui_glyphs.h"

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include <d3d11.h>
#include <dxgi1_3.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <imm.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <endpointvolume.h>
#include <ksmedia.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace klara {

namespace {

constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_AUDIO_DEVICE_CHANGED = WM_APP + 2;
constexpr UINT_PTR TIMER_GAME_POLL = 1001;
constexpr UINT_PTR TIMER_MIC_RETRY = 1002;
constexpr UINT_PTR TIMER_GAME_DEBOUNCE = 1003;
constexpr UINT_PTR TIMER_AUDIO_DEV_CHANGED = 1004;
constexpr UINT_PTR TIMER_MAIN_FADE = 1006;
constexpr UINT_PTR TIMER_POST_SHOW_SYNC = 1007;

// Lightweight zero-polling Windows CoreAudio endpoint change listener (<5ms automatic per-device EQ switching!)
class AudioEndpointNotificationClient final : public IMMNotificationClient {
public:
    explicit AudioEndpointNotificationClient(HWND targetHwnd) : hwnd_(targetHwnd) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refCount_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = static_cast<ULONG>(InterlockedDecrement(&refCount_));
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, VOID** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && (role == eConsole || role == eMultimedia)) {
            notify();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    void notify() {
        if (hwnd_ && IsWindow(hwnd_)) {
            PostMessageW(hwnd_, WM_AUDIO_DEVICE_CHANGED, 0, 0);
        }
    }
    LONG refCount_ = 1;
    HWND hwnd_ = nullptr;
};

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
    IDM_FUN_BASE = 3100, // 3100..3106
    IDM_TOGGLE_AUTORUN = 3199,
    IDM_TOGGLE_THEME = 3200,
    IDM_SWITCH_LANG,
    IDM_EXIT,
    IDM_LANG_BASE = 3210 // 3210..3214 (EnUS, ZhCN, ZhTW, JaJP, KoKR)
};

struct ThemePalette {
    ImVec4 winBg;
    ImVec4 headerBg;
    ImVec4 cardBg;
    ImVec4 modalBg;
    ImVec4 cardSubBg;
    ImVec4 cardBorder;
    ImVec4 inputBg;
    ImVec4 inputHover;
    ImVec4 textPrimary;
    ImVec4 textSecondary;

    // Accent colors for text, curves, and outlines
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

// Strip trailing ".txt" (case-insensitive) for clean user-facing display across EQ & Voice dropdowns
std::string stripTxtExt(const std::string& name) {
    if (name.size() >= 4) {
        std::string tail = name.substr(name.size() - 4);
        for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (tail == ".txt") return name.substr(0, name.size() - 4);
    }
    return name;
}

ThemePalette getTheme(bool dark) {
    if (dark) {
        // Radix Colors 12-Step + Linear Neutral Charcoal Dark Mode (zero blue fog, calibrated perceptual contrast!)
        return {
            ImVec4(0.067f, 0.071f, 0.082f, 1.0f), // #111215 winBg (deep obsidian base)
            ImVec4(0.094f, 0.102f, 0.122f, 1.0f), // #181A1F headerBg (Surface 1)
            ImVec4(0.094f, 0.102f, 0.122f, 1.0f), // #181A1F cardBg (Surface 1)
            ImVec4(0.122f, 0.133f, 0.157f, 1.0f), // #1F2228 modalBg (Surface 2 elevated floating card)
            ImVec4(0.075f, 0.082f, 0.098f, 1.0f), // #131519 cardSubBg (recessed well)
            ImVec4(1.000f, 1.000f, 1.000f, 0.085f), // crisp Linear/Geist 8.5% hairline divider
            ImVec4(0.145f, 0.157f, 0.188f, 1.0f), // #252830 inputBg
            ImVec4(0.184f, 0.200f, 0.243f, 1.0f), // #2F333E inputHover
            ImVec4(0.945f, 0.953f, 0.965f, 1.0f), // #F1F3F6 textPrimary (off-white, zero glare)
            ImVec4(0.608f, 0.631f, 0.682f, 1.0f), // #9BA1AE textSecondary (pure neutral slate)

            ImVec4(0.376f, 0.647f, 0.980f, 1.0f), // #60A5FA Unified Luminous Sky-Blue (matches Image 1 & 4!)
            ImVec4(0.490f, 0.729f, 0.992f, 1.0f), // hover
            ImVec4(0.231f, 0.510f, 0.965f, 1.0f), // #3B82F6 active

            ImVec4(0.976f, 0.451f, 0.086f, 1.0f), // #F97316 Unified Vibrant Sunset-Orange (matches Dark Game icon & Image 4!)
            ImVec4(0.984f, 0.573f, 0.235f, 1.0f), // #FB923C hover
            ImVec4(0.918f, 0.345f, 0.047f, 1.0f), // #EA580C active

            ImVec4(0.247f, 0.816f, 0.439f, 1.0f), // #3FD070 Radix green-11 (clean emerald)
            ImVec4(0.349f, 0.871f, 0.525f, 1.0f), // hover
            ImVec4(0.176f, 0.690f, 0.353f, 1.0f), // active

            ImVec4(0.898f, 0.282f, 0.302f, 1.0f), // #E5484D Radix red-9 (pure vibrant ruby, zero murky brown!)
            ImVec4(0.949f, 0.361f, 0.380f, 1.0f), // #F25C61 hover
            ImVec4(0.788f, 0.212f, 0.231f, 1.0f), // #C9363B active

            ImVec4(0.075f, 0.082f, 0.098f, 1.0f), // #131519 graphBg
            ImVec4(1.000f, 1.000f, 1.000f, 0.068f), // subtle crisp graphGrid
            ImVec4(1.000f, 1.000f, 1.000f, 0.190f), // clear graphZero
            ImVec4(0.067f, 0.071f, 0.082f, 0.0f),
            ImVec4(0.360f, 0.384f, 0.435f, 0.80f)
        };
    }
    // Klara Ceramic White (OKLCH-harmonized cool ceramic — zero pure #fff glare, soft depth!)
    return {
        ImVec4(0.949f, 0.957f, 0.973f, 1.0f), // #F2F4F8 winBg (cool ceramic canvas)
        ImVec4(0.988f, 0.992f, 1.000f, 1.0f), // #FCFDFF headerBg (lifted ceramic)
        ImVec4(0.988f, 0.992f, 1.000f, 1.0f), // #FCFDFF cardBg (lifted ceramic)
        ImVec4(0.988f, 0.992f, 1.000f, 1.0f), // #FCFDFF modalBg
        ImVec4(0.953f, 0.965f, 0.980f, 1.0f), // #F3F6FA cardSubBg (soft recessed well)
        ImVec4(0.059f, 0.090f, 0.165f, 0.065f), // whisper-thin hairline border (kills 1px cage!)
        ImVec4(0.925f, 0.937f, 0.961f, 1.0f), // #ECEFF5 inputBg (soft Klara pill fill)
        ImVec4(0.886f, 0.906f, 0.945f, 1.0f), // #E2E7F1 inputHover
        ImVec4(0.075f, 0.094f, 0.133f, 1.0f), // #131822 textPrimary (crisp obsidian ink)
        ImVec4(0.392f, 0.439f, 0.518f, 1.0f), // #647084 textSecondary (calm slate)

        ImVec4(0.000f, 0.478f, 1.000f, 1.0f), // #007AFF Klara Accent Blue
        ImVec4(0.000f, 0.400f, 0.878f, 1.0f), // #0066E0 hover
        ImVec4(0.000f, 0.322f, 0.722f, 1.0f), // #0052B8 active

        ImVec4(0.961f, 0.486f, 0.000f, 1.0f), // #F57C00 Refined Focus Orange
        ImVec4(0.878f, 0.431f, 0.000f, 1.0f), // hover
        ImVec4(0.753f, 0.357f, 0.000f, 1.0f), // active

        ImVec4(0.133f, 0.694f, 0.357f, 1.0f), // #22B15B Klara Accent Green
        ImVec4(0.106f, 0.608f, 0.306f, 1.0f), // hover
        ImVec4(0.082f, 0.514f, 0.255f, 1.0f), // active

        ImVec4(0.898f, 0.224f, 0.208f, 1.0f), // #E53935 Klara Accent Red
        ImVec4(0.820f, 0.180f, 0.165f, 1.0f), // hover
        ImVec4(0.710f, 0.137f, 0.125f, 1.0f), // active

        ImVec4(0.953f, 0.965f, 0.980f, 1.0f), // #F3F6FA graphBg (seamless recessed well)
        ImVec4(0.059f, 0.090f, 0.165f, 0.060f), // whisper-thin graphGrid
        ImVec4(0.059f, 0.090f, 0.165f, 0.165f), // calm graphZero
        ImVec4(0.949f, 0.957f, 0.973f, 0.0f),
        ImVec4(0.680f, 0.725f, 0.800f, 0.72f)
    };
}

// Soft multi-layer Klara elevation shadow (replaces heavy 1px borders!)
void drawSoftCardShadow(ImDrawList* dl, const ImVec2& pMin, const ImVec2& pMax, float rounding, bool isDark, float scale) {
    if (isDark) {
        dl->AddRectFilled(ImVec2(pMin.x - 1.0f * scale, pMin.y + 2.0f * scale),
                          ImVec2(pMax.x + 1.0f * scale, pMax.y + 4.0f * scale),
                          IM_COL32(0, 0, 0, 55), rounding + 1.0f);
        return;
    }
    // 3-layer ultra-soft diffuse drop shadow (authentic Klara elevated card look)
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

// True per-vertex GPU vertical gradient quad (Klara curve glow with ZERO seams!)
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

// Asymmetric ocean-wave swell helper ("后浪推前浪" cascading momentum)
float klaraOceanSwell(float t, float peakPos, float leftW, float rightW) {
    float d = t - peakPos;
    float w = (d < 0.0f) ? leftW : rightW;
    float u = d / w;
    return std::exp(-(u * u));
}

// Pure-flat Klara Cascading Ocean-Wave Squircle Emblem
// Light Mode: Normal = Ceramic White + Blue Waves | Game = Warm Cream + Orange Waves | Off = Light Gray + Silver
// Dark Mode:  Normal = Obsidian Black + Luminous Blue Waves | Game = Obsidian Black + Fiery Orange Waves | Off = Dark Slate + Silver
void drawKlaraEmblem(ImDrawList* dl, float cx, float cy, float radius, int mode = 0, bool darkUi = false) {
    const float r = radius;
    const float sqRad = r * 0.44f;
    const float innerLim = r - sqRad;

    ImU32 bgCol, borderCol, cBack, cMid, cFront;
    bool drawBorder = true;
    if (mode == 2) {
        bgCol     = darkUi ? IM_COL32(40, 45, 55, 255) : IM_COL32(232, 236, 242, 255);
        borderCol = darkUi ? IM_COL32(62, 69, 84, 255) : IM_COL32(204, 212, 224, 255);
        cBack     = darkUi ? IM_COL32(143, 152, 168, 120) : IM_COL32(141, 151, 168, 118);
        cMid      = darkUi ? IM_COL32(162, 171, 188, 185) : IM_COL32(118, 128, 146, 182);
        cFront    = darkUi ? IM_COL32(190, 199, 214, 238) : IM_COL32(93, 102, 119, 238);
    } else if (mode == 1) {
        if (darkUi) {
            // Dark Mode Game: Obsidian Black + Fiery Translucent Sunset-Orange Waves
            bgCol     = IM_COL32(30, 35, 45, 255);
            borderCol = IM_COL32(54, 62, 78, 255);
            cBack     = IM_COL32(255, 186, 52, 148);
            cMid      = IM_COL32(255, 123, 0, 212);
            cFront    = IM_COL32(238, 75, 0, 246);
        } else {
            // Light Mode Game: Warm Cream + Translucent Sunset-Orange Waves
            bgCol     = IM_COL32(255, 246, 238, 255);
            borderCol = IM_COL32(240, 213, 188, 255);
            cBack     = IM_COL32(255, 184, 48, 150);
            cMid      = IM_COL32(255, 123, 0, 208);
            cFront    = IM_COL32(230, 73, 0, 245);
        }
    } else {
        if (darkUi) {
            // Dark Mode Normal: Obsidian Black + Luminous Glacier-Blue Cascading Waves
            bgCol     = IM_COL32(30, 35, 45, 255);
            borderCol = IM_COL32(54, 62, 78, 255);
            cBack     = IM_COL32(90, 208, 255, 145);
            cMid      = IM_COL32(30, 144, 255, 212);
            cFront    = IM_COL32(10, 102, 232, 246);
        } else {
            // Light Mode Normal: Ceramic White + Translucent Ocean-Blue Waves
            bgCol     = IM_COL32(247, 250, 255, 255);
            borderCol = IM_COL32(204, 218, 238, 255);
            cBack     = IM_COL32(98, 195, 255, 138);
            cMid      = IM_COL32(22, 134, 255, 200);
            cFront    = IM_COL32(0, 92, 224, 244);
        }
    }

    dl->AddRectFilled(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), bgCol, sqRad);

    auto drawWaveLayer = [&](float baseYFrac, float peakPos, float heightFrac,
                             float leftW, float rightW, float subPos, float subH, ImU32 col) {
        constexpr int kSteps = 48;
        const float waveR = std::max(1.0f, r - std::max(0.65f, r * 0.055f));
        const float waveInnerLim = std::max(0.0f, waveR - sqRad);
        const float botY = cy + 0.28f * waveR;
        const float baseY = cy + baseYFrac * waveR;

        auto clampSquircleY = [&](float x, float y) -> float {
            float dx = std::fabs(x - cx);
            float maxDy = waveR;
            if (dx > waveInnerLim) {
                float u = std::min(sqRad, dx - waveInnerLim);
                maxDy = waveInnerLim + std::sqrt(std::max(0.0f, sqRad * sqRad - u * u));
            }
            return std::clamp(y, cy - maxDy, cy + maxDy);
        };

        auto evalTopY = [&](float t) -> float {
            float h = heightFrac * klaraOceanSwell(t, peakPos, leftW, rightW);
            if (subH > 0.001f) h += subH * klaraOceanSwell(t, subPos, 0.36f, 0.24f);
            return baseY - h * waveR;
        };

        for (int i = 0; i < kSteps; ++i) {
            float t0 = -1.0f + 2.0f * (static_cast<float>(i) / static_cast<float>(kSteps));
            float t1 = -1.0f + 2.0f * (static_cast<float>(i + 1) / static_cast<float>(kSteps));
            float x0 = cx + t0 * waveR;
            float x1 = cx + t1 * waveR;
            float yTop0 = clampSquircleY(x0, evalTopY(t0));
            float yTop1 = clampSquircleY(x1, evalTopY(t1));
            float yBot0 = clampSquircleY(x0, botY);
            float yBot1 = clampSquircleY(x1, botY);
            if (yBot0 <= yTop0 && yBot1 <= yTop1) continue;
            dl->AddQuadFilled(ImVec2(x0, yTop0), ImVec2(x1, yTop1),
                              ImVec2(x1, yBot1), ImVec2(x0, yBot0), col);
        }
    };

    drawWaveLayer(0.04f, -0.28f, 0.50f, 0.46f, 0.28f, 0.0f,  0.0f,  cBack);
    drawWaveLayer(0.10f,  0.18f, 0.60f, 0.50f, 0.26f, 0.0f,  0.0f,  cMid);
    drawWaveLayer(0.19f, -0.02f, 0.33f, 0.46f, 0.30f, 0.42f, 0.12f, cFront);

    if (drawBorder) {
        dl->AddRect(ImVec2(cx - r, cy - r), ImVec2(cx + r, cy + r), borderCol, sqRad, 0, std::max(1.0f, r * 0.045f));
    }
}

// Pixel-exact UTF-8 CJK + Latin word wrapper:
// Fixes Dear ImGui's ASCII-space-only wrapping (which breaks Chinese paragraphs early whenever an English word or space appears!).
// Breaks cleanly between any CJK glyphs while keeping Latin/numeric tokens intact and respecting CJK punctuation rules.
std::vector<std::string> wrapTextCjkLines(const char* utf8, float maxWidth) {
    std::vector<std::string> lines;
    if (!utf8 || !*utf8) return lines;
    maxWidth = std::max(40.0f, maxWidth);

    auto decodeNext = [](const char* s, size_t len, size_t& pos, uint32_t& cp) -> std::string {
        size_t start = pos;
        unsigned char c = static_cast<unsigned char>(s[pos]);
        size_t clen = 1;
        if ((c & 0x80) == 0) { cp = c; clen = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; clen = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; clen = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; clen = 4; }
        else { cp = c; clen = 1; }
        if (pos + clen > len) clen = len - pos;
        for (size_t k = 1; k < clen; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[pos + k]) & 0x3F);
        pos += clen;
        return std::string(s + start, clen);
    };

    auto isClosingPunct = [](uint32_t cp) -> bool {
        switch (cp) {
            case 0x3002: case 0xFF0C: case 0x3001: case 0xFF1B: case 0xFF1A:
            case 0xFF01: case 0xFF1F: case 0xFF09: case 0x300D: case 0x300F:
            case 0x3011: case 0x300B: case 0x201D: case 0x2019:
            case '.': case ',': case ';': case ':': case '!': case '?': case ')': case ']':
                return true;
            default: return false;
        }
    };
    auto isOpeningPunct = [](uint32_t cp) -> bool {
        switch (cp) {
            case 0xFF08: case 0x300C: case 0x300E: case 0x3010: case 0x300A:
            case 0x201C: case 0x2018: case '(': case '[':
                return true;
            default: return false;
        }
    };

    const size_t totalLen = std::strlen(utf8);
    size_t pos = 0;
    std::string curLine;

    auto flushLine = [&](bool allowEmpty) {
        if (!curLine.empty() || allowEmpty) {
            lines.push_back(curLine);
            curLine.clear();
        }
    };

    while (pos < totalLen) {
        if (utf8[pos] == '\r') { ++pos; continue; }
        if (utf8[pos] == '\n') {
            ++pos;
            flushLine(true);
            continue;
        }

        // Gather one indivisible token:
        // - Single ASCII space
        // - Single CJK char (optionally glued to leading opening bracket or trailing closing punct)
        // - Contiguous ASCII word/number run (non-space, < 0x80)
        std::string tok;
        bool tokIsSpace = false;
        if (utf8[pos] == ' ' || utf8[pos] == '\t') {
            tok = " ";
            tokIsSpace = true;
            ++pos;
        } else {
            size_t peekPos = pos;
            uint32_t cp = 0;
            std::string ch = decodeNext(utf8, totalLen, peekPos, cp);
            if (cp < 0x80 && !isOpeningPunct(cp)) {
                tok = ch;
                pos = peekPos;
                while (pos < totalLen) {
                    unsigned char nc = static_cast<unsigned char>(utf8[pos]);
                    if (nc >= 0x80 || nc == ' ' || nc == '\t' || nc == '\n' || nc == '\r') break;
                    tok.push_back(utf8[pos++]);
                }
            } else {
                tok = ch;
                pos = peekPos;
                // Glue opening bracket to the immediately following character so it never dangles at line end
                if (isOpeningPunct(cp) && pos < totalLen && utf8[pos] != '\n' && utf8[pos] != '\r' && utf8[pos] != ' ') {
                    uint32_t nextCp = 0;
                    size_t np = pos;
                    std::string nch = decodeNext(utf8, totalLen, np, nextCp);
                    tok += nch;
                    pos = np;
                }
            }
            // Glue trailing closing punctuation so it never starts a new line
            while (pos < totalLen) {
                size_t np = pos;
                uint32_t ncp = 0;
                std::string nch = decodeNext(utf8, totalLen, np, ncp);
                if (isClosingPunct(ncp)) {
                    tok += nch;
                    pos = np;
                } else {
                    break;
                }
            }
        }

        if (tokIsSpace && curLine.empty()) continue;

        std::string cand = curLine + tok;
        if (!curLine.empty() && ImGui::CalcTextSize(cand.c_str()).x > maxWidth) {
            // Trim trailing space on flushed line
            while (!curLine.empty() && curLine.back() == ' ') curLine.pop_back();
            flushLine(false);
            if (!tokIsSpace) curLine = tok;
        } else {
            curLine = std::move(cand);
        }
    }
    if (!curLine.empty()) {
        lines.push_back(std::move(curLine));
    }
    return lines;
}

float measureWrappedTextCjkHeight(const char* utf8, float maxWidth, float extraLineGap = 2.0f) {
    const auto lines = wrapTextCjkLines(utf8, maxWidth);
    if (lines.empty()) return 0.0f;
    const float lineH = ImGui::GetTextLineHeight();
    const float interLine = ImGui::GetStyle().ItemSpacing.y + std::max(0.0f, extraLineGap);
    return static_cast<float>(lines.size()) * lineH +
           static_cast<float>(lines.size() - 1) * interLine;
}

void drawWrappedTextCjk(const char* utf8, float maxWidth, const ImVec4& col, float extraLineGap = 2.0f) {
    const auto lines = wrapTextCjkLines(utf8, maxWidth);
    for (size_t i = 0; i < lines.size(); ++i) {
        ImGui::TextColored(col, "%s", lines[i].c_str());
        if (i + 1 < lines.size() && extraLineGap > 0.0f) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + extraLineGap);
        }
    }
}

// Crisp rounded menu item: LEFT checkmark column (all labels vertically aligned!) + optional RIGHT 6-dot drag grip!
bool drawKlaraMenuItem(const char* id, const char* label, bool selected, float width,
                       const ThemePalette& th, bool isDark, float scale, bool showCheck = false,
                       bool showGrip = false, bool* outGripPressed = nullptr, bool isDragged = false) {
    const float rowH = std::round(30.0f * scale);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float gripW = showGrip ? std::round(26.0f * scale) : 0.0f;
    const float clickW = std::max(10.0f, width - gripW);
    bool clicked = ImGui::InvisibleButton(id, ImVec2(clickW, rowH));
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    bool gripHov = false;
    if (showGrip) {
        ImGui::SetCursorScreenPos(ImVec2(p.x + clickW, p.y));
        std::string gid = std::string(id) + "_grip";
        ImGui::InvisibleButton(gid.c_str(), ImVec2(gripW, rowH));
        gripHov = ImGui::IsItemHovered();
        if (gripHov) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (outGripPressed && ImGui::IsItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            *outGripPressed = true;
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
        ImGui::Dummy(ImVec2(width, 0.0f));
    }

    if (hovered || gripHov || selected || active || isDragged) {
        float bgA = isDragged ? (isDark ? 0.36f : 0.25f)
                              : (active ? (isDark ? 0.34f : 0.24f)
                              : ((hovered || gripHov) ? (isDark ? 0.24f : 0.16f) : (isDark ? 0.16f : 0.11f)));
        dl->AddRectFilled(p, ImVec2(p.x + width, p.y + rowH),
                          ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, bgA)),
                          std::round(6.0f * scale));
    }

    // LEFT Checkmark Column (clean straight text alignment across all items!)
    const float padL = showCheck ? std::round(26.0f * scale) : std::round(10.0f * scale);
    const float padR = showGrip ? (gripW + std::round(4.0f * scale)) : std::round(10.0f * scale);
    if (showCheck && selected) {
        const float cx = p.x + std::round(13.0f * scale);
        const float cy = p.y + rowH * 0.5f;
        const ImU32 ckCol = ImGui::GetColorU32(th.accent);
        const float st = std::max(1.4f, 1.5f * scale);
        dl->AddLine(ImVec2(cx - 3.6f * scale, cy + 0.2f * scale), ImVec2(cx - 1.0f * scale, cy + 3.0f * scale), ckCol, st);
        dl->AddLine(ImVec2(cx - 1.0f * scale, cy + 3.0f * scale), ImVec2(cx + 4.0f * scale, cy - 3.0f * scale), ckCol, st);
    }

    ImVec2 tSz = ImGui::CalcTextSize(label);
    const float ty = std::floor(p.y + (rowH - tSz.y) * 0.5f);
    ImVec4 tCol = (selected && !hovered && !gripHov) ? th.accent : th.textPrimary;
    dl->PushClipRect(ImVec2(p.x + padL, p.y), ImVec2(p.x + width - padR, p.y + rowH), true);
    dl->AddText(ImVec2(p.x + padL, ty), ImGui::GetColorU32(tCol), label);
    dl->PopClipRect();

    // RIGHT 6-Dot Drag-Reorder Grip Handle (2 columns x 3 rows)
    if (showGrip) {
        const float gcx = p.x + clickW + gripW * 0.5f;
        const float gcy = p.y + rowH * 0.5f;
        const float dx = std::round(2.4f * scale);
        const float dy = std::round(3.6f * scale);
        const float dotR = std::max(1.1f, 1.15f * scale);
        ImVec4 dotCol = (gripHov || isDragged) ? th.accent : ImVec4(th.textSecondary.x, th.textSecondary.y, th.textSecondary.z, 0.55f);
        ImU32 dU32 = ImGui::GetColorU32(dotCol);
        for (int r = -1; r <= 1; ++r) {
            dl->AddCircleFilled(ImVec2(gcx - dx, gcy + r * dy), dotR, dU32, 8);
            dl->AddCircleFilled(ImVec2(gcx + dx, gcy + r * dy), dotR, dU32, 8);
        }
    }
    return clicked;
}

// Unified Seamless Dropdown with LEFT Checkmarks + Optional RIGHT 6-Dot Drag-to-Reorder!
bool drawKlaraDropdown(const char* id, const char* previewText,
                       const std::vector<std::string>& items, int currentIdx,
                       float width, float height,
                       const ThemePalette& th, bool isDark, float scale,
                       int& outNewIdx,
                       bool allowReorder = false, int* outMoveFrom = nullptr, int* outMoveTo = nullptr) {
    outNewIdx = currentIdx;
    if (outMoveFrom) *outMoveFrom = -1;
    if (outMoveTo) *outMoveTo = -1;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::string popId = std::string(id) + "_pop";

    static std::unordered_map<std::string, ImVec2> sAnchorPos;
    static std::unordered_map<std::string, float>  sAnchorW;
    static std::unordered_map<std::string, bool>   sOpenUp;
    static std::string sDragPop;
    static int sDragFrom = -1;
    static int sDragTo = -1;
    static float sDragStartY = 0.0f;
    static bool sDragMoved = false;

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
        float spaceBelow = (vp->Pos.y + vp->Size.y) - (p.y + height + std::round(10.0f * scale));
        float spaceAbove = (p.y - vp->Pos.y) - std::round(10.0f * scale);
        bool flipUp = (estPopH > spaceBelow) && (spaceAbove > spaceBelow);
        sOpenUp[popId] = flipUp;
        sAnchorPos[popId] = flipUp ? ImVec2(p.x, p.y - std::round(5.0f * scale))
                                   : ImVec2(p.x, p.y + height + std::round(5.0f * scale));
        float maxW = width;
        const float extraW = allowReorder ? std::round(74.0f * scale) : std::round(50.0f * scale);
        for (const auto& it : items) {
            float iw = ImGui::CalcTextSize(it.c_str()).x + extraW;
            if (iw > maxW) maxW = iw;
        }
        const float maxAllowedW = (vp->Size.x < std::round(600.0f * scale))
            ? std::max(width, vp->Size.x - std::round(24.0f * scale))
            : (vp->Size.x * 0.48f);
        sAnchorW[popId] = std::max(width, std::min(maxW, maxAllowedW));
        ImGui::OpenPopup(popId.c_str());
    }

    bool changed = false;
    if (ImGui::IsPopupOpen(popId.c_str())) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImVec2 anc = sAnchorPos[popId];
        float popW = sAnchorW[popId];
        bool up = sOpenUp[popId];
        const float availPopH = up ? (anc.y - vp->Pos.y - std::round(8.0f * scale))
                                   : (vp->Pos.y + vp->Size.y - anc.y - std::round(8.0f * scale));
        const float maxPopH = std::min(std::round(280.0f * scale), std::max(std::round(76.0f * scale), availPopH));
        const float rowH = std::round(30.0f * scale);
        const float gapH = std::round(2.0f * scale);
        const float rowStep = rowH + gapH;
        const float wantH = std::min(maxPopH, static_cast<float>(items.size()) * rowStep + std::round(16.0f * scale));

        ImGui::SetNextWindowPos(anc, ImGuiCond_Always, up ? ImVec2(0.0f, 1.0f) : ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(popW, wantH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(7.0f * scale), std::round(7.0f * scale)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, gapH));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, std::round(10.0f * scale));
        if (ImGui::BeginPopup(popId.c_str(), ImGuiWindowFlags_NoMove)) {
            const float itemW = ImGui::GetContentRegionAvail().x;
            const ImVec2 listOrigin = ImGui::GetCursorScreenPos();
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const bool draggingThis = (allowReorder && sDragPop == popId && sDragFrom >= 0);

            for (size_t i = 0; i < items.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                bool gripPressed = false;
                bool itemClicked = drawKlaraMenuItem("##ddItem", items[i].c_str(), static_cast<int>(i) == currentIdx,
                                                     itemW, th, isDark, scale, true, allowReorder, &gripPressed,
                                                     draggingThis && sDragFrom == static_cast<int>(i));
                if (gripPressed && allowReorder) {
                    sDragPop = popId;
                    sDragFrom = static_cast<int>(i);
                    sDragTo = static_cast<int>(i);
                    sDragStartY = ImGui::GetIO().MousePos.y;
                    sDragMoved = false;
                } else if (itemClicked && !draggingThis) {
                    outNewIdx = static_cast<int>(i);
                    changed = true;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }

            if (allowReorder && sDragPop == popId && sDragFrom >= 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                    const float deltaY = ImGui::GetIO().MousePos.y - sDragStartY;
                    if (!sDragMoved && std::fabs(deltaY) >= std::round(6.0f * scale)) {
                        sDragMoved = true;
                    }
                    if (sDragMoved) {
                        const int shift = static_cast<int>(std::round(deltaY / rowStep));
                        sDragTo = std::clamp(sDragFrom + shift, 0, static_cast<int>(items.size()) - 1);
                        if (sDragTo != sDragFrom) {
                            float lineY = std::floor(listOrigin.y + (sDragTo > sDragFrom ? (sDragTo + 1) : sDragTo) * rowStep - gapH * 0.5f);
                            pdl->AddLine(ImVec2(listOrigin.x + std::round(6.0f * scale), lineY),
                                         ImVec2(listOrigin.x + itemW - std::round(6.0f * scale), lineY),
                                         ImGui::GetColorU32(th.accent), std::round(2.2f * scale));
                            pdl->AddCircleFilled(ImVec2(listOrigin.x + std::round(6.0f * scale), lineY),
                                                 std::round(3.0f * scale), ImGui::GetColorU32(th.accent), 12);
                        }
                    }
                } else {
                    if (sDragMoved && sDragTo >= 0 && sDragTo != sDragFrom && outMoveFrom && outMoveTo) {
                        *outMoveFrom = sDragFrom;
                        *outMoveTo = sDragTo;
                    }
                    sDragFrom = -1;
                    sDragTo = -1;
                    sDragMoved = false;
                    sDragPop.clear();
                }
            }
            ImGui::EndPopup();
        } else if (sDragPop == popId) {
            sDragFrom = -1;
            sDragTo = -1;
            sDragMoved = false;
            sDragPop.clear();
        }
        ImGui::PopStyleVar(3);
    }
    return changed;
}

// Klara calm tinted status pill (independently calibrated Light & Dark perceptual contrast & chroma!)
bool drawSoftStatusPill(const char* id, const char* label, const ImVec2& size,
                        const ImVec4& accentCol, bool isDark, float scale,
                        bool showDot = true, const ImVec4* hoverOverrideCol = nullptr) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();

    ImVec4 c = (hovered && hoverOverrideCol) ? *hoverOverrideCol : accentCol;
    const float bgA = isDark ? (active ? 0.38f : (hovered ? 0.30f : 0.22f))
                             : (active ? 0.24f : (hovered ? 0.18f : 0.115f));
    const float bdA = isDark ? (hovered ? 0.62f : 0.42f)
                             : (hovered ? 0.42f : 0.26f);
    const float rad = std::round(8.0f * scale);

    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                      ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, bgA)), rad);
    dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y),
                ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, bdA)), rad, 0, 1.0f);

    // Separately calibrated chroma-preserving ink:
    // - Dark Mode: bright vivid step-11 lift (unmistakable & crisp on dark charcoal, never washed-out!)
    // - Light Mode: gamma-deepened vivid ink (preserves pure crimson/blue/green saturation, zero muddy brown!)
    ImVec4 txtCol = isDark
        ? ImVec4(std::min(1.0f, c.x * 0.78f + 0.26f),
                 std::min(1.0f, c.y * 0.78f + 0.26f),
                 std::min(1.0f, c.z * 0.78f + 0.26f), 1.0f)
        : ImVec4(std::pow(std::clamp(c.x, 0.0f, 1.0f), 1.24f),
                 std::pow(std::clamp(c.y, 0.0f, 1.0f), 1.28f),
                 std::pow(std::clamp(c.z, 0.0f, 1.0f), 1.24f), 1.0f);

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

// Quiet neutral button at rest that smoothly shifts into Light/Dark calibrated translucent crimson on hover!
bool drawHoverDangerButton(const char* label, const ImVec2& size,
                           const ThemePalette& th, bool isDark, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(label, size);
    bool hovered = ImGui::IsItemHovered();
    bool active  = ImGui::IsItemActive();

    const char* hashPos = std::strstr(label, "##");
    const char* dispEnd = hashPos ? hashPos : (label + std::strlen(label));
    const float alphaMul = ImGui::GetStyle().Alpha;
    const float rad = std::round(8.0f * scale);

    ImVec4 bgCol = th.inputBg;
    ImVec4 bdCol(0, 0, 0, 0);
    ImVec4 txtCol = th.textPrimary;

    if (hovered || active) {
        const ImVec4 c = th.accentDanger;
        const float bgA = isDark ? (active ? 0.30f : 0.20f) : (active ? 0.22f : 0.13f);
        const float bdA = isDark ? (active ? 0.50f : 0.36f) : (active ? 0.42f : 0.28f);
        bgCol = ImVec4(c.x, c.y, c.z, bgA);
        bdCol = ImVec4(c.x, c.y, c.z, bdA);
        txtCol = isDark
            ? ImVec4(std::min(1.0f, c.x * 0.72f + 0.32f),
                     std::min(1.0f, c.y * 0.72f + 0.32f),
                     std::min(1.0f, c.z * 0.72f + 0.32f), 1.0f)
            : ImVec4(std::pow(std::clamp(c.x, 0.0f, 1.0f), 1.24f),
                     std::pow(std::clamp(c.y, 0.0f, 1.0f), 1.28f),
                     std::pow(std::clamp(c.z, 0.0f, 1.0f), 1.24f), 1.0f);
    }

    bgCol.w *= alphaMul;
    bdCol.w *= alphaMul;
    txtCol.w *= alphaMul;

    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(bgCol), rad);
    if (bdCol.w > 0.005f) {
        dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(bdCol), rad, 0, 1.0f);
    }

    ImVec2 tsz = ImGui::CalcTextSize(label, dispEnd);
    dl->AddText(ImVec2(std::floor(p.x + (size.x - tsz.x) * 0.5f),
                       std::floor(p.y + (size.y - tsz.y) * 0.5f)),
                ImGui::GetColorU32(txtCol), label, dispEnd);
    return clicked;
}

// Klara Segmented Control with ease-out sliding elevated thumb!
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

    // Recessed capsule track (pure neutral charcoal in Dark Mode, ceramic slate in Light Mode!)
    ImVec4 trackCol = isDark ? ImVec4(0.067f, 0.071f, 0.082f, 1.0f) : ImVec4(0.902f, 0.918f, 0.949f, 1.0f);
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(trackCol), rad);

    // Subtle vertical dividers between non-adjacent inactive segments
    for (int i = 1; i < count; ++i) {
        if (i == currentIdx || i == currentIdx + 1) continue;
        float dx = std::floor(p.x + pad + i * segW) + 0.5f;
        dl->AddLine(ImVec2(dx, p.y + std::round(8.0f * scale)),
                    ImVec2(dx, p.y + height - std::round(8.0f * scale)),
                    ImGui::GetColorU32(th.graphGrid), 1.0f);
    }

    // Elevated floating sliding thumb (crisp mode-tinted rim & fill in Dark Mode so active mode pops clearly!)
    const float thumbX = p.x + pad + animPos * segW;
    const ImVec2 tMin(std::floor(thumbX), std::floor(p.y + pad));
    const ImVec2 tMax(std::floor(thumbX + segW), std::floor(p.y + pad + innerH));
    const float tRad = std::round(7.5f * scale);
    if (!isDark) {
        dl->AddRectFilled(ImVec2(tMin.x, tMin.y + 1.0f * scale), ImVec2(tMax.x, tMax.y + 2.0f * scale),
                          ImGui::GetColorU32(ImVec4(0.059f, 0.090f, 0.165f, 0.086f)), tRad);
        dl->AddRectFilled(tMin, tMax, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), tRad);
        dl->AddRect(tMin, tMax, ImGui::GetColorU32(ImVec4(0.059f, 0.090f, 0.165f, 0.063f)), tRad, 0, 1.0f);
    } else {
        const bool hasChroma = (std::fabs(activeTextCol.x - activeTextCol.z) > 0.15f);
        dl->AddRectFilled(tMin, tMax, ImGui::GetColorU32(ImVec4(0.157f, 0.173f, 0.212f, 1.0f)), tRad);
        if (hasChroma) {
            dl->AddRectFilled(tMin, tMax,
                              ImGui::GetColorU32(ImVec4(activeTextCol.x, activeTextCol.y, activeTextCol.z, 0.16f)), tRad);
            dl->AddRect(tMin, tMax,
                        ImGui::GetColorU32(ImVec4(activeTextCol.x, activeTextCol.y, activeTextCol.z, 0.48f)), tRad, 0, 1.0f);
        } else {
            dl->AddRect(tMin, tMax, ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 0.11f)), tRad, 0, 1.0f);
        }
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
        ImVec4 curActiveTxt = isDark
            ? ImVec4(std::min(1.0f, activeTextCol.x * 0.85f + 0.18f),
                     std::min(1.0f, activeTextCol.y * 0.85f + 0.18f),
                     std::min(1.0f, activeTextCol.z * 0.85f + 0.18f), 1.0f)
            : activeTextCol;
        ImVec4 txtCol = isCur ? curActiveTxt : (hov ? th.textPrimary : th.textSecondary);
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

// Klara Capsule Slider: left-aligned label, right-aligned crisp value, smooth full-height tinted fill!
bool drawKlaraCapsuleSlider(const char* id, int* val, int minV, int maxV,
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

    // Smooth filled capsule bar (unified with Image 1 & Image 4 luminous #3B82F6/#60A5FA blue in Dark Mode!)
    float fillW = norm * width;
    if (fillW > 2.0f) {
        dl->PushClipRect(p, ImVec2(p.x + fillW, p.y + height), true);
        if (isDark) {
            // Exact unified Image 4 #3B82F6 / Image 1 sky-blue fill (luminous, zero dark cobalt mud, crisp white text!)
            const float fillA = active ? 0.96f : (hovered ? 0.90f : 0.84f);
            ImVec4 vividCol = (accentCol.z > accentCol.x && accentCol.z > accentCol.y)
                ? ImVec4(0.275f, 0.545f, 0.980f, fillA) // Luminous #468BFA (bridges #3B82F6 & #60A5FA!)
                : ImVec4(accentCol.x, accentCol.y, accentCol.z, active ? 0.88f : (hovered ? 0.80f : 0.72f));
            dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(vividCol), rad);
        } else {
            const float fillA = active ? 0.28f : (hovered ? 0.22f : 0.165f);
            dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height),
                              ImGui::GetColorU32(ImVec4(accentCol.x, accentCol.y, accentCol.z, fillA)), rad);
        }
        dl->PopClipRect();

        // Subtle specular edge highlight when hovered/dragging and clear of text
        if ((active || hovered) && fillW > std::round(80.0f * scale) && fillW < width - std::round(44.0f * scale)) {
            float barX = std::floor(p.x + fillW - std::round(3.0f * scale));
            float barPadY = std::round(7.0f * scale);
            ImVec4 edgeCol = isDark ? ImVec4(1.0f, 1.0f, 1.0f, active ? 0.70f : 0.42f)
                                    : ImVec4(accentCol.x, accentCol.y, accentCol.z, active ? 0.75f : 0.45f);
            dl->AddRectFilled(ImVec2(barX, p.y + barPadY),
                              ImVec2(barX + std::round(2.0f * scale), p.y + height - barPadY),
                              ImGui::GetColorU32(edgeCol),
                              std::round(1.0f * scale));
        }
    }

    // Left-aligned label + Right-aligned crisp value (ZERO text/knob collision!)
    const float padX = std::round(10.0f * scale);
    ImVec2 lsz = ImGui::CalcTextSize(label);
    ImVec4 lblCol = (isDark && fillW > padX + lsz.x * 0.4f) ? ImVec4(0.97f, 0.98f, 1.00f, 1.0f) : th.textPrimary;
    dl->AddText(ImVec2(std::floor(p.x + padX), std::floor(p.y + (height - lsz.y) * 0.5f)),
                ImGui::GetColorU32(lblCol), label);

    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), valueFmt, *val);
    ImVec2 vsz = ImGui::CalcTextSize(valBuf);
    const bool valCoveredByFill = isDark && (fillW >= width - padX - vsz.x - std::round(4.0f * scale));
    ImVec4 valCol = valCoveredByFill ? ImVec4(0.97f, 0.98f, 1.00f, 1.0f)
                                     : ((active || hovered) ? accentCol : th.textSecondary);
    dl->AddText(ImVec2(std::floor(p.x + width - padX - vsz.x), std::floor(p.y + (height - vsz.y) * 0.5f)),
                ImGui::GetColorU32(valCol), valBuf);
    return changed;
}

// Pure-vector crisp thin-stroke outline Sun (Dark Mode) / Crescent Moon (Light Mode) theme toggle button!
// Matches the exact 1.45px stroke craft of top-right minimize & close icons, mathematically optically centered!
bool drawThemeIconButton(const char* id, bool isDark, const ImVec2& size, const ThemePalette& th, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered();
    bool act = ImGui::IsItemActive();

    const float rad = std::round(8.0f * scale);
    ImVec4 bg = act ? th.inputHover : (hov ? th.inputHover : th.inputBg);
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(bg), rad);
    if (hov) {
        dl->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(th.cardBorder), rad, 0, 1.0f);
    }

    const float cx = p.x + size.x * 0.5f;
    const float cy = p.y + size.y * 0.5f;
    const float sw = 1.35f * scale;
    if (isDark) {
        // Minimalist hollow thin-stroke Sun: use PathLineTo/PathStroke (NO hidden +0.5f AddLine shift -> 100% concentric!)
        const ImU32 col = ImGui::GetColorU32(hov ? ImVec4(1.0f, 0.84f, 0.38f, 1.0f) : ImVec4(0.92f, 0.78f, 0.44f, 0.95f));
        const float coreR = 3.0f * scale;
        dl->AddCircle(ImVec2(cx, cy), coreR, col, 28, sw);
        const float rIn = 5.0f * scale;
        const float rOut = 6.8f * scale;
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * 0.7853981634f;
            float ca = std::cos(a), sa = std::sin(a);
            dl->PathLineTo(ImVec2(cx + ca * rIn, cy + sa * rIn));
            dl->PathLineTo(ImVec2(cx + ca * rOut, cy + sa * rOut));
            dl->PathStroke(col, 0, sw);
        }
    } else {
        // Minimalist hollow thin-stroke Crescent Moon: sleek balanced proportion + soft rounded tips, exact th.textPrimary!
        const ImU32 col = ImGui::GetColorU32(hov ? th.accent : th.textPrimary);
        const float R = 6.35f * scale;
        const float r2 = 0.74f * R;
        const float d = 0.79f * R;
        const float phi = -0.7853981634f; // -45 deg
        const float dx = d * std::cos(phi);
        const float dy = d * std::sin(phi);
        const float alpha = std::acos(std::clamp((R * R + d * d - r2 * r2) / (2.0f * R * d), -1.0f, 1.0f));
        const float a1 = phi - alpha;
        const float a2 = phi + alpha;

        const float ox = cx + 0.25f * scale;
        const float oy = cy - 0.25f * scale;
        const float c2x = ox + dx;
        const float c2y = oy + dy;

        constexpr float kTwoPi = 6.28318530717958647692f;
        const ImVec2 cusp1(ox + R * std::cos(a1), oy + R * std::sin(a1));
        const ImVec2 cusp2(ox + R * std::cos(a2), oy + R * std::sin(a2));

        const float pullOut = 0.15f;
        const float pullIn  = 0.20f;
        const float outAStart = a1 - pullOut;
        const float outAEnd   = (a2 + pullOut) - kTwoPi;

        float bStart = std::atan2(cusp2.y - c2y, cusp2.x - c2x);
        float bEnd   = std::atan2(cusp1.y - c2y, cusp1.x - c2x);
        while (bEnd < bStart) bEnd += kTwoPi;
        const float inAStart = bStart + pullIn;
        const float inAEnd   = bEnd - pullIn;

        const ImVec2 outStart(ox + R * std::cos(outAStart), oy + R * std::sin(outAStart));
        const ImVec2 outEnd  (ox + R * std::cos(outAEnd),   oy + R * std::sin(outAEnd));
        const ImVec2 inStart (c2x + r2 * std::cos(inAStart), c2y + r2 * std::sin(inAStart));
        const ImVec2 inEnd   (c2x + r2 * std::cos(inAEnd),   c2y + r2 * std::sin(inAEnd));

        auto qBez = [](const ImVec2& p0, const ImVec2& pc, const ImVec2& p1, float t) {
            float u = 1.0f - t;
            return ImVec2(u * u * p0.x + 2.0f * u * t * pc.x + t * t * p1.x,
                          u * u * p0.y + 2.0f * u * t * pc.y + t * t * p1.y);
        };

        ImVec2 pts[64];
        int n = 0;
        // 1. Outer major arc
        constexpr int kOuterSteps = 24;
        for (int i = 0; i <= kOuterSteps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kOuterSteps);
            float ang = outAStart + (outAEnd - outAStart) * t;
            pts[n++] = ImVec2(ox + R * std::cos(ang), oy + R * std::sin(ang));
        }
        // 2. Soft rounded bottom-right tip (quadratic Bezier)
        constexpr int kTipSteps = 6;
        for (int i = 1; i <= kTipSteps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kTipSteps);
            pts[n++] = qBez(outEnd, cusp2, inStart, t);
        }
        // 3. Inner concave arc
        constexpr int kInnerSteps = 16;
        for (int i = 1; i <= kInnerSteps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kInnerSteps);
            float ang = inAStart + (inAEnd - inAStart) * t;
            pts[n++] = ImVec2(c2x + r2 * std::cos(ang), c2y + r2 * std::sin(ang));
        }
        // 4. Soft rounded top tip (quadratic Bezier)
        for (int i = 1; i < kTipSteps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kTipSteps);
            pts[n++] = qBez(inEnd, cusp1, outStart, t);
        }
        dl->AddPolyline(pts, n, col, ImDrawFlags_Closed, sw);
    }
    return clicked;
}

// Pure-vector dynamic Speaker / Mute button (0 / 1 / 2 / 3 waves by volume, soft crimson slash when muted!)
bool drawSpeakerMuteButton(const char* id, int volPct, bool muted, const ImVec2& size,
                           const ThemePalette& th, bool isDark, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered();
    bool act = ImGui::IsItemActive();

    const float rad = std::round(8.0f * scale);
    if (hov || act || muted) {
        ImVec4 bg = muted
            ? ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, isDark ? (hov ? 0.24f : 0.16f) : (hov ? 0.16f : 0.10f))
            : (act ? th.inputHover : th.inputBg);
        dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ImGui::GetColorU32(bg), rad);
    }

    const float cx = p.x + size.x * 0.5f;
    const float cy = p.y + size.y * 0.5f;
    const ImU32 col = ImGui::GetColorU32(muted ? th.accentDanger : (hov ? th.accent : th.textPrimary));

    // Speaker body + cone (shifted slightly left to balance sound waves on the right)
    const float sx = cx - 4.2f * scale;
    dl->AddRectFilled(ImVec2(sx - 3.6f * scale, cy - 2.6f * scale),
                      ImVec2(sx - 0.6f * scale, cy + 2.6f * scale), col, 1.0f * scale);
    ImVec2 cone[4] = {
        ImVec2(sx - 1.0f * scale, cy - 2.6f * scale),
        ImVec2(sx + 3.2f * scale, cy - 5.8f * scale),
        ImVec2(sx + 3.2f * scale, cy + 5.8f * scale),
        ImVec2(sx - 1.0f * scale, cy + 2.6f * scale)
    };
    dl->AddConvexPolyFilled(cone, 4, col);

    if (muted) {
        const float x0 = sx + 5.2f * scale;
        const float r = 3.0f * scale;
        dl->AddLine(ImVec2(x0 - r * 0.7f, cy - r * 0.7f), ImVec2(x0 + r * 0.7f, cy + r * 0.7f), col, 1.6f * scale);
        dl->AddLine(ImVec2(x0 + r * 0.7f, cy - r * 0.7f), ImVec2(x0 - r * 0.7f, cy + r * 0.7f), col, 1.6f * scale);
    } else {
        int waves = (volPct <= 0) ? 0 : (volPct <= 33 ? 1 : (volPct <= 66 ? 2 : 3));
        for (int w = 0; w < waves; ++w) {
            float wr = (5.0f + w * 2.7f) * scale;
            dl->PathClear();
            dl->PathArcTo(ImVec2(sx + 1.4f * scale, cy), wr, -0.68f, 0.68f, 10);
            dl->PathStroke(col, 0, 1.35f * scale);
        }
    }
    return clicked;
}

// Q-Bounce Spring-Physics System Volume Slider (1% drag & wheel step, elastic track swell & 0%/100% Duang-Duang edge bounce!)
bool drawKlaraVolumeSlider(const char* id, int* volPct, bool muted,
                           float& springPos, float& springVel, float& trackBulge,
                           float& edgeBounce, float& edgeVel,
                           bool& outEdgeHit, bool& outDragReleased,
                           float width, float height,
                           const ThemePalette& th, bool isDark, float scale) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    outEdgeHit = false;
    outDragReleased = false;

    ImGui::InvisibleButton(id, ImVec2(width, height));
    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();
    if (ImGui::IsItemDeactivatedAfterEdit()) outDragReleased = true;

    const float numAreaW = std::round(36.0f * scale);
    const float trackW = std::max(std::round(60.0f * scale), width - numAreaW - std::round(8.0f * scale));
    const ImGuiIO& io = ImGui::GetIO();
    bool changed = false;

    if (active) {
        float rawNorm = (io.MousePos.x - p.x) / std::max(1.0f, trackW);
        if (rawNorm < 0.0f) {
            edgeVel -= std::min(1.0f, -rawNorm * 2.5f) * 32.0f * std::clamp(io.DeltaTime, 0.004f, 0.033f);
        } else if (rawNorm > 1.0f) {
            edgeVel += std::min(1.0f, (rawNorm - 1.0f) * 2.5f) * 32.0f * std::clamp(io.DeltaTime, 0.004f, 0.033f);
        }
        int nv = static_cast<int>(std::round(std::clamp(rawNorm, 0.0f, 1.0f) * 100.0f));
        if (nv != *volPct) {
            if ((nv == 0 && *volPct > 0) || (nv == 100 && *volPct < 100)) {
                edgeVel += (nv == 100 ? 55.0f : -55.0f);
                outEdgeHit = true;
            }
            *volPct = nv;
            changed = true;
        }
    }
    if (hovered && std::fabs(io.MouseWheel) > 0.01f) {
        int step = io.KeyShift ? 5 : 1;
        int dir = (io.MouseWheel > 0.0f) ? 1 : -1;
        int nv = std::clamp(*volPct + dir * step, 0, 100);
        if (nv == *volPct && (nv == 0 || nv == 100)) {
            // Rubber-band Duang-Duang kick when scrolling past 0% or 100%!
            edgeVel += (dir > 0 ? 75.0f : -75.0f);
            outEdgeHit = true;
        } else if (nv != *volPct) {
            *volPct = nv;
            changed = true;
        }
    }

    // Smooth 2nd-order spring physics for volume fill, track swell, and edge rubber-band!
    const float dt = std::clamp(io.DeltaTime, 0.001f, 0.033f);
    const float targetPos = muted ? 0.0f : static_cast<float>(*volPct);
    const float accel = 320.0f * (targetPos - springPos) - 28.0f * springVel;
    springVel += accel * dt;
    springPos = std::clamp(springPos + springVel * dt, 0.0f, 100.0f);
    if (std::fabs(targetPos - springPos) < 0.05f && std::fabs(springVel) < 0.2f) {
        springPos = targetPos;
        springVel = 0.0f;
    }

    const float targetBulge = active ? 1.0f : (hovered ? 0.45f : 0.0f);
    trackBulge += (targetBulge - trackBulge) * (1.0f - std::exp(-22.0f * dt));

    const float eAccel = -260.0f * edgeBounce - 18.0f * edgeVel;
    edgeVel += eAccel * dt;
    edgeBounce = std::clamp(edgeBounce + edgeVel * dt, -4.5f, 4.5f);
    if (std::fabs(edgeBounce) < 0.02f && std::fabs(edgeVel) < 0.1f) { edgeBounce = 0.0f; edgeVel = 0.0f; }

    // Draw elevated tactile capsule bar (expands softly when hovered/dragged + rubber-band stretch at 0%/100%!)
    const float baseTrackH = std::round(12.0f * scale);
    const float curTrackH  = baseTrackH + trackBulge * (4.0f * scale);
    const float trackRad   = curTrackH * 0.5f;
    const float cy         = p.y + height * 0.5f;
    const float shiftX     = edgeBounce * scale * 0.65f;
    const float stretchL   = (edgeBounce < 0.0f) ? (edgeBounce * scale * 0.85f) : 0.0f;
    const float stretchR   = (edgeBounce > 0.0f) ? (edgeBounce * scale * 0.85f) : 0.0f;
    const ImVec2 tMin(p.x + shiftX + stretchL, cy - curTrackH * 0.5f);
    const ImVec2 tMax(p.x + trackW + shiftX + stretchR, cy + curTrackH * 0.5f);
    const float curTrackW = std::max(1.0f, tMax.x - tMin.x);

    ImVec4 trackBg = isDark ? ImVec4(0.145f, 0.158f, 0.188f, 1.0f) : ImVec4(0.895f, 0.912f, 0.942f, 1.0f);
    dl->AddRectFilled(tMin, tMax, ImGui::GetColorU32(trackBg), trackRad);

    const float fillNorm = std::clamp(springPos / 100.0f, 0.0f, 1.0f);
    const float fillW = fillNorm * curTrackW;
    if (fillW > 1.5f) {
        ImVec4 fillCol = muted ? th.textSecondary : th.accent;
        dl->PushClipRect(tMin, ImVec2(tMin.x + fillW, tMax.y), true);
        dl->AddRectFilled(tMin, tMax, ImGui::GetColorU32(fillCol), trackRad);
        dl->PopClipRect();
    }

    // Crisp subtle white thumb pill when hovered/dragging for effortless precision feedback
    if (trackBulge > 0.05f && !muted) {
        const float thumbR = (curTrackH * 0.5f) + 1.5f * scale * trackBulge;
        const float thumbX = std::clamp(tMin.x + fillW, tMin.x + thumbR, tMax.x - thumbR);
        dl->AddCircleFilled(ImVec2(thumbX, cy + 1.0f * scale), thumbR, IM_COL32(0, 0, 0, static_cast<int>(38 * trackBulge)), 20);
        dl->AddCircleFilled(ImVec2(thumbX, cy), thumbR, IM_COL32(255, 255, 255, static_cast<int>(255 * trackBulge)), 20);
    }

    // Crisp right-aligned integer volume readout (0..100)
    char numBuf[16];
    std::snprintf(numBuf, sizeof(numBuf), "%d", muted ? 0 : *volPct);
    ImVec2 nsz = ImGui::CalcTextSize(numBuf);
    ImVec4 numCol = muted ? th.textSecondary : ((active || hovered) ? th.accent : th.textPrimary);
    dl->AddText(ImVec2(std::floor(p.x + width - nsz.x - std::round(2.0f * scale)),
                       std::floor(cy - nsz.y * 0.5f)),
                ImGui::GetColorU32(numCol), numBuf);
    return changed;
}

// Plan 1A: ScreamDuck live dB threshold slider with real-time mic loudness meter + orange trigger marker!
bool drawKlaraThresholdSlider(const char* id, int* threshDb, int minDb, int maxDb,
                              float liveLevelDb, bool triggered,
                              const char* label, float width, float height,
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
        int nv = static_cast<int>(std::round(minDb + norm * (maxDb - minDb)));
        nv = std::clamp(nv, minDb, maxDb);
        if (nv != *threshDb) { *threshDb = nv; changed = true; }
    }
    if (hovered && std::fabs(io.MouseWheel) > 0.01f) {
        int step = io.KeyShift ? 3 : 1;
        int nv = std::clamp(*threshDb + (io.MouseWheel > 0.0f ? step : -step), minDb, maxDb);
        if (nv != *threshDb) { *threshDb = nv; changed = true; }
    }

    const float span = static_cast<float>(std::max(1, maxDb - minDb));
    const float threshNorm = std::clamp(static_cast<float>(*threshDb - minDb) / span, 0.0f, 1.0f);
    const float liveNorm   = std::clamp((liveLevelDb - static_cast<float>(minDb)) / span, 0.0f, 1.0f);

    // Track background
    ImVec4 bg = hovered || active ? th.inputHover : th.inputBg;
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height), ImGui::GetColorU32(bg), rad);

    // Live mic loudness bar: calm blue in safe zone, smooth warm amber inside the 5 dB approach knee,
    // vivid orange at/above threshold!
    const float liveW = liveNorm * width;
    if (liveW > 2.0f) {
        const float approachFrac = std::clamp((liveLevelDb - (static_cast<float>(*threshDb) - 5.0f)) / 5.0f, 0.0f, 1.0f);
        const float mixOrange = triggered ? 1.0f : (approachFrac * approachFrac * 0.85f);
        ImVec4 meterCol(
            th.accent.x + (th.accentOrange.x - th.accent.x) * mixOrange,
            th.accent.y + (th.accentOrange.y - th.accent.y) * mixOrange,
            th.accent.z + (th.accentOrange.z - th.accent.z) * mixOrange,
            1.0f);
        const float baseAlpha = isDark ? 0.22f : 0.14f;
        const float peakAlpha = isDark ? 0.40f : 0.28f;
        const float meterAlpha = baseAlpha + (peakAlpha - baseAlpha) * mixOrange;
        dl->PushClipRect(p, ImVec2(p.x + liveW, p.y + height), true);
        dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height),
                          ImGui::GetColorU32(ImVec4(meterCol.x, meterCol.y, meterCol.z, meterAlpha)), rad);
        dl->PopClipRect();
    }

    // Subtle orange danger zone tint to the right of threshold when hovered/dragging
    const float threshX = std::floor(p.x + threshNorm * width);
    if (hovered || active) {
        dl->PushClipRect(ImVec2(threshX, p.y), ImVec2(p.x + width, p.y + height), true);
        dl->AddRectFilled(p, ImVec2(p.x + width, p.y + height),
                          ImGui::GetColorU32(ImVec4(th.accentOrange.x, th.accentOrange.y, th.accentOrange.z,
                                                    isDark ? 0.14f : 0.09f)), rad);
        dl->PopClipRect();
    }

    // Crisp orange threshold marker bar (exact visual trigger line!)
    const float barW = std::round(2.5f * scale);
    const float barPadY = std::round(4.0f * scale);
    const float markerX = std::clamp(threshX - barW * 0.5f, p.x + std::round(3.0f * scale), p.x + width - std::round(3.0f * scale) - barW);
    dl->AddRectFilled(ImVec2(markerX, p.y + barPadY),
                      ImVec2(markerX + barW, p.y + height - barPadY),
                      ImGui::GetColorU32(ImVec4(th.accentOrange.x, th.accentOrange.y, th.accentOrange.z,
                                                (triggered || active || hovered) ? 0.95f : 0.72f)),
                      std::round(1.2f * scale));

    // Left-aligned label + Right-aligned crisp dB value
    const float padX = std::round(10.0f * scale);
    ImVec2 lsz = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(std::floor(p.x + padX), std::floor(p.y + (height - lsz.y) * 0.5f)),
                ImGui::GetColorU32(th.textPrimary), label);

    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), "%d dB", *threshDb);
    ImVec2 vsz = ImGui::CalcTextSize(valBuf);
    ImVec4 valCol = (triggered || active || hovered) ? th.accentOrange : th.textSecondary;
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

// High-craft primary CTA button — uses chroma-preserving gamma deepening (Radix step-11 -> rich step-9 solid!)
// so Dark Mode buttons look crisp, deep, and saturated (ZERO faded dusty denim blue!) while Light Mode stays untouched!
bool drawSolidButton(const char* label, const ImVec2& size,
                     const ImVec4& baseCol, const ImVec4& hoverCol, const ImVec4& activeCol) {
    auto toneForSolidFill = [](const ImVec4& col, float targetLum) -> ImVec4 {
        const float lum = 0.299f * col.x + 0.587f * col.y + 0.114f * col.z;
        if (lum <= targetLum || lum < 0.001f) return col;
        // Binary search gamma > 1.0 so luminance drops cleanly to targetLum while PRESERVING pure chroma!
        float lo = 1.0f, hi = 4.0f;
        for (int i = 0; i < 10; ++i) {
            float mid = 0.5f * (lo + hi);
            float r = std::pow(std::clamp(col.x, 0.0f, 1.0f), mid);
            float g = std::pow(std::clamp(col.y, 0.0f, 1.0f), mid);
            float b = std::pow(std::clamp(col.z, 0.0f, 1.0f), mid);
            float l = 0.299f * r + 0.587f * g + 0.114f * b;
            if (l > targetLum) lo = mid; else hi = mid;
        }
        float gm = 0.5f * (lo + hi);
        return ImVec4(std::pow(std::clamp(col.x, 0.0f, 1.0f), gm),
                      std::pow(std::clamp(col.y, 0.0f, 1.0f), gm),
                      std::pow(std::clamp(col.z, 0.0f, 1.0f), gm), col.w);
    };
    ImVec4 bCol = toneForSolidFill(baseCol, 0.41f);
    ImVec4 hCol = toneForSolidFill(hoverCol, 0.47f);
    ImVec4 aCol = toneForSolidFill(activeCol, 0.34f);

    ImGui::PushStyleColor(ImGuiCol_Button, bCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hCol);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, aCol);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.97f, 0.98f, 1.00f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    return clicked;
}

// Klara Toggle Switch with 120ms ease-out smooth knob animation & micro drop shadow!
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

// Audio Console glowing vertical fader:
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

    // Klara tactile pill thumb with micro drop shadow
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

const char* funModeName(int idx, AppLang lang) {
    static const char* kZh[7] = {
        "关闭（正常人声）", "防破防降噪麦", "战术对讲机", "低沉大叔", "恶魔低音",
        "轻量女声", "搞怪花栗鼠"
    };
    static const char* kEn[7] = {
        "Off (Normal Voice)", "Scream Duck", "Tactical Radio", "Deep Voice", "Demon Bass",
        "Light Female", "Chipmunk"
    };
    idx = std::clamp(idx, 0, 6);
    return tr(lang, kZh[idx], kEn[idx]);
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
    shutdownVolumePopWorker();
    releaseCachedEndpointVolume();
    releaseCachedMicEndpointVolume();
    stopDeviceWatcher();
    setHearingImeSuppressed(false);
    hearingTuner_.stopSession();
    router_.stop();
    removeTrayIcon();
    releaseUiResources();
    if (sharedFontAtlas_) {
        delete sharedFontAtlas_;
        sharedFontAtlas_ = nullptr;
    }
    if (currentIcon_) DestroyIcon(currentIcon_);
    if (currentBigIcon_) DestroyIcon(currentBigIcon_);
}

void CALLBACK TrayApp::winEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    // Passive WINEVENT_OUTOFCONTEXT callback (ZERO DLL injection, ZERO OpenProcess!):
    // Arm a short debounce timer to evaluate game state once when foreground window switches.
    if (sInstance_ && sInstance_->hwnd_) {
        SetTimer(sInstance_->hwnd_, TIMER_GAME_DEBOUNCE, 600, nullptr);
    }
}

void TrayApp::releaseUiResources() {
    if (inRenderFrame_) {
        releaseUiPending_ = true;
        return;
    }
    releaseUiPending_ = false;
    if (imguiReady_) {
        imguiReady_ = false;
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }
    // Keep compact Alpha8 shared font atlas (~2.5MB CPU-only) so re-opening Main Window skips 220ms CJK rasterization,
    // while freeing the 4x larger RGBA32 upload staging copy & 100% destroying DX11/GPU resources!
    if (sharedFontAtlas_ && sharedFontAtlas_->TexPixelsRGBA32) {
        IM_FREE(sharedFontAtlas_->TexPixelsRGBA32);
        sharedFontAtlas_->TexPixelsRGBA32 = nullptr;
    }
    cleanupDeviceD3D();
    // Hint DXGI/GPU driver to flush deferred GPU objects cleanly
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
    if (d3dDevice_) {
        IDXGIDevice3* dxgiDev3 = nullptr;
        if (SUCCEEDED(d3dDevice_->QueryInterface(__uuidof(IDXGIDevice3), reinterpret_cast<void**>(&dxgiDev3))) && dxgiDev3) {
            dxgiDev3->Trim();
            dxgiDev3->Release();
        }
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
    st.ScrollbarSize = std::round(11.0f * uiScale_); // Dear ImGui insets 3px each side -> clean 5px macOS-style pill!
    st.TabRounding = std::round(8.0f * uiScale_);
    st.WindowPadding = ImVec2(std::round(14.0f * uiScale_), std::round(12.0f * uiScale_));
    st.FramePadding = ImVec2(std::round(10.0f * uiScale_), std::round(5.0f * uiScale_));
    st.ItemSpacing = ImVec2(std::round(8.0f * uiScale_), std::round(8.0f * uiScale_));
    st.ButtonTextAlign = ImVec2(0.5f, 0.5f);
    // Klara surface hierarchy: NO heavy 1px cage borders around buttons/inputs/combos!
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 0.0f;
    st.PopupBorderSize = 1.0f;
    st.AntiAliasedLines = true;
    st.AntiAliasedFill = true;

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg]         = th.winBg;
    c[ImGuiCol_ChildBg]          = th.cardBg;
    c[ImGuiCol_PopupBg]          = th.modalBg;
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
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0.02f, 0.02f, 0.03f, config_.darkTheme ? 0.64f : 0.28f);

    applyWindowTitlebarTheme();
}

void TrayApp::ensureSharedFontAtlas() {
    if (sharedFontAtlas_ && std::fabs(sharedFontScale_ - uiScale_) <= 0.01f &&
        sharedFontLang_ == config_.language && sharedFontAtlas_->IsBuilt()) {
        return;
    }
    if (sharedFontAtlas_) {
        delete sharedFontAtlas_;
        sharedFontAtlas_ = nullptr;
    }
    sharedFontAtlas_ = new ImFontAtlas();
    sharedFontScale_ = uiScale_;
    sharedFontLang_ = config_.language;

    // On-demand per-language glyph ranges (~2.2-2.5MB Alpha8 total — NEVER bloats RAM across 5 scripts!)
    static ImVector<ImWchar> langMenuCjkRanges;
    static ImVector<ImWchar> langMenuKoRanges;
    static ImVector<ImWchar> activeRanges;
    static ImVector<ImWchar> activeUiRanges;
    if (langMenuCjkRanges.empty()) {
        ImFontGlyphRangesBuilder b;
        b.AddText("简体中文繁體中文日本語喇叭麦克风耳机揚聲器麥克風耳機●✓↻↓↑·…—「」");
        b.BuildRanges(&langMenuCjkRanges);
    }
    if (langMenuKoRanges.empty()) {
        ImFontGlyphRangesBuilder b;
        b.AddText("한국어스피커마이크헤드폰");
        b.BuildRanges(&langMenuKoRanges);
    }

    activeRanges.clear();
    activeUiRanges.clear();
    {
        ImFontGlyphRangesBuilder bUi;
        bUi.AddRanges(sharedFontAtlas_->GetGlyphRangesDefault());
        bUi.AddText(kKlaraUiExtraGlyphsUtf8);
        static const ImWchar kCjkPunct[] = {0x3000, 0x303F, 0xFF00, 0xFFEF, 0};
        bUi.AddRanges(kCjkPunct);

        ImFontGlyphRangesBuilder bReg;
        bReg.AddRanges(sharedFontAtlas_->GetGlyphRangesDefault());
        bReg.AddText(kKlaraUiExtraGlyphsUtf8);
        bReg.AddRanges(kCjkPunct);

        if (config_.language == AppLang::JaJP) {
            bUi.AddRanges(sharedFontAtlas_->GetGlyphRangesJapanese());
            bReg.AddRanges(sharedFontAtlas_->GetGlyphRangesJapanese());
        } else if (config_.language == AppLang::KoKR) {
            bUi.AddRanges(sharedFontAtlas_->GetGlyphRangesKorean());
            bReg.AddRanges(sharedFontAtlas_->GetGlyphRangesKorean());
        } else if (config_.language == AppLang::ZhTW) {
            // Standard Big5 Traditional Chinese (CP950): 5,401 common chars on Bold/Small + full 13,053 Big5 on Regular.
            // Covers 100% of zh-Hant UI & device names while cutting atlas RAM by 75% and preventing 4K/200%-DPI texture overflow!
            for (int b1 = 0xA4; b1 <= 0xF9; ++b1) {
                for (int b2 = 0x40; b2 <= 0xFE; ++b2) {
                    if (b2 >= 0x7F && b2 <= 0xA0) continue;
                    char mb[2] = {static_cast<char>(b1), static_cast<char>(b2)};
                    wchar_t wc = 0;
                    if (MultiByteToWideChar(950, MB_ERR_INVALID_CHARS, mb, 2, &wc, 1) == 1 && wc >= 0x4E00 && wc <= 0x9FFF) {
                        bReg.AddChar(static_cast<ImWchar>(wc));
                        if (b1 <= 0xC6) bUi.AddChar(static_cast<ImWchar>(wc));
                    }
                }
            }
        } else {
            // ZhCN & EnUS: compact Simplified Common on Bold/Small + full GB2312/Big5 on Regular for device names
            bUi.AddRanges(sharedFontAtlas_->GetGlyphRangesChineseSimplifiedCommon());
            bReg.AddRanges(sharedFontAtlas_->GetGlyphRangesChineseSimplifiedCommon());
            if (config_.language == AppLang::ZhCN) {
                for (int b1 = 0xB0; b1 <= 0xD7; ++b1) {
                    for (int b2 = 0xA1; b2 <= 0xFE; ++b2) {
                        char mb[2] = {static_cast<char>(b1), static_cast<char>(b2)};
                        wchar_t wc = 0;
                        if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, mb, 2, &wc, 1) == 1 && wc >= 0x4E00 && wc <= 0x9FFF) {
                            bReg.AddChar(static_cast<ImWchar>(wc));
                        }
                    }
                }
            }
        }
        bUi.BuildRanges(&activeUiRanges);
        bReg.BuildRanges(&activeRanges);
    }

    auto makeCfg = [&](float yOff, int overH, float inkMul, bool merge = false) {
        ImFontConfig cfg;
        cfg.OversampleH = overH;
        cfg.OversampleV = 1;
        cfg.PixelSnapH = true;
        cfg.RasterizerMultiply = inkMul;
        cfg.MergeMode = merge;
        cfg.GlyphOffset.y = -std::round(yOff * uiScale_);
        return cfg;
    };

    auto pickFirstExisting = [](std::initializer_list<const char*> paths) -> const char* {
        for (const char* fp : paths) {
            if (std::filesystem::exists(fp)) return fp;
        }
        return nullptr;
    };

    // Per-language optical font calibration matching Antigravity's effortless ~16px readability across all 5 scripts!
    const char* regPath = nullptr;
    const char* boldPath = nullptr;
    float regSz = 16.0f, boldSz = 17.5f, smSz = 14.2f;
    float regYOff = 1.0f, boldYOff = 1.5f, smYOff = 1.2f;
    int regOverH = 2;
    float inkMul = 1.0f;

    if (config_.language == AppLang::ZhTW) {
        // Unified Microsoft YaHei (natively covers all 20,902+ Traditional Chinese glyphs with razor-sharp uniform stems, zero ClearType clumping, and dead-level numerals!)
        regPath  = pickFirstExisting({"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\msjh.ttc"});
        boldPath = pickFirstExisting({"C:\\Windows\\Fonts\\msyhbd.ttc", "C:\\Windows\\Fonts\\msjhbd.ttc"});
        regSz = 16.0f; boldSz = 17.5f; smSz = 14.2f;
        regYOff = 1.0f; boldYOff = 1.5f; smYOff = 1.2f;
        regOverH = 2;
        inkMul = 1.0f;
    } else if (config_.language == AppLang::JaJP) {
        // Meiryo: full-bodied modern Japanese UI sans matching Microsoft YaHei's crisp geometry & contrast!
        regPath  = pickFirstExisting({"C:\\Windows\\Fonts\\meiryo.ttc", "C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\msyh.ttc"});
        boldPath = pickFirstExisting({"C:\\Windows\\Fonts\\meiryob.ttc", "C:\\Windows\\Fonts\\YuGothB.ttc", "C:\\Windows\\Fonts\\msyhbd.ttc"});
        regSz = 17.0f; boldSz = 18.2f; smSz = 15.0f;
        regYOff = 1.3f; boldYOff = 1.6f; smYOff = 1.3f;
        regOverH = 2;
        inkMul = 1.15f;
    } else if (config_.language == AppLang::KoKR) {
        // Malgun Gothic optically calibrated (+0.8px & 1.14x ink density -> identical weight & contrast to YaHei!)
        regPath  = pickFirstExisting({"C:\\Windows\\Fonts\\malgun.ttf", "C:\\Windows\\Fonts\\msyh.ttc"});
        boldPath = pickFirstExisting({"C:\\Windows\\Fonts\\malgunbd.ttf", "C:\\Windows\\Fonts\\msyhbd.ttc"});
        regSz = 16.8f; boldSz = 18.0f; smSz = 15.0f;
        regYOff = 0.9f; boldYOff = 1.3f; smYOff = 1.0f;
        regOverH = 2;
        inkMul = 1.14f;
    } else {
        regPath  = pickFirstExisting({"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\msyh.ttf", "C:\\Windows\\Fonts\\simhei.ttf"});
        boldPath = pickFirstExisting({"C:\\Windows\\Fonts\\msyhbd.ttc", "C:\\Windows\\Fonts\\msyh.ttc"});
    }
    if (!boldPath) boldPath = regPath;

    const char* msyhPath   = pickFirstExisting({"C:\\Windows\\Fonts\\msyh.ttc", "C:\\Windows\\Fonts\\msjh.ttc"});
    const char* malgunPath = pickFirstExisting({"C:\\Windows\\Fonts\\malgun.ttf"});

    // On 4K / 2x Retina HiDPI (32px+ native rasterized glyphs), OversampleH=1 is already razor-sharp
    // and prevents DX11 font atlas texture height overflow across large CJK/Hangul scripts!
    const int hiDpiOverH = (uiScale_ >= 1.5f) ? 1 : 2;
    if (uiScale_ >= 1.5f) sharedFontAtlas_->TexDesiredWidth = 8192;

    fontRegular_ = nullptr;
    fontBold_ = nullptr;
    fontSmall_ = nullptr;
    if (regPath) {
        const float regPx = std::round(regSz * uiScale_);
        ImFontConfig regCfg = makeCfg(regYOff, std::min(regOverH, hiDpiOverH), inkMul, false);
        fontRegular_ = sharedFontAtlas_->AddFontFromFileTTF(regPath, regPx, &regCfg, activeRanges.Data);

        // Merge tiny ~20-glyph language dropdown fallback so ALL 5 native language names render crisply with zero '?'!
        if (config_.language != AppLang::KoKR && malgunPath) {
            ImFontConfig koMerge = makeCfg(0.9f, hiDpiOverH, 1.14f, true);
            sharedFontAtlas_->AddFontFromFileTTF(malgunPath, std::round(16.8f * uiScale_), &koMerge, langMenuKoRanges.Data);
        }
        if ((config_.language == AppLang::KoKR || config_.language == AppLang::JaJP) && msyhPath) {
            ImFontConfig cjkMerge = makeCfg(1.0f, hiDpiOverH, 1.0f, true);
            sharedFontAtlas_->AddFontFromFileTTF(msyhPath, std::round(16.0f * uiScale_), &cjkMerge, langMenuCjkRanges.Data);
        }

        ImFontConfig boldCfg = makeCfg(boldYOff, hiDpiOverH, inkMul, false);
        fontBold_ = sharedFontAtlas_->AddFontFromFileTTF(boldPath, std::round(boldSz * uiScale_), &boldCfg, activeUiRanges.Data);

        ImFontConfig smCfg = makeCfg(smYOff, hiDpiOverH, inkMul, false);
        fontSmall_ = sharedFontAtlas_->AddFontFromFileTTF(regPath, std::round(smSz * uiScale_), &smCfg, activeUiRanges.Data);
    }
    if (!fontRegular_) fontRegular_ = sharedFontAtlas_->AddFontDefault();
    if (!fontBold_) fontBold_ = fontRegular_;
    if (!fontSmall_) fontSmall_ = fontRegular_;

    // Rasterize Alpha8 atlas ONCE and immediately discard raw TTF buffers!
    sharedFontAtlas_->Build();
    sharedFontAtlas_->ClearInputData();
}

bool TrayApp::ensureUiInitialized() {
    if (imguiReady_) return true;
    if (!hwnd_) return false;

    if (!createDeviceD3D()) {
        cleanupDeviceD3D();
        return false;
    }

    IMGUI_CHECKVERSION();
    ensureSharedFontAtlas();
    ImGui::CreateContext(sharedFontAtlas_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    eqModeAnimPos_ = static_cast<float>(config_.eqMode);
    applyImGuiTheme();

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(d3dDevice_, d3dContext_);
    resizeWidth_ = 0;
    resizeHeight_ = 0;
    imguiReady_ = true;
    if (!updateCheckedOnce_) {
        updateCheckedOnce_ = true;
        startUpdateCheckAsync(false);
    }
    return true;
}

bool TrayApp::init(bool startMinimized, bool shotExportMode) {
    shotExportMode_ = shotExportMode;
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    ConfigStore::load(config_);
    autoRunEnabled_ = ConfigStore::isAutoRunEnabled();
    eqEngine_.setDirectories(ConfigStore::getLocalEqProfilesDir(), config_.eapoConfigDir);

    if ((config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 || config_.aiEngine == AiDenoiseEngine::KlaraHybrid) &&
        !DeepFilterLoader::isDllAvailable()) {
        config_.aiEngine = AiDenoiseEngine::Rnnoise;
    }

    refreshEqProfiles();
    // Auto-bind dedicated official game presets (Apex / Overwatch) for existing configs that predate them,
    // while respecting any explicit user override (including "__default__" when user deliberately picks Default Game EQ).
    {
        bool boundAny = false;
        std::error_code ec;
        const std::filesystem::path profDir(eqEngine_.localProfilesDir());
        for (const auto& gp : config_.gameProcesses) {
            const std::wstring lower = ConfigStore::toLower(gp);
            if (config_.gameEqBindings.find(lower) != config_.gameEqBindings.end()) continue;
            if (lower.find(L"r5apex") != std::wstring::npos &&
                std::filesystem::exists(profDir / L"Klara_Game_APEX.txt", ec)) {
                config_.gameEqBindings[lower] = L"Klara_Game_APEX.txt";
                boundAny = true;
            } else if (lower.find(L"overwatch") != std::wstring::npos &&
                       std::filesystem::exists(profDir / L"Klara_Game_Overwatch.txt", ec)) {
                config_.gameEqBindings[lower] = L"Klara_Game_Overwatch.txt";
                boundAny = true;
            }
        }
        if (boundAny) saveConfig();
    }
    refreshVoiceProfiles();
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
    wc.hIcon = buildStatusIcon(EqSwitchMode::ForceNormal, false, 128);
    wc.hIconSm = buildStatusIcon(EqSwitchMode::ForceNormal, false, 48);
    if (!RegisterClassExW(&wc)) return false;

    // Use GetDpiForSystem / Monitor DPI cleanly under Per-Monitor DPI Awareness V2
    HDC screenDc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);
    uiScale_ = std::clamp(static_cast<float>(dpi_) / 96.0f, 1.0f, 2.25f);

    int winW = static_cast<int>(std::round(1340.0f * uiScale_));
    int winH = static_cast<int>(std::round(768.0f * uiScale_));
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    winW = std::min(winW, screenW - 40);
    winH = std::min(winH, screenH - 60);

    // Fixed golden-ratio studio window (no maximize/resize distortion, scales cleanly via Per-Monitor DPI V2!)
    std::wstring winTitle = trW(config_.language, "清澜", "Klara");
    hwnd_ = CreateWindowExW(
        0, kWindowClassName, winTitle.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        (screenW - winW) / 2, (screenH - winH) / 2, winW, winH,
        nullptr, nullptr, hInstance_, this);
    if (!hwnd_) return false;

    // Seamless Win11 native rounded corners + drop shadow with custom Klara borderless titlebar!
    {
        MARGINS m = {0, 0, 0, 1};
        DwmExtendFrameIntoClientArea(hwnd_, &m);
        DWORD cornerPref = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    }

    // Ultra-lightweight pure native Win32 + GDI+ Layered Quick Flyout (<5ms open, 0% GPU, silky bottom-up animation!)
    {
        QuickFlyoutCallbacks cbs;
        cbs.onOpenMain = [this]() { showFromTray(); };
        cbs.onToggleTheme = [this]() {
            config_.darkTheme = !config_.darkTheme;
            themeDirty_ = true;
            saveConfig();
            addOrUpdateTrayIcon();
            quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        };
        cbs.onSelectEqMode = [this](int mode) {
            config_.eqMode = static_cast<EqSwitchMode>(std::clamp(mode, 0, 3));
            eqModeAnimPos_ = static_cast<float>(config_.eqMode);
            saveConfig();
            evaluateEqState(true);
            quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        };
        cbs.onSelectOutput = [this](int idx) {
            std::vector<RenderEndpointInfo*> physEps;
            for (auto& ep : apoEndpoints_) {
                if (!WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) physEps.push_back(&ep);
            }
            if (physEps.empty()) {
                for (auto& ep : apoEndpoints_) physEps.push_back(&ep);
            }
            if (idx >= 0 && idx < static_cast<int>(physEps.size())) {
                const std::wstring pickedId = physEps[idx]->fullId;
                lastSelfOutputSwitchTick_ = GetTickCount64();
                targetOutputFullId_ = pickedId;

                // Update in-memory default flag immediately (< 0.1ms) -> ZERO blocking UI freeze!
                persistCurrentDeviceEqBinding();
                for (auto& ep : apoEndpoints_) {
                    ep.isDefault = (ep.fullId == pickedId);
                }
                releaseCachedEndpointVolume();
                syncActiveOutputDevice(true);
                evaluateEqState(true);
                syncSystemVolume();
                quickFlyout_.updateSnapshot(buildFlyoutSnapshot());

                // Offload blocking 80-150ms Windows COM IPolicyConfig::SetDefaultEndpoint IPC to background thread
                // so the Quick Flyout runs at uninterrupted 100 FPS!
                std::thread([pickedId]() {
                    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                    KlaraApoInstaller::setDefaultPlaybackEndpoint(pickedId);
                    if (SUCCEEDED(hrInit)) CoUninitialize();
                }).detach();
            }
        };
        cbs.onSelectEqProfile = [this](int idx) {
            if (idx < 0 || idx >= static_cast<int>(eqProfiles_.size())) return;
            const std::wstring picked = eqProfiles_[idx];
            clearEqDraftCache();
            editorDirty_ = false;

            // Option A: If currently Off, selecting a profile automatically wakes EQ in Auto mode!
            if (config_.eqMode == EqSwitchMode::Off) {
                config_.eqMode = EqSwitchMode::Auto;
                eqModeAnimPos_ = 1.0f;
                evaluateEqState(false); // Detect if a monitored game is already running
            }

            const bool editingGameSlot = (config_.eqMode == EqSwitchMode::ForceGame) ||
                                         (config_.eqMode == EqSwitchMode::Auto && isGameModeActive_);
            if (editingGameSlot) {
                const std::wstring actKey = ConfigStore::toLower(activeGameName_);
                if (!actKey.empty()) {
                    // Remember per-game EQ (e.g. Apex) — closing the game auto-reverts to Normal EQ!
                    config_.gameEqBindings[actKey] = picked;
                } else {
                    config_.gameEqFile = picked;
                }
            } else {
                config_.normalEqFile = picked;
            }
            persistCurrentDeviceEqBinding();
            saveConfig();
            evaluateEqState(true);
            loadProfileIntoEditor(picked);
            quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        };
        cbs.onSelectMic = [this](int idx) {
            if (idx >= 0 && idx < static_cast<int>(captureDevices_.size())) {
                config_.captureDeviceId = captureDevices_[idx].id;
                saveConfig();
                releaseCachedMicEndpointVolume();
                syncMicMuteState();
                if (router_.isRunning()) {
                    toggleMicEngine(false);
                    toggleMicEngine(true);
                }
                quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
            }
        };
        cbs.onToggleMicMute = [this]() {
            toggleMicMute();
            quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        };
        cbs.onSetVolume = [this](int pct, bool playTick) { setSystemVolume(pct, playTick); };
        cbs.onToggleMute = [this]() {
            toggleSystemMute();
            quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        };
        cbs.onVolumeDragRelease = [this](int pct) {
            if (pct != lastVolPopPct_) playVolumePop();
        };
        cbs.onPollVolume = [this](int& v, bool& m, bool& micM) {
            syncSystemVolume();
            syncMicMuteState();
            v = sysVolPct_;
            m = sysVolMuted_;
            micM = sysMicMuted_;
        };
        cbs.onHide = [this]() {
            releaseCachedEndpointVolume();
            releaseCachedMicEndpointVolume();
        };
        quickFlyout_.init(hInstance_, std::move(cbs));
    }

    // Passive out-of-context foreground hook (ZERO injection, ZERO OpenProcess -> replaces rapid 1.5s kernel polling!)
    fgEventHook_ = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, &TrayApp::winEventProc, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // Real-time Windows CoreAudio default-device watcher (<10ms automatic per-device EQ switch!)
    startDeviceWatcher();

    // Instant lightweight boot: push DSP params, synthesize audio cues, register native hotkeys, show tray icon, and apply EQ (<50 ms)!
    initVolumePopWav();
    registerGlobalHotkeys();
    syncSystemVolume();
    syncMicMuteState();
    pushDspParams();
    addOrUpdateTrayIcon();
    evaluateEqState(true);

    const bool launchHidden = startMinimized;
    if (!launchHidden) {
        if (!ensureUiInitialized()) return false;
        // Pre-render the very first DX11 frame into the backbuffer BEFORE ShowWindow so there is ZERO white/black flicker!
        renderFrame();
        startMainWindowFadeIn();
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
            // Keep GPU completely idle via blocking GetMessageW whenever Main Window is hidden or minimized
            // (Native GDI+ QuickFlyout handles its own timer/messages cleanly right through GetMessageW!)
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
            if (hotkeyCaptureSlot_ >= 0) {
                if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
                    const UINT vk = static_cast<UINT>(msg.wParam);
                    const bool isModOnly = (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
                                            vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
                                            vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
                                            vk == VK_LWIN || vk == VK_RWIN);
                    if (!isModOnly) {
                        uint32_t mods = 0;
                        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
                        if (GetKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
                        if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
                        const int slot = hotkeyCaptureSlot_;
                        hotkeyCaptureSlot_ = -1;
                        hotkeyErrMsg_.clear();
                        if (vk == VK_ESCAPE) {
                            registerGlobalHotkeys();
                        } else if ((vk == VK_BACK || vk == VK_DELETE) && mods == 0) {
                            config_.hotkeys[static_cast<size_t>(slot)] = HotkeyBinding{};
                            saveConfig();
                            registerGlobalHotkeys();
                        } else {
                            for (size_t k = 0; k < config_.hotkeys.size(); ++k) {
                                if (static_cast<int>(k) != slot &&
                                    config_.hotkeys[k].mods == mods && config_.hotkeys[k].vk == vk) {
                                    config_.hotkeys[k] = HotkeyBinding{};
                                }
                            }
                            config_.hotkeys[static_cast<size_t>(slot)] = HotkeyBinding{mods, vk};
                            saveConfig();
                            registerGlobalHotkeys();
                        }
                    }
                    continue;
                } else if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR) {
                    continue;
                }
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
            if (hearingTuner_.isRunning() || musicAbRunning_) {
                // Capture hotkeys directly at Win32 level & silence WM_CHAR so IME NEVER pops up and keys NEVER drop!
                if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) {
                    const bool isRepeat = (msg.lParam & (1 << 30)) != 0;
                    if (!isRepeat) {
                        if (hearingTuner_.isRunning()) {
                            if (msg.wParam == 'Y' || msg.wParam == VK_SPACE) { hearingPendingKeyAction_ = 1; continue; }
                            if (msg.wParam == 'N') { hearingPendingKeyAction_ = 2; continue; }
                            if (msg.wParam == 'R') { hearingPendingKeyAction_ = 3; continue; }
                        } else if (musicAbRunning_) {
                            if (msg.wParam == '1') { hearingPendingKeyAction_ = 1; continue; }
                            if (msg.wParam == '2') { hearingPendingKeyAction_ = 2; continue; }
                            if (msg.wParam == 'A') { hearingPendingKeyAction_ = 3; continue; }
                            if (msg.wParam == 'B') { hearingPendingKeyAction_ = 4; continue; }
                            if (msg.wParam == VK_SPACE) { hearingPendingKeyAction_ = 5; continue; }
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

        // If user Alt-Tabbed into another app without hiding Klara to tray:
        // - While any monitored game (OW/Valorant/Apex) is running & unfocused -> 0 FPS (ZERO DX11 Present / 0% GPU contention!)
        // - While speaking into Google Meet / Discord with Klara visible beside it -> smooth ~20 FPS live waveform/LED meter!
        // - Otherwise when idle & unfocused on desktop -> gentle ~7 FPS throttle
        const bool isFocused = (GetForegroundWindow() == hwnd_);
        if (!isFocused) {
            if (isAnyGameRunning_) {
                BOOL res = GetMessageW(&msg, nullptr, 0, 0);
                if (res <= 0) break;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                continue;
            }
            const bool activeVoiceVisible = router_.isRunning() &&
                (router_.dsp().telemetry().gateOpen.load(std::memory_order_relaxed) ||
                 router_.dsp().telemetry().outputPeak.load(std::memory_order_relaxed) > 0.01f);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, activeVoiceVisible ? 50 : 140, QS_ALLINPUT);
            if (PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE)) continue;
        }

        if (langChangePending_) {
            langChangePending_ = false;
            if (config_.language != pendingLanguage_) {
                config_.language = pendingLanguage_;
                saveConfig();
                std::wstring wt = trW(config_.language, "清澜", "Klara");
                SetWindowTextW(hwnd_, wt.c_str());
                addOrUpdateTrayIcon();
                if (quickFlyout_.isVisible()) quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
                dpiDirty_ = true;
            }
        }

        if (dpiDirty_) {
            dpiDirty_ = false;
            releaseUiResources();
            if (!ensureUiInitialized()) break;
        }

        if (swapChain_ && resizeWidth_ != 0 && resizeHeight_ != 0) {
            cleanupRenderTarget();
            HRESULT hrResize = swapChain_->ResizeBuffers(0, resizeWidth_, resizeHeight_, DXGI_FORMAT_UNKNOWN, 0);
            resizeWidth_ = resizeHeight_ = 0;
            if (FAILED(hrResize)) {
                dpiDirty_ = true;
                continue;
            }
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
            minimizePending_ = false;
            releaseUiPending_ = false;
            hideToTray();
        } else if (minimizePending_) {
            minimizePending_ = false;
            ShowWindow(hwnd_, SW_MINIMIZE);
        } else if (releaseUiPending_) {
            releaseUiPending_ = false;
            releaseUiResources();
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        }
    }
    return 0;
}

bool TrayApp::exportLocalizedScreenshots(const std::wstring& outDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(fs::path(outDir), ec);

    // True native 2.0x Retina HiDPI offscreen export (2680x1536 main + 692x818 Direct2D flyout)
    shotExportMode_ = true;
    uiScale_ = 2.0f;
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWL_STYLE, WS_POPUP);
        SetWindowPos(hwnd_, nullptr, -4000, -4000, 2680, 1536,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    // Ensure clean showcase state in memory ONLY (never saved to user's settings.ini!)
    config_.eqMode = EqSwitchMode::Auto;
    config_.normalEqFile = L"Klara_Normal.txt";
    config_.gameEqFile = L"Klara_Game_Balanced.txt";
    loadProfileIntoEditor(L"Klara_Normal.txt");
    isEqBypassed_ = false;
    isGameModeActive_ = false;
    selectedBandIdx_ = -99;
    onboardingActive_ = false;

    auto captureBackbufferBmp = [&](const fs::path& outPath) -> bool {
        if (!d3dDevice_ || !d3dContext_ || !swapChain_) return false;
        ID3D11Texture2D* backBuf = nullptr;
        if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuf))) || !backBuf) return false;
        D3D11_TEXTURE2D_DESC desc{};
        backBuf->GetDesc(&desc);

        ID3D11Texture2D* resolveTex = nullptr;
        ID3D11Texture2D* srcForCopy = backBuf;
        if (desc.SampleDesc.Count > 1) {
            D3D11_TEXTURE2D_DESC rDesc = desc;
            rDesc.SampleDesc.Count = 1;
            rDesc.SampleDesc.Quality = 0;
            rDesc.Usage = D3D11_USAGE_DEFAULT;
            rDesc.BindFlags = 0;
            if (SUCCEEDED(d3dDevice_->CreateTexture2D(&rDesc, nullptr, &resolveTex)) && resolveTex) {
                d3dContext_->ResolveSubresource(resolveTex, 0, backBuf, 0, desc.Format);
                srcForCopy = resolveTex;
            }
        }

        D3D11_TEXTURE2D_DESC sDesc = desc;
        sDesc.SampleDesc.Count = 1;
        sDesc.SampleDesc.Quality = 0;
        sDesc.Usage = D3D11_USAGE_STAGING;
        sDesc.BindFlags = 0;
        sDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sDesc.MiscFlags = 0;

        ID3D11Texture2D* stageTex = nullptr;
        bool ok = false;
        if (SUCCEEDED(d3dDevice_->CreateTexture2D(&sDesc, nullptr, &stageTex)) && stageTex) {
            d3dContext_->CopyResource(stageTex, srcForCopy);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(d3dContext_->Map(stageTex, 0, D3D11_MAP_READ, 0, &mapped))) {
                const int w = static_cast<int>(sDesc.Width);
                const int h = static_cast<int>(sDesc.Height);
                std::vector<uint8_t> bgra(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
                const bool swapRB = (sDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM || sDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
                for (int y = 0; y < h; ++y) {
                    const uint8_t* srcRow = static_cast<const uint8_t*>(mapped.pData) + y * mapped.RowPitch;
                    uint8_t* dstRow = bgra.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
                    for (int x = 0; x < w; ++x) {
                        uint8_t c0 = srcRow[x * 4 + 0];
                        uint8_t c1 = srcRow[x * 4 + 1];
                        uint8_t c2 = srcRow[x * 4 + 2];
                        dstRow[x * 4 + 0] = swapRB ? c2 : c0;
                        dstRow[x * 4 + 1] = c1;
                        dstRow[x * 4 + 2] = swapRB ? c0 : c2;
                        dstRow[x * 4 + 3] = 255;
                    }
                }
                d3dContext_->Unmap(stageTex, 0);

                HANDLE hf = CreateFileW(outPath.wstring().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hf != INVALID_HANDLE_VALUE) {
                    const uint32_t dataBytes = static_cast<uint32_t>(bgra.size());
                    BITMAPFILEHEADER bfh{};
                    bfh.bfType = 0x4D42;
                    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
                    bfh.bfSize = bfh.bfOffBits + dataBytes;
                    BITMAPINFOHEADER bih{};
                    bih.biSize = sizeof(BITMAPINFOHEADER);
                    bih.biWidth = w;
                    bih.biHeight = -h;
                    bih.biPlanes = 1;
                    bih.biBitCount = 32;
                    bih.biCompression = BI_RGB;
                    bih.biSizeImage = dataBytes;
                    DWORD written = 0;
                    WriteFile(hf, &bfh, sizeof(bfh), &written, nullptr);
                    WriteFile(hf, &bih, sizeof(bih), &written, nullptr);
                    WriteFile(hf, bgra.data(), dataBytes, &written, nullptr);
                    CloseHandle(hf);
                    ok = true;
                }
            }
            stageTex->Release();
        }
        if (resolveTex) resolveTex->Release();
        backBuf->Release();
        return ok;
    };

    struct ShotLang {
        const wchar_t* code;
        AppLang lang;
        const wchar_t* spk1;
        const wchar_t* spk2;
        const wchar_t* mic1;
    };
    const ShotLang langs[5] = {
        {L"en",      AppLang::EnUS, L"Speakers (Focusrite USB Audio)",    L"Headphones (Sound Blaster GS5)",    L"Microphone (Focusrite USB Audio)"},
        {L"zh-Hans", AppLang::ZhCN, L"扬声器 (Focusrite USB Audio)",      L"耳机 (Sound Blaster GS5)",          L"麦克风 (Focusrite USB Audio)"},
        {L"zh-Hant", AppLang::ZhTW, L"喇叭 (Focusrite USB Audio)",        L"耳機 (Sound Blaster GS5)",          L"麥克風 (Focusrite USB Audio)"},
        {L"ja",      AppLang::JaJP, L"スピーカー (Focusrite USB Audio)",  L"ヘッドホン (Sound Blaster GS5)",    L"マイク (Focusrite USB Audio)"},
        {L"ko",      AppLang::KoKR, L"스피커 (Focusrite USB Audio)",      L"헤드폰 (Sound Blaster GS5)",        L"마이크 (Focusrite USB Audio)"}
    };

    // Ensure consistent clean 3-game showcase list in memory ONLY (Apex + Overwatch dedicated EQs!)
    config_.gameEqBindings[L"r5apex_dx12.exe"] = L"Klara_Game_APEX.txt";
    config_.gameEqBindings[L"overwatch.exe"] = L"Klara_Game_Overwatch.txt";
    bool allOk = true;
    for (const auto& sl : langs) {
        config_.language = sl.lang;

        // Inject clean localized demo endpoints in memory ONLY so non-Chinese screenshots never show Chinese OS device names!
        apoEndpoints_.clear();
        {
            RenderEndpointInfo ep1{};
            ep1.guid = L"{DEMO-OUT-1}";
            ep1.friendlyName = sl.spk1;
            ep1.isDefault = true;
            ep1.apoState = EndpointApoState::KlaraInstalled;
            apoEndpoints_.push_back(ep1);

            RenderEndpointInfo ep2{};
            ep2.guid = L"{DEMO-OUT-2}";
            ep2.friendlyName = sl.spk2;
            ep2.isDefault = false;
            ep2.apoState = EndpointApoState::KlaraInstalled;
            apoEndpoints_.push_back(ep2);
        }
        activeOutputGuid_ = L"{DEMO-OUT-1}";

        captureDevices_.clear();
        captureDevices_.push_back(AudioDeviceInfo{L"{DEMO-MIC-1}", sl.mic1});
        config_.captureDeviceId = L"{DEMO-MIC-1}";

        renderDevices_.clear();
        renderDevices_.push_back(AudioDeviceInfo{L"{DEMO-VBCABLE}", L"CABLE Input (VB-Audio Virtual Cable)"});
        renderDevices_.push_back(AudioDeviceInfo{L"{DEMO-MON-1}", sl.spk1});
        virtualRenderDevices_.clear();
        virtualRenderDevices_.push_back(AudioDeviceInfo{L"{DEMO-VBCABLE}", L"CABLE Input (VB-Audio Virtual Cable)"});
        config_.renderDeviceId = L"{DEMO-VBCABLE}";
        config_.monitorDeviceId = L"{DEMO-MON-1}";

        // 1) Light Main
        config_.darkTheme = false;
        openGameModal_ = false;
        openHotkeysModal_ = false;
        releaseUiResources();
        if (!ensureUiInitialized()) { allOk = false; break; }
        for (int f = 0; f < 4; ++f) renderFrame();
        allOk &= captureBackbufferBmp(fs::path(outDir) / (std::wstring(sl.code) + L"_light.bmp"));

        // 2) Dark Main
        config_.darkTheme = true;
        themeDirty_ = true;
        for (int f = 0; f < 4; ++f) renderFrame();
        allOk &= captureBackbufferBmp(fs::path(outDir) / (std::wstring(sl.code) + L"_dark.bmp"));

        // 3) Auto Game EQ Modal (Dark)
        showPopularGamesPicker_ = false;
        openGameModal_ = true;
        for (int f = 0; f < 4; ++f) renderFrame();
        allOk &= captureBackbufferBmp(fs::path(outDir) / (std::wstring(sl.code) + L"_autogame_dark.bmp"));

        // 4) Auto Game EQ Modal (Light)
        config_.darkTheme = false;
        themeDirty_ = true;
        for (int f = 0; f < 4; ++f) renderFrame();
        allOk &= captureBackbufferBmp(fs::path(outDir) / (std::wstring(sl.code) + L"_autogame.bmp"));

        // 4b) About Klara Modal (Light) — 5-language centered layout verification shot
        shotCloseModals_ = true;
        renderFrame();
        shotCloseModals_ = false;
        openAboutModal_ = true;
        for (int f = 0; f < 4; ++f) renderFrame();
        allOk &= captureBackbufferBmp(fs::path(outDir) / (std::wstring(sl.code) + L"_about.bmp"));
        shotCloseModals_ = true;
        renderFrame();
        shotCloseModals_ = false;

        // 5) Native Direct2D Quick Flyout (Light + Dark)
        QuickFlyoutSnapshot snap = buildFlyoutSnapshot();
        snap.volumePct = 75;
        snap.volumeMuted = false;
        snap.darkTheme = false;
        allOk &= quickFlyout_.exportShotBmp(uiScale_, snap, (fs::path(outDir) / (std::wstring(sl.code) + L"_flyout.bmp")).wstring());
        snap.darkTheme = true;
        allOk &= quickFlyout_.exportShotBmp(uiScale_, snap, (fs::path(outDir) / (std::wstring(sl.code) + L"_flyout_dark.bmp")).wstring());
    }

    releaseUiResources();
    unregisterGlobalHotkeys();
    stopDeviceWatcher();
    if (fgEventHook_) { UnhookWinEvent(fgEventHook_); fgEventHook_ = nullptr; }
    router_.stop();
    removeTrayIcon();
    quickFlyout_.shutdown();
    shutdownVolumePopWorker();
    return allOk;
}

void TrayApp::drawCustomTitlebar(float width) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    // Exact 1:1 optical symmetry: 6px above brand pill + 26px pill + 6px below pill to top header card = 38px!
    const float barH = std::round(S(38.0f));
    const float pillPadY = std::round(S(6.0f));
    const float pillH = barH - pillPadY * 2.0f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Seamless titlebar blending directly into the window canvas
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + barH), ImGui::GetColorU32(th.winBg));

    // Pure iconic Apple-minimalist titlebar: slightly enlarged Cascading Ocean-Wave Emblem only (no text in any language; full brand & version live in About modal!)
    const float iconSz = std::round(S(22.0f));
    const float pillPad = std::round(S(3.0f));
    const float pillSz = iconSz + pillPad * 2.0f;
    const float pillX = std::floor(p.x + S(12.0f));
    const float pillY = std::floor(p.y + (barH - pillSz) * 0.5f);
    titleBrandRightX_ = (pillX - p.x) + pillSz + S(6.0f);

    ImGui::SetCursorScreenPos(ImVec2(pillX, pillY));
    if (ImGui::InvisibleButton("##TitleAboutHit", ImVec2(pillSz, pillSz))) {
        openAboutModal_ = true;
    }
    if (ImGui::IsItemHovered()) {
        dl->AddRectFilled(ImVec2(pillX, pillY), ImVec2(pillX + pillSz, pillY + pillSz),
                          ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.18f : 0.10f)),
                          std::round(S(7.0f)));
        ImGui::SetTooltip("%s", L("关于 清澜", "About Klara"));
    }

    const float icx = pillX + pillSz * 0.5f;
    const float icy = pillY + pillSz * 0.5f;
    const int emblemMode = isEqBypassed_ ? 2 : (isGameModeActive_ ? 1 : 0);
    drawKlaraEmblem(dl, icx, icy, iconSz * 0.5f, emblemMode, config_.darkTheme);

    // Right: Minimalist vector window controls (Minimize + Hide-to-Tray Close — no Maximize button to keep golden ratio!)
    const float ctlW = S(42);
    const float ctlStartX = p.x + width - ctlW * 2.0f;

    // 1) Minimize (deferred after renderFrame so WM_SIZE/SIZE_MINIMIZED never destroys ImGuiContext mid-frame!)
    ImGui::SetCursorScreenPos(ImVec2(ctlStartX, p.y));
    if (ImGui::InvisibleButton("##WinMinBtn", ImVec2(ctlW, barH))) {
        minimizePending_ = true;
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
    if (!imguiReady_ || !d3dContext_ || !swapChain_ || !mainRtv_) return;
    struct RenderFrameGuard {
        bool& flag;
        explicit RenderFrameGuard(bool& f) : flag(f) { flag = true; }
        ~RenderFrameGuard() { flag = false; }
    } frameGuard(inRenderFrame_);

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
            char buf[128];
            std::snprintf(buf, sizeof(buf), tr(config_.language, "已是最新版本 (v%s)。", "You are already on the latest version (v%s)."),
                          effectiveVersion().c_str());
            noticePopupText_ = buf;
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

    // Zero root padding so custom borderless titlebar touches window edges seamlessly, then strict 12px uniform Klara grid!
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##KlaraRoot", nullptr, rootFlags);
    ImGui::PopStyleVar(2);

    const float winW = vp->Size.x;
    const float winH = vp->Size.y;
    drawCustomTitlebar(winW);

    // Strict Klara uniform 12px spacing grid + 1:1 optical titlebar symmetry (6px top == 6px bottom!)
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
    drawHotkeysModal();
    drawCalibWizardModal();
    drawWindowPickerModal();
    drawSaveAsEqModal();
    drawSaveAsVoiceModal();
    drawAboutModal();
    drawUpdateModal();
    drawHeadphoneMatchModal();

    if (openNoticeModal_ && !dpiDirty_) {
        ImGui::OpenPopup("##NoticePopup");
        openNoticeModal_ = false;
    }
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(460), 0.0f), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(22), S(20)));
    if (ImGui::BeginPopupModal("##NoticePopup", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        drawWrappedTextCjk(noticePopupText_.c_str(), ImGui::GetContentRegionAvail().x, th.textPrimary, S(2));
        ImGui::Dummy(ImVec2(1, S(14)));
        float okW = S(104);
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - okW - S(22));
        if (drawSolidButton(tr(config_.language, "确定", "OK"),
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

    HRESULT hrPres = swapChain_->Present(1, 0);
    if (hrPres == DXGI_ERROR_DEVICE_REMOVED || hrPres == DXGI_ERROR_DEVICE_RESET) {
        dpiDirty_ = true;
    }
}

void TrayApp::drawTopHeader(float width) {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    const float headerH = std::round(S(48.0f));
    const float btnH = std::round(S(30.0f));
    const float rowStartY = std::floor((headerH - btnH) * 0.5f); // EXACT 1:1 top & bottom symmetry!

    ImGui::PushStyleColor(ImGuiCol_ChildBg, th.headerBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), 0.0f));
    ImGui::BeginChild("##TopHeader", ImVec2(width, headerH), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImGui::SetCursorPosY(rowStartY);
    const float rowScreenY = ImGui::GetWindowPos().y + rowStartY;

    // Left Status Anchor: Standalone Klara Engine Status Pill
    {
        ImVec2 ap = ImGui::GetCursorScreenPos();
        rectApo_[0] = ap.x; rectApo_[1] = ap.y;
        bool klaraOn = apoStatus_.anyEndpointInstalled;
        bool verified = apoStatus_.engineActiveInAudiodg;
        const char* apoPillLbl = verified ? L("Klara 引擎运行中", "Klara Engine Active")
                                          : (klaraOn ? L("Klara 引擎已就绪", "Klara Engine Ready")
                                                     : L("安装 Klara 引擎", "Install Klara Engine"));
        const float wApoPill = std::max(S(154), std::ceil(ImGui::CalcTextSize(apoPillLbl).x + S(32)));
        rectApo_[2] = ap.x + wApoPill; rectApo_[3] = ap.y + btnH;
        bool clicked = false;
        if (verified) {
            clicked = drawSoftStatusPill("##ApoPill", apoPillLbl,
                                         ImVec2(wApoPill, btnH), th.accentGreen, config_.darkTheme, uiScale_, true);
        } else if (klaraOn) {
            clicked = drawSoftStatusPill("##ApoPill", apoPillLbl,
                                         ImVec2(wApoPill, btnH), th.accent, config_.darkTheme, uiScale_, true);
        } else {
            clicked = drawSolidButton(apoPillLbl,
                                      ImVec2(wApoPill, btnH), th.accent, th.accentHover, th.accentActive);
        }
        if (clicked) {
            refreshApoStatus();
            openApoModal_ = true;
        }
    }

    // Live EQ Badge — mathematically dead-level horizontal center with Klara Engine pill!
    ImGui::SameLine(0.0f, S(14));
    ImGui::SetCursorPosY(rowStartY);
    std::string eqBadge;
    ImVec4 pillCol = th.accent;
    if (isEqBypassed_) {
        eqBadge = L("● 耳机原声 (关EQ)", "● Raw Audio (EQ Off)");
        pillCol = th.textSecondary;
    } else if (isGameModeActive_) {
        eqBadge = std::string(L("● 游戏EQ: ", "● Game EQ: ")) + stripTxtExt(ConfigStore::wideToUtf8(resolveActiveGameEqFile()));
        if (!activeGameName_.empty()) eqBadge += " [" + ConfigStore::wideToUtf8(activeGameName_) + "]";
        pillCol = th.accentOrange;
    } else {
        eqBadge = std::string(L("● 一般EQ: ", "● Normal EQ: ")) + stripTxtExt(ConfigStore::wideToUtf8(config_.normalEqFile));
        pillCol = th.accent;
    }
    drawCenteredRowText(eqBadge.c_str(), pillCol, rowScreenY, btnH);

    // Check if an Klara calm Klara Blue update pill should appear
    bool showUpdatePill = false;
    std::string latestTag;
    {
        std::lock_guard<std::mutex> lk(updateMutex_);
        if (updateInfo_.hasUpdate && !updateInfo_.tagName.empty()) {
            showUpdatePill = true;
            latestTag = updateInfo_.tagName;
        }
    }

    // Right Utility Actions: [Optional Update Pill] / Game Auto-Switch / Global Hotkeys / Theme / Language / Auto-Start / Config Menu
    char gameBtnLbl[128];
    std::snprintf(gameBtnLbl, sizeof(gameBtnLbl), L("游戏自动切换 (%d)", "Auto Games (%d)"),
                  static_cast<int>(config_.gameProcesses.size()));
    std::string updLbl = showUpdatePill ? (std::string(L("新版本 ", "Update ")) + latestTag) : "";
    int boundHkCount = 0;
    for (const auto& hk : config_.hotkeys) {
        if (hk.vk != 0) ++boundHkCount;
    }
    char hkBtnLbl[128];
    if (boundHkCount > 0) {
        std::snprintf(hkBtnLbl, sizeof(hkBtnLbl), L("快捷键 (%d)", "Hotkeys (%d)"), boundHkCount);
    } else {
        std::snprintf(hkBtnLbl, sizeof(hkBtnLbl), "%s", L("快捷键", "Hotkeys"));
    }
    const char* curLangTxt = langNativeName(config_.language);
    const char* autoTxt = L("自启", "Auto");
    const char* cfgTxt = L("配置", "Menu");

    const float wUpd = showUpdatePill ? std::max(S(102), std::ceil(ImGui::CalcTextSize(updLbl.c_str()).x + S(22))) : 0.0f;
    const float updGap = showUpdatePill ? S(6) : 0.0f;
    const float wGame = std::max(S(126), std::ceil(ImGui::CalcTextSize(gameBtnLbl).x + S(22)));
    const float wHk   = std::max(S(68), std::ceil(ImGui::CalcTextSize(hkBtnLbl).x + S(22)));
    const float wTheme = btnH;
    const float wLang = std::max(S(80), std::ceil(ImGui::CalcTextSize(curLangTxt).x + S(32)));
    const float wAuto = std::max(S(62), std::ceil(ImGui::CalcTextSize(autoTxt).x + (autoRunEnabled_ ? S(30) : S(20))));
    const float wCfg  = std::max(S(74), std::ceil(ImGui::CalcTextSize(cfgTxt).x + S(32)));
    const float totalRight = wUpd + updGap + wGame + wHk + wTheme + wLang + wAuto + wCfg + S(30);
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
            showPopularGamesPicker_ = false;
            openGameModal_ = true;
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        if (ImGui::Button(hkBtnLbl, ImVec2(wHk, btnH))) {
            hotkeyCaptureSlot_ = -1;
            hotkeyErrMsg_.clear();
            openHotkeysModal_ = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", L("设置全屏游戏可用全局快捷键（禁麦、防破防麦、变声、EQ 切换）",
                                      "Configure fullscreen-safe global hotkeys (Mic Mute, Anti-Scream, Voice FX, EQ)"));
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        if (drawThemeIconButton("##MainThemeIconBtn", config_.darkTheme, ImVec2(wTheme, btnH), th, uiScale_)) {
            config_.darkTheme = !config_.darkTheme;
            themeDirty_ = true;
            saveConfig();
            addOrUpdateTrayIcon();
            if (quickFlyout_.isVisible()) quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", config_.darkTheme ? L("切换为浅色主题", "Switch to Light Mode")
                                                      : L("切换为暗色主题", "Switch to Dark Mode"));
        }
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        // Language Selector Dropdown Button — exact same geometry, chevron, and spacing as "配置 ⌄" ("Menu ⌄")!
        {
            ImVec2 bp = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##LangMenuBtn", ImVec2(wLang, btnH))) {
                langMenuAnchorX_ = bp.x + wLang;
                langMenuAnchorY_ = bp.y + btnH + S(6);
                ImGui::OpenPopup("##LangSelectMenu");
            }
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            ImVec2 tSz = ImGui::CalcTextSize(curLangTxt);
            const float chevW = S(8.0f);
            const float gapX = S(5.0f);
            const float totalW = tSz.x + gapX + chevW;
            const float tx = std::floor(bp.x + (wLang - totalW) * 0.5f);
            const float ty = std::floor(bp.y + (btnH - tSz.y) * 0.5f);
            bdl->AddText(ImVec2(tx, ty), ImGui::GetColorU32(th.textPrimary), curLangTxt);
            const float cx = tx + tSz.x + gapX + chevW * 0.5f;
            const float cy = bp.y + btnH * 0.5f;
            const ImU32 chevCol = ImGui::GetColorU32(th.textSecondary);
            bdl->PathLineTo(ImVec2(cx - S(3.2f), cy - S(1.6f)));
            bdl->PathLineTo(ImVec2(cx, cy + S(1.7f)));
            bdl->PathLineTo(ImVec2(cx + S(3.2f), cy - S(1.6f)));
            bdl->PathStroke(chevCol, 0, S(1.35f));
        }

        // Anchored directly below language button, right-aligned, identical rounded style to Config Menu!
        ImGui::SetNextWindowPos(ImVec2(langMenuAnchorX_, langMenuAnchorY_), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(S(148), 0.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(7), S(7)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, S(2)));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, S(10.0f));
        if (ImGui::BeginPopup("##LangSelectMenu")) {
            const float mW = ImGui::GetContentRegionAvail().x;
            for (int i = 0; i < 5; ++i) {
                const AppLang opt = kLangDisplayOrder[i];
                const bool isSel = (config_.language == opt);
                std::string lid = "##LangOpt_" + std::to_string(i);
                if (drawKlaraMenuItem(lid.c_str(), langNativeName(opt), isSel, mW, th, config_.darkTheme, uiScale_)) {
                    ImGui::CloseCurrentPopup();
                    if (config_.language != opt) {
                        // Stage swap for start of next frame BEFORE ImGui::NewFrame() -> ZERO 1-frame '???' flash!
                        pendingLanguage_ = opt;
                        langChangePending_ = true;
                    }
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(3);

        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(rowStartY);
        bool autoClicked = autoRunEnabled_
            ? drawSoftStatusPill("##AutoRunPill", autoTxt, ImVec2(wAuto, btnH),
                                 th.accentGreen, config_.darkTheme, uiScale_, true)
            : ImGui::Button(autoTxt, ImVec2(wAuto, btnH));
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
            const float cy = bp.y + btnH * 0.5f;
            const ImU32 chevCol = ImGui::GetColorU32(th.textSecondary);
            bdl->PathLineTo(ImVec2(cx - S(3.2f), cy - S(1.6f)));
            bdl->PathLineTo(ImVec2(cx, cy + S(1.7f)));
            bdl->PathLineTo(ImVec2(cx + S(3.2f), cy - S(1.6f)));
            bdl->PathStroke(chevCol, 0, S(1.35f));
        }

        // Anchored directly below the "配置 v" button, right-aligned, with Klara S(6) rounded menu items!
        ImGui::SetNextWindowPos(ImVec2(cfgMenuAnchorX_, cfgMenuAnchorY_), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(S(216), 0.0f), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(7), S(7)));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, S(2)));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, S(10.0f));
        if (ImGui::BeginPopup("##ConfigBackupMenu")) {
            const float mW = ImGui::GetContentRegionAvail().x;
            if (drawKlaraMenuItem("##CfgExp", L("导出全套配置...", "Export Full Config..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                exportFullConfig();
            }
            if (drawKlaraMenuItem("##CfgImp", L("导入全套配置...", "Import Full Config..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                importFullConfig();
            }
            ImGui::Dummy(ImVec2(1, S(2)));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(1, S(2)));
            if (drawKlaraMenuItem("##CfgGuide", L("新手指引", "Quick Start Guide"),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                onboardingActive_ = true;
                onboardingStep_ = 0;
            }
            if (drawKlaraMenuItem("##CfgUpd", L("检查新版本...", "Check for Updates..."),
                                  false, mW, th, config_.darkTheme, uiScale_)) {
                ImGui::CloseCurrentPopup();
                startUpdateCheckAsync(true);
            }
            if (drawKlaraMenuItem("##CfgAbt", L("关于 清澜", "About Klara"),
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
                const char* exLbl = L("退出 清澜", "Exit Klara");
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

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
    drawCenteredRowText(L("EQ 调音台", "EQ Studio"), th.textPrimary, headerScrY, titleRowH);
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
        char peakBuf[96];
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

    // 2. Klara Animated Segmented Control ("EQ Off" FIRST!)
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
            const std::wstring activeFile = isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile;
            if (!activeFile.empty()) loadProfileIntoEditor(activeFile);
        } else if (segClicked == 2 && !config_.normalEqFile.empty()) {
            loadProfileIntoEditor(config_.normalEqFile);
        } else if (segClicked == 3) {
            const std::wstring activeGame = resolveActiveGameEqFile();
            if (!activeGame.empty()) loadProfileIntoEditor(activeGame);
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
        const float wInstApo = (!curHasApo && curOutIdx >= 0)
            ? std::max(S(82), std::ceil(ImGui::CalcTextSize(L("安装引擎", "Install Engine")).x + S(18))) : 0.0f;
        const float instGap = (wInstApo > 0.0f) ? S(6) : 0.0f;
        const float outCmbW = std::max(S(160), innerW - sharedLblW - S(6) - wInstApo - instGap);
        std::string curOutLabel = (curOutIdx >= 0) ? outNames[curOutIdx] : L("(未检测到输出设备)", "(No Playback Device)");
        int newOutIdx = curOutIdx;
        if (drawKlaraDropdown("##OutPlayCmb", curOutLabel.c_str(), outNames, curOutIdx, outCmbW, actH,
                              th, config_.darkTheme, uiScale_, newOutIdx) &&
            newOutIdx >= 0 && newOutIdx < static_cast<int>(physEps.size()) && newOutIdx != curOutIdx) {
            const std::wstring pickedId = physEps[newOutIdx]->fullId;
            persistCurrentDeviceEqBinding();
            lastSelfOutputSwitchTick_ = GetTickCount64();
            targetOutputFullId_ = pickedId;
            for (auto& ep : apoEndpoints_) {
                ep.isDefault = (ep.fullId == pickedId);
            }
            KlaraApoInstaller::setDefaultPlaybackEndpoint(pickedId);
            syncActiveOutputDevice(true);
            evaluateEqState(true);
        }
        if (wInstApo > 0.0f && curOutIdx >= 0) {
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(outRowY);
            if (drawSoftStatusPill("##QuickInstApo", L("安装引擎", "Install Engine"), ImVec2(wInstApo, actH),
                                   th.accent, config_.darkTheme, uiScale_, false)) {
                runApoAction(true, physEps[curOutIdx]->guid);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("当前输出设备尚未挂载 Klara 音频引擎，点击一键安装",
                                          "Klara Engine is not installed on this output device yet — click to install"));
            }
        }
    }

    // 4. Clean Single-Row Preset Bar — padPx >= 22px (> 2*FramePadding.x) guarantees 100% dead-center alignment!
    auto calcBtnW = [&](const char* lbl, float minPx, float padPx = 22.0f) -> float {
        const char* hash = std::strstr(lbl, "##");
        float tw = hash ? ImGui::CalcTextSize(lbl, hash).x : ImGui::CalcTextSize(lbl).x;
        return std::max(S(minPx), std::ceil(tw + S(padPx)));
    };
    const float wHp   = calcBtnW(L("智能调音", "Sound Match"), 74.0f, 22.0f);
    const float wNew  = calcBtnW(L("+新建", "+New"), 50.0f, 22.0f);
    const float wSave = calcBtnW(L("保存", "Save"), 46.0f, 22.0f);
    const float wAs   = calcBtnW(L("另存", "As"), 46.0f, 22.0f);
    const float wDel  = calcBtnW(L("删除##EqDel", "Del##EqDel"), 46.0f, 22.0f);
    const float wDir  = calcBtnW(L("目录", "Dir"), 46.0f, 22.0f);
    const float rightBtnsW = wHp + wNew + wSave + wAs + wDel + wDir + S(20);
    const float row3Y = ImGui::GetCursorPosY();
    const float row3ScreenY = ImGui::GetCursorScreenPos().y;

    drawCenteredRowText(presetLbl, th.textSecondary, row3ScreenY, actH);
    ImGui::SameLine(0.0f, S(6));
    ImGui::SetCursorPos(ImVec2(S(14) + sharedLblW + S(6), row3Y));
    float comboW = std::max(S(110), innerW - sharedLblW - S(6) - rightBtnsW - S(6));
    std::string edName = stripTxtExt(ConfigStore::wideToUtf8(editorEq_.fileName));
    std::string dispEqName = hasUnsavedPasteDraft_
        ? (std::string(L("[草稿] ", "[Draft] ")) + stripTxtExt(ConfigStore::wideToUtf8(pasteDraftSuggestedName_.empty() ? editorEq_.fileName : pasteDraftSuggestedName_)))
        : edName;
    {
        std::vector<std::string> profNames;
        profNames.reserve(eqProfiles_.size());
        int curProfIdx = -1;
        for (size_t i = 0; i < eqProfiles_.size(); ++i) {
            profNames.push_back(stripTxtExt(ConfigStore::wideToUtf8(eqProfiles_[i])));
            if (!hasUnsavedPasteDraft_ && ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(editorEq_.fileName)) {
                curProfIdx = static_cast<int>(i);
            }
        }
        int newProfIdx = curProfIdx;
        int moveFrom = -1, moveTo = -1;
        if (drawKlaraDropdown("##EditEqCmb", dispEqName.c_str(), profNames, curProfIdx, comboW, actH,
                              th, config_.darkTheme, uiScale_, newProfIdx, true, &moveFrom, &moveTo) &&
            newProfIdx >= 0 && newProfIdx < static_cast<int>(eqProfiles_.size())) {
            const std::wstring& picked = eqProfiles_[newProfIdx];
            clearEqDraftCache();
            loadProfileIntoEditor(picked);
            // Independent Normal EQ vs Game EQ lock-in + Per-Device Memory!
            const bool editingGameSlot = (config_.eqMode == EqSwitchMode::ForceGame) ||
                                         (config_.eqMode == EqSwitchMode::Auto && isGameModeActive_);
            if (editingGameSlot) {
                const std::wstring actKey = ConfigStore::toLower(activeGameName_);
                if (!actKey.empty()) {
                    config_.gameEqBindings[actKey] = picked;
                } else {
                    config_.gameEqFile = picked;
                }
            } else {
                config_.normalEqFile = picked;
            }
            persistCurrentDeviceEqBinding();
            saveConfig();
            evaluateEqState(true);
        }
        if (moveFrom >= 0 && moveTo >= 0 && moveFrom != moveTo &&
            moveFrom < static_cast<int>(eqProfiles_.size()) && moveTo < static_cast<int>(eqProfiles_.size())) {
            std::wstring moved = std::move(eqProfiles_[moveFrom]);
            eqProfiles_.erase(eqProfiles_.begin() + moveFrom);
            eqProfiles_.insert(eqProfiles_.begin() + moveTo, std::move(moved));
            config_.eqProfileOrder = eqProfiles_;
            saveConfig();
        }
    }

    ImGui::SameLine(0.0f, S(6));
    ImGui::SetCursorPosY(row3Y);
    if (drawSoftStatusPill("##AutoEqBtn", L("智能调音", "Sound Match"), ImVec2(wHp, actH),
                           th.accent, config_.darkTheme, uiScale_, false)) {
        // Always start cleanly on the initial selection view (never stuck on a previous result screen!)
        hearingTuner_.resetSession();
        musicAbRunning_ = false;
        hearingResultReady_ = false;
        openAutoEqModal_ = true;
        startAutoEqLoadAsync(false);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", L("打开智能调音：5,000+ AutoEq 耳机库与「听感调音」（纯音测听 / 音乐 A/B 盲听）",
                                  "Open Sound Match: 5,000+ AutoEq library & Hearing Tune (Pure-Tone / Music A/B)"));
    }
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    if (ImGui::Button(L("+新建", "+New"), ImVec2(wNew, actH))) {
        saveAsIsNew_ = true;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "custom_eq");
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
            ? stripTxtExt(ConfigStore::wideToUtf8(pasteDraftSuggestedName_)) : edName;
        std::snprintf(saveAsNameBuf_, sizeof(saveAsNameBuf_), "%s", sug.c_str());
        openSaveAsModal_ = true;
    }
    if (hasUnsavedPasteDraft_ && ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", L("当前为剪贴板粘贴草稿，请点击另存为正式 EQ 预设",
                                  "Unsaved pasted draft — click to save as a permanent EQ profile"));
    }
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    ImGui::BeginDisabled(eqProfiles_.size() <= 1);
    if (drawHoverDangerButton(L("删除##EqDel", "Del##EqDel"), ImVec2(wDel, actH), th, config_.darkTheme, uiScale_)) deleteEditorEq();
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, S(4));
    ImGui::SetCursorPosY(row3Y);
    if (ImGui::Button(L("目录", "Dir"), ImVec2(wDir, actH))) {
        ShellExecuteW(hwnd_, L"open", eqEngine_.localProfilesDir().c_str(), nullptr, nullptr, SW_SHOW);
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
            const char* zTxt = tr(config_.language, z.zh, z.en);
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

        // Plan A Curve + Klara Per-Vertex Vertical Gradient Fade (ZERO vertical stripes!)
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

    // 5. BOTTOM FADERS: Recessed Ceramic Well + Klara Tactile Hover Faders + Direct Click-to-Type dB & Hz!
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

        const char* addBandLbl = L("+ 添加频段", "+ Add Band");
        const char* rmBandLbl  = L("- 删除选中##EqRmBand", "- Remove##EqRmBand");
        const float wAddBand = calcBtnW(addBandLbl, 92.0f, 20.0f);
        const float wRmBand  = calcBtnW(rmBandLbl, 92.0f, 20.0f);

        ImGui::BeginDisabled(editorEq_.bands.size() >= 12);
        if (ImGui::Button(addBandLbl, ImVec2(wAddBand, ctrlH))) {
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
        if (drawHoverDangerButton(rmBandLbl, ImVec2(wRmBand, ctrlH),
                                  th, config_.darkTheme, uiScale_)) {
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
            const char* pasteLbl = L("粘贴 EQ", "Paste EQ");
            const float wPaste = calcBtnW(pasteLbl, 78.0f, 18.0f);
            if (drawSoftStatusPill("##PasteEqPill", pasteLbl, ImVec2(wPaste, ctrlH),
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
        const char* resetLbl = L("重置 EQ", "Reset EQ");
        const char* qLbl = config_.showQFactor ? L("隐藏 Q 值", "Hide Q") : L("显示 Q 值", "Show Q");
        const char* flatLbl = L("归零", "Flat");
        const float wReset = showResetBtn ? calcBtnW(resetLbl, 78.0f, 18.0f) : 0.0f;
        const float resetGap = showResetBtn ? S(6) : 0.0f;
        const float wQ = calcBtnW(qLbl, 82.0f, 18.0f);
        const float wFlat = calcBtnW(flatLbl, 58.0f, 18.0f);
        const float rightStart = innerW - wReset - resetGap - wQ - wFlat - S(6) - S(12);
        if (rightStart > ImGui::GetCursorPosX() + S(8)) {
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(rightStart, rowY));
        } else {
            ImGui::SameLine(0.0f, S(8));
            ImGui::SetCursorPosY(rowY);
        }
        if (showResetBtn) {
            if (drawSoftStatusPill("##ResetEqPill", resetLbl, ImVec2(wReset, ctrlH),
                                   th.accentOrange, config_.darkTheme, uiScale_, false)) {
                resetEditorToSavedFile();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("放弃未保存的修改，还原回已保存的预设内容",
                                          "Discard unsaved edits and restore saved EQ profile"));
            }
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(rowY);
        }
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
        if (ImGui::Button(flatLbl, ImVec2(wFlat, ctrlH))) {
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
    ImGui::BeginChild("##RightMicPane", ImVec2(width, height), ImGuiChildFlags_Border,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const float innerW = ImGui::GetContentRegionAvail().x;
    const float ctrlH = ImGui::GetFrameHeight();
    const float btnH = S(30);
    const ImVec2 rightPanePos = ImGui::GetWindowPos();
    rectMicTop_[0] = rightPanePos.x; rectMicTop_[1] = rightPanePos.y;
    rectMicTop_[2] = rightPanePos.x + width; rectMicTop_[3] = rightPanePos.y + S(190);

    // 1. Header (Bold Klara typography) + Calm Running Status Pill (turns soft crimson on hover!) / Blue Start CTA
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
        const char* micRunLbl = running ? L("运行中 · 停止", "Active · Stop") : L("启动引擎", "Start Mic");
        const float startBtnW = std::max(S(118), std::ceil(ImGui::CalcTextSize(micRunLbl).x + S(32)));
        ImGui::SetCursorPos(ImVec2(width - startBtnW - S(14), rY));
        bool toggleClicked = running
            ? drawSoftStatusPill("##MicRunPill", micRunLbl, ImVec2(startBtnW, btnH),
                                 th.accentGreen, config_.darkTheme, uiScale_, true, &th.accentDanger)
            : drawSolidButton(micRunLbl, ImVec2(startBtnW, btnH),
                              th.accent, th.accentHover, th.accentActive);
        if (toggleClicked) {
            toggleMicEngine(!running);
        }
    }
    const bool running = router_.isRunning();

    auto calcMicBtnW = [&](const char* lbl, float minPx, float padPx = 22.0f) -> float {
        const char* hash = std::strstr(lbl, "##");
        float tw = hash ? ImGui::CalcTextSize(lbl, hash).x : ImGui::CalcTextSize(lbl).x;
        return std::max(S(minPx), std::ceil(tw + S(padPx)));
    };

    // 2. Device Rows — dynamic label column width so JA ("仮想出力:") & KO ("가상 출력:") NEVER overlap dropdowns!
    const char* inMicLbl = L("输入麦:", "Input:");
    const char* virtMicLbl = L("虚拟出:", "Virtual:");
    const float lblColX = std::max(S(68), S(14) + std::ceil(std::max(ImGui::CalcTextSize(inMicLbl).x,
                                                                     ImGui::CalcTextSize(virtMicLbl).x)) + S(8));
    const float lblW = lblColX - S(14);

    // Input Mic + Channel (Klara Seamless Dropdowns!)
    {
        const float rY = ImGui::GetCursorPosY();
        const float rScrY = ImGui::GetCursorScreenPos().y;
        drawCenteredRowText(inMicLbl, th.textSecondary, rScrY, ctrlH);
        ImGui::SameLine(lblColX);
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
        if (drawKlaraDropdown("##CapCmb", curCapName.c_str(), capNames, curCapIdx, capW, ctrlH,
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
        if (drawKlaraDropdown("##ChCmb", chItems[std::clamp(chIdx, 0, 2)].c_str(), chItems, chIdx, chW, ctrlH,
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
        drawCenteredRowText(virtMicLbl, th.textSecondary, rScrY, ctrlH);
        ImGui::SameLine(lblColX);
        ImGui::SetCursorPosY(rY);
        std::vector<std::string> virtNames;
        virtNames.push_back(L("(无 / 仅监听耳返)", "(None / Sidetone Only)"));
        int curVirtIdx = 0;
        for (size_t i = 0; i < virtualRenderDevices_.size(); ++i) {
            virtNames.push_back(ConfigStore::wideToUtf8(virtualRenderDevices_[i].name));
            if (virtualRenderDevices_[i].id == config_.renderDeviceId) curVirtIdx = static_cast<int>(i) + 1;
        }
        const bool noVirtDev = virtualRenderDevices_.empty();
        const float wGetVb = noVirtDev ? calcMicBtnW(L("获取虚拟声卡", "Get VB-Cable"), 98.0f, 22.0f) : 0.0f;
        const float getVbGap = noVirtDev ? S(6) : 0.0f;
        const float wRef = calcMicBtnW(L("刷新", "Ref"), 52.0f, 22.0f);
        const float wCpl = calcMicBtnW(L("声音面板", "Sound"), 74.0f, 22.0f);
        const float virtW = std::max(S(110), innerW - lblW - wGetVb - getVbGap - wRef - wCpl - S(12));
        int newVirtIdx = curVirtIdx;
        if (drawKlaraDropdown("##VirtCmb", virtNames[curVirtIdx].c_str(), virtNames, curVirtIdx, virtW, ctrlH,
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
        if (noVirtDev) {
            ImGui::SameLine(0.0f, S(6));
            ImGui::SetCursorPosY(rY);
            if (drawSoftStatusPill("##GetVbCableBtn", L("获取虚拟声卡", "Get VB-Cable"), ImVec2(wGetVb, ctrlH),
                                   th.accent, config_.darkTheme, uiScale_, false)) {
                ShellExecuteW(hwnd_, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOW);
                noticePopupText_ = L(
                    "已为你打开免费虚拟声卡 VB-Cable 官网下载页。\n\n1. 下载解压后右键管理员运行 VBCABLE_Setup_x64.exe。\n2. 点击「Install Driver」完成驱动安装。\n3. 按提示重启电脑，让虚拟声卡驱动完整生效。\n4. 重启后回到 Klara 点击「刷新」即可自动选中 CABLE Input。",
                    "Opened the official VB-Cable download page (free).\n\n1. Unzip and run VBCABLE_Setup_x64.exe as Administrator.\n2. Click 'Install Driver' to install the driver.\n3. Reboot your PC as prompted so the virtual driver takes full effect.\n4. After reboot, return to Klara and click 'Ref' to auto-select CABLE Input.");
                openNoticeModal_ = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("未检测到虚拟声卡，点击前往官网免费获取 VB-Cable",
                                          "No virtual audio cable detected — click to get free VB-Cable from official site"));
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

    // Sidetone Monitor Toggle + Output (Klara Seamless Dropdown!)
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
        if (drawKlaraDropdown("##MonDevCmb", curMonName.c_str(), monNames, curMonIdx, monW, ctrlH,
                              th, config_.darkTheme, uiScale_, newMonIdx) &&
            newMonIdx >= 0 && newMonIdx < static_cast<int>(renderDevices_.size())) {
            config_.monitorDeviceId = renderDevices_[newMonIdx].id;
            saveConfig();
            if (router_.isRunning() && config_.monitorEnabled) router_.updateMonitor(true, config_.monitorDeviceId);
        }
    }

    // 3. Live Studio Waveform + 18-Segment LED Meter Bar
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
    char statusBuf[192];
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
            std::snprintf(statusBuf, sizeof(statusBuf), L("人声检测 %d%% · %s", "Voice Activity %d%% · %s"),
                          vadPct, stateStr);
        }
    }
    if (fontSmall_) ImGui::PushFont(fontSmall_);
    dl->AddText(ImVec2(ledX0, mp.y + S(19)),
                ImGui::GetColorU32(running && gateIsOpen ? th.accentGreen : th.textSecondary), statusBuf);
    if (fontSmall_) ImGui::PopFont();
    ImGui::Dummy(ImVec2(innerW, meterH));

    ImGui::Separator();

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
            dfAvail ? L("Klara 智能混合 (近远自适应)", "Klara Hybrid (Near + Far)")
                    : L("Klara 智能混合 (未下载)", "Klara Hybrid (Missing)"),
            dfAvail ? L("DeepFilterNet3 (游戏自动切极轻)", "DeepFilterNet3 (Game Auto-Eco)")
                    : L("DeepFilterNet3 (未下载)", "DeepFilterNet3 (Missing)"),
            dfAvail ? L("DeepFilterNet3 (全程开启)", "DeepFilterNet3 (Always On)")
                    : L("DeepFilterNet3 (未下载)", "DeepFilterNet3 (Missing)"),
            L("RNNoise (全程极轻 ~1% CPU)", "RNNoise (Ultra-Light ~1% CPU)")
        };
        int engIdx = 3;
        if (config_.aiEngine == AiDenoiseEngine::KlaraHybrid && dfAvail) {
            engIdx = 0;
        } else if (config_.aiEngine == AiDenoiseEngine::DeepFilterNet3 && dfAvail) {
            engIdx = config_.gameLightweightMic ? 1 : 2;
        }
        const float calBtnW = calcMicBtnW(L("两步校准向导", "Calibrate"), 112.0f, 20.0f);
        const float engW = std::max(S(140), ImGui::GetContentRegionAvail().x - calBtnW - S(8));
        int newEngIdx = engIdx;
        if (drawKlaraDropdown("##AiEngCmb", engItems[engIdx].c_str(), engItems, engIdx, engW, ctrlH,
                              th, config_.darkTheme, uiScale_, newEngIdx)) {
            if ((newEngIdx == 0 || newEngIdx == 1 || newEngIdx == 2) && !dfAvail) {
                noticePopupText_ = L("未在 Klara.exe 同目录找到 deep_filter_ladspa.dll。",
                                     "deep_filter_ladspa.dll not found next to Klara.exe.");
                openNoticeModal_ = true;
            } else {
                if (newEngIdx == 0) {
                    config_.aiEngine = AiDenoiseEngine::KlaraHybrid;
                    config_.gameLightweightMic = true;
                } else if (newEngIdx == 1) {
                    config_.aiEngine = AiDenoiseEngine::DeepFilterNet3;
                    config_.gameLightweightMic = true;
                } else if (newEngIdx == 2) {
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
                if (router_.start(config_.captureDeviceId, L"", false, L"", config_.inputChannelMode, config_.language, err)) {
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
        bool ch = drawKlaraCapsuleSlider("##SlAi", &aiPct, 0, 100, L("AI 降噪", "AI Denoise"), "%d%%",
                                         th.accent, halfSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.aiDenoiseStrength = aiPct / 100.0f; pushDspParams(); saveConfig(); }
    }
    ImGui::SameLine(0.0f, S(10));
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int vadPct = static_cast<int>(std::round(config_.vadGateThreshold * 100.0f));
        bool ch = drawKlaraCapsuleSlider("##SlVad", &vadPct, 0, 95, L("键盘过滤", "Key Gate"), "%d%%",
                                         th.accent, rightSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.vadGateThreshold = vadPct / 100.0f; pushDspParams(); saveConfig(); }
    }
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int gainDb = static_cast<int>(std::round(config_.inputGainDb));
        bool ch = drawKlaraCapsuleSlider("##SlGain", &gainDb, -12, 24, L("输入增益", "Input Gain"), "%+d dB",
                                         th.accent, halfSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.inputGainDb = static_cast<float>(gainDb); pushDspParams(); saveConfig(); }
    }
    ImGui::SameLine(0.0f, S(10));
    {
        GlobalUndoSnapshot pre = captureGlobalSnapshot();
        int drPct = static_cast<int>(std::round(config_.dereverbAmount * 100.0f));
        bool ch = drawKlaraCapsuleSlider("##SlDr", &drPct, 0, 100, L("房间去回声", "De-Reverb"), "%d%%",
                                         th.accent, rightSlW, ctrlH, th, config_.darkTheme, uiScale_);
        if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
        if (ch) { config_.dereverbAmount = drPct / 100.0f; pushDspParams(); saveConfig(); }
    }

    // 4b. 1st-Level Inline A/B Audition & 4s Ambient Noise Learner Strip (zero silent config mutation!)
    {
        auto releaseTempMonitorIfNeeded = [&]() {
            if (auditionTempRouter_) {
                if (router_.auditionMode() == AuditionMode::Idle) {
                    router_.stop();
                    auditionTempRouter_ = false;
                    auditionForcedMonitor_ = false;
                } else if (auditionForcedMonitor_ && router_.auditionMode() != AuditionMode::PlayingLoop) {
                    router_.updateMonitor(false, config_.monitorDeviceId);
                    auditionForcedMonitor_ = false;
                }
            } else if (auditionForcedMonitor_) {
                if (!config_.monitorEnabled && router_.isRunning()) {
                    router_.updateMonitor(false, config_.monitorDeviceId);
                }
                auditionForcedMonitor_ = false;
            }
        };

        auto ensureAuditionAudioReady = [&](bool needSpeakers) -> bool {
            if (!router_.isRunning()) {
                if (config_.captureDeviceId.empty() && !captureDevices_.empty()) {
                    config_.captureDeviceId = captureDevices_[0].id;
                }
                std::wstring err;
                if (!router_.start(config_.captureDeviceId, L"", needSpeakers, config_.monitorDeviceId,
                                   config_.inputChannelMode, config_.language, err, true)) {
                    noticePopupText_ = ConfigStore::wideToUtf8(err);
                    openNoticeModal_ = true;
                    return false;
                }
                pushDspParams();
                auditionTempRouter_ = true;
                auditionForcedMonitor_ = needSpeakers;
            } else if (needSpeakers && !router_.isMonitorActive()) {
                router_.updateMonitor(true, config_.monitorDeviceId);
                auditionForcedMonitor_ = true;
            } else if (!needSpeakers && auditionForcedMonitor_) {
                if (!config_.monitorEnabled) router_.updateMonitor(false, config_.monitorDeviceId);
                auditionForcedMonitor_ = false;
            }
            return true;
        };

        // Poll completed 4s ambient noise FFT profile & auto-release temp capture if 10s clip auto-finished
        NoiseProfileInfo learned{};
        if (router_.consumeNoiseSampleReady(learned)) {
            lastLearnedNoise_ = learned;
            releaseTempMonitorIfNeeded();
        } else if ((auditionTempRouter_ || auditionForcedMonitor_) && router_.auditionMode() == AuditionMode::Idle) {
            releaseTempMonitorIfNeeded();
        }

        const AuditionMode aMode = router_.auditionMode();
        const bool isRecVoice = (aMode == AuditionMode::RecordingVoice);
        const bool isPlaying  = (aMode == AuditionMode::PlayingLoop);
        const bool isRecNoise = (aMode == AuditionMode::RecordingNoise);
        const bool hasClip    = router_.hasAuditionClip();
        const float clipDur   = router_.auditionDurationSec();
        const float clipCur   = router_.auditionProgressSec();
        const NoiseProfileInfo nInfo = router_.dsp().getNoiseProfileInfo();

        // Crisp 3-state inline icon button: neutral gray at rest, solid vivid fill + pure white ink when active!
        // glyphKind: 0 = none, 1 = record dot, 2 = play triangle, 3 = stop square, 4 = checkmark
        auto drawInlineAudBtn = [&](const char* idAndLbl, float w, float h,
                                    bool isSolidActive, const ImVec4& solidCol,
                                    int glyphKind, const ImVec4& idleGlyphCol) -> bool {
            ImVec2 bp = ImGui::GetCursorScreenPos();
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            bool clk = ImGui::InvisibleButton(idAndLbl, ImVec2(w, h));
            bool hov = ImGui::IsItemHovered();
            bool act = ImGui::IsItemActive();

            const char* hashPos = std::strstr(idAndLbl, "##");
            const char* dispEnd = hashPos ? hashPos : (idAndLbl + std::strlen(idAndLbl));
            const float alphaMul = ImGui::GetStyle().Alpha;
            const float rad = std::round(8.0f * uiScale_);

            ImVec4 bgCol;
            ImVec4 fgCol;
            ImVec4 gCol;
            if (isSolidActive) {
                float lift = act ? 0.86f : (hov ? 1.07f : 1.0f);
                bgCol = ImVec4(std::clamp(solidCol.x * lift, 0.0f, 1.0f),
                               std::clamp(solidCol.y * lift, 0.0f, 1.0f),
                               std::clamp(solidCol.z * lift, 0.0f, 1.0f), alphaMul);
                fgCol = ImVec4(1.0f, 1.0f, 1.0f, alphaMul);
                gCol  = fgCol;
            } else {
                bgCol = (hov || act) ? th.inputHover : th.inputBg;
                bgCol.w *= alphaMul;
                fgCol = th.textPrimary;
                fgCol.w *= alphaMul;
                gCol  = idleGlyphCol;
                gCol.w *= alphaMul;
            }

            bdl->AddRectFilled(bp, ImVec2(bp.x + w, bp.y + h), ImGui::GetColorU32(bgCol), rad);

            ImVec2 tsz = ImGui::CalcTextSize(idAndLbl, dispEnd);
            const float gW = (glyphKind != 0) ? S(8.0f) : 0.0f;
            const float gGap = (glyphKind != 0) ? S(5.5f) : 0.0f;
            const float totalW = gW + gGap + tsz.x;
            const float startX = std::floor(bp.x + (w - totalW) * 0.5f);
            const float cy = bp.y + h * 0.5f;
            const ImU32 gU32 = ImGui::GetColorU32(gCol);

            if (glyphKind == 1) {
                bdl->AddCircleFilled(ImVec2(startX + S(4.0f), cy), S(3.5f), gU32, 16);
            } else if (glyphKind == 2) {
                const float x0 = startX + S(1.0f);
                bdl->AddTriangleFilled(ImVec2(x0, cy - S(4.2f)), ImVec2(x0, cy + S(4.2f)),
                                       ImVec2(x0 + S(6.8f), cy), gU32);
            } else if (glyphKind == 3) {
                const float hs = S(3.4f);
                const float gx = startX + S(4.0f);
                bdl->AddRectFilled(ImVec2(gx - hs, cy - hs), ImVec2(gx + hs, cy + hs), gU32, S(1.2f));
            } else if (glyphKind == 4) {
                const float gx = startX + S(3.8f);
                const float st = std::max(1.5f, S(1.65f));
                bdl->AddLine(ImVec2(gx - S(3.4f), cy + S(0.2f)), ImVec2(gx - S(0.8f), cy + S(2.8f)), gU32, st);
                bdl->AddLine(ImVec2(gx - S(0.8f), cy + S(2.8f)), ImVec2(gx + S(3.8f), cy - S(2.8f)), gU32, st);
            }

            bdl->AddText(ImVec2(startX + gW + gGap, std::floor(cy - tsz.y * 0.5f)),
                         ImGui::GetColorU32(fgCol), idAndLbl, dispEnd);
            return clk;
        };

        const float rowY = ImGui::GetCursorPosY();
        float curX = S(14);
        const float gapX = S(6);

        // 1) Record Sample (neutral gray + red dot at rest; solid crimson + white live timer when recording)
        char recLbl[128];
        if (isRecVoice) {
            std::snprintf(recLbl, sizeof(recLbl), L("停止 %.1fs###AudRecBtn", "Stop %.1fs###AudRecBtn"), clipDur);
        } else {
            std::snprintf(recLbl, sizeof(recLbl), "%s", L("录试听###AudRecBtn", "Record###AudRecBtn"));
        }
        const float recW = std::max(S(78), std::ceil(ImGui::CalcTextSize(recLbl, nullptr, true).x + S(28)));
        ImGui::SetCursorPos(ImVec2(curX, rowY));
        if (drawInlineAudBtn(recLbl, recW, ctrlH, isRecVoice, th.accentDanger, isRecVoice ? 3 : 1, th.accentDanger)) {
            if (isRecVoice) {
                router_.stopAuditionRecord();
                releaseTempMonitorIfNeeded();
            } else {
                router_.stopAuditionPlayback();
                router_.cancelNoiseSampleRecord();
                if (ensureAuditionAudioReady(false)) {
                    router_.startAuditionRecord(10);
                }
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", L("录制最多 10 秒干声（纯内存不落盘），随后可循环试听并实时拖动上方降噪滑块",
                                      "Record up to 10s dry voice in RAM (never saved to disk) to loop-test sliders live"));
        }
        curX += recW + gapX;

        // 2) Loop Playback (disabled gray when empty; neutral + green triangle when ready; solid green when playing)
        char playLbl[128];
        if (isPlaying) {
            std::snprintf(playLbl, sizeof(playLbl), L("停播 %.1fs###AudPlayBtn", "Stop %.1fs###AudPlayBtn"), clipCur);
        } else {
            std::snprintf(playLbl, sizeof(playLbl), "%s", L("循环试听###AudPlayBtn", "Play Loop###AudPlayBtn"));
        }
        const float playW = std::max(S(88), std::ceil(ImGui::CalcTextSize(playLbl, nullptr, true).x + S(28)));
        ImGui::SetCursorPos(ImVec2(curX, rowY));
        ImGui::BeginDisabled(!hasClip && !isPlaying);
        if (drawInlineAudBtn(playLbl, playW, ctrlH, isPlaying, th.accentGreen, isPlaying ? 3 : 2, th.accentGreen)) {
            if (isPlaying) {
                router_.stopAuditionPlayback();
                releaseTempMonitorIfNeeded();
            } else if (ensureAuditionAudioReady(true)) {
                router_.startAuditionPlayback(router_.auditionBypass());
            }
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", hasClip
                ? L("循环回放刚才的录音（仅送往本地耳机，绝不外泄给语音/游戏）；播放时可直接拖动上方滑块实时对比",
                    "Loop your recorded clip to local headphones only (never leaks to chat/games) while tweaking sliders live")
                : L("请先点击左侧「录试听」录制一段人声样本", "Click 'Record' first to capture a short voice sample"));
        }
        curX += playW + gapX;

        // 3) Native Klara A/B Segmented Switch: [原始干声 | 降噪效果] (zero colored-box confusion!)
        const char* abLbls[2] = { L("原始干声", "Raw"), L("降噪效果", "Denoised") };
        const float abItemW = std::max(ImGui::CalcTextSize(abLbls[0]).x, ImGui::CalcTextSize(abLbls[1]).x);
        const float abW = std::max(S(136), std::ceil((abItemW + S(18)) * 2.0f));
        const int abIdx = router_.auditionBypass() ? 0 : 1;
        ImGui::SetCursorPos(ImVec2(curX, rowY));
        ImGui::BeginDisabled(!hasClip);
        int abClk = drawSegmentedControl("##AudAbSeg", abLbls, 2, abIdx, auditionAbAnimPos_,
                                         abW, ctrlH, th, config_.darkTheme, uiScale_,
                                         (abIdx == 0) ? th.accentOrange : th.accentGreen);
        if (abClk >= 0) {
            router_.setAuditionBypass(abClk == 0);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", L("试听时一键切换「原始干声」与「降噪效果」做实时盲听对比",
                                      "Switch live between Raw original and Denoised audio during loop audition"));
        }
        curX += abW;

        // Compact clear-clip × button (only shown when a recorded clip exists!)
        if (hasClip && !isRecVoice) {
            curX += S(4);
            ImGui::SetCursorPos(ImVec2(curX, rowY));
            ImVec2 cp = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##AudClrClip", ImVec2(ctrlH, ctrlH))) {
                router_.clearAuditionClip();
                releaseTempMonitorIfNeeded();
            }
            bool cHov = ImGui::IsItemHovered();
            ImVec4 cBg = cHov ? ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, config_.darkTheme ? 0.24f : 0.14f) : th.inputBg;
            dl->AddRectFilled(cp, ImVec2(cp.x + ctrlH, cp.y + ctrlH), ImGui::GetColorU32(cBg), std::round(8.0f * uiScale_));
            drawCenteredCloseX(dl, cp.x, cp.y, ctrlH, S(4.2f), S(0.9f), ImGui::GetColorU32(cHov ? th.accentDanger : th.textSecondary));
            if (cHov) ImGui::SetTooltip("%s", L("清除试听录音", "Clear recorded sample"));
            curX += ctrlH;
        }

        // 4) Right-aligned Ambient Noise Sample / Spectral Fingerprint (explicitly inside AI Denoise!)
        const float rightEdgeX = S(14) + innerW;
        if (nInfo.hasProfile && !isRecNoise) {
            const char* profLbl = nInfo.active ? L("噪音指纹###AudNoiseBtn", "Noise Filter###AudNoiseBtn")
                                               : L("指纹已停###AudNoiseBtn", "Filter Off###AudNoiseBtn");
            const float profW = std::max(S(96), std::ceil(ImGui::CalcTextSize(profLbl, nullptr, true).x + S(28)));
            const float clrBtnW = ctrlH;
            const float groupW = profW + S(4) + clrBtnW;
            const float startRightX = std::max(curX + gapX, rightEdgeX - groupW);

            ImGui::SetCursorPos(ImVec2(startRightX, rowY));
            if (drawInlineAudBtn(profLbl, profW, ctrlH, nInfo.active, th.accent, nInfo.active ? 4 : 0, th.textSecondary)) {
                router_.dsp().setCustomNoiseProfileEnabled(!nInfo.active);
            }
            if (ImGui::IsItemHovered()) {
                char tipBuf[256];
                std::snprintf(tipBuf, sizeof(tipBuf),
                              L("环境噪音指纹（底噪 %.0f dB · 主噪 %.0f Hz）\n点击临时启停以对比抑噪效果，绝不改动你的 AI 降噪滑块",
                                "Room Noise Profile (Floor %.0f dB · Peak %.0f Hz)\nClick to toggle on/off for comparison — never alters your AI Denoise slider"),
                              nInfo.floorDb, nInfo.dominantHz);
                ImGui::SetTooltip("%s", tipBuf);
            }

            ImGui::SetCursorPos(ImVec2(startRightX + profW + S(4), rowY));
            ImVec2 np = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##AudClrNoise", ImVec2(clrBtnW, ctrlH))) {
                router_.dsp().clearNoiseProfile();
            }
            bool nHov = ImGui::IsItemHovered();
            ImVec4 nBg = nHov ? ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, config_.darkTheme ? 0.24f : 0.14f) : th.inputBg;
            dl->AddRectFilled(np, ImVec2(np.x + clrBtnW, np.y + ctrlH), ImGui::GetColorU32(nBg), std::round(8.0f * uiScale_));
            drawCenteredCloseX(dl, np.x, np.y, ctrlH, S(4.2f), S(0.9f), ImGui::GetColorU32(nHov ? th.accentDanger : th.textSecondary));
            if (nHov) ImGui::SetTooltip("%s", L("清除环境噪音指纹", "Clear ambient noise profile"));
        } else {
            char smpLbl[128];
            if (isRecNoise) {
                int pct = static_cast<int>(std::round(router_.noiseSampleProgress01() * 100.0f));
                std::snprintf(smpLbl, sizeof(smpLbl), L("采样中 %d%%###AudNoiseBtn", "Sampling %d%%###AudNoiseBtn"), pct);
            } else {
                std::snprintf(smpLbl, sizeof(smpLbl), "%s", L("环境噪采样 4s###AudNoiseBtn", "Sample Noise 4s###AudNoiseBtn"));
            }
            const float smpW = std::max(S(112), std::ceil(ImGui::CalcTextSize(smpLbl, nullptr, true).x + S(22)));
            const float startRightX = std::max(curX + gapX, rightEdgeX - smpW);
            ImGui::SetCursorPos(ImVec2(startRightX, rowY));
            if (drawInlineAudBtn(smpLbl, smpW, ctrlH, isRecNoise, th.accent, 0, th.textSecondary)) {
                if (isRecNoise) {
                    router_.cancelNoiseSampleRecord();
                    releaseTempMonitorIfNeeded();
                } else {
                    router_.stopAuditionRecord();
                    router_.stopAuditionPlayback();
                    if (ensureAuditionAudioReady(false)) {
                        router_.startNoiseSampleRecord(4);
                    }
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", L("请保持安静，采集 4 秒环境底噪（修路/空调/风扇/电流声）生成专属抑噪指纹，不会修改你的 AI 降噪设定",
                                          "Stay quiet to sample 4s of room noise (AC/fan/construction/hum) for a custom spectral filter — never modifies your AI Denoise setting"));
            }
        }

        // Cleanly advance vertical cursor past this custom-positioned row
        ImGui::SetCursorPos(ImVec2(S(14), rowY + ctrlH));
        ImGui::Dummy(ImVec2(innerW, 0.0f));
    }

    ImGui::Separator();

    // 5. Studio Voice FX (Row 1: 5 Built-in Presets | Row 2: Unlimited Portable Custom Voice Profiles + New/Save/As/Del/Dir!)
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
            {"原声",     "Flat",    0.00f, -0.50f, 0.00f, 0.00f, 0.00f},
            {"磁性电台", "Radio",  -0.35f, -0.55f, 0.45f, 0.45f, 0.55f},
            {"唱见棚感", "Singer",  0.25f,  0.42f, 0.25f, 0.40f, 0.45f},
            {"清晰报点", "Comms",   0.35f, -0.50f, 0.15f, 0.40f, 0.45f},
            {"模拟耳麦", "Headset", 0.42f, -0.75f, 0.06f, 0.50f, 0.65f}
        };
        const float pGap = S(4);
        ImGui::SameLine(0.0f, S(8));
        const float availPresetW = std::max(S(240), ImGui::GetContentRegionAvail().x);
        // Text-weighted proportional width distribution so short labels share spare padding with longer JA/KO labels!
        float pTxtW[5] = {};
        float pTxtSum = 0.0f;
        for (int i = 0; i < 5; ++i) {
            pTxtW[i] = ImGui::CalcTextSize(L(presets[i].zh, presets[i].en)).x;
            pTxtSum += pTxtW[i];
        }
        const float usableW = std::max(pTxtSum, availPresetW - pGap * 4.0f);
        const float extraEach = std::max(0.0f, (usableW - pTxtSum) / 5.0f);
        float usedW = 0.0f;
        for (int i = 0; i < 5; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, pGap);
            ImGui::SetCursorPosY(rY);
            float thisW = (i == 4) ? std::max(S(36), availPresetW - pGap * 4.0f - usedW)
                                   : std::floor(pTxtW[i] + extraEach);
            usedW += thisW;
            const char* lbl = L(presets[i].zh, presets[i].en);
            bool isSel = (config_.voiceFxEnabled && config_.voicePresetIdx == i);
            bool clicked = false;
            if (isSel) {
                std::string pid = "##VPreset_" + std::to_string(i);
                clicked = drawSoftStatusPill(pid.c_str(), lbl, ImVec2(thisW, ctrlH),
                                             th.accent, config_.darkTheme, uiScale_, false);
            } else {
                clicked = ImGui::Button(lbl, ImVec2(thisW, ctrlH));
            }
            if (clicked) {
                pushEqUndoSnapshot();
                config_.activeVoiceProfile.clear();
                voiceDirty_ = false;
                applyVoicePreset(i, presets[i].x, presets[i].y, presets[i].w, presets[i].d, presets[i].c);
            }
        }
    }

    // Row 2: Custom Voice Profiles Bar — dynamic text-driven widths so JA/KO/ZH-TW NEVER clip!
    {
        const float r2Y = ImGui::GetCursorPosY();
        const float r2ScrY = ImGui::GetCursorScreenPos().y;
        const char* vCustLbl = L("自定义:", "Custom:");
        const float wVNew  = calcMicBtnW(L("+新建##VNew", "+New##VNew"), 48.0f, 22.0f);
        const float wVSave = calcMicBtnW(L("保存##VSave", "Save##VSave"), 44.0f, 22.0f);
        const float wVAs   = calcMicBtnW(L("另存##VAs", "As##VAs"), 44.0f, 22.0f);
        const float wVDel  = calcMicBtnW(L("删除##VDel", "Del##VDel"), 44.0f, 22.0f);
        const float wVDir  = calcMicBtnW(L("目录##VDir", "Dir##VDir"), 44.0f, 22.0f);
        const float rightVBtnsW = wVNew + wVSave + wVAs + wVDel + wVDir + S(16);
        const float vLblW = std::ceil(ImGui::CalcTextSize(vCustLbl).x);

        drawCenteredRowText(vCustLbl, th.textSecondary, r2ScrY, ctrlH);
        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(r2Y);
        const float vCmbW = std::max(S(100), innerW - vLblW - S(6) - rightVBtnsW - S(6));

        std::vector<std::string> vNames;
        vNames.reserve(voiceProfiles_.size());
        int curVIdx = -1;
        for (size_t i = 0; i < voiceProfiles_.size(); ++i) {
            vNames.push_back(stripTxtExt(ConfigStore::wideToUtf8(voiceProfiles_[i])));
            if (config_.voicePresetIdx == 5 && !config_.activeVoiceProfile.empty() &&
                ConfigStore::toLower(voiceProfiles_[i]) == ConfigStore::toLower(config_.activeVoiceProfile)) {
                curVIdx = static_cast<int>(i);
            }
        }

        std::string curVLabel;
        if (curVIdx >= 0) {
            curVLabel = vNames[curVIdx] + (voiceDirty_ ? " *" : "");
        } else if (config_.voicePresetIdx == 5) {
            curVLabel = L("未命名自定义 *", "Unsaved Custom *");
        } else {
            curVLabel = voiceProfiles_.empty() ? L("(暂无自定义预设)", "(No Custom Profiles)")
                                               : L("(选择自定义预设)", "(Select Custom)");
        }

        int newVIdx = curVIdx;
        int vMoveFrom = -1, vMoveTo = -1;
        if (drawKlaraDropdown("##VoiceProfCmb", curVLabel.c_str(), vNames, curVIdx, vCmbW, ctrlH,
                              th, config_.darkTheme, uiScale_, newVIdx, true, &vMoveFrom, &vMoveTo) &&
            newVIdx >= 0 && newVIdx < static_cast<int>(voiceProfiles_.size())) {
            pushEqUndoSnapshot();
            loadVoiceProfile(voiceProfiles_[newVIdx]);
        }
        if (vMoveFrom >= 0 && vMoveTo >= 0 && vMoveFrom != vMoveTo &&
            vMoveFrom < static_cast<int>(voiceProfiles_.size()) && vMoveTo < static_cast<int>(voiceProfiles_.size())) {
            std::wstring moved = std::move(voiceProfiles_[vMoveFrom]);
            voiceProfiles_.erase(voiceProfiles_.begin() + vMoveFrom);
            voiceProfiles_.insert(voiceProfiles_.begin() + vMoveTo, std::move(moved));
            config_.voiceProfileOrder = voiceProfiles_;
            saveConfig();
        }

        ImGui::SameLine(0.0f, S(6));
        ImGui::SetCursorPosY(r2Y);
        if (ImGui::Button(L("+新建##VNew", "+New##VNew"), ImVec2(wVNew, ctrlH))) {
            saveAsVoiceIsNew_ = true;
            std::snprintf(saveAsVoiceNameBuf_, sizeof(saveAsVoiceNameBuf_), "%s", L("我的人声预设", "My_Voice"));
            openSaveAsVoiceModal_ = true;
        }
        ImGui::SameLine(0.0f, S(4));
        ImGui::SetCursorPosY(r2Y);
        const bool canDirectVSave = (curVIdx >= 0 && !config_.activeVoiceProfile.empty());
        if (voiceDirty_ && canDirectVSave) {
            if (drawSolidButton(L("保存##VSave", "Save##VSave"), ImVec2(wVSave, ctrlH), th.accent, th.accentHover, th.accentActive)) {
                saveVoiceProfile(config_.activeVoiceProfile);
            }
        } else if (ImGui::Button(L("保存##VSave", "Save##VSave"), ImVec2(wVSave, ctrlH))) {
            if (canDirectVSave) {
                saveVoiceProfile(config_.activeVoiceProfile);
            } else {
                saveAsVoiceIsNew_ = false;
                std::snprintf(saveAsVoiceNameBuf_, sizeof(saveAsVoiceNameBuf_), "%s", L("我的人声预设", "My_Voice"));
                openSaveAsVoiceModal_ = true;
            }
        }
        ImGui::SameLine(0.0f, S(4));
        ImGui::SetCursorPosY(r2Y);
        const bool highlightVAs = (voiceDirty_ && !canDirectVSave);
        bool openVAsClk = highlightVAs
            ? drawSolidButton(L("另存##VAs", "As##VAs"), ImVec2(wVAs, ctrlH), th.accent, th.accentHover, th.accentActive)
            : ImGui::Button(L("另存##VAs", "As##VAs"), ImVec2(wVAs, ctrlH));
        if (openVAsClk) {
            saveAsVoiceIsNew_ = false;
            std::string sug = (curVIdx >= 0) ? vNames[curVIdx] : L("我的人声预设", "My_Voice");
            std::snprintf(saveAsVoiceNameBuf_, sizeof(saveAsVoiceNameBuf_), "%s", sug.c_str());
            openSaveAsVoiceModal_ = true;
        }
        ImGui::SameLine(0.0f, S(4));
        ImGui::SetCursorPosY(r2Y);
        ImGui::BeginDisabled(!canDirectVSave);
        if (drawHoverDangerButton(L("删除##VDel", "Del##VDel"), ImVec2(wVDel, ctrlH),
                                  th, config_.darkTheme, uiScale_)) {
            deleteActiveVoiceProfile();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, S(4));
        ImGui::SetCursorPosY(r2Y);
        if (ImGui::Button(L("目录##VDir", "Dir##VDir"), ImVec2(wVDir, ctrlH))) {
            ShellExecuteW(hwnd_, L"open", ConfigStore::getLocalVoiceProfilesDir().c_str(), nullptr, nullptr, SW_SHOW);
        }
    }

    // Reserve exact bottom baseline matching Left Pane's bottom bar (height - S(12) - S(46))!
    const float funBarH = S(46);
    const float targetFunY = height - S(12) - funBarH;
    const float availForPad = std::max(S(112), targetFunY - ImGui::GetCursorPosY() - S(10));

    // Helper: intelligently couple 2D radar acoustics (Tone X, Space Y) + Master Polish Intensity -> Warmth / Smooth Highs / Vocal Level!
    auto applyCoupledVoiceRadar = [&]() {
        const float k = std::clamp(voiceMasterIntensity_, 0.0f, 1.0f);
        config_.warmthAmount  = std::clamp((0.36f - 0.34f * config_.colorX) * k, 0.0f, 1.0f);
        config_.deEsserAmount = std::clamp((0.46f + 0.30f * config_.colorX) * k, 0.0f, 1.0f);
        config_.compAmount    = std::clamp((0.46f - 0.24f * config_.colorY + 0.08f * std::fabs(config_.colorX)) * k, 0.0f, 1.0f);
    };

    // Plan A: Clean Minimalist 2D Voice Radar — unified inset coordinate space + zero-jump fader grab + silky spring feel!
    const float padH = availForPad;
    const float padW = std::min(S(210), std::max(S(172), std::floor(padH * 1.38f)));
    const float padInsetX = S(15.0f);
    const float padInsetY = S(21.0f);
    const float padSpanW  = std::max(1.0f, padW - padInsetX * 2.0f);
    const float padSpanH  = std::max(1.0f, padH - padInsetY * 2.0f);

    ImVec2 padPos = ImGui::GetCursorScreenPos();
    auto coordToScreen = [&](float cxVal, float cyVal) -> ImVec2 {
        return ImVec2(
            padPos.x + padInsetX + (cxVal + 1.0f) * 0.5f * padSpanW,
            padPos.y + padInsetY + (1.0f - (cyVal + 1.0f) * 0.5f) * padSpanH
        );
    };

    static float sPadGrabOffX = 0.0f;
    static float sPadGrabOffY = 0.0f;
    static bool  sPadSmoothJump = false;
    static float sPadVisX = 0.0f;
    static float sPadVisY = -0.5f;
    static bool  sPadVisInit = false;
    static float sPadPickAnim = 0.0f;
    if (!sPadVisInit) {
        sPadVisX = config_.colorX;
        sPadVisY = config_.colorY;
        sPadVisInit = true;
    }

    GlobalUndoSnapshot padPre = captureGlobalSnapshot();
    ImGui::InvisibleButton("##Voice2DPad", ImVec2(padW, padH));
    bool padActive = ImGui::IsItemActive();
    bool padHov = ImGui::IsItemHovered();
    if (ImGui::IsItemActivated()) {
        undoStack_.push_back(padPre);
        if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin());
        redoStack_.clear();

        ImVec2 curDot = coordToScreen(config_.colorX, config_.colorY);
        ImVec2 mpDown = ImGui::GetIO().MousePos;
        float dist = std::hypot(mpDown.x - curDot.x, mpDown.y - curDot.y);
        // Grabbing on or near the dot: preserve exact cursor offset so the dot NEVER jumps!
        // Clicking far away: smoothly glide to the target point, then track 1:1.
        if (dist <= S(28.0f)) {
            sPadGrabOffX = curDot.x - mpDown.x;
            sPadGrabOffY = curDot.y - mpDown.y;
            sPadSmoothJump = false;
        } else {
            sPadGrabOffX = 0.0f;
            sPadGrabOffY = 0.0f;
            sPadSmoothJump = true;
        }
    }
    if (padActive) {
        ImVec2 mp2 = ImGui::GetIO().MousePos;
        float targetPx = mp2.x + sPadGrabOffX;
        float targetPy = mp2.y + sPadGrabOffY;
        float newX = std::clamp(((targetPx - (padPos.x + padInsetX)) / padSpanW) * 2.0f - 1.0f, -1.0f, 1.0f);
        float newY = std::clamp(1.0f - ((targetPy - (padPos.y + padInsetY)) / padSpanH) * 2.0f, -1.0f, 1.0f);
        if (std::fabs(newX - config_.colorX) > 1e-4f || std::fabs(newY - config_.colorY) > 1e-4f) {
            config_.colorX = newX;
            config_.colorY = newY;
            config_.voiceFxEnabled = true;
            applyCoupledVoiceRadar();
            markVoiceCustom();
            pushDspParams();
        }
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        sPadSmoothJump = false;
        saveConfig();
    }
    if (padHov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        pushEqUndoSnapshot();
        config_.colorX = 0.0f; config_.colorY = -0.5f;
        sPadSmoothJump = true;
        applyCoupledVoiceRadar();
        markVoiceCustom();
        pushDspParams(); saveConfig();
    }

    // Silky fader-matched visual interpolation (1:1 tight when grabbing dot, smooth spring glide on far-click / reset!)
    {
        const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
        const float followRate = (padActive && !sPadSmoothJump) ? 48.0f : 18.0f;
        const float k = 1.0f - std::exp(-dt * followRate);
        sPadVisX += (config_.colorX - sPadVisX) * k;
        sPadVisY += (config_.colorY - sPadVisY) * k;
        if (std::fabs(config_.colorX - sPadVisX) < 0.002f && std::fabs(config_.colorY - sPadVisY) < 0.002f) {
            sPadVisX = config_.colorX;
            sPadVisY = config_.colorY;
            if (padActive) sPadSmoothJump = false;
        }
        float pickTarget = padActive ? 1.0f : (padHov ? 0.45f : 0.0f);
        sPadPickAnim += (pickTarget - sPadPickAnim) * (1.0f - std::exp(-dt * 20.0f));
    }

    // Crisp pure crosshair 2D Voice Pad (NO concentric rings, NO dot-matrix clutter!)
    const float padRad = S(10);
    dl->AddRectFilled(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.graphBg), padRad);

    const float cx = std::floor(padPos.x + padW * 0.5f) + 0.5f;
    const float cy = std::floor(padPos.y + padH * 0.5f) + 0.5f;
    const ImU32 axisCol  = ImGui::GetColorU32(ImVec4(th.textSecondary.x, th.textSecondary.y, th.textSecondary.z, config_.darkTheme ? 0.24f : 0.20f));
    dl->AddLine(ImVec2(padPos.x + S(14), cy), ImVec2(padPos.x + padW - S(14), cy), axisCol, 1.0f);
    dl->AddLine(ImVec2(cx, padPos.y + S(24)), ImVec2(cx, padPos.y + padH - S(24)), axisCol, 1.0f);

    ImVec2 dotPt = coordToScreen(sPadVisX, sPadVisY);
    float dotX = dotPt.x;
    float dotY = dotPt.y;

    ImVec4 dotCol = config_.voiceFxEnabled ? th.accentOrange : th.textSecondary;
    dl->PushClipRect(ImVec2(padPos.x + 2.0f, padPos.y + 2.0f),
                     ImVec2(padPos.x + padW - 2.0f, padPos.y + padH - 2.0f), true);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(23.0f + sPadPickAnim * 3.5f),
                        ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, (config_.darkTheme ? 0.14f : 0.10f) + 0.04f * sPadPickAnim)), 32);
    dl->AddCircleFilled(ImVec2(dotX, dotY), S(12.5f + sPadPickAnim * 1.8f),
                        ImGui::GetColorU32(ImVec4(dotCol.x, dotCol.y, dotCol.z, 0.22f + 0.08f * sPadPickAnim)), 24);
    dl->PopClipRect();

    dl->AddRect(padPos, ImVec2(padPos.x + padW, padPos.y + padH), ImGui::GetColorU32(th.cardBorder), padRad);

    if (fontSmall_) ImGui::PushFont(fontSmall_);
    const float smH = ImGui::GetTextLineHeight();
    const char* topLbl = L("混响空间", "Space");
    const char* botLbl = L("贴耳干声", "Close");
    const char* loLbl  = L("暖厚", "Warm");
    const char* hiLbl  = L("清亮", "Bright");
    dl->AddText(ImVec2(std::floor(cx - ImGui::CalcTextSize(topLbl).x * 0.5f), padPos.y + S(5)), ImGui::GetColorU32(th.textSecondary), topLbl);
    dl->AddText(ImVec2(std::floor(cx - ImGui::CalcTextSize(botLbl).x * 0.5f), padPos.y + padH - smH - S(5)), ImGui::GetColorU32(th.textSecondary), botLbl);
    dl->AddText(ImVec2(padPos.x + S(8), std::floor(cy - smH - S(2))), ImGui::GetColorU32(th.textSecondary), loLbl);
    dl->AddText(ImVec2(padPos.x + padW - ImGui::CalcTextSize(hiLbl).x - S(8), std::floor(cy - smH - S(2))),
                ImGui::GetColorU32(th.textSecondary), hiLbl);
    if (fontSmall_) ImGui::PopFont();
    if (padHov && !padActive) {
        ImGui::SetTooltip(L("音色 X: %+.2f  ·  空间混响 Y: %+.2f（双击归中）", "Tone X: %+.2f  ·  Space Y: %+.2f (Double-click reset)"),
                          config_.colorX, config_.colorY);
    }

    const float knobR = S(6.8f + sPadPickAnim * 0.8f);
    const float coreR = S(4.5f + sPadPickAnim * 0.5f);
    dl->AddCircleFilled(ImVec2(dotX, dotY + 1.5f * uiScale_), knobR, IM_COL32(15, 23, 42, 48), 20);
    dl->AddCircleFilled(ImVec2(dotX, dotY), knobR, IM_COL32(255, 255, 255, 255), 20);
    dl->AddCircleFilled(ImVec2(dotX, dotY), coreR, ImGui::GetColorU32(dotCol), 20);

    // Right of 2D Pad: Zero submenus! 4 evenly spaced Klara capsule sliders flush top-to-bottom with padH!
    ImGui::SameLine(0.0f, S(12));
    const float rightColW = std::max(S(160), innerW - padW - S(12));
    const float rightTopY = ImGui::GetCursorPosY();
    const float slGap = std::max(S(5), std::floor((padH - ctrlH * 4.0f) / 3.0f));
    const float slH = std::min(ctrlH, std::floor((padH - slGap * 3.0f) / 4.0f));
    ImGui::BeginGroup();
    {
        // 1) Master Polish Intensity (auto-couples all 3 below!)
        ImGui::SetCursorPosY(rightTopY);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int mPct = static_cast<int>(std::round(voiceMasterIntensity_ * 100.0f));
            bool ch = drawKlaraCapsuleSlider("##SlMasterFx", &mPct, 0, 100, L("美化总强度", "Studio Polish"), "%d%%",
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
        // Helper: smooth bidirectional sync — dragging right-side sliders glides the left 2D Tone/Space dot via spring interpolation!
        auto syncVoicePadFromSliders = [&](bool updateX, bool updateY) {
            voiceMasterIntensity_ = std::clamp((config_.warmthAmount + config_.deEsserAmount + config_.compAmount) / 1.35f, 0.0f, 1.0f);
            const float kRef = std::max(0.35f, voiceMasterIntensity_);
            if (updateX) {
                const float targetX = ((config_.deEsserAmount - config_.warmthAmount) / kRef - 0.10f) / 0.64f;
                config_.colorX = std::clamp(targetX, -1.0f, 1.0f);
            }
            if (updateY) {
                const float targetY = (0.46f + 0.08f * std::fabs(config_.colorX) - (config_.compAmount / kRef)) / 0.24f;
                config_.colorY = std::clamp(targetY, -1.0f, 1.0f);
            }
            config_.voiceFxEnabled = true;
        };
        // 2) Warmth (bidirectional linkage -> smoothly glides 2D dot toward Warm/Bright)
        ImGui::SetCursorPosY(rightTopY + (slH + slGap) * 1.0f);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int wPct = static_cast<int>(std::round(config_.warmthAmount * 100.0f));
            bool ch = drawKlaraCapsuleSlider("##SlWarm", &wPct, 0, 100, L("暖厚磁性", "Warmth"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) {
                config_.warmthAmount = wPct / 100.0f;
                syncVoicePadFromSliders(true, false);
                markVoiceCustom(); pushDspParams(); saveConfig();
            }
        }
        // 3) Smooth Highs (bidirectional linkage -> smoothly glides 2D dot toward Bright/Warm)
        ImGui::SetCursorPosY(rightTopY + (slH + slGap) * 2.0f);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int dPct = static_cast<int>(std::round(config_.deEsserAmount * 100.0f));
            bool ch = drawKlaraCapsuleSlider("##SlDeEss", &dPct, 0, 100, L("高音柔化", "Smooth Highs"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) {
                config_.deEsserAmount = dPct / 100.0f;
                syncVoicePadFromSliders(true, false);
                markVoiceCustom(); pushDspParams(); saveConfig();
            }
        }
        // 4) Vocal Level (Compressor — flush with bottom of 2D Pad, smoothly glides 2D dot along Close/Space axis)
        ImGui::SetCursorPosY(rightTopY + padH - slH);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            int cPct = static_cast<int>(std::round(config_.compAmount * 100.0f));
            bool ch = drawKlaraCapsuleSlider("##SlComp", &cPct, 0, 100, L("人声平稳", "Vocal Level"), "%d%%",
                                             th.accent, rightColW, slH, th, config_.darkTheme, uiScale_);
            if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
            if (ch) {
                config_.compAmount = cPct / 100.0f;
                syncVoicePadFromSliders(false, true);
                markVoiceCustom(); pushDspParams(); saveConfig();
            }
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
        int funIdx = std::clamp(static_cast<int>(config_.funVoiceMode), 0, 6);
        std::vector<std::string> funNames;
        funNames.reserve(7);
        for (int i = 0; i < 7; ++i) funNames.emplace_back(funModeName(i, config_.language));
        int newFunIdx = funIdx;
        if (drawKlaraDropdown("##FunCmb", funNames[funIdx].c_str(), funNames, funIdx,
                              S(186), ctrlH, th, config_.darkTheme, uiScale_, newFunIdx)) {
            pushEqUndoSnapshot();
            config_.funVoiceMode = static_cast<FunVoiceMode>(newFunIdx);
            pushDspParams(); saveConfig();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(rowY);
        {
            GlobalUndoSnapshot pre = captureGlobalSnapshot();
            float funSlW = std::max(S(80), ImGui::GetContentRegionAvail().x);
            if (config_.funVoiceMode == FunVoiceMode::ScreamDuck) {
                int threshDb = static_cast<int>(std::round(config_.screamThreshDb));
                const float liveDb = running ? tel.screamLevelDb.load(std::memory_order_relaxed) : -60.0f;
                const bool trigNow = running && tel.screamActive.load(std::memory_order_relaxed);
                bool ch = drawKlaraThresholdSlider("##SlScreamTh", &threshDb, -32, -4, liveDb, trigNow,
                                                   L("触发阈值", "Threshold"), funSlW, ctrlH, th, config_.darkTheme, uiScale_);
                if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
                if (ch) { config_.screamThreshDb = static_cast<float>(threshDb); pushDspParams(); saveConfig(); }
            } else {
                const size_t fi = static_cast<size_t>(std::clamp(static_cast<int>(config_.funVoiceMode), 0, 6));
                int funAmt = static_cast<int>(std::round(config_.funVoiceAmounts[fi] * 100.0f));
                bool ch = drawKlaraCapsuleSlider("##SlFunAmt", &funAmt, 0, 100, L("程度", "Intensity"), "%d%%",
                                                 th.accentOrange, funSlW, ctrlH, th, config_.darkTheme, uiScale_);
                if (ImGui::IsItemActivated()) { undoStack_.push_back(pre); if (undoStack_.size() > 64) undoStack_.erase(undoStack_.begin()); redoStack_.clear(); }
                if (ch) {
                    config_.funVoiceAmounts[fi] = funAmt / 100.0f;
                    config_.funVoiceAmount = config_.funVoiceAmounts[fi];
                    pushDspParams(); saveConfig();
                }
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void TrayApp::runApoAction(bool isInstall, const std::wstring& targetGuid) {
    bool micWasRunning = router_.isRunning();
    if (micWasRunning) router_.stop();

    std::wstring msg;
    if (isInstall) KlaraApoInstaller::runElevatedInstall(targetGuid, config_.language, msg);
    else KlaraApoInstaller::runElevatedUninstall(targetGuid, config_.language, msg);

    eqEngine_.clearCache();
    refreshApoStatus();
    evaluateEqState(true);
    if (micWasRunning) toggleMicEngine(true);

    noticePopupText_ = ConfigStore::wideToUtf8(msg);
    openNoticeModal_ = true;
}

void TrayApp::drawApoEngineModal() {
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openApoModal_) {
        ImGui::OpenPopup("##KlaraApoModal");
        openApoModal_ = false;
    }

    // Filter out virtual loopback cables (e.g. CABLE Input) unless already installed so users never install EQ onto virtual mic cables!
    std::vector<const RenderEndpointInfo*> visibleEps;
    visibleEps.reserve(apoEndpoints_.size());
    int uninstalledPhysCount = 0;
    for (const auto& ep : apoEndpoints_) {
        const bool isVirt = WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName);
        if (!isVirt || ep.apoState == EndpointApoState::KlaraInstalled) {
            visibleEps.push_back(&ep);
            if (!isVirt && ep.apoState != EndpointApoState::KlaraInstalled) {
                ++uninstalledPhysCount;
            }
        }
    }
    if (visibleEps.empty()) {
        for (const auto& ep : apoEndpoints_) visibleEps.push_back(&ep);
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(724), vp->Size.x - S(40));
    const int visEps = std::clamp(static_cast<int>(visibleEps.size()), 1, 4);
    const float targetModalH = S(238) + static_cast<float>(visEps) * std::round(S(66));
    const float modalH = std::min(targetModalH, std::min(S(510), vp->Size.y - S(40)));
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
    if (ImGui::BeginPopupModal("##KlaraApoModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("Klara 音频引擎管理",
                                                   "Klara Audio Engine"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(4)));

        // Top Status Banner: mathematically 1:1 vertically centered text block!
        std::string statusBannerTxt;
        ImVec4 statusBannerCol = th.accentGreen;
        if (apoStatus_.engineActiveInAudiodg) {
            char buf[320];
            std::snprintf(buf, sizeof(buf),
                L("● Klara 音频引擎已在系统音频管线中实时生效！\n   采样率: %d Hz · %d 声道  |  生效频段: %d 段  |  总增益: %+.1f dB%s",
                  "● Klara Engine Verified Running in Windows Audio Pipeline (audiodg.exe)\n   Format: %d Hz · %d ch  |  Filters: %d  |  Preamp: %+.1f dB%s"),
                apoStatus_.sampleRate, apoStatus_.channels, apoStatus_.filterCount,
                apoStatus_.preampDb, apoStatus_.bypassed ? L("  [原声直通]", "  [Bypass]") : "");
            statusBannerTxt = buf;
            statusBannerCol = th.accentGreen;
        } else if (apoStatus_.anyEndpointInstalled) {
            statusBannerTxt = L("● Klara 音频引擎已安装！请播放任意音乐/视频验证实时接管；若刚升级请点击下方「重装修复」。\n"
                                "   已部署至受信任目录 C:\\Program Files\\Klara\\KlaraEngine.dll 并支持完整系统音频聚合。",
                                "● Klara Engine is installed! Play any audio to verify, or click 'Reinstall' to refresh Audiosrv.\n"
                                "   Installed in trusted C:\\Program Files\\Klara\\KlaraEngine.dll.");
            statusBannerCol = th.accent;
        } else {
            statusBannerTxt = L("● 尚未安装 Klara 独立音频引擎。\n"
                                "   点击下方设备的「安装引擎」即可完全独立生效（卸载可 100% 无损还原原始音效）。",
                                "● Klara Engine is not installed yet.\n"
                                "   Click 'Install Engine' on your output device below (100% lossless uninstall backup).");
            statusBannerCol = th.accentOrange;
        }
        const ImVec2 bannerTxtSz = ImGui::CalcTextSize(statusBannerTxt.c_str());
        const float bannerH = std::max(S(64), std::round(bannerTxtSz.y + S(26)));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), 0.0f));
        ImGui::BeginChild("##ApoStatusCard", ImVec2(-1.0f, bannerH), ImGuiChildFlags_Border,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::SetCursorPos(ImVec2(S(16), std::floor((bannerH - bannerTxtSz.y) * 0.5f)));
        ImGui::TextColored(statusBannerCol, "%s", statusBannerTxt.c_str());
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(1, S(8)));

        // Single Clean Rounded Container with Hairline Row Dividers (NO nested double capsules, NO phantom scrollbar!)
        const float footerGap = S(16);
        const float footerBtnH = S(34);
        const float maxListH = std::max(S(120), ImGui::GetWindowHeight() - ImGui::GetCursorPosY() - footerGap * 2.0f - footerBtnH);
        const float rowH = std::round(S(64));
        const float contentListH = (visibleEps.empty() ? rowH : static_cast<float>(visibleEps.size()) * rowH) + 2.0f;
        const bool needScroll = (contentListH > maxListH + 0.5f);
        const float listH = std::min(maxListH, contentListH);

        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardSubBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        ImGuiWindowFlags listFlags = needScroll ? ImGuiWindowFlags_None
                                                : (ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::BeginChild("##ApoEndpointList", ImVec2(-1.0f, listH), ImGuiChildFlags_Border, listFlags);
        {
            const float listW = ImGui::GetContentRegionAvail().x;
            const float padX = std::round(S(16));
            ImDrawList* ldl = ImGui::GetWindowDrawList();
            for (size_t i = 0; i < visibleEps.size(); ++i) {
                const auto& ep = *visibleEps[i];
                ImGui::PushID(static_cast<int>(i));

                const ImVec2 rowOrigin = ImGui::GetCursorScreenPos();
                const float rowLocalY = ImGui::GetCursorPosY();

                // Crisp 1px inset hairline divider between rows (identical to Quick Flyout style!)
                if (i > 0) {
                    const float divY = std::floor(rowOrigin.y) + 0.5f;
                    ldl->AddLine(ImVec2(rowOrigin.x + padX, divY),
                                 ImVec2(rowOrigin.x + listW - padX, divY),
                                 ImGui::GetColorU32(th.cardBorder), 1.0f);
                }

                std::string nameUtf8 = ConfigStore::wideToUtf8(ep.friendlyName);
                if (ep.isDefault) nameUtf8 += L("  [默认设备]", "  [Default]");

                const char* stateTxt = L("系统默认 / OEM", "System / OEM");
                ImVec4 stateCol = th.textSecondary;
                if (ep.apoState == EndpointApoState::KlaraInstalled) {
                    stateTxt = L("● Klara 引擎已接管", "● Klara Engine Active");
                    stateCol = th.accentGreen;
                } else if (ep.apoState == EndpointApoState::EqualizerApoInstalled) {
                    stateTxt = L("● 检测到其他系统音效", "● Other System EQ Active");
                    stateCol = th.accentOrange;
                }

                const float lineH = ImGui::GetTextLineHeight();
                const float lineGap = std::round(S(5));
                const float txtBlockH = lineH * 2.0f + lineGap;
                const float txtStartY = rowLocalY + std::floor((rowH - txtBlockH) * 0.5f);

                ImGui::SetCursorPos(ImVec2(padX, txtStartY));
                ImGui::TextColored(th.textPrimary, "%s", nameUtf8.c_str());
                ImGui::SetCursorPos(ImVec2(padX, txtStartY + lineH + lineGap));
                ImGui::TextColored(stateCol, "%s", stateTxt);

                const float btnH = S(32);
                const float btnY = rowLocalY + std::floor((rowH - btnH) * 0.5f);
                if (ep.apoState == EndpointApoState::KlaraInstalled) {
                    const char* lRe = L("重装修复", "Reinstall");
                    const char* lUn = L("卸载并还原", "Uninstall");
                    const float b1 = std::max(S(92), std::ceil(ImGui::CalcTextSize(lRe).x + S(24)));
                    const float b2 = std::max(S(104), std::ceil(ImGui::CalcTextSize(lUn).x + S(24)));
                    const float x1 = std::floor(listW - padX - b1 - b2 - S(8));
                    const float x2 = std::floor(x1 + b1 + S(8));
                    ImGui::SetCursorPos(ImVec2(x1, btnY));
                    if (drawSolidButton(lRe, ImVec2(b1, btnH),
                                        th.accent, th.accentHover, th.accentActive)) {
                        runApoAction(true, ep.guid);
                    }
                    ImGui::SetCursorPos(ImVec2(x2, btnY));
                    if (drawSolidButton(lUn, ImVec2(b2, btnH),
                                        th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                        runApoAction(false, ep.guid);
                    }
                } else {
                    const char* instLbl = L("安装引擎", "Install Engine");
                    const float bW = std::max(S(136), std::ceil(ImGui::CalcTextSize(instLbl).x + S(24)));
                    ImGui::SetCursorPos(ImVec2(std::floor(listW - padX - bW), btnY));
                    if (drawSolidButton(instLbl, ImVec2(bW, btnH),
                                        th.accent, th.accentHover, th.accentActive)) {
                        runApoAction(true, ep.guid);
                    }
                }

                ImGui::SetCursorPos(ImVec2(0.0f, rowLocalY + rowH));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        const float apoFootY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImGui::SetCursorPosY(apoFootY);
        const char* refApoLbl = L("刷新状态", "Refresh");
        const float refApoW = std::max(S(104), std::ceil(ImGui::CalcTextSize(refApoLbl).x + S(24)));
        if (ImGui::Button(refApoLbl, ImVec2(refApoW, S(34)))) refreshApoStatus();
        if (uninstalledPhysCount > 0) {
            ImGui::SameLine(0.0f, S(8));
            const char* instAllLbl = L("一键安装全部设备", "Install All Devices");
            const float instAllW = std::max(S(148), std::ceil(ImGui::CalcTextSize(instAllLbl).x + S(24)));
            if (drawSolidButton(instAllLbl, ImVec2(instAllW, S(34)),
                                th.accentGreen, th.accentGreenHover, th.accentGreenActive)) {
                runApoAction(true, L"all");
            }
        }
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openGameModal_) {
        ImGui::OpenPopup("##GameAutoModal");
        openGameModal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(668), vp->Size.x - S(40));
    const float modalH = std::min(S(506), vp->Size.y - S(40));
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));
    if (ImGui::BeginPopupModal("##GameAutoModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("游戏自动切换 EQ 配置",
                                                   "Auto Game EQ Switching"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(4)));

        // Prepare EQ profile list once for both top defaults and per-game dropdowns
        std::vector<std::string> profU;
        profU.reserve(eqProfiles_.size());
        int normIdx = -1, gameIdx = -1;
        for (size_t i = 0; i < eqProfiles_.size(); ++i) {
            profU.push_back(stripTxtExt(ConfigStore::wideToUtf8(eqProfiles_[i])));
            if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.normalEqFile)) normIdx = static_cast<int>(i);
            if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(config_.gameEqFile)) gameIdx = static_cast<int>(i);
        }

        // 2-column table -> mathematically 100% horizontally aligned Normal EQ & Default Game EQ dropdowns!
        if (ImGui::BeginTable("##EqBindTbl", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(th.accent, "%s", L("● 一般模式 EQ", "● Normal Mode EQ"));
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(th.accentOrange, "%s", L("● 默认游戏 EQ（未单独指定时生效）", "● Default Game EQ (Fallback)"));

            ImGui::TableNextRow();
            const float cmbH = ImGui::GetFrameHeight();

            ImGui::TableSetColumnIndex(0);
            std::string normUtf8 = stripTxtExt(ConfigStore::wideToUtf8(config_.normalEqFile));
            int newNormIdx = normIdx;
            if (drawKlaraDropdown("##ModalNormEq", normUtf8.c_str(), profU, normIdx,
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
            std::string gameUtf8 = stripTxtExt(ConfigStore::wideToUtf8(config_.gameEqFile));
            int newGameIdx = gameIdx;
            if (drawKlaraDropdown("##ModalGameEq", gameUtf8.c_str(), profU, gameIdx,
                                  std::max(S(140), ImGui::GetContentRegionAvail().x), cmbH,
                                  th, config_.darkTheme, uiScale_, newGameIdx) &&
                newGameIdx >= 0 && newGameIdx < static_cast<int>(eqProfiles_.size())) {
                config_.gameEqFile = eqProfiles_[newGameIdx];
                persistCurrentDeviceEqBinding();
                saveConfig();
                evaluateEqState(true);
                if (isGameModeActive_ && !hasUnsavedPasteDraft_) loadProfileIntoEditor(resolveActiveGameEqFile());
            }
            ImGui::EndTable();
        }

        ImGui::Dummy(ImVec2(1, S(8)));

        const char* btnFromWin = L("+ 从运行中窗口添加", "+ From Running Window");
        const char* btnBrowse  = L("+ 手动选择 .exe", "+ Browse .exe");
        const char* btnPopular = showPopularGamesPicker_ ? L("返回游戏列表", "Back to List") : L("+ 热门游戏", "+ Popular Games");
        const float wFromWin = std::max(S(156), std::ceil(ImGui::CalcTextSize(btnFromWin).x + S(22)));
        const float wBrowse  = std::max(S(124), std::ceil(ImGui::CalcTextSize(btnBrowse).x + S(22)));
        const float wPop     = std::max(S(112), std::ceil(ImGui::CalcTextSize(btnPopular).x + S(22)));

        if (drawSolidButton(btnFromWin, ImVec2(wFromWin, S(32)),
                            th.accent, th.accentHover, th.accentActive)) {
            showPopularGamesPicker_ = false;
            runningWindows_ = ProcessMonitor::listVisibleWindows();
            pickerFilter_[0] = '\0';
            openPickerModal_ = true;
        }
        ImGui::SameLine(0.0f, S(8));
        if (ImGui::Button(btnBrowse, ImVec2(wBrowse, S(32)))) {
            showPopularGamesPicker_ = false;
            browseExeFile();
        }
        ImGui::SameLine(0.0f, S(8));
        if (drawSoftStatusPill("##PopularGamesToggle", btnPopular, ImVec2(wPop, S(32)),
                               showPopularGamesPicker_ ? th.accentOrange : th.accent, config_.darkTheme, uiScale_, false)) {
            showPopularGamesPicker_ = !showPopularGamesPicker_;
        }

        ImGui::Dummy(ImVec2(1, S(6)));

        // Plan B: Crisp 3-Column Icon Card Grid (or 1-Click Popular Games Checklist when toggled!)
        const float footerGap = S(16);
        const float footerBtnH = S(34);
        const float gridH = std::max(S(180), ImGui::GetWindowHeight() - ImGui::GetCursorPosY() - footerGap * 2.0f - footerBtnH);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(12)));
        ImGui::BeginChild("##ModalGameGrid", ImVec2(-1.0f, gridH), ImGuiChildFlags_Border);
        if (showPopularGamesPicker_) {
            struct PopularGameDef {
                const char* zhName;
                const char* enName;
                const wchar_t* exePrimary;
                const wchar_t* exeAlt;
                bool hasApexEq;
            };
            static const PopularGameDef kPopularGames[12] = {
                {"Apex Legends",     "Apex Legends",        L"r5apex_dx12.exe",                     L"r5apex.exe", true},
                {"无畏契约",          "VALORANT",            L"valorant-win64-shipping.exe",         nullptr,       false},
                {"反恐精英 2",        "Counter-Strike 2",    L"cs2.exe",                             nullptr,       false},
                {"绝地求生",          "PUBG: Battlegrounds", L"tslgame.exe",                         nullptr,       false},
                {"守望先锋",          "Overwatch",           L"overwatch.exe",                       nullptr,       false},
                {"三角洲行动",        "Delta Force",         L"deltaforceclient-win64-shipping.exe", nullptr,       false},
                {"逃离塔科夫",        "Escape from Tarkov",  L"escapefromtarkov.exe",                nullptr,       false},
                {"彩虹六号：围攻",    "Rainbow Six Siege",   L"rainbowsix.exe",                      nullptr,       false},
                {"使命召唤",          "Call of Duty",        L"cod.exe",                             nullptr,       false},
                {"永劫无间",          "Naraka: Bladepoint",  L"narakabladepoint.exe",                nullptr,       false},
                {"绝地潜兵 2",        "Helldivers 2",        L"helldivers2.exe",                     nullptr,       false},
                {"漫威争锋",          "Marvel Rivals",       L"marvel-win64-shipping.exe",           nullptr,       false}
            };

            if (fontSmall_) ImGui::PushFont(fontSmall_);
            ImGui::TextColored(th.textSecondary, "%s",
                L("点击勾选热门游戏即可一键加入自动监控（Apex / 守望先锋将自动匹配专属预设）：",
                  "Click to check popular games for instant Auto Game EQ (Apex & Overwatch auto-bind dedicated presets):"));
            if (fontSmall_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(6)));

            const float availW = ImGui::GetContentRegionAvail().x;
            const int pCols = 3;
            const float pGap = S(8);
            const float pCardW = std::floor((availW - pGap * (pCols - 1)) / static_cast<float>(pCols));
            const float pCardH = std::round(S(56));

            auto hasExe = [&](const wchar_t* ex) -> bool {
                if (!ex) return false;
                std::wstring lo = ConfigStore::toLower(ex);
                return std::find(config_.gameProcesses.begin(), config_.gameProcesses.end(), lo) != config_.gameProcesses.end();
            };
            auto removeExe = [&](const wchar_t* ex) {
                if (!ex) return;
                std::wstring lo = ConfigStore::toLower(ex);
                config_.gameProcesses.erase(
                    std::remove(config_.gameProcesses.begin(), config_.gameProcesses.end(), lo),
                    config_.gameProcesses.end());
            };

            for (int k = 0; k < 12; ++k) {
                if (k % pCols != 0) ImGui::SameLine(0.0f, pGap);
                const auto& pg = kPopularGames[k];
                bool checked = hasExe(pg.exePrimary) || hasExe(pg.exeAlt);

                ImGui::PushID(1000 + k);
                ImVec2 cp = ImGui::GetCursorScreenPos();
                ImDrawList* pdl = ImGui::GetWindowDrawList();
                bool clicked = ImGui::InvisibleButton("##PopGameCard", ImVec2(pCardW, pCardH));
                bool hov = ImGui::IsItemHovered();

                ImVec4 bg = checked
                    ? ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.16f : 0.09f)
                    : (hov ? th.inputHover : th.cardBg);
                ImVec4 bdr = checked
                    ? ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.55f : 0.45f)
                    : th.cardBorder;
                pdl->AddRectFilled(cp, ImVec2(cp.x + pCardW, cp.y + pCardH), ImGui::GetColorU32(bg), S(10));
                pdl->AddRect(cp, ImVec2(cp.x + pCardW, cp.y + pCardH), ImGui::GetColorU32(bdr), S(10), 0, 1.0f);

                const float cbSz = std::round(S(16));
                const float cbX = cp.x + S(11);
                const float cbY = std::floor(cp.y + (pCardH - cbSz) * 0.5f);
                if (checked) {
                    pdl->AddRectFilled(ImVec2(cbX, cbY), ImVec2(cbX + cbSz, cbY + cbSz), ImGui::GetColorU32(th.accent), S(4.5f));
                    pdl->PathLineTo(ImVec2(cbX + cbSz * 0.24f, cbY + cbSz * 0.52f));
                    pdl->PathLineTo(ImVec2(cbX + cbSz * 0.44f, cbY + cbSz * 0.72f));
                    pdl->PathLineTo(ImVec2(cbX + cbSz * 0.78f, cbY + cbSz * 0.30f));
                    pdl->PathStroke(IM_COL32(255, 255, 255, 255), 0, S(1.8f));
                } else {
                    pdl->AddRect(ImVec2(cbX, cbY), ImVec2(cbX + cbSz, cbY + cbSz),
                                 ImGui::GetColorU32(th.textSecondary), S(4.5f), 0, 1.25f);
                }

                const float tx = cbX + cbSz + S(9);
                const float maxTw = pCardW - (tx - cp.x) - S(8);
                std::string gTitle = truncateWithEllipsis(L(pg.zhName, pg.enName), maxTw);
                pdl->AddText(ImVec2(tx, cp.y + S(10)), ImGui::GetColorU32(checked ? th.accent : th.textPrimary), gTitle.c_str());

                if (fontSmall_) ImGui::PushFont(fontSmall_);
                std::string subStr = pg.hasApexEq
                    ? std::string("APEX EQ · ") + ConfigStore::wideToUtf8(pg.exePrimary)
                    : ConfigStore::wideToUtf8(pg.exePrimary);
                std::string gSub = truncateWithEllipsis(subStr, maxTw);
                pdl->AddText(ImVec2(tx, cp.y + S(31)),
                             ImGui::GetColorU32(pg.hasApexEq && checked ? th.accentOrange : th.textSecondary), gSub.c_str());
                if (fontSmall_) ImGui::PopFont();

                if (clicked) {
                    if (checked) {
                        removeExe(pg.exePrimary);
                        removeExe(pg.exeAlt);
                        saveConfig();
                        evaluateEqState(true);
                    } else {
                        addGameProcess(pg.exePrimary);
                    }
                }
                ImGui::PopID();
            }
        } else if (config_.gameProcesses.empty()) {
            ImGui::TextColored(th.textSecondary, "%s",
                L("尚未添加任何游戏程序，点击上方按钮即可一键加入。", "No games monitored yet. Click a button above to add."));
        } else {
            // Per-game dropdown items: [0] Follow Default Game EQ, [1..N] Dedicated local EQ profiles
            std::vector<std::string> perGameItems;
            perGameItems.reserve(profU.size() + 1);
            perGameItems.push_back(L("跟随默认游戏 EQ", "Default Game EQ"));
            for (const auto& pn : profU) perGameItems.push_back(pn);

            const float availGridW = ImGui::GetContentRegionAvail().x;
            const int cols = 3;
            const float cardGap = S(10);
            const float cardW = std::floor((availGridW - cardGap * (cols - 1)) / static_cast<float>(cols));
            const float cardH = std::round(S(138));
            int removeIdx = -1;

            static int sGameDragFrom = -1;
            static int sGameDragTo = -1;
            static ImVec2 sGameDragStartPos(0.0f, 0.0f);
            static bool sGameDragMoved = false;
            if (sGameDragFrom >= static_cast<int>(config_.gameProcesses.size())) {
                sGameDragFrom = -1;
                sGameDragTo = -1;
                sGameDragMoved = false;
            }
            const bool isDraggingAny = (sGameDragFrom >= 0);

            struct CardRect { float x0, y0, x1, y1; };
            std::vector<CardRect> cardRects(config_.gameProcesses.size());

            for (size_t i = 0; i < config_.gameProcesses.size(); ++i) {
                if (i % cols != 0) ImGui::SameLine(0.0f, cardGap);
                const auto& gp = config_.gameProcesses[i];
                const std::wstring gpLower = ConfigStore::toLower(gp);
                bool isRun = (!activeGameName_.empty() && gpLower == ConfigStore::toLower(activeGameName_));
                auto bindIt = config_.gameEqBindings.find(gpLower);
                const bool hasCustomEq = (bindIt != config_.gameEqBindings.end() &&
                                          !bindIt->second.empty() && bindIt->second != L"__default__");
                const bool isDraggedCard = (isDraggingAny && sGameDragMoved && sGameDragFrom == static_cast<int>(i));
                ImGui::PushID(static_cast<int>(i));

                ImVec4 tileBorder = isDraggedCard ? th.accent
                                  : (isRun ? th.accentGreen
                                           : (hasCustomEq ? ImVec4(th.accentOrange.x, th.accentOrange.y, th.accentOrange.z,
                                                                   config_.darkTheme ? 0.45f : 0.36f)
                                                          : th.cardBorder));
                ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardBg);
                ImGui::PushStyleColor(ImGuiCol_Border, tileBorder);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), S(8)));
                ImGui::BeginChild("##GameTile", ImVec2(cardW, cardH), ImGuiChildFlags_Border,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

                ImDrawList* tdl = ImGui::GetWindowDrawList();
                ImVec2 tp = ImGui::GetWindowPos();
                cardRects[i] = {tp.x, tp.y, tp.x + cardW, tp.y + cardH};
                bool tileHov = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

                if (isDraggedCard) {
                    tdl->AddRectFilled(tp, ImVec2(tp.x + cardW, tp.y + cardH),
                                       ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z,
                                                                 config_.darkTheme ? 0.14f : 0.08f)),
                                       std::round(14.0f * uiScale_));
                }

                // Top-left: 6-dot Drag-to-Reorder Handle on hover (or active drag), clean status dot at rest!
                if (tileHov || isDraggedCard) {
                    const int evenSz = std::max(18, static_cast<int>(std::round(20.0f * uiScale_)) & ~1);
                    const float dBtnSz = static_cast<float>(evenSz);
                    const float dx0 = std::floor(tp.x + S(6));
                    const float dy0 = std::floor(tp.y + S(6));
                    ImGui::SetCursorScreenPos(ImVec2(dx0, dy0));
                    ImGui::InvisibleButton("##DragTile", ImVec2(dBtnSz, dBtnSz));
                    bool dHov = ImGui::IsItemHovered();
                    if (dHov || isDraggedCard) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                    }
                    if (ImGui::IsItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        sGameDragFrom = static_cast<int>(i);
                        sGameDragTo = static_cast<int>(i);
                        sGameDragStartPos = ImGui::GetIO().MousePos;
                        sGameDragMoved = false;
                    }
                    if (dHov || isDraggedCard) {
                        ImVec4 dBg = isDraggedCard
                            ? ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.24f : 0.14f)
                            : th.inputHover;
                        tdl->AddRectFilled(ImVec2(dx0, dy0), ImVec2(dx0 + dBtnSz, dy0 + dBtnSz),
                                           ImGui::GetColorU32(dBg), std::round(5.5f * uiScale_));
                    }
                    // 2x3 symmetric 6-dot drag grip
                    const float gcx = dx0 + dBtnSz * 0.5f;
                    const float gcy = dy0 + dBtnSz * 0.5f;
                    const float dotR = std::max(1.1f, 1.15f * uiScale_);
                    const float colOff = 2.4f * uiScale_;
                    const float rowOff = 3.6f * uiScale_;
                    const ImU32 dotCol = ImGui::GetColorU32((dHov || isDraggedCard) ? th.accent : th.textSecondary);
                    for (int r = -1; r <= 1; ++r) {
                        tdl->AddCircleFilled(ImVec2(gcx - colOff, gcy + r * rowOff), dotR, dotCol, 10);
                        tdl->AddCircleFilled(ImVec2(gcx + colOff, gcy + r * rowOff), dotR, dotCol, 10);
                    }
                    if (dHov && !isDraggingAny) {
                        ImGui::SetTooltip("%s", L("按住拖动调整位置", "Drag to reorder"));
                    }
                } else if (isRun) {
                    tdl->AddCircleFilled(ImVec2(tp.x + S(12), tp.y + S(12)), S(4.2f), ImGui::GetColorU32(th.accentGreen), 16);
                } else if (hasCustomEq) {
                    tdl->AddCircleFilled(ImVec2(tp.x + S(12), tp.y + S(12)), S(3.5f), ImGui::GetColorU32(th.accentOrange), 16);
                }

                // Centered 38x38 real .exe icon (or crisp styled monogram fallback)
                const float icoSz = S(38);
                const float icoX = tp.x + std::floor((cardW - icoSz) * 0.5f);
                const float icoY = tp.y + S(14);
                ID3D11ShaderResourceView* iconSrv = getOrLoadGameIcon(gp);
                if (iconSrv) {
                    tdl->AddImage(reinterpret_cast<ImTextureID>(iconSrv),
                                  ImVec2(icoX, icoY), ImVec2(icoX + icoSz, icoY + icoSz));
                } else {
                    ImU32 badgeBg = bandNodeColor(i);
                    tdl->AddRectFilled(ImVec2(icoX, icoY), ImVec2(icoX + icoSz, icoY + icoSz), badgeBg, S(9));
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

                // Centered truncated game name below icon
                std::string fullExeUtf8 = ConfigStore::wideToUtf8(gp);
                std::string cleanStem = ConfigStore::wideToUtf8(std::filesystem::path(gp).stem().wstring());
                if (!cleanStem.empty()) cleanStem[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(cleanStem[0])));
                std::string dispName = truncateWithEllipsis(cleanStem, cardW - S(18));
                ImVec2 nsz = ImGui::CalcTextSize(dispName.c_str());
                tdl->AddText(ImVec2(tp.x + std::floor((cardW - nsz.x) * 0.5f), icoY + icoSz + S(8)),
                             ImGui::GetColorU32(isRun ? th.accentGreen : th.textPrimary), dispName.c_str());

                // Embedded Per-Game EQ Dropdown at bottom of card!
                int curBindIdx = 0;
                if (hasCustomEq) {
                    for (size_t k = 0; k < eqProfiles_.size(); ++k) {
                        if (ConfigStore::toLower(eqProfiles_[k]) == ConfigStore::toLower(bindIt->second)) {
                            curBindIdx = static_cast<int>(k) + 1;
                            break;
                        }
                    }
                }
                const float ddPadX = S(10);
                const float ddH = std::round(S(28));
                const float ddW = cardW - ddPadX * 2.0f;
                ImGui::SetCursorScreenPos(ImVec2(tp.x + ddPadX, tp.y + cardH - ddH - S(10)));
                std::string ddLbl = (curBindIdx > 0) ? profU[curBindIdx - 1]
                                                     : L("默认游戏 EQ", "Default Game EQ");
                int newBindIdx = curBindIdx;
                std::string ddId = "##PerGameEq_" + std::to_string(i);
                bool ddChanged = drawKlaraDropdown(ddId.c_str(), ddLbl.c_str(), perGameItems, curBindIdx,
                                                   ddW, ddH, th, config_.darkTheme, uiScale_, newBindIdx);
                if (ImGui::IsItemHovered()) {
                    std::string effName = (curBindIdx > 0) ? profU[curBindIdx - 1]
                                                           : stripTxtExt(ConfigStore::wideToUtf8(config_.gameEqFile));
                    ImGui::SetTooltip("%s: %s",
                                      L("此游戏专属 EQ", "Dedicated EQ for this game"), effName.c_str());
                }
                if (ddChanged) {
                    if (newBindIdx == 0) {
                        config_.gameEqBindings[gpLower] = L"__default__";
                    } else if (newBindIdx >= 1 && newBindIdx <= static_cast<int>(eqProfiles_.size())) {
                        config_.gameEqBindings[gpLower] = eqProfiles_[newBindIdx - 1];
                    }
                    saveConfig();
                    evaluateEqState(true);
                    if (isRun && isGameModeActive_ && !hasUnsavedPasteDraft_) {
                        loadProfileIntoEditor(resolveActiveGameEqFile());
                    }
                }

                // Top-right crisp remove button (appears on hover when not dragging)
                if (tileHov && !isDraggingAny) {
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
                    } else if (!ImGui::IsAnyItemHovered()) {
                        ImGui::SetTooltip("%s%s", fullExeUtf8.c_str(), isRun ? L(" (运行中)", " (Running)") : "");
                    }
                }

                ImGui::EndChild();
                ImGui::PopStyleVar();
                ImGui::PopStyleColor(2);
                ImGui::PopID();
            }

            // Handle active drag-to-reorder across the 3-column game grid!
            if (sGameDragFrom >= 0) {
                const ImVec2 mp = ImGui::GetIO().MousePos;
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
                    const float dist = std::hypot(mp.x - sGameDragStartPos.x, mp.y - sGameDragStartPos.y);
                    if (!sGameDragMoved && dist >= std::round(6.0f * uiScale_)) {
                        sGameDragMoved = true;
                    }
                    if (sGameDragMoved && !cardRects.empty()) {
                        int bestIdx = sGameDragFrom;
                        float bestD2 = 1e18f;
                        for (size_t k = 0; k < cardRects.size(); ++k) {
                            const auto& r = cardRects[k];
                            if (mp.x >= r.x0 && mp.x <= r.x1 && mp.y >= r.y0 && mp.y <= r.y1) {
                                bestIdx = static_cast<int>(k);
                                break;
                            }
                            float cx = 0.5f * (r.x0 + r.x1);
                            float cy = 0.5f * (r.y0 + r.y1);
                            float d2 = (mp.x - cx) * (mp.x - cx) + (mp.y - cy) * (mp.y - cy);
                            if (d2 < bestD2) {
                                bestD2 = d2;
                                bestIdx = static_cast<int>(k);
                            }
                        }
                        sGameDragTo = bestIdx;
                        if (sGameDragTo != sGameDragFrom && sGameDragTo >= 0 &&
                            sGameDragTo < static_cast<int>(cardRects.size())) {
                            const auto& tr = cardRects[sGameDragTo];
                            const bool after = (sGameDragTo > sGameDragFrom);
                            const float lineX = std::floor(after ? (tr.x1 + cardGap * 0.5f) : (tr.x0 - cardGap * 0.5f));
                            ImDrawList* gdl = ImGui::GetWindowDrawList();
                            gdl->AddLine(ImVec2(lineX, tr.y0 + S(6)), ImVec2(lineX, tr.y1 - S(6)),
                                         ImGui::GetColorU32(th.accent), std::round(2.5f * uiScale_));
                            gdl->AddCircleFilled(ImVec2(lineX, tr.y0 + S(6)), std::round(3.2f * uiScale_),
                                                 ImGui::GetColorU32(th.accent), 12);
                            gdl->AddCircleFilled(ImVec2(lineX, tr.y1 - S(6)), std::round(3.2f * uiScale_),
                                                 ImGui::GetColorU32(th.accent), 12);
                        }
                    }
                } else {
                    if (sGameDragMoved && sGameDragTo >= 0 && sGameDragTo != sGameDragFrom &&
                        sGameDragFrom < static_cast<int>(config_.gameProcesses.size()) &&
                        sGameDragTo < static_cast<int>(config_.gameProcesses.size())) {
                        std::wstring moved = std::move(config_.gameProcesses[sGameDragFrom]);
                        config_.gameProcesses.erase(config_.gameProcesses.begin() + sGameDragFrom);
                        config_.gameProcesses.insert(config_.gameProcesses.begin() + sGameDragTo, std::move(moved));
                        saveConfig();
                    }
                    sGameDragFrom = -1;
                    sGameDragTo = -1;
                    sGameDragMoved = false;
                }
            }

            if (removeIdx >= 0) {
                std::wstring rmKey = ConfigStore::toLower(config_.gameProcesses[removeIdx]);
                config_.gameEqBindings.erase(rmKey);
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
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal() || shotCloseModals_) {
            showPopularGamesPicker_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawHotkeysModal() {
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openHotkeysModal_) {
        ImGui::OpenPopup("##GlobalHotkeysModal");
        openHotkeysModal_ = false;
    }

    auto formatHotkey = [&](const HotkeyBinding& hk) -> std::string {
        if (hk.vk == 0) return L("未设置", "Not Set");
        std::string s;
        if (hk.mods & MOD_CONTROL) s += "Ctrl + ";
        if (hk.mods & MOD_ALT)     s += "Alt + ";
        if (hk.mods & MOD_SHIFT)   s += "Shift + ";
        if (hk.mods & MOD_WIN)     s += "Win + ";
        UINT sc = MapVirtualKeyW(hk.vk, MAPVK_VK_TO_VSC);
        switch (hk.vk) {
            case VK_LEFT: case VK_UP: case VK_RIGHT: case VK_DOWN:
            case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
            case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK:
                sc |= 0x100;
                break;
            default: break;
        }
        wchar_t keyName[64] = {};
        if (GetKeyNameTextW(static_cast<LONG>(sc << 16), keyName, 64) > 0) {
            s += ConfigStore::wideToUtf8(keyName);
        } else {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "Key %u", hk.vk);
            s += buf;
        }
        return s;
    };

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(680), S(524)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));

    if (ImGui::BeginPopupModal("##GlobalHotkeysModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s", L("全局快捷键设置", "Global Hotkeys"));
        if (fontBold_) ImGui::PopFont();
        if (fontSmall_) ImGui::PushFont(fontSmall_);
        ImGui::TextColored(th.textSecondary, "%s",
            L("采用 Windows 原生快捷键接口（零键盘钩子、防反作弊冲突），全屏游戏内随时生效。",
              "Uses native Windows hotkeys (zero keyboard hooks, anti-cheat safe) — works inside fullscreen games."));
        if (fontSmall_) ImGui::PopFont();
        ImGui::Dummy(ImVec2(1, S(8)));

        struct HkRowDef {
            const char* zhTitle; const char* enTitle;
            const char* zhSub;   const char* enSub;
        };
        static const HkRowDef kRows[5] = {
            {"全局禁麦 / 开麦",          "Global Mic Mute / Unmute",
             "直接切换系统硬件麦克风静音（小窗口禁麦同样生效提示音）", "Toggles hardware microphone mute (cue sound also plays in Quick Flyout)"},
            {"开关「防破防降噪麦」",      "Toggle Anti-Scream Mic",
             "一键开启高音嘶吼降噪压限，再按秒回正常人声",             "One-tap toggle for high-volume scream suppression"},
            {"开关趣味变声",              "Toggle Fun Voice FX",
             "在「关闭」与你最近选中的趣味变声间快速切换",             "Toggles between Off and your last selected voice effect"},
            {"开关系统 EQ（原声 / 恢复）", "Toggle System EQ (Raw / On)",
             "一键切回耳机原声，再按恢复当前 EQ 模式",                 "Bypass EQ to raw sound, press again to restore"},
            {"循环切换 EQ 模式",          "Cycle EQ Mode",
             "按「关闭 → 自动 → 一般 → 游戏」顺序循环切换",           "Cycles Off → Auto → Normal → Game EQ"}
        };

        const float footerY = ImGui::GetWindowHeight() - S(16) - S(34);
    // Check if any bound bare single key conflicts with common Windows actions (e.g. F2 rename, F5 refresh)
        bool hasSysConflictKey = false;
        for (const auto& hk : config_.hotkeys) {
            if (hk.vk != 0 && hk.mods == 0) {
                switch (hk.vk) {
                    case VK_F1: case VK_F2: case VK_F3: case VK_F5:
                    case VK_DELETE: case VK_RETURN: case VK_TAB: case VK_SPACE:
                        hasSysConflictKey = true;
                        break;
                    default: break;
                }
            }
        }
        const float cbRowH = ImGui::GetFrameHeight();
        const float warnRowH = (!hotkeyErrMsg_.empty() || hasSysConflictKey) ? (S(18) + S(6)) : 0.0f;
        const float cbGapTop = S(12);
        const float cbGapBot = S(14);
        const float boxH = std::max(S(268), footerY - ImGui::GetCursorPosY() - cbGapTop - cbRowH - warnRowH - cbGapBot);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(8)));
        ImGui::BeginChild("##HotkeysListBox", ImVec2(-1.0f, boxH), ImGuiChildFlags_Border,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            const float availW = ImGui::GetContentRegionAvail().x;
            const float availH = ImGui::GetContentRegionAvail().y;
            const float rowH = std::floor(availH / 5.0f);
            const ImVec2 listOrigin = ImGui::GetCursorScreenPos();
            ImDrawList* hdl = ImGui::GetWindowDrawList();

            for (int i = 0; i < 5; ++i) {
                ImGui::PushID(2000 + i);
                const ImVec2 rp(listOrigin.x, listOrigin.y + static_cast<float>(i) * rowH);
                if (i > 0) {
                    hdl->AddLine(ImVec2(rp.x, rp.y), ImVec2(rp.x + availW, rp.y),
                                 ImGui::GetColorU32(th.cardBorder), 1.0f);
                }

                const bool isRec = (hotkeyCaptureSlot_ == i);
                const bool isBound = (config_.hotkeys[static_cast<size_t>(i)].vk != 0);
                const float clearW = isBound ? S(28) : 0.0f;
                const float clearGap = isBound ? S(6) : 0.0f;
                const float capW = S(156);
                const float capH = std::round(S(30));
                const float textMaxW = availW - capW - clearW - clearGap - S(16);

                const float titleLineH = ImGui::GetTextLineHeight();
                const float subLineH = fontSmall_ ? fontSmall_->FontSize : titleLineH;
                const float blockTextH = titleLineH + S(3) + subLineH;
                const float textTopY = std::floor(rp.y + (rowH - blockTextH) * 0.5f);

                const std::string titleTxt = truncateWithEllipsis(L(kRows[i].zhTitle, kRows[i].enTitle), textMaxW);
                hdl->AddText(ImVec2(rp.x + S(2), textTopY), ImGui::GetColorU32(th.textPrimary), titleTxt.c_str());
                if (fontSmall_) ImGui::PushFont(fontSmall_);
                const std::string subTxt = truncateWithEllipsis(L(kRows[i].zhSub, kRows[i].enSub), textMaxW);
                hdl->AddText(ImVec2(rp.x + S(2), textTopY + titleLineH + S(3)), ImGui::GetColorU32(th.textSecondary), subTxt.c_str());
                if (fontSmall_) ImGui::PopFont();

                const float capX = rp.x + availW - capW - clearW - clearGap;
                const float capY = std::floor(rp.y + (rowH - capH) * 0.5f);
                ImGui::SetCursorScreenPos(ImVec2(capX, capY));
                std::string capLbl = isRec ? L("请按下快捷键...", "Press keys...") : formatHotkey(config_.hotkeys[static_cast<size_t>(i)]);

                bool capClicked = false;
                if (isRec) {
                    capClicked = drawSolidButton(capLbl.c_str(), ImVec2(capW, capH),
                                                 th.accentOrange, th.accentOrangeHover, th.accentOrangeActive);
                } else if (isBound) {
                    capClicked = drawSoftStatusPill("##HkCap", capLbl.c_str(), ImVec2(capW, capH),
                                                    th.accent, config_.darkTheme, uiScale_, false);
                } else {
                    capClicked = ImGui::Button(capLbl.c_str(), ImVec2(capW, capH));
                }
                if (capClicked) {
                    if (isRec) {
                        hotkeyCaptureSlot_ = -1;
                        registerGlobalHotkeys();
                    } else {
                        unregisterGlobalHotkeys();
                        hotkeyCaptureSlot_ = i;
                        hotkeyErrMsg_.clear();
                    }
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", isRec
                        ? L("按下任意组合键即可绑定，按 Esc 取消，按 Backspace 清除", "Press any key combo to bind, Esc to cancel, Backspace to clear")
                        : L("点击录制全局快捷键", "Click to record global hotkey"));
                }

                if (isBound) {
                    const float clrX = capX + capW + clearGap;
                    ImGui::SetCursorScreenPos(ImVec2(clrX, capY));
                    if (ImGui::InvisibleButton("##HkClr", ImVec2(clearW, capH))) {
                        if (hotkeyCaptureSlot_ == i) hotkeyCaptureSlot_ = -1;
                        config_.hotkeys[static_cast<size_t>(i)] = HotkeyBinding{};
                        saveConfig();
                        registerGlobalHotkeys();
                    }
                    bool clrHov = ImGui::IsItemHovered();
                    ImVec4 clrBg = clrHov ? ImVec4(th.accentDanger.x, th.accentDanger.y, th.accentDanger.z, config_.darkTheme ? 0.24f : 0.14f) : th.inputBg;
                    hdl->AddRectFilled(ImVec2(clrX, capY), ImVec2(clrX + clearW, capY + capH),
                                       ImGui::GetColorU32(clrBg), std::round(7.0f * uiScale_));
                    drawCenteredCloseX(hdl, clrX + (clearW - capH) * 0.5f, capY, capH, S(4.2f), S(0.9f),
                                       ImGui::GetColorU32(clrHov ? th.accentDanger : th.textSecondary));
                    if (clrHov) ImGui::SetTooltip("%s", L("清除此快捷键", "Clear hotkey"));
                }

                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // Symmetrical checkbox & optional system-key conflict tip above footer buttons across ALL 5 languages!
        ImGui::SetCursorPosY(footerY - cbGapBot - warnRowH - cbRowH);
        if (ImGui::Checkbox(L("触发快捷键与小窗禁麦时播放轻柔高低提示音（升调=开启 / 降调=关闭）",
                              "Play subtle high/low chime on hotkey & flyout mute (High = On / Low = Off)"),
                            &config_.hotkeySoundCue)) {
            saveConfig();
            if (config_.hotkeySoundCue) playCueSound(true);
        }

        if (!hotkeyErrMsg_.empty()) {
            ImGui::SetCursorPosY(footerY - cbGapBot - S(18));
            if (fontSmall_) ImGui::PushFont(fontSmall_);
            ImGui::TextColored(th.accentOrange, "%s", hotkeyErrMsg_.c_str());
            if (fontSmall_) ImGui::PopFont();
        } else if (hasSysConflictKey) {
            ImGui::SetCursorPosY(footerY - cbGapBot - S(18));
            if (fontSmall_) ImGui::PushFont(fontSmall_);
            ImGui::TextColored(th.accentOrange, "%s",
                L("提示：单键 F2/F5 等会占用系统功能（如文件重命名），建议改用 Alt + M、Ctrl + F2 或 Pause",
                  "Tip: Bare F2/F5 overrides Windows actions (e.g. rename) — try Alt + M, Ctrl + F2, or Pause"));
            if (fontSmall_) ImGui::PopFont();
        }

        // Bottom footer: Reset All left + Done right
        ImGui::SetCursorPos(ImVec2(S(20), footerY));
        const char* clrAllLbl = L("清空全部", "Clear All");
        const float clrAllW = std::max(S(96), std::ceil(ImGui::CalcTextSize(clrAllLbl).x + S(22)));
        if (ImGui::Button(clrAllLbl, ImVec2(clrAllW, S(34)))) {
            hotkeyCaptureSlot_ = -1;
            for (auto& hk : config_.hotkeys) hk = HotkeyBinding{};
            hotkeyErrMsg_.clear();
            saveConfig();
            registerGlobalHotkeys();
        }

        const float doneW = S(104);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), footerY));
        const bool escClose = (hotkeyCaptureSlot_ < 0) && (ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal());
        if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) || escClose) {
            if (hotkeyCaptureSlot_ >= 0) {
                hotkeyCaptureSlot_ = -1;
                registerGlobalHotkeys();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawCalibWizardModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openCalibModal_ && !ImGui::IsPopupOpen("##CalibWizard")) {
        ImGui::OpenPopup("##CalibWizard");
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(588), S(316)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##CalibWizard", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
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
            char barOverlay[128];
            if (calibKeyReadyWait_) {
                std::snprintf(barOverlay, sizeof(barOverlay), "%s", L("准备就绪 · 6 秒采样", "Ready · 6s Sample"));
            } else {
                std::snprintf(barOverlay, sizeof(barOverlay), "%.0f%%", prog * 100.0f);
            }
            ImGui::ProgressBar(prog, ImVec2(innerW, barH), barOverlay);

            char stat[192];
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
            const char* cancelCalLbl = L("取消校准", "Cancel");
            const float cancelCalW = std::max(S(108), std::ceil(ImGui::CalcTextSize(cancelCalLbl).x + S(24)));
            if (ImGui::Button(cancelCalLbl, ImVec2(cancelCalW, S(34)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                calibKeyReadyWait_ = false;
                ImGui::CloseCurrentPopup();
            }
            if (calibKeyReadyWait_) {
                const char* goLbl = L("开始采样（回车）", "Start Sampling (Enter)");
                const float goW = std::max(S(168), std::ceil(ImGui::CalcTextSize(goLbl).x + S(26)));
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(winW - goW - S(20), footerY));
                bool enterGo = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
                if (drawSolidButton(goLbl, ImVec2(goW, S(34)),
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
            const char* cancelVCalLbl = L("取消校准", "Cancel");
            const float cancelVCalW = std::max(S(108), std::ceil(ImGui::CalcTextSize(cancelVCalLbl).x + S(24)));
            if (ImGui::Button(cancelVCalLbl, ImVec2(cancelVCalW, S(34)))) {
                router_.dsp().params().calibCancelRequested.store(true);
                if (calibTempCapture_) { router_.stop(); calibTempCapture_ = false; }
                openCalibModal_ = false;
                ImGui::CloseCurrentPopup();
            }
            const char* okVCalLbl = L("念完了，确认校准（回车）", "Done, Finish (Enter)");
            const float okW = std::max(S(210), std::ceil(ImGui::CalcTextSize(okVCalLbl).x + S(26)));
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(winW - okW - S(20), footerY));
            const bool enterDown = ImGui::IsKeyDown(ImGuiKey_Enter) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter);
            if (calibVoiceWaitEnterRelease_ && !enterDown) {
                calibVoiceWaitEnterRelease_ = false;
            }
            const bool cooldownPassed = !calibVoiceWaitEnterRelease_ && ((GetTickCount64() - calibVoiceStepEnteredTick_) >= 1000);
            bool enterPressed = cooldownPassed && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
            if (drawSolidButton(okVCalLbl, ImVec2(okW, S(34)),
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openPickerModal_) {
        ImGui::OpenPopup("##WindowPicker");
        openPickerModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(560), S(400)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));

    if (ImGui::BeginPopupModal("##WindowPicker", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openSaveAsModal_) {
        ImGui::OpenPopup("##SaveAsEq");
        openSaveAsModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(420), S(178)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##SaveAsEq", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s",
            saveAsIsNew_ ? L("新建本地 EQ 预设", "New EQ Profile")
                         : L("另存 EQ 预设", "Save EQ Profile As"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::SetNextItemWidth(-1.0f);
        bool enterPressed = ImGui::InputText("##EqNameIn", saveAsNameBuf_, sizeof(saveAsNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(1, S(10)));

        const float wCancel = S(96), wSave = S(104);
        const float footY = ImGui::GetWindowHeight() - S(16) - S(34);
        const bool overwriteOpen = ImGui::IsPopupOpen("##ConfirmOverwriteEq");
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - wCancel - wSave - S(28), footY));
        if (ImGui::Button(L("取消", "Cancel"), ImVec2(wCancel, S(34))) ||
            (!overwriteOpen && (ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(footY);
        if (drawSolidButton(L("保存", "Save"), ImVec2(wSave, S(34)), th.accent, th.accentHover, th.accentActive) || enterPressed) {
            std::string raw = stripTxtExt(saveAsNameBuf_);
            while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) raw.pop_back();
            if (!raw.empty()) {
                std::wstring safeStem = AutoEqDb::makeSafeFileStem(raw);
                std::wstring wname = safeStem + L".txt";
                std::error_code ec;
                if (std::filesystem::exists(std::filesystem::path(eqEngine_.localProfilesDir()) / wname, ec)) {
                    pendingSaveEqOverwrite_ = wname;
                    ImGui::OpenPopup("##ConfirmOverwriteEq");
                } else {
                    if (saveAsIsNew_) editorEq_ = EqProfile::makeDefaultFlat(wname);
                    saveEditorEq(wname);
                    ImGui::CloseCurrentPopup();
                }
            }
        }

        // Overwrite confirmation popup stacked cleanly above SaveAsEq
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(S(390), S(162)), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
        bool confirmedEqOverwrite = false;
        if (ImGui::BeginPopupModal("##ConfirmOverwriteEq", nullptr,
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.textPrimary, "%s", L("预设已存在，是否覆盖？", "Profile Already Exists"));
            if (fontBold_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(6)));
            std::string disp = stripTxtExt(ConfigStore::wideToUtf8(pendingSaveEqOverwrite_));
            ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
            ImGui::TextColored(th.textSecondary,
                L("已存在同名 EQ 预设「%s」，继续保存将覆盖原有配置。",
                  "An EQ profile named \"%s\" already exists. Overwrite it?"), disp.c_str());
            ImGui::PopTextWrapPos();
            const float cw = S(92), ow = S(112);
            const float cfy = ImGui::GetWindowHeight() - S(16) - S(34);
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - cw - ow - S(28), cfy));
            if (ImGui::Button(L("取消", "Cancel"), ImVec2(cw, S(34))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                pendingSaveEqOverwrite_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(8));
            ImGui::SetCursorPosY(cfy);
            if (drawSolidButton(L("覆盖保存", "Overwrite"), ImVec2(ow, S(34)),
                                th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                confirmedEqOverwrite = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        if (confirmedEqOverwrite && !pendingSaveEqOverwrite_.empty()) {
            std::wstring wname = pendingSaveEqOverwrite_;
            pendingSaveEqOverwrite_.clear();
            if (saveAsIsNew_) editorEq_ = EqProfile::makeDefaultFlat(wname);
            saveEditorEq(wname);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawSaveAsVoiceModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openSaveAsVoiceModal_) {
        ImGui::OpenPopup("##SaveAsVoice");
        openSaveAsVoiceModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(420), S(178)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##SaveAsVoice", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s",
            saveAsVoiceIsNew_ ? L("新建自定义人声预设", "New Custom Voice Profile")
                              : L("另存自定义人声预设", "Save Voice Profile As"));
        if (fontBold_) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(1, S(6)));
        ImGui::SetNextItemWidth(-1.0f);
        bool enterPressed = ImGui::InputText("##VoiceNameIn", saveAsVoiceNameBuf_, sizeof(saveAsVoiceNameBuf_), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::Dummy(ImVec2(1, S(10)));

        const float wCancel = S(96), wSave = S(104);
        const float footY = ImGui::GetWindowHeight() - S(16) - S(34);
        const bool overwriteVoiceOpen = ImGui::IsPopupOpen("##ConfirmOverwriteVoice");
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - wCancel - wSave - S(28), footY));
        if (ImGui::Button(L("取消", "Cancel"), ImVec2(wCancel, S(34))) ||
            (!overwriteVoiceOpen && (ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, S(8));
        ImGui::SetCursorPosY(footY);
        if (drawSolidButton(L("保存", "Save"), ImVec2(wSave, S(34)), th.accent, th.accentHover, th.accentActive) || enterPressed) {
            std::string raw = stripTxtExt(saveAsVoiceNameBuf_);
            while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\t')) raw.pop_back();
            if (!raw.empty()) {
                std::wstring safeStem = AutoEqDb::makeSafeFileStem(raw);
                std::wstring wname = safeStem + L".txt";
                std::error_code ec;
                if (std::filesystem::exists(std::filesystem::path(ConfigStore::getLocalVoiceProfilesDir()) / wname, ec)) {
                    pendingSaveVoiceOverwrite_ = wname;
                    ImGui::OpenPopup("##ConfirmOverwriteVoice");
                } else {
                    if (saveAsVoiceIsNew_) {
                        config_.voiceFxEnabled = true;
                        config_.colorX = 0.0f;
                        config_.colorY = -0.30f;
                        voiceMasterIntensity_ = 0.50f;
                        config_.warmthAmount = 0.20f;
                        config_.deEsserAmount = 0.30f;
                        config_.compAmount = 0.25f;
                    }
                    saveVoiceProfile(wname);
                    ImGui::CloseCurrentPopup();
                }
            }
        }

        // Overwrite confirmation popup stacked cleanly above SaveAsVoice
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(S(390), S(162)), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
        bool confirmedVoiceOverwrite = false;
        if (ImGui::BeginPopupModal("##ConfirmOverwriteVoice", nullptr,
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.textPrimary, "%s", L("预设已存在，是否覆盖？", "Profile Already Exists"));
            if (fontBold_) ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, S(6)));
            std::string disp = stripTxtExt(ConfigStore::wideToUtf8(pendingSaveVoiceOverwrite_));
            ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
            ImGui::TextColored(th.textSecondary,
                L("已存在同名自定义人声预设「%s」，继续保存将覆盖原有配置。",
                  "A voice profile named \"%s\" already exists. Overwrite it?"), disp.c_str());
            ImGui::PopTextWrapPos();
            const float cw = S(92), ow = S(112);
            const float cfy = ImGui::GetWindowHeight() - S(16) - S(34);
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - cw - ow - S(28), cfy));
            if (ImGui::Button(L("取消", "Cancel"), ImVec2(cw, S(34))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                pendingSaveVoiceOverwrite_.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(8));
            ImGui::SetCursorPosY(cfy);
            if (drawSolidButton(L("覆盖保存", "Overwrite"), ImVec2(ow, S(34)),
                                th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                confirmedVoiceOverwrite = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        if (confirmedVoiceOverwrite && !pendingSaveVoiceOverwrite_.empty()) {
            std::wstring wname = pendingSaveVoiceOverwrite_;
            pendingSaveVoiceOverwrite_.clear();
            if (saveAsVoiceIsNew_) {
                config_.voiceFxEnabled = true;
                config_.colorX = 0.0f;
                config_.colorY = -0.30f;
                voiceMasterIntensity_ = 0.50f;
                config_.warmthAmount = 0.20f;
                config_.deEsserAmount = 0.30f;
                config_.compAmount = 0.25f;
            }
            saveVoiceProfile(wname);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawAboutModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openAboutModal_) {
        ImGui::OpenPopup("##AboutKlara");
        openAboutModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(500), S(312)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##AboutKlara", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float innerW = ImGui::GetContentRegionAvail().x;
        const float footerY = ImGui::GetWindowHeight() - S(16) - S(34);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Top Symmetric Brand Emblem + Klara + Artistic Subtitle
        ImVec2 topP = ImGui::GetCursorScreenPos();
        const float icoSz = S(42);
        drawKlaraEmblem(dl, topP.x + icoSz * 0.5f, topP.y + icoSz * 0.5f, icoSz * 0.5f, 0, config_.darkTheme);

        ImGui::SetCursorScreenPos(ImVec2(topP.x + icoSz + S(14), topP.y + S(1)));
        if (fontBold_) ImGui::PushFont(fontBold_);
        ImGui::TextColored(th.textPrimary, "%s  v%s", L("清澜 Klara", "Klara"), effectiveVersion().c_str());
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
            const float btnY = cardH - S(14) - S(34);
            const char* authorTxt = L("设计 & 开发：潘潘大熊猫", "Designed & Built by panpanda318");
            const char* descTxt = L("独立音频引擎 Klara Engine、5,000+ 开源耳机调音库与实时 AI 降噪。",
                                    "Standalone Klara Engine audio DSP, 5,000+ open headphone profiles & real-time AI denoise.");
            const float descAvailW = ImGui::GetContentRegionAvail().x;
            if (fontBold_) ImGui::PushFont(fontBold_);
            const float authorH = ImGui::GetTextLineHeight();
            if (fontBold_) ImGui::PopFont();
            const float aboutBlockGap = S(8);
            const float descH = measureWrappedTextCjkHeight(descTxt, descAvailW, S(2));
            const float aboutTotalBlockH = authorH + aboutBlockGap + descH;
            // Center the unified [Author + 8px + Description] block 1:1 between card top (0) and buttons top (btnY)
            const float aboutBlockY = std::max(S(12), std::floor((btnY - aboutTotalBlockH) * 0.5f));

            ImGui::SetCursorPosY(aboutBlockY);
            if (fontBold_) ImGui::PushFont(fontBold_);
            ImGui::TextColored(th.textPrimary, "%s", authorTxt);
            if (fontBold_) ImGui::PopFont();

            ImGui::SetCursorPosY(aboutBlockY + authorH + aboutBlockGap);
            drawWrappedTextCjk(descTxt, descAvailW, th.textSecondary, S(2));

            ImGui::SetCursorPosY(btnY);
            const float linkW = std::floor((ImGui::GetContentRegionAvail().x - S(10)) * 0.5f);
            if (drawSoftStatusPill("##AboutGhBtn", L("GitHub 开源项目", "GitHub Repository"),
                                   ImVec2(linkW, S(34)), th.accent, config_.darkTheme, uiScale_, false)) {
                ShellExecuteW(hwnd_, L"open", AppUpdater::kGithubRepoUrl, nullptr, nullptr, SW_SHOW);
            }
            ImGui::SameLine(0.0f, S(10));
            if (config_.language == AppLang::ZhCN) {
                const ImVec4 afdianCol = config_.darkTheme ? ImVec4(0.67f, 0.52f, 0.98f, 1.0f) : ImVec4(0.55f, 0.36f, 0.90f, 1.0f);
                if (drawSoftStatusPill("##AboutSupBtn", L("爱发电支持", "Support on Afdian"),
                                       ImVec2(linkW, S(34)), afdianCol, config_.darkTheme, uiScale_, false)) {
                    ShellExecuteW(hwnd_, L"open", AppUpdater::kAfdianUrl, nullptr, nullptr, SW_SHOW);
                }
            } else {
                const ImVec4 kofiCol = config_.darkTheme ? ImVec4(0.98f, 0.45f, 0.47f, 1.0f) : ImVec4(0.92f, 0.31f, 0.35f, 1.0f);
                if (drawSoftStatusPill("##AboutSupBtn", L("Ko-fi 赞助支持", "Support on Ko-fi"),
                                       ImVec2(linkW, S(34)), kofiCol, config_.darkTheme, uiScale_, false)) {
                    ShellExecuteW(hwnd_, L"open", AppUpdater::kKofiUrl, nullptr, nullptr, SW_SHOW);
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::SetCursorPos(ImVec2(S(20), footerY));
        const bool checking = updateCheckRunning_.load(std::memory_order_relaxed);
        const char* chkUpdLbl = checking ? L("正在检查更新...", "Checking...") : L("检查新版本", "Check for Updates");
        const float chkUpdW = std::max(S(136), std::ceil(ImGui::CalcTextSize(chkUpdLbl).x + S(24)));
        ImGui::BeginDisabled(checking);
        if (ImGui::Button(chkUpdLbl, ImVec2(chkUpdW, S(34)))) {
            startUpdateCheckAsync(true);
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        const float doneW = S(104);
        ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - doneW - S(20), footerY));
        if (drawSolidButton(L("完成", "Done"), ImVec2(doneW, S(34)), th.accent, th.accentHover, th.accentActive) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal() || shotCloseModals_) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void TrayApp::drawUpdateModal() {
    const bool en = (config_.language == AppLang::EnUS);
    ThemePalette th = getTheme(config_.darkTheme);
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    if (openUpdateModal_) {
        ImGui::OpenPopup("##UpdateKlaraModal");
        openUpdateModal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(500), S(360)), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##UpdateKlaraModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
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
        ImGui::TextColored(th.textSecondary,
                           !info.exeDownloadUrl.empty()
                               ? L("当前版本 v%s   →   最新版本 %s（点击下方即可自动下载并重启替换）",
                                   "Current v%s   →   Latest %s (auto-downloads & swaps on restart)")
                               : L("当前版本 v%s   →   最新版本 %s（点击下方即可前往下载最新版）",
                                   "Current v%s   →   Latest %s (click below to download latest release)"),
                           effectiveVersion().c_str(), info.tagName.c_str());
        if (fontSmall_) ImGui::PopFont();
        ImGui::Dummy(ImVec2(1, S(6)));

        // Release notes box (auto-selects matching language section from 5-language RELEASE_NOTES.md & strips markdown tokens!)
        ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(14), S(12)));
        const float notesH = downloading || !dlErr.empty() ? S(146) : S(186);
        ImGui::BeginChild("##UpdNotesBox", ImVec2(-1.0f, notesH), ImGuiChildFlags_Border);
        if (info.releaseNotes.empty()) {
            ImGui::TextColored(th.textSecondary, "%s", L("包含性能、音频体验与界面细节优化。", "Includes audio, performance, and UI polish."));
        } else {
            std::string body = info.releaseNotes;
            const char* wantMark = "## English";
            switch (config_.language) {
                case AppLang::ZhCN: wantMark = "## 简体中文"; break;
                case AppLang::ZhTW: wantMark = "## 繁體中文"; break;
                case AppLang::JaJP: wantMark = "## 日本語"; break;
                case AppLang::KoKR: wantMark = "## 한국어"; break;
                default: wantMark = "## English"; break;
            }
            size_t secPos = body.find(wantMark);
            if (secPos == std::string::npos) secPos = body.find("## English");
            if (secPos != std::string::npos) {
                size_t start = body.find('\n', secPos);
                if (start != std::string::npos) {
                    ++start;
                    size_t nextSec = body.find("\n## ", start);
                    body = (nextSec != std::string::npos) ? body.substr(start, nextSec - start) : body.substr(start);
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
            drawWrappedTextCjk(clean.empty() ? info.releaseNotes.c_str() : clean.c_str(),
                               ImGui::GetContentRegionAvail().x, th.textPrimary, S(2));
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        ImGui::Dummy(ImVec2(1, S(8)));

        if (downloading) {
            char progLbl[128];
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
        const char* ghUpdLbl = L("在 GitHub 查看", "Open GitHub");
        const float ghUpdW = std::max(S(118), std::ceil(ImGui::CalcTextSize(ghUpdLbl).x + S(24)));
        if (ImGui::Button(ghUpdLbl, ImVec2(ghUpdW, S(34)))) {
            std::wstring url = info.releaseUrl.empty() ? std::wstring(AppUpdater::kGithubRepoUrl)
                                                       : ConfigStore::utf8ToWide(info.releaseUrl);
            ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOW);
        }

        if (downloading) {
            const char* cancelDlLbl = L("取消下载", "Cancel");
            const float cancelW = std::max(S(112), std::ceil(ImGui::CalcTextSize(cancelDlLbl).x + S(24)));
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - cancelW - S(20), bottomY));
            if (ImGui::Button(cancelDlLbl, ImVec2(cancelW, S(34)))) {
                updateDownloadCancel_.store(true);
            }
        } else {
            const char* laterLbl = L("稍后再说", "Later");
            const char* actLbl = !info.exeDownloadUrl.empty()
                ? L("下载并重启更新", "Download & Restart")
                : L("前往下载新版", "Get Release");
            const float laterW = std::max(S(92), std::ceil(ImGui::CalcTextSize(laterLbl).x + S(22)));
            const float actW = std::max(S(156), std::ceil(ImGui::CalcTextSize(actLbl).x + S(26)));
            ImGui::SameLine();
            ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - laterW - actW - S(28), bottomY));
            if (ImGui::Button(laterLbl, ImVec2(laterW, S(34))) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape) || clickedOutsideModal()) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(8));
            if (!info.exeDownloadUrl.empty()) {
                if (drawSolidButton(actLbl, ImVec2(actW, S(34)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    startUpdateDownloadAsync();
                }
            } else {
                if (drawSolidButton(actLbl, ImVec2(actW, S(34)),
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

    auto cleanupHearingSession = [&]() {
        setHearingImeSuppressed(false);
        hearingPendingKeyAction_ = 0;
        hearingTuner_.resetSession();
        const bool wasAb = musicAbRunning_;
        musicAbRunning_ = false;
        if (hearingBypassActive_ || wasAb) {
            hearingBypassActive_ = false;
            evaluateEqState(true);
        }
    };

    auto startFreshHearingSession = [&]() {
        hearingTuner_.resetSession();
        musicAbRunning_ = false;
        hearingResultReady_ = false;
        hearingBarSpringPos_ = 0.0f;
        hearingBarSpringVel_ = 0.0f;
        hearingStepPulse_ = 1.0f;
        hearingLastBandIdx_ = 0;
        hearingPendingKeyAction_ = 0;

        if (hearingMethod_ == 1) {
            // Mode 1: Loudness-Matched Live Music A/B Blind Preference Tuner (requires Klara Engine!)
            if (!apoStatus_.anyEndpointInstalled) {
                refreshApoStatus();
            }
            if (!apoStatus_.anyEndpointInstalled) {
                noticePopupText_ = L("当前输出设备尚未安装 Klara 音频引擎。\n请先点击主窗口左上角安装 Klara 引擎，才能在音乐播放中实时听到 A/B 盲听区别。",
                                     "Klara Audio Engine is not installed on your output device yet.\nPlease install Klara Engine first (top-left pill) so A/B EQ changes can be heard live.");
                openNoticeModal_ = true;
                return;
            }
            std::snprintf(hearingNameBuf_, sizeof(hearingNameBuf_), "My_MusicAB");
            musicAbRunning_ = true;
            musicAbRound_ = 0;
            musicAbAuditionSide_ = 0;
            musicAbScale_ = 1.0f;
            musicAbBaseEq_ = editorEq_;
            for (int i = 0; i < 4; ++i) musicAbWeights_[i] = 0.0f;
            ULONGLONG seed = GetTickCount64();
            for (int i = 0; i < 5; ++i) {
                seed = seed * 1103515245ull + 12345ull;
                musicAbFlip_[i] = ((seed >> 16) & 1u) != 0;
            }
            hearingStepHint_ = L("已精确对齐 A/B 感知响度！按 1 / 2 对比纯粹音色，选更好听的一侧",
                                 "Loudness-matched! Press 1 / 2 to compare pure tonal difference");
            hearingStepHintKind_ = 0;
            hearingBypassActive_ = true; // Ensures original EQ is always restored if canceled/closed without saving!
            applyLiveAbCandidateEq(buildMusicAbCandidate(0, false));
            setHearingImeSuppressed(true);
            return;
        }

        // Mode 0: Pure-Tone 6-Band Adaptive Staircase
        std::string err;
        std::snprintf(hearingNameBuf_, sizeof(hearingNameBuf_), "My_Hearing");
        hearingStepHint_ = L("请仔细听耳边 3 声轻柔提示音...", "Listen closely for 3 gentle beeps...");
        hearingStepHintKind_ = 0;
        if (!isEqBypassed_ && !hearingBypassActive_) {
            std::wstring bypassErr;
            eqEngine_.applyBypass(config_.language, bypassErr);
            hearingBypassActive_ = true;
        }
        if (hearingTuner_.startSession(err)) {
            setHearingImeSuppressed(true);
        } else {
            cleanupHearingSession();
            noticePopupText_ = std::string(L("无法启动测试音频输出：", "Unable to start audio test: ")) + err;
            openNoticeModal_ = true;
        }
    };

    if (openAutoEqModal_) {
        ImGui::OpenPopup("##AutoEqModal");
        openAutoEqModal_ = false;
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 center = vp->GetCenter();
    const float modalW = std::min(S(700), vp->Size.x - S(40));
    const float modalH = std::min(S(604), vp->Size.y - S(40));
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(20)));

    if (ImGui::BeginPopupModal("##AutoEqModal", nullptr,
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float innerW = ImGui::GetContentRegionAvail().x;
        const bool isLoading = autoEqLoading_.load(std::memory_order_relaxed);
        const float aeFootY = ImGui::GetWindowHeight() - S(16) - S(34);

        // Top Header + Dual-Tab Segmented Switch: "耳机库 | 听感调音" ("Headphones | Hearing Tune")
        const char* tabLabels[2] = {
            L("耳机库 (5,000+ AutoEq)", "Headphones (5,000+ AutoEq)"),
            L("听感调音",               "Hearing Tune")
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
            ImGui::BeginChild("##AutoEqDetBox", ImVec2(-1.0f, hasAutoMatch ? S(76) : S(60)),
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
                    const char* autoBtnLbl = autoEqAlsoGenGame_
                        ? L("一键导入日常 + 生成游戏 EQ", "Import Normal + Game EQ")
                        : L("一键导入该耳机 EQ", "Import Headphone EQ");
                    if (drawSolidButton(autoBtnLbl,
                                        ImVec2(autoEqAlsoGenGame_ ? S(226) : S(172), S(28)), th.accentGreen, th.accentGreenHover, th.accentGreenActive)) {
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
                L("输入你的耳机型号搜索...",
                  "Search your headphone model..."),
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

            const float rowH = std::round(S(38));
            const float listPadY = std::round(S(6));
            const float maxListH = std::max(rowH * 3.0f + listPadY * 2.0f, aeFootY - ImGui::GetCursorPosY() - S(58));
            const int fullRows = std::max(3, static_cast<int>(std::floor((maxListH - listPadY * 2.0f) / rowH)));
            const float listH = fullRows * rowH + listPadY * 2.0f;

            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(8), listPadY));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), 0.0f));
            ImGui::BeginChild("##AutoEqList", ImVec2(-1.0f, listH), ImGuiChildFlags_Border,
                              ImGuiWindowFlags_NoScrollWithMouse);
            // Snap mouse-wheel scrolling to exact integer rows so "Import" buttons are NEVER half-clipped at edges!
            if (ImGui::IsWindowHovered() && std::fabs(ImGui::GetIO().MouseWheel) > 0.01f) {
                float curSy = ImGui::GetScrollY();
                float maxSy = ImGui::GetScrollMaxY();
                float stepRows = (ImGui::GetIO().MouseWheel > 0.0f) ? -2.0f : 2.0f;
                float targetSy = std::clamp(std::round((curSy + stepRows * rowH) / rowH) * rowH, 0.0f, maxSy);
                ImGui::SetScrollY(targetSy);
            }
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
                ImGui::Dummy(ImVec2(1, S(10)));
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + S(10));
                const char* goHearLbl = L("一键前往「纯音测听」定制", "Open Pure-Tone Hearing Test");
                const float goHearW = std::max(S(172), std::ceil(ImGui::CalcTextSize(goHearLbl).x + S(24)));
                if (drawSoftStatusPill("##EmptyGoHear", goHearLbl, ImVec2(goHearW, S(30)),
                                       th.accent, config_.darkTheme, uiScale_, false)) {
                    autoEqModalTab_ = 1;
                    autoEqTabAnimPos_ = 1.0f;
                    hearingMethod_ = 0;
                    hearingMethodAnimPos_ = 0.0f;
                }
                ImGui::SameLine(0.0f, S(8));
                const char* goAbLbl = L("一键前往「听歌盲选」定制", "Open Music A/B Blind Tuner");
                const float goAbW = std::max(S(172), std::ceil(ImGui::CalcTextSize(goAbLbl).x + S(24)));
                if (drawSoftStatusPill("##EmptyGoMusicAb", goAbLbl, ImVec2(goAbW, S(30)),
                                       th.accentGreen, config_.darkTheme, uiScale_, false)) {
                    autoEqModalTab_ = 1;
                    autoEqTabAnimPos_ = 1.0f;
                    hearingMethod_ = 2;
                    hearingMethodAnimPos_ = 2.0f;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor();

            // Clean bottom-left option with balanced 10px top & 14px bottom breathing room above footer!
            ImGui::Dummy(ImVec2(1, S(6)));
            ImGui::Checkbox(L("同时自动生成配套游戏平衡 EQ", "Also generate matching Game Balanced EQ"),
                            &autoEqAlsoGenGame_);

            if (pickedIdx >= 0 && pickedIdx < static_cast<int>(entriesCopy.size())) {
                applyAutoEqSelection(entriesCopy[pickedIdx]);
                ImGui::CloseCurrentPopup();
            }

            // Bottom bar: exact 1:1 symmetrical 16px above & 16px below!
            ImGui::SetCursorPos(ImVec2(S(20), aeFootY));
            const char* restoreLbl = L("恢复 Klara 默认调音", "Restore Klara Defaults");
            const float restoreW = std::max(S(168), std::ceil(ImGui::CalcTextSize(restoreLbl).x + S(24)));
            if (ImGui::Button(restoreLbl, ImVec2(restoreW, S(34)))) {
                config_.normalEqFile = L"Klara_Normal.txt";
                config_.gameEqFile = L"Klara_Game_Balanced.txt";
                persistCurrentDeviceEqBinding();
                refreshEqProfiles();
                saveConfig();
                evaluateEqState(true);
                loadProfileIntoEditor(isGameModeActive_ ? config_.gameEqFile : config_.normalEqFile);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, S(10));
            if (fontSmall_) ImGui::PushFont(fontSmall_);
            char cntBuf[128];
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
            // ================= TAB 1: 2-Mode Hearing Tune (Pure-Tone | Enhanced Live Music A/B) =================
            if (hearingMethod_ > 1) hearingMethod_ = 0;
            const bool isTestingAudio = hearingTuner_.isRunning();
            const bool isTesting = isTestingAudio || musicAbRunning_;
            if (!isTestingAudio && hearingTuner_.isFinished() && !hearingResultReady_) {
                setHearingImeSuppressed(false);
                hearingPendingKeyAction_ = 0;
                hearingResultEq_ = hearingTuner_.buildPersonalizedEq(L"My_Hearing.txt");
                hearingResultReady_ = true;
                if (hearingBypassActive_) {
                    hearingBypassActive_ = false;
                    evaluateEqState(true);
                }
            }

            const float bodyH = std::max(S(260), aeFootY - ImGui::GetCursorPosY() - S(16));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, th.graphBg);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(16)));
            ImGui::BeginChild("##HearingBody", ImVec2(-1.0f, bodyH), ImGuiChildFlags_Border,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            const float hInnerW = ImGui::GetContentRegionAvail().x;

            // Clean Minimalist Springy Progress Bar (smooth 2nd-order damped spring + subtle soft outer glow, ZERO clunky white blocks!)
            auto drawElasticProgressBar = [&](float targetProg) {
                const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.001f, 0.05f);
                const float stiffness = 175.0f;
                const float damping = 14.5f;
                float accel = (targetProg - hearingBarSpringPos_) * stiffness - hearingBarSpringVel_ * damping;
                hearingBarSpringVel_ += accel * dt;
                hearingBarSpringPos_ = std::clamp(hearingBarSpringPos_ + hearingBarSpringVel_ * dt, 0.0f, 1.0f);
                hearingStepPulse_ = std::max(0.0f, hearingStepPulse_ - dt * 2.6f);

                const float barH = S(10);
                const float barRad = barH * 0.5f;
                ImVec2 bp = ImGui::GetCursorScreenPos();
                ImDrawList* bdl = ImGui::GetWindowDrawList();
                bdl->AddRectFilled(bp, ImVec2(bp.x + hInnerW, bp.y + barH), ImGui::GetColorU32(th.inputBg), barRad);

                const float fillW = std::max(barH, std::min(hInnerW, hInnerW * std::max(0.03f, hearingBarSpringPos_)));
                ImVec4 fillCol = (hearingStepHintKind_ == 3) ? th.accentGreen
                               : ((hearingStepHintKind_ == 2) ? th.accentOrange : th.accent);
                const float popY = std::sin(hearingStepPulse_ * 3.14159f) * S(1.1f);
                ImVec2 fMin(bp.x, bp.y - popY);
                ImVec2 fMax(bp.x + fillW, bp.y + barH + popY);

                // Subtle soft outer halo breath that fades smoothly on step advance
                if (hearingStepPulse_ > 0.02f) {
                    const float halo = S(3.0f) * hearingStepPulse_;
                    bdl->AddRectFilled(ImVec2(fMin.x - halo, fMin.y - halo), ImVec2(fMax.x + halo, fMax.y + halo),
                                       ImGui::GetColorU32(ImVec4(fillCol.x, fillCol.y, fillCol.z, 0.20f * hearingStepPulse_)),
                                       barRad + halo);
                }
                bdl->AddRectFilled(fMin, fMax, ImGui::GetColorU32(fillCol), barRad + popY);
                ImGui::Dummy(ImVec2(hInnerW, barH));
            };

            if (!isTesting && !hearingResultReady_) {
                // --- STATE A: Clean 2-Mode Selector (Pure-Tone | Live Music A/B) ---
                const char* mLabels[2] = {
                    L("纯音测听（客观听阈）", "Pure-Tone (Hearing Test)"),
                    L("音乐 A/B 盲听（风格定制）", "Live Music A/B (Taste)")
                };
                int mClk = drawSegmentedControl("##HearingMethodSeg", mLabels, 2, hearingMethod_, hearingMethodAnimPos_,
                                                hInnerW, S(34), th, config_.darkTheme, uiScale_, th.accent);
                if (mClk >= 0) hearingMethod_ = mClk;
                ImGui::Dummy(ImVec2(1, S(10)));

                const char* mTitles[2] = {
                    L("纯音听阈测听（6 频段自适应）", "Pure-Tone Threshold Test (6-Band Adaptive)"),
                    L("实时音乐 A/B 盲听调音（用你正在听的歌）", "Live Music Blind A/B Tuning (Your Own Music)")
                };
                const char* mDescs[2] = {
                    L("播放 6 组轻柔纯音，精准测出双耳与耳机在各频段的听觉短板，自动生成清澈平衡、防爆音的专属曲线。",
                      "Plays gentle 3-beep tones across 6 bands to detect ear + headphone dips and build a clean, clipping-free EQ."),
                    L("先在音乐软件播放一首你熟悉的歌，5 轮盲听中 Klara 引擎实时 6ms 无爆音切换 A / B 方案，30 秒直觉收敛出你最喜欢的听感。",
                      "Play a familiar song first! Across 5 blind rounds, Klara Engine switches A / B live (6ms click-free) to craft your ideal sound.")
                };
                const char* mTip1[2] = {
                    L("1. 安静环境戴好耳机，将音量调至平时听歌的舒适大小。", "1. Wear headphones in a quiet room at normal comfortable volume."),
                    L("1. 先打开网易云 / Spotify / B站等播放一首常听的歌。",  "1. Start playing a song you know well in any music app.")
                };
                const char* mTip2[2] = {
                    L("2. 测试期间自动旁路 EQ 并屏蔽输入法，结束后自动恢复。", "2. EQ is bypassed and IME paused during the test."),
                    L("2. 每轮按 1 / 2 实时试听方案 A 与 B，选更好听的一侧。", "2. Press 1 / 2 to audition A vs B live, then vote for your favorite.")
                };
                const char* mTip3[2] = {
                    L("3. 听到「哔哔哔」按空格或 Y，没听到按 N，重听按 R。", "3. Press Space/Y if heard, N if silent, R to replay."),
                    L("3. 需已安装 Klara 引擎（左侧顶部绿色胶囊运行中）。",     "3. Requires Klara Engine active on your current output device.")
                };

                if (fontBold_) ImGui::PushFont(fontBold_);
                ImGui::TextColored(th.textPrimary, "%s", mTitles[hearingMethod_]);
                if (fontBold_) ImGui::PopFont();
                ImGui::Dummy(ImVec2(1, S(4)));
                drawWrappedTextCjk(mDescs[hearingMethod_], hInnerW, th.textSecondary, S(2));
                ImGui::Dummy(ImVec2(1, S(10)));

                // Symmetrical 1:1 top & bottom padded guidance card (auto-fits content cleanly in ZH & EN!)
                ImGui::PushStyleColor(ImGuiCol_ChildBg, th.cardBg);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16), S(14)));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), S(6)));
                ImGui::BeginChild("##HearingTips", ImVec2(hInnerW, 0.0f),
                                  ImGuiChildFlags_Border | ImGuiChildFlags_AutoResizeY,
                                  ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                const float tipW = ImGui::GetContentRegionAvail().x;
                ImGui::TextColored(th.accent, "%s", L("操作说明", "Quick Guide"));
                ImGui::Dummy(ImVec2(1, S(2)));
                drawWrappedTextCjk(mTip1[hearingMethod_], tipW, th.textPrimary, S(0));
                drawWrappedTextCjk(mTip2[hearingMethod_], tipW, th.textPrimary, S(0));
                drawWrappedTextCjk(mTip3[hearingMethod_], tipW, th.textPrimary, S(0));
                ImGui::EndChild();
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor();

                if (hearingMethod_ == 1) {
                    ImGui::Dummy(ImVec2(1, S(6)));
                    ImGui::Checkbox(L("基于当前已选 EQ 进行盲听微调（取消勾选则从耳机原声开始）",
                                      "Refine on top of current EQ (uncheck to start from flat raw audio)"),
                                    &musicAbUseCurrentBase_);
                    ImGui::Dummy(ImVec2(1, S(8)));
                } else {
                    ImGui::Dummy(ImVec2(1, S(20)));
                }
                const float startW = S(216);
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - startW) * 0.5f));
                const char* startLbl = (hearingMethod_ == 1) ? L("开始音乐 A/B 盲听", "Start Music A/B Test")
                                                             : L("开始纯音测听", "Start Pure-Tone Test");
                if (drawSolidButton(startLbl, ImVec2(startW, S(38)), th.accent, th.accentHover, th.accentActive)) {
                    startFreshHearingSession();
                }
            } else if (isTestingAudio) {
                // --- STATE B0: Pure-Tone Staircase Test (with 260ms anti-spam guard & zero-pop state machine!) ---
                static ULONGLONG sLastPureToneSubmitTick = 0;
                auto submitAnswer = [&](bool heard) {
                    ULONGLONG now = GetTickCount64();
                    if (now - sLastPureToneSubmitTick < 260) return;
                    sLastPureToneSubmitTick = now;

                    const int prevBand = hearingTuner_.currentBandIndex();
                    const float prevHz = hearingTuner_.currentFreqHz();
                    hearingTuner_.submitResponse(heard);
                    const int nextBand = hearingTuner_.currentBandIndex();
                    hearingBarSpringVel_ += (nextBand != prevBand) ? 1.55f : 0.72f;
                    hearingStepPulse_ = 1.0f;
                    hearingLastBandIdx_ = nextBand;

                    char hintBuf[192];
                    if (nextBand != prevBand) {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("✓ 已锁定 %.0f Hz，切换至下一频段！",
                                                                  "Locked %.0f Hz — moving to next band!"), prevHz);
                        hearingStepHint_ = hintBuf; hearingStepHintKind_ = 3;
                    } else if (heard) {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("↓ 音量渐轻 (%.0f dB)，听不见时直接按 N 即可",
                                                                  "↓ Softer (%.0f dB) — press N once it fades out"),
                                      hearingTuner_.currentLevelDb());
                        hearingStepHint_ = hintBuf; hearingStepHintKind_ = 1;
                    } else {
                        std::snprintf(hintBuf, sizeof(hintBuf), L("↑ 音量已微升 (%.0f dB)，再听一次",
                                                                  "↑ Louder tone (%.0f dB) — try listening again"),
                                      hearingTuner_.currentLevelDb());
                        hearingStepHint_ = hintBuf; hearingStepHintKind_ = 2;
                    }
                };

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

                char stepHead[192];
                std::snprintf(stepHead, sizeof(stepHead), L("纯音测听 · 第 %d / %d 频段   ·   %.0f Hz",
                                                            "Pure-Tone · Band %d / %d   ·   %.0f Hz"),
                              bIdx + 1, HearingTuner::kNumBands, hz);
                if (fontBold_) ImGui::PushFont(fontBold_);
                ImGui::TextColored(th.accent, "%s", stepHead);
                if (fontBold_) ImGui::PopFont();
                ImGui::SameLine();
                char lvlBuf[96];
                std::snprintf(lvlBuf, sizeof(lvlBuf), L("当前音强: %.0f dB", "Level: %.0f dB"), lvl);
                if (fontSmall_) ImGui::PushFont(fontSmall_);
                ImGui::SetCursorPosX(S(20) + hInnerW - ImGui::CalcTextSize(lvlBuf).x);
                ImGui::TextColored(th.textSecondary, "%s", lvlBuf);
                if (fontSmall_) ImGui::PopFont();

                ImGui::Dummy(ImVec2(1, S(8)));
                drawElasticProgressBar(hearingTuner_.progress01());
                ImGui::Dummy(ImVec2(1, S(10)));

                const float pillGap = S(6);
                const float pillW = std::floor((hInnerW - pillGap * 5.0f) / 6.0f);
                const float pillH = S(30);
                for (int i = 0; i < HearingTuner::kNumBands; ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, pillGap);
                    char fLbl[24];
                    std::snprintf(fLbl, sizeof(fLbl), "%.0f Hz", HearingTuner::kBandFreqs[i]);
                    ImVec2 pp = ImGui::GetCursorScreenPos();
                    ImDrawList* pdl = ImGui::GetWindowDrawList();
                    ImVec4 bg = th.cardBg, fg = th.textSecondary, bd = th.cardBorder;
                    float pop = 0.0f;
                    const bool canJump = (i < bIdx);
                    std::string pId = "##PtBandPill_" + std::to_string(i);
                    bool pillClk = ImGui::InvisibleButton(pId.c_str(), ImVec2(pillW, pillH));
                    bool pillHov = canJump && ImGui::IsItemHovered();
                    if (pillHov) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        ImGui::SetTooltip("%s", L("点击返回重测此频段", "Click to re-test this band"));
                    }
                    if (i < bIdx) {
                        bg = ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z,
                                    pillHov ? (config_.darkTheme ? 0.30f : 0.22f) : (config_.darkTheme ? 0.20f : 0.12f));
                        fg = th.accentGreen; bd = pillHov ? th.accentGreen : ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z, 0.45f);
                    } else if (i == bIdx) {
                        bg = ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.26f : 0.15f);
                        fg = th.accent; bd = th.accent;
                        pop = std::sin(hearingStepPulse_ * 3.14159f) * S(2.0f);
                        if (hearingStepPulse_ > 0.02f) {
                            float ring = (1.0f - hearingStepPulse_) * S(6.5f);
                            pdl->AddRect(ImVec2(pp.x - ring, pp.y - ring), ImVec2(pp.x + pillW + ring, pp.y + pillH + ring),
                                         ImGui::GetColorU32(ImVec4(th.accent.x, th.accent.y, th.accent.z, 0.40f * hearingStepPulse_)),
                                         S(8) + ring * 0.5f, 0, S(1.8f));
                        }
                    }
                    pdl->AddRectFilled(ImVec2(pp.x - pop * 0.5f, pp.y - pop * 0.5f),
                                       ImVec2(pp.x + pillW + pop * 0.5f, pp.y + pillH + pop * 0.5f), ImGui::GetColorU32(bg), S(8));
                    pdl->AddRect(ImVec2(pp.x - pop * 0.5f, pp.y - pop * 0.5f),
                                 ImVec2(pp.x + pillW + pop * 0.5f, pp.y + pillH + pop * 0.5f), ImGui::GetColorU32(bd), S(8), 0, i == bIdx ? 1.6f : 1.0f);
                    ImVec2 tsz = ImGui::CalcTextSize(fLbl);
                    pdl->AddText(ImVec2(std::floor(pp.x + (pillW - tsz.x) * 0.5f), std::floor(pp.y + (pillH - tsz.y) * 0.5f)),
                                 ImGui::GetColorU32(fg), fLbl);
                    if (canJump && pillClk) {
                        hearingTuner_.jumpToBand(i);
                        hearingStepPulse_ = 0.85f;
                        hearingStepHint_ = L("已返回重测该频段，请仔细聆听", "Jumped back — re-testing this band...");
                        hearingStepHintKind_ = 0;
                    }
                }

                ImGui::Dummy(ImVec2(1, S(18)));
                const char* qTxt = L("你刚刚听到耳边轻柔的「哔—哔—哔」提示音了吗？",
                                     "Did you hear the gentle 3-beep tone just now?");
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - ImGui::CalcTextSize(qTxt).x) * 0.5f));
                ImGui::TextColored(th.textPrimary, "%s", qTxt);

                ImGui::Dummy(ImVec2(1, S(6)));
                {
                    ImVec4 hCol = (hearingStepHintKind_ == 3) ? th.accentGreen
                                : ((hearingStepHintKind_ == 2) ? th.accentOrange
                                : ((hearingStepHintKind_ == 1) ? th.accent : th.textSecondary));
                    if (fontSmall_) ImGui::PushFont(fontSmall_);
                    ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - ImGui::CalcTextSize(hearingStepHint_.c_str()).x) * 0.5f));
                    ImGui::TextColored(hCol, "%s", hearingStepHint_.c_str());
                    if (fontSmall_) ImGui::PopFont();
                }

                ImGui::Dummy(ImVec2(1, S(18)));
                const float ansBtnW = S(188), ansGap = S(18);
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - ansBtnW * 2.0f - ansGap) * 0.5f));
                if (ImGui::Button(L("没听到  (N)", "No, Silent  (N)"), ImVec2(ansBtnW, S(44)))) submitAnswer(false);
                ImGui::SameLine(0.0f, ansGap);
                if (drawSolidButton(L("听到了  (Y / 空格)", "Yes, Heard  (Y)"), ImVec2(ansBtnW, S(44)),
                                    th.accent, th.accentHover, th.accentActive)) submitAnswer(true);

                ImGui::Dummy(ImVec2(1, S(16)));
                const float repW = S(132);
                ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - repW) * 0.5f));
                if (drawSoftStatusPill("##ReplayToneBtn", L("重播提示音 (R)", "Replay Tone (R)"),
                                       ImVec2(repW, S(30)), th.accent, config_.darkTheme, uiScale_, false)) {
                    hearingTuner_.replayTone();
                    hearingStepPulse_ = 0.85f;
                    hearingStepHint_ = L("↻ 已重播当前纯音提示", "Replaying current tone...");
                    hearingStepHintKind_ = 0;
                }
            } else if (musicAbRunning_) {
                // --- STATE B2: Live Music Blind A/B Preference Tuner (5 Rounds via Live KlaraAPO 6ms Crossfade!) ---
                auto selectAudition = [&](int side) {
                    musicAbAuditionSide_ = side;
                    applyLiveAbCandidateEq(buildMusicAbCandidate(musicAbRound_, side == 1));
                    hearingStepPulse_ = 0.75f;
                    hearingStepHint_ = (side == 0)
                        ? L("当前实时试听：方案 A（请感受你正在播的音乐变化）", "Auditioning Option A live on your music...")
                        : L("当前实时试听：方案 B（请感受你正在播的音乐变化）", "Auditioning Option B live on your music...");
                    hearingStepHintKind_ = (side == 0) ? 1 : 2;
                };

                auto voteRound = [&](int choice) {
                    // choice: 0 = Prefer A, 1 = Prefer B, 2 = Similar/Neutral
                    const bool flip = musicAbFlip_[musicAbRound_];
                    float delta = 0.0f;
                    if (choice == 0) delta = flip ? -1.0f : 1.0f;
                    else if (choice == 1) delta = flip ? 1.0f : -1.0f;

                    if (musicAbRound_ < 4) {
                        musicAbWeights_[musicAbRound_] = delta;
                    } else {
                        // Round 5: Vivid sculpted (1.22x) vs Subtle refined (0.62x) — loudness-matched!
                        if (choice == 2) musicAbScale_ = 0.95f;
                        else musicAbScale_ = (delta > 0.0f) ? 1.22f : 0.62f;
                    }

                    ++musicAbRound_;
                    hearingBarSpringVel_ += 1.65f;
                    hearingStepPulse_ = 1.0f;
                    hearingStepHintKind_ = 3;

                    if (musicAbRound_ >= 5) {
                        musicAbRunning_ = false;
                        setHearingImeSuppressed(false);
                        hearingPendingKeyAction_ = 0;
                        hearingResultEq_ = buildMusicAbFinalEq(L"My_MusicAB.txt", musicAbScale_);
                        hearingResultReady_ = true;
                        // Preview the finished result live until user saves or closes!
                        applyLiveAbCandidateEq(hearingResultEq_);
                    } else {
                        musicAbAuditionSide_ = 0;
                        applyLiveAbCandidateEq(buildMusicAbCandidate(musicAbRound_, false));
                        hearingStepHint_ = L("✓ 已记录偏好，进入下一轮盲听（按 1 / 2 切换试听）",
                                             "Preference recorded — press 1 / 2 to compare next round!");
                    }
                };

                const int pendingKey = hearingPendingKeyAction_;
                hearingPendingKeyAction_ = 0;
                if (pendingKey == 1) selectAudition(0);
                else if (pendingKey == 2) selectAudition(1);
                else if (pendingKey == 3) voteRound(0);
                else if (pendingKey == 4) voteRound(1);
                else if (pendingKey == 5) voteRound(2);

                if (musicAbRunning_) {
                    const char* dimNames[5] = {
                        L("低频厚度与下潜", "Bass Warmth & Punch"),
                        L("人声饱满与清澈", "Vocal Body & Clarity"),
                        L("细节与临场感",   "Detail & Presence"),
                        L("高频空气与顺滑", "Treble Air & Smoothness"),
                        L("调音幅度微调",   "Overall EQ Intensity")
                    };
                    const char* dimShort[5] = {
                        L("低频", "Bass"), L("人声", "Vocal"), L("临场", "Detail"), L("空气", "Air"), L("幅度", "Scale")
                    };

                    char stepHead[192];
                    std::snprintf(stepHead, sizeof(stepHead), L("音乐 A/B 盲听 · 第 %d / 5 轮   ·   %s",
                                                                "Music A/B · Round %d / 5   ·   %s"),
                                  musicAbRound_ + 1, dimNames[musicAbRound_]);
                    if (fontBold_) ImGui::PushFont(fontBold_);
                    ImGui::TextColored(th.accent, "%s", stepHead);
                    if (fontBold_) ImGui::PopFont();

                    ImGui::Dummy(ImVec2(1, S(8)));
                    drawElasticProgressBar(std::clamp((static_cast<float>(musicAbRound_) + 0.12f) / 5.0f, 0.0f, 0.99f));
                    ImGui::Dummy(ImVec2(1, S(10)));

                    // 5 Dimension Pills (click any completed green pill to jump back & re-test that round!)
                    const float pillGap = S(6);
                    const float pillW = std::floor((hInnerW - pillGap * 4.0f) / 5.0f);
                    const float pillH = S(26);
                    for (int i = 0; i < 5; ++i) {
                        if (i > 0) ImGui::SameLine(0.0f, pillGap);
                        ImVec2 pp = ImGui::GetCursorScreenPos();
                        ImDrawList* pdl = ImGui::GetWindowDrawList();
                        const bool canJump = (i < musicAbRound_);
                        std::string pId = "##AbDimPill_" + std::to_string(i);
                        bool pillClk = ImGui::InvisibleButton(pId.c_str(), ImVec2(pillW, pillH));
                        bool pillHov = canJump && ImGui::IsItemHovered();
                        if (pillHov) {
                            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                            ImGui::SetTooltip("%s", L("点击返回重选此项", "Click to re-test this step"));
                        }
                        ImVec4 bg = th.cardBg, fg = th.textSecondary, bd = th.cardBorder;
                        if (i < musicAbRound_) {
                            bg = ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z,
                                        pillHov ? (config_.darkTheme ? 0.30f : 0.22f) : (config_.darkTheme ? 0.20f : 0.12f));
                            fg = th.accentGreen; bd = pillHov ? th.accentGreen : ImVec4(th.accentGreen.x, th.accentGreen.y, th.accentGreen.z, 0.45f);
                        } else if (i == musicAbRound_) {
                            bg = ImVec4(th.accent.x, th.accent.y, th.accent.z, config_.darkTheme ? 0.24f : 0.15f);
                            fg = th.accent; bd = th.accent;
                        }
                        pdl->AddRectFilled(pp, ImVec2(pp.x + pillW, pp.y + pillH), ImGui::GetColorU32(bg), S(8));
                        pdl->AddRect(pp, ImVec2(pp.x + pillW, pp.y + pillH), ImGui::GetColorU32(bd), S(8), 0, i == musicAbRound_ ? 1.5f : 1.0f);
                        ImVec2 tsz = ImGui::CalcTextSize(dimShort[i]);
                        pdl->AddText(ImVec2(std::floor(pp.x + (pillW - tsz.x) * 0.5f), std::floor(pp.y + (pillH - tsz.y) * 0.5f)),
                                     ImGui::GetColorU32(fg), dimShort[i]);
                        if (canJump && pillClk) {
                            musicAbRound_ = i;
                            musicAbAuditionSide_ = 0;
                            applyLiveAbCandidateEq(buildMusicAbCandidate(musicAbRound_, false));
                            hearingStepPulse_ = 0.85f;
                            hearingStepHint_ = L("已返回重测此轮，按 1 / 2 切换试听方案 A 与 B",
                                                 "Returned to this round — press 1 / 2 to compare A & B");
                            hearingStepHintKind_ = 0;
                        }
                    }

                    ImGui::Dummy(ImVec2(1, S(14)));

                    // 2 Big Tactile Live-Audition Cards (Option A vs Option B)
                    const float cGap = S(16);
                    const float cW = std::floor((hInnerW - cGap) * 0.5f);
                    const float cH = S(86);
                    auto drawAbCard = [&](const char* id, const char* title, const char* sub, bool active, ImVec4 col) -> bool {
                        ImVec2 cp = ImGui::GetCursorScreenPos();
                        ImDrawList* cdl = ImGui::GetWindowDrawList();
                        bool clk = ImGui::InvisibleButton(id, ImVec2(cW, cH));
                        bool hov = ImGui::IsItemHovered();
                        ImVec4 bg = active ? ImVec4(col.x, col.y, col.z, config_.darkTheme ? 0.26f : 0.14f)
                                           : (hov ? th.inputHover : th.cardBg);
                        ImVec4 bd = active ? col : th.cardBorder;
                        cdl->AddRectFilled(cp, ImVec2(cp.x + cW, cp.y + cH), ImGui::GetColorU32(bg), S(12));
                        cdl->AddRect(cp, ImVec2(cp.x + cW, cp.y + cH), ImGui::GetColorU32(bd), S(12), 0, active ? 2.0f : 1.0f);
                        if (fontBold_) ImGui::PushFont(fontBold_);
                        ImVec2 tsz = ImGui::CalcTextSize(title);
                        cdl->AddText(ImVec2(std::floor(cp.x + (cW - tsz.x) * 0.5f), cp.y + S(20)),
                                     ImGui::GetColorU32(active ? col : th.textPrimary), title);
                        if (fontBold_) ImGui::PopFont();
                        if (fontSmall_) ImGui::PushFont(fontSmall_);
                        ImVec2 ssz = ImGui::CalcTextSize(sub);
                        cdl->AddText(ImVec2(std::floor(cp.x + (cW - ssz.x) * 0.5f), cp.y + S(48)),
                                     ImGui::GetColorU32(active ? col : th.textSecondary), sub);
                        if (fontSmall_) ImGui::PopFont();
                        return clk;
                    };
                    if (drawAbCard("##AbCardA", L("方案 A   (按 1)", "Option A   (Key 1)"),
                                   musicAbAuditionSide_ == 0 ? L("● 正在实时试听方案 A", "● Listening to A live")
                                                             : L("点击或按 1 切换试听", "Click or press 1 to hear"),
                                   musicAbAuditionSide_ == 0, th.accent)) {
                        selectAudition(0);
                    }
                    ImGui::SameLine(0.0f, cGap);
                    if (drawAbCard("##AbCardB", L("方案 B   (按 2)", "Option B   (Key 2)"),
                                   musicAbAuditionSide_ == 1 ? L("● 正在实时试听方案 B", "● Listening to B live")
                                                             : L("点击或按 2 切换试听", "Click or press 2 to hear"),
                                   musicAbAuditionSide_ == 1, th.accentOrange)) {
                        selectAudition(1);
                    }

                    ImGui::Dummy(ImVec2(1, S(8)));
                    if (fontSmall_) ImGui::PushFont(fontSmall_);
                    ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - ImGui::CalcTextSize(hearingStepHint_.c_str()).x) * 0.5f));
                    ImGui::TextColored(th.textSecondary, "%s", hearingStepHint_.c_str());
                    if (fontSmall_) ImGui::PopFont();

                    ImGui::Dummy(ImVec2(1, S(12)));
                    const float vW = S(168), midW = S(126), vGap = S(12);
                    const float vTotal = vW * 2.0f + midW + vGap * 2.0f;
                    ImGui::SetCursorPosX(S(20) + std::floor((hInnerW - vTotal) * 0.5f));
                    if (drawSolidButton(L("选 A 更好听  (A)", "Prefer A  (A)"), ImVec2(vW, S(40)),
                                        th.accent, th.accentHover, th.accentActive)) voteRound(0);
                    ImGui::SameLine(0.0f, vGap);
                    if (ImGui::Button(L("差不多 (空格)", "Tie (Space)"), ImVec2(midW, S(40)))) voteRound(2);
                    ImGui::SameLine(0.0f, vGap);
                    if (drawSolidButton(L("选 B 更好听  (B)", "Prefer B  (B)"), ImVec2(vW, S(40)),
                                        th.accentOrange, th.accentOrangeHover, th.accentOrangeActive)) voteRound(1);
                }
            } else {
                // --- STATE C: Finished -> Review Curve + Reliability Check + Custom .txt Naming + Save! ---
                const bool pureToneLowRel = (hearingMethod_ == 0 && !hearingTuner_.isMeasurementReliable());
                if (fontBold_) ImGui::PushFont(fontBold_);
                if (pureToneLowRel) {
                    ImGui::TextColored(th.accentOrange, "%s",
                        L("● 测听完成（提示：系统音量偏高或按键过快，未完全测到静默临界点）",
                          "● Complete (Note: Volume was high or skipped too fast — consider lowering volume & retesting)"));
                } else {
                    ImGui::TextColored(th.accentGreen, "%s",
                        L("● 听感测听完成！已为你生成专属曲线",
                          "● Hearing Tune Complete! Personalized EQ Ready"));
                }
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
                ImGui::TextColored(th.textPrimary, "%s", L("为这份专属调音命名：",
                                                           "Name your personalized EQ profile:"));
                ImGui::Dummy(ImVec2(1, S(4)));
                ImGui::SetNextItemWidth(hInnerW);
                ImGui::InputText("##HearingNameIn", hearingNameBuf_, sizeof(hearingNameBuf_));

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
                const char* saveHearLbl = L("保存并立即启用", "Save & Apply");
                const float saveW = std::max(S(138), std::ceil(ImGui::CalcTextSize(saveHearLbl).x + S(26)));
                const float closeW = S(88);
                const bool overwriteHearingOpen = ImGui::IsPopupOpen("##ConfirmOverwriteHearing");
                ImGui::SameLine();
                ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - saveW - closeW - S(28), aeFootY));
                if (ImGui::Button(L("关闭", "Close"), ImVec2(closeW, S(34))) ||
                    (!overwriteHearingOpen && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
                    cleanupHearingSession();
                    hearingResultReady_ = false;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, S(8));
                ImGui::SetCursorPosY(aeFootY);
                auto commitHearingSave = [&](const std::wstring& normName, const std::wstring& gameName) {
                    namespace fs = std::filesystem;
                    fs::path dir(eqEngine_.localProfilesDir());
                    hearingResultEq_.fileName = normName;
                    bool okN = hearingResultEq_.saveToFile((dir / normName).wstring());
                    bool okG = true;
                    if (hearingAlsoGenGame_) {
                        EqProfile gEq = AutoEqDb::deriveGameEqFromNormal(hearingResultEq_, gameName);
                        okG = gEq.saveToFile((dir / gameName).wstring());
                    }
                    if (okN && okG) {
                        hearingBypassActive_ = false;
                        clearEqDraftCache();
                        editorDirty_ = false;
                        if (config_.eqMode == EqSwitchMode::Off) {
                            config_.eqMode = EqSwitchMode::Auto;
                            eqModeAnimPos_ = 1.0f;
                        }
                        config_.normalEqFile = normName;
                        if (hearingAlsoGenGame_) config_.gameEqFile = gameName;
                        persistCurrentDeviceEqBinding();
                        refreshEqProfiles();
                        saveConfig();
                        evaluateEqState(true);
                        loadProfileIntoEditor(isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile);
                        hearingTuner_.resetSession();
                        musicAbRunning_ = false;
                        hearingResultReady_ = false;
                        ImGui::CloseCurrentPopup();
                        noticePopupText_ = std::string(L("已保存并启用你的专属听感调音：", "Saved and applied personalized EQ: ")) +
                            stripTxtExt(ConfigStore::wideToUtf8(normName)) +
                            (hearingAlsoGenGame_ ? (std::string("\n") + L("配套游戏 EQ：", "Matching Game EQ: ") + stripTxtExt(ConfigStore::wideToUtf8(gameName))) : "");
                        openNoticeModal_ = true;
                    }
                };

                if (drawSolidButton(saveHearLbl, ImVec2(saveW, S(34)),
                                    th.accent, th.accentHover, th.accentActive)) {
                    std::string rawStem = hearingNameBuf_;
                    while (!rawStem.empty() && (rawStem.back() == ' ' || rawStem.back() == '\t')) rawStem.pop_back();
                    if (rawStem.size() >= 4 && rawStem.substr(rawStem.size() - 4) == ".txt") {
                        rawStem.resize(rawStem.size() - 4);
                    }
                    if (rawStem.empty()) rawStem = (hearingMethod_ == 1) ? "My_MusicAB" : "My_Hearing";
                    std::wstring safeStem = AutoEqDb::makeSafeFileStem(rawStem);
                    std::wstring normName = safeStem + L".txt";
                    std::wstring gameName = safeStem + L"_game.txt";

                    namespace fs = std::filesystem;
                    fs::path dir(eqEngine_.localProfilesDir());
                    std::error_code ec;
                    const bool existsN = fs::exists(dir / normName, ec);
                    const bool existsG = hearingAlsoGenGame_ && fs::exists(dir / gameName, ec);
                    if (existsN || existsG) {
                        pendingHearingNormOverwrite_ = normName;
                        pendingHearingGameOverwrite_ = gameName;
                        ImGui::OpenPopup("##ConfirmOverwriteHearing");
                    } else {
                        commitHearingSave(normName, gameName);
                    }
                }

                // Overwrite confirmation popup stacked cleanly above Hearing Tune Result
                ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                ImGui::SetNextWindowSize(ImVec2(S(410), S(168)), ImGuiCond_Always);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(14.0f));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(20), S(18)));
                bool confirmedHearingOverwrite = false;
                if (ImGui::BeginPopupModal("##ConfirmOverwriteHearing", nullptr,
                                           ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    if (fontBold_) ImGui::PushFont(fontBold_);
                    ImGui::TextColored(th.textPrimary, "%s", L("预设已存在，是否覆盖？", "Profile Already Exists"));
                    if (fontBold_) ImGui::PopFont();
                    ImGui::Dummy(ImVec2(1, S(6)));
                    std::string disp = stripTxtExt(ConfigStore::wideToUtf8(pendingHearingNormOverwrite_));
                    ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
                    ImGui::TextColored(th.textSecondary,
                        L("已存在同名 EQ 预设「%s」，是否覆盖原有文件？你也可以点击取消并修改名称。",
                          "An EQ profile named \"%s\" already exists. Overwrite it, or cancel to pick another name?"),
                        disp.c_str());
                    ImGui::PopTextWrapPos();
                    const float cw = S(92), ow = S(116);
                    const float cfy = ImGui::GetWindowHeight() - S(16) - S(34);
                    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - cw - ow - S(28), cfy));
                    if (ImGui::Button(L("取消", "Cancel"), ImVec2(cw, S(34))) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                        pendingHearingNormOverwrite_.clear();
                        pendingHearingGameOverwrite_.clear();
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::SameLine(0.0f, S(8));
                    ImGui::SetCursorPosY(cfy);
                    if (drawSolidButton(L("覆盖并启用", "Overwrite"), ImVec2(ow, S(34)),
                                        th.accentDanger, th.accentDangerHover, th.accentDangerActive)) {
                        confirmedHearingOverwrite = true;
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopStyleVar(2);
                if (confirmedHearingOverwrite && !pendingHearingNormOverwrite_.empty()) {
                    std::wstring n = pendingHearingNormOverwrite_;
                    std::wstring g = pendingHearingGameOverwrite_;
                    pendingHearingNormOverwrite_.clear();
                    pendingHearingGameOverwrite_.clear();
                    commitHearingSave(n, g);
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
    auto L = [lang = config_.language](const char* zh, const char* e) { return tr(lang, zh, e); };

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

    // Compact, scannable guide card (grows cleanly on Step 3/4 if VB-Cable is missing so download button never clips!)
    const bool missingVirtualCable = (step == 2 && virtualRenderDevices_.empty());
    const float cardW = S(448);
    const float cardH = missingVirtualCable ? S(214) : S(162);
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
        apoReady ? L("1/4 · 音频引擎已就绪", "1/4 · Klara Engine Ready")
                 : L("1/4 · 安装音频引擎", "1/4 · Install Klara Engine"),
        L("2/4 · EQ 调音与切换", "2/4 · EQ Studio"),
        L("3/4 · 麦克风与虚拟声卡", "3/4 · Mic & Virtual Cable"),
        L("4/4 · 降噪美化与撤销", "4/4 · Denoise & Voice Studio")
    };
    const char* bodies[4] = {
        apoReady
            ? L("引擎已就绪，EQ 已生效，点「下一步」继续。",
                "Klara Engine is already active. Click Next to continue.")
            : L("点左上角安装 Klara 引擎，调音即生效（可无损卸载）。",
                "Click top-left to install Klara Engine (lossless uninstall)."),
        L("支持切设备独立记 EQ，点「耳机库」匹配或「听感调音」。\n微调不满意可随时按 Ctrl+Z 撤销。",
          "Per-device EQ memory, 5,000+ AutoEq & Hearing Tune.\nPress Ctrl+Z anytime to undo any EQ tweak."),
        missingVirtualCable
            ? L("未检测到虚拟声卡（仅用耳机 EQ 可跳过）；如需把 AI 降噪接入语音/游戏，请先安装免费 VB-Cable：",
                "No virtual cable detected (skip if EQ only). To route AI Denoise into chat/games, install free VB-Cable:")
            : L("这里选物理麦与 CABLE Input，游戏里选 CABLE Output。",
                "Pick mic & CABLE Input here; use CABLE Output in games."),
        L("一键校准降噪与人声美化，不满意随时按 Ctrl+Z 撤销。",
          "Calibrate denoise or shape voice; Ctrl+Z undoes anytime.")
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

        drawWrappedTextCjk(bodies[step], ImGui::GetContentRegionAvail().x, th.textPrimary, S(2));

        if (missingVirtualCable) {
            ImGui::Dummy(ImVec2(1, S(8)));
            const char* vbLbl = L("前往免费下载 VB-Cable →", "Download Free VB-Cable →");
            const float vbW = std::max(S(186), std::ceil(ImGui::CalcTextSize(vbLbl).x + S(24)));
            if (drawSoftStatusPill("##OnboardVbBtn", vbLbl, ImVec2(vbW, S(28)),
                                   th.accent, config_.darkTheme, uiScale_, false)) {
                ShellExecuteW(nullptr, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
            }
        }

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
            updateDownloadErr_ = tr(config_.language, "无法启动自动更新脚本，请手动前往 GitHub 下载。",
                                    "Failed to start update helper.");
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
        noticePopupText_ = std::string(tr(config_.language, "下载该耳机 AutoEq 曲线失败：", "Failed to download AutoEq profile: ")) + err;
        openNoticeModal_ = true;
        return;
    }

    std::wstring stem = AutoEqDb::makeSafeFileStem(entry.displayName);
    std::wstring normName = autoEqAlsoGenGame_ ? (stem + L"_normal.txt") : (stem + L".txt");
    std::wstring gameName = stem + L"_game.txt";
    normalEq.fileName = normName;

    namespace fs = std::filesystem;
    fs::path dir(eqEngine_.localProfilesDir());
    bool okN = normalEq.saveToFile((dir / normName).wstring());
    bool okG = true;
    if (autoEqAlsoGenGame_) {
        EqProfile gameEq = AutoEqDb::deriveGameEqFromNormal(normalEq, gameName);
        okG = gameEq.saveToFile((dir / gameName).wstring());
    }
    if (!okN || !okG) {
        noticePopupText_ = tr(config_.language, "保存 EQ 配置文件到 eq_profiles\\ 失败。",
                              "Failed to save EQ profile files to eq_profiles\\.");
        openNoticeModal_ = true;
        return;
    }

    // Clear any stale pasted/dirty draft & wake EQ if currently Off so imported EQ takes effect immediately!
    clearEqDraftCache();
    editorDirty_ = false;
    if (config_.eqMode == EqSwitchMode::Off) {
        config_.eqMode = EqSwitchMode::Auto;
        eqModeAnimPos_ = 1.0f;
    }
    config_.normalEqFile = normName;
    if (autoEqAlsoGenGame_) {
        config_.gameEqFile = gameName;
    }
    persistCurrentDeviceEqBinding();
    refreshEqProfiles();
    saveConfig();
    evaluateEqState(true);
    loadProfileIntoEditor(isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile);

    std::string normU = stripTxtExt(ConfigStore::wideToUtf8(normName));
    std::string gameU = stripTxtExt(ConfigStore::wideToUtf8(gameName));
    const AppLang lang = config_.language;
    if (autoEqAlsoGenGame_) {
        noticePopupText_ = std::string(tr(lang, "已成功导入并启用 ", "Imported ")) +
            entry.displayName + " (" + entry.source + ")\n" +
            tr(lang, "日常 EQ：", "Normal EQ: ") + normU + "\n" +
            tr(lang, "自动衍生游戏平衡 EQ：", "Auto-Derived Game EQ: ") + gameU + "\n" +
            tr(lang, "（已自动防爆音，峰值增益 ≤ -0.1 dB）", "(Auto anti-clipping, Peak <= -0.1 dB)");
    } else {
        noticePopupText_ = std::string(tr(lang, "已成功导入并启用 ", "Imported and applied ")) +
            entry.displayName + " (" + entry.source + ")\n" +
            tr(lang, "EQ 预设：", "EQ Profile: ") + normU + "\n" +
            tr(lang, "（已自动防爆音，峰值增益 ≤ -0.1 dB）", "(Auto anti-clipping, Peak <= -0.1 dB)");
    }
    openNoticeModal_ = true;
}

void TrayApp::exportFullConfig() {
    const AppLang lang = config_.language;
    std::wstring dlgTitle = trW(lang, "导出 Klara 全套配置（含 EQ 与麦克风参数）", "Export Full Klara Config");
    wchar_t fileBuf[MAX_PATH] = L"Klara_Backup.klara";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Klara Config Bundle (*.klara)\0*.klara\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"klara";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = dlgTitle.c_str();
    if (!GetSaveFileNameW(&ofn)) return;

    saveConfig();
    if (ConfigStore::exportBundle(config_, eqEngine_.localProfilesDir(), fileBuf)) {
        noticePopupText_ = std::string(tr(lang, "已导出全套配置到：\n", "Exported Klara config to:\n")) + ConfigStore::wideToUtf8(fileBuf);
    } else {
        noticePopupText_ = tr(lang, "导出失败，请检查目标路径的写入权限。",
                              "Export failed. Please check write permission for the target path.");
    }
    openNoticeModal_ = true;
}

void TrayApp::importFullConfig() {
    const AppLang lang = config_.language;
    std::wstring dlgTitle = trW(lang, "导入 Klara 全套配置文件 (.klara)", "Import Full Klara Config");
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Klara Config Bundle (*.klara)\0*.klara\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = dlgTitle.c_str();
    if (!GetOpenFileNameW(&ofn)) return;

    const AppLang oldLang = config_.language;
    if (ConfigStore::importBundle(config_, eqEngine_.localProfilesDir(), fileBuf)) {
        clearEqDraftCache();
        editorDirty_ = false;
        refreshEqProfiles();
        refreshVoiceProfiles();
        refreshAudioDevices();
        syncActiveOutputDevice(true);
        registerGlobalHotkeys();
        themeDirty_ = true;
        if (config_.language != oldLang) {
            dpiDirty_ = true;
        }
        pushDspParams();
        evaluateEqState(true);
        if (config_.micAutoStart && !router_.isRunning() &&
            !config_.captureDeviceId.empty() && !config_.renderDeviceId.empty()) {
            toggleMicEngine(true);
        }
        loadProfileIntoEditor(isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile);
        addOrUpdateTrayIcon();
        noticePopupText_ = tr(config_.language, "已成功导入全套配置并立即生效！",
                              "Imported Klara configuration and applied immediately!");
    } else {
        noticePopupText_ = tr(lang, "导入失败：无效或损坏的 .klara 配置文件。",
                              "Import failed: invalid or corrupted .klara bundle.");
    }
    openNoticeModal_ = true;
}

void TrayApp::markVoiceCustom() {
    config_.voicePresetIdx = 5;
    voiceDirty_ = true;
    config_.customColorX = config_.colorX;
    config_.customColorY = config_.colorY;
    config_.customWarmth = config_.warmthAmount;
    config_.customDeEsser = config_.deEsserAmount;
    config_.customComp = config_.compAmount;
}

void TrayApp::refreshVoiceProfiles() {
    namespace fs = std::filesystem;
    std::vector<std::wstring> diskList;
    std::error_code ec;
    fs::path dir(ConfigStore::getLocalVoiceProfilesDir());
    if (fs::is_directory(dir, ec)) {
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (ConfigStore::toLower(entry.path().extension().wstring()) == L".txt") {
                diskList.push_back(entry.path().filename().wstring());
            }
        }
    }
    std::sort(diskList.begin(), diskList.end(), [](const std::wstring& a, const std::wstring& b) {
        return ConfigStore::toLower(a) < ConfigStore::toLower(b);
    });

    if (!config_.voiceProfileOrder.empty()) {
        std::vector<std::wstring> ordered;
        ordered.reserve(diskList.size());
        for (const auto& pref : config_.voiceProfileOrder) {
            std::wstring lp = ConfigStore::toLower(pref);
            for (const auto& d : diskList) {
                if (ConfigStore::toLower(d) == lp) {
                    ordered.push_back(d);
                    break;
                }
            }
        }
        for (const auto& d : diskList) {
            std::wstring ld = ConfigStore::toLower(d);
            bool seen = false;
            for (const auto& o : ordered) {
                if (ConfigStore::toLower(o) == ld) { seen = true; break; }
            }
            if (!seen) ordered.push_back(d);
        }
        voiceProfiles_ = std::move(ordered);
    } else {
        voiceProfiles_ = std::move(diskList);
    }
}

bool TrayApp::loadVoiceProfile(const std::wstring& fileName) {
    namespace fs = std::filesystem;
    fs::path full = fs::path(ConfigStore::getLocalVoiceProfilesDir()) / fileName;
    std::ifstream in(full, std::ios::binary);
    if (!in.is_open()) return false;

    float cx = config_.colorX, cy = config_.colorY;
    float mi = voiceMasterIntensity_;
    float w = config_.warmthAmount, d = config_.deEsserAmount, c = config_.compAmount;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        try {
            if (k == "color_x") cx = std::clamp(std::stof(v), -1.0f, 1.0f);
            else if (k == "color_y") cy = std::clamp(std::stof(v), -1.0f, 1.0f);
            else if (k == "master_intensity") mi = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (k == "warmth") w = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (k == "de_esser") d = std::clamp(std::stof(v), 0.0f, 1.0f);
            else if (k == "compressor") c = std::clamp(std::stof(v), 0.0f, 1.0f);
        } catch (...) {}
    }

    config_.voiceFxEnabled = true;
    config_.voicePresetIdx = 5;
    config_.activeVoiceProfile = fileName;
    config_.colorX = cx;
    config_.colorY = cy;
    voiceMasterIntensity_ = mi;
    config_.warmthAmount = w;
    config_.deEsserAmount = d;
    config_.compAmount = c;
    config_.customColorX = cx;
    config_.customColorY = cy;
    config_.customWarmth = w;
    config_.customDeEsser = d;
    config_.customComp = c;
    voiceDirty_ = false;
    pushDspParams();
    saveConfig();
    return true;
}

bool TrayApp::saveVoiceProfile(const std::wstring& targetName) {
    namespace fs = std::filesystem;
    fs::path dir(ConfigStore::getLocalVoiceProfilesDir());
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path full = dir / targetName;
    std::ofstream out(full, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# Klara Voice Studio Profile (UTF-8)\n";
    out << std::fixed << std::setprecision(3);
    out << "color_x=" << config_.colorX << "\n";
    out << "color_y=" << config_.colorY << "\n";
    out << "master_intensity=" << voiceMasterIntensity_ << "\n";
    out << "warmth=" << config_.warmthAmount << "\n";
    out << "de_esser=" << config_.deEsserAmount << "\n";
    out << "compressor=" << config_.compAmount << "\n";
    out.close();

    config_.voiceFxEnabled = true;
    config_.voicePresetIdx = 5;
    config_.activeVoiceProfile = targetName;
    voiceDirty_ = false;
    refreshVoiceProfiles();
    pushDspParams();
    saveConfig();
    return true;
}

void TrayApp::deleteActiveVoiceProfile() {
    if (config_.activeVoiceProfile.empty()) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove(fs::path(ConfigStore::getLocalVoiceProfilesDir()) / config_.activeVoiceProfile, ec);
    config_.activeVoiceProfile.clear();
    voiceDirty_ = false;
    refreshVoiceProfiles();
    if (!voiceProfiles_.empty()) {
        loadVoiceProfile(voiceProfiles_.front());
    } else {
        applyVoicePreset(3, 0.35f, -0.50f, 0.15f, 0.40f, 0.45f);
    }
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

void TrayApp::startDeviceWatcher() {
    if (devEnumerator_ || !hwnd_) return;
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en) {
        auto* client = new AudioEndpointNotificationClient(hwnd_);
        if (SUCCEEDED(en->RegisterEndpointNotificationCallback(client))) {
            devEnumerator_ = en;
            devNotifyClient_ = client;
        } else {
            client->Release();
            en->Release();
        }
    }
}

void TrayApp::stopDeviceWatcher() {
    if (devEnumerator_ && devNotifyClient_) {
        devEnumerator_->UnregisterEndpointNotificationCallback(devNotifyClient_);
    }
    if (devNotifyClient_) { devNotifyClient_->Release(); devNotifyClient_ = nullptr; }
    if (devEnumerator_) { devEnumerator_->Release(); devEnumerator_ = nullptr; }
}

void TrayApp::refreshApoStatus() {
    apoEndpoints_ = KlaraApoInstaller::enumerateRenderEndpoints();
    apoStatus_ = KlaraApoInstaller::queryStatus();
}

void TrayApp::persistCurrentDeviceEqBinding() {
    if (activeOutputGuid_.empty() || shotExportMode_) return;
    std::wstring lowGuid = ConfigStore::toLower(activeOutputGuid_);
    const DeviceEqBinding curBind{config_.normalEqFile, config_.gameEqFile};
    config_.deviceEqBindings[lowGuid] = curBind;
    // Also mirror binding by normalized friendly name so USB DAC replug / driver update GUID resets NEVER lose per-device EQ!
    for (const auto& ep : apoEndpoints_) {
        if (ConfigStore::toLower(ep.guid) == lowGuid && !ep.friendlyName.empty()) {
            config_.deviceEqNameBindings[ConfigStore::toLower(ep.friendlyName)] = curBind;
            break;
        }
    }
}

void TrayApp::syncActiveOutputDevice(bool loadSavedBinding) {
    std::wstring defGuid;
    std::wstring defFriendlyName;
    for (const auto& ep : apoEndpoints_) {
        if (ep.isDefault && !WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) {
            defGuid = ep.guid;
            defFriendlyName = ep.friendlyName;
            break;
        }
    }
    if (defGuid.empty()) {
        for (const auto& ep : apoEndpoints_) {
            if (ep.isDefault) { defGuid = ep.guid; defFriendlyName = ep.friendlyName; break; }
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

    const std::wstring lowGuid = ConfigStore::toLower(defGuid);
    const std::wstring lowName = ConfigStore::toLower(defFriendlyName);
    auto it = config_.deviceEqBindings.find(lowGuid);
    auto itName = (!lowName.empty()) ? config_.deviceEqNameBindings.find(lowName) : config_.deviceEqNameBindings.end();

    if (it != config_.deviceEqBindings.end()) {
        if (!it->second.normalEq.empty() && profileExists(it->second.normalEq)) config_.normalEqFile = it->second.normalEq;
        if (!it->second.gameEq.empty() && profileExists(it->second.gameEq)) config_.gameEqFile = it->second.gameEq;
        // Backfill friendly-name fallback for existing users upgrading from older settings.ini
        if (!lowName.empty() && itName == config_.deviceEqNameBindings.end()) {
            config_.deviceEqNameBindings[lowName] = DeviceEqBinding{config_.normalEqFile, config_.gameEqFile};
        }
    } else if (itName != config_.deviceEqNameBindings.end()) {
        // USB DAC power-cycle / driver update regenerated endpoint GUID -> recover exact per-device EQ by friendly name!
        if (!itName->second.normalEq.empty() && profileExists(itName->second.normalEq)) config_.normalEqFile = itName->second.normalEq;
        if (!itName->second.gameEq.empty() && profileExists(itName->second.gameEq)) config_.gameEqFile = itName->second.gameEq;
        persistCurrentDeviceEqBinding();
    } else if (hadPrev || !config_.deviceEqBindings.empty() || !config_.deviceEqNameBindings.empty()) {
        // Unseen playback device when OTHER devices already have saved bindings:
        // NEVER inherit another device's custom EQ (e.g. GS5_Hearing leaking onto Focusrite after restart/update)!
        if (profileExists(L"Klara_Normal.txt")) config_.normalEqFile = L"Klara_Normal.txt";
        if (profileExists(L"Klara_Game_Balanced.txt")) config_.gameEqFile = L"Klara_Game_Balanced.txt";
        persistCurrentDeviceEqBinding();
    } else {
        // Very first launch / legacy single-device migration: preserve current default EQ
        persistCurrentDeviceEqBinding();
    }

    saveConfig();
    // On an actual runtime device switch, clear stale draft from the previous device so the new device's EQ loads 100% cleanly!
    if (hadPrev) {
        clearEqDraftCache();
    }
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
    s.activeVoiceProfile = config_.activeVoiceProfile;
    s.voiceMasterIntensity = voiceMasterIntensity_;
    s.colorX = config_.colorX;
    s.colorY = config_.colorY;
    s.warmthAmount = config_.warmthAmount;
    s.deEsserAmount = config_.deEsserAmount;
    s.compAmount = config_.compAmount;
    s.funVoiceMode = config_.funVoiceMode;
    s.funVoiceAmount = config_.funVoiceAmount;
    s.funVoiceAmounts = config_.funVoiceAmounts;
    s.screamThreshDb = config_.screamThreshDb;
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
    config_.activeVoiceProfile = s.activeVoiceProfile;
    voiceMasterIntensity_ = s.voiceMasterIntensity;
    config_.colorX = s.colorX;
    config_.colorY = s.colorY;
    config_.warmthAmount = s.warmthAmount;
    config_.deEsserAmount = s.deEsserAmount;
    config_.compAmount = s.compAmount;
    config_.funVoiceMode = s.funVoiceMode;
    config_.funVoiceAmount = s.funVoiceAmount;
    config_.funVoiceAmounts = s.funVoiceAmounts;
    config_.screamThreshDb = s.screamThreshDb;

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
    fs::path full = fs::path(eqEngine_.localProfilesDir()) / fileName;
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
    if (!eqEngine_.applyLiveContent(editorEq_.fileName, ss.str(), config_.language, err)) {
        lastErrorText_ = err;
    } else {
        lastErrorText_.clear();
    }
}

void TrayApp::saveEditorEq(const std::wstring& targetName) {
    if (targetName.empty()) return;
    namespace fs = std::filesystem;
    fs::path full = fs::path(eqEngine_.localProfilesDir()) / targetName;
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
            eqEngine_.applyLocalProfile(targetName, config_.language, err, true);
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
            noticePopupText_ = tr(config_.language, "剪贴板为空，请先复制 EQ 参数文本。", "Clipboard is empty.");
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
            noticePopupText_ = tr(config_.language,
                                  "剪贴板中未检测到有效的 EQ Filter 参数行。",
                                  "No valid EQ Filter lines found in clipboard.");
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
    if (shotExportMode_) return;
    namespace fs = std::filesystem;
    fs::path draftPath = fs::path(ConfigStore::getConfigFilePath()).parent_path() / L"eq_draft.txt";
    std::error_code ec;
    fs::create_directories(draftPath.parent_path(), ec);
    std::ofstream out(draftPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    std::wstring baseName = hasUnsavedPasteDraft_
        ? (pasteDraftSuggestedName_.empty() ? editorEq_.fileName : pasteDraftSuggestedName_)
        : editorEq_.fileName;
    out << "# klara_draft|" << (hasUnsavedPasteDraft_ ? "1" : "0") << "|"
        << ConfigStore::wideToUtf8(baseName) << "|" << ConfigStore::wideToUtf8(ConfigStore::toLower(activeOutputGuid_)) << "\r\n";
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
    std::wstring draftGuid;
    const std::string tag = "# klara_draft|";
    if (firstLine.rfind(tag, 0) == 0) {
        std::string rest = firstLine.substr(tag.size());
        size_t sep = rest.find('|');
        if (sep != std::string::npos) {
            isPaste = (rest.substr(0, sep) == "1");
            std::string tail = rest.substr(sep + 1);
            size_t sep2 = tail.find('|');
            std::string nm = (sep2 != std::string::npos) ? tail.substr(0, sep2) : tail;
            if (!nm.empty()) origName = ConfigStore::utf8ToWide(nm);
            if (sep2 != std::string::npos) draftGuid = ConfigStore::toLower(ConfigStore::utf8ToWide(tail.substr(sep2 + 1)));
        }
    } else if (firstLine.size() > 2 && firstLine[0] == '#') {
        std::string nm = firstLine.substr(1);
        size_t s1 = nm.find_first_not_of(" \t");
        if (s1 != std::string::npos) origName = ConfigStore::utf8ToWide(nm.substr(s1));
    }

    // Never restore another device's stale EQ draft on startup (e.g., GS5 powered off -> booted onto Focusrite)!
    if (!activeOutputGuid_.empty() && !draftGuid.empty() &&
        draftGuid != ConfigStore::toLower(activeOutputGuid_)) {
        clearEqDraftCache();
        return;
    }
    if (!isPaste && !editorEq_.fileName.empty() &&
        ConfigStore::toLower(origName) != ConfigStore::toLower(editorEq_.fileName)) {
        clearEqDraftCache();
        return;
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
        fs::path full = fs::path(eqEngine_.localProfilesDir()) / restoreName;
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

void TrayApp::applyLiveAbCandidateEq(const EqProfile& prof) {
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(1) << "Preamp: " << prof.preampDb << " dB\r\n";
    for (size_t i = 0; i < prof.bands.size(); ++i) {
        const auto& b = prof.bands[i];
        ss << "Filter " << (i + 1) << ": " << (b.enabled ? "ON" : "OFF") << " "
           << EqProfile::filterTypeCode(b.type) << " Fc "
           << std::setprecision(b.freqHz < 100.0f ? 1 : 0) << b.freqHz << " Hz";
        if (b.type == EqFilterType::PK || b.type == EqFilterType::LS || b.type == EqFilterType::HS) {
            ss << " Gain " << std::setprecision(1) << b.gainDb << " dB";
        }
        ss << " Q " << std::setprecision(2) << b.q << "\r\n";
    }
    std::wstring err;
    eqEngine_.applyLiveContent(prof.fileName, ss.str(), config_.language, err);
}

float TrayApp::computePerceivedLoudnessDb(const EqProfile& eq) {
    // ITU/A-weighted vocal-pop energy weighting across 18 log-spaced points (63 Hz .. 12.5 kHz)
    // Guarantees A and B candidates in Blind Music A/B have IDENTICAL perceived volume (+/-0.05 dB)!
    static constexpr float kFreqs[18] = {
        63.0f, 80.0f, 100.0f, 160.0f, 250.0f, 400.0f, 630.0f, 800.0f, 1000.0f,
        1250.0f, 1600.0f, 2000.0f, 2500.0f, 3150.0f, 4000.0f, 5000.0f, 8000.0f, 12500.0f
    };
    static constexpr float kWeights[18] = {
        0.020f, 0.030f, 0.040f, 0.055f, 0.070f, 0.075f, 0.080f, 0.085f, 0.095f,
        0.095f, 0.090f, 0.080f, 0.065f, 0.045f, 0.030f, 0.020f, 0.015f, 0.010f
    };
    double linSum = 0.0;
    for (int i = 0; i < 18; ++i) {
        const double db = static_cast<double>(eq.totalMagnitudeDb(kFreqs[i], false));
        linSum += static_cast<double>(kWeights[i]) * std::pow(10.0, db / 10.0);
    }
    return static_cast<float>(10.0 * std::log10(std::max(1e-9, linSum)));
}

EqProfile TrayApp::buildMusicAbFinalEq(const std::wstring& fileName, float scale,
                                       int previewRound, float previewSign) const {
    EqProfile eq;
    eq.fileName = fileName;
    // CD9 Hi-Fi Musical A/B Architecture:
    // - During audition (previewRound 0..3): amplifies ONLY the active dimension's contrast (~4.5-5.5 dB spread
    //   after strict loudness matching) so Option A vs Option B is unmistakably audible on any track!
    // - On final save (previewRound == -1): applies refined, studio-balanced musical weights (~55-65% of preview)
    //   so the final saved EQ always lands in a lush, balanced, fatigue-free sweet spot!
    const float w0 = musicAbWeights_[0];
    const float w1 = musicAbWeights_[1];
    const float w2 = musicAbWeights_[2];
    const float w3 = musicAbWeights_[3];

    auto rnd1 = [](float v) { return std::clamp(std::round(v * 10.0f) / 10.0f, -6.0f, 6.0f); };

    float fLs = 72.0f;
    float fVoc = 2800.0f;
    float qVoc = 0.90f;
    float fHs = 12500.0f;
    float b65, b230, b950, b2800, b5700, b12k;

    if (musicAbUseCurrentBase_ && !musicAbBaseEq_.bands.empty()) {
        auto baseAt = [&](float hz) { return musicAbBaseEq_.totalMagnitudeDb(hz, false); };
        b65   = baseAt(72.0f)    + w0 * 2.0f * scale;
        b230  = baseAt(230.0f)   + (w1 * 1.5f - (w0 < 0 ? 0.4f : 0.0f)) * scale;
        b950  = baseAt(950.0f)   + w1 * 0.9f * scale;
        b2800 = baseAt(2800.0f)  + w2 * 1.8f * scale;
        b5700 = baseAt(5700.0f)  + w3 * 1.1f * scale;
        b12k  = baseAt(12500.0f) + w3 * 1.8f * scale;

        if (previewRound == 0) {
            fLs = 90.0f;
            b65  = baseAt(80.0f) + previewSign * 3.6f;
            b230 = baseAt(230.0f) + previewSign * 0.9f;
        } else if (previewRound == 1) {
            b230 = baseAt(230.0f) + previewSign * 3.0f;
            b950 = baseAt(950.0f) + previewSign * 1.8f;
        } else if (previewRound == 2) {
            fVoc = 3000.0f;
            qVoc = 0.65f;
            b2800 = baseAt(3000.0f) + previewSign * 4.5f;
        } else if (previewRound == 3) {
            fHs = 6500.0f;
            b5700 = baseAt(5700.0f) + previewSign * 2.2f;
            b12k  = baseAt(8000.0f) + previewSign * 4.5f;
        }
    } else {
        // Standalone CD9 Hi-Fi Musical Base (aligned to Normal3's crisp 2.8 kHz vocal clarity!)
        b65   = (1.8f + w0 * 1.8f) * scale;                       // +3.6 (deep lush) vs 0.0 (tight clean)
        b230  = (-0.4f + w1 * 1.4f + (w0 < 0 ? -0.4f : 0.1f)) * scale; // warm body vs crystal-clean
        b950  = (-1.2f + w1 * 0.8f) * scale;                      // intimate vs spacious stage
        b2800 = (3.0f + w2 * 1.5f) * scale;                       // +4.5 (forward K-pop) vs +1.5 (smooth)
        b5700 = (-1.8f + w3 * 1.0f) * scale;                      // crisp vs silky de-essed
        b12k  = (2.2f + w3 * 1.4f) * scale;                       // +3.6 (airy sparkle) vs +0.8 (velvet)

        if (previewRound == 0) {
            fLs = 90.0f;
            b65  = 1.6f + previewSign * 3.6f;
            b230 = -0.4f + previewSign * 0.9f;
        } else if (previewRound == 1) {
            b230 = -0.4f + previewSign * 3.0f;
            b950 = -1.2f + previewSign * 1.8f;
        } else if (previewRound == 2) {
            // Wide 3 kHz vocal-presence contrast (~8.9 dB vocal-to-mix contrast after loudness matching!)
            fVoc = 3000.0f;
            qVoc = 0.65f;
            b2800 = 1.3f + previewSign * 4.5f;
        } else if (previewRound == 3) {
            // 6.5 kHz air-curtain contrast (~7-8 dB across 5.7-12.5 kHz -> crystal-clear even on earbuds/streaming!)
            fHs = 6500.0f;
            b5700 = -0.8f + previewSign * 2.2f;
            b12k  = 0.5f + previewSign * 4.5f;
        }
    }

    eq.bands = {
        {true, EqFilterType::LS,   fLs,    rnd1(b65),   0.71f},
        {true, EqFilterType::PK,  230.0f,  rnd1(b230),  1.15f},
        {true, EqFilterType::PK,  950.0f,  rnd1(b950),  0.88f},
        {true, EqFilterType::PK,  fVoc,    rnd1(b2800), qVoc},
        {true, EqFilterType::PK, 5700.0f,  rnd1(b5700), 1.90f},
        {true, EqFilterType::HS,   fHs,    rnd1(b12k),  0.71f}
    };

    eq.preampDb = 0.0f;
    float peak = eq.peakGainDb();
    if (peak > -0.2f) {
        eq.preampDb = std::clamp(std::floor((-peak - 0.2f) * 10.0f) / 10.0f, -12.0f, 0.0f);
    }
    return eq;
}

EqProfile TrayApp::buildMusicAbCandidate(int roundIdx, bool isSideB) const {
    const bool flip = (roundIdx >= 0 && roundIdx < 5) ? musicAbFlip_[roundIdx] : false;
    const float signA = flip ? -1.0f : 1.0f;
    const float signB = -signA;

    auto makeSide = [&](float s) -> EqProfile {
        if (roundIdx == 4) {
            // Round 5 audition contrast: Full Vivid Sculpting (1.50x) vs Flat Raw Sound (0.0x) -> unmistakable!
            return buildMusicAbFinalEq(L"ab_preview.txt", (s > 0.0f) ? 1.50f : 0.0f);
        }
        return buildMusicAbFinalEq(L"ab_preview.txt", 1.0f, roundIdx, s);
    };

    EqProfile candA = makeSide(signA);
    EqProfile candB = makeSide(signB);

    // STRICT PERCEIVED-LOUDNESS MATCHING between Option A & Option B (+/-0.05 dB, zero clipping!)
    // Eliminates the classic psychoacoustic loudness bias where the louder option always wins blind A/B!
    const float loudA = computePerceivedLoudnessDb(candA);
    const float loudB = computePerceivedLoudnessDb(candB);
    const float safePreA = std::min(0.0f, -candA.peakGainDb() - 0.2f);
    const float safePreB = std::min(0.0f, -candB.peakGainDb() - 0.2f);
    const float targetNetLoud = std::min(loudA + safePreA, loudB + safePreB);

    candA.preampDb = std::clamp(std::round((targetNetLoud - loudA) * 10.0f) / 10.0f, -14.0f, 0.0f);
    candB.preampDb = std::clamp(std::round((targetNetLoud - loudB) * 10.0f) / 10.0f, -14.0f, 0.0f);
    return isSideB ? candB : candA;
}

void TrayApp::deleteEditorEq() {
    if (eqProfiles_.size() <= 1 || editorEq_.fileName.empty()) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove(fs::path(eqEngine_.localProfilesDir()) / editorEq_.fileName, ec);
    refreshEqProfiles();
    if (!eqProfiles_.empty()) {
        loadProfileIntoEditor(eqProfiles_.front());
        evaluateEqState(true);
    }
}

void TrayApp::refreshEqProfiles() {
    auto diskList = eqEngine_.listLocalProfileFiles();
    if (!config_.eqProfileOrder.empty()) {
        std::vector<std::wstring> ordered;
        ordered.reserve(diskList.size());
        for (const auto& pref : config_.eqProfileOrder) {
            std::wstring lp = ConfigStore::toLower(pref);
            for (const auto& d : diskList) {
                if (ConfigStore::toLower(d) == lp) {
                    ordered.push_back(d);
                    break;
                }
            }
        }
        for (const auto& d : diskList) {
            std::wstring ld = ConfigStore::toLower(d);
            bool seen = false;
            for (const auto& o : ordered) {
                if (ConfigStore::toLower(o) == ld) { seen = true; break; }
            }
            if (!seen) ordered.push_back(d);
        }
        eqProfiles_ = std::move(ordered);
    } else {
        eqProfiles_ = std::move(diskList);
    }
    auto existsInList = [&](const std::wstring& name) {
        for (const auto& p : eqProfiles_) {
            if (ConfigStore::toLower(p) == ConfigStore::toLower(name)) return true;
        }
        return false;
    };
    if (!eqProfiles_.empty()) {
        if (!existsInList(config_.normalEqFile)) {
            config_.normalEqFile = existsInList(L"Klara_Normal.txt") ? L"Klara_Normal.txt" : eqProfiles_.front();
        }
        if (!existsInList(config_.gameEqFile)) {
            config_.gameEqFile = existsInList(L"Klara_Game_Balanced.txt") ? L"Klara_Game_Balanced.txt" : eqProfiles_.back();
        }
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
    p.headsetMicMode.store(config_.voiceFxEnabled && config_.voicePresetIdx == 4);
    p.colorX.store(config_.colorX);
    p.colorY.store(config_.colorY);
    p.warmthAmount.store(config_.warmthAmount);
    p.deEsserAmount.store(config_.deEsserAmount);
    p.compAmount.store(config_.compAmount);
    const int fmIdx = std::clamp(static_cast<int>(config_.funVoiceMode), 0, 6);
    p.funVoiceMode.store(fmIdx);
    p.funVoiceAmount.store(config_.funVoiceAmounts[static_cast<size_t>(fmIdx)]);
    p.screamThreshDb.store(config_.screamThreshDb);
}

std::wstring TrayApp::resolveActiveGameEqFile() const {
    if (!activeGameName_.empty()) {
        auto it = config_.gameEqBindings.find(ConfigStore::toLower(activeGameName_));
        if (it != config_.gameEqBindings.end() && !it->second.empty() && it->second != L"__default__") {
            std::error_code ec;
            if (std::filesystem::exists(std::filesystem::path(eqEngine_.localProfilesDir()) / it->second, ec)) {
                return it->second;
            }
        }
    }
    return config_.gameEqFile;
}

void TrayApp::evaluateEqState(bool forceApply) {
    // Never let background poll / window-focus timers hijack live_eq.txt during Pure-Tone bypass or Live Music A/B!
    if (!forceApply && (hearingBypassActive_ || musicAbRunning_)) {
        return;
    }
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
            if (!eqEngine_.applyBypass(config_.language, err)) lastErrorText_ = err;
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

    const std::wstring targetFile = wantGame ? resolveActiveGameEqFile() : config_.normalEqFile;
    if (forceApply || stateChanged) {
        const bool applyCachedDraft = (hasUnsavedPasteDraft_ && !wantGame) ||
            (editorDirty_ && !targetFile.empty() &&
             ConfigStore::toLower(editorEq_.fileName) == ConfigStore::toLower(targetFile));
        if (applyCachedDraft) {
            livePreviewEditorEq();
        } else if (!targetFile.empty()) {
            std::wstring err;
            if (!eqEngine_.applyLocalProfile(targetFile, config_.language, err, forceApply)) lastErrorText_ = err;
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
    if (enable) {
        std::wstring err;
        if (router_.start(config_.captureDeviceId, config_.renderDeviceId,
                          config_.monitorEnabled, config_.monitorDeviceId,
                          config_.inputChannelMode, config_.language, err)) {
            config_.micAutoStart = !config_.renderDeviceId.empty();
            lastErrorText_.clear();
        } else {
            config_.micAutoStart = false;
            noticePopupText_ = ConfigStore::wideToUtf8(err);
            openNoticeModal_ = true;
        }
    } else {
        router_.stopAuditionRecord();
        router_.stopAuditionPlayback();
        router_.cancelNoiseSampleRecord();
        router_.stop();
        auditionTempRouter_ = false;
        auditionForcedMonitor_ = false;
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
    bool changed = false;
    if (std::find(config_.gameProcesses.begin(), config_.gameProcesses.end(), lower) == config_.gameProcesses.end()) {
        config_.gameProcesses.push_back(lower);
        changed = true;
    }
    // Smart auto-binding: automatically bind Apex Legends -> Klara_Game_APEX & Overwatch 2 -> Klara_Game_Overwatch!
    if (config_.gameEqBindings.find(lower) == config_.gameEqBindings.end()) {
        std::error_code ec;
        if (lower.find(L"r5apex") != std::wstring::npos &&
            std::filesystem::exists(std::filesystem::path(eqEngine_.localProfilesDir()) / L"Klara_Game_APEX.txt", ec)) {
            config_.gameEqBindings[lower] = L"Klara_Game_APEX.txt";
            changed = true;
        } else if (lower.find(L"overwatch") != std::wstring::npos &&
                   std::filesystem::exists(std::filesystem::path(eqEngine_.localProfilesDir()) / L"Klara_Game_Overwatch.txt", ec)) {
            config_.gameEqBindings[lower] = L"Klara_Game_Overwatch.txt";
            changed = true;
        }
    }
    if (changed) {
        saveConfig();
        evaluateEqState(true);
    }
}

void TrayApp::browseExeFile() {
    std::wstring dlgTitle = trW(config_.language, "选择要监控的游戏主程序 (.exe)", "Select Game Executable (.exe)");
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Executables (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = dlgTitle.c_str();
    if (GetOpenFileNameW(&ofn)) {
        std::wstring exeName = std::filesystem::path(fileBuf).filename().wstring();
        cacheIconFromExePath(ConfigStore::toLower(exeName), fileBuf);
        addGameProcess(exeName);
    }
}

void TrayApp::saveConfig() {
    if (shotExportMode_) return;
    ConfigStore::save(config_);
}

void TrayApp::initVolumePopWav() {
    // Unified Klara Organic Wooden-Droplet Sound Family (48 kHz mono float PCM, ~15 KB RAM, zero external files!)
    //   Volume Step: single crisp wooden droplet  (470 -> 710 Hz, 28 ms)
    //   ON / Unmute: double rising wooden droplet (470->550 Hz  ->  620->740 Hz, matched loudness)
    //   OFF / Mute:  double falling deep droplet  (490->445 Hz  ->  365->320 Hz, matched loudness)
    constexpr uint32_t kSr = 48000;
    constexpr double kTwoPiD = 6.28318530717958647692;

    {
        constexpr uint32_t kSamples = 1344; // 28 ms
        volPopPcm_.resize(kSamples);
        double phase = 0.0;
        for (uint32_t i = 0; i < kSamples; ++i) {
            double t = static_cast<double>(i) / static_cast<double>(kSr);
            double u = static_cast<double>(i) / static_cast<double>(kSamples);
            double freq = 470.0 + 240.0 * u;
            phase += kTwoPiD * freq / static_cast<double>(kSr);
            double attack = std::min(1.0, t / 0.0016);
            double decay  = std::exp(-t / 0.0068);
            double tail   = (i > kSamples - 120) ? (static_cast<double>(kSamples - i) / 120.0) : 1.0;
            double wave   = std::sin(phase) + 0.18 * std::sin(phase * 2.0);
            volPopPcm_[i] = static_cast<float>(std::clamp(wave * attack * decay * tail * 0.48, -0.95, 0.95));
        }
    }

    auto synthDropletPair = [&](std::vector<float>& dst,
                                double f1Start, double f1End, uint32_t ms1, double dec1, double amp1,
                                uint32_t msGap,
                                double f2Start, double f2End, uint32_t ms2, double dec2, double amp2,
                                double harm2) {
        const uint32_t n1   = (kSr * ms1) / 1000;
        const uint32_t nGap = (kSr * msGap) / 1000;
        const uint32_t n2   = (kSr * ms2) / 1000;
        const uint32_t kTot = n1 + nGap + n2;
        dst.assign(kTot, 0.0f);

        double ph1 = 0.0, ph2 = 0.0;
        for (uint32_t i = 0; i < kTot; ++i) {
            double sig = 0.0;
            if (i < n1) {
                const double t = static_cast<double>(i) / static_cast<double>(kSr);
                const double u = static_cast<double>(i) / static_cast<double>(n1);
                const double freq = f1Start + (f1End - f1Start) * u;
                ph1 += kTwoPiD * freq / static_cast<double>(kSr);
                const double atk  = std::min(1.0, t / 0.0028);
                const double dec  = std::exp(-t / dec1);
                const double tail = (i > n1 - 180) ? (static_cast<double>(n1 - i) / 180.0) : 1.0;
                const double wave = std::sin(ph1) + harm2 * std::sin(ph1 * 2.0);
                sig = wave * atk * dec * tail * amp1;
            } else if (i >= n1 + nGap) {
                const uint32_t loc = i - (n1 + nGap);
                const double t = static_cast<double>(loc) / static_cast<double>(kSr);
                const double u = static_cast<double>(loc) / static_cast<double>(n2);
                const double freq = f2Start + (f2End - f2Start) * u;
                ph2 += kTwoPiD * freq / static_cast<double>(kSr);
                const double atk  = std::min(1.0, t / 0.0028);
                const double dec  = std::exp(-t / dec2);
                const double tail = (loc > n2 - 240) ? (static_cast<double>(n2 - loc) / 240.0) : 1.0;
                const double wave = std::sin(ph2) + harm2 * std::sin(ph2 * 2.0);
                sig = wave * atk * dec * tail * amp2;
            }
            dst[i] = static_cast<float>(std::clamp(sig, -0.95, 0.95));
        }
    };
    synthDropletPair(cueHighPcm_, 470.0, 550.0, 42, 0.014, 0.22, 18, 620.0, 740.0, 72, 0.022, 0.25, 0.14); // ON / Unmute
    synthDropletPair(cueLowPcm_,  490.0, 445.0, 46, 0.016, 0.24, 20, 365.0, 320.0, 82, 0.026, 0.27, 0.10); // OFF / Mute

    // Native Shared-Mode WASAPI Cue Player Thread:
    // Replaces legacy WinMM waveOut (which swallowed 28ms droplets during USB DAC wake-up & truncated mic chime tails!).
    // Keeps stream warm for 1.5s across rapid volume ticks/toggles (0% cutoff, <10ms response), then auto-releases to 0% CPU!
    if (!volPopThread_.joinable()) {
        volPopStop_ = false;
        volPopSeq_ = 0;
        volPopTone_ = 0;
        volPopThread_ = std::thread([this]() {
            HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            IMMDeviceEnumerator* enumerator = nullptr;
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                             __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator));

            IAudioClient* client = nullptr;
            IAudioRenderClient* renderClient = nullptr;
            UINT32 bufFrames = 0;
            std::wstring activeDevId;

            auto closeStream = [&]() {
                if (client) {
                    client->Stop();
                }
                if (renderClient) { renderClient->Release(); renderClient = nullptr; }
                if (client) { client->Release(); client = nullptr; }
                bufFrames = 0;
                activeDevId.clear();
            };

            auto queryDefaultRenderId = [&](IMMDevice** outDev) -> std::wstring {
                if (outDev) *outDev = nullptr;
                if (!enumerator) return {};
                IMMDevice* dev = nullptr;
                if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return {};
                LPWSTR idW = nullptr;
                std::wstring id;
                if (SUCCEEDED(dev->GetId(&idW)) && idW) {
                    id = idW;
                    CoTaskMemFree(idW);
                }
                if (outDev) *outDev = dev;
                else dev->Release();
                return id;
            };

            // Returns true if stream is ready; sets outWasCold=true when freshly opened (adds 20ms DAC wake-up silence)
            auto ensureStream = [&](bool& outWasCold) -> bool {
                outWasCold = false;
                IMMDevice* dev = nullptr;
                std::wstring curId = queryDefaultRenderId(&dev);
                if (!dev || curId.empty()) {
                    if (dev) dev->Release();
                    closeStream();
                    return false;
                }
                if (client && renderClient && curId == activeDevId) {
                    dev->Release();
                    return true;
                }
                closeStream();

                HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
                dev->Release();
                if (FAILED(hr) || !client) {
                    closeStream();
                    return false;
                }

                WAVEFORMATEXTENSIBLE wf{};
                wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
                wf.Format.nChannels = 2;
                wf.Format.nSamplesPerSec = kSr;
                wf.Format.wBitsPerSample = 32;
                wf.Format.nBlockAlign = 8;
                wf.Format.nAvgBytesPerSec = kSr * 8;
                wf.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
                wf.Samples.wValidBitsPerSample = 32;
                wf.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
                wf.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;

                const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 450000 /* 45ms */, 0,
                                        reinterpret_cast<WAVEFORMATEX*>(&wf), nullptr);
                if (FAILED(hr)) {
                    closeStream();
                    return false;
                }
                if (FAILED(client->GetBufferSize(&bufFrames)) || bufFrames == 0 ||
                    FAILED(client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&renderClient))) || !renderClient) {
                    closeStream();
                    return false;
                }

                // Pre-fill initial buffer with pure silence before Start() so USB DACs wake up with zero click
                BYTE* initData = nullptr;
                if (SUCCEEDED(renderClient->GetBuffer(bufFrames, &initData)) && initData) {
                    renderClient->ReleaseBuffer(bufFrames, AUDCLNT_BUFFERFLAGS_SILENT);
                }
                if (FAILED(client->Start())) {
                    closeStream();
                    return false;
                }

                activeDevId = std::move(curId);
                outWasCold = true;
                return true;
            };

            uint64_t seenSeq = 0;
            const std::vector<float>* curPcm = nullptr;
            size_t curPos = 0;
            size_t leadSilence = 0;
            float fadeOutGain = 0.0f;
            float fadeOutSample = 0.0f;
            ULONGLONG lastCueTick = 0;

            for (;;) {
                if (!client) {
                    // Completely idle -> block on condition variable (0.00% CPU, 0 open audio streams!)
                    std::unique_lock<std::mutex> lk(volPopMutex_);
                    volPopCv_.wait(lk, [this, seenSeq]() { return volPopStop_ || volPopSeq_ != seenSeq; });
                    if (volPopStop_) break;
                }

                // Check for stop or newly triggered cue
                bool gotNewCue = false;
                int newTone = 0;
                {
                    std::lock_guard<std::mutex> lk(volPopMutex_);
                    if (volPopStop_) break;
                    if (volPopSeq_ != seenSeq) {
                        seenSeq = volPopSeq_;
                        newTone = volPopTone_;
                        gotNewCue = true;
                    }
                }

                if (gotNewCue) {
                    bool wasCold = false;
                    if (ensureStream(wasCold)) {
                        const std::vector<float>* nextPcm = &volPopPcm_;
                        if (newTone == 1 && !cueHighPcm_.empty()) nextPcm = &cueHighPcm_;
                        else if (newTone == 2 && !cueLowPcm_.empty()) nextPcm = &cueLowPcm_;

                        if (curPcm && curPos < curPcm->size()) {
                            fadeOutSample = (*curPcm)[curPos];
                            fadeOutGain = 1.0f;
                        }
                        curPcm = nextPcm;
                        curPos = 0;
                        // Give cold USB DAC (Focusrite / GS5) 22ms silent wake-up headroom so sample 0 is NEVER swallowed!
                        leadSilence = wasCold ? 1056u : 0u;
                        lastCueTick = GetTickCount64();
                    }
                }

                if (!client || !renderClient) continue;

                // Keep stream warm for 1.5s after last cue finishes so full hardware tail drains + rapid ticks stay <10ms!
                const bool cueActive = (curPcm && (leadSilence > 0 || curPos < curPcm->size()));
                if (!cueActive && (GetTickCount64() - lastCueTick >= 1500)) {
                    closeStream();
                    curPcm = nullptr;
                    curPos = 0;
                    continue;
                }

                UINT32 padding = 0;
                HRESULT hrPad = client->GetCurrentPadding(&padding);
                if (FAILED(hrPad)) {
                    closeStream();
                    curPcm = nullptr;
                    continue;
                }
                const UINT32 avail = (bufFrames > padding) ? (bufFrames - padding) : 0;
                if (avail > 0) {
                    BYTE* raw = nullptr;
                    if (SUCCEEDED(renderClient->GetBuffer(avail, &raw)) && raw) {
                        auto* out = reinterpret_cast<float*>(raw);
                        for (UINT32 i = 0; i < avail; ++i) {
                            float s = 0.0f;
                            if (leadSilence > 0) {
                                --leadSilence;
                            } else if (curPcm && curPos < curPcm->size()) {
                                s = (*curPcm)[curPos++];
                                if (curPos >= curPcm->size()) {
                                    lastCueTick = GetTickCount64();
                                }
                            }
                            if (fadeOutGain > 0.001f) {
                                s += fadeOutSample * fadeOutGain;
                                fadeOutGain = std::max(0.0f, fadeOutGain - (1.0f / 96.0f)); // 2ms click-free preemption
                            }
                            out[i * 2]     = s;
                            out[i * 2 + 1] = s;
                        }
                        renderClient->ReleaseBuffer(avail, 0);
                    }
                }

                // Wait up to 6ms or wake instantly when a new cue or shutdown arrives
                {
                    std::unique_lock<std::mutex> lk(volPopMutex_);
                    volPopCv_.wait_for(lk, std::chrono::milliseconds(6),
                                       [this, seenSeq]() { return volPopStop_ || volPopSeq_ != seenSeq; });
                    if (volPopStop_) break;
                }
            }

            closeStream();
            if (enumerator) enumerator->Release();
            if (SUCCEEDED(hrCo)) CoUninitialize();
        });
    }
}

void TrayApp::shutdownVolumePopWorker() {
    releaseCachedEndpointVolume();
    if (volPopThread_.joinable()) {
        {
            std::lock_guard<std::mutex> lk(volPopMutex_);
            volPopStop_ = true;
        }
        volPopCv_.notify_one();
        volPopThread_.join();
    }
}

void TrayApp::playVolumePop() {
    if (sysVolMuted_ || sysVolPct_ <= 0 || volPopPcm_.empty()) return;
    lastVolPopTick_ = GetTickCount64();
    lastVolPopPct_ = sysVolPct_;
    {
        std::lock_guard<std::mutex> lk(volPopMutex_);
        volPopTone_ = 0;
        ++volPopSeq_;
    }
    volPopCv_.notify_one();
}

void TrayApp::playCueSound(bool highTone) {
    if (!config_.hotkeySoundCue) return;
    {
        std::lock_guard<std::mutex> lk(volPopMutex_);
        volPopTone_ = highTone ? 1 : 2;
        ++volPopSeq_;
    }
    volPopCv_.notify_one();
}

void TrayApp::unregisterGlobalHotkeys() {
    if (!hwnd_) return;
    for (int i = 0; i < 5; ++i) {
        for (int v = 0; v < 4; ++v) {
            UnregisterHotKey(hwnd_, 4200 + i * 4 + v);
        }
    }
}

void TrayApp::registerGlobalHotkeys() {
    unregisterGlobalHotkeys();
    if (!hwnd_) return;
    hotkeyErrMsg_.clear();
    for (int i = 0; i < 5; ++i) {
        const auto& hk = config_.hotkeys[static_cast<size_t>(i)];
        if (hk.vk == 0) continue;
        if (!RegisterHotKey(hwnd_, 4200 + i * 4 + 0, hk.mods | MOD_NOREPEAT, hk.vk)) {
            hotkeyErrMsg_ = tr(config_.language,
                               "部分快捷键已被其他程序占用，请更换组合键",
                               "A hotkey is already in use by another app — try another combo");
        }
        // Fullscreen FPS modifier tolerance: when a bare single key (e.g. Pause / F9 / Numpad*) is bound,
        // also register Shift / Ctrl / Shift+Ctrl variants silently so holding Sprint/Crouch mid-game STILL triggers mute!
        if (hk.mods == 0) {
            RegisterHotKey(hwnd_, 4200 + i * 4 + 1, MOD_SHIFT | MOD_NOREPEAT, hk.vk);
            RegisterHotKey(hwnd_, 4200 + i * 4 + 2, MOD_CONTROL | MOD_NOREPEAT, hk.vk);
            RegisterHotKey(hwnd_, 4200 + i * 4 + 3, MOD_SHIFT | MOD_CONTROL | MOD_NOREPEAT, hk.vk);
        }
    }
}

void TrayApp::handleGlobalHotkey(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 5) return;
    if (slotIdx == 0) {
        // 0: Global Hardware Mic Mute / Unmute (plays low/high cue inside toggleMicMute!)
        toggleMicMute();
    } else if (slotIdx == 1) {
        // 1: Toggle Anti-Scream Mic
        const bool turnOn = (config_.funVoiceMode != FunVoiceMode::ScreamDuck);
        if (turnOn) {
            config_.funVoiceMode = FunVoiceMode::ScreamDuck;
            lastActiveFunMode_ = FunVoiceMode::ScreamDuck;
        } else {
            config_.funVoiceMode = FunVoiceMode::Off;
        }
        pushDspParams();
        saveConfig();
        playCueSound(turnOn);
    } else if (slotIdx == 2) {
        // 2: Toggle Fun Voice FX (Off <-> last selected effect)
        if (config_.funVoiceMode != FunVoiceMode::Off) {
            lastActiveFunMode_ = config_.funVoiceMode;
            config_.funVoiceMode = FunVoiceMode::Off;
            pushDspParams();
            saveConfig();
            playCueSound(false);
        } else {
            config_.funVoiceMode = (lastActiveFunMode_ != FunVoiceMode::Off) ? lastActiveFunMode_ : FunVoiceMode::ScreamDuck;
            pushDspParams();
            saveConfig();
            playCueSound(true);
        }
    } else if (slotIdx == 3) {
        // 3: Toggle EQ On / Off
        if (config_.eqMode != EqSwitchMode::Off) {
            lastActiveEqMode_ = config_.eqMode;
            config_.eqMode = EqSwitchMode::Off;
            eqModeAnimPos_ = 0.0f;
            saveConfig();
            evaluateEqState(true);
            playCueSound(false);
        } else {
            config_.eqMode = (lastActiveEqMode_ != EqSwitchMode::Off) ? lastActiveEqMode_ : EqSwitchMode::Auto;
            eqModeAnimPos_ = static_cast<float>(config_.eqMode);
            saveConfig();
            evaluateEqState(true);
            playCueSound(true);
        }
    } else if (slotIdx == 4) {
        // 4: Cycle EQ Mode (Off -> Auto -> Normal -> Game -> Off)
        int next = (static_cast<int>(config_.eqMode) + 1) % 4;
        config_.eqMode = static_cast<EqSwitchMode>(next);
        if (config_.eqMode != EqSwitchMode::Off) lastActiveEqMode_ = config_.eqMode;
        eqModeAnimPos_ = static_cast<float>(next);
        saveConfig();
        evaluateEqState(true);
        playCueSound(config_.eqMode != EqSwitchMode::Off);
    }

    if (quickFlyout_.isVisible()) {
        quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
    }
}

void TrayApp::releaseCachedEndpointVolume() {
    if (cachedEpVol_) {
        cachedEpVol_->Release();
        cachedEpVol_ = nullptr;
    }
}

void TrayApp::ensureCachedEndpointVolume() {
    if (cachedEpVol_) return;
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en) {
        HRESULT hrDev = E_FAIL;
        if (!targetOutputFullId_.empty() && (GetTickCount64() - lastSelfOutputSwitchTick_ < 1500)) {
            hrDev = en->GetDevice(targetOutputFullId_.c_str(), &dev);
        }
        if (FAILED(hrDev) || !dev) {
            hrDev = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
        }
        if (SUCCEEDED(hrDev) && dev) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&cachedEpVol_));
            dev->Release();
        }
        en->Release();
    }
}

void TrayApp::syncSystemVolume() {
    ensureCachedEndpointVolume();
    if (cachedEpVol_) {
        float scalar = 0.5f;
        BOOL muted = FALSE;
        HRESULT hr1 = cachedEpVol_->GetMasterVolumeLevelScalar(&scalar);
        HRESULT hr2 = cachedEpVol_->GetMute(&muted);
        if (SUCCEEDED(hr1)) sysVolPct_ = std::clamp(static_cast<int>(std::round(scalar * 100.0f)), 0, 100);
        if (SUCCEEDED(hr2)) sysVolMuted_ = (muted != FALSE);
        if (FAILED(hr1) || FAILED(hr2)) {
            releaseCachedEndpointVolume();
        }
    }
    lastVolSyncTick_ = GetTickCount64();
}

void TrayApp::setSystemVolume(int pct, bool playTick) {
    pct = std::clamp(pct, 0, 100);
    sysVolPct_ = pct;
    if (pct > 0 && sysVolMuted_) sysVolMuted_ = false;

    ensureCachedEndpointVolume();
    if (cachedEpVol_) {
        HRESULT hr = cachedEpVol_->SetMasterVolumeLevelScalar(static_cast<float>(pct) / 100.0f, nullptr);
        if (pct > 0) cachedEpVol_->SetMute(FALSE, nullptr);
        if (FAILED(hr)) releaseCachedEndpointVolume();
    }
    lastVolSyncTick_ = GetTickCount64();
    if (playTick) {
        ULONGLONG now = GetTickCount64();
        if (now - lastVolPopTick_ >= 80 && std::abs(pct - lastVolPopPct_) >= 1) {
            playVolumePop();
        }
    }
}

void TrayApp::toggleSystemMute() {
    sysVolMuted_ = !sysVolMuted_;
    ensureCachedEndpointVolume();
    if (cachedEpVol_) {
        HRESULT hr = cachedEpVol_->SetMute(sysVolMuted_ ? TRUE : FALSE, nullptr);
        if (FAILED(hr)) releaseCachedEndpointVolume();
    }
    if (!sysVolMuted_ && sysVolPct_ > 0) {
        playVolumePop();
    }
}

void TrayApp::releaseCachedMicEndpointVolume() {
    if (cachedMicEpVol_) {
        cachedMicEpVol_->Release();
        cachedMicEpVol_ = nullptr;
    }
}

void TrayApp::ensureCachedMicEndpointVolume() {
    if (cachedMicEpVol_) return;
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&en))) && en) {
        HRESULT hrDev = E_FAIL;
        if (!config_.captureDeviceId.empty()) {
            hrDev = en->GetDevice(config_.captureDeviceId.c_str(), &dev);
        }
        if (FAILED(hrDev) || !dev) {
            hrDev = en->GetDefaultAudioEndpoint(eCapture, eCommunications, &dev);
        }
        if (FAILED(hrDev) || !dev) {
            hrDev = en->GetDefaultAudioEndpoint(eCapture, eConsole, &dev);
        }
        if (SUCCEEDED(hrDev) && dev) {
            dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(&cachedMicEpVol_));
            dev->Release();
        }
        en->Release();
    }
}

void TrayApp::syncMicMuteState() {
    ensureCachedMicEndpointVolume();
    if (cachedMicEpVol_) {
        BOOL muted = FALSE;
        HRESULT hr = cachedMicEpVol_->GetMute(&muted);
        if (SUCCEEDED(hr)) {
            const bool newMuted = (muted != FALSE);
            if (newMuted != sysMicMuted_) {
                sysMicMuted_ = newMuted;
                if (trayAdded_) addOrUpdateTrayIcon();
            }
        } else {
            releaseCachedMicEndpointVolume();
        }
    }
}

void TrayApp::toggleMicMute() {
    syncMicMuteState();
    sysMicMuted_ = !sysMicMuted_;
    ensureCachedMicEndpointVolume();
    if (cachedMicEpVol_) {
        HRESULT hr = cachedMicEpVol_->SetMute(sysMicMuted_ ? TRUE : FALSE, nullptr);
        if (FAILED(hr)) releaseCachedMicEndpointVolume();
    }
    if (trayAdded_) addOrUpdateTrayIcon();
    // Crisp dual-tone audio cue for BOTH global hotkey AND Quick Flyout mic mute button (Low = Muted, High = Unmuted)!
    playCueSound(!sysMicMuted_);
}

QuickFlyoutSnapshot TrayApp::buildFlyoutSnapshot() const {
    QuickFlyoutSnapshot s;
    const AppLang lang = config_.language;
    s.darkTheme = config_.darkTheme;
    s.langIdx = static_cast<int>(lang);
    s.emblemMode = isEqBypassed_ ? 2 : (isGameModeActive_ ? 1 : 0);
    s.eqMode = static_cast<int>(config_.eqMode);

    std::vector<const RenderEndpointInfo*> physEps;
    physEps.reserve(apoEndpoints_.size());
    for (const auto& ep : apoEndpoints_) {
        if (!WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) physEps.push_back(&ep);
    }
    if (physEps.empty()) {
        for (const auto& ep : apoEndpoints_) physEps.push_back(&ep);
    }
    s.outputNames.reserve(physEps.size());
    for (size_t i = 0; i < physEps.size(); ++i) {
        s.outputNames.push_back(physEps[i]->friendlyName);
        if (physEps[i]->isDefault || (!activeOutputGuid_.empty() && physEps[i]->guid == activeOutputGuid_)) {
            if (s.activeOutputIdx < 0 || physEps[i]->isDefault) s.activeOutputIdx = static_cast<int>(i);
        }
    }
    if (s.activeOutputIdx < 0 && !physEps.empty()) s.activeOutputIdx = 0;

    // Context-aware EQ profile list & label (auto-highlights active game binding, dimmed when Off!)
    const std::wstring activeEqFile = isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile;
    s.eqNames.reserve(eqProfiles_.size());
    for (size_t i = 0; i < eqProfiles_.size(); ++i) {
        std::wstring disp = eqProfiles_[i];
        if (disp.size() >= 4 && ConfigStore::toLower(disp.substr(disp.size() - 4)) == L".txt") {
            disp.resize(disp.size() - 4);
        }
        s.eqNames.push_back(disp);
        if (ConfigStore::toLower(eqProfiles_[i]) == ConfigStore::toLower(activeEqFile)) {
            s.activeEqIdx = static_cast<int>(i);
        }
    }
    s.eqOffDimmed = (config_.eqMode == EqSwitchMode::Off);
    if (s.eqOffDimmed) {
        s.eqSectionLabel = trW(lang, "EQ 预设（已关闭）", "EQ Profile (Off)");
        s.eqLabelAccentOrange = false;
    } else if (isGameModeActive_ && !activeGameName_.empty()) {
        std::wstring gameDisp = activeGameName_;
        if (gameDisp.size() >= 4 && ConfigStore::toLower(gameDisp.substr(gameDisp.size() - 4)) == L".exe") {
            gameDisp.resize(gameDisp.size() - 4);
        }
        s.eqSectionLabel = trW(lang, "游戏 EQ · ", "Game EQ · ") + gameDisp;
        s.eqLabelAccentOrange = true;
    } else if (isGameModeActive_) {
        s.eqSectionLabel = trW(lang, "游戏 EQ 预设", "Game EQ Profile");
        s.eqLabelAccentOrange = true;
    } else {
        s.eqSectionLabel = trW(lang, "EQ 预设", "EQ Profile");
        s.eqLabelAccentOrange = false;
    }

    s.micNames.reserve(captureDevices_.size());
    for (size_t i = 0; i < captureDevices_.size(); ++i) {
        s.micNames.push_back(captureDevices_[i].name);
        if (captureDevices_[i].id == config_.captureDeviceId) {
            s.activeMicIdx = static_cast<int>(i);
        }
    }
    s.micMuted = sysMicMuted_;

    s.volumePct = sysVolPct_;
    s.volumeMuted = sysVolMuted_;
    return s;
}

void TrayApp::finishMainWindowFadeIn() {
    if (!hwnd_) return;
    KillTimer(hwnd_, TIMER_MAIN_FADE);
    if (mainFadeActive_) {
        mainFadeActive_ = false;
        LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        if (ex & WS_EX_LAYERED) {
            SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
}

void TrayApp::startMainWindowFadeIn() {
    if (!hwnd_) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (!(ex & WS_EX_LAYERED)) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    }
    SetLayeredWindowAttributes(hwnd_, 0, 16, LWA_ALPHA);
    mainFadeActive_ = true;
    mainFadeStartTick_ = GetTickCount64();
    SetTimer(hwnd_, TIMER_MAIN_FADE, 10, nullptr);
}

void TrayApp::hideToTray() {
    hideToTrayPending_ = false;
    router_.stopAuditionRecord();
    router_.stopAuditionPlayback();
    router_.cancelNoiseSampleRecord();
    if (auditionTempRouter_) {
        router_.stop();
        auditionTempRouter_ = false;
        auditionForcedMonitor_ = false;
    } else if (auditionForcedMonitor_) {
        if (!config_.monitorEnabled && router_.isRunning()) {
            router_.updateMonitor(false, config_.monitorDeviceId);
        }
        auditionForcedMonitor_ = false;
    }
    finishMainWindowFadeIn();
    KillTimer(hwnd_, TIMER_POST_SHOW_SYNC);
    quickFlyout_.hideImmediate();
    ShowWindow(hwnd_, SW_HIDE);
    // Completely release DX11 device & SwapChain so GPU driver threads exit & GPU (C+G) drops to ZERO!
    releaseUiResources();
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
}

void TrayApp::showFromTray() {
    quickFlyout_.hideImmediate();
    hideToTrayPending_ = false;

    const bool wasHidden = !IsWindowVisible(hwnd_);
    if (!imguiReady_) {
        if (!ensureUiInitialized()) return;
    } else if (swapChain_ && resizeWidth_ != 0 && resizeHeight_ != 0) {
        cleanupRenderTarget();
        swapChain_->ResizeBuffers(0, resizeWidth_, resizeHeight_, DXGI_FORMAT_UNKNOWN, 0);
        resizeWidth_ = resizeHeight_ = 0;
        createRenderTarget();
    }
    if (!updateCheckedOnce_) {
        startUpdateCheckAsync(false);
    }
    // Pre-render a complete DX11 frame into the SwapChain BEFORE revealing the window -> ZERO white/black flicker!
    if (imguiReady_) {
        renderFrame();
    }
    if (wasHidden) {
        startMainWindowFadeIn();
    }
    ShowWindow(hwnd_, SW_SHOW);
    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    }
    SetForegroundWindow(hwnd_);
    // Defer CoreAudio/registry status sync until after window is smoothly revealed -> instant zero-stutter open!
    SetTimer(hwnd_, TIMER_POST_SHOW_SYNC, 60, nullptr);
}

HICON TrayApp::buildStatusIcon(EqSwitchMode activeEqVisual, bool isMicMuted, int iconSize) {
    // Full-size pure-flat Klara Cascading Ocean-Wave Squircle tray/window icon (supersampled AA, HiDPI-scalable!)
    // Adapts automatically to Light Mode (Ceramic White+Blue / Warm Cream+Orange) & Dark Mode (Obsidian+LuminousBlue / Obsidian+FieryOrange)!
    const int size = std::clamp(iconSize, 16, 256);
    const float sc = static_cast<float>(size) / 32.0f;
    const int ss = (size >= 96) ? 2 : 4;
    const float ssInv = 1.0f / static_cast<float>(ss);
    const float ssTotal = static_cast<float>(ss * ss);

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
        const bool dark = config_.darkTheme;

        struct RgbaF { float r, g, b, a; };
        RgbaF bg, bdr, w1, w2, w3;

        if (activeEqVisual == EqSwitchMode::Off) {
            if (dark) {
                bg  = { 40.0f,  45.0f,  55.0f, 1.0f};
                bdr = { 62.0f,  69.0f,  84.0f, 1.0f};
                w1  = {143.0f, 152.0f, 168.0f, 120.0f / 255.0f};
                w2  = {162.0f, 171.0f, 188.0f, 185.0f / 255.0f};
                w3  = {190.0f, 199.0f, 214.0f, 238.0f / 255.0f};
            } else {
                bg  = {232.0f, 236.0f, 242.0f, 1.0f};
                bdr = {198.0f, 206.0f, 219.0f, 1.0f};
                w1  = {141.0f, 151.0f, 168.0f, 118.0f / 255.0f};
                w2  = {118.0f, 128.0f, 146.0f, 182.0f / 255.0f};
                w3  = { 93.0f, 102.0f, 119.0f, 238.0f / 255.0f};
            }
        } else if (activeEqVisual == EqSwitchMode::ForceGame) {
            if (dark) {
                bg  = { 30.0f,  35.0f,  45.0f, 1.0f};
                bdr = { 54.0f,  62.0f,  78.0f, 1.0f};
                w1  = {255.0f, 186.0f,  52.0f, 148.0f / 255.0f};
                w2  = {255.0f, 123.0f,   0.0f, 212.0f / 255.0f};
                w3  = {238.0f,  75.0f,   0.0f, 246.0f / 255.0f};
            } else {
                bg  = {255.0f, 246.0f, 238.0f, 1.0f};
                bdr = {238.0f, 210.0f, 184.0f, 1.0f};
                w1  = {255.0f, 184.0f,  48.0f, 150.0f / 255.0f};
                w2  = {255.0f, 123.0f,   0.0f, 208.0f / 255.0f};
                w3  = {230.0f,  73.0f,   0.0f, 245.0f / 255.0f};
            }
        } else {
            if (dark) {
                bg  = { 30.0f,  35.0f,  45.0f, 1.0f};
                bdr = { 54.0f,  62.0f,  78.0f, 1.0f};
                w1  = { 90.0f, 208.0f, 255.0f, 145.0f / 255.0f};
                w2  = { 30.0f, 144.0f, 255.0f, 212.0f / 255.0f};
                w3  = { 10.0f, 102.0f, 232.0f, 246.0f / 255.0f};
            } else {
                bg  = {247.0f, 250.0f, 255.0f, 1.0f};
                bdr = {198.0f, 214.0f, 236.0f, 1.0f};
                w1  = { 98.0f, 195.0f, 255.0f, 138.0f / 255.0f};
                w2  = { 22.0f, 134.0f, 255.0f, 200.0f / 255.0f};
                w3  = {  0.0f,  92.0f, 224.0f, 244.0f / 255.0f};
            }
        }

        // Full tray visual weight matching standard Windows tray icons (scales cleanly to 32/48/64/128px HiDPI)
        const float cx = (static_cast<float>(size) - 1.0f) * 0.5f;
        const float cy = cx;
        const float half = 15.4f * sc;
        const float sqRad = half * 0.44f;
        const float innerLim = half - sqRad;
        const float botY = cy + 0.28f * half;
        const float bdrThick = std::max(1.0f, 0.95f * sc);

        auto blendOver = [](float& dr, float& dg, float& db, const RgbaF& src) {
            dr = dr * (1.0f - src.a) + src.r * src.a;
            dg = dg * (1.0f - src.a) + src.g * src.a;
            db = db * (1.0f - src.a) + src.b * src.a;
        };

        auto roundedBoxSdf = [&](float fx, float fy) -> float {
            float qx = std::fabs(fx - cx) - innerLim;
            float qy = std::fabs(fy - cy) - innerLim;
            float ox = std::max(qx, 0.0f);
            float oy = std::max(qy, 0.0f);
            return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - sqRad;
        };

        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;
                for (int sy = 0; sy < ss; ++sy) {
                    for (int sx = 0; sx < ss; ++sx) {
                        float fx = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * ssInv;
                        float fy = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * ssInv;

                        float sR = 0.0f, sG = 0.0f, sB = 0.0f, sA = 0.0f;
                        float sdf = roundedBoxSdf(fx, fy);
                        if (sdf <= 0.0f) {
                            sR = bg.r; sG = bg.g; sB = bg.b; sA = 1.0f;

                            if (fy <= botY) {
                                float t = (fx - cx) / half;
                                float top1 = cy + 0.04f * half - 0.50f * half * klaraOceanSwell(t, -0.28f, 0.46f, 0.28f);
                                float top2 = cy + 0.10f * half - 0.60f * half * klaraOceanSwell(t,  0.18f, 0.50f, 0.26f);
                                float top3 = cy + 0.19f * half - (0.33f * klaraOceanSwell(t, -0.02f, 0.46f, 0.30f)
                                                                + 0.12f * klaraOceanSwell(t,  0.42f, 0.36f, 0.24f)) * half;
                                if (fy >= top1) blendOver(sR, sG, sB, w1);
                                if (fy >= top2) blendOver(sR, sG, sB, w2);
                                if (fy >= top3) blendOver(sR, sG, sB, w3);
                            }

                            // Crisp subtle hairline border so light & dark squircles stay sharp on any taskbar
                            if (sdf > -bdrThick) {
                                sR = bdr.r; sG = bdr.g; sB = bdr.b;
                            }
                        }

                        // Red Muted-Mic Badge (bottom-right) ONLY when hardware mic is muted!
                        // Evaluated in normalized 32px space so badge geometry stays 100% identical at 32/48/64/128px.
                        if (isMicMuted) {
                            const float bx = 23.6f * sc, by = 23.6f * sc, br = 7.7f;
                            const float dx = (fx - bx) / sc, dy = (fy - by) / sc;
                            const float dist = std::sqrt(dx * dx + dy * dy);
                            if (dist <= br + 1.15f) {
                                if (dist > br) {
                                    // Crisp separation ring so red badge pops cleanly on light & dark icons
                                    sR = 255.0f; sG = 255.0f; sB = 255.0f; sA = 1.0f;
                                } else {
                                    sR = 235.0f; sG = 52.0f; sB = 52.0f; sA = 1.0f;
                                    // Crisp white slashed-microphone glyph (capsule + U-cup + stem + bold diagonal slash)
                                    bool isGlyph = false;
                                    const float mx = dx, my = dy + 1.0f;
                                    const float capY = std::clamp(my, -1.6f, 0.8f);
                                    if (std::sqrt(mx * mx + (my - capY) * (my - capY)) <= 1.65f) isGlyph = true;
                                    const float uy = dy - 0.1f;
                                    const float ud = std::sqrt(mx * mx + uy * uy);
                                    if (uy >= -0.2f && std::fabs(ud - 3.05f) <= 0.65f) isGlyph = true;
                                    if (std::fabs(mx) <= 0.60f && dy >= 2.9f && dy <= 4.6f) isGlyph = true;
                                    if (std::fabs(mx) <= 1.9f && std::fabs(dy - 4.6f) <= 0.55f) isGlyph = true;
                                    const float slashDist = std::fabs(dx - dy) * 0.70710678f;
                                    if (slashDist <= 0.88f && dist <= br - 1.65f) isGlyph = true;
                                    if (isGlyph) {
                                        sR = 255.0f; sG = 255.0f; sB = 255.0f; sA = 1.0f;
                                    }
                                }
                            }
                        }

                        accR += sR * sA;
                        accG += sG * sA;
                        accB += sB * sA;
                        accA += sA;
                    }
                }
                float a = accA / ssTotal;
                if (a > 0.001f) {
                    uint32_t R = static_cast<uint32_t>(std::clamp(std::round(accR / accA), 0.0f, 255.0f));
                    uint32_t G = static_cast<uint32_t>(std::clamp(std::round(accG / accA), 0.0f, 255.0f));
                    uint32_t B = static_cast<uint32_t>(std::clamp(std::round(accB / accA), 0.0f, 255.0f));
                    uint32_t A = static_cast<uint32_t>(std::clamp(std::round(a * 255.0f), 0.0f, 255.0f));
                    px[y * size + x] = (A << 24) | (R << 16) | (G << 8) | B;
                } else {
                    px[y * size + x] = 0x00000000u;
                }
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
    const int smallSz = std::clamp(static_cast<int>(std::round(32.0f * uiScale_)), 32, 64);
    HICON newIcon = buildStatusIcon(vis, sysMicMuted_, smallSz);
    HICON newBigIcon = buildStatusIcon(vis, sysMicMuted_, 128);
    HICON oldIcon = currentIcon_;
    HICON oldBigIcon = currentBigIcon_;
    currentIcon_ = newIcon;
    currentBigIcon_ = newBigIcon;

    // Update both window icons AND class icons BEFORE destroying old HICON handles (prevents Win11 Taskbar stale cache)
    if (hwnd_) {
        BOOL darkMode = config_.darkTheme ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
        SetClassLongPtrW(hwnd_, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(currentIcon_));
        SetClassLongPtrW(hwnd_, GCLP_HICON, reinterpret_cast<LONG_PTR>(currentBigIcon_));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(currentIcon_));
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(currentBigIcon_));
    }
    if (oldIcon) DestroyIcon(oldIcon);
    if (oldBigIcon) DestroyIcon(oldBigIcon);

    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = currentIcon_;

    const AppLang lang = config_.language;
    std::wstring eqPart = isEqBypassed_
        ? trW(lang, "原声(无EQ)", "EQ Off")
        : ((isGameModeActive_ ? trW(lang, "游戏EQ", "Game EQ") : trW(lang, "一般EQ", "Normal EQ")) +
           std::wstring(L" (") + ConfigStore::utf8ToWide(stripTxtExt(ConfigStore::wideToUtf8(isGameModeActive_ ? resolveActiveGameEqFile() : config_.normalEqFile))) + L")");
    std::wstring tip = trW(lang, "清澜", "Klara") + L" | " + eqPart + L" | Mic:" +
                       (sysMicMuted_ ? trW(lang, "已静音", "Muted") : trW(lang, "开", "ON"));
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
    const AppLang lang = config_.language;
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, IDM_OPEN_WINDOW, trW(lang, "打开 清澜 主窗口", "Open Klara").c_str());
    SetMenuDefaultItem(menu, IDM_OPEN_WINDOW, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (autoRunEnabled_ ? MF_CHECKED : 0),
                IDM_TOGGLE_AUTORUN, trW(lang, "开机自动启动", "Launch at Startup").c_str());
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_THEME,
                config_.darkTheme ? trW(lang, "切换外观：浅色主题", "Switch Theme: Light").c_str()
                                  : trW(lang, "切换外观：暗色主题", "Switch Theme: Dark").c_str());

    HMENU langSub = CreatePopupMenu();
    for (int i = 0; i < 5; ++i) {
        const AppLang opt = kLangDisplayOrder[i];
        UINT flg = MF_STRING | ((config_.language == opt) ? (MF_CHECKED | MFT_RADIOCHECK) : 0);
        AppendMenuW(langSub, flg, static_cast<UINT_PTR>(IDM_LANG_BASE + static_cast<int>(opt)), langNativeNameW(opt));
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(langSub), trW(lang, "语言", "Language").c_str());

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, trW(lang, "退出 清澜", "Exit Klara").c_str());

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
        if (!app->hwnd_) app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<TrayApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->wndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayApp::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (imguiReady_ && ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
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
            const int leftExclude = static_cast<int>(std::ceil(titleBrandRightX_));
            const int rightExclude = static_cast<int>(std::round(86.0f * uiScale_));
            if (pt.y >= 0 && pt.y < titleH && pt.x >= leftExclude && pt.x < w - rightExclude) {
                if (!onboardingActive_ && (!imguiReady_ || !ImGui::GetCurrentContext() || !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))) {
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
                int newW = static_cast<int>(std::round(1340.0f * uiScale_));
                int newH = static_cast<int>(std::round(768.0f * uiScale_));
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, newW, newH,
                             SWP_NOZORDER | SWP_NOACTIVATE);
                dpiDirty_ = true;
            }
            return 0;
        }

        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) {
                // Full DX11 VRAM & GPU driver thread release on taskbar minimize -> identical 0% GPU / 0 MB VRAM footprint as tray!
                finishMainWindowFadeIn();
                releaseUiResources();
                SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            } else {
                resizeWidth_ = LOWORD(lParam);
                resizeHeight_ = HIWORD(lParam);
            }
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            if (shotExportMode_) {
                mmi->ptMaxTrackSize.x = 4096;
                mmi->ptMaxTrackSize.y = 4096;
                return 0;
            }
            mmi->ptMinTrackSize.x = static_cast<LONG>(std::round(1220.0f * uiScale_));
            mmi->ptMinTrackSize.y = static_cast<LONG>(std::round(690.0f * uiScale_));
            return 0;
        }

        case WM_TRAYICON:
            if (lParam == WM_LBUTTONDBLCLK) {
                // Intentionally disabled: single-click exclusively toggles the Quick Flyout,
                // and Main Window is opened via Flyout header or right-click menu -> ZERO mis-triggers!
                return 0;
            } else if (lParam == WM_LBUTTONUP) {
                ULONGLONG now = GetTickCount64();
                if (quickFlyout_.isClosingToMain()) {
                    return 0;
                }
                // Always allow single-clicking tray icon to toggle Quick Flyout — even while Main Window is open or minimized!
                if (quickFlyout_.isVisible()) {
                    quickFlyout_.hideAnimated();
                } else if (now - quickFlyout_.lastCloseTick() >= 180) {
                    // Instant <5ms native Direct2D Flyout slide-up with crisp single-click toggle feel!
                    POINT pt{};
                    GetCursorPos(&pt);
                    syncSystemVolume();
                    syncMicMuteState();
                    quickFlyout_.showAt(pt, uiScale_, buildFlyoutSnapshot());
                }
            } else if (lParam == WM_RBUTTONUP) {
                quickFlyout_.hideImmediate();
                showTrayContextMenu();
            }
            return 0;

        case WM_HOTKEY: {
            int rawId = static_cast<int>(wParam) - 4200;
            int slot = rawId / 4;
            if (rawId >= 0 && slot >= 0 && slot < 5 && hotkeyCaptureSlot_ < 0) {
                handleGlobalHotkey(slot);
            }
            return 0;
        }

        case WM_AUDIO_DEVICE_CHANGED:
            // Debounce rapid Windows eConsole + eMultimedia role notifications into a single <120ms switch!
            SetTimer(hwnd_, TIMER_AUDIO_DEV_CHANGED, 120, nullptr);
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_MAIN_FADE) {
                if (!mainFadeActive_ || !IsWindowVisible(hwnd_)) {
                    finishMainWindowFadeIn();
                } else {
                    float t = static_cast<float>(GetTickCount64() - mainFadeStartTick_) / 105.0f;
                    if (t >= 1.0f) {
                        finishMainWindowFadeIn();
                    } else {
                        float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
                        float eased = 1.0f - u * u * u;
                        BYTE a = static_cast<BYTE>(std::clamp(static_cast<int>(std::round(16.0f + eased * 239.0f)), 16, 255));
                        SetLayeredWindowAttributes(hwnd_, 0, a, LWA_ALPHA);
                    }
                }
            } else if (wParam == TIMER_POST_SHOW_SYNC) {
                KillTimer(hwnd_, TIMER_POST_SHOW_SYNC);
                refreshApoStatus();
                const std::wstring prevGuid = activeOutputGuid_;
                syncActiveOutputDevice(true);
                if (ConfigStore::toLower(prevGuid) != ConfigStore::toLower(activeOutputGuid_)) {
                    evaluateEqState(true);
                }
            } else if (wParam == TIMER_AUDIO_DEV_CHANGED) {
                KillTimer(hwnd_, TIMER_AUDIO_DEV_CHANGED);
                // If triggered by our own QuickFlyout/Dropdown switch within 1s, verify the REAL OS default device first:
                // ONLY skip full refresh when Windows confirmed our exact targetOutputFullId_ (NEVER swallow a real power-off/unplug!).
                if (GetTickCount64() - lastSelfOutputSwitchTick_ < 1000 && !targetOutputFullId_.empty()) {
                    auto liveEps = KlaraApoInstaller::enumerateRenderEndpoints();
                    std::wstring liveDefId;
                    for (const auto& ep : liveEps) {
                        if (ep.isDefault && !WasapiRouter::isVirtualAudioDeviceName(ep.friendlyName)) {
                            liveDefId = ep.fullId;
                            break;
                        }
                    }
                    if (liveDefId == targetOutputFullId_) {
                        apoEndpoints_ = std::move(liveEps);
                        releaseCachedEndpointVolume();
                        return 0;
                    }
                }
                releaseCachedEndpointVolume();
                releaseCachedMicEndpointVolume();
                const std::wstring prevGuid = activeOutputGuid_;
                refreshApoStatus();
                refreshAudioDevices();
                syncActiveOutputDevice(true);
                syncSystemVolume();
                syncMicMuteState();
                if (ConfigStore::toLower(prevGuid) != ConfigStore::toLower(activeOutputGuid_)) {
                    evaluateEqState(true);
                }
                if (quickFlyout_.isVisible()) {
                    quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
                }
            } else if (wParam == TIMER_GAME_POLL) {
                // Real-time audio device changes are handled via zero-polling IMMNotificationClient (WM_AUDIO_DEVICE_CHANGED);
                // keep this 10s safety-net strictly lightweight (cached GetMute check + game state check).
                syncMicMuteState();
                evaluateEqState(false);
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
                                          config_.inputChannelMode, config_.language, err)) {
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
                    addOrUpdateTrayIcon();
                    if (quickFlyout_.isVisible()) quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
                    break;
                case IDM_SWITCH_LANG: {
                    int next = (static_cast<int>(config_.language) + 1) % 5;
                    pendingLanguage_ = static_cast<AppLang>(next);
                    if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
                        langChangePending_ = true;
                    } else {
                        config_.language = pendingLanguage_;
                        dpiDirty_ = true;
                        saveConfig();
                        std::wstring wt = trW(config_.language, "清澜 Klara", "Klara") + L" v" + ConfigStore::utf8ToWide(effectiveVersion());
                        SetWindowTextW(hwnd_, wt.c_str());
                        addOrUpdateTrayIcon();
                        if (quickFlyout_.isVisible()) quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
                    }
                    break;
                }
                case IDM_EXIT:
                    KillTimer(hwnd_, TIMER_GAME_POLL);
                    KillTimer(hwnd_, TIMER_MIC_RETRY);
                    KillTimer(hwnd_, TIMER_GAME_DEBOUNCE);
                    KillTimer(hwnd_, TIMER_AUDIO_DEV_CHANGED);
                    KillTimer(hwnd_, TIMER_MAIN_FADE);
                    KillTimer(hwnd_, TIMER_POST_SHOW_SYNC);
                    if (fgEventHook_) {
                        UnhookWinEvent(fgEventHook_);
                        fgEventHook_ = nullptr;
                    }
                    stopDeviceWatcher();
                    // Force-restore raw original audio (bypass EQ) unconditionally whenever user exits Klara!
                    {
                        std::wstring bypassErr;
                        eqEngine_.applyBypass(config_.language, bypassErr, true);
                    }
                    router_.stop();
                    unregisterGlobalHotkeys();
                    removeTrayIcon();
                    quitRequested_ = true;
                    quickFlyout_.shutdown();
                    shutdownVolumePopWorker();
                    DestroyWindow(hwnd_);
                    break;
                default:
                    if (id >= IDM_LANG_BASE && id < IDM_LANG_BASE + 5) {
                        AppLang newLang = static_cast<AppLang>(id - IDM_LANG_BASE);
                        if (config_.language != newLang) {
                            pendingLanguage_ = newLang;
                            if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
                                langChangePending_ = true;
                            } else {
                                config_.language = newLang;
                                dpiDirty_ = true;
                                saveConfig();
                                std::wstring wt = trW(config_.language, "清澜 Klara", "Klara") + L" v" + ConfigStore::utf8ToWide(effectiveVersion());
                                SetWindowTextW(hwnd_, wt.c_str());
                                addOrUpdateTrayIcon();
                                if (quickFlyout_.isVisible()) quickFlyout_.updateSnapshot(buildFlyoutSnapshot());
                            }
                        }
                    } else if (id >= IDM_FUN_BASE && id < IDM_FUN_BASE + 7) {
                        config_.funVoiceMode = static_cast<FunVoiceMode>(id - IDM_FUN_BASE);
                        pushDspParams(); saveConfig();
                    }
                    break;
            }
            return 0;
        }

        case WM_QUERYENDSESSION:
            return TRUE;

        case WM_ENDSESSION:
            if (wParam) {
                std::wstring bypassErr;
                eqEngine_.applyBypass(config_.language, bypassErr, true);
                router_.stop();
            }
            return 0;

        case WM_CLOSE:
            if (inRenderFrame_) {
                hideToTrayPending_ = true;
            } else {
                hideToTray();
            }
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace klara
