#include "quick_flyout.h"

#include <d2d1.h>
#include <dwrite.h>
#include <imm.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace klara {

namespace {

constexpr const wchar_t* kFlyoutClassName = L"KlaraQuickFlyoutWnd";
constexpr UINT_PTR kAnimTimerId = 4101;
constexpr float kOpenDurationMs = 175.0f;
constexpr float kCloseDurationMs = 115.0f;
constexpr int kMaxAccordionRows = 5;
constexpr int kMaxVisibleOutputs = 4;

template <typename T>
void safeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline float easeOutCubic(float t) {
    float u = 1.0f - clampf(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

inline float easeInCubic(float t) {
    float u = clampf(t, 0.0f, 1.0f);
    return u * u * u;
}

inline D2D1_COLOR_F d2Col(int r, int g, int b, float a = 1.0f) {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

inline float oceanSwell(float t, float center, float leftW, float rightW) {
    float d = t - center;
    float s = (d < 0.0f) ? leftW : rightW;
    return std::exp(-0.5f * (d / s) * (d / s));
}

void drawKlaraLogoD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                      float cx, float cy, float half, int mode, bool dark) {
    D2D1_COLOR_F bg, bdr, w1, w2, w3;
    if (mode == 2) {
        bg  = dark ? d2Col(40, 45, 55)         : d2Col(232, 236, 242);
        bdr = dark ? d2Col(62, 69, 84)         : d2Col(198, 206, 219);
        w1  = dark ? d2Col(143, 152, 168, 0.47f) : d2Col(141, 151, 168, 0.46f);
        w2  = dark ? d2Col(162, 171, 188, 0.72f) : d2Col(118, 128, 146, 0.71f);
        w3  = dark ? d2Col(190, 199, 214, 0.93f) : d2Col(93, 102, 119, 0.93f);
    } else if (mode == 1) {
        bg  = dark ? d2Col(30, 35, 45)         : d2Col(255, 246, 238);
        bdr = dark ? d2Col(54, 62, 78)         : d2Col(238, 210, 184);
        w1  = dark ? d2Col(255, 186, 52, 0.58f) : d2Col(255, 184, 48, 0.59f);
        w2  = dark ? d2Col(255, 123, 0, 0.83f)  : d2Col(255, 123, 0, 0.82f);
        w3  = dark ? d2Col(238, 75, 0, 0.96f)   : d2Col(230, 73, 0, 0.96f);
    } else {
        bg  = dark ? d2Col(30, 35, 45)         : d2Col(247, 250, 255);
        bdr = dark ? d2Col(54, 62, 78)         : d2Col(198, 214, 236);
        w1  = dark ? d2Col(90, 208, 255, 0.57f) : d2Col(98, 195, 255, 0.54f);
        w2  = dark ? d2Col(30, 144, 255, 0.83f) : d2Col(22, 134, 255, 0.78f);
        w3  = dark ? d2Col(10, 102, 232, 0.96f) : d2Col(0, 92, 224, 0.96f);
    }

    const float rad = half * 0.44f;
    const float botY = cy + 0.28f * half;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(D2D1::RectF(cx - half, cy - half, cx + half, cy + half), rad, rad);

    br->SetColor(bg);
    rt->FillRoundedRectangle(rr, br);

    ID2D1RoundedRectangleGeometry* clipGeo = nullptr;
    if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(rr, &clipGeo)) && clipGeo) {
        ID2D1Layer* layer = nullptr;
        if (SUCCEEDED(rt->CreateLayer(&layer)) && layer) {
            rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clipGeo), layer);

            auto drawWave = [&](const D2D1_COLOR_F& col, auto topFn) {
                ID2D1PathGeometry* path = nullptr;
                if (SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
                    ID2D1GeometrySink* sink = nullptr;
                    if (SUCCEEDED(path->Open(&sink)) && sink) {
                        constexpr int kSteps = 20;
                        sink->BeginFigure(D2D1::Point2F(cx - half, topFn(-1.0f)), D2D1_FIGURE_BEGIN_FILLED);
                        for (int i = 1; i <= kSteps; ++i) {
                            float t = -1.0f + 2.0f * (static_cast<float>(i) / static_cast<float>(kSteps));
                            sink->AddLine(D2D1::Point2F(cx + t * half, topFn(t)));
                        }
                        sink->AddLine(D2D1::Point2F(cx + half, botY));
                        sink->AddLine(D2D1::Point2F(cx - half, botY));
                        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                        sink->Close();
                        sink->Release();
                        br->SetColor(col);
                        rt->FillGeometry(path, br);
                    }
                    path->Release();
                }
            };

            drawWave(w1, [&](float t) { return cy + 0.04f * half - 0.50f * half * oceanSwell(t, -0.28f, 0.46f, 0.28f); });
            drawWave(w2, [&](float t) { return cy + 0.10f * half - 0.60f * half * oceanSwell(t,  0.18f, 0.50f, 0.26f); });
            drawWave(w3, [&](float t) {
                return cy + 0.19f * half - (0.33f * oceanSwell(t, -0.02f, 0.46f, 0.30f)
                                          + 0.12f * oceanSwell(t,  0.42f, 0.36f, 0.24f)) * half;
            });

            rt->PopLayer();
            layer->Release();
        }
        clipGeo->Release();
    }

    br->SetColor(bdr);
    rt->DrawRoundedRectangle(rr, br, 1.0f);
}

void drawChevronD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                    ID2D1StrokeStyle* roundStroke, float cx, float cy, float scale, bool flipped,
                    const D2D1_COLOR_F& col) {
    const float w = 3.8f * scale;
    const float h = 2.1f * scale;
    float yTop = flipped ? (cy + h) : (cy - h);
    float yBot = flipped ? (cy - h) : (cy + h);

    ID2D1PathGeometry* path = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(path->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx - w, yTop), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(cx, yBot));
            sink->AddLine(D2D1::Point2F(cx + w, yTop));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
            br->SetColor(col);
            rt->DrawGeometry(path, br, 1.55f * scale, roundStroke);
        }
        path->Release();
    }
}

void drawCheckmarkD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                      ID2D1StrokeStyle* roundStroke, float cx, float cy, float scale,
                      const D2D1_COLOR_F& col) {
    ID2D1PathGeometry* path = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&path)) && path) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(path->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx - 4.0f * scale, cy + 0.2f * scale), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddLine(D2D1::Point2F(cx - 1.2f * scale, cy + 3.0f * scale));
            sink->AddLine(D2D1::Point2F(cx + 4.4f * scale, cy - 3.0f * scale));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
            br->SetColor(col);
            rt->DrawGeometry(path, br, 1.75f * scale, roundStroke);
        }
        path->Release();
    }
}

void drawSunMoonD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                    ID2D1StrokeStyle* roundStroke, float cx, float cy, float scale,
                    bool isDark, bool hov, const D2D1_COLOR_F& primaryCol) {
    const float sw = 1.35f * scale;
    // Direct2D uses exact continuous coordinates: box [x, x+w] has exact mathematical center (cx, cy) with ZERO +0.5 shift!
    if (isDark) {
        // Minimalist hollow thin-stroke Sun (100% mathematically centered!)
        br->SetColor(hov ? d2Col(255, 214, 96) : d2Col(235, 200, 112, 0.95f));
        float coreR = 3.0f * scale;
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), coreR, coreR), br, sw);
        float rIn = 5.0f * scale, rOut = 6.8f * scale;
        for (int i = 0; i < 8; ++i) {
            float a = static_cast<float>(i) * 0.7853981634f;
            float ca = std::cos(a), sa = std::sin(a);
            rt->DrawLine(D2D1::Point2F(cx + ca * rIn, cy + sa * rIn),
                         D2D1::Point2F(cx + ca * rOut, cy + sa * rOut), br, sw, roundStroke);
        }
    } else {
        // Minimalist hollow thin-stroke Crescent Moon: sleek balanced proportion + soft rounded tips, exact primaryCol!
        br->SetColor(hov ? d2Col(0, 114, 245) : primaryCol);
        const float R = 6.35f * scale;
        const float r2 = 0.74f * R;
        const float d = 0.79f * R;
        const float phi = -0.7853981634f; // -45 deg
        const float dx = d * std::cos(phi);
        const float dy = d * std::sin(phi);
        const float alpha = std::acos(clampf((R * R + d * d - r2 * r2) / (2.0f * R * d), -1.0f, 1.0f));
        const float a1 = phi - alpha;
        const float a2 = phi + alpha;

        const float ox = cx + 0.25f * scale;
        const float oy = cy - 0.25f * scale;
        const float c2x = ox + dx;
        const float c2y = oy + dy;

        const D2D1_POINT_2F cusp1 = D2D1::Point2F(ox + R * std::cos(a1), oy + R * std::sin(a1));
        const D2D1_POINT_2F cusp2 = D2D1::Point2F(ox + R * std::cos(a2), oy + R * std::sin(a2));

        // Pull back slightly along both arcs & connect via C1-tangent quadratic Beziers for soft rounded tips!
        const float pullOut = 0.15f;
        const float pullIn  = 0.20f;
        const D2D1_POINT_2F outStart = D2D1::Point2F(ox + R * std::cos(a1 - pullOut), oy + R * std::sin(a1 - pullOut));
        const D2D1_POINT_2F outEnd   = D2D1::Point2F(ox + R * std::cos(a2 + pullOut), oy + R * std::sin(a2 + pullOut));

        constexpr float kTwoPi = 6.28318530717958647692f;
        float bStart = std::atan2(cusp2.y - c2y, cusp2.x - c2x);
        float bEnd   = std::atan2(cusp1.y - c2y, cusp1.x - c2x);
        while (bEnd < bStart) bEnd += kTwoPi;

        const D2D1_POINT_2F inStart = D2D1::Point2F(c2x + r2 * std::cos(bStart + pullIn), c2y + r2 * std::sin(bStart + pullIn));
        const D2D1_POINT_2F inEnd   = D2D1::Point2F(c2x + r2 * std::cos(bEnd - pullIn),   c2y + r2 * std::sin(bEnd - pullIn));

        ID2D1PathGeometry* moon = nullptr;
        if (factory && SUCCEEDED(factory->CreatePathGeometry(&moon)) && moon) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(moon->Open(&sink)) && sink) {
                sink->BeginFigure(outStart, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(outEnd, D2D1::SizeF(R, R), 0.0f,
                                              D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(cusp2, inStart));
                sink->AddArc(D2D1::ArcSegment(inEnd, D2D1::SizeF(r2, r2), 0.0f,
                                              D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(cusp1, outStart));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
                rt->DrawGeometry(moon, br, sw, roundStroke);
            }
            moon->Release();
        }
    }
}

