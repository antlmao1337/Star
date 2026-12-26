#pragma once

#include "Math.hpp"
#include "StarData.hpp"

#include <main.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gta6 {

enum class BlipCategory : int {
    FightClubs = 0,
    BanksAndVaults = 1,
    AirportsAndHelipads = 2,
    GunAndGearShops = 3,
    BeachesAndLandmarks = 4,
    Count = 5
};

// Hard global blip cap so we never exhaust RAGE's minimap blip pool.
inline constexpr size_t kMaxTotalBlips = 64;

struct BlipPoint {
    std::string name;
    Vec3 position{};
    BlipCategory category = BlipCategory::FightClubs;
    bool hasZ = false;
};

// Per-category native blip appearance config.
// Note on GTA VI 1.0.2.1 provenance:
//   - MAP::BLIP_ADD_FOR_COORDS (0x09692FFDAAB262AC), HUD::DOES_BLIP_EXIST (0xBF7F4C4E327D05E8),
//     HUD::REMOVE_BLIP (0xB8555AB50D3C3625), HUD::SET_BLIP_SCALE (0x84D05DA82C78BBE9),
//     HUD::SET_BLIP_SPRITE (0xF812ADA38B08B2CD), and MAP::BLIP_ADD_MODIFIER (0x40E921D099D2C9B5)
//     are all corroborated in sdk/vicehook/inc/natives.h.
//   - Specific GTA VI 1.0.2.1 blip style / sprite / color-modifier hashes are NOT yet dumped
//     in this repo, so styleHash defaults to 0 (unverified) and spriteHash/modifierHash remain
//     unset (std::nullopt) until configured via SetCategoryStyle().
struct BlipCategoryStyle {
    uint32_t styleHash = 0u;
    std::optional<uint32_t> spriteHash{};
    std::optional<uint32_t> modifierHash{};
    float scale = 0.85f;
    bool styleVerified = false;
};

// -----------------------------------------------------------------------------
// Pure category filter & deduplication helpers (offline unit-testable)
// -----------------------------------------------------------------------------

const char* BlipCategoryName(BlipCategory cat) noexcept;
size_t BlipCategoryCap(BlipCategory cat) noexcept;
float BlipCategoryMinSpacing(BlipCategory cat) noexcept;

// Returns true if a LandmarkEntry from data/locations.txt belongs to the given category.
bool MatchesBlipCategory(const LandmarkEntry& entry, BlipCategory cat) noexcept;

// Collects deduplicated, prioritized blip points for a category.
// For BlipCategory::FightClubs, always returns the 3 verified Fight Club rings
// (The Cage, B.A.M. Backyard, Under the Causeway) regardless of catalog contents.
// When maxCount == 0, uses BlipCategoryCap(cat).
std::vector<BlipPoint> CollectBlipPointsForCategory(
    const LandmarkCatalog& catalog,
    BlipCategory cat,
    size_t maxCount = 0);

// -----------------------------------------------------------------------------
// StarBlips: Kerosene-style toggleable Minimap Blips using verified MAP/HUD natives
// -----------------------------------------------------------------------------

class StarBlips {
public:
    StarBlips();

    void SetCatalog(const LandmarkCatalog* catalog) noexcept { catalog_ = catalog; }

    void SetCategoryStyle(BlipCategory cat, const BlipCategoryStyle& style) noexcept;
    const BlipCategoryStyle& GetCategoryStyle(BlipCategory cat) const noexcept;

    bool IsCategoryEnabled(BlipCategory cat) const noexcept;
    bool ToggleCategory(BlipCategory cat);
    bool SetCategoryEnabled(BlipCategory cat, bool enabled);

    void EnableAll();
    void ClearAll();

    size_t ActiveBlipCount() const noexcept;
    size_t ActiveBlipCount(BlipCategory cat) const noexcept;
    const std::vector<BlipPoint>& PlannedPoints(BlipCategory cat) const noexcept;
    const std::string& LastStatus() const noexcept { return lastStatus_; }

private:
    static constexpr size_t kCatCount = static_cast<size_t>(BlipCategory::Count);

    struct ActiveBlip {
        int handle = 0;
        BlipPoint point{};
    };

    static bool IsValidCategory(BlipCategory cat) noexcept {
        const int idx = static_cast<int>(cat);
        return idx >= 0 && idx < static_cast<int>(BlipCategory::Count);
    }

    void SpawnCategoryBlips(BlipCategory cat);
    void RemoveCategoryBlips(BlipCategory cat);
    void RemoveBlipHandleSafe(int& handle) noexcept;

    const LandmarkCatalog* catalog_ = nullptr;
    std::array<bool, kCatCount> enabled_{};
    std::array<BlipCategoryStyle, kCatCount> styles_{};
    std::array<std::vector<BlipPoint>, kCatCount> planned_{};
    std::array<std::vector<ActiveBlip>, kCatCount> active_{};
    std::string lastStatus_;
};

} // namespace gta6
