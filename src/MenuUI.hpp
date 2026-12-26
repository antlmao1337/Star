#pragma once

#include "ModFeatures.hpp"
#include "StarData.hpp"

#include <Windows.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace gta6 {

enum class MenuPageId : int {
    Main = 0,
    Player = 1,
    Camera = 2,
    Teleport = 3,
    SavedSpots = 4,
    LocationsRegions = 5,
    LocationsDistricts = 6,
    LocationsPlaces = 7,
    Settings = 8
};

enum class RowPillStyle : int {
    None = 0,
    On = 1,
    Off = 2,
    Accent = 3,
    Muted = 4,
    SubmenuArrow = 5
};

struct MenuDisplayRow {
    std::wstring label;
    std::wstring pillText;
    RowPillStyle pillStyle = RowPillStyle::None;
    bool expBadge = false;
    std::wstring description;
};

struct MenuKeyState {
    bool toggleMenu = false;
    bool navUp = false;
    bool navDown = false;
    bool navLeft = false;
    bool navRight = false;
    bool activate = false;
    bool back = false;
    bool quitApp = false;
    bool pageUp = false;
    bool pageDown = false;

    bool AnyMenuInput() const noexcept {
        return toggleMenu || navUp || navDown || navLeft || navRight || activate || back || pageUp || pageDown;
    }
};

struct MenuPageView {
    std::wstring title;
    std::wstring breadcrumb;
    int selectedIndex = 0;
    int scrollOffset = 0;
    int maxVisibleRows = 8;
    std::vector<MenuDisplayRow> rows;
};

class MenuController {
public:
    static constexpr int kMaxVisibleRows = 8;

    MenuController();

    void InitializeData(
        StarSettings initialSettings,
        std::vector<SavedBookmark> initialBookmarks,
        LandmarkCatalog catalog,
        std::wstring settingsPath,
        std::wstring bookmarksPath);

    bool IsOpen() const noexcept { return isOpen_; }
    void SetOpen(bool open) noexcept { isOpen_ = open; }

    StarThemeId CurrentThemeId() const noexcept { return settings_.theme; }
    const StarThemePalette& CurrentTheme() const noexcept { return GetStarTheme(settings_.theme); }
    const StarSettings& Settings() const noexcept { return settings_; }

    bool ConsumeReplayIntroRequest() noexcept {
        const bool req = replayIntroRequested_;
        replayIntroRequested_ = false;
        return req;
    }

    // Applies saved options (GodMode, FOV, NoClip speed, Partner Auto-TP) once game attaches.
    void ApplyRememberedOptionsIfPending(ModFeatures& features, const ProcessMemory& mem);

    // Persists current settings if Remember Options is enabled (or saves Remember=OFF state).
    void SaveSettingsSnapshot(const ModFeatures& features);

    // Polls keyboard-only navigation keys with clean rising-edge detection.
    MenuKeyState PollKeys(bool allowMenuNavigation);

    // Reads real-time held flight keys for NoClip (only when game is foreground).
    static NoClipInput PollNoClipInput(bool gameIsForeground) noexcept;

    // Applies key edges to menu state and returns true if user requested exit (END key).
    bool HandleInput(const MenuKeyState& keys, ModFeatures& features, const ProcessMemory& mem);

    // Builds the current page's display rows, title, breadcrumb, and scroll window.
    MenuPageView BuildCurrentPageView(const FeatureTelemetry& telemetry) const;

private:
    struct NavFrame {
        MenuPageId page = MenuPageId::Main;
        int selected = 0;
        int scroll = 0;
        size_t regionIdx = 0;
        size_t districtIdx = 0;
    };

    bool RisingEdge(int slot, int vkPrimary, int vkSecondary = 0) noexcept;
    void PushPage(MenuPageId page, size_t regionIdx = 0, size_t districtIdx = 0);
    void PopPage();
    void ClampSelection(int itemCount);
    int CurrentItemCount() const;
    void AdjustScroll(int itemCount);

    bool isOpen_ = true;
    std::vector<NavFrame> stack_;
    std::array<bool, 10> prevDown_{};

    StarSettings settings_{};
    bool pendingRememberedApply_ = false;
    bool replayIntroRequested_ = false;

    std::vector<SavedBookmark> bookmarks_;
    LandmarkCatalog catalog_{};
    std::wstring settingsPath_;
    std::wstring bookmarksPath_;
};

} // namespace gta6