void drawOutputSpeakerBoxD2D(ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                             float cx, float cy, float scale, const D2D1_COLOR_F& col) {
    // Minimalist Windows-11 / Apple studio speaker cabinet glyph (100% vector, crystal-sharp at any DPI!)
    const float w = 8.4f * scale;
    const float h = 12.6f * scale;
    const float sw = 1.25f * scale;
    br->SetColor(col);
    D2D1_ROUNDED_RECT box = D2D1::RoundedRect(
        D2D1::RectF(cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f), 1.6f * scale, 1.6f * scale);
    rt->DrawRoundedRectangle(box, br, sw);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - 3.0f * scale), 1.15f * scale, 1.15f * scale), br);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 2.2f * scale), 2.15f * scale, 2.15f * scale), br, sw);
}

void drawMicIconD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                    ID2D1StrokeStyle* roundStroke, float cx, float cy, float scale,
                    bool muted, const D2D1_COLOR_F& col) {
    const float sw = 1.42f * scale;
    br->SetColor(col);

    // Microphone capsule (hollow rounded rect)
    D2D1_ROUNDED_RECT cap = D2D1::RoundedRect(
        D2D1::RectF(cx - 2.35f * scale, cy - 6.1f * scale, cx + 2.35f * scale, cy + 0.4f * scale),
        2.35f * scale, 2.35f * scale);
    rt->DrawRoundedRectangle(cap, br, sw);

    // U-shaped cradle arc around lower capsule
    const float cr = 4.65f * scale;
    const float arcCy = cy - 1.35f * scale;
    ID2D1PathGeometry* cradle = nullptr;
    if (factory && SUCCEEDED(factory->CreatePathGeometry(&cradle)) && cradle) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(cradle->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(cx - cr, arcCy), D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + cr, arcCy), D2D1::SizeF(cr, cr), 0.0f,
                                          D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
            rt->DrawGeometry(cradle, br, sw, roundStroke);
        }
        cradle->Release();
    }

    // Stem + horizontal stand base
    rt->DrawLine(D2D1::Point2F(cx, arcCy + cr), D2D1::Point2F(cx, cy + 5.75f * scale), br, sw, roundStroke);
    rt->DrawLine(D2D1::Point2F(cx - 2.75f * scale, cy + 5.75f * scale),
                 D2D1::Point2F(cx + 2.75f * scale, cy + 5.75f * scale), br, sw, roundStroke);

    if (muted) {
        rt->DrawLine(D2D1::Point2F(cx - 5.8f * scale, cy - 5.4f * scale),
                     D2D1::Point2F(cx + 5.8f * scale, cy + 5.6f * scale), br, 1.65f * scale, roundStroke);
    }
}

void drawSpeakerD2D(ID2D1Factory* factory, ID2D1DCRenderTarget* rt, ID2D1SolidColorBrush* br,
                    ID2D1StrokeStyle* roundStroke, float cx, float cy, float scale,
                    int volPct, bool muted, const D2D1_COLOR_F& col) {
    const float sx = cx - 4.2f * scale;
    br->SetColor(col);
    rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(sx - 3.6f * scale, cy - 2.7f * scale,
                                      sx - 0.4f * scale, cy + 2.7f * scale), 1.0f * scale, 1.0f * scale), br);

    ID2D1PathGeometry* cone = nullptr;
    if (SUCCEEDED(factory->CreatePathGeometry(&cone)) && cone) {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(cone->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(sx - 1.0f * scale, cy - 2.7f * scale), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(sx + 3.3f * scale, cy - 5.9f * scale));
            sink->AddLine(D2D1::Point2F(sx + 3.3f * scale, cy + 5.9f * scale));
            sink->AddLine(D2D1::Point2F(sx - 1.0f * scale, cy + 2.7f * scale));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            rt->FillGeometry(cone, br);
        }
        cone->Release();
    }

    if (muted) {
        float x0 = sx + 6.6f * scale;
        float r = 2.6f * scale;
        rt->DrawLine(D2D1::Point2F(x0 - r, cy - r), D2D1::Point2F(x0 + r, cy + r), br, 1.65f * scale, roundStroke);
        rt->DrawLine(D2D1::Point2F(x0 + r, cy - r), D2D1::Point2F(x0 - r, cy + r), br, 1.65f * scale, roundStroke);
    } else {
        int waves = (volPct <= 0) ? 0 : (volPct <= 33 ? 1 : (volPct <= 66 ? 2 : 3));
        for (int w = 0; w < waves; ++w) {
            float wr = (4.8f + w * 2.7f) * scale;
            float ax = sx + 1.4f * scale;
            float ang = 0.68f;
            D2D1_POINT_2F pStart = D2D1::Point2F(ax + wr * std::cos(-ang), cy + wr * std::sin(-ang));
            D2D1_POINT_2F pEnd   = D2D1::Point2F(ax + wr * std::cos(ang),  cy + wr * std::sin(ang));
            ID2D1PathGeometry* arc = nullptr;
            if (SUCCEEDED(factory->CreatePathGeometry(&arc)) && arc) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(arc->Open(&sink)) && sink) {
                    sink->BeginFigure(pStart, D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddArc(D2D1::ArcSegment(pEnd, D2D1::SizeF(wr, wr), 0.0f,
                                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    sink->Release();
                    rt->DrawGeometry(arc, br, 1.45f * scale, roundStroke);
                }
                arc->Release();
            }
        }
    }
}

} // namespace

QuickFlyout::QuickFlyout() = default;

QuickFlyout::~QuickFlyout() {
    shutdown();
}

bool QuickFlyout::init(HINSTANCE hInst, QuickFlyoutCallbacks cbs) {
    hInst_ = hInst;
    cbs_ = std::move(cbs);

    // Pure CPU Software Direct2D + DirectWrite (ZERO GPU driver load, 100% silky grayscale typography!)
    if (!d2dFactory_) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_);
    }
    if (!dwFactory_) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&dwFactory_));
    }
    if (d2dFactory_ && !d2dRt_) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT);
        d2dFactory_->CreateDCRenderTarget(&props, &d2dRt_);
        if (d2dRt_) {
            d2dRt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            d2dRt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = QuickFlyout::staticWndProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kFlyoutClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kFlyoutClassName, L"",
        WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 100, 100,
        nullptr, nullptr, hInst_, this);
    if (!hwnd_) return false;

    ImmAssociateContext(hwnd_, nullptr);
    return true;
}

void QuickFlyout::releaseD2dResources() {
    safeRelease(tfTitle_);
    safeRelease(tfBold_);
    safeRelease(tfReg_);
    safeRelease(tfSmall_);
    safeRelease(tfNum_);
    cachedFontScale_ = 0.0f;
    safeRelease(d2dRt_);
    safeRelease(dwFactory_);
    safeRelease(d2dFactory_);
}

