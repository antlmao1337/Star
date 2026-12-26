#include "StarLoadouts.hpp"

#include "StarSpawner.hpp"

#include <natives.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace gta6 {

namespace {

constexpr const char* kDefaultSlotNames[kLoadoutSlotCount] = {
    "Slot 1: Street",
    "Slot 2: Heist Crew",
    "Slot 3: Tactical",
    "Slot 4: Heavy Assault",
    "Slot 5: Custom"
};

constexpr uint32_t kKnownUnarmedHash = 0x5595784FU;

struct BuiltInWeaponRef {
    uint32_t hash;
    const char* fallbackName;
};

// Verified GTA VI 1.0.2.1 weapon hashes from data/weapons.txt (ACDevkit/Kerosene 0.13.0).
constexpr BuiltInWeaponRef kTemplateHeist[] = {
    {0x9FCAD864U, "Schlamm DRX"},
    {0x9B877501U, "Vom Feuer VF5"},
    {0x298D4E30U, "Duke 556"},
    {0x8A47693CU, "Goodwin Comshot 12"},
    {0x25EAE03CU, "Sticky Bomb"},
    {0x82ACE2D4U, "Flash Grenade"},
    {0x4969611CU, "Combat Knife"}
};

constexpr BuiltInWeaponRef kTemplateStealth[] = {
    {0x5875B5DCU, "Klose K17"},
    {0xEDDA1BF8U, "Vom Feuer VF5C"},
    {0xE685E32FU, "Hawk & Little Mediator"},
    {0x2F824957U, "Fairview FF-SR"},
    {0x82ACE2D4U, "Flash Grenade"},
    {0x4969611CU, "Combat Knife"},
    {0xEBA4BBDEU, "Flashlight"}
};

constexpr BuiltInWeaponRef kTemplateHeavy[] = {
    {0x29EB8AE0U, "Fairview Kalinga .50"},
    {0xB371B958U, "Vom Feuer VF-G1"},
    {0x62315124U, "Kozlov KVGA-12"},
    {0xD1882243U, "AdB M350"},
    {0xF6F083A9U, "Fairview FF-50"},
    {0x7115D13AU, "Deever Tech GLR40"},
    {0x1FEF3CBDU, "Hauners H-AT"},
    {0xC24E18BFU, "Frag Grenade"}
};

constexpr BuiltInWeaponRef kTemplateStreet[] = {
    {0x63701876U, "Duke 1922"},
    {0x241C85A2U, "Wortham W-10"},
    {0x5DD5E66DU, "Kozlov KZ-59"},
    {0xF238661CU, "Fortune & Son Moreland 850"},
    {0x517AB3F0U, "Molotov"},
    {0x29E48687U, "Baseball Bat"}
};

std::string_view TrimSv(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string SanitizeIniValue(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\r' || c == '\n' || c == '|') {
            out.push_back(' ');
        } else {
            out.push_back(c);
        }
    }
    const std::string_view trimmed = TrimSv(out);
    return std::string(trimmed);
}

bool ParseHexU32(std::string_view s, uint32_t& out) noexcept {
    s = TrimSv(s);
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.empty() || s.size() > 8) return false;
    uint32_t v = 0;
    for (char c : s) {
        uint32_t n = 0;
        if (c >= '0' && c <= '9') n = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') n = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') n = static_cast<uint32_t>(c - 'A' + 10);
        else return false;
        v = (v << 4) | n;
    }
    out = v;
    return v != 0;
}

bool ContainsHash(const std::vector<LoadoutWeaponItem>& list, uint32_t hash) noexcept {
    for (const auto& it : list) {
        if (it.hash == hash) return true;
    }
    return false;
}

std::string ResolveWeaponDisplayName(
    uint32_t hash,
    const char* fallbackName,
    const std::vector<WeaponEntry>& allWeapons) {
    for (const auto& w : allWeapons) {
        if (w.hash == hash && !w.name.empty()) {
            return w.name;
        }
    }
    return fallbackName ? std::string(fallbackName) : std::string("Weapon");
}

