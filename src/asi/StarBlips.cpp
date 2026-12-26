#include "StarBlips.hpp"

#include <natives.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace gta6 {

namespace {

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool ContainsAny(std::string_view haystackLower, const std::initializer_list<std::string_view>& needles) noexcept {
    for (std::string_view n : needles) {
        if (!n.empty() && haystackLower.find(n) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

Vector3 ToV3(const Vec3& v) noexcept {
    Vector3 out{};
    out.x = v.x;
    out.y = v.y;
    out.z = v.z;
    out._w = 0.0f;
    return out;
}

bool IsTooCloseHorizontal(const Vec3& a, const Vec3& b, float minSpacingMeters) noexcept {
    if (minSpacingMeters <= 0.0f) return false;
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return (dx * dx + dy * dy) < (minSpacingMeters * minSpacingMeters);
}

int EntryPriorityScore(const LandmarkEntry& e, BlipCategory cat) noexcept {
    int score = e.unconfirmed ? 0 : 100;
    const std::string nameLower = ToLowerAscii(e.name);
    switch (cat) {
    case BlipCategory::BanksAndVaults:
        if (ContainsAny(nameLower, {"bank", "vault", "credit union", "casino"})) score += 30;
        if (ContainsAny(nameLower, {"jewel"})) score += 15;
        break;
    case BlipCategory::AirportsAndHelipads:
        if (ContainsAny(nameLower, {"airport", "airfield", "helipad", "heliport", "air station", "vcia control tower"})) {
            score += 30;
        }
        break;
    case BlipCategory::GunAndGearShops:
        if (ContainsAny(nameLower, {"ammu", "gun", "weapon", "firearm", "armory"})) score += 35;
        if (ContainsAny(nameLower, {"pawn"})) score += 15;
        break;
    case BlipCategory::BeachesAndLandmarks:
        if (ContainsAny(nameLower, {"ocean view", "malibu", "vercetti", "oceanarium", "boardwalk",
                                    "vice city sign", "lighthouse", "beach party", "leaf links",
                                    "stadium", "starfish"})) {
            score += 35;
        }
        break;
    default:
        break;
    }
    return score;
}

} // namespace

// -----------------------------------------------------------------------------
// Pure category filter & collection helpers
// -----------------------------------------------------------------------------

const char* BlipCategoryName(BlipCategory cat) noexcept {
    switch (cat) {
    case BlipCategory::FightClubs:          return "Fight Club Venues";
    case BlipCategory::BanksAndVaults:      return "Banks & Vaults";
    case BlipCategory::AirportsAndHelipads: return "Airports & Helipads";
    case BlipCategory::GunAndGearShops:     return "Gun & Gear Shops";
    case BlipCategory::BeachesAndLandmarks: return "Beaches & Vice Landmarks";
    default:                                return "Unknown";
    }
}

size_t BlipCategoryCap(BlipCategory cat) noexcept {
    // Sum across all 5 categories: 3 + 16 + 14 + 14 + 17 = 64 == kMaxTotalBlips.
    switch (cat) {
    case BlipCategory::FightClubs:          return 3;
    case BlipCategory::BanksAndVaults:      return 16;
    case BlipCategory::AirportsAndHelipads: return 14;
    case BlipCategory::GunAndGearShops:     return 14;
    case BlipCategory::BeachesAndLandmarks: return 17;
    default:                                return 0;
    }
}

float BlipCategoryMinSpacing(BlipCategory cat) noexcept {
    switch (cat) {
    case BlipCategory::FightClubs:          return 5.0f;
    case BlipCategory::BanksAndVaults:      return 35.0f;
    case BlipCategory::AirportsAndHelipads: return 140.0f;
    case BlipCategory::GunAndGearShops:     return 35.0f;
    case BlipCategory::BeachesAndLandmarks: return 240.0f;
    default:                                return 25.0f;
    }
}

bool MatchesBlipCategory(const LandmarkEntry& entry, BlipCategory cat) noexcept {
    if (!IsPlausibleWorldPos(entry.position)) return false;

    const std::string name = ToLowerAscii(entry.name);
    const std::string region = ToLowerAscii(entry.region);
    const std::string district = ToLowerAscii(entry.district);
    const std::string category = ToLowerAscii(entry.category);

    switch (cat) {
    case BlipCategory::FightClubs:
        // Fight Club rings are provided directly from verified coordinates in CollectBlipPointsForCategory.
        return false;

    case BlipCategory::BanksAndVaults: {
        if (ContainsAny(name, {"fairbanks", "corked wine", "sneaker", "car park", "racetrack", "riverbank"})) {
            return false;
        }
        return ContainsAny(name, {"bank", "vault", "pawn", "jewel", "casino", "credit union"});
    }

    case BlipCategory::AirportsAndHelipads: {
        if (ContainsAny(name, {"substation", "service gate", "metro", "train"})) {
            return false;
        }
        if (ContainsAny(name, {"airport", "airfield", "helipad", "heliport", "airstrip",
                               "aviation", "air station", "vcia control tower", "hangar", "runway"})) {
            return true;
        }
        return district == "airport" && category == "transport";
    }

    case BlipCategory::GunAndGearShops: {
        return ContainsAny(name, {"ammu", "gun", "weapon", "pawn", "hardware",
                                  "hunting", "firearm", "tactical", "armory", "surplus"});
    }

    case BlipCategory::BeachesAndLandmarks: {
        if (entry.unconfirmed) return false;
        if (ContainsAny(name, {"restroom", "pharmacy", "liquor", "convenience", "parking", "substation", "atm"})) {
            return false;
        }
        const bool inViceOrKeys =
            (region == "vice city") || (region == "vice beach") || (region == "keys & islands");
        if (!inViceOrKeys) return false;

        if (ContainsAny(name, {"beach", "ocean view", "malibu", "boardwalk", "pier", "lighthouse",
                               "vercetti", "starfish", "oceanarium", "vice city sign",
                               "golf club", "stadium", "marina", "vice pass"})) {
            return true;
        }
        return (category == "nature & landmarks") || (category == "entertainment & leisure");
    }

    default:
        return false;
    }
}

std::vector<BlipPoint> CollectBlipPointsForCategory(
    const LandmarkCatalog& catalog,
    BlipCategory cat,
    size_t maxCount) {
    const size_t cap = (maxCount > 0) ? std::min(maxCount, kMaxTotalBlips) : BlipCategoryCap(cat);
    std::vector<BlipPoint> result;
    if (cap == 0) return result;

    if (cat == BlipCategory::FightClubs) {
        // Verified coordinates from FightClubVI 0.3.13 venues.txt (matching Math.hpp FindFightClubVenue).
        static constexpr struct {
            const char* name;
            Vec3 pos;
        } kFightClubRings[3] = {
            {"The Cage",           {-1169.4f,  1236.3f, 4.185f}},
            {"B.A.M. Backyard",    {-2822.0f, -3345.5f, 5.400f}},
            {"Under the Causeway", {  305.6f, -1510.1f, 1.400f}}
        };
        for (size_t i = 0; i < 3 && result.size() < cap; ++i) {
            result.push_back({kFightClubRings[i].name, kFightClubRings[i].pos, BlipCategory::FightClubs, true});
        }
        return result;
    }

    struct ScoredCandidate {
        const LandmarkEntry* entry = nullptr;
        int priority = 0;
    };
    std::vector<ScoredCandidate> candidates;

    for (const LandmarkRegion& reg : catalog.regions) {
        for (const LandmarkDistrict& dist : reg.districts) {
            for (const LandmarkEntry& place : dist.places) {
                if (MatchesBlipCategory(place, cat)) {
                    candidates.push_back({&place, EntryPriorityScore(place, cat)});
                }
            }
        }
    }

    std::stable_sort(
        candidates.begin(),
        candidates.end(),
        [](const ScoredCandidate& a, const ScoredCandidate& b) {
            return a.priority > b.priority;
        });

    const float minSpacing = BlipCategoryMinSpacing(cat);
    result.reserve(std::min(cap, candidates.size()));
    for (const ScoredCandidate& c : candidates) {
        if (result.size() >= cap) break;
        bool duplicate = false;
        for (const BlipPoint& existing : result) {
            if (IsTooCloseHorizontal(existing.position, c.entry->position, minSpacing)) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;

        BlipPoint bp{};
        bp.name = c.entry->name;
        bp.position = c.entry->position;
        bp.category = cat;
        bp.hasZ = c.entry->hasZ;
        result.push_back(std::move(bp));
    }

    return result;
}

// -----------------------------------------------------------------------------
// StarBlips implementation
// -----------------------------------------------------------------------------

StarBlips::StarBlips() {
    for (size_t i = 0; i < kCatCount; ++i) {
        styles_[i].styleHash = 0u;
        styles_[i].scale = (i == static_cast<size_t>(BlipCategory::FightClubs)) ? 1.0f : 0.85f;
        styles_[i].styleVerified = false;
    }
}

void StarBlips::SetCategoryStyle(BlipCategory cat, const BlipCategoryStyle& style) noexcept {
    if (!IsValidCategory(cat)) return;
    styles_[static_cast<size_t>(cat)] = style;
}

const BlipCategoryStyle& StarBlips::GetCategoryStyle(BlipCategory cat) const noexcept {
    static const BlipCategoryStyle kDefault{};
    if (!IsValidCategory(cat)) return kDefault;
    return styles_[static_cast<size_t>(cat)];
}

bool StarBlips::IsCategoryEnabled(BlipCategory cat) const noexcept {
    if (!IsValidCategory(cat)) return false;
    return enabled_[static_cast<size_t>(cat)];
}

bool StarBlips::ToggleCategory(BlipCategory cat) {
    if (!IsValidCategory(cat)) return false;
    const bool next = !enabled_[static_cast<size_t>(cat)];
    return SetCategoryEnabled(cat, next);
}

bool StarBlips::SetCategoryEnabled(BlipCategory cat, bool enabled) {
    if (!IsValidCategory(cat)) return false;
    const size_t idx = static_cast<size_t>(cat);
    if (enabled == enabled_[idx]) {
        return enabled_[idx];
    }

    if (enabled) {
        enabled_[idx] = true;
        SpawnCategoryBlips(cat);
    } else {
        RemoveCategoryBlips(cat);
        enabled_[idx] = false;
        lastStatus_ = std::string("Blips OFF: ") + BlipCategoryName(cat);
    }
    return enabled_[idx];
}

void StarBlips::EnableAll() {
    for (int i = 0; i < static_cast<int>(BlipCategory::Count); ++i) {
        SetCategoryEnabled(static_cast<BlipCategory>(i), true);
    }
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "Blips: All categories enabled (%zu active)", ActiveBlipCount());
    lastStatus_ = buf;
}

void StarBlips::ClearAll() {
    for (int i = 0; i < static_cast<int>(BlipCategory::Count); ++i) {
        RemoveCategoryBlips(static_cast<BlipCategory>(i));
        enabled_[static_cast<size_t>(i)] = false;
    }
    lastStatus_ = "Blips: All cleared";
}

size_t StarBlips::ActiveBlipCount() const noexcept {
    size_t total = 0;
    for (const auto& list : active_) {
        total += list.size();
    }
    return total;
}

size_t StarBlips::ActiveBlipCount(BlipCategory cat) const noexcept {
    if (!IsValidCategory(cat)) return 0;
    return active_[static_cast<size_t>(cat)].size();
}

const std::vector<BlipPoint>& StarBlips::PlannedPoints(BlipCategory cat) const noexcept {
    static const std::vector<BlipPoint> kEmpty;
    if (!IsValidCategory(cat)) return kEmpty;
    return planned_[static_cast<size_t>(cat)];
}

void StarBlips::RemoveBlipHandleSafe(int& handle) noexcept {
    if (handle == 0) return;
    if (HUD::DOES_BLIP_EXIST(handle) != FALSE) {
        alignas(16) uint64_t cell = static_cast<uint64_t>(static_cast<uint32_t>(handle));
        HUD::REMOVE_BLIP(reinterpret_cast<Any>(&cell));
    }
    handle = 0;
}

void StarBlips::RemoveCategoryBlips(BlipCategory cat) {
    if (!IsValidCategory(cat)) return;
    auto& list = active_[static_cast<size_t>(cat)];
    for (ActiveBlip& ab : list) {
        RemoveBlipHandleSafe(ab.handle);
    }
    list.clear();
}

void StarBlips::SpawnCategoryBlips(BlipCategory cat) {
    if (!IsValidCategory(cat)) return;
    const size_t idx = static_cast<size_t>(cat);
    RemoveCategoryBlips(cat);

    static const LandmarkCatalog kEmptyCatalog{};
    const LandmarkCatalog& src = catalog_ ? *catalog_ : kEmptyCatalog;
    planned_[idx] = CollectBlipPointsForCategory(src, cat);

    const BlipCategoryStyle& style = styles_[idx];
    size_t spawned = 0;

    for (const BlipPoint& pt : planned_[idx]) {
        if (ActiveBlipCount() >= kMaxTotalBlips) break;

        // Verified corroborated native: MAP::BLIP_ADD_FOR_COORDS (0x09692FFDAAB262AC).
        const int handle = MAP::BLIP_ADD_FOR_COORDS(style.styleHash, ToV3(pt.position));
        if (handle == 0 || HUD::DOES_BLIP_EXIST(handle) == FALSE) {
            continue;
        }

        if (std::isfinite(style.scale) && style.scale > 0.1f) {
            (void)HUD::SET_BLIP_SCALE(handle, std::clamp(style.scale, 0.25f, 2.5f));
        }
        if (style.spriteHash.has_value() && *style.spriteHash != 0u) {
            HUD::SET_BLIP_SPRITE(handle, *style.spriteHash, TRUE);
        }
        if (style.modifierHash.has_value() && *style.modifierHash != 0u) {
            (void)MAP::BLIP_ADD_MODIFIER(handle, *style.modifierHash);
        }

        active_[idx].push_back({handle, pt});
        ++spawned;
    }

    char buf[128]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "Blips ON: %s (%zu/%zu)",
        BlipCategoryName(cat),
        spawned,
        planned_[idx].size());
    lastStatus_ = buf;
}

} // namespace gta6