void QuickFlyout::shutdown() {
    if (hwnd_) {
        KillTimer(hwnd_, kAnimTimerId);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    freeDib();
    releaseD2dResources();
}

void QuickFlyout::ensureD2dTextFormats(float scale) {
    if (!dwFactory_) return;
    const int lang = std::clamp(snap_.langIdx, 0, 4);
    if (tfTitle_ && std::fabs(cachedFontScale_ - scale) < 0.01f && cachedFontLang_ == lang) return;

    safeRelease(tfTitle_);
    safeRelease(tfBold_);
    safeRelease(tfReg_);
    safeRelease(tfSmall_);
    safeRelease(tfNum_);

    static const wchar_t* kFontFam[5] = {
        L"Microsoft YaHei UI",   // EnUS (keeps CJK device names crisp!)
        L"Microsoft YaHei UI",   // ZhCN
        L"Microsoft YaHei UI",   // ZhTW (matches Main Window crisp uniform strokes!)
        L"Yu Gothic UI",         // JaJP
        L"Malgun Gothic"         // KoKR
    };
    static const wchar_t* kLocale[5] = {L"en-US", L"zh-CN", L"zh-TW", L"ja-JP", L"ko-KR"};

    auto makeFmt = [&](float px, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align) -> IDWriteTextFormat* {
        IDWriteTextFormat* tf = nullptr;
        if (SUCCEEDED(dwFactory_->CreateTextFormat(kFontFam[lang], nullptr, weight,
                                                   DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                                   px * scale, kLocale[lang], &tf)) && tf) {
            tf->SetTextAlignment(align);
            tf->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            tf->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            IDWriteInlineObject* trimSign = nullptr;
            if (SUCCEEDED(dwFactory_->CreateEllipsisTrimmingSign(tf, &trimSign)) && trimSign) {
                DWRITE_TRIMMING tr{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                tf->SetTrimming(&tr, trimSign);
                trimSign->Release();
            }
        }
        return tf;
    };

    // Identical harmonious font hierarchy to Klara Main Window (smooth 2x grayscale DirectWrite!)
    tfTitle_ = makeFmt(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    tfBold_  = makeFmt(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    tfReg_   = makeFmt(13.0f, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    tfSmall_ = makeFmt(11.8f, DWRITE_FONT_WEIGHT_NORMAL,    DWRITE_TEXT_ALIGNMENT_LEADING);
    tfNum_   = makeFmt(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_TRAILING);
    cachedFontScale_ = scale;
    cachedFontLang_ = lang;
}

void QuickFlyout::freeDib() {
    if (memDc_) {
        if (oldBmp_) SelectObject(memDc_, oldBmp_);
        if (dibBmp_) DeleteObject(dibBmp_);
        DeleteDC(memDc_);
    }
    memDc_ = nullptr;
    dibBmp_ = nullptr;
    oldBmp_ = nullptr;
    dibBits_ = nullptr;
    dibW_ = 0;
    dibH_ = 0;
}

void QuickFlyout::ensureDib(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (memDc_ && dibBmp_ && dibW_ == w && dibH_ == h) return;
    freeDib();

    HDC screenDc = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screenDc);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    dibBmp_ = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    ReleaseDC(nullptr, screenDc);

    if (dibBmp_) {
        oldBmp_ = static_cast<HBITMAP>(SelectObject(memDc_, dibBmp_));
        dibW_ = w;
        dibH_ = h;
    }
}

int QuickFlyout::computeCardHeight() const {
    auto S = [this](float v) { return std::round(v * scale_); };
    const int visOutRows = std::max(1, std::min<int>(kMaxVisibleOutputs, static_cast<int>(snap_.outputNames.size())));
    const float outListH = visOutRows * S(34.0f);

    float baseH = S(14.0f) + S(34.0f) + S(21.0f)
                + S(32.0f) + S(12.0f)
                + S(16.0f) + S(6.0f) + outListH
                + S(11.0f)
                + S(16.0f) + S(6.0f) + S(34.0f)
                + S(11.0f)
                + S(16.0f) + S(6.0f) + S(34.0f)
                + S(15.0f) + S(1.0f) + S(13.0f) + S(32.0f) + S(13.0f);

    int eqRows  = std::min<int>(kMaxAccordionRows, static_cast<int>(snap_.eqNames.size()));
    int micRows = std::min<int>(kMaxAccordionRows, static_cast<int>(snap_.micNames.size()));
    float rowH = S(32.0f);
    float eqExtra  = (eqRows  > 0) ? (S(6.0f) + eqRows  * rowH + S(8.0f)) * accAnimEq_  : 0.0f;
    float micExtra = (micRows > 0) ? (S(6.0f) + micRows * rowH + S(8.0f)) * accAnimMic_ : 0.0f;
    return static_cast<int>(std::round(baseH + eqExtra + micExtra));
}

void QuickFlyout::repositionWindow() {
    auto S = [this](float v) { return static_cast<int>(std::round(v * scale_)); };
    const int shPad = S(2.0f); // Zero drop shadow, just 2px anti-aliasing border cushion
    const int cardW = S(348.0f);
    const int cardH = computeCardHeight();
    const int winW = cardW + shPad * 2;
    const int winH = cardH + shPad * 2;
    const int margin = S(10.0f);

    int cardX = anchorPt_.x - cardW / 2;
    cardX = std::clamp(cardX, static_cast<int>(workArea_.left) + margin,
                              static_cast<int>(workArea_.right) - cardW - margin);
    int targetCardY = static_cast<int>(workArea_.bottom) - cardH - margin;

    float eased = closing_ ? (1.0f - easeInCubic(1.0f - slideProg_)) : easeOutCubic(slideProg_);
    int slideOffsetY = static_cast<int>(std::round((1.0f - eased) * (20.0f * scale_)));

    curWinX_ = cardX - shPad;
    curWinY_ = targetCardY + slideOffsetY - shPad;
    curWinW_ = winW;
    curWinH_ = winH;
}

void QuickFlyout::showAt(POINT anchorPt, float uiScale, const QuickFlyoutSnapshot& snap) {
    if (!hwnd_) return;
    scale_ = clampf(uiScale, 1.0f, 2.25f);
    anchorPt_ = anchorPt;
    snap_ = snap;

    HMONITOR hMon = MonitorFromPoint(anchorPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(hMon, &mi);
    workArea_ = mi.rcWork;

    openAccordion_ = 0;
    accAnimEq_ = 0.0f;
    accAnimMic_ = 0.0f;
    accScroll_ = 0;
    // Keep active output device scrolled into view automatically when >4 playback devices exist
    if (snap_.activeOutputIdx >= kMaxVisibleOutputs) {
        int maxOutS = std::max(0, static_cast<int>(snap_.outputNames.size()) - kMaxVisibleOutputs);
        outScroll_ = std::clamp(snap_.activeOutputIdx - (kMaxVisibleOutputs - 1), 0, maxOutS);
    } else {
        outScroll_ = 0;
    }
    outSelAnimIdx_ = static_cast<float>(std::max(0, snap_.activeOutputIdx));
    eqSegAnimPos_ = static_cast<float>(std::clamp(snap_.eqMode, 0, 3));
    hoverZone_ = HitZone::None;
    hoverListIdx_ = -1;
    draggingVol_ = false;

    volSpringPos_ = snap_.volumeMuted ? 0.0f : static_cast<float>(snap_.volumePct);
    volSpringVel_ = 0.0f;
    volTrackBulge_ = 0.0f;
    volEdgeBounce_ = 0.0f;
    volEdgeVel_ = 0.0f;

    visible_ = true;
    closing_ = false;
    openMainAfterClose_ = false;
    closeDurationMs_ = kCloseDurationMs;
    dirtyPaint_ = true;
    slideProg_ = 0.02f;
    animStartTick_ = GetTickCount64();
    lastFrameTick_ = animStartTick_;
    lastOpenTick_ = animStartTick_;
    lastVolPollTick_ = animStartTick_;

    repositionWindow();
    renderLayered();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    startAnimTimer();
}

void QuickFlyout::updateSnapshot(const QuickFlyoutSnapshot& snap) {
    snap_ = snap;
    if (visible_) {
        dirtyPaint_ = true;
        startAnimTimer();
    }
}

bool QuickFlyout::exportShotBmp(float uiScale, const QuickFlyoutSnapshot& snap, const std::wstring& outPath) {
    if (!hwnd_ || !d2dFactory_ || !d2dRt_) return false;
    scale_ = clampf(uiScale, 1.0f, 2.25f);
    snap_ = snap;
    openAccordion_ = 0;
    accAnimEq_ = 0.0f;
    accAnimMic_ = 0.0f;
    outScroll_ = 0;
    outSelAnimIdx_ = static_cast<float>(std::max(0, snap_.activeOutputIdx));
    eqSegAnimPos_ = static_cast<float>(std::clamp(snap_.eqMode, 0, 3));
    volSpringPos_ = snap_.volumeMuted ? 0.0f : static_cast<float>(snap_.volumePct);
    volSpringVel_ = 0.0f;
    volTrackBulge_ = 0.0f;
    volEdgeBounce_ = 0.0f;
    hoverZone_ = HitZone::None;
    hoverListIdx_ = -1;
    slideProg_ = 1.0f;
    closing_ = false;

    const int shPad = static_cast<int>(std::round(2.0f * scale_));
    curWinW_ = static_cast<int>(std::round(348.0f * scale_)) + shPad * 2;
    curWinH_ = computeCardHeight() + shPad * 2;
    renderLayered();
    if (!dibBits_ || dibW_ <= 0 || dibH_ <= 0) return false;

    HANDLE hf = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    const uint32_t dataBytes = static_cast<uint32_t>(dibW_ * dibH_ * 4);
    BITMAPFILEHEADER bfh{};
    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPV4HEADER);
    bfh.bfSize = bfh.bfOffBits + dataBytes;

    BITMAPV4HEADER bih{};
    bih.bV4Size = sizeof(BITMAPV4HEADER);
    bih.bV4Width = dibW_;
    bih.bV4Height = -dibH_; // top-down
    bih.bV4Planes = 1;
    bih.bV4BitCount = 32;
    bih.bV4V4Compression = BI_BITFIELDS;
    bih.bV4SizeImage = dataBytes;
    bih.bV4RedMask   = 0x00FF0000u;
    bih.bV4GreenMask = 0x0000FF00u;
    bih.bV4BlueMask  = 0x000000FFu;
    bih.bV4AlphaMask = 0xFF000000u;

    DWORD written = 0;
    WriteFile(hf, &bfh, sizeof(bfh), &written, nullptr);
    WriteFile(hf, &bih, sizeof(bih), &written, nullptr);
    WriteFile(hf, dibBits_, dataBytes, &written, nullptr);
    CloseHandle(hf);
    freeDib();
    return true;
}

void QuickFlyout::hideAnimated() {
    if (!hwnd_ || !visible_ || closing_) return;
    closing_ = true;
    openMainAfterClose_ = false;
    closeDurationMs_ = kCloseDurationMs;
    draggingVol_ = false;
    ULONGLONG now = GetTickCount64();
    // Seamlessly reverse from current slideProg_ without snapping!
    animStartTick_ = now - static_cast<ULONGLONG>((1.0f - clampf(slideProg_, 0.0f, 1.0f)) * closeDurationMs_);
    lastCloseTick_ = now;
    startAnimTimer();
}

void QuickFlyout::hideAnimatedAndOpenMain() {
    if (!hwnd_ || !visible_) {
        if (cbs_.onOpenMain) cbs_.onOpenMain();
        return;
    }
    openMainAfterClose_ = true;
    closing_ = true;
    closeDurationMs_ = 90.0f;
    draggingVol_ = false;
    ULONGLONG now = GetTickCount64();
    animStartTick_ = now - static_cast<ULONGLONG>((1.0f - clampf(slideProg_, 0.0f, 1.0f)) * closeDurationMs_);
    lastCloseTick_ = now;
    startAnimTimer();
}

void QuickFlyout::hideImmediate() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kAnimTimerId);
    animTimerOn_ = false;
    const bool wasVis = visible_;
    if (wasVis) lastCloseTick_ = GetTickCount64();
    visible_ = false;
    closing_ = false;
    openMainAfterClose_ = false;
    draggingVol_ = false;
    openAccordion_ = 0;
    accAnimEq_ = 0.0f;
    accAnimMic_ = 0.0f;
    outScroll_ = 0;
    ShowWindow(hwnd_, SW_HIDE);
    freeDib(); // Release 32-bit ARGB layered bitmap while hidden -> minimal idle RAM!
    if (wasVis && cbs_.onHide) cbs_.onHide();
}

void QuickFlyout::startAnimTimer() {
    if (!animTimerOn_ && hwnd_) {
        lastFrameTick_ = GetTickCount64(); // Prevent stale dt=33ms jump when waking from idle!
        SetTimer(hwnd_, kAnimTimerId, 10, nullptr); // ~100 Hz silky animation (completely decoupled from 1000Hz mouse!)
        animTimerOn_ = true;
    }
}

void QuickFlyout::stopAnimTimerIfIdle() {
    if (!animTimerOn_ || !hwnd_) return;
    bool slideBusy = closing_ || (slideProg_ < 0.999f);
    float targetEq  = (openAccordion_ == 2) ? 1.0f : 0.0f;
    float targetMic = (openAccordion_ == 3) ? 1.0f : 0.0f;
    bool accBusy = (std::fabs(accAnimEq_  - targetEq)  > 0.0005f) ||
                   (std::fabs(accAnimMic_ - targetMic) > 0.0005f);
    bool segBusy = std::fabs(eqSegAnimPos_ - static_cast<float>(std::clamp(snap_.eqMode, 0, 3))) > 0.002f;
    bool outSelBusy = (snap_.activeOutputIdx >= 0) &&
                      (std::fabs(outSelAnimIdx_ - static_cast<float>(snap_.activeOutputIdx)) > 0.003f);
    float targetVol = snap_.volumeMuted ? 0.0f : static_cast<float>(snap_.volumePct);
    float targetBulge = draggingVol_ ? 1.0f : ((hoverZone_ == HitZone::VolTrack) ? 0.45f : 0.0f);
    bool volBusy = draggingVol_ ||
                   (std::fabs(volSpringPos_ - targetVol) > 0.08f) || (std::fabs(volSpringVel_) > 0.25f) ||
                   (std::fabs(volTrackBulge_ - targetBulge) > 0.01f) ||
                   (std::fabs(volEdgeBounce_) > 0.03f) || (std::fabs(volEdgeVel_) > 0.15f);
    if (!slideBusy && !accBusy && !segBusy && !outSelBusy && !volBusy && !dirtyPaint_) {
        KillTimer(hwnd_, kAnimTimerId);
        animTimerOn_ = false;
    }
}

void QuickFlyout::onTimer() {
    if (!visible_) {
        KillTimer(hwnd_, kAnimTimerId);
        animTimerOn_ = false;
        return;
    }

    ULONGLONG now = GetTickCount64();
    float dt = clampf(static_cast<float>(now - lastFrameTick_) / 1000.0f, 0.004f, 0.033f);
    lastFrameTick_ = now;

    if (closing_) {
        float elapsed = static_cast<float>(now - animStartTick_);
        slideProg_ = clampf(1.0f - elapsed / std::max(1.0f, closeDurationMs_), 0.0f, 1.0f);
        if (slideProg_ <= 0.001f) {
            const bool triggerMain = openMainAfterClose_;
            hideImmediate();
            if (triggerMain && cbs_.onOpenMain) {
                cbs_.onOpenMain();
            }
            return;
        }
    } else if (slideProg_ < 1.0f) {
        float elapsed = static_cast<float>(now - animStartTick_);
        slideProg_ = clampf(elapsed / kOpenDurationMs, 0.0f, 1.0f);
    }

    float targetEq  = (openAccordion_ == 2) ? 1.0f : 0.0f;
    float targetMic = (openAccordion_ == 3) ? 1.0f : 0.0f;
    float accAlpha = 1.0f - std::exp(-24.0f * dt);
    accAnimEq_  += (targetEq  - accAnimEq_)  * accAlpha;
    accAnimMic_ += (targetMic - accAnimMic_) * accAlpha;
    if (std::fabs(targetEq  - accAnimEq_)  < 0.006f) accAnimEq_  = targetEq;
    if (std::fabs(targetMic - accAnimMic_) < 0.006f) accAnimMic_ = targetMic;

    float targetSeg = static_cast<float>(std::clamp(snap_.eqMode, 0, 3));
    eqSegAnimPos_ += (targetSeg - eqSegAnimPos_) * (1.0f - std::exp(-22.0f * dt));
    if (std::fabs(targetSeg - eqSegAnimPos_) < 0.003f) eqSegAnimPos_ = targetSeg;

    if (snap_.activeOutputIdx >= 0) {
        float targetOut = static_cast<float>(snap_.activeOutputIdx);
        outSelAnimIdx_ += (targetOut - outSelAnimIdx_) * (1.0f - std::exp(-24.0f * dt));
        if (std::fabs(targetOut - outSelAnimIdx_) < 0.003f) outSelAnimIdx_ = targetOut;
    }

    if (!draggingVol_ && !closing_ && cbs_.onPollVolume && (now >= lastVolPollTick_ + 300)) {
        lastVolPollTick_ = now;
        int polV = snap_.volumePct;
        bool polM = snap_.volumeMuted;
        bool polMicM = snap_.micMuted;
        cbs_.onPollVolume(polV, polM, polMicM);
        snap_.volumePct = polV;
        snap_.volumeMuted = polM;
        snap_.micMuted = polMicM;
    }

    // Silky 2nd-order spring physics for volume slider
    const float targetPos = snap_.volumeMuted ? 0.0f : static_cast<float>(snap_.volumePct);
    const float accel = 320.0f * (targetPos - volSpringPos_) - 28.0f * volSpringVel_;
    volSpringVel_ += accel * dt;
    volSpringPos_ = clampf(volSpringPos_ + volSpringVel_ * dt, 0.0f, 100.0f);
    if (std::fabs(targetPos - volSpringPos_) < 0.05f && std::fabs(volSpringVel_) < 0.2f) {
        volSpringPos_ = targetPos;
        volSpringVel_ = 0.0f;
    }

    const float targetBulge = draggingVol_ ? 1.0f : ((hoverZone_ == HitZone::VolTrack) ? 0.45f : 0.0f);
    volTrackBulge_ += (targetBulge - volTrackBulge_) * (1.0f - std::exp(-22.0f * dt));

    const float eAccel = -260.0f * volEdgeBounce_ - 18.0f * volEdgeVel_;
    volEdgeVel_ += eAccel * dt;
    volEdgeBounce_ = clampf(volEdgeBounce_ + volEdgeVel_ * dt, -4.8f, 4.8f);
    if (std::fabs(volEdgeBounce_) < 0.02f && std::fabs(volEdgeVel_) < 0.1f) {
        volEdgeBounce_ = 0.0f;
        volEdgeVel_ = 0.0f;
    }

    dirtyPaint_ = false;
    repositionWindow();
    renderLayered();
    stopAnimTimerIfIdle();
}

void QuickFlyout::renderLayered() {
    if (!hwnd_ || !d2dFactory_ || !d2dRt_) return;
    ensureDib(curWinW_, curWinH_);
    if (!memDc_ || !dibBits_) return;
    ensureD2dTextFormats(scale_);

    RECT bindRc{0, 0, dibW_, dibH_};
    if (FAILED(d2dRt_->BindDC(memDc_, &bindRc))) return;

    auto S = [this](float v) { return v * scale_; };
    const float shPad = std::round(S(2.0f));
    const float cardX = shPad;
    const float cardY = shPad;
    const float cardW = static_cast<float>(curWinW_) - shPad * 2.0f;
    const float cardH = static_cast<float>(curWinH_) - shPad * 2.0f;
    const float cardRad = std::round(S(12.0f));
    const bool dark = snap_.darkTheme;
    const int li = std::clamp(snap_.langIdx, 0, 4); // 0=EN, 1=ZH-CN, 2=ZH-TW, 3=JA, 4=KO

    // Synchronized with Main Window Unified Dark Mode (#60A5FA / #3B82F6 Blue + #F97316 Game Orange) & Ceramic White Light Mode
    const D2D1_COLOR_F cCardBg   = dark ? d2Col(31, 34, 40)     : d2Col(255, 255, 255);
    const D2D1_COLOR_F cBorder   = dark ? d2Col(255, 255, 255, 0.09f) : d2Col(214, 221, 232);
    const D2D1_COLOR_F cDivider  = dark ? d2Col(255, 255, 255, 0.075f) : d2Col(232, 236, 242);
    const D2D1_COLOR_F cInputBg  = dark ? d2Col(37, 40, 48)     : d2Col(242, 244, 248);
    const D2D1_COLOR_F cInputHov = dark ? d2Col(47, 51, 62)     : d2Col(233, 237, 244);
    const D2D1_COLOR_F cTextPri  = dark ? d2Col(241, 243, 246)  : d2Col(20, 26, 38);
    const D2D1_COLOR_F cTextSec  = dark ? d2Col(155, 161, 174)  : d2Col(102, 112, 128);
    const D2D1_COLOR_F cAccent   = dark ? d2Col(96, 165, 250)   : d2Col(0, 122, 255);
    const D2D1_COLOR_F cGameOrg  = dark ? d2Col(249, 115, 22)   : d2Col(245, 124, 0);
    const D2D1_COLOR_F cModeAcc  = (snap_.emblemMode == 1) ? cGameOrg : cAccent;
    const D2D1_COLOR_F cDanger   = dark ? d2Col(229, 72, 77)    : d2Col(225, 58, 52);
    const D2D1_COLOR_F cTrackBg  = dark ? d2Col(47, 51, 62)     : d2Col(228, 232, 240);

    ID2D1SolidColorBrush* br = nullptr;
    if (FAILED(d2dRt_->CreateSolidColorBrush(cCardBg, &br)) || !br) return;

    ID2D1StrokeStyle* roundStroke = nullptr;
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &roundStroke);

    d2dRt_->BeginDraw();
    d2dRt_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    // Pure flat minimalist rounded card + crisp 1px border (ZERO drop shadow!)
    D2D1_ROUNDED_RECT cardRr = D2D1::RoundedRect(D2D1::RectF(cardX, cardY, cardX + cardW, cardY + cardH), cardRad, cardRad);
    br->SetColor(cCardBg);
    d2dRt_->FillRoundedRectangle(cardRr, br);
    br->SetColor(cBorder);
    d2dRt_->DrawRoundedRectangle(cardRr, br, 1.0f);

    const float padX = std::round(S(14.0f));
    const float innerX = cardX + padX;
    const float innerW = cardW - padX * 2.0f;
    float y = cardY + std::round(S(14.0f));

    // --- Section 1: Header [Klara Logo + "打开 Klara 主窗口"]  [Sun/Moon Button] ---
    const float hdrH = std::round(S(34.0f));
    const float themeW = hdrH;
    const float openW = innerW - themeW - std::round(S(8.0f));

    rcHeaderOpen_ = {static_cast<LONG>(innerX), static_cast<LONG>(y),
                     static_cast<LONG>(innerX + openW), static_cast<LONG>(y + hdrH)};
    if (hoverZone_ == HitZone::OpenMain) {
        br->SetColor(D2D1::ColorF(cAccent.r, cAccent.g, cAccent.b, dark ? 0.16f : 0.09f));
        d2dRt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(innerX, y, innerX + openW, y + hdrH), S(8.0f), S(8.0f)), br);
    }

    const float iconSz = std::round(S(20.0f));
    drawKlaraLogoD2D(d2dFactory_, d2dRt_, br, innerX + S(6.0f) + iconSz * 0.5f, y + hdrH * 0.5f,
                     iconSz * 0.5f, snap_.emblemMode, dark);

    if (tfTitle_) {
        static const wchar_t* kOpenTitle[5] = {
            L"Open Klara", L"打开清澜", L"開啟清瀾", L"Klara を開く", L"Klara 열기"
        };
        const wchar_t* titleTxt = kOpenTitle[li];
        const float textLift = std::round(S(1.0f)); // Compensate DirectWrite line-box descent so glyphs align dead-center with the logo!
        br->SetColor(hoverZone_ == HitZone::OpenMain ? cAccent : cTextPri);
        d2dRt_->DrawText(titleTxt, static_cast<UINT32>(wcslen(titleTxt)), tfTitle_,
                         D2D1::RectF(innerX + S(6.0f) + iconSz + S(9.0f), y - textLift,
                                     innerX + openW - S(6.0f), y + hdrH - textLift), br);
    }

    // Theme Sun / Moon icon button
    const float thX = innerX + openW + std::round(S(8.0f));
    rcThemeBtn_ = {static_cast<LONG>(thX), static_cast<LONG>(y),
                   static_cast<LONG>(thX + themeW), static_cast<LONG>(y + hdrH)};
    {
        bool thHov = (hoverZone_ == HitZone::ThemeBtn);
        D2D1_COLOR_F thBg = thHov ? cInputHov : cInputBg;
        D2D1_ROUNDED_RECT thRr = D2D1::RoundedRect(D2D1::RectF(thX, y, thX + themeW, y + hdrH), S(8.0f), S(8.0f));
        br->SetColor(thBg);
        d2dRt_->FillRoundedRectangle(thRr, br);
        if (thHov) {
            br->SetColor(cBorder);
            d2dRt_->DrawRoundedRectangle(thRr, br, 1.0f);
        }
        drawSunMoonD2D(d2dFactory_, d2dRt_, br, roundStroke, thX + themeW * 0.5f, y + hdrH * 0.5f, scale_, dark, thHov, cTextPri);
    }

    y += hdrH + std::round(S(10.0f));
    br->SetColor(cDivider);
    d2dRt_->DrawLine(D2D1::Point2F(innerX, std::floor(y) + 0.5f), D2D1::Point2F(innerX + innerW, std::floor(y) + 0.5f), br, 1.0f);
    y += std::round(S(11.0f));

    // --- Section 1.5: 4-Mode Sliding EQ Segmented Control (matches Main Window EQ Studio pill!) ---
    {
        const float segH = std::round(S(32.0f));
        const float pad = std::round(S(3.0f));
        const float segW = (innerW - pad * 2.0f) * 0.25f;
        const float innerH = segH - pad * 2.0f;
        rcEqSeg_ = {static_cast<LONG>(innerX), static_cast<LONG>(y),
                    static_cast<LONG>(innerX + innerW), static_cast<LONG>(y + segH)};

        // Recessed capsule track
        D2D1_COLOR_F segTrack = dark ? d2Col(16, 19, 25) : d2Col(234, 238, 245);
        br->SetColor(segTrack);
        d2dRt_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(innerX, y, innerX + innerW, y + segH), S(9.0f), S(9.0f)), br);

        const int curMode = std::clamp(snap_.eqMode, 0, 3);
        for (int i = 1; i < 4; ++i) {
            if (i == curMode || i == curMode + 1) continue;
            float dx = std::floor(innerX + pad + i * segW) + 0.5f;
            br->SetColor(dark ? d2Col(255, 255, 255, 0.06f) : d2Col(15, 23, 42, 0.07f));
            d2dRt_->DrawLine(D2D1::Point2F(dx, y + S(7.5f)), D2D1::Point2F(dx, y + segH - S(7.5f)), br, 1.0f);
        }

        static const wchar_t* kSegTbl[5][4] = {
            {L"Off",     L"Auto",  L"Normal",  L"Game"},
            {L"关闭 EQ", L"自动",  L"一般 EQ", L"游戏 EQ"},
            {L"關閉 EQ", L"自動",  L"一般 EQ", L"遊戲 EQ"},
            {L"オフ",    L"自動",  L"通常",    L"ゲーム"},
            {L"끄기",    L"자동",  L"일반",    L"게임"}
        };
        const D2D1_COLOR_F cGameOrange = dark ? d2Col(249, 115, 22) : d2Col(235, 114, 0);

        // Elevated sliding thumb (matches Main Window's mode-tinted thumb & luminous rim in Dark Mode!)
        const float thumbX = innerX + pad + eqSegAnimPos_ * segW;
        D2D1_ROUNDED_RECT thumbRr = D2D1::RoundedRect(
            D2D1::RectF(thumbX, y + pad, thumbX + segW, y + pad + innerH), S(7.0f), S(7.0f));
        if (!dark) {
            br->SetColor(d2Col(15, 23, 42, 0.06f));
            d2dRt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(thumbX, y + pad + S(1.0f), thumbX + segW, y + pad + innerH + S(1.5f)),
                                  S(7.0f), S(7.0f)), br);
            br->SetColor(d2Col(255, 255, 255));
            d2dRt_->FillRoundedRectangle(thumbRr, br);
            br->SetColor(d2Col(15, 23, 42, 0.07f));
            d2dRt_->DrawRoundedRectangle(thumbRr, br, 1.0f);
        } else {
            br->SetColor(d2Col(40, 44, 54));
            d2dRt_->FillRoundedRectangle(thumbRr, br);
            if (curMode != 0) {
                const bool isGameVisual = (curMode == 3) || (curMode == 1 && snap_.emblemMode == 1);
                D2D1_COLOR_F modeCol = isGameVisual ? cGameOrange : cAccent;
                br->SetColor(D2D1::ColorF(modeCol.r, modeCol.g, modeCol.b, 0.16f));
                d2dRt_->FillRoundedRectangle(thumbRr, br);
                br->SetColor(D2D1::ColorF(modeCol.r, modeCol.g, modeCol.b, 0.50f));
                d2dRt_->DrawRoundedRectangle(thumbRr, br, 1.0f);
            } else {
                br->SetColor(d2Col(255, 255, 255, 0.12f));
                d2dRt_->DrawRoundedRectangle(thumbRr, br, 1.0f);
            }
        }

        if (tfSmall_) {
            tfSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            for (int i = 0; i < 4; ++i) {
                const wchar_t* lbl = kSegTbl[li][i];
                bool isSel = (i == curMode);
                bool isHov = (hoverZone_ == HitZone::EqModeSeg && hoverListIdx_ == i);
                D2D1_COLOR_F tc = cTextSec;
                if (isSel) {
                    if (i == 0) tc = cTextPri;
                    else if (i == 3 || (i == 1 && snap_.emblemMode == 1)) tc = dark ? d2Col(255, 146, 66) : cGameOrange;
                    else tc = dark ? d2Col(130, 190, 255) : cAccent;
                } else if (isHov) {
                    tc = cTextPri;
                }
                br->SetColor(tc);
                float sx = innerX + pad + i * segW;
                d2dRt_->DrawText(lbl, static_cast<UINT32>(wcslen(lbl)), tfSmall_,
                                 D2D1::RectF(sx, y + pad, sx + segW, y + pad + innerH), br);
            }
            tfSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
        y += segH + std::round(S(12.0f));
    }

    // Helper: Selector Dropdown + Silky Inline Accordion List (supports optional left mute button & dimmed state!)
    auto drawAccordionList = [&](const std::vector<std::wstring>& items, int activeIdx,
                                 int accId, float accAnim, RECT& outListRc) {
        outListRc = {0, 0, 0, 0};
        if (accAnim > 0.02f && !items.empty()) {
            const int visRows = std::min<int>(kMaxAccordionRows, static_cast<int>(items.size()));
            const float rowH = std::round(S(32.0f));
            const float fullListH = visRows * rowH + std::round(S(8.0f));
            const float curListH = fullListH * accAnim;
            const float listY = y + std::round(S(6.0f)) * accAnim;
            if (curListH >= S(4.0f)) {
                outListRc = {static_cast<LONG>(innerX), static_cast<LONG>(listY),
                             static_cast<LONG>(innerX + innerW), static_cast<LONG>(listY + curListH)};

                const float listRad = std::min(S(8.5f), curListH * 0.5f);
                const float boxAlpha = clampf((curListH - S(4.0f)) / S(14.0f), 0.0f, 1.0f);
                D2D1_ROUNDED_RECT listRr = D2D1::RoundedRect(
                    D2D1::RectF(innerX, listY, innerX + innerW, listY + curListH), listRad, listRad);
                D2D1_COLOR_F listBg = dark ? d2Col(22, 24, 29, boxAlpha) : d2Col(248, 250, 253, boxAlpha);
                br->SetColor(listBg);
                d2dRt_->FillRoundedRectangle(listRr, br);

                d2dRt_->PushAxisAlignedClip(D2D1::RectF(innerX, listY, innerX + innerW, listY + curListH),
                                            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

                const int maxScroll = std::max(0, static_cast<int>(items.size()) - kMaxAccordionRows);
                const int scroll = (openAccordion_ == accId) ? std::clamp(accScroll_, 0, maxScroll) : 0;

                for (int r = 0; r < visRows; ++r) {
                    int idx = scroll + r;
                    if (idx >= static_cast<int>(items.size())) break;
                    float ry = listY + std::round(S(4.0f)) + r * rowH;
                    bool isSel = (idx == activeIdx);
                    bool isHov = (openAccordion_ == accId && hoverZone_ == HitZone::AccordionItem && hoverListIdx_ == idx);
                    if (isSel || isHov) {
                        D2D1_COLOR_F rowBg = isSel
                            ? D2D1::ColorF(cModeAcc.r, cModeAcc.g, cModeAcc.b, (dark ? 0.18f : 0.10f) * boxAlpha)
                            : (dark ? d2Col(44, 48, 58, boxAlpha) : d2Col(236, 240, 247, boxAlpha));
                        br->SetColor(rowBg);
                        d2dRt_->FillRoundedRectangle(
                            D2D1::RoundedRect(D2D1::RectF(innerX + S(4.0f), ry + S(1.0f),
                                                          innerX + innerW - S(4.0f), ry + rowH - S(1.0f)), S(6.5f), S(6.5f)), br);
                    }
                    if (isSel) {
                        drawCheckmarkD2D(d2dFactory_, d2dRt_, br, roundStroke, innerX + S(16.0f), ry + rowH * 0.5f, scale_,
                                         D2D1::ColorF(cModeAcc.r, cModeAcc.g, cModeAcc.b, boxAlpha));
                    }
                    IDWriteTextFormat* itf = isSel ? tfBold_ : tfReg_;
                    if (itf) {
                        D2D1_COLOR_F tc = isSel ? cModeAcc : cTextPri;
                        br->SetColor(D2D1::ColorF(tc.r, tc.g, tc.b, tc.a * boxAlpha));
                        d2dRt_->DrawText(items[idx].c_str(), static_cast<UINT32>(items[idx].size()), itf,
                                         D2D1::RectF(innerX + S(28.0f), ry, innerX + innerW - S(10.0f), ry + rowH), br);
                    }
                }

                d2dRt_->PopAxisAlignedClip();
                br->SetColor(D2D1::ColorF(cBorder.r, cBorder.g, cBorder.b, cBorder.a * boxAlpha));
                d2dRt_->DrawRoundedRectangle(listRr, br, 1.0f);
            }
            y = listY + curListH;
        }
    };

    auto drawDeviceSection = [&](const wchar_t* label, const D2D1_COLOR_F& lblCol,
                                 const std::vector<std::wstring>& items, int activeIdx,
                                 const wchar_t* emptyFallback, bool dimmed,
                                 HitZone dropZone, int accId, float accAnim,
                                 RECT& outDropRc, RECT& outListRc) {
        float lblH = std::round(S(16.0f));
        if (tfSmall_) {
            br->SetColor(lblCol);
            d2dRt_->DrawText(label, static_cast<UINT32>(wcslen(label)), tfSmall_,
                             D2D1::RectF(innerX + S(1.0f), y, innerX + innerW, y + lblH), br);
        }
        y += lblH + std::round(S(6.0f));

        const float dropH = std::round(S(34.0f));
        outDropRc = {static_cast<LONG>(innerX), static_cast<LONG>(y),
                     static_cast<LONG>(innerX + innerW), static_cast<LONG>(y + dropH)};
        bool isDropHov = (hoverZone_ == dropZone);
        bool isOpen = (openAccordion_ == accId);
        {
            D2D1_ROUNDED_RECT dRr = D2D1::RoundedRect(D2D1::RectF(innerX, y, innerX + innerW, y + dropH), S(8.5f), S(8.5f));
            D2D1_COLOR_F bgCol = (isDropHov || isOpen) ? cInputHov : cInputBg;
            if (dimmed && !isDropHov && !isOpen) bgCol.a *= 0.65f;
            br->SetColor(bgCol);
            d2dRt_->FillRoundedRectangle(dRr, br);
            if (isOpen) {
                br->SetColor(D2D1::ColorF(cModeAcc.r, cModeAcc.g, cModeAcc.b, dark ? 0.60f : 0.48f));
                d2dRt_->DrawRoundedRectangle(dRr, br, 1.0f);
            }
            std::wstring curName = (activeIdx >= 0 && activeIdx < static_cast<int>(items.size()))
                ? items[activeIdx] : emptyFallback;
            if (tfReg_) {
                D2D1_COLOR_F tc = dimmed ? D2D1::ColorF(cTextSec.r, cTextSec.g, cTextSec.b, (isDropHov || isOpen) ? 0.92f : 0.62f)
                                         : cTextPri;
                br->SetColor(tc);
                d2dRt_->DrawText(curName.c_str(), static_cast<UINT32>(curName.size()), tfReg_,
                                 D2D1::RectF(innerX + S(11.0f), y, innerX + innerW - S(26.0f), y + dropH), br);
            }
            D2D1_COLOR_F chevCol = isOpen ? cModeAcc
                : (dimmed ? D2D1::ColorF(cTextSec.r, cTextSec.g, cTextSec.b, 0.55f) : cTextSec);
            drawChevronD2D(d2dFactory_, d2dRt_, br, roundStroke,
                           innerX + innerW - S(15.0f), y + dropH * 0.5f, scale_, isOpen, chevCol);
        }
        y += dropH;
        drawAccordionList(items, activeIdx, accId, accAnim, outListRc);
    };

    // --- Section 2: Always-Expanded Output Devices (1-Click Win11 + Apple Style Direct Switching!) ---
    static const wchar_t* kOutLbl[5]   = {L"Output", L"输出设备", L"輸出裝置", L"出力デバイス", L"출력 장치"};
    static const wchar_t* kNoneDev[5]  = {L"(None)", L"(未检测到设备)", L"（未偵測到裝置）", L"（デバイスなし）", L"(장치 없음)"};
    static const wchar_t* kEqLblDef[5] = {L"EQ Profile", L"EQ 预设", L"EQ 預設", L"EQ プリセット", L"EQ 프리셋"};
    static const wchar_t* kNoEq[5]     = {L"(No EQ Profile)", L"(暂无 EQ 预设)", L"（尚無 EQ 預設）", L"（EQ なし）", L"(EQ 없음)"};
    static const wchar_t* kMicLbl[5]   = {L"Microphone", L"输入麦克风", L"輸入麥克風", L"入力マイク", L"입력 마이크"};
    static const wchar_t* kMicMute[5]  = {L"Microphone · Muted", L"输入麦克风 · 已静音", L"輸入麥克風 · 已靜音", L"入力マイク · ミュート中", L"입력 마이크 · 음소거됨"};

    {
        float lblH = std::round(S(16.0f));
        if (tfSmall_) {
            br->SetColor(cTextSec);
            d2dRt_->DrawText(kOutLbl[li], static_cast<UINT32>(wcslen(kOutLbl[li])), tfSmall_,
                             D2D1::RectF(innerX + S(1.0f), y, innerX + innerW, y + lblH), br);
        }
        y += lblH + std::round(S(6.0f));

        const int totalOut = static_cast<int>(snap_.outputNames.size());
        const int visRows = std::max(1, std::min<int>(kMaxVisibleOutputs, totalOut));
        const float rowH = std::round(S(34.0f));
        const float listH = visRows * rowH;

        rcOutList_ = {static_cast<LONG>(innerX), static_cast<LONG>(y),
                      static_cast<LONG>(innerX + innerW), static_cast<LONG>(y + listH)};

        // Frameless minimalist list (NO outer box / NO border — rows align flush with EQ & Mic controls below!)
        const bool hasScroll = (totalOut > kMaxVisibleOutputs);
        const float sbReserve = hasScroll ? S(8.0f) : 0.0f;
        const int maxScroll = std::max(0, totalOut - kMaxVisibleOutputs);
        const int scroll = std::clamp(outScroll_, 0, maxScroll);

        if (totalOut == 0) {
            if (tfReg_) {
                br->SetColor(cTextSec);
                d2dRt_->DrawText(kNoneDev[li], static_cast<UINT32>(wcslen(kNoneDev[li])), tfReg_,
                                 D2D1::RectF(innerX + S(10.0f), y, innerX + innerW - S(10.0f), y + rowH), br);
            }
        } else {
            // 1) Draw subtle hover tint on non-selected hovered row
            for (int r = 0; r < visRows; ++r) {
                int idx = scroll + r;
                if (idx >= totalOut) break;
                if (idx != snap_.activeOutputIdx && hoverZone_ == HitZone::OutputItem && hoverListIdx_ == idx) {
                    float ry = y + r * rowH;
                    br->SetColor(dark ? d2Col(39, 43, 52) : d2Col(241, 244, 249));
                    d2dRt_->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(innerX, ry + S(1.5f),
                                                      innerX + innerW - sbReserve, ry + rowH - S(1.5f)),
                                          S(8.0f), S(8.0f)), br);
                }
            }

            // 2) Silky 100Hz gliding active selection highlight pill + left vertical accent bar!
            if (snap_.activeOutputIdx >= 0 && snap_.activeOutputIdx < totalOut) {
                float relRow = outSelAnimIdx_ - static_cast<float>(scroll);
                if (relRow > -0.95f && relRow < static_cast<float>(visRows) - 0.05f) {
                    d2dRt_->PushAxisAlignedClip(D2D1::RectF(innerX, y, innerX + innerW - sbReserve, y + listH),
                                                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                    float selY = y + relRow * rowH;
                    D2D1_COLOR_F rowBg = (snap_.emblemMode == 2)
                        ? (dark ? d2Col(44, 48, 58) : d2Col(238, 241, 247))
                        : D2D1::ColorF(cModeAcc.r, cModeAcc.g, cModeAcc.b, dark ? 0.16f : 0.095f);
                    br->SetColor(rowBg);
                    d2dRt_->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(innerX, selY + S(1.5f),
                                                      innerX + innerW - sbReserve, selY + rowH - S(1.5f)),
                                          S(8.0f), S(8.0f)), br);

                    const float barW = std::max(2.5f, std::round(S(3.0f)));
                    const float barH = std::round(S(16.0f));
                    const float barX = innerX + S(3.5f);
                    const float barY = selY + (rowH - barH) * 0.5f;
                    br->SetColor(snap_.emblemMode == 2 ? cAccent : cModeAcc);
                    d2dRt_->FillRoundedRectangle(
                        D2D1::RoundedRect(D2D1::RectF(barX, barY, barX + barW, barY + barH),
                                          barW * 0.5f, barW * 0.5f), br);
                    d2dRt_->PopAxisAlignedClip();
                }
            }

            // 3) Draw crisp icons & labels on top
            for (int r = 0; r < visRows; ++r) {
                int idx = scroll + r;
                if (idx >= totalOut) break;
                float ry = y + r * rowH;
                bool isSel = (idx == snap_.activeOutputIdx);
                bool isHov = (hoverZone_ == HitZone::OutputItem && hoverListIdx_ == idx);
                const D2D1_COLOR_F activeTint = (snap_.emblemMode == 2) ? cTextPri : cModeAcc;
                drawOutputSpeakerBoxD2D(d2dRt_, br, innerX + S(18.0f), ry + rowH * 0.5f, scale_,
                                        isSel ? activeTint : (isHov ? cTextPri : cTextSec));

                IDWriteTextFormat* itf = isSel ? tfBold_ : tfReg_;
                if (itf) {
                    br->SetColor(isSel ? activeTint : cTextPri);
                    d2dRt_->DrawText(snap_.outputNames[idx].c_str(), static_cast<UINT32>(snap_.outputNames[idx].size()), itf,
                                     D2D1::RectF(innerX + S(31.0f), ry, innerX + innerW - S(8.0f) - sbReserve, ry + rowH), br);
                }
            }

            // Minimalist floating scrollbar pill if >4 playback devices exist
            if (hasScroll) {
                const float sbTrackTop = y + S(3.0f);
                const float sbTrackH = std::max(S(16.0f), listH - S(6.0f));
                const float frac = static_cast<float>(visRows) / static_cast<float>(totalOut);
                const float thumbH = std::max(S(18.0f), sbTrackH * frac);
                const float thumbY = sbTrackTop + (maxScroll > 0 ? (static_cast<float>(scroll) / static_cast<float>(maxScroll)) * (sbTrackH - thumbH) : 0.0f);
                const float sbW = std::max(3.0f, std::round(S(3.5f)));
                const float sbX = innerX + innerW - sbW - S(1.0f);
                br->SetColor(dark ? d2Col(255, 255, 255, 0.24f) : d2Col(15, 23, 42, 0.20f));
                d2dRt_->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(sbX, thumbY, sbX + sbW, thumbY + thumbH), sbW * 0.5f, sbW * 0.5f), br);
            }
        }

        y += listH;
    }

    y += std::round(S(11.0f));

    // --- Section 2.5: Context-Aware EQ Profile Selector (Option A: dimmed when EQ Off, picking wakes EQ!) ---
    {
        const std::wstring eqLbl = !snap_.eqSectionLabel.empty() ? snap_.eqSectionLabel : std::wstring(kEqLblDef[li]);
        const D2D1_COLOR_F eqLblCol = snap_.eqLabelAccentOrange ? cGameOrg : cTextSec;
        drawDeviceSection(eqLbl.c_str(), eqLblCol, snap_.eqNames, snap_.activeEqIdx,
                          kNoEq[li], snap_.eqOffDimmed,
                          HitZone::EqDrop, 2, accAnimEq_, rcEqDrop_, rcEqList_);
    }

    y += std::round(S(11.0f));

    // --- Section 3: Input Microphone + Left Hardware Mic Mute Button ---
    {
        float lblH = std::round(S(16.0f));
        if (tfSmall_) {
            const wchar_t* micLbl = snap_.micMuted ? kMicMute[li] : kMicLbl[li];
            br->SetColor(snap_.micMuted ? cDanger : cTextSec);
            d2dRt_->DrawText(micLbl, static_cast<UINT32>(wcslen(micLbl)), tfSmall_,
                             D2D1::RectF(innerX + S(1.0f), y, innerX + innerW, y + lblH), br);
        }
        y += lblH + std::round(S(6.0f));

        const float dropH = std::round(S(34.0f));
        const float micBtnW = dropH;
        const float micGap = std::round(S(8.0f));

        // Left Mic Mute Button
        rcMicMuteBtn_ = {static_cast<LONG>(innerX), static_cast<LONG>(y),
                         static_cast<LONG>(innerX + micBtnW), static_cast<LONG>(y + dropH)};
        {
            bool mmHov = (hoverZone_ == HitZone::MicMuteBtn);
            D2D1_ROUNDED_RECT mmRr = D2D1::RoundedRect(
                D2D1::RectF(innerX, y, innerX + micBtnW, y + dropH), S(8.5f), S(8.5f));
            D2D1_COLOR_F mmBg = snap_.micMuted
                ? D2D1::ColorF(cDanger.r, cDanger.g, cDanger.b, dark ? (mmHov ? 0.30f : 0.22f) : (mmHov ? 0.20f : 0.13f))
                : (mmHov ? cInputHov : cInputBg);
            br->SetColor(mmBg);
            d2dRt_->FillRoundedRectangle(mmRr, br);
            if (snap_.micMuted) {
                br->SetColor(D2D1::ColorF(cDanger.r, cDanger.g, cDanger.b, dark ? 0.72f : 0.55f));
                d2dRt_->DrawRoundedRectangle(mmRr, br, 1.0f);
            } else if (mmHov) {
                br->SetColor(cBorder);
                d2dRt_->DrawRoundedRectangle(mmRr, br, 1.0f);
            }
            D2D1_COLOR_F icCol = snap_.micMuted ? cDanger : (mmHov ? cModeAcc : cTextPri);
            drawMicIconD2D(d2dFactory_, d2dRt_, br, roundStroke,
                           innerX + micBtnW * 0.5f, y + dropH * 0.5f, scale_, snap_.micMuted, icCol);
        }

        // Right Mic Device Dropdown
        const float dropX = innerX + micBtnW + micGap;
        const float dropW = innerW - micBtnW - micGap;
        rcMicDrop_ = {static_cast<LONG>(dropX), static_cast<LONG>(y),
                      static_cast<LONG>(dropX + dropW), static_cast<LONG>(y + dropH)};
        bool isDropHov = (hoverZone_ == HitZone::MicDrop);
        bool isOpen = (openAccordion_ == 3);
        {
            D2D1_ROUNDED_RECT dRr = D2D1::RoundedRect(D2D1::RectF(dropX, y, dropX + dropW, y + dropH), S(8.5f), S(8.5f));
            br->SetColor((isDropHov || isOpen) ? cInputHov : cInputBg);
            d2dRt_->FillRoundedRectangle(dRr, br);
            if (isOpen) {
                br->SetColor(D2D1::ColorF(cModeAcc.r, cModeAcc.g, cModeAcc.b, dark ? 0.60f : 0.48f));
                d2dRt_->DrawRoundedRectangle(dRr, br, 1.0f);
            }
            std::wstring curName = (snap_.activeMicIdx >= 0 && snap_.activeMicIdx < static_cast<int>(snap_.micNames.size()))
                ? snap_.micNames[snap_.activeMicIdx] : std::wstring(kNoneDev[li]);
            if (tfReg_) {
                D2D1_COLOR_F tc = snap_.micMuted ? cTextSec : cTextPri;
                br->SetColor(tc);
                d2dRt_->DrawText(curName.c_str(), static_cast<UINT32>(curName.size()), tfReg_,
                                 D2D1::RectF(dropX + S(11.0f), y, dropX + dropW - S(26.0f), y + dropH), br);
            }
            drawChevronD2D(d2dFactory_, d2dRt_, br, roundStroke,
                           dropX + dropW - S(15.0f), y + dropH * 0.5f, scale_, isOpen, isOpen ? cModeAcc : cTextSec);
        }
        y += dropH;
        drawAccordionList(snap_.micNames, snap_.activeMicIdx, 3, accAnimMic_, rcMicList_);
    }

    // --- Section 4: Bottom System Volume Bar (EXACT 1:1 vertical symmetry anchored to bottom edge!) ---
    const float volH = std::round(S(32.0f));
    const float volPadY = std::round(S(13.0f));
    const float div2Y = std::floor(cardY + cardH - volPadY * 2.0f - volH);
    br->SetColor(cDivider);
    d2dRt_->DrawLine(D2D1::Point2F(innerX, div2Y + 0.5f), D2D1::Point2F(innerX + innerW, div2Y + 0.5f), br, 1.0f);

    const float volRowY = std::floor(div2Y + volPadY);
    const float muteW = std::round(S(34.0f));
    rcMuteBtn_ = {static_cast<LONG>(innerX), static_cast<LONG>(volRowY),
                  static_cast<LONG>(innerX + muteW), static_cast<LONG>(volRowY + volH)};
    {
        bool mHov = (hoverZone_ == HitZone::MuteBtn);
        if (mHov || snap_.volumeMuted) {
            D2D1_COLOR_F mBg = snap_.volumeMuted
                ? D2D1::ColorF(cDanger.r, cDanger.g, cDanger.b, dark ? (mHov ? 0.24f : 0.16f) : (mHov ? 0.15f : 0.10f))
                : cInputBg;
            br->SetColor(mBg);
            d2dRt_->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(innerX, volRowY, innerX + muteW, volRowY + volH), S(8.0f), S(8.0f)), br);
        }
        D2D1_COLOR_F spkCol = snap_.volumeMuted ? cDanger : (mHov ? cModeAcc : cTextPri);
        drawSpeakerD2D(d2dFactory_, d2dRt_, br, roundStroke,
                       innerX + muteW * 0.5f, volRowY + volH * 0.5f, scale_, snap_.volumePct, snap_.volumeMuted, spkCol);
    }

    // Q-Bounce Spring-Physics Volume Track + Right-Aligned Volume Number
    const float volAreaX = innerX + muteW + std::round(S(8.0f));
    const float volAreaW = innerW - muteW - std::round(S(8.0f));
    const float numAreaW = std::round(S(34.0f));
    volTrackX0_ = volAreaX;
    volTrackW_ = std::max(S(60.0f), volAreaW - numAreaW - std::round(S(8.0f)));
    rcVolArea_ = {static_cast<LONG>(volAreaX), static_cast<LONG>(volRowY),
                  static_cast<LONG>(volAreaX + volAreaW), static_cast<LONG>(volRowY + volH)};

    {
        const float baseH = std::round(S(11.0f));
        const float curH = baseH + volTrackBulge_ * S(4.2f);
        const float rad = curH * 0.5f;
        const float cy = volRowY + volH * 0.5f;
        const float shiftX = volEdgeBounce_ * scale_ * 0.65f;
        const float stretchL = (volEdgeBounce_ < 0.0f) ? (volEdgeBounce_ * scale_ * 0.85f) : 0.0f;
        const float stretchR = (volEdgeBounce_ > 0.0f) ? (volEdgeBounce_ * scale_ * 0.85f) : 0.0f;
        const float tx = volTrackX0_ + shiftX + stretchL;
        const float tw = std::max(1.0f, volTrackW_ + stretchR - stretchL);
        const float ty = cy - curH * 0.5f;

        D2D1_ROUNDED_RECT trackRr = D2D1::RoundedRect(D2D1::RectF(tx, ty, tx + tw, ty + curH), rad, rad);
        br->SetColor(cTrackBg);
        d2dRt_->FillRoundedRectangle(trackRr, br);

        const float fillNorm = clampf(volSpringPos_ / 100.0f, 0.0f, 1.0f);
        const float fillW = fillNorm * tw;
        if (fillW > 1.5f) {
            d2dRt_->PushAxisAlignedClip(D2D1::RectF(tx, ty, tx + fillW, ty + curH), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            br->SetColor(snap_.volumeMuted ? cTextSec : cModeAcc);
            d2dRt_->FillRoundedRectangle(trackRr, br);
            d2dRt_->PopAxisAlignedClip();
        }

        if (volTrackBulge_ > 0.05f && !snap_.volumeMuted) {
            float thumbR = curH * 0.5f + S(1.6f) * volTrackBulge_;
            float thumbX = clampf(tx + fillW, tx + thumbR, tx + tw - thumbR);
            br->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.16f * volTrackBulge_));
            d2dRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy + S(1.0f)), thumbR, thumbR), br);
            br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, volTrackBulge_));
            d2dRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, cy), thumbR, thumbR), br);
        }

        if (tfNum_) {
            wchar_t numBuf[16];
            std::swprintf(numBuf, 16, L"%d", snap_.volumeMuted ? 0 : snap_.volumePct);
            bool vActive = draggingVol_ || (hoverZone_ == HitZone::VolTrack);
            br->SetColor(snap_.volumeMuted ? cTextSec : (vActive ? cModeAcc : cTextPri));
            d2dRt_->DrawText(numBuf, static_cast<UINT32>(wcslen(numBuf)), tfNum_,
                             D2D1::RectF(volAreaX + volAreaW - numAreaW, volRowY, volAreaX + volAreaW, volRowY + volH), br);
        }
    }

    d2dRt_->EndDraw();
    safeRelease(roundStroke);
    safeRelease(br);

    // Commit per-pixel alpha bitmap with smooth cubic fade!
    float alphaF = closing_ ? easeInCubic(slideProg_) : easeOutCubic(slideProg_);
    BYTE masterAlpha = static_cast<BYTE>(std::clamp(static_cast<int>(std::round(alphaF * 255.0f)), 0, 255));

    POINT dstPos{curWinX_, curWinY_};
    SIZE dstSize{curWinW_, curWinH_};
    POINT srcPos{0, 0};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = masterAlpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    HDC screenDc = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screenDc, &dstPos, &dstSize, memDc_, &srcPos, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screenDc);
}