void DeleteDroppedPickupSafe(Entity& pickup) {
    if (!pickup.valid() || !ENTITY::DOES_ENTITY_EXIST(pickup)) return;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(pickup, TRUE, TRUE);
    Entity ref = pickup;
    ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    pickup = Entity{};
}

// Removes a single weapon from ped using verified GTA VI 1.0.2.1 natives
// (REMOVE_ALL_PED_WEAPONS / REMOVE_WEAPON_FROM_PED do not exist in 1.0.2.1 natives.h).
void RemoveSingleWeaponFromPed(const Ped& me, uint32_t weaponHash) {
    if (!me.valid() || weaponHash == 0) return;
    if (WEAPON::HAS_PED_GOT_WEAPON(me, weaponHash, 0, FALSE) == FALSE) return;

    WEAPON::SET_CURRENT_PED_WEAPON(me, weaponHash, TRUE, 0, FALSE, FALSE, 0);
    Entity dropped = WEAPON::MAKE_PED_DROP_WEAPON(me, FALSE, 0, FALSE, FALSE);
    DeleteDroppedPickupSafe(dropped);

    if (WEAPON::HAS_PED_GOT_WEAPON(me, weaponHash, 0, FALSE) != FALSE) {
        WEAPON::SET_PED_DROPS_INVENTORY_WEAPON(me, weaponHash, Vector3{0.0f, 0.0f, 0.0f, 0.0f}, FALSE);
    }
}

void RefillWeaponAmmoMax(const Ped& me, uint32_t weaponHash) {
    const Hash ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(me, weaponHash);
    if (ammoType == 0) return;
    alignas(16) int maxAmmoBuf[4] = {};
    (void)WEAPON::GET_MAX_AMMO(me, reinterpret_cast<Any>(maxAmmoBuf), weaponHash);
    const int maxAmmo = (maxAmmoBuf[0] > 0) ? maxAmmoBuf[0] : 999;
    WEAPON::SET_PED_AMMO_BY_TYPE(me, ammoType, maxAmmo, 0);
}

} // namespace

// -----------------------------------------------------------------------------
// Pure offline-testable helpers
// -----------------------------------------------------------------------------

LoadoutSlotArray MakeDefaultLoadoutSlots() {
    LoadoutSlotArray slots{};
    for (size_t i = 0; i < kLoadoutSlotCount; ++i) {
        slots[i].name = kDefaultSlotNames[i];
    }
    return slots;
}

std::string SerializeLoadouts(const LoadoutSlotArray& slots) {
    std::ostringstream out;
    out << "# Star Saved Weapons Wheel Loadouts (star_loadouts.ini)\n";
    out << "# Format per slot: [slot_0..4], name=<label>, w0..w15=0xHASH|Name\n\n";

    for (size_t i = 0; i < kLoadoutSlotCount; ++i) {
        const auto& slot = slots[i];
        std::string safeName = SanitizeIniValue(slot.name);
        if (safeName.empty()) safeName = kDefaultSlotNames[i];

        out << "[slot_" << i << "]\n";
        out << "name=" << safeName << "\n";

        size_t written = 0;
        for (const auto& w : slot.weapons) {
            if (written >= kMaxWeaponsPerLoadout) break;
            if (w.hash == 0) continue;
            char hexBuf[16]{};
            std::snprintf(hexBuf, sizeof(hexBuf), "0x%08X", w.hash);
            std::string wName = SanitizeIniValue(w.name);
            if (wName.empty()) wName = hexBuf;
            out << "w" << written << "=" << hexBuf << "|" << wName << "\n";
            ++written;
        }
        out << "\n";
    }
    return out.str();
}

