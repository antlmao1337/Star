#include "StarBodyguards.hpp"

#include "StarCatalog.hpp"
#include "StarSpawner.hpp"

#include <natives.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gta6 {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = 0.017453292519943295f;

// Verified GTA VI 1.0.2.1 (build 1794606036) 64-bit model keys & ped names:
//   - player_story000_00 (0x6B13B6B43F959856) verified in StarCatalog.hpp
//   - player_story001_00 (0xC238E1F46D530E67) MurmurHash3_x64_128 verified
//   - Tactical / Street / Security ped names extracted verbatim from verified FightClub
//     1.0.2.1 roster/opponents/crowd lists and hashed via MurmurModelKey().
constexpr uint64_t kModelJason = 0x6B13B6B43F959856ULL;
constexpr uint64_t kModelLucia = 0xC238E1F46D530E67ULL;

constexpr const char* kTacticalModels[] = {
    "ie_hitka_m_00",
    "m_air_recru_m_00",
    "m_air_train_f_00",
    "ie_flrob_f_00",
    "ie_drvai_m_01",
    "ie_drvai_f_00",
    "ie_atss_f_00"
};

constexpr const char* kStreetEnforcerModels[] = {
    "g_m_m_kingfishers_00",
    "g_m_m_fro_exotc_00",
    "ie_gangi_m_00",
    "ie_gangi_m_01",
    "m_clb_deal_m_00",
    "com_dlr_miss_dealer_m_00",
    "a_m_x_aa_criminalcitycrime_casual_mixed_mid_00"
};

constexpr const char* kSecurityGuardModels[] = {
    "a_m_m_aa_corporate_formal_mixed_high_00",
    "a_m_m_aa_bigshot_nightlife_mixed_high_00",
    "cs_the_destroyer",
    "ie_fhtc_m_00",
    "ie_atmfn_m_00",
    "a_f_m_aa_corporate_formal_mixed_high_00",
    "s_f_x_aa_gymstaffhigh_00"
};

// Verified GTA VI 1.0.2.1 weapon hashes from data/weapons.txt (ACDevkit/Kerosene 0.13.0).
constexpr uint32_t kWepSchlammDrx       = 0x9FCAD864U; // Tactical Pistol (9mm)
constexpr uint32_t kWepFairviewKalinga  = 0x29EB8AE0U; // .50 Cal Pistol
constexpr uint32_t kWepVomFeuerVf5      = 0x9B877501U; // Military SMG
constexpr uint32_t kWepAdbPd90          = 0x78F78BADU; // Assault SMG
constexpr uint32_t kWepDuke556          = 0x298D4E30U; // Carbine Rifle
constexpr uint32_t kWepVomFeuerVfg1     = 0xB371B958U; // Special Carbine
constexpr uint32_t kWepGoodwinComshot12 = 0x8A47693CU; // Combat Shotgun
constexpr uint32_t kWepKozlovKvga12     = 0x62315124U; // Auto Shotgun
constexpr uint32_t kWepAdbM350          = 0xD1882243U; // Combat Machine Gun
constexpr uint32_t kWepGoodwinLmg6      = 0xF2FB85F4U; // Assault Machine Gun

bool IsMemReadableSafe(uint64_t addr, size_t n) noexcept {
    if (addr < 0x10000ULL || addr + n < addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    if ((mbi.Protect & 0xEEU) == 0) return false;
    const uint64_t regionEnd = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + n) <= regionEnd;
}

Vector3 ToV3(const Vec3& v) noexcept {
    return Vector3{v.x, v.y, v.z, 0.0f};
}

Vec3 FromV3(const Vector3& v) noexcept {
    return Vec3{v.x, v.y, v.z};
}

bool IsPedAliveSafe(const Ped& p) noexcept {
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return false;
    if (ENTITY::IS_ENTITY_DEAD(p) != FALSE) return false;
    // Never call IS_PED_DEAD_OR_DYING in per-tick scans (known hang in GTA VI 1.0.2.1).
    return ENTITY::GET_ENTITY_HEALTH(p) > 10;
}

// ENTITY::GET_ENTITY_MODEL returns the full 64-bit model key in cell 0 on GTA VI 1.0.2.1
// (natives.h truncates the wrapper return type to 32-bit Hash, so invoke directly as uint64_t).
uint64_t GetEntityModelKey64(const Entity& ent) noexcept {
    if (!ent.valid() || !ENTITY::DOES_ENTITY_EXIST(ent)) return 0ULL;
    return vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, ent);
}

template <typename AcceptFn>
bool ScanManagedNearbyPeds(const Ped& center, AcceptFn&& accept) noexcept {
    alignas(16) uint64_t buf[8] = {};
    PED::GET_PED_NEARBY_PEDS(center, reinterpret_cast<Any>(buf), -1);
    const uint64_t arr = buf[0];
    if (!IsMemReadableSafe(arr, 0x30)) return false;
    const auto* q = reinterpret_cast<const uint64_t*>(arr);
    const uint64_t count = q[2];
    if (count > 512ULL) return false;
    if (count == 0ULL) return true;
    if (!IsMemReadableSafe(arr + 0x28ULL, static_cast<size_t>(count) * 16U)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        Entity e{q[5 + i * 2], q[6 + i * 2]};
        if (e.valid()) {
            if (!accept(e)) break;
        }
    }
    return true;
}

