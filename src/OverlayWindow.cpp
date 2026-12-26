#include "OverlayWindow.hpp"
#include "Math.hpp"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace gta6 {

namespace {

constexpr wchar_t kOverlayClassName[] = L"StarGTA6OverlayWnd";
constexpr float kPi = 3.14159265358979323846f;

D2D1_COLOR_F ToD2D(const ColorRgba& c, float alphaScale = 1.0f) noexcept {
    return D2D1::ColorF(c.r, c.g, c.b, c.a * Clamp01(alphaScale));
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

} // namespace

OverlayWindow::~OverlayWindow() {
    Destroy();
}

LRESULT CALLBACK OverlayWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool OverlayWindow::Create(HINSTANCE instance) {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &OverlayWindow::WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kOverlayClassName;
    RegisterClassExW(&wc);

    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                          WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    hwnd_ = CreateWindowExW(
        exStyle,
        kOverlayClassName,
        L"Star // GTA VI",
        WS_POPUP,
        posX_,
        posY_,
        width_,
        height_,
        nullptr,
        nullptr,
        instance,
        nullptr);
    if (hwnd_ == nullptr) return false;

    SetLayeredWindowAttributes(hwnd_, RGB(0, 0, 0), 255, LWA_ALPHA);
    const MARGINS margins{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd_, &margins);

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd_);

    BuildStarGeometries();
    return EnsureDeviceResources();
}

void OverlayWindow::Destroy() {
    ReleaseDeviceResources();
    star5PointGeo_.Reset();
    star4PointGeo_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    UnregisterClassW(kOverlayClassName, GetModuleHandleW(nullptr));
}

void OverlayWindow::AdvanceIntro(float dtSeconds) noexcept {
    if (introDone_) return;
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0f) return;
    const float clampedDt = (dtSeconds > 0.05f) ? 0.05f : dtSeconds;
    introElapsed_ += clampedDt;
    if (introElapsed_ >= kIntroDurationSec) {
        introElapsed_ = kIntroDurationSec;
        introDone_ = true;
    }
}

void OverlayWindow::SkipIntro() noexcept {
    introElapsed_ = kIntroDurationSec;
    introDone_ = true;
}

void OverlayWindow::ReplayIntro() noexcept {
    introElapsed_ = 0.0f;
    introDone_ = false;
}

void OverlayWindow::BuildStarGeometries() {
    if (!d2dFactory_) return;

    auto makeStarPoly = [&](int points, float innerRadius, Microsoft::WRL::ComPtr<ID2D1PathGeometry>& out) {
        if (FAILED(d2dFactory_->CreatePathGeometry(out.GetAddressOf()))) return;
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(out->Open(sink.GetAddressOf()))) {
            out.Reset();
            return;
        }
        const int verts = points * 2;
        for (int i = 0; i < verts; ++i) {
            const float angle = -kPi * 0.5f + static_cast<float>(i) * (kPi / static_cast<float>(points));
            const float r = (i % 2 == 0) ? 1.0f : innerRadius;
            const D2D1_POINT_2F pt = D2D1::Point2F(std::cos(angle) * r, std::sin(angle) * r);
            if (i == 0) sink->BeginFigure(pt, D2D1_FIGURE_BEGIN_FILLED);
            else sink->AddLine(pt);
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        sink->Close();
    };

    // Sharp 4-point celestial sparkle (header icon & starfield) + classic 5-point Star emblem
    makeStarPoly(4, 0.24f, star4PointGeo_);
    makeStarPoly(5, 0.40f, star5PointGeo_);
}

bool OverlayWindow::EnsureDeviceResources() {
    if (renderTarget_) return true;
    if (!d2dFactory_ || !dwriteFactory_ || hwnd_ == nullptr) return false;

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(rc.right - rc.left > 0 ? rc.right - rc.left : width_),
        static_cast<UINT32>(rc.bottom - rc.top > 0 ? rc.bottom - rc.top : height_));

    const D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps =
        D2D1::HwndRenderTargetProperties(hwnd_, size, D2D1_PRESENT_OPTIONS_IMMEDIATELY);

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(rtProps, hwndProps, renderTarget_.GetAddressOf()))) {
        return false;
    }
    renderTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    auto makeFont = [&](const wchar_t* family,
                        DWRITE_FONT_WEIGHT weight,
                        float ptSize,
                        DWRITE_TEXT_ALIGNMENT hAlign,
                        DWRITE_PARAGRAPH_ALIGNMENT vAlign,
                        Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) -> bool {
        if (FAILED(dwriteFactory_->CreateTextFormat(
                family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                ptSize, L"en-us", out.GetAddressOf()))) {
            return false;
        }
        out->SetTextAlignment(hAlign);
        out->SetParagraphAlignment(vAlign);
        return true;
    };

    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_BLACK, 26.0f,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, titleFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, titleSubFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, 11.5f,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, subHeaderFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.0f,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, itemFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, 11.0f,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, pillFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_EXTRA_BOLD, 9.0f,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, badgeFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_NORMAL, 11.5f,
                  DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, bodyFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 10.5f,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, footerFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_BLACK, 42.0f,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, introLogoFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_BOLD, 11.5f,
                  DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, introSubFont_)) return false;
    if (!makeFont(L"Segoe UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 9.5f,
                  DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, introHintFont_)) return false;

    itemFont_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    subHeaderFont_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return true;
}