QuickFlyout::HitZone QuickFlyout::hitTest(int x, int y, int& outListIdx) const {
    outListIdx = -1;
    POINT pt{x, y};
    if (PtInRect(&rcHeaderOpen_, pt)) return HitZone::OpenMain;
    if (PtInRect(&rcThemeBtn_, pt)) return HitZone::ThemeBtn;
    if (PtInRect(&rcEqSeg_, pt)) {
        float w = static_cast<float>(std::max<LONG>(1, rcEqSeg_.right - rcEqSeg_.left));
        int seg = static_cast<int>(std::floor((static_cast<float>(x - rcEqSeg_.left) / w) * 4.0f));
        outListIdx = std::clamp(seg, 0, 3);
        return HitZone::EqModeSeg;
    }
    if (PtInRect(&rcOutList_, pt) && !snap_.outputNames.empty()) {
        const float rowH = std::round(34.0f * scale_);
        const int r = static_cast<int>((y - rcOutList_.top) / rowH);
        const int maxScroll = std::max(0, static_cast<int>(snap_.outputNames.size()) - kMaxVisibleOutputs);
        const int idx = std::clamp(outScroll_, 0, maxScroll) + r;
        if (r >= 0 && r < kMaxVisibleOutputs && idx < static_cast<int>(snap_.outputNames.size())) {
            outListIdx = idx;
            return HitZone::OutputItem;
        }
    }
    if (PtInRect(&rcEqDrop_, pt)) return HitZone::EqDrop;
    if (PtInRect(&rcMicMuteBtn_, pt)) return HitZone::MicMuteBtn;
    if (PtInRect(&rcMicDrop_, pt)) return HitZone::MicDrop;
    if (PtInRect(&rcMuteBtn_, pt)) return HitZone::MuteBtn;
    if (PtInRect(&rcVolArea_, pt)) return HitZone::VolTrack;

    auto hitList = [&](int accId, const RECT& rc, size_t count) -> bool {
        if (openAccordion_ != accId || !PtInRect(&rc, pt) || count == 0) return false;
        float rowH = std::round(32.0f * scale_);
        int r = static_cast<int>((y - rc.top - std::round(4.0f * scale_)) / rowH);
        int maxScroll = std::max(0, static_cast<int>(count) - kMaxAccordionRows);
        int idx = std::clamp(accScroll_, 0, maxScroll) + r;
        if (r >= 0 && r < kMaxAccordionRows && idx < static_cast<int>(count)) {
            outListIdx = idx;
            return true;
        }
        return false;
    };
    if (hitList(2, rcEqList_,  snap_.eqNames.size()))     return HitZone::AccordionItem;
    if (hitList(3, rcMicList_, snap_.micNames.size()))    return HitZone::AccordionItem;
    return HitZone::None;
}