bool GiveAndMaxWeaponForPed(const Ped& ped, uint32_t weaponHash, bool equipNow) {
    if (!ped.valid() || weaponHash == 0) return false;
    if (WEAPON::IS_WEAPON_VALID(weaponHash) == FALSE) return false;

    if (WEAPON::HAS_PED_GOT_WEAPON(ped, weaponHash, 0, FALSE) == FALSE) {
        if (!spawner::GiveWeaponItem(ped, weaponHash, nullptr)) {
            return false;
        }
    }

    const Hash ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(ped, weaponHash);
    if (ammoType != 0) {
        alignas(16) int maxAmmoBuf[4] = {};
        (void)WEAPON::GET_MAX_AMMO(ped, reinterpret_cast<Any>(maxAmmoBuf), weaponHash);
        const int maxAmmo = (maxAmmoBuf[0] > 0) ? maxAmmoBuf[0] : 999;
        WEAPON::SET_PED_AMMO_BY_TYPE(ped, ammoType, maxAmmo, 0);
    }

    if (equipNow) {
        WEAPON::SET_CURRENT_PED_WEAPON(ped, weaponHash, TRUE, 0, FALSE, FALSE, 0);
        WEAPON::SET_PED_CURRENT_WEAPON_VISIBLE(ped, TRUE, TRUE, FALSE);
    }
    return true;
}

} // namespace

// -----------------------------------------------------------------------------
// Pure offline-testable helpers
// -----------------------------------------------------------------------------

Vec3 ComputeBodyguardFormationOffset(int index, int count, float radius) noexcept {
    if (count <= 0) count = 1;
    if (index < 0) index = 0;
    if (index >= count) index = index % count;
    if (!std::isfinite(radius) || radius < 1.2f) radius = 2.6f;

    // Protective rear/flank semicircle behind the player so guards never block the camera
    // or spawn embedded inside the player's capsule.
    // Single guard stands slightly behind-right; multiple guards fan evenly from -130 deg to +130 deg
    // around the rear (-Y) axis, stepping to a second rank if count > 4.
    const int ring = index / 4;
    const int ringStart = ring * 4;
    const int ringCount = std::min(4, count - ringStart);
    const int ringPos = index - ringStart;
    const float r = radius + static_cast<float>(ring) * 1.45f;

    if (ringCount == 1) {
        const float side = (ring == 0) ? 0.65f : -0.65f;
        return Vec3{r * side, -r * 0.76f, 0.0f};
    }

    // Spread evenly across a 220-degree rear arc centered at -Y (angle = -pi/2).
    const float t = static_cast<float>(ringPos) / static_cast<float>(ringCount - 1);
    const float spreadRad = (220.0f * kDegToRad);
    const float angle = (-0.5f * kPi) - (0.5f * spreadRad) + t * spreadRad;
    return Vec3{std::cos(angle) * r, std::sin(angle) * r, 0.0f};
}

Vec3 ComputeBodyguardWorldSpawnPos(
    const Vec3& playerPos,
    float headingDeg,
    int index,
    int count,
    float radius) noexcept {
    const Vec3 local = ComputeBodyguardFormationOffset(index, count, radius);
    if (!IsPlausibleWorldPos(playerPos)) return playerPos;
    const float h = std::isfinite(headingDeg) ? headingDeg : 0.0f;
    const float rad = h * kDegToRad;
    // RAGE heading: forward = (-sin(h), cos(h)), right = (cos(h), sin(h)).
    const float ch = std::cos(rad);
    const float sh = std::sin(rad);
    const Vec3 world{
        playerPos.x + local.x * ch - local.y * sh,
        playerPos.y + local.x * sh + local.y * ch,
        playerPos.z + local.z
    };
    return IsPlausibleWorldPos(world) ? world : playerPos;
}

bool ShouldWarpBodyguardStraggler(float distanceMeters, float thresholdMeters) noexcept {
    if (!std::isfinite(distanceMeters) || !std::isfinite(thresholdMeters)) return false;
    if (thresholdMeters <= 0.0f) return false;
    return distanceMeters > thresholdMeters;
}

uint64_t ResolveBodyguardModelKey(
    BodyguardModelPreset preset,
    int slotIndex,
    uint64_t playerModelKey) noexcept {
    const int idx = (slotIndex < 0) ? 0 : slotIndex;
    switch (preset) {
    case BodyguardModelPreset::PartnerClone:
        if (playerModelKey != 0ULL) return playerModelKey;
        return ((idx & 1) == 0) ? kModelJason : kModelLucia;
    case BodyguardModelPreset::TacticalCrew: {
        constexpr size_t n = sizeof(kTacticalModels) / sizeof(kTacticalModels[0]);
        return MurmurModelKey(kTacticalModels[static_cast<size_t>(idx) % n]);
    }
    case BodyguardModelPreset::StreetEnforcer: {
        constexpr size_t n = sizeof(kStreetEnforcerModels) / sizeof(kStreetEnforcerModels[0]);
        return MurmurModelKey(kStreetEnforcerModels[static_cast<size_t>(idx) % n]);
    }
    case BodyguardModelPreset::SecurityGuard: {
        constexpr size_t n = sizeof(kSecurityGuardModels) / sizeof(kSecurityGuardModels[0]);
        return MurmurModelKey(kSecurityGuardModels[static_cast<size_t>(idx) % n]);
    }
    default:
        return MurmurModelKey(kTacticalModels[0]);
    }
}

std::vector<uint32_t> GetBodyguardWeaponHashes(BodyguardWeaponPreset preset) {
    switch (preset) {
    case BodyguardWeaponPreset::Pistol:
        return {kWepSchlammDrx, kWepFairviewKalinga};
    case BodyguardWeaponPreset::SMG:
        return {kWepVomFeuerVf5, kWepAdbPd90};
    case BodyguardWeaponPreset::AssaultRifle:
        return {kWepDuke556, kWepVomFeuerVfg1};
    case BodyguardWeaponPreset::Shotgun:
        return {kWepGoodwinComshot12, kWepKozlovKvga12};
    case BodyguardWeaponPreset::HeavyTactical:
        return {kWepAdbM350, kWepGoodwinLmg6, kWepSchlammDrx};
    default:
        return {kWepDuke556};
    }
}

