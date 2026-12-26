#include "StarSandbox.hpp"
#include "StarCatalog.hpp"
#include "StarSpawner.hpp"

#include <natives.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace gta6 {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = 0.017453292519943295f;
constexpr float kRadToDeg = 57.29577951308232f;

// Verified GTA VI 1.0.2.1 Rocket Launcher hash from data/weapons.txt ("Hauners H-AT").
constexpr uint32_t kMeteorRocketWeaponHash = 0x1FEF3CBDu;
// Verified GTA VI 1.0.2.1 explosion type (matches StarNativeEngine ImpactGunMode::Explosive).
constexpr int kMeteorExplosionType = 2;

bool IsMemReadable(uint64_t addr, size_t n) noexcept {
    if (addr < 0x10000ULL || addr + n < addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    if ((mbi.Protect & 0xEEU) == 0) return false;
    const uint64_t regionEnd =
        reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + n) <= regionEnd;
}

Vector3 ToV3(const Vec3& v) noexcept {
    Vector3 out{};
    out.x = v.x;
    out.y = v.y;
    out.z = v.z;
    out._w = 0.0f;
    return out;
}

Vec3 FromV3(const Vector3& v) noexcept {
    return {v.x, v.y, v.z};
}

bool IsPedAliveSafe(const Ped& p) noexcept {
    if (!p.valid() || ENTITY::DOES_ENTITY_EXIST(p) == FALSE) return false;
    if (ENTITY::IS_ENTITY_DEAD(p) != FALSE) return false;
    // Never call IS_PED_DEAD_OR_DYING in per-tick scans (can hang GTA VI 1.0.2.1).
    return ENTITY::GET_ENTITY_HEALTH(p) > 10;
}

bool IsHeldWeaponGun(uint32_t w) noexcept {
    if (w == 0u || w == 0x5595784Fu) return false;
    static std::vector<std::pair<uint32_t, bool>> cache;
    for (const auto& kv : cache) {
        if (kv.first == w) return kv.second;
    }
    const uint32_t grp = WEAPON::GET_WEAPONTYPE_GROUP(w);
    bool gun = true;
    static const uint32_t kNonGunGroups[6] = {
        JoaatHash("GROUP_UNARMED"),
        JoaatHash("GROUP_MELEE"),
        JoaatHash("GROUP_THROWN"),
        JoaatHash("GROUP_PETROLCAN"),
        JoaatHash("GROUP_FIREEXTINGUISHER"),
        JoaatHash("GROUP_PARACHUTE")
    };
    for (uint32_t ng : kNonGunGroups) {
        if (grp == ng) {
            gun = false;
            break;
        }
    }
    if (cache.size() < 256U) cache.push_back({w, gun});
    return gun;
}

bool PollViceHookPad(VhPad& outPad) noexcept {
    using GetPadFn = BOOL (*)(VhPad*);
    static GetPadFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) {
            fn = reinterpret_cast<GetPadFn>(GetProcAddress(vh, "getPadState"));
        }
    }
    return (fn != nullptr) && (fn(&outPad) != FALSE);
}

bool ProbeGroundZ(float x, float y, float startHintZ, float& outZ) noexcept {
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    const float heights[4] = {startHintZ + 80.0f, 350.0f, 120.0f, 40.0f};
    for (float startZ : heights) {
        if (!std::isfinite(startZ)) continue;
        Vector3 at{x, y, startZ, 0.0f};
        if (MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(
                at,
                reinterpret_cast<Any>(found),
                reinterpret_cast<Any>(normal)) != FALSE) {
            if (std::isfinite(found[0]) && found[0] > -200.0f && found[0] < 2500.0f) {
                outZ = found[0];
                return true;
            }
        }
    }
    return false;
}

BasisVectors BuildBasisFromCamRot() noexcept {
    const Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    const float pitch = rot.x * kDegToRad;
    const float yaw = rot.z * kDegToRad;
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float cy = std::cos(yaw);
    const float sy = std::sin(yaw);
    BasisVectors b{};
    b.forward = NormalizeOrDefault({-sy * cp, cy * cp, sp}, {0.0f, 1.0f, 0.0f});
    b.right = NormalizeOrDefault({cy, sy, 0.0f}, {1.0f, 0.0f, 0.0f});
    b.up = {0.0f, 0.0f, 1.0f};
    return b;
}

template <typename AcceptFn>
bool ScanManagedNearbyPeds(const Ped& center, AcceptFn&& accept) noexcept {
    alignas(16) uint64_t buf[8] = {};
    PED::GET_PED_NEARBY_PEDS(center, reinterpret_cast<Any>(buf), -1);
    const uint64_t arr = buf[0];
    if (!IsMemReadable(arr, 0x30)) return false;
    const auto* q = reinterpret_cast<const uint64_t*>(arr);
    const uint64_t count = q[2];
    if (count > 512ULL) return false;
    if (count == 0ULL) return true;
    if (!IsMemReadable(arr + 0x28ULL, static_cast<size_t>(count) * 16U)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        Entity e{q[5 + i * 2], q[6 + i * 2]};
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e) != FALSE) {
            if (!accept(e)) break;
        }
    }
    return true;
}

template <typename AcceptFn>
bool ScanManagedNearbyVehicles(const Ped& center, AcceptFn&& accept) noexcept {
    alignas(16) uint64_t buf[8] = {};
    PED::GET_PED_NEARBY_VEHICLES(center, reinterpret_cast<Any>(buf));
    const uint64_t arr = buf[0];
    if (!IsMemReadable(arr, 0x30)) return false;
    const auto* q = reinterpret_cast<const uint64_t*>(arr);
    const uint64_t count = q[2];
    if (count > 512ULL) return false;
    if (count == 0ULL) return true;
    if (!IsMemReadable(arr + 0x28ULL, static_cast<size_t>(count) * 16U)) return false;
    for (uint64_t i = 0; i < count; ++i) {
        Entity e{q[5 + i * 2], q[6 + i * 2]};
        if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e) != FALSE) {
            if (!accept(e)) break;
        }
    }
    return true;
}

Vec3 ClampVecMagnitude(const Vec3& v, float maxMag) noexcept {
    if (!IsFiniteVec3(v) || !std::isfinite(maxMag) || maxMag <= 0.0f) return {};
    const float lenSq = LengthSq(v);
    const float maxSq = maxMag * maxMag;
    if (lenSq <= maxSq) return v;
    return v * (maxMag / std::sqrt(lenSq));
}

} // namespace

// -----------------------------------------------------------------------------
// Pure-math implementations
// -----------------------------------------------------------------------------