void QuickFlyout::handleVolumeFromMouseX(int mx, bool isClickStart) {
    float rawNorm = (static_cast<float>(mx) - volTrackX0_) / std::max(1.0f, volTrackW_);
    if (rawNorm < 0.0f) {
        volEdgeVel_ -= std::min(1.0f, -rawNorm * 2.5f) * 1.4f;
    } else if (rawNorm > 1.0f) {
        volEdgeVel_ += std::min(1.0f, (rawNorm - 1.0f) * 2.5f) * 1.4f;
    }
    int nv = static_cast<int>(std::round(clampf(rawNorm, 0.0f, 1.0f) * 100.0f));
    if (nv != snap_.volumePct || (isClickStart && snap_.volumeMuted)) {
        if ((nv == 0 && snap_.volumePct > 0) || (nv == 100 && snap_.volumePct < 100)) {
            volEdgeVel_ += (nv == 100 ? 60.0f : -60.0f);
        }
        snap_.volumePct = nv;
        if (nv > 0) snap_.volumeMuted = false;
        if (cbs_.onSetVolume) cbs_.onSetVolume(nv, true);
    }
    // Decoupled rendering: mark dirty and let steady 100 Hz timer paint (ZERO 1000Hz mouse queue stalls!)
    dirtyPaint_ = true;
    startAnimTimer();
}

