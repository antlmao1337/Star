#pragma once

#include "Math.hpp"

#include <main.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace gta6 {

// -----------------------------------------------------------------------------
// Pure-math Sandbox physics & geometry helpers (offline unit-testable)
// -----------------------------------------------------------------------------

// Computes tangential swirl + inward radial pull + funnel upward lift for an entity
// inside a Z-up right-handed tornado vortex. Returns {0, 0, 0} outside radius/height
// or for invalid inputs.
Vec3 ComputeTornadoForce(
    const Vec3& entityPos,
    const Vec3& vortexCenter,
    float radius,
    float strength) noexcept;

// Advances the roaming vortex center smoothly along a meandering path.
Vec3 AdvanceTornadoCenter(
    const Vec3& currentCenter,
    const Vec3& driftDir,
    float phaseRad,
    float dtSec,
    float speedMps = 3.2f) noexcept;

// Computes fierce 3D inward singularity attraction with orbital core swirl for
// entities within the black hole radius.
Vec3 ComputeBlackHoleForce(
    const Vec3& entityPos,
    const Vec3& holeCenter,
    float radius,
    float strength) noexcept;

// Computes outward shockwave impulse when detonating/releasing the black hole.
Vec3 ComputeBlackHoleBlastImpulse(
    const Vec3& entityPos,
    const Vec3& holeCenter,
    float radius,
    float strength) noexcept;

// Computes upward-arced launch impulse for Super Punch (clamps forceMps to [15, 80]).
Vec3 ComputeSuperPunchImpulse(const Vec3& forwardDir, float forceMps) noexcept;

// Critically-damped proportional velocity controller for Telekinesis levitation.
Vec3 ComputeTelekinesisVelocity(
    const Vec3& curPos,
    const Vec3& desiredPos,
    float dtSec,
    float maxSpeedMps = 42.0f) noexcept;

// Computes a horizontal meteor target around playerPos while honoring the safe
// inner deadzone [minSafeDist, maxDist].
Vec3 ComputeMeteorSpawnPoint(
    const Vec3& playerPos,
    float angleRad,
    float distMeters,
    float minSafeDist = 10.0f,
    float maxDist = 45.0f) noexcept;

// Maps meteorIntensity (1..3) to strike interval in seconds (0.90s / 0.58s / 0.35s).
float GetMeteorIntervalSec(int intensity) noexcept;

// Converts a RAGE camera basis forward vector to GTA heading degrees [0, 360)
// where 0 deg = +Y (north) and 90 deg = -X (west).
float ComputeCameraYawDeg(const BasisVectors& camBasis) noexcept;

struct ConeCandidate {
    Vec3 pos{};
    float weight = 1.0f;
};

// Selects the best candidate index inside the camera forward cone, or -1 if none.
int SelectClosestConeCandidate(
    const Vec3& camPos,
    const Vec3& camFwd,
    const ConeCandidate* candidates,
    size_t count,
    float maxDistMeters = 60.0f,
    float maxAngleDeg = 14.0f) noexcept;

// -----------------------------------------------------------------------------
// Vehicle Gun presets (all model names verified in data/vehicles.txt for 1.0.2.1)
// -----------------------------------------------------------------------------

struct VehicleGunPreset {
    const char* modelName;
    const char* label;
};

const std::vector<VehicleGunPreset>& VehicleGunPresets() noexcept;

// Projected screen coordinates & live telemetry for optional overlay indicators.
struct SandboxHudSnapshot {
    bool tornadoActive = false;
    bool tornadoScreenValid = false;
    float tornadoSx = 0.5f;
    float tornadoSy = 0.5f;

    bool blackHoleActive = false;
    bool blackHoleScreenValid = false;
    float blackHoleSx = 0.5f;
    float blackHoleSy = 0.5f;

    bool tkHolding = false;
    bool tkTargetIsVehicle = false;
    float tkHoldDist = 9.0f;
    bool tkScreenValid = false;
    float tkSx = 0.5f;
    float tkSy = 0.5f;

    int vehicleGunActiveCount = 0;
};

// -----------------------------------------------------------------------------
// StarSandbox: 6 ViceHook native chaos & physics sandbox modes
// -----------------------------------------------------------------------------

class StarSandbox {
public:
    static constexpr size_t kVehicleGunPoolCap = 8;

    // 1. Tornado Spawner
    bool tornadoActive = false;
    float tornadoStrength = 34.0f; // 10..90
    float tornadoRadius = 28.0f;   // 10..65

    // 2. Black Hole
    bool blackHoleActive = false;
    float blackHoleStrength = 48.0f; // 15..120
    float blackHoleRadius = 36.0f;   // 12..75
    bool blackHoleFollowLook = false;

    // 3. Vehicle Gun
    bool vehicleGunActive = false;
    float vehicleGunSpeed = 55.0f; // 20..140 m/s
    int vehicleGunModelIdx = 0;

    // 4. Super Punch
    bool superPunchActive = false;
    float superPunchForce = 42.0f; // 15..80 m/s

    // 5. Meteor Shower
    bool meteorShowerActive = false;
    int meteorIntensity = 2; // 1 = Light, 2 = Heavy, 3 = Apocalyptic

    // 6. Telekinesis
    bool telekinesisActive = false;
    float tkThrowForce = 55.0f; // 15..140 m/s
    float tkHoldDist = 9.0f;    // 3.5..40 m