Vec3 ComputeTornadoForce(
    const Vec3& entityPos,
    const Vec3& vortexCenter,
    float radius,
    float strength) noexcept {
    if (!IsFiniteVec3(entityPos) || !IsFiniteVec3(vortexCenter)) return {};
    if (!std::isfinite(radius) || !std::isfinite(strength)) return {};
    if (radius <= 0.1f || strength <= 0.0f) return {};

    const float dz = entityPos.z - vortexCenter.z;
    const float maxFunnelHeight = std::max(14.0f, radius * 1.4f);
    if (dz < -6.0f || dz > maxFunnelHeight) return {};

    const float dx = vortexCenter.x - entityPos.x;
    const float dy = vortexCenter.y - entityPos.y;
    const float horizDist = std::hypot(dx, dy);
    if (horizDist > radius) return {};

    const float normR = horizDist / radius; // [0, 1]
    const float falloff = 0.25f + 0.75f * (1.0f - normR);

    Vec3 inward{0.0f, 0.0f, 0.0f};
    Vec3 tangent{1.0f, 0.0f, 0.0f};
    if (horizDist > 1e-3f) {
        const float invR = 1.0f / horizDist;
        inward = {dx * invR, dy * invR, 0.0f};
        // Counter-clockwise tangent in right-handed Z-up: up x (entity - center) = (inward.y, -inward.x, 0).
        tangent = {inward.y, -inward.x, 0.0f};
    }

    // Pull inward strongly outside the eye, soften inside the eye so objects orbit smoothly.
    const float eyeRadius = std::max(1.8f, radius * 0.14f);
    const float radialFactor = (horizDist < eyeRadius)
                                   ? ((horizDist / eyeRadius) * 0.35f)
                                   : falloff;

    // Strong upward funnel lift near the core, tapering above 75% funnel height so objects hover/swirl.
    const float coreProximity = Clamp01(1.0f - (horizDist / (radius * 0.85f)));
    const float heightRatio = Clamp01((dz + 2.0f) / maxFunnelHeight);
    float liftFactor = (0.35f + 0.85f * coreProximity) * (1.0f - 0.80f * heightRatio);
    if (heightRatio > 0.85f) {
        liftFactor -= (heightRatio - 0.85f) * 2.2f;
    }

    const Vec3 force =
        tangent * (strength * 1.15f * falloff) +
        inward * (strength * 0.80f * radialFactor) +
        Vec3{0.0f, 0.0f, strength * 0.90f * liftFactor};

    return ClampVecMagnitude(force, strength * 2.5f);
}

Vec3 AdvanceTornadoCenter(
    const Vec3& currentCenter,
    const Vec3& driftDir,
    float phaseRad,
    float dtSec,
    float speedMps) noexcept {
    if (!IsPlausibleWorldPos(currentCenter)) return currentCenter;
    if (!std::isfinite(dtSec) || dtSec <= 0.0f || !std::isfinite(speedMps) || speedMps <= 0.0f) {
        return currentCenter;
    }
    const float dt = std::min(dtSec, 0.1f);
    const Vec3 baseFwd = NormalizeOrDefault({driftDir.x, driftDir.y, 0.0f}, {0.0f, 1.0f, 0.0f});
    const Vec3 side{baseFwd.y, -baseFwd.x, 0.0f};
    const float sway = std::isfinite(phaseRad) ? std::sin(phaseRad) * 0.55f : 0.0f;
    const Vec3 moveDir = NormalizeOrDefault(baseFwd + side * sway, baseFwd);
    const Vec3 next{
        currentCenter.x + moveDir.x * speedMps * dt,
        currentCenter.y + moveDir.y * speedMps * dt,
        currentCenter.z
    };
    return IsPlausibleWorldPos(next) ? next : currentCenter;
}

Vec3 ComputeBlackHoleForce(
    const Vec3& entityPos,
    const Vec3& holeCenter,
    float radius,
    float strength) noexcept {
    if (!IsFiniteVec3(entityPos) || !IsFiniteVec3(holeCenter)) return {};
    if (!std::isfinite(radius) || !std::isfinite(strength)) return {};
    if (radius <= 0.1f || strength <= 0.0f) return {};

    const Vec3 toHole = holeCenter - entityPos;
    const float dist = Length(toHole);
    if (dist > radius) return {};

    const float normD = dist / radius; // [0, 1]
    // Stronger inverse-ish attraction as objects fall toward the event horizon, softened at the core.
    const float coreRadius = 2.2f;
    const float invWeight = 1.0f / (0.28f + 0.72f * normD);
    const float coreSoften = (dist < coreRadius) ? (dist / coreRadius) : 1.0f;

    Vec3 pullDir{0.0f, 0.0f, 0.0f};
    if (dist > 1e-3f) {
        pullDir = toHole * (1.0f / dist);
    }

    // Orbital swirl around the singularity core so trapped cars/peds spin dramatically.
    Vec3 horizTangent{1.0f, 0.0f, 0.0f};
    const float horizLen = std::hypot(toHole.x, toHole.y);
    if (horizLen > 1e-3f) {
        horizTangent = {toHole.y / horizLen, -toHole.x / horizLen, 0.0f};
    }
    const float swirlFactor = Clamp01(1.0f - (dist / (radius * 0.55f)));

    const Vec3 force =
        pullDir * (strength * invWeight * coreSoften * 0.85f) +
        horizTangent * (strength * 0.45f * swirlFactor);

    return ClampVecMagnitude(force, strength * 3.0f);
}

Vec3 ComputeBlackHoleBlastImpulse(
    const Vec3& entityPos,
    const Vec3& holeCenter,
    float radius,
    float strength) noexcept {
    if (!IsFiniteVec3(entityPos) || !IsFiniteVec3(holeCenter)) return {};
    if (!std::isfinite(radius) || !std::isfinite(strength)) return {};
    if (radius <= 0.1f || strength <= 0.0f) return {};

    const Vec3 fromHole = entityPos - holeCenter;
    const float dist = Length(fromHole);
    if (dist > radius) return {};

    const Vec3 outDir = NormalizeOrDefault(fromHole, {0.0f, 0.0f, 1.0f});
    const float falloff = 0.45f + 0.55f * (1.0f - dist / radius);
    const Vec3 launched = NormalizeOrDefault(outDir + Vec3{0.0f, 0.0f, 0.35f}, {0.0f, 0.0f, 1.0f});
    return ClampVecMagnitude(launched * (strength * 1.45f * falloff), strength * 2.5f);
}

Vec3 ComputeSuperPunchImpulse(const Vec3& forwardDir, float forceMps) noexcept {
    const float mag = std::isfinite(forceMps) ? std::clamp(forceMps, 15.0f, 80.0f) : 42.0f;
    const Vec3 fwd = NormalizeOrDefault(forwardDir, {0.0f, 1.0f, 0.0f});
    const float liftZ = std::clamp(std::max(fwd.z, 0.0f) * 0.5f + 0.42f, 0.32f, 0.85f);
    const Vec3 arcDir = NormalizeOrDefault({fwd.x, fwd.y, liftZ}, {0.0f, 0.90f, 0.43f});
    return arcDir * mag;
}

Vec3 ComputeTelekinesisVelocity(
    const Vec3& curPos,
    const Vec3& desiredPos,
    float dtSec,
    float maxSpeedMps) noexcept {
    if (!IsFiniteVec3(curPos) || !IsFiniteVec3(desiredPos)) return {};
    if (!std::isfinite(maxSpeedMps) || maxSpeedMps <= 0.0f) return {};
    const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? std::clamp(dtSec, 1.0f / 240.0f, 0.1f) : (1.0f / 60.0f);

    const Vec3 err = desiredPos - curPos;
    const float dist = Length(err);
    if (dist < 0.03f) return {};

    // Spring-damper proportional gain capped by single-step arrival velocity to prevent overshoot.
    constexpr float kGain = 9.5f;
    const float stepCap = dist / std::max(dt, 0.02f);
    const float speed = std::min({dist * kGain, stepCap, maxSpeedMps});
    return (err * (1.0f / dist)) * speed;
}