LoadoutSlotArray ParseLoadouts(std::string_view text) {
    LoadoutSlotArray slots = MakeDefaultLoadoutSlots();
    int activeSlot = -1;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimSv(text.substr(pos, nl - pos));
        pos = nl + 1;

        if (line.empty() || line.front() == '#' || line.front() == ';') continue;

        if (line.front() == '[' && line.back() == ']') {
            std::string_view sec = TrimSv(line.substr(1, line.size() - 2));
            activeSlot = -1;
            if (sec.size() == 6 && sec.substr(0, 5) == "slot_" &&
                sec[5] >= '0' && sec[5] < static_cast<char>('0' + kLoadoutSlotCount)) {
                activeSlot = static_cast<int>(sec[5] - '0');
                slots[static_cast<size_t>(activeSlot)].weapons.clear();
            }
            continue;
        }

        if (activeSlot < 0 || activeSlot >= static_cast<int>(kLoadoutSlotCount)) continue;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;

        const std::string_view key = TrimSv(line.substr(0, eq));
        const std::string_view val = TrimSv(line.substr(eq + 1));
        auto& slot = slots[static_cast<size_t>(activeSlot)];

        if (key == "name") {
            const std::string clean = SanitizeIniValue(val);
            if (!clean.empty()) slot.name = clean;
            continue;
        }

        if (!key.empty() && (key[0] == 'w' || key[0] == 'W')) {
            if (slot.weapons.size() >= kMaxWeaponsPerLoadout) continue;
            const size_t sep = val.find('|');
            const std::string_view hashSv = (sep == std::string_view::npos) ? val : val.substr(0, sep);
            const std::string_view nameSv = (sep == std::string_view::npos) ? std::string_view{} : val.substr(sep + 1);

            uint32_t hash = 0;
            if (!ParseHexU32(hashSv, hash)) continue;
            if (ContainsHash(slot.weapons, hash)) continue;

            std::string wName = SanitizeIniValue(nameSv);
            if (wName.empty()) {
                char hexBuf[16]{};
                std::snprintf(hexBuf, sizeof(hexBuf), "0x%08X", hash);
                wName = hexBuf;
            }
            slot.weapons.push_back(LoadoutWeaponItem{std::move(wName), hash});
        }
    }

    return slots;
}

int LoadoutBuiltInTemplateCount() noexcept {
    return 4;
}

const char* LoadoutBuiltInTemplateName(int templateIdx) noexcept {
    switch (templateIdx) {
    case 0:  return "Heist Loadout";
    case 1:  return "Stealth Loadout";
    case 2:  return "Heavy Loadout";
    case 3:  return "Street Crew";
    default: return "Heist Loadout";
    }
}

// -----------------------------------------------------------------------------
// StarLoadouts member implementation
// -----------------------------------------------------------------------------

StarLoadouts::StarLoadouts() : slots_(MakeDefaultLoadoutSlots()) {}

bool StarLoadouts::LoadFromFile(const std::wstring& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) {
        slots_ = MakeDefaultLoadoutSlots();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    slots_ = ParseLoadouts(ss.str());
    return true;
}

bool StarLoadouts::SaveToFile(const std::wstring& filePath) const {
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string text = SerializeLoadouts(slots_);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

const WeaponLoadoutSlot& StarLoadouts::Slot(size_t slotIdx) const {
    return slots_[slotIdx < kSlotCount ? slotIdx : 0U];
}

WeaponLoadoutSlot& StarLoadouts::Slot(size_t slotIdx) {
    return slots_[slotIdx < kSlotCount ? slotIdx : 0U];
}

bool StarLoadouts::SlotContainsWeapon(size_t slotIdx, uint32_t weaponHash) const noexcept {
    if (slotIdx >= kSlotCount || weaponHash == 0) return false;
    return ContainsHash(slots_[slotIdx].weapons, weaponHash);
}

bool StarLoadouts::ToggleWeaponInSlot(size_t slotIdx, const WeaponEntry& w, bool* addedOut) {
    if (slotIdx >= kSlotCount || w.hash == 0) return false;
    auto& list = slots_[slotIdx].weapons;
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].hash == w.hash) {
            list.erase(list.begin() + static_cast<ptrdiff_t>(i));
            if (addedOut) *addedOut = false;
            return true;
        }
    }
    if (list.size() >= kMaxWeaponsPerSlot) {
        if (addedOut) *addedOut = false;
        return false;
    }
    std::string cleanName = SanitizeIniValue(w.name);
    if (cleanName.empty()) {
        char hexBuf[16]{};
        std::snprintf(hexBuf, sizeof(hexBuf), "0x%08X", w.hash);
        cleanName = hexBuf;
    }
    list.push_back(LoadoutWeaponItem{std::move(cleanName), w.hash});
    if (addedOut) *addedOut = true;
    return true;
}