const char* BodyguardModelPresetName(BodyguardModelPreset preset) noexcept {
    switch (preset) {
    case BodyguardModelPreset::TacticalCrew:   return "Tactical Crew";
    case BodyguardModelPreset::PartnerClone:   return "Partner Clone";
    case BodyguardModelPreset::StreetEnforcer: return "Street Enforcer";
    case BodyguardModelPreset::SecurityGuard:  return "Security Guard";
    default:                                   return "Tactical Crew";
    }
}

const char* BodyguardWeaponPresetName(BodyguardWeaponPreset preset) noexcept {
    switch (preset) {
    case BodyguardWeaponPreset::Pistol:        return "Pistol";
    case BodyguardWeaponPreset::SMG:           return "SMG";
    case BodyguardWeaponPreset::AssaultRifle:  return "Assault Rifle";
    case BodyguardWeaponPreset::Shotgun:       return "Shotgun";
    case BodyguardWeaponPreset::HeavyTactical: return "Heavy Tactical";
    default:                                   return "Assault Rifle";
    }
}

const char* BodyguardCombatModeName(BodyguardCombatMode mode) noexcept {
    switch (mode) {
    case BodyguardCombatMode::DefendOnly: return "Defend Only";
    case BodyguardCombatMode::RaidAndRob: return "Raid & Rob";
    default:                              return "Defend Only";
    }
}

// -----------------------------------------------------------------------------
// StarBodyguards runtime implementation
// -----------------------------------------------------------------------------

bool StarBodyguards::IsBodyguard(const Entity& ent) const noexcept {
    if (!ent.valid()) return false;
    for (const auto& g : guards_) {
        if (g.ped == ent) return true;
    }
    return false;
}

void StarBodyguards::DeletePedSafe(Ped& p) const {
    if (!p.valid()) return;
    if (ENTITY::DOES_ENTITY_EXIST(p)) {
        PED::REMOVE_PED_FROM_GROUP(p);
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(p, FALSE, FALSE);
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(p, TRUE, TRUE);
        Ped ref = p;
        PED::DELETE_PED(reinterpret_cast<Any>(&ref));
        if (ENTITY::DOES_ENTITY_EXIST(p)) {
            ref = p;
            ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
        }
        if (ENTITY::DOES_ENTITY_EXIST(p)) {
            ref = p;
            ENTITY::SET_PED_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&ref));
        }
    }
    p = Ped{};
}

Entity StarBodyguards::EnsurePlayerGroup(const Ped& me) {
    Entity grp = PED::GET_PED_GROUP_INDEX(me);
    if (!grp.valid() || PED::DOES_GROUP_EXIST(grp) == FALSE) {
        if (playerGroup_.valid() && PED::DOES_GROUP_EXIST(playerGroup_) != FALSE) {
            grp = playerGroup_;
        } else {
            grp = PED::CREATE_GROUP(0);
        }
    }
    if (grp.valid() && PED::DOES_GROUP_EXIST(grp) != FALSE) {
        if (PED::IS_PED_GROUP_LEADER(me, grp) == FALSE) {
            PED::SET_PED_AS_GROUP_LEADER(me, grp, TRUE);
        }
        PED::SET_GROUP_FORMATION(grp, 1);
        const float spacing = (cfg_.combatMode == BodyguardCombatMode::RaidAndRob) ? 1.8f : 2.4f;
        PED::SET_GROUP_FORMATION_SPACING(grp, spacing, 0.9f, 1.5f);
        PED::SET_GROUP_SEPARATION_RANGE(grp, 140.0f);
        playerGroup_ = grp;
    }
    return grp;
}

void StarBodyguards::ApplyGodModeToPed(const Ped& guard, bool on) const {
    if (!guard.valid() || !ENTITY::DOES_ENTITY_EXIST(guard)) return;
    ENTITY::SET_ENTITY_INVINCIBLE(guard, on ? TRUE : FALSE);
    ENTITY::SET_ENTITY_CAN_BE_DAMAGED(guard, on ? FALSE : TRUE);
    ENTITY::SET_ENTITY_PROOFS(guard, on ? -1 : 0, on ? TRUE : FALSE);
    PED::SET_PED_CAN_RAGDOLL(guard, on ? FALSE : TRUE);
    PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(guard, on ? FALSE : TRUE);
    if (on) {
        const int targetMax = 1000;
        if (ENTITY::GET_ENTITY_MAX_HEALTH(guard, FALSE) < targetMax) {
            ENTITY::SET_ENTITY_MAX_HEALTH(guard, targetMax);
        }
        ENTITY::SET_ENTITY_HEALTH(guard, targetMax, Entity{}, FALSE, FALSE);
    }
}

