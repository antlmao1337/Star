#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace gta6 {

// Coordinate system (verified against game_scarlett_master.exe):
//   - Right-handed, Z-up world space (RAGE standard; confirmed via UnpackWorldPos 0x144DC3790
//     where cellX/cellY scale X and Y by 32.0f and Z scale is 0.0f).
//   - Entity / camera rotation matrices store 3 aligned Vec3V basis rows:
//       +0x00 = Right, +0x10 = Forward, +0x20 = Up.
//   - Angles in radians internally; velocities in meters/second.

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
};

struct alignas(16) PackedWorldPos {
    float localX = 0.0f;
    float localY = 0.0f;
    float localZ = 0.0f;
    int16_t cellX = 0;
    int16_t cellY = 0;
};
static_assert(sizeof(PackedWorldPos) == 16, "PackedWorldPos must be 16 bytes");

struct BasisVectors {
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 forward{0.0f, 1.0f, 0.0f};
    Vec3 up{0.0f, 0.0f, 1.0f};
};

inline bool IsFiniteVec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsPlausibleWorldPos(const Vec3& v) noexcept {
    if (!IsFiniteVec3(v)) return false;
    // Reject absurd coordinates (beyond +/- 50 km horizontally or +/- 15 km vertically).
    return std::fabs(v.x) <= 50000.0f &&
           std::fabs(v.y) <= 50000.0f &&
           v.z >= -5000.0f && v.z <= 15000.0f;
}

inline float Dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float LengthSq(const Vec3& v) noexcept {
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline float Length(const Vec3& v) noexcept {
    return std::sqrt(LengthSq(v));
}

inline float Distance(const Vec3& a, const Vec3& b) noexcept {
    return Length(a - b);
}

inline Vec3 NormalizeOrDefault(const Vec3& v, const Vec3& fallback) noexcept {
    if (!IsFiniteVec3(v)) return fallback;
    const float lenSq = LengthSq(v);
    if (lenSq < 1e-8f) return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return v * invLen;
}

inline bool IsPlausibleBasis(const BasisVectors& b) noexcept {
    if (!IsFiniteVec3(b.right) || !IsFiniteVec3(b.forward) || !IsFiniteVec3(b.up)) return false;
    const float rLen = LengthSq(b.right);
    const float fLen = LengthSq(b.forward);
    return (rLen > 0.25f && rLen < 4.0f) && (fLen > 0.25f && fLen < 4.0f);
}

// Verified exact match to UnpackWorldPos at 0x144DC3790 with scale (32, 32, 0, 0) at 0x146159C90.
inline Vec3 UnpackWorldPos(const PackedWorldPos& p, float cellSizeXY = 32.0f) noexcept {
    return {
        p.localX + static_cast<float>(p.cellX) * cellSizeXY,
        p.localY + static_cast<float>(p.cellY) * cellSizeXY,
        p.localZ
    };
}

// Verified exact match to PackWorldPos at 0x143C25DEF..0x143C25E3B (vroundps mode 3 = trunc toward 0).
inline PackedWorldPos PackWorldPos(const Vec3& world, float cellSizeXY = 32.0f) noexcept {
    const float rawCellX = std::trunc(world.x / cellSizeXY);
    const float rawCellY = std::trunc(world.y / cellSizeXY);
    const auto clampI16 = [](float v) -> int16_t {
        if (v > static_cast<float>(std::numeric_limits<int16_t>::max())) {
            return std::numeric_limits<int16_t>::max();
        }
        if (v < static_cast<float>(std::numeric_limits<int16_t>::min())) {
            return std::numeric_limits<int16_t>::min();
        }
        return static_cast<int16_t>(v);
    };
    const int16_t cx = clampI16(rawCellX);
    const int16_t cy = clampI16(rawCellY);
    PackedWorldPos out{};
    out.localX = world.x - static_cast<float>(cx) * cellSizeXY;
    out.localY = world.y - static_cast<float>(cy) * cellSizeXY;
    out.localZ = world.z;
    out.cellX = cx;
    out.cellY = cy;
    return out;
}

// Verified exact match to phCollider::SetInstanceMatrix at 0x1403B376F..0x1403B379D:
//   phCollider+0xC0 stores PackedWorldPos(instPos + R * localCOM), where localCOM = [collider+0x140].
inline Vec3 ComputeColliderWorldPos(
    const Vec3& instWorldPos,
    const BasisVectors& pedBasis,
    const Vec3& localCom) noexcept {
    if (!IsPlausibleWorldPos(instWorldPos)) return instWorldPos;
    if (!IsPlausibleBasis(pedBasis) || !IsFiniteVec3(localCom)) return instWorldPos;
    if (LengthSq(localCom) > 100.0f) return instWorldPos;

    const Vec3 comWorld =
        instWorldPos +
        pedBasis.right * localCom.x +
        pedBasis.forward * localCom.y +
        pedBasis.up * localCom.z;
    return IsPlausibleWorldPos(comWorld) ? comWorld : instWorldPos;
}

struct NoClipInput {
    bool forward = false;
    bool backward = false;
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool fast = false;
    bool slow = false;
};

struct NoClipConfig {
    float baseSpeedMps = 18.0f;
    float fastMultiplier = 3.2f;
    float slowMultiplier = 0.25f;
    float maxDeltaSeconds = 0.05f;
};

// Pure camera-relative flight step. Forward/backward moves along full 3D camera forward
// (so looking up/down lets you fly smoothly through terrain/buildings), strafe moves along
// camera right, and Space/Ctrl move strictly along world +Z/-Z.
inline Vec3 IntegrateNoClipStep(
    const Vec3& currentPos,
    const BasisVectors& camBasis,
    const NoClipInput& input,
    float dtSeconds,
    const NoClipConfig& cfg = {}) noexcept {
    if (!IsPlausibleWorldPos(currentPos)) return currentPos;
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0f) return currentPos;

    const float dt = (dtSeconds > cfg.maxDeltaSeconds) ? cfg.maxDeltaSeconds : dtSeconds;
    const Vec3 fwd = NormalizeOrDefault(camBasis.forward, {0.0f, 1.0f, 0.0f});
    const Vec3 rgt = NormalizeOrDefault(camBasis.right, {1.0f, 0.0f, 0.0f});

    Vec3 dir{0.0f, 0.0f, 0.0f};
    if (input.forward)  dir = dir + fwd;
    if (input.backward) dir = dir - fwd;
    if (input.right)    dir = dir + rgt;
    if (input.left)     dir = dir - rgt;
    if (input.up)       dir.z += 1.0f;
    if (input.down)     dir.z -= 1.0f;

    const float dirLenSq = LengthSq(dir);
    if (dirLenSq < 1e-6f) return currentPos;

    float speed = cfg.baseSpeedMps;
    if (input.fast && !input.slow) speed *= cfg.fastMultiplier;
    else if (input.slow && !input.fast) speed *= cfg.slowMultiplier;

    const Vec3 step = (dir * (1.0f / std::sqrt(dirLenSq))) * (speed * dt);
    const Vec3 next = currentPos + step;
    return IsPlausibleWorldPos(next) ? next : currentPos;
}