Vec3 ComputeMeteorSpawnPoint(
    const Vec3& playerPos,
    float angleRad,
    float distMeters,
    float minSafeDist,
    float maxDist) noexcept {
    if (!IsPlausibleWorldPos(playerPos)) return playerPos;
    const float lo = (std::isfinite(minSafeDist) && minSafeDist >= 0.0f) ? minSafeDist : 10.0f;
    const float hi = (std::isfinite(maxDist) && maxDist > lo) ? maxDist : (lo + 35.0f);
    const float r = std::isfinite(distMeters) ? std::clamp(distMeters, lo, hi) : ((lo + hi) * 0.5f);
    const float a = std::isfinite(angleRad) ? angleRad : 0.0f;
    const Vec3 out{
        playerPos.x + std::cos(a) * r,
        playerPos.y + std::sin(a) * r,
        playerPos.z
    };
    return IsPlausibleWorldPos(out) ? out : playerPos;
}

float GetMeteorIntervalSec(int intensity) noexcept {
    switch (std::clamp(intensity, 1, 3)) {
    case 1:  return 0.90f;
    case 2:  return 0.58f;
    case 3:  return 0.35f;
    default: return 0.58f;
    }
}

float ComputeCameraYawDeg(const BasisVectors& camBasis) noexcept {
    const Vec3 fwd = NormalizeOrDefault({camBasis.forward.x, camBasis.forward.y, 0.0f}, {0.0f, 1.0f, 0.0f});
    // RAGE heading convention: 0 deg = +Y, 90 deg = -X (forward = (-sin(yaw), cos(yaw))).
    return WrapHeading360(std::atan2(-fwd.x, fwd.y) * kRadToDeg);
}