void StarBodyguards::ApplyCombatTuningToPed(const Ped& guard) const {
    if (!guard.valid() || !ENTITY::DOES_ENTITY_EXIST(guard)) return;
    const bool raid = (cfg_.combatMode == BodyguardCombatMode::RaidAndRob);
    PED::SET_PED_ACCURACY(guard, raid ? 95 : 85);
    PED::SET_PED_SHOOT_RATE(guard, raid ? 100 : 85);
    PED::SET_PED_COMBAT_ABILITY(guard, 2); // Professional
    PED::SET_PED_COMBAT_MOVEMENT(guard, raid ? 2 : 1); // 2 = WillAdvance, 1 = Defensive
    PED::SET_PED_COMBAT_RANGE(guard, 2); // Far
    // Verified 1.0.2.1 combat attributes (matching StarNativeEngine MMA/combat setup):
    //   7 = AlwaysFight, 16 = CanCharge, 17 = CanChaseTargetOnFoot, 43 = DisableFleeFromCombat.
    PED::SET_PED_COMBAT_ATTRIBUTES(guard, 7, TRUE);
    PED::SET_PED_COMBAT_ATTRIBUTES(guard, 16, TRUE);
    PED::SET_PED_COMBAT_ATTRIBUTES(guard, 17, TRUE);
    PED::SET_PED_COMBAT_ATTRIBUTES(guard, 43, TRUE);
    PED::SET_PED_FLEE_ATTRIBUTES(guard, 0, FALSE);
    PED::SET_PED_TARGET_LOSS_RESPONSE(guard, 1); // Never lose target / keep hunting
    PED::SET_PED_KEEP_TASK(guard, TRUE);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(guard, FALSE);
    WEAPON::SET_ALLOW_ANY_WEAPON_DROP(guard, FALSE);
    WEAPON::SET_PED_INFINITE_AMMO_CLIP(guard, TRUE);
}

bool StarBodyguards::ArmGuardPed(const Ped& guard) const {
    if (!IsPedAliveSafe(guard)) return false;
    const std::vector<uint32_t> hashes = GetBodyguardWeaponHashes(cfg_.weaponPreset);
    bool equipped = false;
    for (uint32_t h : hashes) {
        if (GiveAndMaxWeaponForPed(guard, h, !equipped)) {
            equipped = true;
        }
    }
    return equipped;
}

void StarBodyguards::ConfigureGuardStatsAndGroup(const Ped& me, const Entity& group, GuardEntry& entry) {
    const Ped& g = entry.ped;
    if (!IsPedAliveSafe(g)) return;

    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(g, TRUE, TRUE);

    const Hash playerRel = PED::GET_PED_RELATIONSHIP_GROUP_HASH(me);
    if (playerRel != 0) {
        PED::SET_PED_RELATIONSHIP_GROUP_HASH(g, playerRel);
        PED::SET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH(g, playerRel);
        PED::SET_RELATIONSHIP_BETWEEN_GROUPS(0, playerRel, playerRel); // 0 = Companion
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP(g, FALSE, playerRel);
    }

    if (group.valid() && PED::DOES_GROUP_EXIST(group) != FALSE) {
        PED::_SET_PED_DESIRES_GROUP(g, TRUE);
        if (PED::IS_PED_GROUP_MEMBER(g, group, FALSE) == FALSE) {
            PED::SET_PED_AS_GROUP_MEMBER(g, group);
        }
        PED::SET_PED_CAN_TELEPORT_TO_GROUP_LEADER(g, group, TRUE);
    }

    ApplyGodModeToPed(g, cfg_.bodyguardGodMode);
    ApplyCombatTuningToPed(g);
}

void StarBodyguards::PruneDeadGuards() {
    for (size_t i = 0; i < guards_.size();) {
        Ped& g = guards_[i].ped;
        if (!g.valid() || !ENTITY::DOES_ENTITY_EXIST(g)) {
            guards_.erase(guards_.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }
        if (ENTITY::IS_ENTITY_DEAD(g) != FALSE || ENTITY::GET_ENTITY_HEALTH(g) <= 0) {
            PED::REMOVE_PED_FROM_GROUP(g);
            Ped ref = g;
            ENTITY::SET_PED_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&ref));
            guards_.erase(guards_.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

bool StarBodyguards::SpawnBodyguard(const Ped& me, std::string* statusOut) {
    PruneDeadGuards();
    if (!IsPedAliveSafe(me)) {
        if (statusOut) *statusOut = "Bodyguards: player ped unavailable";
        return false;
    }
    if (static_cast<int>(guards_.size()) >= kMaxBodyguards) {
        if (statusOut) *statusOut = "Bodyguard squad full (max 7)";
        return false;
    }

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const float heading = ENTITY::GET_ENTITY_HEADING(me);
    const int slotIdx = static_cast<int>(guards_.size());
    const int nextCount = slotIdx + 1;
    const Vec3 spawnPos = ComputeBodyguardWorldSpawnPos(mePos, heading, slotIdx, nextCount, 2.6f);

    const uint64_t playerModelKey = GetEntityModelKey64(me);
    uint64_t modelKey = ResolveBodyguardModelKey(cfg_.modelPreset, static_cast<int>(spawnCursor_), playerModelKey);
    ++spawnCursor_;

    Ped newPed{};
    if (!spawnPed(modelKey, ToV3(spawnPos), heading, &newPed) ||
        !newPed.valid() || !ENTITY::DOES_ENTITY_EXIST(newPed)) {
        // Fallback to live player model key (guaranteed resident in memory).
        if (playerModelKey != 0ULL && playerModelKey != modelKey) {
            modelKey = playerModelKey;
            if (!spawnPed(modelKey, ToV3(spawnPos), heading, &newPed) ||
                !newPed.valid() || !ENTITY::DOES_ENTITY_EXIST(newPed)) {
                if (statusOut) *statusOut = "Bodyguard spawn failed (game refused ped spawn)";
                return false;
            }
        } else {
            if (statusOut) *statusOut = "Bodyguard spawn failed (game refused ped spawn)";
            return false;
        }
    }

    const Entity group = EnsurePlayerGroup(me);
    GuardEntry entry{};
    entry.ped = newPed;
    entry.modelKey = modelKey;
    ConfigureGuardStatsAndGroup(me, group, entry);
    (void)ArmGuardPed(newPed);

    // If the player is already inside a vehicle, seat the new bodyguard right away if a seat is free.
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) != FALSE) {
        const Vehicle myVeh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        if (myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh)) {
            const int maxPass = std::clamp(VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(myVeh), 0, 15);
            for (int seat = 0; seat < maxPass; ++seat) {
                if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, seat) != FALSE) {
                    PED::SET_PED_INTO_VEHICLE(newPed, myVeh, seat);
                    entry.assignedSeat = seat;
                    break;
                }
            }
        }
    } else {
        const Vec3 formOff = ComputeBodyguardFormationOffset(slotIdx, nextCount, 2.4f);
        TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(
            newPed, me, ToV3(formOff), 2.0f, -1, 1.5f, TRUE, FALSE, FALSE, FALSE, FALSE);
    }

    guards_.push_back(entry);

    if (statusOut) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "Spawned %s (%d/%d)",
                      BodyguardModelPresetName(cfg_.modelPreset),
                      static_cast<int>(guards_.size()), kMaxBodyguards);
        *statusOut = buf;
    }
    return true;
}