LRESULT CALLBACK QuickFlyout::staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    QuickFlyout* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<QuickFlyout*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<QuickFlyout*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->wndProc(hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT QuickFlyout::wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_TIMER:
            if (wParam == kAnimTimerId) {
                onTimer();
            }
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && visible_ && !closing_) {
                hideAnimated();
            }
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (openAccordion_ != 0) {
                    openAccordion_ = 0;
                    dirtyPaint_ = true;
                    startAnimTimer();
                } else {
                    hideAnimated();
                }
            }
            return 0;

        case WM_MOUSEMOVE: {
            if (!mouseTracking_) {
                TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                mouseTracking_ = true;
            }
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            if (draggingVol_) {
                handleVolumeFromMouseX(mx, false);
                return 0;
            }
            int idx = -1;
            HitZone hz = hitTest(mx, my, idx);
            if (hz != hoverZone_ || idx != hoverListIdx_) {
                hoverZone_ = hz;
                hoverListIdx_ = idx;
                dirtyPaint_ = true;
                startAnimTimer();
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            mouseTracking_ = false;
            if (!draggingVol_ && hoverZone_ != HitZone::None) {
                hoverZone_ = HitZone::None;
                hoverListIdx_ = -1;
                dirtyPaint_ = true;
                startAnimTimer();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int idx = -1;
            HitZone hz = hitTest(mx, my, idx);
            switch (hz) {
                case HitZone::OpenMain:
                    hideAnimatedAndOpenMain();
                    break;
                case HitZone::ThemeBtn:
                    if (cbs_.onToggleTheme) cbs_.onToggleTheme();
                    break;
                case HitZone::EqModeSeg:
                    if (idx >= 0 && idx <= 3) {
                        snap_.eqMode = idx;
                        if (cbs_.onSelectEqMode) cbs_.onSelectEqMode(idx);
                        dirtyPaint_ = true;
                        startAnimTimer();
                    }
                    break;
                case HitZone::OutputItem:
                    if (idx >= 0 && idx < static_cast<int>(snap_.outputNames.size()) && idx != snap_.activeOutputIdx) {
                        snap_.activeOutputIdx = idx;
                        openAccordion_ = 0;
                        // Hold volume background poll briefly while async Windows default-endpoint handoff finishes
                        lastVolPollTick_ = GetTickCount64() + 500;
                        if (cbs_.onSelectOutput) cbs_.onSelectOutput(idx);
                        dirtyPaint_ = true;
                        startAnimTimer();
                    }
                    break;
                case HitZone::EqDrop:
                    openAccordion_ = (openAccordion_ == 2) ? 0 : 2;
                    accScroll_ = 0;
                    dirtyPaint_ = true;
                    startAnimTimer();
                    break;
                case HitZone::MicMuteBtn:
                    if (cbs_.onToggleMicMute) cbs_.onToggleMicMute();
                    dirtyPaint_ = true;
                    startAnimTimer();
                    break;
                case HitZone::MicDrop:
                    openAccordion_ = (openAccordion_ == 3) ? 0 : 3;
                    accScroll_ = 0;
                    dirtyPaint_ = true;
                    startAnimTimer();
                    break;
                case HitZone::AccordionItem:
                    if (openAccordion_ == 2 && idx >= 0) {
                        snap_.activeEqIdx = idx;
                        openAccordion_ = 0;
                        if (cbs_.onSelectEqProfile) cbs_.onSelectEqProfile(idx);
                        dirtyPaint_ = true;
                        startAnimTimer();
                    } else if (openAccordion_ == 3 && idx >= 0) {
                        snap_.activeMicIdx = idx;
                        openAccordion_ = 0;
                        if (cbs_.onSelectMic) cbs_.onSelectMic(idx);
                        dirtyPaint_ = true;
                        startAnimTimer();
                    }
                    break;
                case HitZone::MuteBtn:
                    if (cbs_.onToggleMute) cbs_.onToggleMute();
                    dirtyPaint_ = true;
                    startAnimTimer();
                    break;
                case HitZone::VolTrack:
                    draggingVol_ = true;
                    SetCapture(hwnd);
                    handleVolumeFromMouseX(mx, true);
                    break;
                default:
                    if (openAccordion_ != 0) {
                        openAccordion_ = 0;
                        dirtyPaint_ = true;
                        startAnimTimer();
                    }
                    break;
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (draggingVol_) {
                draggingVol_ = false;
                ReleaseCapture();
                if (cbs_.onVolumeDragRelease) cbs_.onVolumeDragRelease(snap_.volumePct);
                dirtyPaint_ = true;
                startAnimTimer();
            }
            return 0;

        case WM_CAPTURECHANGED:
            draggingVol_ = false;
            return 0;

        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            int dir = (delta > 0) ? 1 : -1;
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            ScreenToClient(hwnd, &pt);

            if (PtInRect(&rcOutList_, pt) && static_cast<int>(snap_.outputNames.size()) > kMaxVisibleOutputs) {
                int maxS = std::max(0, static_cast<int>(snap_.outputNames.size()) - kMaxVisibleOutputs);
                outScroll_ = std::clamp(outScroll_ - dir, 0, maxS);
                dirtyPaint_ = true;
                startAnimTimer();
                return 0;
            }
            if (openAccordion_ == 2 && PtInRect(&rcEqList_, pt)) {
                int maxS = std::max(0, static_cast<int>(snap_.eqNames.size()) - kMaxAccordionRows);
                accScroll_ = std::clamp(accScroll_ - dir, 0, maxS);
                dirtyPaint_ = true;
                startAnimTimer();
                return 0;
            }
            if (openAccordion_ == 3 && PtInRect(&rcMicList_, pt)) {
                int maxS = std::max(0, static_cast<int>(snap_.micNames.size()) - kMaxAccordionRows);
                accScroll_ = std::clamp(accScroll_ - dir, 0, maxS);
                dirtyPaint_ = true;
                startAnimTimer();
                return 0;
            }

            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            int step = shift ? 5 : 1;
            int nv = std::clamp(snap_.volumePct + dir * step, 0, 100);
            if (nv == snap_.volumePct && (nv == 0 || nv == 100)) {
                volEdgeVel_ += (dir > 0 ? 78.0f : -78.0f);
            } else if (nv != snap_.volumePct || snap_.volumeMuted) {
                snap_.volumePct = nv;
                if (nv > 0) snap_.volumeMuted = false;
                if (cbs_.onSetVolume) cbs_.onSetVolume(nv, true);
            }
            dirtyPaint_ = true;
            startAnimTimer();
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace klara