void OverlayWindow::ReleaseDeviceResources() {
    introHintFont_.Reset();
    introSubFont_.Reset();
    introLogoFont_.Reset();
    footerFont_.Reset();
    bodyFont_.Reset();
    badgeFont_.Reset();
    pillFont_.Reset();
    itemFont_.Reset();
    subHeaderFont_.Reset();
    titleSubFont_.Reset();
    titleFont_.Reset();
    renderTarget_.Reset();
}

void OverlayWindow::SyncToTargetWindow(HWND targetWindow) {
    if (hwnd_ == nullptr) return;

    int desiredX = 32;
    int desiredY = 32;
    if (targetWindow != nullptr && IsWindow(targetWindow) && !IsIconic(targetWindow)) {
        POINT pt{0, 0};
        if (ClientToScreen(targetWindow, &pt)) {
            desiredX = pt.x + 28;
            desiredY = pt.y + 28;
        }
    }

    if (desiredX != posX_ || desiredY != posY_) {
        posX_ = desiredX;
        posY_ = desiredY;
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            posX_,
            posY_,
            width_,
            height_,
            SWP_NOACTIVATE | SWP_NOSIZE);
    }
}

void OverlayWindow::Render(const MenuController& menu, const FeatureTelemetry& telemetry) {
    if (!EnsureDeviceResources()) return;
    const StarThemePalette& theme = menu.CurrentTheme();

    renderTarget_->BeginDraw();
    renderTarget_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    if (!introDone_) {
        const float progress = Clamp01(introElapsed_ / kIntroDurationSec);
        if (progress >= 0.72f && menu.IsOpen()) {
            const float menuAlpha = EaseOutCubic((progress - 0.72f) / 0.28f);
            Microsoft::WRL::ComPtr<ID2D1Layer> menuLayer;
            if (SUCCEEDED(renderTarget_->CreateLayer(nullptr, menuLayer.GetAddressOf()))) {
                renderTarget_->PushLayer(
                    D2D1::LayerParameters(
                        D2D1::InfiniteRect(),
                        nullptr,
                        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                        D2D1::IdentityMatrix(),
                        menuAlpha),
                    menuLayer.Get());
                DrawMenuPanel(menu, telemetry);
                renderTarget_->PopLayer();
            } else {
                DrawMenuPanel(menu, telemetry);
            }
        }
        DrawIntroAnimation(progress, theme);
    } else if (menu.IsOpen()) {
        DrawMenuPanel(menu, telemetry);
    } else if (telemetry.godModeEnabled || telemetry.noClipEnabled || telemetry.fovEnabled) {
        DrawCompactHudPill(telemetry, theme);
    }

    const HRESULT hr = renderTarget_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseDeviceResources();
    }
}

