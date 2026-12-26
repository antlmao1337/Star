#include "GameWorld.hpp"
#include "MenuUI.hpp"
#include "ModFeatures.hpp"
#include "Offsets.hpp"
#include "OverlayWindow.hpp"
#include "ProcessMemory.hpp"
#include "StarData.hpp"

#include <Windows.h>
#include <timeapi.h>
#include <chrono>

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    timeBeginPeriod(1);

    gta6::OverlayWindow overlay;
    if (!overlay.Create(instance)) {
        timeEndPeriod(1);
        return 1;
    }

    const std::wstring exeDir = gta6::GetExecutableDirectory();
    const std::wstring settingsPath = exeDir + L"\\star_settings.ini";
    const std::wstring bookmarksPath = exeDir + L"\\star_bookmarks.ini";
    const std::wstring locationsPath = gta6::ResolveLocationsFilePath();

    gta6::ProcessMemory mem;
    gta6::GameWorld world(gta6::DefaultOffsets());
    gta6::ModFeatures features(world);
    gta6::MenuController menu;
    menu.InitializeData(
        gta6::LoadStarSettingsFile(settingsPath),
        gta6::LoadBookmarksFile(bookmarksPath),
        gta6::LoadLocationsCatalogFile(locationsPath),
        settingsPath,
        bookmarksPath);

    using Clock = std::chrono::steady_clock;
    auto prevTime = Clock::now();
    auto lastAttachAttempt = Clock::now() - std::chrono::seconds(5);
    auto lastWindowSync = Clock::now() - std::chrono::seconds(5);
    auto lastRender = Clock::now() - std::chrono::seconds(1);

    bool running = true;
    while (running) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - prevTime).count();
        prevTime = now;

        // Maintain process attachment with graceful handling if larp.exe exits or restarts.
        if (mem.IsAttached()) {
            if (!mem.IsProcessAlive()) {
                mem.Detach();
                features.OnProcessLost();
            } else {
                menu.ApplyRememberedOptionsIfPending(features, mem);
            }
        } else if (now - lastAttachAttempt >= std::chrono::milliseconds(1000)) {
            lastAttachAttempt = now;
            if (mem.Attach()) {
                menu.ApplyRememberedOptionsIfPending(features, mem);
            }
        }

        // Pin overlay to larp.exe client top-left (~5 Hz check).
        if (now - lastWindowSync >= std::chrono::milliseconds(200)) {
            lastWindowSync = now;
            HWND targetHwnd = mem.IsAttached() ? mem.FindMainWindow() : nullptr;
            overlay.SyncToTargetWindow(targetHwnd);
        }

        const bool gameFocused = mem.IsAttached() && mem.IsTargetForeground();
        const bool allowMenuNav = !mem.IsAttached() || gameFocused;

        const gta6::MenuKeyState keys = menu.PollKeys(allowMenuNav);
        if (keys.quitApp) {
            menu.SaveSettingsSnapshot(features);
            running = false;
            break;
        }
        if (overlay.IsIntroPlaying()) {
            overlay.AdvanceIntro(dt);
            if (keys.AnyMenuInput()) {
                overlay.SkipIntro();
            }
        } else {
            if (menu.HandleInput(keys, features, mem)) {
                running = false;
                break;
            }
            if (menu.ConsumeReplayIntroRequest()) {
                overlay.ReplayIntro();
            }
        }

        const gta6::NoClipInput flyInput =
            features.IsNoClipEnabled() ? gta6::MenuController::PollNoClipInput(gameFocused)
                                       : gta6::NoClipInput{};

        features.Tick(mem, flyInput, dt);

        const auto renderInterval = overlay.IsIntroPlaying()
                                        ? std::chrono::milliseconds(16)
                                        : std::chrono::milliseconds(33);
        if (now - lastRender >= renderInterval) {
            lastRender = now;
            overlay.Render(menu, features.Telemetry());
        }

        DWORD sleepMs = 16;
        if (features.IsNoClipEnabled()) sleepMs = 1;
        else if (features.IsGodModeEnabled() || overlay.IsIntroPlaying()) sleepMs = 4;
        Sleep(sleepMs);
    }

    menu.SaveSettingsSnapshot(features);
    features.RestoreAll(mem);
    mem.Detach();
    overlay.Destroy();
    timeEndPeriod(1);
    return 0;
}