bool StarBodyguards::SpawnBodyguard(std::string* statusOut) {
    return SpawnBodyguard(PLAYER::PLAYER_PED_ID(), statusOut);
}

int StarBodyguards::SpawnSquad(const Ped& me, int count, std::string* statusOut) {
    PruneDeadGuards();
    const int target = std::clamp(count, 1, kMaxBodyguards);
    int spawned = 0;
    for (int i = 0; i < target && static_cast<int>(guards_.size()) < kMaxBodyguards; ++i) {
        if (SpawnBodyguard(me, nullptr)) {
            ++spawned;
        }
    }
    if (statusOut) {
        char buf[96]{};
        if (spawned > 0) {
            std::snprintf(buf, sizeof(buf), "Squad ready: +%d (%d/%d active)",
                          spawned, static_cast<int>(guards_.size()), kMaxBodyguards);
        } else {
            std::snprintf(buf, sizeof(buf), "Squad already full (%d/%d)",
                          static_cast<int>(guards_.size()), kMaxBodyguards);
        }
        *statusOut = buf;
    }
    return spawned;
}

int StarBodyguards::SpawnSquad(int count, std::string* statusOut) {
    return SpawnSquad(PLAYER::PLAYER_PED_ID(), count, statusOut);
}

void StarBodyguards::DismissAll(std::string* statusOut) {
    const int prevCount = static_cast<int>(guards_.size());
    for (auto& g : guards_) {
        DeletePedSafe(g.ped);
    }
    guards_.clear();
    aiTickTimer_ = 0.0f;

    if (statusOut) {
        if (prevCount > 0) {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "Dismissed %d bodyguard%s", prevCount, prevCount == 1 ? "" : "s");
            *statusOut = buf;
        } else {
            *statusOut = "No active bodyguards to dismiss";
        }
    }
}

int StarBodyguards::HealAndRearmAll(std::string* statusOut) {
    PruneDeadGuards();
    int updated = 0;
    for (auto& g : guards_) {
        if (!IsPedAliveSafe(g.ped)) continue;
        const int maxHp = std::max(200, ENTITY::GET_ENTITY_MAX_HEALTH(g.ped, FALSE));
        ENTITY::SET_ENTITY_HEALTH(g.ped, maxHp, Entity{}, FALSE, FALSE);
        PED::CLEAR_PED_BLOOD_DAMAGE(g.ped);
        ApplyGodModeToPed(g.ped, cfg_.bodyguardGodMode);
        ApplyCombatTuningToPed(g.ped);
        (void)ArmGuardPed(g.ped);
        ++updated;
    }
    if (statusOut) {
        if (updated > 0) {
            char buf[80]{};
            std::snprintf(buf, sizeof(buf), "Healed & rearmed %d bodyguard%s (%s)",
                          updated, updated == 1 ? "" : "s", BodyguardWeaponPresetName(cfg_.weaponPreset));
            *statusOut = buf;
        } else {
            *statusOut = "No active bodyguards";
        }
    }
    return updated;
}

int StarBodyguards::TeleportAllToPlayer(const Ped& me, std::string* statusOut) {
    PruneDeadGuards();
    if (!IsPedAliveSafe(me)) {
        if (statusOut) *statusOut = "Teleport squad failed: player unavailable";
        return 0;
    }
    if (guards_.empty()) {
        if (statusOut) *statusOut = "No active bodyguards";
        return 0;
    }

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const float heading = ENTITY::GET_ENTITY_HEADING(me);
    const bool inVeh = (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) != FALSE);
    const Vehicle myVeh = inVeh ? PED::GET_VEHICLE_PED_IS_USING(me, FALSE) : Vehicle{};
    const int maxPass = (myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh))
                            ? std::clamp(VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(myVeh), 0, 15)
                            : 0;

    int moved = 0;
    const int total = static_cast<int>(guards_.size());
    for (int i = 0; i < total; ++i) {
        GuardEntry& g = guards_[static_cast<size_t>(i)];
        if (!IsPedAliveSafe(g.ped)) continue;

        bool seated = false;
        if (myVeh.valid() && maxPass > 0) {
            if (PED::IS_PED_IN_VEHICLE(g.ped, myVeh, FALSE, FALSE, FALSE) != FALSE) {
                seated = true;
            } else {
                for (int seat = 0; seat < maxPass; ++seat) {
                    if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, seat) != FALSE) {
                        TASK::CLEAR_PED_TASKS_IMMEDIATELY(g.ped, FALSE, FALSE);
                        PED::SET_PED_INTO_VEHICLE(g.ped, myVeh, seat);
                        g.assignedSeat = seat;
                        seated = true;
                        break;
                    }
                }
            }
        }

        if (!seated) {
            if (PED::IS_PED_IN_ANY_VEHICLE(g.ped, FALSE, FALSE, FALSE) != FALSE) {
                PED::_WARP_PED_OUT_OF_VEHICLE(g.ped);
            }
            const Vec3 dst = ComputeBodyguardWorldSpawnPos(mePos, heading, i, total, 2.4f);
            TASK::CLEAR_PED_TASKS_IMMEDIATELY(g.ped, FALSE, FALSE);
            ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g.ped, ToV3(dst), FALSE, FALSE, FALSE, 0.0f);
            ENTITY::SET_ENTITY_HEADING(g.ped, heading);
            g.assignedSeat = -2;
            const Vec3 formOff = ComputeBodyguardFormationOffset(i, total, 2.4f);
            TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(
                g.ped, me, ToV3(formOff), 2.0f, -1, 1.5f, TRUE, FALSE, FALSE, FALSE, FALSE);
        }
        g.lastCombatTarget = Ped{};
        g.orderCooldown = 0.0f;
        ++moved;
    }

    if (statusOut) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Regrouped %d bodyguard%s to player", moved, moved == 1 ? "" : "s");
        *statusOut = buf;
    }
    return moved;
}