void OverlayWindow::DrawIntroAnimation(float progress, const StarThemePalette& theme) {
    const float x = 8.0f;
    const float y = 8.0f;
    const float w = 412.0f;
    const float h = 236.0f;
    const D2D1_RECT_F cardRect = D2D1::RectF(x, y, x + w, y + h);
    const D2D1_ROUNDED_RECT cardRounded = D2D1::RoundedRect(cardRect, 8.0f, 8.0f);

    const float enterAlpha = EaseOutCubic(progress / 0.16f);
    const float exitAlpha = (progress > 0.76f)
                                ? (1.0f - EaseOutCubic((progress - 0.76f) / 0.24f))
                                : 1.0f;
    const float cardAlpha = enterAlpha * exitAlpha;
    if (cardAlpha <= 0.005f) return;

    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeo;
    if (d2dFactory_) {
        d2dFactory_->CreateRoundedRectangleGeometry(cardRounded, clipGeo.GetAddressOf());
    }
    Microsoft::WRL::ComPtr<ID2D1Layer> cardLayer;
    const bool pushedLayer =
        SUCCEEDED(renderTarget_->CreateLayer(nullptr, cardLayer.GetAddressOf()));
    if (pushedLayer) {
        renderTarget_->PushLayer(
            D2D1::LayerParameters(
                cardRect,
                clipGeo.Get(),
                D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                D2D1::IdentityMatrix(),
                cardAlpha),
            cardLayer.Get());
    }

    auto makeBrush = [&](D2D1_COLOR_F c) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> b;
        renderTarget_->CreateSolidColorBrush(c, b.GetAddressOf());
        return b;
    };

    const float horizonY = y + h * 0.72f;

    // 1. Deep cosmic night sky fading into a warm Vice Starlight horizon
    D2D1_GRADIENT_STOP skyStops[3] = {
        {0.00f, D2D1::ColorF(0.03f, 0.03f, 0.09f, 0.99f)},
        {0.62f, ToD2D(theme.bannerTop, 0.98f)},
        {1.00f, D2D1::ColorF(theme.accent1.r * 0.45f, theme.accent1.g * 0.24f, theme.accent2.b * 0.42f, 0.98f)}
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> skyCol;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> skyBrush;
    if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(skyStops, 3, skyCol.GetAddressOf()))) {
        renderTarget_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x, horizonY)),
            skyCol.Get(),
            skyBrush.GetAddressOf());
    }
    if (skyBrush) {
        renderTarget_->FillRectangle(D2D1::RectF(x, y, x + w, horizonY), skyBrush.Get());
    }

    // Lower reflection deck
    const auto deckBrush = makeBrush(ToD2D(theme.footerBg, 0.99f));
    renderTarget_->FillRectangle(D2D1::RectF(x, horizonY, x + w, y + h), deckBrush.Get());

    // 2. Twinkling celestial starfield
    struct StarDot { float rx; float ry; float r; float phase; };
    static constexpr StarDot kStars[16] = {
        {0.08f, 0.14f, 1.4f, 0.1f}, {0.16f, 0.34f, 1.8f, 1.3f}, {0.22f, 0.12f, 1.2f, 2.4f},
        {0.29f, 0.48f, 1.6f, 0.7f}, {0.35f, 0.18f, 1.3f, 3.1f}, {0.42f, 0.09f, 1.5f, 1.8f},
        {0.58f, 0.11f, 1.4f, 2.9f}, {0.65f, 0.22f, 1.9f, 0.4f}, {0.72f, 0.46f, 1.3f, 2.2f},
        {0.78f, 0.14f, 1.6f, 1.1f}, {0.84f, 0.32f, 1.4f, 3.5f}, {0.91f, 0.19f, 1.8f, 0.9f},
        {0.12f, 0.56f, 1.3f, 2.0f}, {0.88f, 0.54f, 1.5f, 1.6f}, {0.48f, 0.62f, 1.2f, 0.3f},
        {0.62f, 0.59f, 1.3f, 2.7f}
    };
    for (const auto& st : kStars) {
        const float twinkle = 0.40f + 0.55f * (0.5f + 0.5f * std::sin(progress * 10.0f + st.phase));
        const auto sBrush = makeBrush(D2D1::ColorF(1.0f, 0.98f, 0.92f, twinkle));
        renderTarget_->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(x + st.rx * w, y + st.ry * (horizonY - y)), st.r, st.r),
            sBrush.Get());
    }

    // 3. Streaking diagonal shooting star across the sky (t = 0.06 .. 0.44)
    if (progress >= 0.06f && progress <= 0.46f) {
        const float stT = EaseOutCubic((progress - 0.06f) / 0.40f);
        const float headX = x + 36.0f + stT * (w - 92.0f);
        const float headY = y + 26.0f + stT * 64.0f;
        const float tailX = headX - 68.0f;
        const float tailY = headY - 14.0f;
        D2D1_GRADIENT_STOP trailStops[2] = {
            {0.0f, ToD2D(theme.accent2, 0.0f)},
            {1.0f, D2D1::ColorF(1.0f, 0.98f, 0.88f, 0.92f * (1.0f - stT * 0.5f))}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> trailCol;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> trailBrush;
        if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(trailStops, 2, trailCol.GetAddressOf()))) {
            renderTarget_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(tailX, tailY), D2D1::Point2F(headX, headY)),
                trailCol.Get(),
                trailBrush.GetAddressOf());
        }
        if (trailBrush) {
            renderTarget_->DrawLine(D2D1::Point2F(tailX, tailY), D2D1::Point2F(headX, headY), trailBrush.Get(), 2.2f);
        }
    }

    // 4. Rising glowing geometric Star crest centered in the card
    const float cx = x + w * 0.5f;
    const float crestReveal = EaseOutCubic((progress - 0.08f) / 0.36f);
    const float starCy = y + 66.0f + (1.0f - crestReveal) * 14.0f;
    if (crestReveal > 0.01f && star4PointGeo_) {
        // Outer radial halo rings
        const auto halo1 = makeBrush(ToD2D(theme.accent1, 0.14f * crestReveal));
        const auto halo2 = makeBrush(ToD2D(theme.accent2, 0.20f * crestReveal));
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, starCy), 46.0f * crestReveal, 46.0f * crestReveal), halo1.Get());
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, starCy), 28.0f * crestReveal, 28.0f * crestReveal), halo2.Get());

        // Rotated secondary 4-point gleam + crisp primary 4-point star
        const float scale = 28.0f * (0.65f + 0.35f * crestReveal);
        const float spinDeg = (1.0f - crestReveal) * 28.0f;
        const auto gleamBrush = makeBrush(ToD2D(theme.accent2, 0.55f * crestReveal));
        const auto coreBrush = makeBrush(ToD2D(theme.accent1, 0.98f * crestReveal));
        const auto whiteCore = makeBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f * crestReveal));

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(scale * 0.72f, scale * 0.72f) *
            D2D1::Matrix3x2F::Rotation(45.0f + spinDeg) *
            D2D1::Matrix3x2F::Translation(cx, starCy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), gleamBrush.Get());

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(scale, scale) *
            D2D1::Matrix3x2F::Rotation(spinDeg) *
            D2D1::Matrix3x2F::Translation(cx, starCy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), coreBrush.Get());

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(scale * 0.45f, scale * 0.45f) *
            D2D1::Matrix3x2F::Rotation(spinDeg) *
            D2D1::Matrix3x2F::Translation(cx, starCy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), whiteCore.Get());

        renderTarget_->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    // 5. Dual-accent neon horizon line & subtle perspective shimmer
    D2D1_GRADIENT_STOP hStops[2] = {
        {0.0f, ToD2D(theme.accent1, 0.95f)},
        {1.0f, ToD2D(theme.accent2, 0.95f)}
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> hCol;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> hBrush;
    if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(hStops, 2, hCol.GetAddressOf()))) {
        renderTarget_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, horizonY), D2D1::Point2F(x + w, horizonY)),
            hCol.Get(),
            hBrush.GetAddressOf());
    }
    if (hBrush) {
        renderTarget_->DrawLine(D2D1::Point2F(x, horizonY), D2D1::Point2F(x + w, horizonY), hBrush.Get(), 2.0f);
    }

    // 6. Bold "S T A R" wordmark + "GTA VI // VICE CITY" subtitle
    const float textAlpha = EaseOutCubic((progress - 0.18f) / 0.30f);
    if (textAlpha > 0.01f) {
        const float slideY = (1.0f - textAlpha) * 8.0f;
        const auto shadowBrush = makeBrush(ToD2D(theme.accent1, 0.65f * textAlpha));
        const auto mainText = makeBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.99f * textAlpha));
        const std::wstring wordmark = L"S T A R";
        const D2D1_RECT_F logoRect = D2D1::RectF(x, y + 104.0f + slideY, x + w, y + 162.0f + slideY);
        renderTarget_->DrawTextW(
            wordmark.c_str(), static_cast<UINT32>(wordmark.size()), introLogoFont_.Get(),
            D2D1::RectF(logoRect.left + 1.8f, logoRect.top + 1.8f, logoRect.right + 1.8f, logoRect.bottom + 1.8f),
            shadowBrush.Get());
        renderTarget_->DrawTextW(
            wordmark.c_str(), static_cast<UINT32>(wordmark.size()), introLogoFont_.Get(),
            logoRect, mainText.Get());

        const float subAlpha = EaseOutCubic((progress - 0.32f) / 0.25f);
        if (subAlpha > 0.01f) {
            const auto subBrush = makeBrush(ToD2D(theme.accent2, 0.96f * subAlpha));
            const std::wstring subTxt = L"G T A   V I   //   V I C E   C I T Y   M O D   M E N U";
            renderTarget_->DrawTextW(
                subTxt.c_str(), static_cast<UINT32>(subTxt.size()), introSubFont_.Get(),
                D2D1::RectF(x + 12.0f, horizonY + 12.0f, x + w - 12.0f, horizonY + 38.0f),
                subBrush.Get());
        }
    }

    // 7. Animated light-sweep sheen across the card (t = 0.36 .. 0.74)
    if (progress >= 0.36f && progress <= 0.74f) {
        const float sweepT = (progress - 0.36f) / 0.38f;
        const float sweepX = x - 60.0f + sweepT * (w + 120.0f);
        D2D1_GRADIENT_STOP sStops[3] = {
            {0.0f, ToD2D(theme.accent1, 0.0f)},
            {0.5f, D2D1::ColorF(1.0f, 0.98f, 0.90f, 0.22f)},
            {1.0f, ToD2D(theme.accent2, 0.0f)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> sCol;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> sBrush;
        if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(sStops, 3, sCol.GetAddressOf()))) {
            renderTarget_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(
                    D2D1::Point2F(sweepX - 44.0f, y),
                    D2D1::Point2F(sweepX + 44.0f, y + 40.0f)),
                sCol.Get(),
                sBrush.GetAddressOf());
        }
        if (sBrush) {
            renderTarget_->FillRectangle(cardRect, sBrush.Get());
        }
    }

    // Micro skip hint & outer Star frame
    const auto hintBrush = makeBrush(ToD2D(theme.textMuted, 0.62f));
    const std::wstring hintTxt = L"Any menu key to skip";
    renderTarget_->DrawTextW(
        hintTxt.c_str(), static_cast<UINT32>(hintTxt.size()), introHintFont_.Get(),
        D2D1::RectF(x + 12.0f, y + h - 22.0f, x + w - 12.0f, y + h - 6.0f),
        hintBrush.Get());

    const auto borderBrush = makeBrush(ToD2D(theme.accent1, 0.85f));
    renderTarget_->DrawRoundedRectangle(cardRounded, borderBrush.Get(), 1.6f);

    if (pushedLayer) {
        renderTarget_->PopLayer();
    }
}