int SelectClosestConeCandidate(
    const Vec3& camPos,
    const Vec3& camFwd,
    const ConeCandidate* candidates,
    size_t count,
    float maxDistMeters,
    float maxAngleDeg) noexcept {
    if (!candidates || count == 0 || !IsFiniteVec3(camPos) || !IsFiniteVec3(camFwd)) return -1;
    if (!std::isfinite(maxDistMeters) || maxDistMeters <= 0.1f) return -1;
    if (!std::isfinite(maxAngleDeg) || maxAngleDeg <= 0.1f) return -1;

    const Vec3 fwd = NormalizeOrDefault(camFwd, {0.0f, 1.0f, 0.0f});
    int bestIdx = -1;
    float bestScore = 1e9f;

    for (size_t i = 0; i < count; ++i) {
        const Vec3& p = candidates[i].pos;
        if (!IsFiniteVec3(p)) continue;
        const float dist = Distance(camPos, p);
        if (dist < 1.0f || dist > maxDistMeters) continue;
        const float ang = SilentAimAngleDeg(camPos, fwd, p);
        if (ang > maxAngleDeg) continue;

        const float w = (std::isfinite(candidates[i].weight) && candidates[i].weight > 0.1f)
                            ? candidates[i].weight
                            : 1.0f;
        const float score = (ang * 2.5f + dist * 0.25f) / w;
        if (score < bestScore) {
            bestScore = score;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

const std::vector<VehicleGunPreset>& VehicleGunPresets() noexcept {
    // Every model name is verified verbatim in data/vehicles.txt (GTA VI 1.0.2.1).
    static const std::vector<VehicleGunPreset> kPresets = {
        {"banshee",      "Banshee (Sports)"},
        {"tempesta",     "Tempesta (Super)"},
        {"emerus",       "Emerus (Super)"},
        {"gauntlet4",    "Gauntlet Hellfire (Muscle)"},
        {"sandking_4dr", "Sandking XL (Truck)"},
        {"bus2",         "Bus (Heavy)"},
        {"double",       "Double-T (Bike)"},
        {"rhino",        "Rhino Tank (Military)"},
        {"caddy",        "Caddy (Golf Cart)"}
    };
    return kPresets;
}

// -----------------------------------------------------------------------------
// StarSandbox member implementations
// -----------------------------------------------------------------------------

bool StarSandbox::AnyActive() const noexcept {
    return tornadoActive || blackHoleActive || vehicleGunActive ||
           superPunchActive || meteorShowerActive || telekinesisActive;
}

void StarSandbox::DeleteEntitySafe(Entity& e) noexcept {
    if (!e.valid() || ENTITY::DOES_ENTITY_EXIST(e) == FALSE) {
        e = Entity{};
        return;
    }
    if (e == PLAYER::PLAYER_PED_ID()) return;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    Entity ref = e;
    if (ENTITY::IS_ENTITY_A_VEHICLE(ref) != FALSE) {
        VEHICLE::DELETE_VEHICLE(reinterpret_cast<Any>(&ref));
    } else {
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    if (ENTITY::DOES_ENTITY_EXIST(e) != FALSE) {
        ref = e;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    if (ENTITY::DOES_ENTITY_EXIST(e) == FALSE) {
        e = Entity{};
    }
}

void StarSandbox::UpdateProjection(
    const Vec3& worldPos,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    bool& outValid,
    float& outSx,
    float& outSy) const noexcept {
    outValid = false;
    if (!IsPlausibleWorldPos(worldPos)) return;

    alignas(16) float sx[4] = {};
    alignas(16) float sy[4] = {};
    if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
            ToV3(worldPos), reinterpret_cast<Any>(sx), reinterpret_cast<Any>(sy)) != FALSE) {
        if (std::isfinite(sx[0]) && std::isfinite(sy[0]) &&
            sx[0] >= 0.0f && sx[0] <= 1.0f && sy[0] >= 0.0f && sy[0] <= 1.0f) {
            outValid = true;
            outSx = sx[0];
            outSy = sy[0];
            return;
        }
    }

    const Vec3 d = worldPos - camPos;
    const float zf = Dot(d, camBasis.forward);
    if (zf < 0.25f) return;
    const float fov = (std::isfinite(camFovDeg) && camFovDeg > 10.0f && camFovDeg < 150.0f) ? camFovDeg : 55.0f;
    const float th = std::tan(fov * 0.5f * kDegToRad);
    if (th <= 1e-4f) return;
    constexpr float kAspect = 16.0f / 9.0f;
    const float nx = Dot(d, camBasis.right) / (zf * th * kAspect);
    const float ny = Dot(d, camBasis.up) / (zf * th);
    const float px = 0.5f + 0.5f * nx;
    const float py = 0.5f - 0.5f * ny;
    if (px >= 0.0f && px <= 1.0f && py >= 0.0f && py <= 1.0f) {
        outValid = true;
        outSx = px;
        outSy = py;
    }
}

uint32_t StarSandbox::NextMeteorRand() noexcept {
    meteorRng_ = meteorRng_ * 1664525u + 1013904223u;
    return meteorRng_;
}

float StarSandbox::NextMeteorRand01() noexcept {
    return static_cast<float>(NextMeteorRand() & 0x00FFFFFFu) / 16777216.0f;
}

void StarSandbox::ClearAll() {
    tornadoActive = false;
    blackHoleActive = false;
    vehicleGunActive = false;
    superPunchActive = false;
    meteorShowerActive = false;
    telekinesisActive = false;

    ReleaseTelekinesis();
    pendingMeteors_.clear();
    ClearVehicleGunPool();

    hud_ = SandboxHudSnapshot{};
    lastStatus_ = "Sandbox: All modes cleared";
}

// -----------------------------------------------------------------------------
// 1. Tornado Spawner
// -----------------------------------------------------------------------------

bool StarSandbox::ToggleTornado(const Ped& me, const BasisVectors& camBasis) {
    if (tornadoActive) {
        DespawnTornado();
        return false;
    }
    if (!me.valid() || ENTITY::DOES_ENTITY_EXIST(me) == FALSE) {
        lastStatus_ = "Tornado: player unavailable";
        return false;
    }
    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const Vec3 horizFwd = NormalizeOrDefault({camBasis.forward.x, camBasis.forward.y, 0.0f}, {0.0f, 1.0f, 0.0f});
    Vec3 spawn = mePos + horizFwd * 18.0f;
    float groundZ = mePos.z;
    if (ProbeGroundZ(spawn.x, spawn.y, mePos.z, groundZ)) {
        spawn.z = groundZ;
    }
    tornadoCenter_ = spawn;
    tornadoDriftDir_ = horizFwd;
    tornadoPhase_ = 0.0f;
    tornadoActive = true;
    lastStatus_ = "Tornado spawned 18m ahead";
    return true;
}

bool StarSandbox::ToggleTornado() {
    if (tornadoActive) {
        DespawnTornado();
        return false;
    }
    const Ped me = PLAYER::PLAYER_PED_ID();
    return ToggleTornado(me, BuildBasisFromCamRot());
}

void StarSandbox::DespawnTornado() {
    tornadoActive = false;
    hud_.tornadoActive = false;
    hud_.tornadoScreenValid = false;
    lastStatus_ = "Tornado despawned";
}

void StarSandbox::AdjustTornadoStrength(float delta) noexcept {
    tornadoStrength = std::clamp(tornadoStrength + delta, 10.0f, 90.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Tornado Strength: %.0f", tornadoStrength);
    lastStatus_ = buf;
}

void StarSandbox::AdjustTornadoRadius(float delta) noexcept {
    tornadoRadius = std::clamp(tornadoRadius + delta, 10.0f, 65.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Tornado Radius: %.0fm", tornadoRadius);
    lastStatus_ = buf;
}

void StarSandbox::TickTornado(
    const Ped& me,
    const Vehicle& myVeh,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    float dt) {
    hud_.tornadoActive = tornadoActive;
    if (!tornadoActive) {
        hud_.tornadoScreenValid = false;
        return;
    }

    tornadoPhase_ += dt * 0.75f;
    if (tornadoPhase_ > kTwoPi) tornadoPhase_ -= kTwoPi;

    tornadoCenter_ = AdvanceTornadoCenter(tornadoCenter_, tornadoDriftDir_, tornadoPhase_, dt, 3.2f);
    float gz = tornadoCenter_.z;
    if (ProbeGroundZ(tornadoCenter_.x, tornadoCenter_.y, tornadoCenter_.z, gz)) {
        tornadoCenter_.z = tornadoCenter_.z + (gz - tornadoCenter_.z) * std::min(1.0f, dt * 4.0f);
    }

    const float dtScale = std::clamp(dt * 30.0f, 0.25f, 1.5f);
    auto applyToEntity = [&](const Entity& e, bool isPed) -> bool {
        if (!e.valid() || e == me || e == myVeh) return true;
        if (isPed && PED::IS_PED_A_PLAYER(e) != FALSE) return true;
        const Vec3 pos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
        const Vec3 force = ComputeTornadoForce(pos, tornadoCenter_, tornadoRadius, tornadoStrength);
        if (LengthSq(force) < 1e-4f) return true;

        if (isPed) {
            PED::SET_PED_CAN_RAGDOLL(e, TRUE);
            PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(e, 0xFFFFFFFFU);
        }
        const float massScale = isPed ? 0.55f : 0.38f;
        const Vec3 impulse = force * (massScale * dtScale);
        ENTITY::APPLY_FORCE_TO_ENTITY(
            e, 1, ToV3(impulse), Vector3{0.0f, 0.0f, isPed ? 0.15f : 0.45f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);
        return true;
    };

    (void)ScanManagedNearbyPeds(me, [&](const Entity& e) { return applyToEntity(e, true); });
    (void)ScanManagedNearbyVehicles(me, [&](const Entity& e) { return applyToEntity(e, false); });

    // Subtle swirling funnel lights (base, mid, top) + 3D-to-2D screen projection for HUD indicator.
    for (int ring = 0; ring < 3; ++ring) {
        const float h = 2.0f + static_cast<float>(ring) * 6.5f;
        const float orbitR = 1.4f + static_cast<float>(ring) * 2.2f;
        const float ang = tornadoPhase_ * 4.0f + static_cast<float>(ring) * 2.1f;
        const Vec3 lp{
            tornadoCenter_.x + std::cos(ang) * orbitR,
            tornadoCenter_.y + std::sin(ang) * orbitR,
            tornadoCenter_.z + h
        };
        GRAPHICS::DRAW_LIGHT_WITH_RANGE(ToV3(lp), 165, 225, 255, 10.0f + static_cast<float>(ring) * 3.0f, 2.5f);
    }

    UpdateProjection(
        tornadoCenter_ + Vec3{0.0f, 0.0f, 6.0f}, camPos, camBasis, camFovDeg,
        hud_.tornadoScreenValid, hud_.tornadoSx, hud_.tornadoSy);
}

// -----------------------------------------------------------------------------
// 2. Black Hole
// -----------------------------------------------------------------------------

bool StarSandbox::ToggleBlackHole(const Ped& me, const Vec3& camPos, const BasisVectors& camBasis) {
    if (blackHoleActive) {
        DespawnBlackHole();
        return false;
    }
    if (!me.valid() || ENTITY::DOES_ENTITY_EXIST(me) == FALSE) {
        lastStatus_ = "Black Hole: player unavailable";
        return false;
    }
    const Vec3 origin = IsPlausibleWorldPos(camPos) ? camPos : FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
    blackHoleCenter_ = origin + fwd * 22.0f + Vec3{0.0f, 0.0f, 6.0f};
    blackHolePulse_ = 0.0f;
    blackHoleActive = true;
    lastStatus_ = "Black Hole opened 22m ahead";
    return true;
}

bool StarSandbox::ToggleBlackHole() {
    if (blackHoleActive) {
        DespawnBlackHole();
        return false;
    }
    const Ped me = PLAYER::PLAYER_PED_ID();
    const Vec3 camPos = FromV3(CAM::GET_FINAL_RENDERED_CAM_COORD());
    return ToggleBlackHole(me, camPos, BuildBasisFromCamRot());
}

void StarSandbox::DespawnBlackHole() {
    blackHoleActive = false;
    hud_.blackHoleActive = false;
    hud_.blackHoleScreenValid = false;
    lastStatus_ = "Black Hole collapsed";
}

int StarSandbox::ReleaseBlackHoleExplosive(const Ped& me) {
    if (!blackHoleActive) {
        lastStatus_ = "Black Hole is not active";
        return 0;
    }
    int blasted = 0;
    const Vehicle myVeh = (me.valid() && ENTITY::DOES_ENTITY_EXIST(me) != FALSE)
                              ? PED::GET_VEHICLE_PED_IS_USING(me, FALSE)
                              : Vehicle{};

    auto blastEntity = [&](const Entity& e, bool isPed) -> bool {
        if (!e.valid() || e == me || e == myVeh) return true;
        if (isPed && PED::IS_PED_A_PLAYER(e) != FALSE) return true;
        const Vec3 pos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
        const Vec3 imp = ComputeBlackHoleBlastImpulse(pos, blackHoleCenter_, blackHoleRadius + 6.0f, blackHoleStrength);
        if (LengthSq(imp) < 1e-4f) return true;

        if (isPed) {
            PED::SET_PED_CAN_RAGDOLL(e, TRUE);
            PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(e, 0xFFFFFFFFU);
        }
        ENTITY::APPLY_FORCE_TO_ENTITY(
            e, 1, ToV3(imp), Vector3{0.0f, 0.0f, 0.35f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);
        ++blasted;
        return true;
    };

    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me) != FALSE) {
        (void)ScanManagedNearbyPeds(me, [&](const Entity& e) { return blastEntity(e, true); });
        (void)ScanManagedNearbyVehicles(me, [&](const Entity& e) { return blastEntity(e, false); });
    }

    FIRE::ADD_EXPLOSION(ToV3(blackHoleCenter_), kMeteorExplosionType, 2.2f, TRUE, FALSE, 0.75f);
    blackHoleActive = false;
    hud_.blackHoleActive = false;
    hud_.blackHoleScreenValid = false;

    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Black Hole Detonated! (%d launched)", blasted);
    lastStatus_ = buf;
    return blasted;
}

int StarSandbox::ReleaseBlackHoleExplosive() {
    return ReleaseBlackHoleExplosive(PLAYER::PLAYER_PED_ID());
}

void StarSandbox::AdjustBlackHoleStrength(float delta) noexcept {
    blackHoleStrength = std::clamp(blackHoleStrength + delta, 15.0f, 120.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Black Hole Pull: %.0f", blackHoleStrength);
    lastStatus_ = buf;
}

void StarSandbox::AdjustBlackHoleRadius(float delta) noexcept {
    blackHoleRadius = std::clamp(blackHoleRadius + delta, 12.0f, 75.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Black Hole Radius: %.0fm", blackHoleRadius);
    lastStatus_ = buf;
}

void StarSandbox::TickBlackHole(
    const Ped& me,
    const Vehicle& myVeh,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    float dt) {
    hud_.blackHoleActive = blackHoleActive;
    if (!blackHoleActive) {
        hud_.blackHoleScreenValid = false;
        return;
    }

    blackHolePulse_ += dt * 3.5f;
    if (blackHolePulse_ > kTwoPi) blackHolePulse_ -= kTwoPi;

    if (blackHoleFollowLook && IsPlausibleWorldPos(camPos)) {
        const Vec3 desired = camPos + NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f}) * 22.0f;
        const float lerp = std::min(1.0f, dt * 4.5f);
        blackHoleCenter_ = blackHoleCenter_ + (desired - blackHoleCenter_) * lerp;
    }

    const float dtScale = std::clamp(dt * 30.0f, 0.25f, 1.5f);
    auto pullEntity = [&](const Entity& e, bool isPed) -> bool {
        if (!e.valid() || e == me || e == myVeh) return true;
        if (isPed && PED::IS_PED_A_PLAYER(e) != FALSE) return true;
        const Vec3 pos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
        const Vec3 force = ComputeBlackHoleForce(pos, blackHoleCenter_, blackHoleRadius, blackHoleStrength);
        if (LengthSq(force) < 1e-4f) return true;

        if (isPed) {
            PED::SET_PED_CAN_RAGDOLL(e, TRUE);
            PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(e, 0xFFFFFFFFU);
        }
        const float scale = isPed ? 0.50f : 0.42f;
        ENTITY::APPLY_FORCE_TO_ENTITY(
            e, 1, ToV3(force * (scale * dtScale)), Vector3{0.0f, 0.0f, 0.0f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);
        return true;
    };

    (void)ScanManagedNearbyPeds(me, [&](const Entity& e) { return pullEntity(e, true); });
    (void)ScanManagedNearbyVehicles(me, [&](const Entity& e) { return pullEntity(e, false); });

    // Pulsing violet singularity light + 3D screen projection for overlay reticle.
    const float intensity = 4.5f + 2.0f * std::sin(blackHolePulse_);
    GRAPHICS::DRAW_LIGHT_WITH_RANGE(ToV3(blackHoleCenter_), 155, 45, 255, 16.0f, intensity);

    UpdateProjection(
        blackHoleCenter_, camPos, camBasis, camFovDeg,
        hud_.blackHoleScreenValid, hud_.blackHoleSx, hud_.blackHoleSy);
}

// -----------------------------------------------------------------------------
// 3. Vehicle Gun
// -----------------------------------------------------------------------------

void StarSandbox::SetVehicleGun(bool on) noexcept {
    vehicleGunActive = on;
    lastStatus_ = on ? std::string("Vehicle Gun: ON (") + CurrentVehicleGunLabel() + ")" : "Vehicle Gun: OFF";
}

void StarSandbox::StepVehicleGunModel(int delta) noexcept {
    const auto& presets = VehicleGunPresets();
    const int n = static_cast<int>(presets.size());
    if (n <= 0) return;
    vehicleGunModelIdx = ((vehicleGunModelIdx + delta) % n + n) % n;
    lastStatus_ = std::string("Vehicle Gun: ") + presets[static_cast<size_t>(vehicleGunModelIdx)].label;
}

void StarSandbox::AdjustVehicleGunSpeed(float delta) noexcept {
    vehicleGunSpeed = std::clamp(vehicleGunSpeed + delta, 20.0f, 140.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Vehicle Gun Speed: %.0f m/s", vehicleGunSpeed);
    lastStatus_ = buf;
}

const char* StarSandbox::CurrentVehicleGunLabel() const noexcept {
    const auto& presets = VehicleGunPresets();
    if (presets.empty()) return "None";
    const size_t idx = static_cast<size_t>(std::clamp(vehicleGunModelIdx, 0, static_cast<int>(presets.size()) - 1));
    return presets[idx].label;
}

void StarSandbox::ClearVehicleGunPool() {
    for (Vehicle& v : vehGunPool_) {
        if (v.valid()) {
            DeleteEntitySafe(v);
        }
    }
    vehGunNextSlot_ = 0;
    hud_.vehicleGunActiveCount = 0;
}

void StarSandbox::TickVehicleGun(
    const Ped& me,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float dt) {
    if (vehGunCooldown_ > 0.0f) vehGunCooldown_ -= dt;

    int liveCount = 0;
    for (Vehicle& v : vehGunPool_) {
        if (v.valid()) {
            if (ENTITY::DOES_ENTITY_EXIST(v) != FALSE) {
                ++liveCount;
            } else {
                v = Vehicle{};
            }
        }
    }
    hud_.vehicleGunActiveCount = liveCount;

    if (!vehicleGunActive || vehGunSpawning_ || vehGunCooldown_ > 0.0f) return;
    if (PED::IS_PED_SHOOTING(me) == FALSE) return;

    const auto& presets = VehicleGunPresets();
    if (presets.empty()) return;
    const size_t idx = static_cast<size_t>(std::clamp(vehicleGunModelIdx, 0, static_cast<int>(presets.size()) - 1));
    const uint64_t modelKey = MurmurModelKey(presets[idx].modelName);

    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
    const Vec3 basePos = IsPlausibleWorldPos(camPos) ? camPos : FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const Vec3 spawnPos = basePos + fwd * 6.5f + Vec3{0.0f, 0.0f, 0.5f};
    const float yawDeg = ComputeCameraYawDeg(camBasis);

    vehGunCooldown_ = 0.25f;
    vehGunSpawning_ = true;

    // Recycle oldest slot so the game vehicle pool never overflows.
    Vehicle& slot = vehGunPool_[vehGunNextSlot_];
    if (slot.valid()) {
        DeleteEntitySafe(slot);
    }

    Vehicle launched{};
    std::string err;
    if (spawner::SpawnVehicle(modelKey, ToV3(spawnPos), yawDeg, &launched, &err) && launched.valid()) {
        ENTITY::SET_ENTITY_HEADING(launched, yawDeg);
        const float speed = std::clamp(vehicleGunSpeed, 20.0f, 140.0f);
        const Vec3 launchVel = fwd * speed + Vec3{0.0f, 0.0f, 3.0f};
        ENTITY::SET_ENTITY_VELOCITY(launched, ToV3(launchVel));
        VEHICLE::SET_VEHICLE_FORWARD_SPEED(launched, speed, FALSE);
        slot = launched;
        vehGunNextSlot_ = (vehGunNextSlot_ + 1U) % kVehicleGunPoolCap;
    } else if (!err.empty()) {
        lastStatus_ = "Vehicle Gun: " + err;
    }

    vehGunSpawning_ = false;
}

// -----------------------------------------------------------------------------
// 4. Super Punch
// -----------------------------------------------------------------------------

void StarSandbox::SetSuperPunch(bool on) noexcept {
    superPunchActive = on;
    lastStatus_ = on ? "Super Punch: ON" : "Super Punch: OFF";
}

void StarSandbox::AdjustSuperPunchForce(float delta) noexcept {
    superPunchForce = std::clamp(superPunchForce + delta, 15.0f, 80.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Super Punch Force: %.0f m/s", superPunchForce);
    lastStatus_ = buf;
}

void StarSandbox::TickSuperPunch(
    const Ped& me,
    const Vehicle& myVeh,
    const BasisVectors& camBasis,
    bool menuOpen,
    float dt) {
    if (superPunchCooldown_ > 0.0f) superPunchCooldown_ -= dt;
    if (!superPunchActive) {
        prevMeleeLmbDown_ = false;
        return;
    }
    if (myVeh.valid()) return;

    alignas(16) uint64_t curWep[2] = {};
    WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(curWep), 0, FALSE);
    const uint32_t wep = static_cast<uint32_t>(curWep[0]);
    const bool meleeArmed = !IsHeldWeaponGun(wep) || (WEAPON::IS_WEAPON_MELEE_WEAPON(wep) != FALSE);
    if (!meleeArmed) return;

    const bool lmbDown = !menuOpen && ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0);
    const bool lmbPressed = lmbDown && !prevMeleeLmbDown_;
    prevMeleeLmbDown_ = lmbDown;

    if (superPunchCooldown_ > 0.0f) return;

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
    const bool swinging =
        (PED::IS_PED_IN_MELEE_COMBAT(me) != FALSE) ||
        (PED::IS_PED_RUNNING_MELEE_TASK(me) != FALSE) ||
        (PED::IS_PED_PERFORMING_MELEE_ACTION(me, 0, 0) != FALSE) ||
        lmbPressed;

    auto launchPed = [&](const Entity& target) {
        PED::SET_PED_CAN_RAGDOLL(target, TRUE);
        PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(target, 0xFFFFFFFFU);
        const Vec3 tPos = FromV3(ENTITY::GET_ENTITY_COORDS(target, TRUE));
        const Vec3 dir = NormalizeOrDefault(tPos - mePos, fwd);
        const Vec3 blendDir = NormalizeOrDefault(fwd * 0.7f + dir * 0.3f, fwd);
        const Vec3 imp = ComputeSuperPunchImpulse(blendDir, superPunchForce);
        ENTITY::APPLY_FORCE_TO_ENTITY(
            target, 1, ToV3(imp), Vector3{0.0f, 0.0f, 0.28f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);

        // Apply bonus knockout damage scaled by force.
        const int bonusDmg = static_cast<int>(std::round(superPunchForce * 1.4f));
        const int hp = ENTITY::GET_ENTITY_HEALTH(target);
        const int nextHp = (hp > bonusDmg) ? (hp - bonusDmg) : 0;
        ENTITY::SET_ENTITY_HEALTH(target, nextHp, me, FALSE, FALSE);
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(target);
        superPunchCooldown_ = 0.20f;
    };

    auto launchVehicle = [&](const Entity& veh) {
        const Vec3 vPos = FromV3(ENTITY::GET_ENTITY_COORDS(veh, TRUE));
        const Vec3 dir = NormalizeOrDefault(vPos - mePos, fwd);
        const Vec3 imp = ComputeSuperPunchImpulse(NormalizeOrDefault(fwd * 0.65f + dir * 0.35f, fwd), superPunchForce);
        ENTITY::APPLY_FORCE_TO_ENTITY(
            veh, 1, ToV3(imp * 1.15f), Vector3{0.0f, 0.0f, 0.35f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);
        ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(veh);
        superPunchCooldown_ = 0.25f;
    };

    // 1. Direct melee target check first.
    const Entity meleeTarget = PED::GET_MELEE_TARGET_FOR_PED(me);
    if (meleeTarget.valid() && meleeTarget != me && ENTITY::DOES_ENTITY_EXIST(meleeTarget) != FALSE) {
        const float d = Distance(mePos, FromV3(ENTITY::GET_ENTITY_COORDS(meleeTarget, TRUE)));
        if (d <= 3.6f && ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(meleeTarget, me, TRUE, FALSE) != FALSE) {
            if (ENTITY::IS_ENTITY_A_PED(meleeTarget) != FALSE && PED::IS_PED_A_PLAYER(meleeTarget) == FALSE) {
                launchPed(meleeTarget);
                return;
            }
            if (ENTITY::IS_ENTITY_A_VEHICLE(meleeTarget) != FALSE) {
                launchVehicle(meleeTarget);
                return;
            }
        }
    }

    // 2. Scan nearby peds for melee hit damage from player.
    bool launchedAny = false;
    (void)ScanManagedNearbyPeds(me, [&](const Entity& e) -> bool {
        if (e == me || PED::IS_PED_A_PLAYER(e) != FALSE) return true;
        const Vec3 pPos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
        if (Distance(mePos, pPos) > 4.0f) return true;
        if (ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(e, me, TRUE, FALSE) != FALSE) {
            launchPed(e);
            launchedAny = true;
            return false;
        }
        return true;
    });
    if (launchedAny) return;

    // 3. Punching vehicles! Trigger either on engine damage flag OR close forward melee swing.
    (void)ScanManagedNearbyVehicles(me, [&](const Entity& v) -> bool {
        if (v == myVeh) return true;
        const Vec3 vPos = FromV3(ENTITY::GET_ENTITY_COORDS(v, TRUE));
        const float d = Distance(mePos, vPos);
        if (d > 4.5f) return true;
        const bool damagedByMe = ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(v, me, TRUE, FALSE) != FALSE;
        const Vec3 toVeh = NormalizeOrDefault(vPos - mePos, fwd);
        const bool directPunch = swinging && (d <= 3.4f) && (Dot(toVeh, fwd) >= 0.68f);
        if (damagedByMe || directPunch) {
            launchVehicle(v);
            return false;
        }
        return true;
    });
}

// -----------------------------------------------------------------------------
// 5. Meteor Shower
// -----------------------------------------------------------------------------

void StarSandbox::SetMeteorShower(bool on) noexcept {
    meteorShowerActive = on;
    if (on) {
        meteorTimer_ = 0.25f;
        lastStatus_ = std::string("Meteor Shower: ON (") + MeteorIntensityLabel() + ")";
    } else {
        lastStatus_ = "Meteor Shower: OFF";
    }
}

void StarSandbox::StepMeteorIntensity(int delta) noexcept {
    const int next = ((meteorIntensity - 1 + delta) % 3 + 3) % 3 + 1;
    meteorIntensity = next;
    lastStatus_ = std::string("Meteor Intensity: ") + MeteorIntensityLabel();
}

const char* StarSandbox::MeteorIntensityLabel() const noexcept {
    switch (std::clamp(meteorIntensity, 1, 3)) {
    case 1:  return "Light";
    case 2:  return "Heavy";
    case 3:  return "Apocalyptic";
    default: return "Heavy";
    }
}

void StarSandbox::TickMeteorShower(const Ped& me, float dt) {
    // Settle in-flight meteor streaks into fiery ground impacts.
    for (size_t i = 0; i < pendingMeteors_.size();) {
        PendingMeteor& m = pendingMeteors_[i];
        m.remainSec -= dt;
        if (m.remainSec > 0.0f) {
            const float t = Clamp01(1.0f - (m.remainSec / std::max(0.05f, m.totalSec)));
            const Vec3 cur = m.startPos + (m.impactPos - m.startPos) * t;
            GRAPHICS::DRAW_LIGHT_WITH_RANGE(ToV3(cur), 255, 115, 25, 14.0f, 6.0f);
            ++i;
            continue;
        }
        const Vec3 hit = m.impactPos;
        pendingMeteors_.erase(pendingMeteors_.begin() + static_cast<ptrdiff_t>(i));
        FIRE::ADD_EXPLOSION(ToV3(hit), kMeteorExplosionType, 1.85f, TRUE, FALSE, 0.55f);
        FIRE::START_SCRIPT_FIRE(ToV3(hit), 0.0f, 0, 0.0f, 0);
    }

    if (!meteorShowerActive) return;

    meteorTimer_ -= dt;
    if (meteorTimer_ > 0.0f) return;
    meteorTimer_ = GetMeteorIntervalSec(meteorIntensity);

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    if (!IsPlausibleWorldPos(mePos)) return;

    const float angle = NextMeteorRand01() * kTwoPi;
    const float dist = 10.0f + NextMeteorRand01() * 35.0f; // 10m safe deadzone .. 45m outer radius
    Vec3 impact = ComputeMeteorSpawnPoint(mePos, angle, dist, 10.0f, 45.0f);
    float gz = mePos.z;
    if (ProbeGroundZ(impact.x, impact.y, mePos.z, gz)) {
        impact.z = gz + 0.35f;
    }

    // Slanted fiery sky streak down to impact point.
    const float slantAng = angle + 0.6f;
    const Vec3 skyStart{
        impact.x + std::cos(slantAng) * 24.0f,
        impact.y + std::sin(slantAng) * 24.0f,
        impact.z + 65.0f
    };

    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(
        ToV3(skyStart), ToV3(impact), 120, TRUE, kMeteorRocketWeaponHash,
        Entity{}, TRUE, 220.0f, FALSE);

    if (pendingMeteors_.size() < 16U) {
        pendingMeteors_.push_back({skyStart, impact, 0.22f, 0.22f});
    } else {
        FIRE::ADD_EXPLOSION(ToV3(impact), kMeteorExplosionType, 1.85f, TRUE, FALSE, 0.55f);
        FIRE::START_SCRIPT_FIRE(ToV3(impact), 0.0f, 0, 0.0f, 0);
    }
}

// -----------------------------------------------------------------------------
// 6. Telekinesis
// -----------------------------------------------------------------------------

void StarSandbox::SetTelekinesis(bool on) {
    telekinesisActive = on;
    if (!on) {
        ReleaseTelekinesis();
        lastStatus_ = "Telekinesis: OFF";
    } else {
        lastStatus_ = "Telekinesis: ON (E / RMB grab, LMB / F throw, Q/R/PgUp/PgDn dist)";
    }
}

void StarSandbox::AdjustTkThrowForce(float delta) noexcept {
    tkThrowForce = std::clamp(tkThrowForce + delta, 15.0f, 140.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Telekinesis Throw: %.0f m/s", tkThrowForce);
    lastStatus_ = buf;
}

void StarSandbox::AdjustTkDistance(float deltaMeters) noexcept {
    if (!std::isfinite(deltaMeters)) return;
    tkHoldDist = std::clamp(tkHoldDist + deltaMeters, 3.5f, 40.0f);
}

void StarSandbox::ReleaseTelekinesis() {
    if (tkTarget_.valid() && ENTITY::DOES_ENTITY_EXIST(tkTarget_) != FALSE) {
        ENTITY::SET_ENTITY_HAS_GRAVITY(tkTarget_, TRUE);
    }
    tkTarget_ = Entity{};
    tkHeldViaRmb_ = false;
    hud_.tkHolding = false;
    hud_.tkTargetIsVehicle = false;
    hud_.tkScreenValid = false;
}

Entity StarSandbox::AcquireTelekinesisTarget(
    const Ped& me,
    const Vehicle& myVeh,
    const Vec3& camPos,
    const BasisVectors& camBasis) const {
    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});

    // 1. Direct synchronous LOS raycast along crosshair.
    const Vec3 rayStart = camPos + fwd * 1.25f;
    const Vec3 rayEnd = camPos + fwd * 75.0f;
    const int probe = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(
        ToV3(rayStart), ToV3(rayEnd), -1, me, 7);
    alignas(16) uint64_t hit[2] = {};
    alignas(16) uint64_t endPos[2] = {};
    alignas(16) uint64_t normal[2] = {};
    alignas(16) uint64_t hitEntRaw[2] = {};
    const Hash status = SHAPETEST::GET_SHAPE_TEST_RESULT(
        probe,
        reinterpret_cast<Any>(hit),
        reinterpret_cast<Any>(endPos),
        reinterpret_cast<Any>(normal),
        reinterpret_cast<Any>(hitEntRaw),
        FALSE);
    if (status == 2u && (hit[0] & 0xFFULL) != 0ULL) {
        const Entity hitEnt{hitEntRaw[0], hitEntRaw[1]};
        if (hitEnt.valid() && hitEnt != me && hitEnt != myVeh &&
            ENTITY::DOES_ENTITY_EXIST(hitEnt) != FALSE) {
            const bool isPed = (ENTITY::IS_ENTITY_A_PED(hitEnt) != FALSE) &&
                               (PED::IS_PED_A_PLAYER(hitEnt) == FALSE);
            const bool isVeh = (ENTITY::IS_ENTITY_A_VEHICLE(hitEnt) != FALSE);
            if (isPed || isVeh) {
                return hitEnt;
            }
        }
    }

    // 2. Fallback angular cone check over nearby vehicles & peds.
    std::vector<Entity> ents;
    std::vector<ConeCandidate> cands;
    ents.reserve(48);
    cands.reserve(48);

    (void)ScanManagedNearbyVehicles(me, [&](const Entity& v) -> bool {
        if (ents.size() >= 64U) return false;
        if (v == myVeh) return true;
        ents.push_back(v);
        cands.push_back({FromV3(ENTITY::GET_ENTITY_COORDS(v, TRUE)), 1.15f});
        return true;
    });
    (void)ScanManagedNearbyPeds(me, [&](const Entity& p) -> bool {
        if (ents.size() >= 64U) return false;
        if (p == me || PED::IS_PED_A_PLAYER(p) != FALSE) return true;
        ents.push_back(p);
        cands.push_back({FromV3(ENTITY::GET_ENTITY_COORDS(p, TRUE)) + Vec3{0.0f, 0.0f, 0.35f}, 1.0f});
        return true;
    });

    const int best = SelectClosestConeCandidate(camPos, fwd, cands.data(), cands.size(), 60.0f, 14.0f);
    return (best >= 0 && static_cast<size_t>(best) < ents.size()) ? ents[static_cast<size_t>(best)] : Entity{};
}

void StarSandbox::TickTelekinesis(
    const Ped& me,
    const Vehicle& myVeh,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    bool menuOpen,
    bool noClip,
    float dt) {
    if (tkActionCooldown_ > 0.0f) tkActionCooldown_ -= dt;

    if (!telekinesisActive || noClip) {
        if (tkTarget_.valid()) ReleaseTelekinesis();
        tkPrevToggleDown_ = false;
        tkPrevThrowDown_ = false;
        return;
    }

    if (tkTarget_.valid() && ENTITY::DOES_ENTITY_EXIST(tkTarget_) == FALSE) {
        ReleaseTelekinesis();
    }

    VhPad pad{};
    const bool hasPad = PollViceHookPad(pad);
    const bool padRbY = hasPad && ((pad.buttons & 0x0200U) != 0U) && ((pad.buttons & 0x8000U) != 0U);
    const bool rmbDown = !menuOpen && ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
    const bool toggleDown = !menuOpen && (((GetAsyncKeyState('E') & 0x8000) != 0) || padRbY);
    const bool togglePressed = toggleDown && !tkPrevToggleDown_;
    tkPrevToggleDown_ = toggleDown;

    const bool throwDown = !menuOpen && (
        ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
        ((GetAsyncKeyState('F') & 0x8000) != 0) ||
        (hasPad && pad.rightTrigger > 160));
    const bool throwPressed = throwDown && !tkPrevThrowDown_;
    tkPrevThrowDown_ = throwDown;

    // Handle grab / release transitions.
    if (!tkTarget_.valid()) {
        if (tkActionCooldown_ <= 0.0f && (togglePressed || rmbDown)) {
            const Entity picked = AcquireTelekinesisTarget(me, myVeh, camPos, camBasis);
            if (picked.valid()) {
                tkTarget_ = picked;
                tkHeldViaRmb_ = rmbDown && !togglePressed;
                tkActionCooldown_ = 0.20f;
                const Vec3 tPos = FromV3(ENTITY::GET_ENTITY_COORDS(tkTarget_, TRUE));
                tkHoldDist = std::clamp(Distance(camPos, tPos), 4.5f, 28.0f);
                ENTITY::SET_ENTITY_HAS_GRAVITY(tkTarget_, FALSE);
                if (ENTITY::IS_ENTITY_A_PED(tkTarget_) != FALSE) {
                    PED::SET_PED_CAN_RAGDOLL(tkTarget_, TRUE);
                    PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(tkTarget_, 0xFFFFFFFFU);
                }
                lastStatus_ = (ENTITY::IS_ENTITY_A_VEHICLE(tkTarget_) != FALSE)
                                  ? "Telekinesis: Locked Vehicle"
                                  : "Telekinesis: Locked Ped";
            }
        }
    } else {
        if (togglePressed || (tkHeldViaRmb_ && !rmbDown)) {
            ReleaseTelekinesis();
            tkActionCooldown_ = 0.18f;
            lastStatus_ = "Telekinesis: Dropped";
            return;
        }
        if (throwPressed) {
            const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
            const float throwSpeed = std::clamp(tkThrowForce, 15.0f, 140.0f);
            const Vec3 vel = fwd * throwSpeed + Vec3{0.0f, 0.0f, 4.0f};
            ENTITY::SET_ENTITY_HAS_GRAVITY(tkTarget_, TRUE);
            ENTITY::SET_ENTITY_VELOCITY(tkTarget_, ToV3(vel));
            ENTITY::APPLY_FORCE_TO_ENTITY(
                tkTarget_, 1, ToV3(vel * 0.45f), Vector3{0.0f, 0.0f, 0.25f, 0.0f},
                0, FALSE, TRUE, TRUE, FALSE, TRUE);
            tkTarget_ = Entity{};
            tkHeldViaRmb_ = false;
            hud_.tkHolding = false;
            hud_.tkTargetIsVehicle = false;
            hud_.tkScreenValid = false;
            tkActionCooldown_ = 0.28f;
            lastStatus_ = "Telekinesis: Launched!";
            return;
        }
    }

    if (!tkTarget_.valid()) {
        hud_.tkHolding = false;
        hud_.tkScreenValid = false;
        return;
    }

    // Distance adjustments while levitating (PageUp/R farther, PageDown/Q closer, or pad D-Pad).
    if (!menuOpen) {
        const float distRate = 14.0f * dt;
        const bool pushOut =
            ((GetAsyncKeyState(VK_PRIOR) & 0x8000) != 0) ||
            ((GetAsyncKeyState('R') & 0x8000) != 0) ||
            (hasPad && ((pad.buttons & 0x0001U) != 0U));
        const bool pullIn =
            ((GetAsyncKeyState(VK_NEXT) & 0x8000) != 0) ||
            ((GetAsyncKeyState('Q') & 0x8000) != 0) ||
            (hasPad && ((pad.buttons & 0x0002U) != 0U));
        if (pushOut) AdjustTkDistance(+distRate);
        if (pullIn)  AdjustTkDistance(-distRate);
    }

    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
    const Vec3 curPos = FromV3(ENTITY::GET_ENTITY_COORDS(tkTarget_, TRUE));
    const Vec3 desiredPos = camPos + fwd * tkHoldDist;
    const Vec3 vel = ComputeTelekinesisVelocity(curPos, desiredPos, dt, 42.0f);
    ENTITY::SET_ENTITY_VELOCITY(tkTarget_, ToV3(vel));

    GRAPHICS::DRAW_LIGHT_WITH_RANGE(ToV3(curPos), 75, 220, 255, 5.5f, 3.5f);

    hud_.tkHolding = true;
    hud_.tkTargetIsVehicle = (ENTITY::IS_ENTITY_A_VEHICLE(tkTarget_) != FALSE);
    hud_.tkHoldDist = tkHoldDist;
    UpdateProjection(curPos, camPos, camBasis, camFovDeg, hud_.tkScreenValid, hud_.tkSx, hud_.tkSy);
}

// -----------------------------------------------------------------------------
// Master Tick
// -----------------------------------------------------------------------------

void StarSandbox::Tick(
    const Ped& me,
    const Vehicle& myVeh,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    bool menuOpen,
    bool noClip,
    float dtSeconds) {
    // Zero native calls when everything is idle (matches OverlayTests closed-menu budget).
    if (!AnyActive() && pendingMeteors_.empty() && !tkTarget_.valid()) {
        hud_.tornadoActive = false;
        hud_.tornadoScreenValid = false;
        hud_.blackHoleActive = false;
        hud_.blackHoleScreenValid = false;
        hud_.tkHolding = false;
        hud_.tkScreenValid = false;
        return;
    }

    const float dt = (std::isfinite(dtSeconds) && dtSeconds > 0.0f)
                         ? std::min(dtSeconds, 0.1f)
                         : (1.0f / 60.0f);

    if (!IsPedAliveSafe(me)) {
        if (tkTarget_.valid()) ReleaseTelekinesis();
        return;
    }

    TickTornado(me, myVeh, camPos, camBasis, camFovDeg, dt);
    TickBlackHole(me, myVeh, camPos, camBasis, camFovDeg, dt);
    TickVehicleGun(me, camPos, camBasis, dt);
    TickSuperPunch(me, myVeh, camBasis, menuOpen, dt);
    TickMeteorShower(me, dt);
    TickTelekinesis(me, myVeh, camPos, camBasis, camFovDeg, menuOpen, noClip, dt);
}

} // namespace gta6
