#pragma once

#include "StarCatalog.hpp"

#include <main.h>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gta6 {

inline constexpr size_t kLoadoutSlotCount = 5;
inline constexpr size_t kMaxWeaponsPerLoadout = 16;

struct LoadoutWeaponItem {
    std::string name;
    uint32_t hash = 0;
};

struct WeaponLoadoutSlot {
    std::string name;
    std::vector<LoadoutWeaponItem> weapons;
};

using LoadoutSlotArray = std::array<WeaponLoadoutSlot, kLoadoutSlotCount>;

// Pure offline-testable INI serialization, parsing, and default helpers (no game natives required).
LoadoutSlotArray MakeDefaultLoadoutSlots();
std::string SerializeLoadouts(const LoadoutSlotArray& slots);
LoadoutSlotArray ParseLoadouts(std::string_view text);

int LoadoutBuiltInTemplateCount() noexcept;
const char* LoadoutBuiltInTemplateName(int templateIdx) noexcept;

class StarLoadouts {
public:
    static constexpr size_t kSlotCount = kLoadoutSlotCount;
    static constexpr size_t kMaxWeaponsPerSlot = kMaxWeaponsPerLoadout;

    StarLoadouts();

    // Persistence (star_loadouts.ini).
    bool LoadFromFile(const std::wstring& filePath);
    bool SaveToFile(const std::wstring& filePath) const;

    // Slot inspection & offline customization.
    const WeaponLoadoutSlot& Slot(size_t slotIdx) const;
    WeaponLoadoutSlot& Slot(size_t slotIdx);
    const LoadoutSlotArray& Slots() const noexcept { return slots_; }

    bool SlotContainsWeapon(size_t slotIdx, uint32_t weaponHash) const noexcept;
    bool ToggleWeaponInSlot(size_t slotIdx, const WeaponEntry& w, bool* addedOut = nullptr);
    void ClearSlot(size_t slotIdx);
    void SetSlotName(size_t slotIdx, std::string name);

    // Populates slotIdx with a built-in starter preset (0=Heist, 1=Stealth, 2=Heavy, 3=Street Crew).
    // Resolves weapon display names from allWeapons when provided, using verified fallback names otherwise.
    int LoadBuiltInPreset(size_t slotIdx, int templateIdx, const std::vector<WeaponEntry>& allWeapons);

    // Live GTA VI 1.0.2.1 weapon-wheel snapshot & application (script fiber).
    size_t CaptureCurrentWheel(const Ped& me, const std::vector<WeaponEntry>& allWeapons,
                               size_t slotIdx, std::string* statusOut = nullptr);
    bool ApplySlotToPed(const Ped& me, size_t slotIdx,
                        const std::vector<WeaponEntry>* allWeapons = nullptr,
                        std::string* statusOut = nullptr);

private:
    LoadoutSlotArray slots_;
};

} // namespace gta6