int StarBodyguards::TeleportAllToPlayer(std::string* statusOut) {
    return TeleportAllToPlayer(PLAYER::PLAYER_PED_ID(), statusOut);
}

void StarBodyguards::SetGodMode(bool on) {
    cfg_.bodyguardGodMode = on;
    for (const auto& g : guards_) {
        ApplyGodModeToPed(g.ped, on);
    }
}

void StarBodyguards::SetModelPreset(BodyguardModelPreset preset) {
    const int idx = std::clamp(static_cast<int>(preset), 0, static_cast<int>(BodyguardModelPreset::Count) - 1);
    cfg_.modelPreset = static_cast<BodyguardModelPreset>(idx);
}

void StarBodyguards::StepModelPreset(int delta) {
    const int count = static_cast<int>(BodyguardModelPreset::Count);
    int idx = (static_cast<int>(cfg_.modelPreset) + delta) % count;
    if (idx < 0) idx += count;
    cfg_.modelPreset = static_cast<BodyguardModelPreset>(idx);
}

void StarBodyguards::SetWeaponPreset(BodyguardWeaponPreset preset) {
    const int idx = std::clamp(static_cast<int>(preset), 0, static_cast<int>(BodyguardWeaponPreset::Count) - 1);
    cfg_.weaponPreset = static_cast<BodyguardWeaponPreset>(idx);
    for (const auto& g : guards_) {
        (void)ArmGuardPed(g.ped);
    }
}

void StarBodyguards::StepWeaponPreset(int delta) {
    const int count = static_cast<int>(BodyguardWeaponPreset::Count);
    int idx = (static_cast<int>(cfg_.weaponPreset) + delta) % count;
    if (idx < 0) idx += count;
    SetWeaponPreset(static_cast<BodyguardWeaponPreset>(idx));
}

void StarBodyguards::SetCombatMode(BodyguardCombatMode mode) {
    const int idx = std::clamp(static_cast<int>(mode), 0, static_cast<int>(BodyguardCombatMode::Count) - 1);
    cfg_.combatMode = static_cast<BodyguardCombatMode>(idx);
    for (auto& g : guards_) {
        ApplyCombatTuningToPed(g.ped);
        g.lastCombatTarget = Ped{};
        g.orderCooldown = 0.0f;
    }
}

void StarBodyguards::StepCombatMode(int delta) {
    const int count = static_cast<int>(BodyguardCombatMode::Count);
    int idx = (static_cast<int>(cfg_.combatMode) + delta) % count;
    if (idx < 0) idx += count;
    SetCombatMode(static_cast<BodyguardCombatMode>(idx));
}

Ped StarBodyguards::PickThreatTarget(
    const Ped& me,
    const Ped& secondaryPlayer,
    bool raidMode,
    bool playerAimingOrShooting,
    const Vec3& mePos) const {
    const int playerIdx = PLAYER::GET_PLAYER_INDEX();

    // 1. In Raid & Rob mode, immediately focus whoever the player is free-aiming at!
    if (raidMode && playerAimingOrShooting) {
        alignas(16) uint64_t aimRaw[2] = {};
        if (PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(playerIdx, reinterpret_cast<Any>(aimRaw)) != FALSE ||
            PLAYER::GET_PLAYER_TARGET_ENTITY(playerIdx, reinterpret_cast<Any>(aimRaw)) != FALSE) {
            Entity aimEnt{aimRaw[0], aimRaw[1]};
            if (aimEnt.valid() && aimEnt != me && aimEnt != secondaryPlayer && !IsBodyguard(aimEnt) &&
                ENTITY::DOES_ENTITY_EXIST(aimEnt) && ENTITY::IS_ENTITY_A_PED(aimEnt) != FALSE &&
                PED::IS_PED_A_PLAYER(aimEnt) == FALSE && IsPedAliveSafe(aimEnt)) {
                return aimEnt;
            }
        }
    }

    // 2. Scan nearby peds around the player for active attackers (DefendOnly) or armed/hostile guards (RaidAndRob).
    Ped bestTarget{};
    float bestScore = 1e6f;
    const float maxScanDist = raidMode ? (playerAimingOrShooting ? 50.0f : 32.0f) : 42.0f;

    (void)ScanManagedNearbyPeds(me, [&](const Entity& e) -> bool {
        if (!e.valid() || e == me || e == secondaryPlayer || IsBodyguard(e)) return true;
        if (!ENTITY::DOES_ENTITY_EXIST(e) || ENTITY::IS_ENTITY_A_PED(e) == FALSE) return true;
        if (PED::IS_PED_A_PLAYER(e) != FALSE || PED::IS_PED_HUMAN(e) == FALSE) return true;
        if (!IsPedAliveSafe(e)) return true;

        const Vec3 pPos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
        const float dist = Distance(mePos, pPos);
        if (!(dist > 0.1f && dist <= maxScanDist)) return true;

        const Entity curTgt = PED::GET_CURRENT_TARGET_FOR_PED(e);
        const Entity meleeTgt = PED::GET_MELEE_TARGET_FOR_PED(e);
        const bool attackingUs =
            (PED::IS_PED_IN_COMBAT(e, me) != FALSE) ||
            (curTgt.valid() && (curTgt == me || IsBodyguard(curTgt))) ||
            (meleeTgt.valid() && (meleeTgt == me || IsBodyguard(meleeTgt)));

        if (attackingUs) {
            const float score = dist - 40.0f; // Highest priority: actively fighting us
            if (score < bestScore) {
                bestScore = score;
                bestTarget = e;
            }
            return true;
        }

        if (!raidMode) return true;

        // Raid & Rob mode: proactively engage armed security/law/hostiles or anyone responding to threat.
        const bool armed = (WEAPON::IS_PED_ARMED(e, 7) != FALSE);
        const bool responding = (PED::IS_PED_RESPONDING_TO_THREAT(e) != FALSE) ||
                                (PED::IS_PED_SHOOTING(e) != FALSE);
        const Hash rel = PED::GET_RELATIONSHIP_BETWEEN_PEDS(e, me);
        const bool hostileRel = (rel == 4U || rel == 5U); // 4 = Dislike, 5 = Hate

        if (armed || responding || hostileRel) {
            const float score = dist - (hostileRel ? 20.0f : 0.0f) - (armed ? 10.0f : 0.0f);
            if (score < bestScore) {
                bestScore = score;
                bestTarget = e;
            }
        }
        return true;
    });

    return bestTarget;
}