void OverlayWindow::DrawMenuPanel(const MenuController& menu, const FeatureTelemetry& telemetry) {
    const StarThemePalette& theme = menu.CurrentTheme();
    const MenuPageView page = menu.BuildCurrentPageView(telemetry);

    const float x = 8.0f;
    const float y = 8.0f;
    const float w = 412.0f;

    auto makeBrush = [&](const ColorRgba& c, float alphaScale = 1.0f) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> b;
        renderTarget_->CreateSolidColorBrush(ToD2D(c, alphaScale), b.GetAddressOf());
        return b;
    };

    const auto brushText = makeBrush(theme.textPrimary);
    const auto brushSelBg = makeBrush(theme.selectedRowBg);
    const auto brushSelText = makeBrush(theme.selectedText);
    const auto brushMuted = makeBrush(theme.textMuted);
    const auto brushAccent1 = makeBrush(theme.accent1);
    const auto brushAccent2 = makeBrush(theme.accent2);
    const auto brushSubBar = makeBrush(theme.subBarBg);
    const auto brushRowBg = makeBrush(theme.rowBg);
    const auto brushRowStripe = makeBrush(theme.rowStripeBg);
    const auto brushDescBg = makeBrush(theme.descBg);
    const auto brushFooterBg = makeBrush(theme.footerBg);
    const auto brushOn = makeBrush(theme.pillOnBg);
    const auto brushOff = makeBrush(theme.pillOffBg);
    const auto brushAction = makeBrush(theme.pillActionBg);
    const auto brushExp = makeBrush(theme.badgeExpBg);
    const auto brushWarn = makeBrush(theme.warnColor);
    const auto brushBorder = makeBrush(theme.borderColor);
    const auto brushSep = makeBrush({1.0f, 1.0f, 1.0f, 0.08f});

    // Dual-accent gradient helper (accent1 -> accent2)
    auto makeAccentGradient = [&](float x0, float y0, float x1, float y1) {
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, ToD2D(theme.accent1)},
            {1.0f, ToD2D(theme.accent2)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> col;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> br;
        if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(stops, 2, col.GetAddressOf()))) {
            renderTarget_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1)),
                col.Get(),
                br.GetAddressOf());
        }
        return br;
    };

    // 1. Star Header Banner
    const float headerH = 82.0f;
    const D2D1_RECT_F headerRect = D2D1::RectF(x, y, x + w, y + headerH);
    {
        D2D1_GRADIENT_STOP bStops[2] = {
            {0.0f, ToD2D(theme.bannerTop)},
            {1.0f, ToD2D(theme.bannerBottom)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> bCol;
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> bBrush;
        if (SUCCEEDED(renderTarget_->CreateGradientStopCollection(bStops, 2, bCol.GetAddressOf()))) {
            renderTarget_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x + w, y + headerH)),
                bCol.Get(),
                bBrush.GetAddressOf());
        }
        renderTarget_->FillRectangle(headerRect, bBrush ? static_cast<ID2D1Brush*>(bBrush.Get())
                                                        : static_cast<ID2D1Brush*>(brushSubBar.Get()));
    }

    // Subtle cosmic dust accents in banner background
    {
        const auto dustBrush = makeBrush(theme.textPrimary, 0.28f);
        const float pts[6][3] = {
            {0.72f, 0.24f, 1.3f}, {0.82f, 0.62f, 1.5f}, {0.91f, 0.30f, 1.2f},
            {0.64f, 0.72f, 1.1f}, {0.87f, 0.78f, 1.0f}, {0.77f, 0.18f, 1.1f}
        };
        for (const auto& p : pts) {
            renderTarget_->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(x + p[0] * w, y + p[1] * headerH), p[2], p[2]),
                dustBrush.Get());
        }
    }

    // Top & bottom dual-accent neon bars on the header
    const auto topStripe = makeAccentGradient(x, y, x + w, y);
    renderTarget_->FillRectangle(
        D2D1::RectF(x, y, x + w, y + 3.0f),
        topStripe ? static_cast<ID2D1Brush*>(topStripe.Get()) : static_cast<ID2D1Brush*>(brushAccent1.Get()));
    renderTarget_->FillRectangle(
        D2D1::RectF(x, y + headerH - 2.0f, x + w, y + headerH),
        topStripe ? static_cast<ID2D1Brush*>(topStripe.Get()) : static_cast<ID2D1Brush*>(brushAccent1.Get()));

    // Crisp geometric 4-point Star emblem on left of banner
    if (star4PointGeo_) {
        const float sx = x + 34.0f;
        const float sy = y + headerH * 0.50f;
        const auto glowHalo = makeBrush(theme.accent1, 0.18f);
        renderTarget_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sx, sy), 21.0f, 21.0f), glowHalo.Get());

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(11.0f, 11.0f) *
            D2D1::Matrix3x2F::Rotation(45.0f) *
            D2D1::Matrix3x2F::Translation(sx, sy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), brushAccent2.Get());

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(17.5f, 17.5f) *
            D2D1::Matrix3x2F::Translation(sx, sy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), brushAccent1.Get());

        renderTarget_->SetTransform(
            D2D1::Matrix3x2F::Scale(7.5f, 7.5f) *
            D2D1::Matrix3x2F::Translation(sx, sy));
        renderTarget_->FillGeometry(star4PointGeo_.Get(), brushText.Get());

        renderTarget_->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    const std::wstring brand = L"S T A R";
    renderTarget_->DrawTextW(
        brand.c_str(),
        static_cast<UINT32>(brand.size()),
        titleFont_.Get(),
        D2D1::RectF(x + 62.0f, y + 12.0f, x + w - 16.0f, y + 52.0f),
        brushText.Get());

    const std::wstring subTag = std::wstring(L"GTA VI  //  ") + theme.displayName;
    renderTarget_->DrawTextW(
        subTag.c_str(),
        static_cast<UINT32>(subTag.size()),
        titleSubFont_.Get(),
        D2D1::RectF(x + 63.0f, y + 50.0f, x + w - 16.0f, y + 72.0f),
        brushAccent1.Get());

    // 2. Breadcrumb + Counter Bar
    float curY = y + headerH;
    const float subBarH = 26.0f;
    renderTarget_->FillRectangle(D2D1::RectF(x, curY, x + w, curY + subBarH), brushSubBar.Get());

    renderTarget_->DrawTextW(
        page.breadcrumb.c_str(),
        static_cast<UINT32>(page.breadcrumb.size()),
        subHeaderFont_.Get(),
        D2D1::RectF(x + 12.0f, curY, x + w - 76.0f, curY + subBarH),
        brushAccent1.Get());

    wchar_t counterBuf[32]{};
    const int totalRows = static_cast<int>(page.rows.size());
    swprintf_s(counterBuf, L"%d / %d", totalRows > 0 ? (page.selectedIndex + 1) : 0, totalRows);
    subHeaderFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
    renderTarget_->DrawTextW(
        counterBuf,
        static_cast<UINT32>(wcslen(counterBuf)),
        subHeaderFont_.Get(),
        D2D1::RectF(x + w - 84.0f, curY, x + w - 12.0f, curY + subBarH),
        brushText.Get());
    subHeaderFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

    curY += subBarH;

    // 3. Scrollable Row Viewport (up to 8 visible rows + scrollbar track)
    const float rowH = 40.0f;
    const int visibleCount = std::min(totalRows, page.maxVisibleRows);
    const bool needsScroll = totalRows > page.maxVisibleRows;
    const float listStartY = curY;
    const float scrollTrackW = needsScroll ? 8.0f : 0.0f;
    const float contentRight = x + w - scrollTrackW;

    for (int slot = 0; slot < visibleCount; ++slot) {
        const int idx = page.scrollOffset + slot;
        if (idx < 0 || idx >= totalRows) break;

        const MenuDisplayRow& row = page.rows[static_cast<size_t>(idx)];
        const bool selected = (idx == page.selectedIndex);

        const D2D1_RECT_F rowRect = D2D1::RectF(x, curY, contentRight, curY + rowH);
        ID2D1SolidColorBrush* bgBrush =
            selected ? brushSelBg.Get() : ((slot % 2 == 0) ? brushRowBg.Get() : brushRowStripe.Get());
        renderTarget_->FillRectangle(rowRect, bgBrush);

        if (selected) {
            renderTarget_->FillRectangle(D2D1::RectF(x, curY, x + 4.0f, curY + rowH), brushAccent1.Get());
        }

        // Right-aligned pill or submenu chevron
        float pillLeftX = contentRight - 10.0f;
        if (!row.pillText.empty()) {
            if (row.pillStyle == RowPillStyle::SubmenuArrow) {
                pillLeftX = contentRight - 64.0f;
                pillFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
                renderTarget_->DrawTextW(
                    row.pillText.c_str(),
                    static_cast<UINT32>(row.pillText.size()),
                    pillFont_.Get(),
                    D2D1::RectF(pillLeftX, curY, contentRight - 12.0f, curY + rowH),
                    selected ? brushSelText.Get() : brushAccent1.Get());
                pillFont_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            } else {
                const float pillW = (row.pillText.size() > 9) ? 128.0f : 86.0f;
                pillLeftX = contentRight - pillW - 10.0f;
                const D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
                    D2D1::RectF(pillLeftX, curY + 8.0f, contentRight - 10.0f, curY + rowH - 8.0f),
                    4.0f,
                    4.0f);
                ID2D1SolidColorBrush* pBg = brushOff.Get();
                if (row.pillStyle == RowPillStyle::On) pBg = brushOn.Get();
                else if (row.pillStyle == RowPillStyle::Accent) pBg = brushAction.Get();
                else if (row.pillStyle == RowPillStyle::Muted) pBg = brushOff.Get();
                renderTarget_->FillRoundedRectangle(pill, pBg);
                renderTarget_->DrawTextW(
                    row.pillText.c_str(),
                    static_cast<UINT32>(row.pillText.size()),
                    pillFont_.Get(),
                    pill.rect,
                    brushText.Get());
            }
        }

        // Optional Kerosene-style EXP honesty badge
        float labelRightX = pillLeftX - 8.0f;
        if (row.expBadge) {
            const float expW = 34.0f;
            const D2D1_ROUNDED_RECT expBox = D2D1::RoundedRect(
                D2D1::RectF(labelRightX - expW, curY + 11.0f, labelRightX, curY + rowH - 11.0f),
                3.0f,
                3.0f);
            renderTarget_->FillRoundedRectangle(expBox, brushExp.Get());
            const wchar_t* expTxt = L"EXP";
            renderTarget_->DrawTextW(expTxt, 3, badgeFont_.Get(), expBox.rect, brushText.Get());
            labelRightX -= (expW + 6.0f);
        }

        renderTarget_->DrawTextW(
            row.label.c_str(),
            static_cast<UINT32>(row.label.size()),
            itemFont_.Get(),
            D2D1::RectF(x + 14.0f, curY, labelRightX, curY + rowH),
            selected ? brushSelText.Get() : brushText.Get());

        renderTarget_->DrawLine(
            D2D1::Point2F(x, curY + rowH),
            D2D1::Point2F(contentRight, curY + rowH),
            brushSep.Get(),
            1.0f);

        curY += rowH;
    }

    // Scrollbar track & proportional thumb
    if (needsScroll) {
        const float listH = static_cast<float>(visibleCount) * rowH;
        const D2D1_RECT_F trackRect = D2D1::RectF(contentRight, listStartY, x + w, listStartY + listH);
        renderTarget_->FillRectangle(trackRect, brushSubBar.Get());

        const float fracVisible = static_cast<float>(visibleCount) / static_cast<float>(totalRows);
        const float thumbH = std::max(22.0f, listH * fracVisible);
        const float maxScroll = static_cast<float>(totalRows - visibleCount);
        const float scrollFrac = (maxScroll > 0.0f) ? (static_cast<float>(page.scrollOffset) / maxScroll) : 0.0f;
        const float thumbY = listStartY + scrollFrac * (listH - thumbH);
        renderTarget_->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(contentRight + 1.5f, thumbY + 2.0f, x + w - 1.5f, thumbY + thumbH - 2.0f), 2.5f, 2.5f),
            brushAccent1.Get());
    }

    // 4. Description + Live Telemetry panel
    curY += 6.0f;
    const float descH = 128.0f;
    const D2D1_RECT_F descRect = D2D1::RectF(x, curY, x + w, curY + descH);
    renderTarget_->FillRectangle(descRect, brushDescBg.Get());
    renderTarget_->FillRectangle(
        D2D1::RectF(x, curY, x + w, curY + 2.0f),
        topStripe ? static_cast<ID2D1Brush*>(topStripe.Get()) : static_cast<ID2D1Brush*>(brushAccent1.Get()));

    std::wstring descText;
    if (page.selectedIndex >= 0 && page.selectedIndex < totalRows) {
        descText = page.rows[static_cast<size_t>(page.selectedIndex)].description;
    }
    renderTarget_->DrawTextW(
        descText.c_str(),
        static_cast<UINT32>(descText.size()),
        bodyFont_.Get(),
        D2D1::RectF(x + 12.0f, curY + 8.0f, x + w - 12.0f, curY + 62.0f),
        brushText.Get());

    // Live status line 1: Process + active character + live FOV
    wchar_t statusLine1[180]{};
    if (telemetry.attached) {
        const std::wstring activeChar = Utf8ToWide(telemetry.activeCharacter);
        if (telemetry.liveFovDegrees.has_value()) {
            swprintf_s(
                statusLine1,
                L"larp.exe (PID %lu)  |  %s  |  FOV %.0f\x00B0",
                static_cast<unsigned long>(telemetry.pid),
                activeChar.c_str(),
                *telemetry.liveFovDegrees);
        } else {
            swprintf_s(
                statusLine1,
                L"larp.exe (PID %lu)  |  Active: %s",
                static_cast<unsigned long>(telemetry.pid),
                activeChar.c_str());
        }
    } else {
        const std::wstring st = Utf8ToWide(telemetry.attachStatus);
        swprintf_s(statusLine1, L"Status: %s", st.c_str());
    }
    renderTarget_->DrawTextW(
        statusLine1,
        static_cast<UINT32>(wcslen(statusLine1)),
        bodyFont_.Get(),
        D2D1::RectF(x + 12.0f, curY + 68.0f, x + w - 12.0f, curY + 90.0f),
        telemetry.attached ? brushAccent2.Get() : brushWarn.Get());

    // Live status line 2: Action feedback or active telemetry
    std::wstring line2;
    ID2D1SolidColorBrush* line2Brush = brushMuted.Get();
    if (!telemetry.lastActionStatus.empty()) {
        line2 = Utf8ToWide(telemetry.lastActionStatus);
        line2Brush = telemetry.lastActionSucceeded ? brushOn.Get() : brushWarn.Get();
    } else if (telemetry.noClipEnabled) {
        line2 = telemetry.partnerLockedForLanding
                    ? L"NoClip: FLYING  |  Partner Auto-TP: LOCKED"
                    : L"NoClip: FLYING  |  Partner Auto-TP: Idle";
        line2Brush = brushAccent1.Get();
    } else if (telemetry.mapWaypointActive && telemetry.mapWaypointPos.has_value()) {
        wchar_t wpBuf[128]{};
        swprintf_s(
            wpBuf,
            L"Waypoint ready: (%.0f, %.0f, %.0f)",
            telemetry.mapWaypointPos->x,
            telemetry.mapWaypointPos->y,
            telemetry.mapWaypointPos->z);
        line2 = wpBuf;
        line2Brush = brushAccent1.Get();
    } else if (telemetry.godModeEnabled) {
        line2 = L"GodMode: ";
        line2 += telemetry.jasonProtected ? L"Jason [OK]  " : L"Jason [--]  ";
        line2 += telemetry.luciaProtected ? L"Lucia [OK]" : L"Lucia [--]";
    } else {
        line2 = L"Star // External safe mode  |  Clean restore on END exit";
    }
    renderTarget_->DrawTextW(
        line2.c_str(),
        static_cast<UINT32>(line2.size()),
        bodyFont_.Get(),
        D2D1::RectF(x + 12.0f, curY + 92.0f, x + w - 12.0f, curY + 120.0f),
        line2Brush);

    curY += descH;

    // 5. Bottom Controls Footer Bar
    const float footerH = 26.0f;
    renderTarget_->FillRectangle(D2D1::RectF(x, curY, x + w, curY + footerH), brushFooterBg.Get());
    const std::wstring footer = L"F4 Menu | UP/DN Nav | L/R Step/Page | ENTER Select | BKSP Back | END Quit";
    renderTarget_->DrawTextW(
        footer.c_str(),
        static_cast<UINT32>(footer.size()),
        footerFont_.Get(),
        D2D1::RectF(x + 6.0f, curY, x + w - 6.0f, curY + footerH),
        brushMuted.Get());

    curY += footerH;

    // Crisp outer theme frame around the entire Star panel
    renderTarget_->DrawRectangle(D2D1::RectF(x, y, x + w, curY), brushBorder.Get(), 1.4f);
}

