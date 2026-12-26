#pragma once

#include "Math.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gta6 {

enum class StarThemeId : int {
    RoyalAmethyst = 0,
    PearlViolet = 1,
    ViceSunset = 2,
    StarlightGold = 3,
    MidnightOcean = 4,
    ObsidianCrimson = 5,
    KeroseneAmber = 6,
    Count = 7
};

struct ColorRgba {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct StarThemePalette {
    StarThemeId id = StarThemeId::RoyalAmethyst;
    const wchar_t* displayName = L"Royal Amethyst";
    const char* configKey = "royal_amethyst";

    ColorRgba accent1{};      // Primary accent (selection bar, highlights, star glow)
    ColorRgba accent2{};      // Secondary accent (gradient pair, active badges)
    ColorRgba bannerTop{};
    ColorRgba bannerBottom{};
    ColorRgba subBarBg{};
    ColorRgba breadcrumbBg{};
    ColorRgba rowBg{};
    ColorRgba rowStripeBg{};
    ColorRgba selectedRowBg{};
    ColorRgba selectedText{};
    ColorRgba descBg{};
    ColorRgba footerBg{};
    ColorRgba textPrimary{};
    ColorRgba textMuted{};
    ColorRgba pillOnBg{};
    ColorRgba pillOffBg{};
    ColorRgba pillActionBg{};
    ColorRgba badgeExpBg{};
    ColorRgba borderColor{};
    ColorRgba warnColor{};
};

const StarThemePalette& GetStarTheme(StarThemeId id) noexcept;
StarThemeId ParseStarThemeKey(std::string_view key) noexcept;
StarThemeId StepStarTheme(StarThemeId current, int delta) noexcept;

struct StarSettings {
    StarThemeId theme = StarThemeId::RoyalAmethyst;
    bool rememberOptions = true;
    bool savedGodMode = false;
    bool savedFovEnabled = false;
    float savedFovDegrees = 90.0f;
    float savedNoClipSpeedMps = 18.0f;
    bool savedPartnerAutoTp = true;
};

enum class TextUnits { Codepoints, HundredthsEm };
std::string TruncateUtf8(std::string_view text, size_t budget, TextUnits units = TextUnits::Codepoints);
std::vector<std::string> WrapUtf8Lines(std::string_view text, size_t budget, size_t maxLines,
                                       TextUnits units = TextUnits::Codepoints);

std::string SerializeStarSettings(const StarSettings& s);
StarSettings ParseStarSettings(std::string_view text) noexcept;
bool SaveStarSettingsFile(const std::wstring& filePath, const StarSettings& s);
StarSettings LoadStarSettingsFile(const std::wstring& filePath);

struct SavedBookmark {
    std::string name;
    Vec3 position{};
};

std::string SerializeBookmarks(const std::vector<SavedBookmark>& bookmarks);
std::vector<SavedBookmark> ParseBookmarks(std::string_view text);
bool SaveBookmarksFile(const std::wstring& filePath, const std::vector<SavedBookmark>& bookmarks);
std::vector<SavedBookmark> LoadBookmarksFile(const std::wstring& filePath);

struct LandmarkEntry {
    std::string id;
    std::string name;
    std::string region;
    std::string district;
    std::string category;
    std::string area;
    Vec3 position{};
    bool hasZ = false;
    bool unconfirmed = false;
};

struct LandmarkDistrict {
    std::string name;
    std::vector<LandmarkEntry> places;
};

struct LandmarkRegion {
    std::string name;
    std::vector<LandmarkDistrict> districts;
    size_t totalPlaces = 0;
};

struct LandmarkCatalog {
    std::vector<LandmarkRegion> regions;
    size_t totalPlaces = 0;
};

// Pure parser for Kerosene's CC-BY-4.0 locations.txt format:
//   id | x | y | z | region | district | category | flags | name | area
LandmarkCatalog ParseLocationsCatalog(std::string_view text);
LandmarkCatalog LoadLocationsCatalogFile(const std::wstring& filePath);

// Resolves paths next to the running Star.exe (or ..\data\locations.txt when run from build\).
std::wstring GetExecutableDirectory();
std::wstring ResolveLocationsFilePath();

} // namespace gta6
