#pragma once

#include "MenuUI.hpp"
#include "ModFeatures.hpp"
#include "StarData.hpp"

#include <Windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

namespace gta6 {

class OverlayWindow {
public:
    OverlayWindow() = default;
    ~OverlayWindow();

    OverlayWindow(const OverlayWindow&) = delete;
    OverlayWindow& operator=(const OverlayWindow&) = delete;

    bool Create(HINSTANCE instance);
    void Destroy();

    // Repositions the overlay to track the target game window (or primary monitor top-left).
    void SyncToTargetWindow(HWND targetWindow);

    void Render(const MenuController& menu, const FeatureTelemetry& telemetry);

    void AdvanceIntro(float dtSeconds) noexcept;
    void SkipIntro() noexcept;
    void ReplayIntro() noexcept;
    bool IsIntroPlaying() const noexcept { return !introDone_; }

    HWND Handle() const noexcept { return hwnd_; }

private:
    bool EnsureDeviceResources();
    void ReleaseDeviceResources();
    void BuildStarGeometries();
    void DrawIntroAnimation(float progress, const StarThemePalette& theme);
    void DrawMenuPanel(const MenuController& menu, const FeatureTelemetry& telemetry);
    void DrawCompactHudPill(const FeatureTelemetry& telemetry, const StarThemePalette& theme);

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    static constexpr float kIntroDurationSec = 2.00f;

    HWND hwnd_ = nullptr;
    int width_ = 436;
    int height_ = 610;
    int posX_ = 32;
    int posY_ = 32;

    float introElapsed_ = 0.0f;
    bool introDone_ = false;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> renderTarget_;

    // Device-independent vector Star emblems (center at origin, unit radius = 1.0f)
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> star4PointGeo_;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> star5PointGeo_;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleSubFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> subHeaderFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> itemFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> pillFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> badgeFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> footerFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> introLogoFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> introSubFont_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> introHintFont_;
};

} // namespace gta6