void StarBodyguards::HandleVehicleSync(const Ped& me, const Vehicle& myVeh, const Vec3& mePos) {
    const bool playerInVeh = myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh);
    if (playerInVeh) {
        const int maxPass = std::clamp(VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(myVeh), 0, 15);
        const float vehSpeed = ENTITY::GET_ENTITY_SPEED(myVeh);
        if (maxPass <= 0) return;

        for (auto& g : guards_) {
            if (!IsPedAliveSafe(g.ped)) continue;
            if (PED::IS_PED_IN_VEHICLE(g.ped, myVeh, FALSE, FALSE, FALSE) != FALSE) continue;

            // Find an open passenger seat (0..maxPass-1; -1 is driver).
            int freeSeat = -2;
            if (g.assignedSeat >= 0 && g.assignedSeat < maxPass &&
                VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, g.assignedSeat) != FALSE) {
                freeSeat = g.assignedSeat;
            } else {
                for (int s = 0; s < maxPass; ++s) {
                    if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, s) != FALSE) {
                        freeSeat = s;
                        break;
                    }
                }
            }
            if (freeSeat < 0) continue;

            const Vec3 gPos = FromV3(ENTITY::GET_ENTITY_COORDS(g.ped, TRUE));
            const float dist = Distance(mePos, gPos);
            g.assignedSeat = freeSeat;

            if (dist >= 18.0f || vehSpeed >= 6.0f) {
                PED::SET_PED_INTO_VEHICLE(g.ped, myVeh, freeSeat);
            } else if (PED::IS_PED_GETTING_INTO_A_VEHICLE(g.ped) == FALSE && g.orderCooldown <= 0.0f) {
                TASK::TASK_ENTER_VEHICLE(g.ped, myVeh, 10000, freeSeat, 2.0f, 1);
                g.orderCooldown = 1.5f;
            }
        }
    } else {
        // Player exited vehicle: make any seated bodyguards disembark and reform on foot.
        for (auto& g : guards_) {
            if (!IsPedAliveSafe(g.ped)) continue;
            if (PED::IS_PED_IN_ANY_VEHICLE(g.ped, FALSE, FALSE, FALSE) != FALSE && g.orderCooldown <= 0.0f) {
                TASK::TASK_LEAVE_ANY_VEHICLE(g.ped, 0, 0);
                g.assignedSeat = -2;
                g.orderCooldown = 1.25f;
            }
        }
    }
    (void)me;
}

