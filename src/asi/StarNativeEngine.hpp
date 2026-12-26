#pragma once

#include "Math.hpp"
#include "StarCatalog.hpp"
#include "StarData.hpp"

#include <main.h>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gta6 {

enum class ImpactGunMode : int {
    Off = 0,
    Explosive = 1,
    Incendiary = 2,
    TeleportGun = 3,
    DeleteGun = 4,
    ForceGun = 5,
    Count = 6
};

enum class SilentAimMode : int {
    Off = 0,
    Bullet = 1,
    DirectHit = 2,
    Count = 3
};

enum class SilentAimPart : int {
    Head = 0,
    Chest = 1,
    Arms = 2,
    Legs = 3,
    Count = 4
};

enum class SilentAimFilter : int {
    AllNpcs = 0,
    HostileOnly = 1,
    Count = 2
};

enum class MmaScope : int {
    Everywhere = 0,
    FightClubOnly = 1,
    Count = 2
};

enum class MmaStyle : int {
    Bjj = 0,
    LuciaMma = 1,
    Counter = 2,
    Count = 3
};

enum class MmaAiAggression : int {
    Off = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    Count = 4
};

enum class MmaDifficulty : int {
    Normal = 0,
    Hard = 1,
    Champ = 2,
    Count = 3
};

enum class ProfileTarget : int {
    Both = 0,
    Jason = 1,
    Lucia = 2,
    Count = 3
};

enum class CriminalProfilePreset : int {
    Professional = 0,
    Hardened = 1,
    Violent = 2,
    Psycho = 3,
    Irredeemable = 4,
    Count = 5
};

struct StarWeatherOption {
    const char* id;
    const char* label;
};

enum class NoticeKind { Action, Enabled, Disabled, Warning };

struct StarAsiState {
    // Player
    bool godMode = false;
    bool noClip = false;
    float noClipSpeedMps = 18.0f;
    bool noRagdoll = false;
    bool infStamina = false;
    bool unlimitedFocus = false;
    bool neverWanted = false;
    bool invisible = false;
    float runSpeedMult = 1.0f;
    int wantedLevel = 0;

    // Fight Club MMA Combat
    bool mmaEnabled = false;
    MmaScope mmaScope = MmaScope::Everywhere;
    MmaStyle mmaStyle = MmaStyle::Bjj;
    MmaDifficulty mmaDifficulty = MmaDifficulty::Hard;
    MmaAiAggression mmaAiGrapple = MmaAiAggression::Medium;
    bool mmaTakedowns = true;
    bool mmaGroundPound = true;
    bool mmaChokeHolds = true;
    bool mmaAntiStuck = true;
    bool mmaInFight = false;
    bool mmaOppGrounded = false;
    bool mmaChoking = false;
    float mmaChokeProgress = 0.0f;

    // Character Stats & Criminal Profile (Jason & Lucia)
    ProfileTarget charTarget = ProfileTarget::Both;
    CriminalProfilePreset crimPreset = CriminalProfilePreset::Professional;
    float targetCrimScore = 50.0f;
    bool autoCrimProfile = false;
    bool autoMaxStats = false;
    bool liveCharDataValid = false;
    float jasonCrimScore = 0.0f;
    float luciaCrimScore = 0.0f;
    int jasonCrimRank = 7;
    int luciaCrimRank = 7;
    int statHealth = 100;
    int statStamina = 100;
    int statEndurance = 100;
    int statFocus = 100;
    int statStrength = 50;
    int statMuscle = 100;
    int statGrit = 50;
    int statWeight = 40;

    // Camera
    bool fovEnabled = false;
    float targetFovDegrees = 90.0f;

    // Vehicle
    bool vehSpawnInside = true;
    bool vehDespawnPrev = true;
    bool vehIndestructible = false;
    bool vehAutoRepair = false;
    bool vehSeatbelt = false;
    float vehPowerMult = 1.0f;

    // Weapons & Silent Aim
    bool infAmmoClip = false;
    ImpactGunMode impactMode = ImpactGunMode::Off;
    SilentAimMode silentAimMode = SilentAimMode::Off;
    SilentAimPart silentAimPart = SilentAimPart::Head;
    SilentAimFilter silentAimFilter = SilentAimFilter::AllNpcs;
    float silentAimFovDeg = 12.0f;
    float silentAimMaxDist = 120.0f;
    int silentAimDamage = 100;
    bool silentAimLos = true;
    bool silentAimShowFov = true;
    bool silentAimShowLock = true;
    bool silentAimArmed = false;
    bool silentAimLocked = false;
    float silentAimFovRadiusY = 0.12f;
    float silentAimLockSx = 0.5f;
    float silentAimLockSy = 0.5f;
    float silentAimLockDist = 0.0f;

