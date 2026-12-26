#pragma once

#include "Math.hpp"

#include <main.h>
#include <cstdint>
#include <string>
#include <vector>

namespace gta6 {

enum class BodyguardModelPreset : int {
    TacticalCrew = 0,
    PartnerClone = 1,
    StreetEnforcer = 2,
    SecurityGuard = 3,
    Count = 4
};

enum class BodyguardWeaponPreset : int {
    Pistol = 0,
    SMG = 1,
    AssaultRifle = 2,
    Shotgun = 3,
    HeavyTactical = 4,
    Count = 5
};

enum class BodyguardCombatMode : int {
    DefendOnly = 0,
    RaidAndRob = 1,
    Count = 2
};

// Pure offline-testable squad formation & preset helpers (no game natives required).
// Returns a local-space (right, forward, up) offset in meters around the player.
Vec3 ComputeBodyguardFormationOffset(int index, int count, float radius = 2.6f) noexcept;

// Transforms ComputeBodyguardFormationOffset into world space using RAGE heading degrees
// (0 deg = +Y north, 90 deg = -X west, matching StarNativeEngine vehicle spawn math).
Vec3 ComputeBodyguardWorldSpawnPos(const Vec3& playerPos, float headingDeg, int index, int count,
                                   float radius = 2.6f) noexcept;

// Returns true when a bodyguard has fallen far enough behind to warrant an auto-warp.
bool ShouldWarpBodyguardStraggler(float distanceMeters, float thresholdMeters = 55.0f) noexcept;

// Resolves a verified GTA VI 1.0.2.1 64-bit ped model key for the selected preset & squad slot.
// For PartnerClone, prefers the live playerModelKey when non-zero, falling back to verified
// player_story000_00 / player_story001_00 keys.
uint64_t ResolveBodyguardModelKey(BodyguardModelPreset preset, int slotIndex,
                                  uint64_t playerModelKey = 0) noexcept;

// Returns verified GTA VI 1.0.2.1 weapon hashes (from data/weapons.txt) for a loadout preset.
std::vector<uint32_t> GetBodyguardWeaponHashes(BodyguardWeaponPreset preset);

const char* BodyguardModelPresetName(BodyguardModelPreset preset) noexcept;
const char* BodyguardWeaponPresetName(BodyguardWeaponPreset preset) noexcept;
const char* BodyguardCombatModeName(BodyguardCombatMode mode) noexcept;

struct BodyguardConfig {
    BodyguardModelPreset modelPreset = BodyguardModelPreset::TacticalCrew;
    BodyguardWeaponPreset weaponPreset = BodyguardWeaponPreset::AssaultRifle;
    BodyguardCombatMode combatMode = BodyguardCombatMode::DefendOnly;
    bool bodyguardGodMode = true;
};

class StarBodyguards {
public:
    static constexpr int kMaxBodyguards = 7;
    static constexpr float kStragglerWarpDistM = 55.0f;

    StarBodyguards() = default;
    ~StarBodyguards() = default;

    // Lifecycle tick driven from StarNativeEngine::Tick on the ViceHook script fiber.
    // Performs zero native calls when no bodyguards are active.
    void Tick(const Ped& me, const Vehicle& myVeh, float dt);

    // Squad spawning & management.
    bool SpawnBodyguard(const Ped& me, std::string* statusOut = nullptr);
    bool SpawnBodyguard(std::string* statusOut = nullptr);
    int SpawnSquad(const Ped& me, int count, std::string* statusOut = nullptr);
    int SpawnSquad(int count, std::string* statusOut = nullptr);
    void DismissAll(std::string* statusOut = nullptr);
    int HealAndRearmAll(std::string* statusOut = nullptr);
    int TeleportAllToPlayer(const Ped& me, std::string* statusOut = nullptr);
    int TeleportAllToPlayer(std::string* statusOut = nullptr);

    // Configuration toggles & steppers (apply immediately to live bodyguards).
    void SetGodMode(bool on);
    void SetModelPreset(BodyguardModelPreset preset);
    void StepModelPreset(int delta);
    void SetWeaponPreset(BodyguardWeaponPreset preset);
    void StepWeaponPreset(int delta);
    void SetCombatMode(BodyguardCombatMode mode);
    void StepCombatMode(int delta);

    // Inspection helpers.
    int ActiveCount() const noexcept { return static_cast<int>(guards_.size()); }
    bool IsBodyguard(const Entity& ent) const noexcept;
    const BodyguardConfig& Config() const noexcept { return cfg_; }
    BodyguardConfig& Config() noexcept { return cfg_; }

private:
    struct GuardEntry {
        Ped ped{};
        uint64_t modelKey = 0;
        Ped lastCombatTarget{};
        int assignedSeat = -2;
        float orderCooldown = 0.0f;
    };

    Entity EnsurePlayerGroup(const Ped& me);
    void ConfigureGuardStatsAndGroup(const Ped& me, const Entity& group, GuardEntry& entry);
    void ApplyGodModeToPed(const Ped& guard, bool on) const;
    void ApplyCombatTuningToPed(const Ped& guard) const;
    bool ArmGuardPed(const Ped& guard) const;
    void PruneDeadGuards();
    Ped PickThreatTarget(const Ped& me, const Ped& secondaryPlayer, bool raidMode,
                         bool playerAimingOrShooting, const Vec3& mePos) const;
    void HandleVehicleSync(const Ped& me, const Vehicle& myVeh, const Vec3& mePos);
    void DeletePedSafe(Ped& p) const;

    BodyguardConfig cfg_{};
    std::vector<GuardEntry> guards_;
    Entity playerGroup_{};
    uint32_t spawnCursor_ = 0;
    float aiTickTimer_ = 0.0f;
};

} // namespace gta6