void StarBodyguards::Tick(const Ped& me, const Vehicle& myVeh, float dt) {
    // Zero native overhead when no bodyguards are spawned.
    if (guards_.empty()) return;

    if (!std::isfinite(dt) || dt < 0.0f) dt = 0.0f;
    for (auto& g : guards_) {
        if (g.orderCooldown > 0.0f) g.orderCooldown = std::max(0.0f, g.orderCooldown - dt);
    }

    aiTickTimer_ -= dt;
    if (aiTickTimer_ > 0.0f) return;
    aiTickTimer_ = 0.25f; // 4 Hz squad AI & formation maintenance

    PruneDeadGuards();
    if (guards_.empty() || !IsPedAliveSafe(me)) return;

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    if (!IsPlausibleWorldPos(mePos)) return;
    const float meHeading = ENTITY::GET_ENTITY_HEADING(me);

    const Entity group = EnsurePlayerGroup(me);
    const Hash playerRel = PED::GET_PED_RELATIONSHIP_GROUP_HASH(me);
    const Ped secondaryPlayer = PLAYER::VI_GET_SECONDARY_PLAYER_PED();
    const bool raidMode = (cfg_.combatMode == BodyguardCombatMode::RaidAndRob);
    const int playerIdx = PLAYER::GET_PLAYER_INDEX();
    const bool playerAimingOrShooting =
        (PED::IS_PED_SHOOTING(me) != FALSE) ||
        (PLAYER::IS_PLAYER_FREE_AIMING(playerIdx) != FALSE);

    // 1. Keep group membership, god mode, and relationship intact; auto-warp stragglers > 55m away.
    const int total = static_cast<int>(guards_.size());
    for (int i = 0; i < total; ++i) {
        GuardEntry& g = guards_[static_cast<size_t>(i)];
        if (!IsPedAliveSafe(g.ped)) continue;

        if (group.valid() && PED::DOES_GROUP_EXIST(group) != FALSE &&
            PED::IS_PED_GROUP_MEMBER(g.ped, group, FALSE) == FALSE) {
            PED::SET_PED_AS_GROUP_MEMBER(g.ped, group);
        }
        if (playerRel != 0 && PED::GET_PED_RELATIONSHIP_GROUP_HASH(g.ped) != playerRel) {
            PED::SET_PED_RELATIONSHIP_GROUP_HASH(g.ped, playerRel);
            ENTITY::SET_ENTITY_CAN_BE_DAMAGED_BY_RELATIONSHIP_GROUP(g.ped, FALSE, playerRel);
        }
        if (cfg_.bodyguardGodMode) {
            const int hp = ENTITY::GET_ENTITY_HEALTH(g.ped);
            const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(g.ped, FALSE);
            if (maxHp > 0 && hp < maxHp) {
                ENTITY::SET_ENTITY_HEALTH(g.ped, maxHp, Entity{}, FALSE, FALSE);
            }
        }

        const Vec3 gPos = FromV3(ENTITY::GET_ENTITY_COORDS(g.ped, TRUE));
        const float dist = Distance(mePos, gPos);
        if (ShouldWarpBodyguardStraggler(dist, kStragglerWarpDistM)) {
            bool warpedToSeat = false;
            if (myVeh.valid() && ENTITY::DOES_ENTITY_EXIST(myVeh)) {
                const int maxPass = std::clamp(VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(myVeh), 0, 15);
                for (int s = 0; s < maxPass; ++s) {
                    if (VEHICLE::IS_VEHICLE_SEAT_FREE(myVeh, s) != FALSE) {
                        PED::SET_PED_INTO_VEHICLE(g.ped, myVeh, s);
                        g.assignedSeat = s;
                        warpedToSeat = true;
                        break;
                    }
                }
            }
            if (!warpedToSeat) {
                if (PED::IS_PED_IN_ANY_VEHICLE(g.ped, FALSE, FALSE, FALSE) != FALSE) {
                    PED::_WARP_PED_OUT_OF_VEHICLE(g.ped);
                }
                const Vec3 dst = ComputeBodyguardWorldSpawnPos(mePos, meHeading, i, total, 2.6f);
                TASK::CLEAR_PED_TASKS_IMMEDIATELY(g.ped, FALSE, FALSE);
                ENTITY::SET_ENTITY_COORDS_NO_OFFSET(g.ped, ToV3(dst), FALSE, FALSE, FALSE, 0.0f);
                g.lastCombatTarget = Ped{};
                g.orderCooldown = 0.0f;
            }
        }
    }

    // 2. Vehicle boarding / exiting synchronization.
    HandleVehicleSync(me, myVeh, mePos);

    // 3. Threat acquisition & formation follow on foot.
    const Ped threat = PickThreatTarget(me, secondaryPlayer, raidMode, playerAimingOrShooting, mePos);
    const float followRadius = raidMode ? 2.0f : 2.6f;

    for (int i = 0; i < total; ++i) {
        GuardEntry& g = guards_[static_cast<size_t>(i)];
        if (!IsPedAliveSafe(g.ped)) continue;

        const bool guardInMyVeh = myVeh.valid() &&
                                  (PED::IS_PED_IN_VEHICLE(g.ped, myVeh, FALSE, FALSE, FALSE) != FALSE);

        if (threat.valid()) {
            // Engage threat (if already fighting a different live threat, stay on it unless Raid & Rob focus).
            const bool curAlive = g.lastCombatTarget.valid() && IsPedAliveSafe(g.lastCombatTarget);
            const bool switchTarget = !curAlive || (raidMode && playerAimingOrShooting && g.lastCombatTarget != threat);
            if (switchTarget && g.orderCooldown <= 0.0f) {
                PED::REGISTER_TARGET(g.ped, threat, TRUE);
                if (guardInMyVeh) {
                    TASK::TASK_VEHICLE_SHOOT_AT_PED(g.ped, threat, 1.0f);
                } else {
                    TASK::TASK_COMBAT_PED(g.ped, threat, 0U, 0, 0, 0);
                }
                g.lastCombatTarget = threat;
                g.orderCooldown = 0.75f;
            }
        } else {
            // No active threat: clear dead combat target and hold protective formation near the player.
            if (g.lastCombatTarget.valid() && !IsPedAliveSafe(g.lastCombatTarget)) {
                g.lastCombatTarget = Ped{};
            }
            if (!guardInMyVeh && !myVeh.valid() && g.orderCooldown <= 0.0f &&
                PED::IS_PED_IN_COMBAT(g.ped, Entity{}) == FALSE) {
                const Vec3 gPos = FromV3(ENTITY::GET_ENTITY_COORDS(g.ped, TRUE));
                const float dist = Distance(mePos, gPos);
                if (dist > 6.5f) {
                    const Vec3 formOff = ComputeBodyguardFormationOffset(i, total, followRadius);
                    const float moveSpeed = (dist > 14.0f) ? 3.0f : 2.0f;
                    TASK::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(
                        g.ped, me, ToV3(formOff), moveSpeed, -1, 1.5f, TRUE, FALSE, FALSE, FALSE, FALSE);
                    g.orderCooldown = 1.5f;
                }
            }
        }
    }
}

} // namespace gta6