    // World
    bool pauseClock = false;
    int clockHour = 12;
    int weatherIdx = -1; // -1 = dynamic cycle
    float timeScale = 1.0f;

    // Telemetry
    bool waypointActive = false;
    bool canUndoTeleport = false;
    bool inVehicle = false;
    Vec3 playerPos{};
    std::string statusBanner;
    NoticeKind noticeKind = NoticeKind::Action;
    float noticeDuration = 0.0f;
    uint32_t noticeId = 0;
    uint32_t telemetryId = 0;
    float statusTimer = 0.0f;
};

class StarNativeEngine {
public:
    StarNativeEngine() = default;
    ~StarNativeEngine() { RestoreMemoryPatchesOnly(); }

    void Tick(float dtSeconds, bool menuOpen);
    void RestoreAll();
    void RestoreMemoryPatchesOnly() noexcept { RestoreInProcessFovPatch(); }

    // Player actions
    void SetGodMode(bool on);
    void SetNoClip(bool on);
    void AdjustNoClipSpeed(float delta);
    void SetNoRagdoll(bool on);
    void SetInfStamina(bool on);
    void SetUnlimitedFocus(bool on);
    void SetNeverWanted(bool on);
    void SetInvisible(bool on);
    void AdjustRunSpeed(float delta);
    void ClearWantedNow();
    void SetWantedStars(int stars);
    void HealAndCleanNow();

    // Fight Club MMA actions
    void SetMmaEnabled(bool on);
    void StepMmaScope(int delta);
    void StepMmaStyle(int delta);
    void StepMmaDifficulty(int delta);
    void StepMmaAiGrapple(int delta);
    void SetMmaTakedowns(bool on);
    void SetMmaGroundPound(bool on);
    void SetMmaChokeHolds(bool on);
    void SetMmaAntiStuck(bool on);

    // Character Stats & Criminal Profile actions
    void RefreshCharacterTelemetry();
    void StepCharTarget(int delta);
    void StepCriminalProfilePreset(int delta);
    void ApplyCriminalProfilePresetNow();
    void AdjustCriminalProfileScore(float delta);
    void SetAutoCriminalProfile(bool on);
    void MaxAllCharacterStatsNow();
    void SetAutoMaxStats(bool on);
    void AdjustCharacterStat(int statSlot, int delta);
    void SetCharacterStatExact(int statSlot, int value);

    // Camera actions
    void SetFovEnabled(bool on);
    void SetFovDegrees(float deg, bool enableIfOff = true);
    void AdjustFovDegrees(float delta);

    // Vehicle actions
    void SpawnVehicleByEntry(const VehicleEntry& entry);
    void RepairAndWashVehicle();
    void FlipVehicleUpright();
    void BoostVehicleForward();
    void DeleteCurrentVehicle();
    void AdjustVehiclePower(float delta);
    void SetVehIndestructible(bool on);
    void SetVehAutoRepair(bool on);
    void SetVehSeatbelt(bool on);

    // Weapon & Equipment & Silent Aim actions
    void GiveWeaponByEntry(const WeaponEntry& entry);
    void GiveEquipmentByEntry(const EquipmentEntry& entry);
    void RefillAmmoNow(const std::vector<WeaponEntry>& allWeapons);
    void SetInfAmmoClip(bool on);
    void StepImpactMode(int delta);
    void StepSilentAimMode(int delta);
    void StepSilentAimPart(int delta);
    void StepSilentAimFilter(int delta);
    void AdjustSilentAimFov(float delta);
    void AdjustSilentAimMaxDist(float delta);
    void AdjustSilentAimDamage(int delta);
    void SetSilentAimLos(bool on);
    void SetSilentAimShowFov(bool on);
    void SetSilentAimShowLock(bool on);

    // Teleport actions
    bool TeleportToWaypoint();
    bool TeleportToCoords(const Vec3& rawTarget, bool hasValidZ, const std::string& label, bool recordUndo = true);
    bool UndoLastTeleport();

    // World actions
    void StepClockHour(int delta);
    void SetClockPreset(int hour, int minute, const char* label);
    void SetPauseClock(bool on);
    void ApplyWeatherPreset(int index);
    void ClearWeatherPersist();
    void StepTimeScale(int delta);
    void ClearNearbyArea();