    StarSandbox() = default;

    // Runs active sandbox features on the script fiber. Makes ZERO native calls
    // when all 6 features are off and no transient state is pending.
    void Tick(
        const Ped& me,
        const Vehicle& myVeh,
        const Vec3& camPos,
        const BasisVectors& camBasis,
        float camFovDeg,
        bool menuOpen,
        bool noClip,
        float dtSeconds);

    // Stops all 6 modes, releases any held telekinesis target, clears pending
    // meteors, and deletes all Vehicle Gun spawned vehicles.
    void ClearAll();

    bool AnyActive() const noexcept;

    // Tornado controls
    bool ToggleTornado(const Ped& me, const BasisVectors& camBasis);
    bool ToggleTornado();
    void DespawnTornado();
    void AdjustTornadoStrength(float delta) noexcept;
    void AdjustTornadoRadius(float delta) noexcept;

    // Black Hole controls
    bool ToggleBlackHole(const Ped& me, const Vec3& camPos, const BasisVectors& camBasis);
    bool ToggleBlackHole();
    void DespawnBlackHole();
    int ReleaseBlackHoleExplosive(const Ped& me);
    int ReleaseBlackHoleExplosive();
    void AdjustBlackHoleStrength(float delta) noexcept;
    void AdjustBlackHoleRadius(float delta) noexcept;

    // Vehicle Gun controls
    void SetVehicleGun(bool on) noexcept;
    void StepVehicleGunModel(int delta) noexcept;
    void AdjustVehicleGunSpeed(float delta) noexcept;
    const char* CurrentVehicleGunLabel() const noexcept;
    void ClearVehicleGunPool();

    // Super Punch controls
    void SetSuperPunch(bool on) noexcept;
    void AdjustSuperPunchForce(float delta) noexcept;

    // Meteor Shower controls
    void SetMeteorShower(bool on) noexcept;
    void StepMeteorIntensity(int delta) noexcept;
    const char* MeteorIntensityLabel() const noexcept;

    // Telekinesis controls
    void SetTelekinesis(bool on);
    void AdjustTkThrowForce(float delta) noexcept;
    void AdjustTkDistance(float deltaMeters) noexcept;
    void ReleaseTelekinesis();

    const SandboxHudSnapshot& HudSnapshot() const noexcept { return hud_; }
    const std::string& LastStatus() const noexcept { return lastStatus_; }

private:
    struct PendingMeteor {
        Vec3 startPos{};
        Vec3 impactPos{};
        float remainSec = 0.0f;
        float totalSec = 0.22f;
    };

    void TickTornado(const Ped& me, const Vehicle& myVeh, const Vec3& camPos,
                     const BasisVectors& camBasis, float camFovDeg, float dt);
    void TickBlackHole(const Ped& me, const Vehicle& myVeh, const Vec3& camPos,
                       const BasisVectors& camBasis, float camFovDeg, float dt);
    void TickVehicleGun(const Ped& me, const Vec3& camPos, const BasisVectors& camBasis, float dt);
    void TickSuperPunch(const Ped& me, const Vehicle& myVeh, const BasisVectors& camBasis,
                        bool menuOpen, float dt);
    void TickMeteorShower(const Ped& me, float dt);
    void TickTelekinesis(const Ped& me, const Vehicle& myVeh, const Vec3& camPos,
                         const BasisVectors& camBasis, float camFovDeg,
                         bool menuOpen, bool noClip, float dt);

    Entity AcquireTelekinesisTarget(const Ped& me, const Vehicle& myVeh,
                                    const Vec3& camPos, const BasisVectors& camBasis) const;
    void DeleteEntitySafe(Entity& e) noexcept;
    void UpdateProjection(const Vec3& worldPos, const Vec3& camPos, const BasisVectors& camBasis,
                          float camFovDeg, bool& outValid, float& outSx, float& outSy) const noexcept;
    uint32_t NextMeteorRand() noexcept;
    float NextMeteorRand01() noexcept;

    // Tornado state
    Vec3 tornadoCenter_{};
    Vec3 tornadoDriftDir_{0.0f, 1.0f, 0.0f};
    float tornadoPhase_ = 0.0f;

    // Black Hole state
    Vec3 blackHoleCenter_{};
    float blackHolePulse_ = 0.0f;

    // Vehicle Gun state
    std::array<Vehicle, kVehicleGunPoolCap> vehGunPool_{};
    size_t vehGunNextSlot_ = 0;
    float vehGunCooldown_ = 0.0f;
    bool vehGunSpawning_ = false;

    // Super Punch state
    float superPunchCooldown_ = 0.0f;
    bool prevMeleeLmbDown_ = false;

    // Meteor Shower state
    float meteorTimer_ = 0.0f;
    uint32_t meteorRng_ = 0x57A96D31u;
    std::vector<PendingMeteor> pendingMeteors_;

    // Telekinesis state
    Entity tkTarget_{};
    bool tkHeldViaRmb_ = false;
    bool tkPrevToggleDown_ = false;
    bool tkPrevThrowDown_ = false;
    float tkActionCooldown_ = 0.0f;

    SandboxHudSnapshot hud_{};
    std::string lastStatus_;
};

} // namespace gta6
