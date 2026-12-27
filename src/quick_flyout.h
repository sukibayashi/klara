#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ID2D1Factory;
struct ID2D1DCRenderTarget;
struct IDWriteFactory;
struct IDWriteTextFormat;

namespace klara {

struct QuickFlyoutSnapshot {
    bool darkTheme = false;
    int langIdx = 0;    // 0=EnUS, 1=ZhCN, 2=ZhTW, 3=JaJP, 4=KoKR
    int emblemMode = 0; // 0 = Normal (Blue), 1 = Game (Orange), 2 = Bypass (Slate)
    int eqMode = 1;     // 0 = Off, 1 = Auto, 2 = Normal, 3 = Game

    std::vector<std::wstring> outputNames;
    int activeOutputIdx = -1;

    std::vector<std::wstring> eqNames;
    int activeEqIdx = -1;
    std::wstring eqSectionLabel;
    bool eqOffDimmed = false;
    bool eqLabelAccentOrange = false;

    std::vector<std::wstring> micNames;
    int activeMicIdx = -1;
    bool micMuted = false;

    int volumePct = 50;
    bool volumeMuted = false;
};

struct QuickFlyoutCallbacks {
    std::function<void()> onOpenMain;
    std::function<void()> onToggleTheme;
    std::function<void(int)> onSelectEqMode;
    std::function<void(int)> onSelectOutput;
    std::function<void(int)> onSelectEqProfile;
    std::function<void(int)> onSelectMic;
    std::function<void()> onToggleMicMute;
    std::function<void(int, bool)> onSetVolume;
    std::function<void()> onToggleMute;
    std::function<void(int)> onVolumeDragRelease;
    std::function<void(int&, bool&, bool&)> onPollVolume;
    std::function<void()> onHide;
};

class QuickFlyout {
public:
    QuickFlyout();
    ~QuickFlyout();

    QuickFlyout(const QuickFlyout&) = delete;
    QuickFlyout& operator=(const QuickFlyout&) = delete;

    bool init(HINSTANCE hInst, QuickFlyoutCallbacks cbs);
    void shutdown();

    void showAt(POINT anchorPt, float uiScale, const QuickFlyoutSnapshot& snap);
    void updateSnapshot(const QuickFlyoutSnapshot& snap);
    bool exportShotBmp(float uiScale, const QuickFlyoutSnapshot& snap, const std::wstring& outPath);
    void hideAnimated();
    void hideAnimatedAndOpenMain();
    void hideImmediate();

    bool isVisible() const { return visible_ && !closing_; }
    bool isShowingOrAnimating() const { return visible_; }
    bool isClosingToMain() const { return visible_ && closing_ && openMainAfterClose_; }
    ULONGLONG lastCloseTick() const { return lastCloseTick_; }
    ULONGLONG lastOpenTick() const { return lastOpenTick_; }

private:
    enum class HitZone {
        None = 0,
        OpenMain,
        ThemeBtn,
        EqModeSeg,
        OutputItem,
        EqDrop,
        MicMuteBtn,
        MicDrop,
        MuteBtn,
        VolTrack,
        AccordionItem
    };

    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void onTimer();
    void renderLayered();
    void ensureDib(int w, int h);
    void freeDib();
    void ensureD2dTextFormats(float scale);
    void releaseD2dResources();
    void startAnimTimer();
    void stopAnimTimerIfIdle();

    int computeCardHeight() const;
    void repositionWindow();
    HitZone hitTest(int x, int y, int& outListIdx) const;
    void handleVolumeFromMouseX(int mx, bool isClickStart);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;

    // Pure CPU Software Direct2D + DirectWrite (0% GPU, silky grayscale typography!)
    ID2D1Factory* d2dFactory_ = nullptr;
    ID2D1DCRenderTarget* d2dRt_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    IDWriteTextFormat* tfTitle_ = nullptr;
    IDWriteTextFormat* tfBold_ = nullptr;
    IDWriteTextFormat* tfReg_ = nullptr;
    IDWriteTextFormat* tfSmall_ = nullptr;
    IDWriteTextFormat* tfNum_ = nullptr;
    float cachedFontScale_ = 0.0f;
    int cachedFontLang_ = -1;

    QuickFlyoutCallbacks cbs_;
    QuickFlyoutSnapshot snap_;

    // Cached 32-bit ARGB DIB for zero-flicker UpdateLayeredWindow
    HDC memDc_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HBITMAP oldBmp_ = nullptr;
    void* dibBits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;

    // Geometry & positioning
    float scale_ = 1.0f;
    POINT anchorPt_{};
    RECT workArea_{};
    int curWinX_ = 0;
    int curWinY_ = 0;
    int curWinW_ = 0;
    int curWinH_ = 0;

    // Animation state (silky 175ms cubic-out bottom-up slide + 115ms close fade)
    bool visible_ = false;
    bool closing_ = false;
    bool openMainAfterClose_ = false;
    float closeDurationMs_ = 115.0f;
    bool animTimerOn_ = false;
    bool dirtyPaint_ = false;
    ULONGLONG animStartTick_ = 0;
    ULONGLONG lastFrameTick_ = 0;
    ULONGLONG lastOpenTick_ = 0;
    ULONGLONG lastCloseTick_ = 0;
    ULONGLONG lastVolPollTick_ = 0;
    float slideProg_ = 0.0f;

    // Inline accordion state (0 = none, 2 = eq profile list, 3 = mic list; Output list is ALWAYS expanded!)
    int openAccordion_ = 0;
    float accAnimEq_ = 0.0f;
    float accAnimMic_ = 0.0f;
    int accScroll_ = 0;
    int outScroll_ = 0;
    float outSelAnimIdx_ = 0.0f;
    float eqSegAnimPos_ = 1.0f;

    // Q-Bounce Spring-Physics Volume Slider state
    float volSpringPos_ = 50.0f;
    float volSpringVel_ = 0.0f;
    float volTrackBulge_ = 0.0f;
    float volEdgeBounce_ = 0.0f;
    float volEdgeVel_ = 0.0f;
    bool draggingVol_ = false;

    // Interactive hover state
    HitZone hoverZone_ = HitZone::None;
    int hoverListIdx_ = -1;
    bool mouseTracking_ = false;

    // Cached layout rects
    RECT rcHeaderOpen_{};
    RECT rcThemeBtn_{};
    RECT rcEqSeg_{};
    RECT rcOutList_{};
    RECT rcEqDrop_{};
    RECT rcEqList_{};
    RECT rcMicMuteBtn_{};
    RECT rcMicDrop_{};
    RECT rcMicList_{};
    RECT rcMuteBtn_{};
    RECT rcVolArea_{};
    float volTrackX0_ = 0.0f;
    float volTrackW_ = 100.0f;
};

} // namespace klara