// Compute a safe side-by-side landing position for the partner when exiting NoClip,
// flattened onto the horizontal plane so the partner does not spawn embedded in the player.
inline Vec3 ComputePartnerLandingPos(
    const Vec3& landingPos,
    const BasisVectors& basis,
    float sideOffsetMeters = 1.6f,
    float zLiftMeters = 0.25f) noexcept {
    Vec3 horizRight{basis.right.x, basis.right.y, 0.0f};
    horizRight = NormalizeOrDefault(horizRight, {1.0f, 0.0f, 0.0f});
    const Vec3 candidate{
        landingPos.x + horizRight.x * sideOffsetMeters,
        landingPos.y + horizRight.y * sideOffsetMeters,
        landingPos.z + zLiftMeters
    };
    return IsPlausibleWorldPos(candidate) ? candidate : landingPos;
}

// Clamps requested vertical FOV to the safe ultra-wide range supported by FocalLengthToFov
// (verified engine clamp at 0x140FBCEC4 / 0x14616C900 is [1.0, 130.0] degrees).
inline float ClampFovDegrees(float fovDegrees) noexcept {
    if (!std::isfinite(fovDegrees)) return 90.0f;
    if (fovDegrees < 45.0f) return 45.0f;
    if (fovDegrees > 130.0f) return 130.0f;
    return fovDegrees;
}