    void SetToggle(const char* name, bool enabled);
    void SetBanner(const std::string& msg, bool ok = true);

    static const std::vector<StarWeatherOption>& WeatherPresets();
    static const char* ImpactModeName(ImpactGunMode mode) noexcept;
    static const char* SilentAimModeName(SilentAimMode mode) noexcept;
    static const char* SilentAimPartName(SilentAimPart part) noexcept;
    static const char* SilentAimFilterName(SilentAimFilter filter) noexcept;
    static const char* MmaScopeName(MmaScope scope) noexcept;
    static const char* MmaStyleName(MmaStyle style) noexcept;
    static const char* MmaDifficultyName(MmaDifficulty diff) noexcept;
    static const char* MmaAiName(MmaAiAggression agg) noexcept;
    static const char* ProfileTargetName(ProfileTarget tgt) noexcept;
    static const char* CriminalProfilePresetName(CriminalProfilePreset preset) noexcept;
    static const char* CriminalRankShortName(int engineRank, float score) noexcept;

    StarAsiState& State() noexcept { return st_; }
    const StarAsiState& State() const noexcept { return st_; }

private:
    struct SilentShotInFlight {
        Ped target{};
        uint32_t weapon = 0;
        int hpBefore = 0;
        int damage = 0;
        Vec3 dir{};
        float remainSec = 0.0f;
    };

    bool ApplyInProcessFovPatch(float fovDegrees) noexcept;
    void RestoreInProcessFovPatch() noexcept;
    bool ReadInProcessCameraBasis(BasisVectors& outBasis) const noexcept;
    bool ProjectWorldToScreen(const Vec3& worldPos, const Vec3& camPos, const BasisVectors& camBasis,
                              float camFovDeg, float& outSx, float& outSy) const noexcept;
    void HandleImpactGunTick(const Ped& me, float dt);
    void HandleSilentAimTick(const Ped& me, const Vehicle& myVeh, float dt);
    void HandleMmaTick(const Ped& me, bool menuOpen, float dt);
    void HandleCharProfileTick(const Ped& me, float dt);
    bool ApplyCriminalProfileScoreInternal(float score, bool setIrredeemableLock, bool silent);
    bool ApplySingleStatInternal(int statSlot, int value, bool silent);
    bool MaxAllStatsInternal(bool silent);
    void ClearSilentAimTracking() noexcept;
    void ClearMmaTracking() noexcept;
    void DeleteEntitySafe(Entity& e);

    void Notify(const std::string& text, NoticeKind kind, float seconds);
    StarAsiState st_{};
    float telemetryWait_ = 0.0f;
    Vec3 noClipPos_{};
    bool hasNoClipPos_ = false;
    std::optional<Vec3> lastTpOrigin_;
    Vehicle lastSpawnedVeh_{};

    std::array<uint8_t, 10> savedFovOrig_{};
    bool hasSavedFovOrig_ = false;
    float impactCooldown_ = 0.0f;

    // Silent Aim live tracking
    std::vector<Ped> silentCandidates_;
    std::vector<SilentShotInFlight> silentInFlight_;
    Ped silentLockedPed_{};
    Vec3 silentLockedPos_{};
    uint32_t silentHeldWeapon_ = 0;
    float silentScanTimer_ = 0.0f;
    float silentSelectTimer_ = 0.0f;
    float silentShotCooldown_ = 0.0f;

    // Fight Club MMA live state
    Ped mmaOpponent_{};
    Ped mmaStyledOpp_{};
    Ped mmaBoostedOpp_{};
    bool mmaPlayerStyled_ = false;
    bool mmaAiDamageModActive_ = false;
    float mmaMoveCooldown_ = 0.0f;
    float mmaGroundPoundCooldown_ = 0.0f;
    float mmaAiGrappleTimer_ = 3.5f;
    float mmaAiGroundStrikeCooldown_ = 0.0f;
    float mmaScanTimer_ = 0.0f;
    float mmaOppStuckTimer_ = 0.0f;
    float mmaCrowdCleanTimer_ = 0.0f;
    float mmaChokeChipAccum_ = 0.0f;
    uint32_t mmaAiMoveCounter_ = 0;
    bool mmaPrevClinchKey_ = false;
    bool mmaPrevTakedownKey_ = false;
    bool mmaPrevGroundKey_ = false;

    // Character Stats & Criminal Profile timers
    float charProfileHoldTimer_ = 0.0f;
    float charStatsHoldTimer_ = 0.0f;
    CriminalProfileThresholds cachedProfileCfg_{};
};

} // namespace gta6