void OverlayWindow::DrawCompactHudPill(const FeatureTelemetry& telemetry, const StarThemePalette& theme) {
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> bgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> textBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush;
    renderTarget_->CreateSolidColorBrush(ToD2D(theme.subBarBg, 0.90f), bgBrush.GetAddressOf());
    renderTarget_->CreateSolidColorBrush(ToD2D(theme.textPrimary), textBrush.GetAddressOf());
    renderTarget_->CreateSolidColorBrush(ToD2D(theme.accent1), accentBrush.GetAddressOf());

    std::wstring label = L"\x2605 STAR";
    if (telemetry.godModeEnabled) label += L"  |  GODMODE";
    if (telemetry.noClipEnabled) {
        label += telemetry.partnerLockedForLanding ? L"  |  NOCLIP+TP" : L"  |  NOCLIP";
    }
    if (telemetry.fovEnabled) {
        wchar_t fovBuf[32]{};
        swprintf_s(fovBuf, L"  |  FOV %.0f\x00B0", telemetry.targetFovDegrees);
        label += fovBuf;
    }
    label += L"  [F4]";

    const D2D1_ROUNDED_RECT box = D2D1::RoundedRect(D2D1::RectF(8.0f, 8.0f, 404.0f, 36.0f), 4.0f, 4.0f);
    renderTarget_->FillRoundedRectangle(box, bgBrush.Get());
    renderTarget_->DrawRoundedRectangle(box, accentBrush.Get(), 1.3f);
    renderTarget_->DrawTextW(
        label.c_str(),
        static_cast<UINT32>(label.size()),
        footerFont_.Get(),
        box.rect,
        textBrush.Get());
}

} // namespace gta6