// Builds the 10-byte x64 override for FocalLengthToFov (GAME_BASE + 0x00FBCF70):
//   B8 <imm32>        mov eax, floatBits(fov)
//   66 0F 6E C0       movd xmm0, eax
//   C3                ret
inline std::array<uint8_t, 10> BuildFovOverridePatchBytes(float fovDegrees) noexcept {
    const float clamped = ClampFovDegrees(fovDegrees);
    const uint32_t bits = std::bit_cast<uint32_t>(clamped);
    std::array<uint8_t, 10> patch{};
    patch[0] = 0xB8;
    std::memcpy(&patch[1], &bits, sizeof(bits));
    patch[5] = 0x66;
    patch[6] = 0x0F;
    patch[7] = 0x6E;
    patch[8] = 0xC0;
    patch[9] = 0xC3;
    return patch;
}

// Computes safe landing coordinates from a map waypoint:
//   - If the waypoint carries a real raycasted ground Z (|Z| > 0.05 and within [-200, 2500]),
//     lifts slightly (+1.5m) above ground so the ped never spawns clipped into terrain.
//   - If the waypoint is flat (Z == 0), uses a safe drop altitude (45m) paired with landing-grace
//     GodMode so the player settles gently onto terrain without damage.
inline Vec3 ComputeMapTeleportTarget(const Vec3& rawWaypoint, bool hasValidZ) noexcept {
    Vec3 dest = rawWaypoint;
    if (hasValidZ && std::isfinite(rawWaypoint.z) &&
        std::fabs(rawWaypoint.z) > 0.05f &&
        rawWaypoint.z >= -200.0f && rawWaypoint.z <= 2500.0f) {
        dest.z = rawWaypoint.z + 1.5f;
    } else {
        dest.z = 45.0f;
    }
    return dest;
}