void StarLoadouts::ClearSlot(size_t slotIdx) {
    if (slotIdx >= kSlotCount) return;
    slots_[slotIdx].weapons.clear();
}

void StarLoadouts::SetSlotName(size_t slotIdx, std::string name) {
    if (slotIdx >= kSlotCount) return;
    std::string clean = SanitizeIniValue(name);
    slots_[slotIdx].name = clean.empty() ? std::string(kDefaultSlotNames[slotIdx]) : std::move(clean);
}

int StarLoadouts::LoadBuiltInPreset(
    size_t slotIdx,
    int templateIdx,
    const std::vector<WeaponEntry>& allWeapons) {
    if (slotIdx >= kSlotCount) return 0;

    const BuiltInWeaponRef* src = nullptr;
    size_t srcCount = 0;
    switch (templateIdx) {
    case 0:
        src = kTemplateHeist;
        srcCount = sizeof(kTemplateHeist) / sizeof(kTemplateHeist[0]);
        break;
    case 1:
        src = kTemplateStealth;
        srcCount = sizeof(kTemplateStealth) / sizeof(kTemplateStealth[0]);
        break;
    case 2:
        src = kTemplateHeavy;
        srcCount = sizeof(kTemplateHeavy) / sizeof(kTemplateHeavy[0]);
        break;
    case 3:
        src = kTemplateStreet;
        srcCount = sizeof(kTemplateStreet) / sizeof(kTemplateStreet[0]);
        break;
    default:
        src = kTemplateHeist;
        srcCount = sizeof(kTemplateHeist) / sizeof(kTemplateHeist[0]);
        break;
    }

    auto& list = slots_[slotIdx].weapons;
    list.clear();
    for (size_t i = 0; i < srcCount && list.size() < kMaxWeaponsPerSlot; ++i) {
        if (ContainsHash(list, src[i].hash)) continue;
        list.push_back(LoadoutWeaponItem{
            ResolveWeaponDisplayName(src[i].hash, src[i].fallbackName, allWeapons),
            src[i].hash
        });
    }
    return static_cast<int>(list.size());
}

size_t StarLoadouts::CaptureCurrentWheel(
    const Ped& me,
    const std::vector<WeaponEntry>& allWeapons,
    size_t slotIdx,
    std::string* statusOut) {
    if (slotIdx >= kSlotCount) {
        if (statusOut) *statusOut = "Capture wheel failed: invalid slot";
        return 0;
    }
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        if (statusOut) *statusOut = "Capture wheel failed: player ped unavailable";
        return 0;
    }

    const uint32_t unarmedHash = WEAPON::_GET_DEFAULT_UNARMED_WEAPON_HASH(me);
    std::vector<LoadoutWeaponItem> captured;
    captured.reserve(kMaxWeaponsPerSlot);

    // Capture the currently held weapon first so re-applying equips what the player was holding.
    alignas(16) uint32_t curWep[4] = {};
    if (WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(curWep), 0, FALSE) != FALSE &&
        curWep[0] != 0 && curWep[0] != kKnownUnarmedHash && curWep[0] != unarmedHash &&
        WEAPON::IS_WEAPON_VALID(curWep[0]) != FALSE) {
        captured.push_back(LoadoutWeaponItem{
            ResolveWeaponDisplayName(curWep[0], nullptr, allWeapons),
            curWep[0]
        });
    }

    for (const auto& w : allWeapons) {
        if (captured.size() >= kMaxWeaponsPerSlot) break;
        if (w.hash == 0 || w.hash == kKnownUnarmedHash || w.hash == unarmedHash) continue;
        if (w.category == "Hidden & Unused") continue;
        if (ContainsHash(captured, w.hash)) continue;
        if (WEAPON::IS_WEAPON_VALID(w.hash) == FALSE) continue;
        if (WEAPON::HAS_PED_GOT_WEAPON(me, w.hash, 0, FALSE) != FALSE) {
            captured.push_back(LoadoutWeaponItem{w.name, w.hash});
        }
    }

    if (captured.empty()) {
        if (statusOut) *statusOut = "No weapons detected on your current wheel";
        return 0;
    }

    slots_[slotIdx].weapons = std::move(captured);
    if (statusOut) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "Saved %zu weapon%s to %s",
                      slots_[slotIdx].weapons.size(),
                      slots_[slotIdx].weapons.size() == 1 ? "" : "s",
                      slots_[slotIdx].name.c_str());
        *statusOut = buf;
    }
    return slots_[slotIdx].weapons.size();
}