inline float Clamp01(float t) noexcept {
    if (!std::isfinite(t) || t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t;
}

inline float EaseOutCubic(float t) noexcept {
    const float u = 1.0f - Clamp01(t);
    return 1.0f - u * u * u;
}

// -----------------------------------------------------------------------------
// Silent Aim pure math (unit-tested offline)
// -----------------------------------------------------------------------------

inline float WrapHeading360(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float r = std::fmod(deg, 360.0f);
    if (r < 0.0f) r += 360.0f;
    if (r >= 360.0f) r -= 360.0f;
    return r;
}

// Returns the 3D cone angle (in degrees, [0, 180]) between camera forward and targetPos.
inline float SilentAimAngleDeg(const Vec3& camPos, const Vec3& camFwd, const Vec3& targetPos) noexcept {
    if (!IsFiniteVec3(camPos) || !IsFiniteVec3(camFwd) || !IsFiniteVec3(targetPos)) return 180.0f;
    const Vec3 delta = targetPos - camPos;
    const float dist = Length(delta);
    const float fwdLen = Length(camFwd);
    if (dist < 0.05f || fwdLen < 1e-4f) return 180.0f;
    const float c = std::clamp(Dot(delta, camFwd) / (dist * fwdLen), -1.0f, 1.0f);
    return std::acos(c) * 57.29577951308232f;
}

// Converts a Silent Aim angular cone radius (degrees) into normalized screen-height
// radius (fraction of viewport height, [0.01, 0.48]) matching the active vertical FOV.
inline float SilentAimScreenRadiusY(float silentFovDeg, float camVertFovDeg) noexcept {
    constexpr float kDegToRad = 0.017453292519943295f;
    const float sFov = std::isfinite(silentFovDeg) ? std::clamp(silentFovDeg, 1.0f, 45.0f) : 12.0f;
    const float cFov = (std::isfinite(camVertFovDeg) && camVertFovDeg > 10.0f && camVertFovDeg < 150.0f)
                           ? camVertFovDeg
                           : 55.0f;
    const float denom = std::tan(cFov * 0.5f * kDegToRad);
    if (denom <= 1e-4f) return 0.12f;
    const float r = 0.5f * std::tan(sFov * kDegToRad) / denom;
    return std::clamp(r, 0.012f, 0.48f);
}

// Returns ped-local (right, forward, up) aim offsets for Silent Aim hitbox selection:
//   part 0 = Head, 1 = Chest, 2 = Arms (left/right), 3 = Legs (left/right).
inline int GetSilentAimLocalOffsets(int part, Vec3 outOffsets[2]) noexcept {
    switch (part) {
    case 0: // Head (verified 1.0.2.1 head height above ped origin)
        outOffsets[0] = {0.0f, 0.0f, 0.62f};
        return 1;
    case 1: // Chest (verified 1.0.2.1 chest height above ped origin)
        outOffsets[0] = {0.0f, 0.0f, 0.22f};
        return 1;
    case 2: // Arms (left and right upper arm in ped-local coordinates)
        outOffsets[0] = {-0.26f, 0.04f, 0.28f};
        outOffsets[1] = {+0.26f, 0.04f, 0.28f};
        return 2;
    case 3: // Legs (left and right thigh/knee in ped-local coordinates)
        outOffsets[0] = {-0.14f, 0.02f, -0.42f};
        outOffsets[1] = {+0.14f, 0.02f, -0.42f};
        return 2;
    default:
        outOffsets[0] = {0.0f, 0.0f, 0.22f};
        return 1;
    }
}

// -----------------------------------------------------------------------------
// Fight Club MMA pure math (unit-tested offline)
// -----------------------------------------------------------------------------

struct FightClubVenue {
    Vec3 center{};
    float radius = 3.0f;
};

// Verified coordinates & ring radii from FightClubVI 0.3.13 venues.txt:
//   The Cage (-1169.4, 1236.3, 4.185, r=3.5), B.A.M. Backyard (-2822.0, -3345.5, 5.4, r=3.0),
//   Under the Causeway (305.6, -1510.1, 1.4, r=3.0).
inline std::optional<FightClubVenue> FindFightClubVenue(const Vec3& pos, float marginMeters = 12.0f) noexcept {
    if (!IsFiniteVec3(pos) || !std::isfinite(marginMeters) || marginMeters < 0.0f) return std::nullopt;
    static constexpr FightClubVenue kVenues[3] = {
        {{-1169.4f,  1236.3f, 4.185f}, 3.5f},
        {{-2822.0f, -3345.5f, 5.400f}, 3.0f},
        {{  305.6f, -1510.1f, 1.400f}, 3.0f}
    };
    for (const FightClubVenue& v : kVenues) {
        if (Distance(pos, v.center) <= v.radius + marginMeters) return v;
    }
    return std::nullopt;
}

inline bool IsNearFightClubVenue(const Vec3& pos, float radiusMeters = 30.0f) noexcept {
    if (!IsFiniteVec3(pos) || !std::isfinite(radiusMeters) || radiusMeters <= 0.0f) return false;
    static constexpr Vec3 kVenues[3] = {
        {-1169.4f,  1236.3f, 4.185f},
        {-2822.0f, -3345.5f, 5.400f},
        {  305.6f, -1510.1f, 1.400f}
    };
    for (const Vec3& v : kVenues) {
        if (Distance(pos, v) <= radiusMeters) return true;
    }
    return false;
}

// Selects a verified GTA VI 1.0.2.1 CActionResult hash (confirmed live in g_ActionManager
// at GAME_BASE + 0xABB6490) matching the attacker's angle relative to targetHeadingDeg:
//   moveKind 0 = Clinch/Mount, 1 = Takedown, 2 = Choke Entry, 3 = In-Grapple Finisher.
inline uint32_t SelectDirectionalGrappleAction(
    const Vec3& attackerPos,
    const Vec3& targetPos,
    float targetHeadingDeg,
    int moveKind) noexcept {
    constexpr float kDegToRadLocal = 0.017453292519943295f;
    const float rad = WrapHeading360(targetHeadingDeg) * kDegToRadLocal;
    // RAGE heading 0 deg = +Y (north), 90 deg = -X (west).
    const Vec3 tFwd{-std::sin(rad), std::cos(rad), 0.0f};
    const Vec3 tRight{std::cos(rad), std::sin(rad), 0.0f};
    const Vec3 toAttacker = NormalizeOrDefault(
        {attackerPos.x - targetPos.x, attackerPos.y - targetPos.y, 0.0f}, tFwd);
    const float frontDot = Dot(toAttacker, tFwd);
    const float rightDot = Dot(toAttacker, tRight);

    switch (moveKind) {
    case 0: // Standing clinch / mount grapple
        if (frontDot >= 0.5f)  return 0xD3002C88U; // AR_GRAPPLE_MOUNT_STANDING_FROM_FRONT
        if (frontDot <= -0.5f) return 0xCB147BECU; // AR_GRAPPLE_MOUNT_STANDING_FROM_BACK
        return (rightDot >= 0.0f) ? 0xB9315350U    // AR_GRAPPLE_MOUNT_STANDING_FROM_RIGHT
                                  : 0x5729CA1EU;   // AR_GRAPPLE_MOUNT_STANDING_FROM_LEFT
    case 1: // Standing takedown
        return (frontDot <= -0.35f) ? 0x7D365047U  // AR_TAKEDOWN_REAR
                                    : 0x67FA33F0U; // AR_TAKEDOWN_FRONT
    case 2: // Choke / rear control entry
        return (frontDot <= -0.35f) ? 0x5B29E50EU  // AR_GRAPPLE_BACK_FROM_BACK
                                    : 0xD3002C88U; // AR_GRAPPLE_MOUNT_STANDING_FROM_FRONT
    case 3: // Active grapple finisher / heavy KO
        return (frontDot <= -0.35f) ? 0xD665CDEFU  // AR_GRAPPLE_BACK_TAKEDOWN
                                    : 0xDF8031E7U; // AR_GRAPPLE_HEAVY_KO
    default:
        return 0xD3002C88U;
    }
}

struct MmaDifficultyTuning {
    float oppHpScale = 1.45f;
    float aiMeleeDmgMult = 2.05f;
    int takedownDmg = 12;
    int groundPoundDmg = 11;
    float chokeSeconds = 4.5f;
    float chokeCounterDps = 4.5f;
    float aiGrappleBaseSec = 4.4f;
    int aiGroundStrikeDmg = 16;
};

inline MmaDifficultyTuning GetMmaDifficultyTuning(int diff) noexcept {
    switch (diff) {
    case 0: // Normal
        return {1.00f, 1.35f, 18, 15, 3.6f, 2.5f, 6.2f, 10};
    case 1: // Hard (default)
        return {1.45f, 2.05f, 12, 11, 4.5f, 4.5f, 4.4f, 16};
    case 2: // UFC Champ
        return {1.90f, 2.75f,  9,  8, 5.4f, 6.5f, 3.1f, 22};
    default:
        return {1.45f, 2.05f, 12, 11, 4.5f, 4.5f, 4.4f, 16};
    }
}

// Tight, downward-biased takedown impulse so the opponent drops cleanly onto the mat
// right in front of you instead of sliding across the ring.
inline Vec3 ComputeTakedownImpulse(const Vec3& attackerPos, const Vec3& targetPos) noexcept {
    Vec3 horiz{targetPos.x - attackerPos.x, targetPos.y - attackerPos.y, 0.0f};
    horiz = NormalizeOrDefault(horiz, {0.0f, 1.0f, 0.0f});
    return {horiz.x * 4.2f, horiz.y * 4.2f, -5.8f};
}

// Smoothly nudges a fighter wedged on ring ropes/corners back toward ring center while preserving Z.
inline Vec3 ComputeRingCenterNudge(
    const Vec3& pedPos,
    const FightClubVenue& venue,
    float stepMeters = 0.80f) noexcept {
    if (!IsPlausibleWorldPos(pedPos) || !IsPlausibleWorldPos(venue.center)) return pedPos;
    const Vec3 toCenter{venue.center.x - pedPos.x, venue.center.y - pedPos.y, 0.0f};
    const float dist = Length(toCenter);
    if (dist <= 0.5f) return pedPos;
    const float step = std::min(std::max(0.1f, stepMeters), dist - 0.45f);
    const Vec3 dir = toCenter * (1.0f / dist);
    return {pedPos.x + dir.x * step, pedPos.y + dir.y * step, pedPos.z};
}

// Gently steps a spectator ped that clipped inside the Fight Club ropes back outside the perimeter.
inline Vec3 ComputeCrowdPushOut(
    const Vec3& pedPos,
    const FightClubVenue& venue,
    float padMeters = 0.65f) noexcept {
    if (!IsPlausibleWorldPos(pedPos) || !IsPlausibleWorldPos(venue.center)) return pedPos;
    const Vec3 fromCenter{pedPos.x - venue.center.x, pedPos.y - venue.center.y, 0.0f};
    const float dist = Length(fromCenter);
    const float targetDist = venue.radius + std::max(0.25f, padMeters);
    if (dist >= targetDist) return pedPos;
    const Vec3 dir = (dist > 1e-3f) ? (fromCenter * (1.0f / dist)) : Vec3{1.0f, 0.0f, 0.0f};
    return {venue.center.x + dir.x * targetDist, venue.center.y + dir.y * targetDist, pedPos.z};
}

// Keeps an early takedown from ending a Fight Club bout on the first slam so it flows
// cleanly into Ground-and-Pound or a Choke finish; if the opponent is already hurt (<=35% HP),
// the slam can finish them cleanly.
inline int ComputeTakedownPostHp(int targetHp, int targetMaxHp, int slamDmg) noexcept {
    if (targetHp <= 0) return 0;
    const int dmg = std::max(0, slamDmg);
    int next = (targetHp > dmg) ? (targetHp - dmg) : 0;
    if (targetMaxHp > 0 && targetHp * 100 > targetMaxHp * 35) {
        const int floorHp = std::max(25, (targetMaxHp * 25) / 100);
        if (next < floorHp) next = floorHp;
    }
    return next;
}

inline int ComputeGroundPoundPostHp(int targetHp, int strikeDmg) noexcept {
    if (targetHp <= 0) return 0;
    const int dmg = std::max(0, strikeDmg);
    return (targetHp > dmg) ? (targetHp - dmg) : 0;
}

inline float AdvanceChokeProgress(float curProgress, float dtSec, bool holding, float holdSeconds = 3.2f) noexcept {
    const float cur = Clamp01(curProgress);
    const float dt = (std::isfinite(dtSec) && dtSec > 0.0f) ? std::min(dtSec, 0.1f) : 0.0f;
    if (holding) {
        const float rate = (std::isfinite(holdSeconds) && holdSeconds > 0.2f) ? (1.0f / holdSeconds) : 0.3125f;
        return Clamp01(cur + dt * rate);
    }
    return Clamp01(cur - dt * 0.45f);
}

// -----------------------------------------------------------------------------
// Criminal Profile & Character Stats pure math (verified against 0x1451ccc70)
// -----------------------------------------------------------------------------

struct CriminalProfileThresholds {
    float minScore = -100.0f;
    float maxScore = 100.0f;
    int32_t t2 = -80; // Irredeemable upper threshold (rank 2)
    int32_t t4 = -55; // Psycho upper threshold (rank 4)
    int32_t t5 = -30; // Violent upper threshold (rank 5)
    bool hasLiveCfg = false;
};

// Exact MurmurHash3 fmix32 used by GTA VI's Swiss hash table in RankClassifier (0x1451cccdd).
inline uint32_t MurmurMix32(uint32_t k) noexcept {
    k ^= k >> 16;
    k *= 0x85EBCA6BU;
    k ^= k >> 13;
    k *= 0xC2B2AE35U;
    k ^= k >> 16;
    return k;
}

// Matches RankClassifier (0x1451ccc70): returns engine rank enum 2 (Irredeemable),
// 4 (Psycho), 5 (Violent), or 7 (Hardened/Professional; >=0 is top Professional).
inline int ClassifyCriminalProfileRank(float score, const CriminalProfileThresholds& cfg) noexcept {
    if (!std::isfinite(score)) return 7;
    if (score >= 0.0f) return 7;
    if (score <= static_cast<float>(cfg.t2)) return 2;
    if (score <= static_cast<float>(cfg.t4)) return 4;
    if (score <= static_cast<float>(cfg.t5)) return 5;
    return 7;
}

// Computes a clean target Criminal Profile score for preset 0..4 using live game thresholds:
//   0 = Professional, 1 = Hardened, 2 = Violent, 3 = Psycho, 4 = Irredeemable.
inline float ComputeCriminalProfilePresetScore(int preset, const CriminalProfileThresholds& cfg) noexcept {
    const float lo = (std::isfinite(cfg.minScore) && cfg.minScore < cfg.maxScore) ? cfg.minScore : -100.0f;
    const float hi = (std::isfinite(cfg.maxScore) && cfg.maxScore > lo) ? cfg.maxScore : 100.0f;
    float target = 0.0f;
    switch (preset) {
    case 0: // Professional (top clean rank, strictly >= 0 when maxScore allows)
        target = (hi > 0.0f) ? hi : 0.0f;
        break;
    case 1: // Hardened (upper clean negative band between t5 and 0)
        target = (cfg.t5 < 0) ? (static_cast<float>(cfg.t5) * 0.5f) : -12.0f;
        break;
    case 2: // Violent (midpoint of rank 5 band: (t4, t5])
        target = (cfg.t4 < cfg.t5) ? (0.5f * static_cast<float>(cfg.t4 + cfg.t5)) : -42.0f;
        break;
    case 3: // Psycho (midpoint of rank 4 band: (t2, t4])
        target = (cfg.t2 < cfg.t4) ? (0.5f * static_cast<float>(cfg.t2 + cfg.t4)) : -68.0f;
        break;
    case 4: // Irredeemable (strictly <= t2 -> rank 2)
        target = std::min(lo, static_cast<float>(cfg.t2) - 10.0f);
        break;
    default:
        target = hi;
        break;
    }
    return std::clamp(target, lo, hi);
}

inline int ClampCharacterStatRank(int value, int minVal = 0, int maxVal = 100) noexcept {
    if (minVal > maxVal) return minVal;
    return std::clamp(value, minVal, maxVal);
}

// -----------------------------------------------------------------------------
// Obfuscated health entry decode/encode
// Verified directly against:
//   0x1454130C0 (ComputeCurrentHealth, +0x04 / +0x08)
//   0x1454131F0 (ComputeMaxHealth,     +0x0C / +0x10)
//   0x141A78CF0 (EncodeFracEntry,      +0x1C / +0x20)
// -----------------------------------------------------------------------------

inline float DecodeHealthCurrent(uint32_t encodedVal, uint32_t rawKey) noexcept {
    const uint32_t key = std::rotr(rawKey, 0x12);
    uint32_t v = encodedVal ^ key;
    v = std::rotr(v, 16);
    v = std::rotl(v, static_cast<int>((key & 0x0FU) + 2U));
    v = ~v;
    return std::bit_cast<float>(v);
}

inline uint32_t EncodeHealthCurrent(float value, uint32_t rawKey) noexcept {
    const uint32_t key = std::rotr(rawKey, 0x12);
    uint32_t v = ~std::bit_cast<uint32_t>(value);
    v = std::rotr(v, static_cast<int>((key & 0x0FU) + 2U));
    v = std::rotl(v, 16);
    return v ^ key;
}

inline float DecodeHealthMax(uint32_t encodedVal, uint32_t rawKey) noexcept {
    const uint32_t key = std::rotr(rawKey, 0x12);
    uint32_t v = encodedVal ^ key;
    v = std::rotl(v, static_cast<int>((key & 0x0FU) + 3U));
    v = std::rotr(v, 16);
    v = ~v;
    return std::bit_cast<float>(v);
}

inline float DecodeHealthFrac(uint32_t encodedVal, uint32_t rawKey) noexcept {
    const uint32_t key = std::rotr(rawKey, 0x11);
    uint32_t v = encodedVal ^ key;
    v = std::rotl(v, static_cast<int>((key & 0x0FU) + 5U));
    v = std::rotr(v, 16);
    v = ~v;
    return std::bit_cast<float>(v);
}

inline uint32_t EncodeHealthFrac(float value, uint32_t rawKey) noexcept {
    const uint32_t key = std::rotr(rawKey, 0x11);
    uint32_t v = ~std::bit_cast<uint32_t>(value);
    v = std::rotr(v, static_cast<int>((key & 0x0FU) + 5U));
    v = std::rotl(v, 16);
    return v ^ key;
}

// Parse the latest mapped base address from LarpCity's play.log:
//   "mapped at      0x0000018a00000000 (preferred 0x140000000)"
inline std::optional<uint64_t> ParseMappedBaseFromPlayLog(std::string_view logText) noexcept {
    constexpr std::string_view kNeedle = "mapped at";
    std::optional<uint64_t> latest;
    size_t pos = 0;
    while ((pos = logText.find(kNeedle, pos)) != std::string_view::npos) {
        size_t hexPos = logText.find("0x", pos + kNeedle.size());
        if (hexPos == std::string_view::npos) {
            hexPos = logText.find("0X", pos + kNeedle.size());
        }
        if (hexPos != std::string_view::npos && hexPos - pos < 48) {
            uint64_t val = 0;
            size_t i = hexPos + 2;
            size_t digits = 0;
            while (i < logText.size() && digits < 16) {
                const char c = logText[i];
                uint64_t nibble = 0;
                if (c >= '0' && c <= '9') nibble = static_cast<uint64_t>(c - '0');
                else if (c >= 'a' && c <= 'f') nibble = static_cast<uint64_t>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') nibble = static_cast<uint64_t>(c - 'A' + 10);
                else break;
                val = (val << 4) | nibble;
                ++i;
                ++digits;
            }
            if (digits >= 8 && val >= 0x10000ULL && (val & 0xFFFULL) == 0) {
                latest = val;
            }
        }
        pos += kNeedle.size();
    }
    return latest;
}

} // namespace gta6