bool StarLoadouts::ApplySlotToPed(
    const Ped& me,
    size_t slotIdx,
    const std::vector<WeaponEntry>* allWeapons,
    std::string* statusOut) {
    if (slotIdx >= kSlotCount) {
        if (statusOut) *statusOut = "Apply loadout failed: invalid slot";
        return false;
    }
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        if (statusOut) *statusOut = "Apply loadout failed: player ped unavailable";
        return false;
    }

    const auto& slot = slots_[slotIdx];
    if (slot.weapons.empty()) {
        if (statusOut) *statusOut = slot.name + " is empty (capture or add weapons first)";
        return false;
    }

    const uint32_t unarmedHash = WEAPON::_GET_DEFAULT_UNARMED_WEAPON_HASH(me);

    // 1. Clear weapons currently on the player's wheel that are NOT in this preset.
    if (allWeapons != nullptr) {
        for (const auto& w : *allWeapons) {
            if (w.hash == 0 || w.hash == kKnownUnarmedHash || w.hash == unarmedHash) continue;
            if (w.category == "Hidden & Unused") continue;
            if (ContainsHash(slot.weapons, w.hash)) continue;
            if (WEAPON::IS_WEAPON_VALID(w.hash) == FALSE) continue;
            if (WEAPON::HAS_PED_GOT_WEAPON(me, w.hash, 0, FALSE) != FALSE) {
                RemoveSingleWeaponFromPed(me, w.hash);
            }
        }
    } else {
        // Fallback bounded clear when no full catalog was passed: strip best/current non-preset weapons.
        uint32_t prevRemoved = 0;
        for (int iter = 0; iter < 16; ++iter) {
            const uint32_t best = WEAPON::GET_BEST_PED_WEAPON(me, FALSE, FALSE);
            if (best == 0 || best == kKnownUnarmedHash || best == unarmedHash || best == prevRemoved) break;
            if (ContainsHash(slot.weapons, best)) break;
            prevRemoved = best;
            RemoveSingleWeaponFromPed(me, best);
        }
    }

    // 2. Give every weapon in the preset with max ammo via StarSpawner's verified async path.
    int granted = 0;
    uint32_t firstEquipped = 0;
    for (const auto& item : slot.weapons) {
        if (item.hash == 0 || WEAPON::IS_WEAPON_VALID(item.hash) == FALSE) continue;

        bool hasIt = (WEAPON::HAS_PED_GOT_WEAPON(me, item.hash, 0, FALSE) != FALSE);
        if (!hasIt) {
            hasIt = spawner::GiveWeaponItem(me, item.hash, nullptr);
        }
        if (hasIt) {
            RefillWeaponAmmoMax(me, item.hash);
            if (firstEquipped == 0) firstEquipped = item.hash;
            ++granted;
        }
    }

    if (firstEquipped != 0) {
        WEAPON::SET_CURRENT_PED_WEAPON(me, firstEquipped, TRUE, 0, FALSE, FALSE, 0);
    }

    if (statusOut) {
        char buf[96]{};
        if (granted > 0) {
            std::snprintf(buf, sizeof(buf), "Equipped %s (%d/%zu weapons)",
                          slot.name.c_str(), granted, slot.weapons.size());
        } else {
            std::snprintf(buf, sizeof(buf), "Failed to apply %s (no valid weapons)", slot.name.c_str());
        }
        *statusOut = buf;
    }
    return granted > 0;
}

} // namespace gta6
