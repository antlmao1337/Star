#include "StarNativeEngine.hpp"
#include "Offsets.hpp"
#include "StarSpawner.hpp"

#include <natives.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gta6 {

namespace {

constexpr uint32_t kBuild1021 = 1794606036u;
constexpr float kDegToRad = 0.017453292519943295f;

bool IsMemReadable(uint64_t addr, size_t n) noexcept {
    if (addr < 0x10000ULL || addr + n < addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    if ((mbi.Protect & 0xEEU) == 0) return false;
    const uint64_t regionEnd = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + n) <= regionEnd;
}

bool IsMemWritable(uint64_t addr, size_t n) noexcept {
    if (addr < 0x10000ULL || addr + n < addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    constexpr DWORD kWriteMask =
        PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kWriteMask) == 0) return false;
    const uint64_t regionEnd = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + n) <= regionEnd;
}

template <typename T>
bool ReadMemT(uint64_t addr, T& out) noexcept {
    if (!IsMemReadable(addr, sizeof(T))) return false;
    std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
    return true;
}

template <typename T>
bool WriteMemT(uint64_t addr, const T& val) noexcept {
    if (!IsMemWritable(addr, sizeof(T))) return false;
    std::memcpy(reinterpret_cast<void*>(addr), &val, sizeof(T));
    return true;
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

bool ProbeGroundZ(float x, float y, float* outZ) {
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    const float heights[4] = {1000.0f, 350.0f, 120.0f, 40.0f};
    for (float startZ : heights) {
        Vector3 at{x, y, startZ, 0.0f};
        if (MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(
                at,
                reinterpret_cast<Any>(found),
                reinterpret_cast<Any>(normal)) != FALSE) {
            if (std::isfinite(found[0]) && found[0] > -200.0f && found[0] < 2500.0f) {
                *outZ = found[0];
                return true;
            }
        }
    }
    return false;
}

} // namespace

const std::vector<StarWeatherOption>& StarNativeEngine::WeatherPresets() {
    static const std::vector<StarWeatherOption> kPresets = {
        {"am_clear", "Clear"},
        {"am_sunny", "Sunny"},
        {"am_highpressure", "High Pressure"},
        {"am_scattered_clouds", "Scattered Clouds"},
        {"am_clouds", "Cloudy"},
        {"am_overcast", "Overcast"},
        {"am_haze", "Haze"},
        {"am_misty", "Misty"},
        {"am_fog", "Fog"},
        {"am_drizzle", "Drizzle"},
        {"am_shower", "Showers"},
        {"am_rain", "Rain"},
        {"am_heavyrain", "Heavy Rain"},
        {"am_thunder_storm", "Thunderstorm"},
        {"am_tropical_storm", "Tropical Storm"},
        {"am_hurricane", "Hurricane"}
    };
    return kPresets;
}

const char* StarNativeEngine::ImpactModeName(ImpactGunMode mode) noexcept {
    switch (mode) {
    case ImpactGunMode::Off:           return "Off";
    case ImpactGunMode::Explosive:     return "Explosive";
    case ImpactGunMode::Incendiary:    return "Incendiary";
    case ImpactGunMode::FirePool:      return "Fire Pool";
    case ImpactGunMode::ShockEmp:      return "Shock / EMP";
    case ImpactGunMode::RagdollLaunch: return "Ragdoll Launch";
    case ImpactGunMode::OneShotKill:   return "One-Shot Kill";
    case ImpactGunMode::HealShot:      return "Heal Shot";
    case ImpactGunMode::TeleportGun:   return "Teleport Gun";
    case ImpactGunMode::DeleteGun:     return "Delete Gun";
    case ImpactGunMode::ForceGun:      return "Force Gun";
    default:                           return "Off";
    }
}

const char* StarNativeEngine::SilentAimModeName(SilentAimMode mode) noexcept {
    switch (mode) {
    case SilentAimMode::Off:       return "Off";
    case SilentAimMode::Bullet:    return "Bullet";
    case SilentAimMode::DirectHit: return "Direct Hit";
    default:                       return "Off";
    }
}

const char* StarNativeEngine::SilentAimPartName(SilentAimPart part) noexcept {
    switch (part) {
    case SilentAimPart::Head:  return "Head";
    case SilentAimPart::Chest: return "Chest";
    case SilentAimPart::Arms:  return "Arms";
    case SilentAimPart::Legs:  return "Legs";
    default:                   return "Head";
    }
}

const char* StarNativeEngine::SilentAimFilterName(SilentAimFilter filter) noexcept {
    switch (filter) {
    case SilentAimFilter::AllNpcs:     return "All NPCs";
    case SilentAimFilter::HostileOnly: return "Hostile Only";
    default:                           return "All NPCs";
    }
}

const char* StarNativeEngine::MmaScopeName(MmaScope scope) noexcept {
    switch (scope) {
    case MmaScope::Everywhere:    return "Everywhere";
    case MmaScope::FightClubOnly: return "Fight Club Only";
    default:                      return "Everywhere";
    }
}

const char* StarNativeEngine::MmaStyleName(MmaStyle style) noexcept {
    switch (style) {
    case MmaStyle::Bjj:      return "BJJ (Grappler)";
    case MmaStyle::LuciaMma: return "Lucia MMA";
    case MmaStyle::Counter:  return "Counter Striker";
    default:                 return "BJJ (Grappler)";
    }
}

const char* StarNativeEngine::MmaDifficultyName(MmaDifficulty diff) noexcept {
    switch (diff) {
    case MmaDifficulty::Normal: return "Normal";
    case MmaDifficulty::Hard:   return "Hard";
    case MmaDifficulty::Champ:  return "UFC Champ";
    default:                    return "Hard";
    }
}

const char* StarNativeEngine::MmaAiName(MmaAiAggression agg) noexcept {
    switch (agg) {
    case MmaAiAggression::Off:    return "Off";
    case MmaAiAggression::Low:    return "Low";
    case MmaAiAggression::Medium: return "Medium";
    case MmaAiAggression::High:   return "High";
    default:                      return "Medium";
    }
}

const char* StarNativeEngine::ProfileTargetName(ProfileTarget tgt) noexcept {
    switch (tgt) {
    case ProfileTarget::Both:  return "Both (J & L)";
    case ProfileTarget::Jason: return "Jason";
    case ProfileTarget::Lucia: return "Lucia";
    default:                   return "Both (J & L)";
    }
}

const char* StarNativeEngine::CriminalProfilePresetName(CriminalProfilePreset preset) noexcept {
    switch (preset) {
    case CriminalProfilePreset::Professional: return "Professional";
    case CriminalProfilePreset::Hardened:     return "Hardened";
    case CriminalProfilePreset::Violent:      return "Violent";
    case CriminalProfilePreset::Psycho:       return "Psycho";
    case CriminalProfilePreset::Irredeemable: return "Irredeemable";
    default:                                  return "Professional";
    }
}

const char* StarNativeEngine::CriminalRankShortName(int engineRank, float score) noexcept {
    if (score >= 0.0f) return "Pro";
    switch (engineRank) {
    case 2:  return "Irred.";
    case 3:  return "Psycho";
    case 4:  return "Psycho";
    case 5:  return "Violent";
    default: return "Hardened";
    }
}

void StarNativeEngine::Notify(const std::string& text, NoticeKind kind, float seconds) {
    st_.statusBanner = text;
    st_.noticeKind = kind;
    st_.statusTimer = st_.noticeDuration = seconds;
    ++st_.noticeId;
}

void StarNativeEngine::SetBanner(const std::string& msg, bool ok) {
    Notify(msg, ok ? NoticeKind::Action : NoticeKind::Warning, ok ? 2.6f : 4.0f);
}

void StarNativeEngine::SetToggle(const char* name, bool enabled) {
    Notify(name, enabled ? NoticeKind::Enabled : NoticeKind::Disabled, 2.0f);
}

bool StarNativeEngine::ApplyInProcessFovPatch(float fovDegrees) noexcept {
    if (getGameVersion() != kBuild1021) return false;
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (base == 0) return false;

    const OffsetsConfig off = DefaultOffsets();
    if (!off.rvaFocalLengthToFov.has_value()) return false;

    const uint64_t fnAddr = base + *off.rvaFocalLengthToFov;
    if (!IsMemReadable(fnAddr, 10)) return false;

    std::array<uint8_t, 10> cur{};
    std::memcpy(cur.data(), reinterpret_cast<const void*>(fnAddr), cur.size());

    const bool isOrig = (cur == off.focalLengthToFovOrigPrologue);
    const bool isPatched =
        (cur[0] == 0xB8 && cur[5] == 0x66 && cur[6] == 0x0F &&
         cur[7] == 0x6E && cur[8] == 0xC0 && cur[9] == 0xC3);
    if (!isOrig && !isPatched) return false;

    if (!hasSavedFovOrig_) {
        savedFovOrig_ = off.focalLengthToFovOrigPrologue;
        hasSavedFovOrig_ = true;
    }

    const std::array<uint8_t, 10> patch = BuildFovOverridePatchBytes(fovDegrees);
    if (cur == patch) return true;

    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(fnAddr), patch.size(), PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(fnAddr), patch.data(), patch.size());
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(fnAddr), patch.size());
    DWORD tmp = 0;
    VirtualProtect(reinterpret_cast<void*>(fnAddr), patch.size(), oldProt, &tmp);
    return true;
}

void StarNativeEngine::RestoreInProcessFovPatch() noexcept {
    if (!hasSavedFovOrig_) return;
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    const OffsetsConfig off = DefaultOffsets();
    if (base == 0 || !off.rvaFocalLengthToFov.has_value()) return;

    const uint64_t fnAddr = base + *off.rvaFocalLengthToFov;
    DWORD oldProt = 0;
    if (VirtualProtect(reinterpret_cast<void*>(fnAddr), savedFovOrig_.size(), PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::memcpy(reinterpret_cast<void*>(fnAddr), savedFovOrig_.data(), savedFovOrig_.size());
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(fnAddr), savedFovOrig_.size());
        DWORD tmp = 0;
        VirtualProtect(reinterpret_cast<void*>(fnAddr), savedFovOrig_.size(), oldProt, &tmp);
    }
    hasSavedFovOrig_ = false;
}

bool StarNativeEngine::ReadInProcessCameraBasis(BasisVectors& outBasis) const noexcept {
    if (getGameVersion() == kBuild1021) {
        const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
        const OffsetsConfig off = DefaultOffsets();
        if (base != 0 && off.rvaGameplayCamDirector.has_value()) {
            const uint64_t dirPtrAddr = base + *off.rvaGameplayCamDirector;
            if (IsMemReadable(dirPtrAddr, 8)) {
                const uint64_t camDir = *reinterpret_cast<const uint64_t*>(dirPtrAddr);
                if (IsMemReadable(camDir + off.camDirActiveCamOff, 8)) {
                    const uint64_t activeCam = *reinterpret_cast<const uint64_t*>(camDir + off.camDirActiveCamOff);
                    if (IsMemReadable(activeCam + off.camUseAltFrameFlagOff, 1)) {
                        const uint8_t flag = *reinterpret_cast<const uint8_t*>(activeCam + off.camUseAltFrameFlagOff);
                        const uint32_t frameOff =
                            ((flag & off.camUseAltFrameBit) != 0) ? off.camAltFrameOff : off.camPrimaryFrameOff;
                        if (IsMemReadable(activeCam + frameOff, 48)) {
                            const auto* m = reinterpret_cast<const float*>(activeCam + frameOff);
                            BasisVectors b{
                                {m[0], m[1], m[2]},
                                {m[4], m[5], m[6]},
                                {m[8], m[9], m[10]}
                            };
                            if (IsPlausibleBasis(b)) {
                                outBasis = b;
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }

    // Fallback: compute basis from GET_FINAL_RENDERED_CAM_ROT(2)
    const Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
    const bool isDeg = (std::fabs(rot.x) > 3.2f || std::fabs(rot.z) > 3.2f);
    const float pitch = isDeg ? (rot.x * kDegToRad) : rot.x;
    const float yaw = isDeg ? (rot.z * kDegToRad) : rot.z;
    const float cp = std::cos(pitch);
    const float sp = std::sin(pitch);
    const float sy = std::sin(yaw);
    const float cy = std::cos(yaw);

    outBasis.forward = NormalizeOrDefault({-sy * cp, cy * cp, sp}, {0.0f, 1.0f, 0.0f});
    outBasis.right = NormalizeOrDefault({cy, sy, 0.0f}, {1.0f, 0.0f, 0.0f});
    outBasis.up = {0.0f, 0.0f, 1.0f};
    return true;
}

void StarNativeEngine::DeleteEntitySafe(Entity& e) {
    if (!e.valid() || !ENTITY::DOES_ENTITY_EXIST(e)) {
        e = Entity{};
        return;
    }
    if (e == PLAYER::PLAYER_PED_ID()) return;
    ENTITY::SET_ENTITY_AS_MISSION_ENTITY(e, TRUE, TRUE);
    Entity ref = e;
    if (ENTITY::IS_ENTITY_A_VEHICLE(ref)) {
        VEHICLE::DELETE_VEHICLE(reinterpret_cast<Any>(&ref));
    } else {
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    if (ENTITY::DOES_ENTITY_EXIST(e)) {
        ref = e;
        ENTITY::DELETE_ENTITY(reinterpret_cast<Any>(&ref));
    }
    if (!ENTITY::DOES_ENTITY_EXIST(e)) {
        e = Entity{};
    }
}

void StarNativeEngine::SetGodMode(bool on) {
    st_.godMode = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        ENTITY::SET_ENTITY_INVINCIBLE(me, on ? TRUE : FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, on ? FALSE : TRUE);
        ENTITY::SET_ENTITY_PROOFS(me, on ? -1 : 0, on ? TRUE : FALSE);
    }
    SetToggle("God Mode", on);
}

void StarNativeEngine::SetStayingAlive(bool on) {
    st_.stayingAlive = on;
    stayingAliveTimer_ = 0.0f;
    if (on) {
        // Snapshot current weight/muscle baselines so Staying Alive prevents weight & stat loss
        // without forcing a different body build than the player's current one.
        RefreshCharacterTelemetry();
        stayingAliveWeightJ_ = std::clamp(st_.statWeight, 20, 100);
        stayingAliveMuscleJ_ = std::clamp(st_.statMuscle, 40, 100);
        stayingAliveWeightL_ = stayingAliveWeightJ_;
        stayingAliveMuscleL_ = stayingAliveMuscleJ_;
    }
    SetToggle("Staying Alive (Natural Godmode)", on);
}

void StarNativeEngine::SetRadioAutoMuteGame(bool on) {
    st_.radioAutoMuteGame = on;
    if (!on && gameRadioMutedByStar_) {
        vh::invoke<void>(0x40AAB1CCD2216464ULL, FALSE);
        gameRadioMutedByStar_ = false;
    }
    SetToggle("Mute In-Game Radio", on);
}

Vehicle StarNativeEngine::GetCurrentPlayerVehicle() const noexcept {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return Vehicle{};
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) == FALSE) return Vehicle{};
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    return (veh.valid() && ENTITY::DOES_ENTITY_EXIST(veh)) ? veh : Vehicle{};
}

void StarNativeEngine::InitializeSubsystems(const std::wstring& starDir, const LandmarkCatalog* landmarks) {
    if (!starDir.empty()) {
        radio_.Initialize(starDir + L"\\radio");
        (void)loadouts_.LoadFromFile(starDir + L"\\star_loadouts.ini");
    }
    blips_.SetCatalog(landmarks);
}

void StarNativeEngine::ShutdownSubsystems() {
    if (gameRadioMutedByStar_) {
        vh::invoke<void>(0x40AAB1CCD2216464ULL, FALSE);
        gameRadioMutedByStar_ = false;
    }
    radio_.Shutdown();
    sandbox_.ClearAll();
    bodyguards_.DismissAll();
    blips_.ClearAll();
}

void StarNativeEngine::ClearPoliceIdentityNow() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        SetBanner("Clear Identity: player unavailable", false);
        return;
    }
    // Verified GTA VI 1.0.2.1 identity/witness/description wipe natives (CPlayerLaw compIdx 0x4A):
    //   0x26C0FED09E467C98 -> wipes all active witnesses + active law recognition records
    //   0xDE5E897C76041647 -> resets suspect & vehicle description blocks (+0x1460 / +0x15E0)
    //   0x9016459C981FF906 -> resets identity recognition sub-object (+0x1760)
    //   0x898F4E904B06F050 -> AUDIO::CANCEL_ALL_POLICE_REPORTS
    vh::invoke<void>(0x26C0FED09E467C98ULL, me);
    vh::invoke<void>(0xDE5E897C76041647ULL, me, FALSE);
    vh::invoke<void>(0xDE5E897C76041647ULL, me, TRUE);
    vh::invoke<void>(0x9016459C981FF906ULL, me);
    AUDIO::CANCEL_ALL_POLICE_REPORTS();
    SetBanner("Police Identity Cleared (Witnesses & Description Wiped)", true);
}

void StarNativeEngine::OpenNearestVaultNow() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        SetBanner("Open Vault: player unavailable", false);
        return;
    }
    if (getGameVersion() != kBuild1021) {
        SetBanner("Open Nearest Vault requires GTA VI build 1.0.2.1", false);
        return;
    }
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    const OffsetsConfig off = DefaultOffsets();
    if (base == 0 || !off.rvaDoorMapGroupCount || !off.rvaDoorMapGroupsPtr || !off.rvaObjectPool) {
        SetBanner("Open Vault: door system offsets unavailable", false);
        return;
    }

    uint32_t groupCount = 0;
    uint64_t groupsPtr = 0;
    uint64_t objPool = 0;
    if (!ReadMemT(base + *off.rvaDoorMapGroupCount, groupCount) ||
        !ReadMemT(base + *off.rvaDoorMapGroupsPtr, groupsPtr) ||
        !ReadMemT(base + *off.rvaObjectPool, objPool) ||
        groupCount == 0U || groupCount > 8192U || groupsPtr < 0x10000ULL || objPool < 0x10000ULL) {
        SetBanner("Open Vault: door table not ready", false);
        return;
    }

    uint64_t objArr = 0, objFlags = 0;
    uint32_t objElemSz = 0;
    if (!ReadMemT(objPool + off.poolArrayOff, objArr) ||
        !ReadMemT(objPool + off.poolElemSizeOff, objElemSz) ||
        !ReadMemT(objPool + off.poolFlagsArrOff, objFlags) ||
        objArr < 0x10000ULL || objFlags < 0x10000ULL || objElemSz == 0 || objElemSz > 0x10000U) {
        SetBanner("Open Vault: object pool not ready", false);
        return;
    }

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    uint64_t bestKey = 0;
    uint64_t bestDoorData = 0;
    bool bestWasLocked = false;
    float bestDist = 25.0f;
    int unlockedStateSample = 0;

    // Single-pass scan over g_DoorSystem Swiss-table (group stride 0x110, 16 slots per group).
    uint64_t validEnd = 0;
    for (uint32_t g = 0; g < groupCount; ++g) {
        const uint64_t grpAddr = groupsPtr + static_cast<uint64_t>(g) * 0x110ULL;
        if (grpAddr + 0x110ULL > validEnd) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(grpAddr), &mbi, sizeof(mbi)) ||
                mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 ||
                (mbi.Protect & 0xEEU) == 0) {
                break;
            }
            validEnd = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
            if (grpAddr + 0x110ULL > validEnd) break;
        }
        const auto* grp = reinterpret_cast<const uint8_t*>(grpAddr);
        for (int s = 0; s < 16; ++s) {
            if ((grp[s] & 0x80U) != 0U) continue;
            uint64_t doorKey = 0, doorData = 0;
            std::memcpy(&doorKey, grp + 0x10 + s * 16, 8);
            std::memcpy(&doorData, grp + 0x18 + s * 16, 8);
            if (doorKey == 0 || doorData < 0x10000ULL || !IsMemReadable(doorData, 0x108)) continue;

            uint32_t doorFlags = 0;
            std::memcpy(&doorFlags, reinterpret_cast<const void*>(doorData + 0x34ULL), 4);
            const bool isLocked = ((doorFlags & 0x01U) != 0U) ||
                                  (vh::invoke<BOOL>(0x3ADEA79DDF95AD81ULL, doorKey) != FALSE);
            if (!isLocked && unlockedStateSample == 0) {
                unlockedStateSample = vh::invoke<int>(0xC4502554656C40E2ULL, doorKey);
            }

            uint32_t objH = 0x1FFFFU;
            std::memcpy(&objH, reinterpret_cast<const void*>(doorData + 0x2CULL), 4);
            const uint32_t objIdx = objH & 0x1FFFFU;
            if (objIdx == 0x1FFFFU) continue;
            uint32_t fval = 0;
            if (!ReadMemT(objFlags + static_cast<uint64_t>(objIdx) * 4ULL, fval)) continue;
            if (((fval >> 17) & 0x3FFU) != (objH >> 22)) continue;

            const uint64_t objPtr = objArr + static_cast<uint64_t>(objIdx) * objElemSz;
            PackedWorldPos packed{};
            if (!ReadMemT(objPtr + off.entityPackedPosOff, packed)) continue;
            const Vec3 doorPos = UnpackWorldPos(packed, off.worldCellSizeXY);
            if (!IsFiniteVec3(doorPos)) continue;

            const float d = Distance(mePos, doorPos);
            if (d > 25.0f) continue;

            // Prioritize locked vaults/doors within 25m; break ties by closest distance.
            const bool better =
                (bestKey == 0) ||
                (isLocked && !bestWasLocked && d <= 20.0f) ||
                (isLocked == bestWasLocked && d < bestDist);
            if (better) {
                bestKey = doorKey;
                bestDoorData = doorData;
                bestWasLocked = isLocked;
                bestDist = d;
            }
        }
    }

    if (bestKey == 0) {
        SetBanner("Open Vault: no door/vault found within 25m", false);
        return;
    }

    // Remove key/lock requirements via verified GTA VI 1.0.2.1 door system natives:
    vh::invoke<void>(0xADC134C21B0AB75DULL, bestKey, FALSE);        // clear lock/key override slot 7
    vh::invoke<void>(0xADC134C21B0AB75DULL, bestKey, TRUE);         // clear lock/key override slot 8
    vh::invoke<void>(0xB7D41A12927A624FULL, bestKey, FALSE, FALSE); // clear lock override bit 0x20
    vh::invoke<void>(0xB7D41A12927A624FULL, bestKey, TRUE, FALSE);  // clear lock override bit 0x40
    vh::invoke<void>(0xCC07BD2C9EB2F4BAULL, bestKey);               // clear action/interaction restriction flags
    OBJECT::_DOOR_SYSTEM_CLEAR_FORCED_OPEN_PLAYER(bestKey);
    if (unlockedStateSample != 0) {
        vh::invoke<void>(0x0D3F1ADC72DBF7CBULL, bestKey, unlockedStateSample); // DOOR_SYSTEM_SET_DOOR_STATE
    }
    // Clear raw locked bit 0x01 if still present on CDoorSystemData + 0x34.
    uint32_t curFlags = 0;
    if (ReadMemT(bestDoorData + 0x34ULL, curFlags) && (curFlags & 0x01U) != 0U) {
        curFlags &= ~0x01U;
        (void)WriteMemT(bestDoorData + 0x34ULL, curFlags);
    }
    const Entity doorEnt = vh::invoke<Entity>(0xCE5A199ACE0F5739ULL, bestKey);
    if (doorEnt.valid() && ENTITY::DOES_ENTITY_EXIST(doorEnt) != FALSE) {
        ENTITY::FREEZE_ENTITY_POSITION(doorEnt, FALSE);
    }
    vh::invoke<void>(0xD86113579EC79365ULL, bestKey, 1.0f, TRUE, 0); // DOOR_SYSTEM_SET_OPEN_RATIO -> open!

    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "Unlocked & Opened Nearest %s (%.1fm)",
                  bestWasLocked ? "Vault/Locked Door" : "Door", bestDist);
    SetBanner(buf, true);
}

void StarNativeEngine::SetNoClip(bool on) {
    if (st_.noClip == on) return;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        st_.noClip = false;
        return;
    }
    Entity target = me;
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        if (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) target = v;
    }

    st_.noClip = on;
    if (on) {
        noClipPos_ = FromV3(ENTITY::GET_ENTITY_COORDS(target, TRUE));
        hasNoClipPos_ = true;
        ENTITY::SET_ENTITY_COLLISION(target, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(target, TRUE);
        ENTITY::SET_ENTITY_VELOCITY(target, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
        SetToggle("NoClip", true);
    } else {
        ENTITY::SET_ENTITY_VELOCITY(target, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
        ENTITY::FREEZE_ENTITY_POSITION(target, FALSE);
        ENTITY::SET_ENTITY_COLLISION(target, TRUE, TRUE, TRUE);
        hasNoClipPos_ = false;
        SetToggle("NoClip", false);
    }
}

void StarNativeEngine::AdjustNoClipSpeed(float delta) {
    st_.noClipSpeedMps = std::clamp(st_.noClipSpeedMps + delta, 6.0f, 60.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "NoClip Speed: %.0f m/s", st_.noClipSpeedMps);
    SetBanner(buf, true);
}

void StarNativeEngine::SetNoRagdoll(bool on) {
    st_.noRagdoll = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        PED::SET_PED_CAN_RAGDOLL(me, on ? FALSE : TRUE);
        PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(me, on ? FALSE : TRUE);
    }
    SetToggle("No Ragdoll", on);
}

void StarNativeEngine::SetInfStamina(bool on) {
    st_.infStamina = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        PED::_SET_STAMINA_DEPLETION_MULTIPLIER(me, on ? 0.0f : 1.0f);
    }
    SetToggle("Infinite Stamina", on);
}

void StarNativeEngine::SetUnlimitedFocus(bool on) {
    st_.unlimitedFocus = on;
    SetToggle("Unlimited Focus", on);
}

void StarNativeEngine::SetNeverWanted(bool on) {
    st_.neverWanted = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        if (on) {
            PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
            PLAYER::SET_MAX_WANTED_LEVEL(0);
        } else {
            PLAYER::SET_MAX_WANTED_LEVEL(5);
        }
    }
    SetToggle("Never Wanted", on);
}

void StarNativeEngine::SetInvisible(bool on) {
    st_.invisible = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        ENTITY::SET_ENTITY_VISIBLE(me, on ? FALSE : TRUE);
    }
    SetToggle("Invisibility", on);
}

void StarNativeEngine::AdjustRunSpeed(float delta) {
    st_.runSpeedMult = std::clamp(st_.runSpeedMult + delta, 1.0f, 5.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Run Speed: %.1fx", st_.runSpeedMult);
    SetBanner(buf, true);
}

void StarNativeEngine::ClearWantedNow() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
        st_.wantedLevel = 0;
        SetBanner("Wanted Level Cleared", true);
    }
}

void StarNativeEngine::SetWantedStars(int stars) {
    stars = std::clamp(stars, 0, 5);
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    if (stars == 0) {
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
    } else {
        st_.neverWanted = false;
        PLAYER::SET_MAX_WANTED_LEVEL(5);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
        PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL(me, stars);
    }
    st_.wantedLevel = stars;
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Wanted Level: %d stars", stars);
    SetBanner(buf, true);
}

void StarNativeEngine::HealAndCleanNow() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE);
    if (maxHp > 0) {
        ENTITY::SET_ENTITY_HEALTH(me, maxHp, Entity{}, FALSE, FALSE);
    }
    PED::CLEAR_PED_BLOOD_DAMAGE(me);
    PED::_RESTORE_PED_STAMINA(me, 100.0f);
    SetBanner("Healed & cleaned character", true);
}

void StarNativeEngine::ClearMmaTracking() noexcept {
    if (mmaAiDamageModActive_) {
        PED::RESET_AI_MELEE_WEAPON_DAMAGE_MODIFIER();
        mmaAiDamageModActive_ = false;
    }
    mmaOpponent_ = Ped{};
    mmaStyledOpp_ = Ped{};
    mmaBoostedOpp_ = Ped{};
    mmaPlayerStyled_ = false;
    mmaMoveCooldown_ = 0.0f;
    mmaGroundPoundCooldown_ = 0.0f;
    mmaAiGrappleTimer_ = 3.5f;
    mmaAiGroundStrikeCooldown_ = 0.0f;
    mmaScanTimer_ = 0.0f;
    mmaOppStuckTimer_ = 0.0f;
    mmaCrowdCleanTimer_ = 0.0f;
    mmaChokeChipAccum_ = 0.0f;
    mmaAiMoveCounter_ = 0;
    mmaPrevClinchKey_ = false;
    mmaPrevTakedownKey_ = false;
    mmaPrevGroundKey_ = false;
    st_.mmaInFight = false;
    st_.mmaOppGrounded = false;
    st_.mmaChoking = false;
    st_.mmaChokeProgress = 0.0f;
}

void StarNativeEngine::SetMmaEnabled(bool on) {
    st_.mmaEnabled = on;
    ClearMmaTracking();
    SetToggle("Fight Club MMA", on);
}

void StarNativeEngine::StepMmaScope(int delta) {
    const int count = static_cast<int>(MmaScope::Count);
    int idx = (static_cast<int>(st_.mmaScope) + delta) % count;
    if (idx < 0) idx += count;
    st_.mmaScope = static_cast<MmaScope>(idx);
    SetBanner(std::string("MMA Scope: ") + MmaScopeName(st_.mmaScope), true);
}

void StarNativeEngine::StepMmaStyle(int delta) {
    const int count = static_cast<int>(MmaStyle::Count);
    int idx = (static_cast<int>(st_.mmaStyle) + delta) % count;
    if (idx < 0) idx += count;
    st_.mmaStyle = static_cast<MmaStyle>(idx);
    mmaPlayerStyled_ = false;
    mmaStyledOpp_ = Ped{};
    SetBanner(std::string("MMA Style: ") + MmaStyleName(st_.mmaStyle), true);
}

void StarNativeEngine::StepMmaDifficulty(int delta) {
    const int count = static_cast<int>(MmaDifficulty::Count);
    int idx = (static_cast<int>(st_.mmaDifficulty) + delta) % count;
    if (idx < 0) idx += count;
    st_.mmaDifficulty = static_cast<MmaDifficulty>(idx);
    mmaStyledOpp_ = Ped{};
    SetBanner(std::string("MMA Difficulty: ") + MmaDifficultyName(st_.mmaDifficulty), true);
}

void StarNativeEngine::StepMmaAiGrapple(int delta) {
    const int count = static_cast<int>(MmaAiAggression::Count);
    int idx = (static_cast<int>(st_.mmaAiGrapple) + delta) % count;
    if (idx < 0) idx += count;
    st_.mmaAiGrapple = static_cast<MmaAiAggression>(idx);
    SetBanner(std::string("Opponent Grapples: ") + MmaAiName(st_.mmaAiGrapple), true);
}

void StarNativeEngine::SetMmaTakedowns(bool on) {
    st_.mmaTakedowns = on;
    SetToggle("MMA Takedowns", on);
}

void StarNativeEngine::SetMmaGroundPound(bool on) {
    st_.mmaGroundPound = on;
    SetToggle("Ground & Pound", on);
}

void StarNativeEngine::SetMmaChokeHolds(bool on) {
    st_.mmaChokeHolds = on;
    SetToggle("Choke Submissions", on);
}

void StarNativeEngine::SetMmaAntiStuck(bool on) {
    st_.mmaAntiStuck = on;
    mmaOppStuckTimer_ = 0.0f;
    SetToggle("Ring Anti-Stuck", on);
}

void StarNativeEngine::SetFovEnabled(bool on) {
    if (on) {
        if (ApplyInProcessFovPatch(st_.targetFovDegrees)) {
            st_.fovEnabled = true;
            SetToggle("Ultra-Wide FOV", true);
        } else {
            st_.fovEnabled = false;
            SetBanner("FOV patch refused (unexpected game build bytes)", false);
        }
    } else {
        RestoreInProcessFovPatch();
        st_.fovEnabled = false;
        SetToggle("Ultra-Wide FOV", false);
    }
}

void StarNativeEngine::SetFovDegrees(float deg, bool enableIfOff) {
    st_.targetFovDegrees = ClampFovDegrees(deg);
    if (!st_.fovEnabled) {
        if (enableIfOff) SetFovEnabled(true);
        return;
    }
    if (ApplyInProcessFovPatch(st_.targetFovDegrees)) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Ultra-Wide FOV: %.0f deg", st_.targetFovDegrees);
        SetBanner(buf, true);
    }
}

void StarNativeEngine::AdjustFovDegrees(float delta) {
    SetFovDegrees(st_.targetFovDegrees + delta, true);
}

void StarNativeEngine::SpawnVehicleByEntry(const VehicleEntry& entry) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        SetBanner("Spawn Vehicle: player ped unavailable", false);
        return;
    }

    if (st_.vehDespawnPrev && lastSpawnedVeh_.valid() && ENTITY::DOES_ENTITY_EXIST(lastSpawnedVeh_)) {
        const Vehicle curVeh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        if (curVeh == lastSpawnedVeh_) {
            TASK::TASK_LEAVE_ANY_VEHICLE(me, 16, 0);
            WAIT(0);
        }
        DeleteEntitySafe(lastSpawnedVeh_);
    }

    const Vector3 pos = ENTITY::GET_ENTITY_COORDS(me, TRUE);
    const float heading = ENTITY::GET_ENTITY_HEADING(me);
    const float rad = heading * kDegToRad;
    Vector3 spawnPos{
        pos.x - std::sin(rad) * 4.5f,
        pos.y + std::cos(rad) * 4.5f,
        pos.z + 0.6f,
        0.0f
    };

    Vehicle veh{};
    std::string err;
    if (!spawner::SpawnVehicle(entry.modelKey, spawnPos, heading, &veh, &err)) {
        SetBanner("Spawn failed: " + (err.empty() ? entry.displayName : err), false);
        return;
    }

    VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(veh, TRUE, 0, FALSE);
    if (st_.vehSpawnInside) {
        PED::SET_PED_INTO_VEHICLE(me, veh, -1);
    }
    lastSpawnedVeh_ = veh;
    SetBanner("Spawned: " + entry.displayName, true);
}

void StarNativeEngine::RepairAndWashVehicle() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return;
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    if (!veh.valid() || !ENTITY::DOES_ENTITY_EXIST(veh)) {
        SetBanner("Not inside a vehicle", false);
        return;
    }
    VEHICLE::SET_VEHICLE_FIXED(veh);
    VEHICLE::SET_VEHICLE_DIRT_LEVEL(veh, 0.0f);
    SetBanner("Vehicle repaired & washed", true);
}

void StarNativeEngine::FlipVehicleUpright() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return;
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    if (!veh.valid() || !ENTITY::DOES_ENTITY_EXIST(veh)) {
        SetBanner("Not inside a vehicle", false);
        return;
    }
    VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(veh, TRUE, 0, FALSE);
    SetBanner("Vehicle placed upright", true);
}

void StarNativeEngine::BoostVehicleForward() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return;
    const Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    if (!veh.valid() || !ENTITY::DOES_ENTITY_EXIST(veh)) {
        SetBanner("Not inside a vehicle", false);
        return;
    }
    const float curSpeed = ENTITY::GET_ENTITY_SPEED(veh);
    VEHICLE::SET_VEHICLE_FORWARD_SPEED(veh, std::min(curSpeed + 35.0f, 110.0f), FALSE);
    SetBanner("Vehicle Turbo Boost!", true);
}

void StarNativeEngine::DeleteCurrentVehicle() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid()) return;
    Vehicle veh = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
    if (!veh.valid() || !ENTITY::DOES_ENTITY_EXIST(veh)) {
        SetBanner("Not inside a vehicle", false);
        return;
    }
    TASK::TASK_LEAVE_ANY_VEHICLE(me, 16, 0);
    WAIT(0);
    if (veh == lastSpawnedVeh_) lastSpawnedVeh_ = Vehicle{};
    DeleteEntitySafe(veh);
    SetBanner("Vehicle deleted", true);
}

void StarNativeEngine::AdjustVehiclePower(float delta) {
    st_.vehPowerMult = std::clamp(st_.vehPowerMult + delta, 1.0f, 20.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Vehicle Power: %.0fx", st_.vehPowerMult);
    SetBanner(buf, true);
}

void StarNativeEngine::SetVehIndestructible(bool on) {
    st_.vehIndestructible = on;
    SetToggle("Vehicle Indestructible", on);
}

void StarNativeEngine::SetVehAutoRepair(bool on) {
    st_.vehAutoRepair = on;
    SetToggle("Vehicle Auto-Repair", on);
}

void StarNativeEngine::SetVehSeatbelt(bool on) {
    st_.vehSeatbelt = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me, on ? 1 : 0);
    }
    SetToggle("Seatbelt", on);
}

void StarNativeEngine::GiveWeaponByEntry(const WeaponEntry& entry) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    if (!WEAPON::IS_WEAPON_VALID(entry.hash)) {
        SetBanner("Weapon not valid in this build: " + entry.name, false);
        return;
    }
    std::string err;
    if (!spawner::GiveWeaponItem(me, entry.hash, &err)) {
        SetBanner("Give weapon failed: " + (err.empty() ? entry.name : err), false);
        return;
    }
    const Hash ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(me, entry.hash);
    if (ammoType != 0) {
        int maxAmmo = 0;
        vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ULL, me, &maxAmmo, entry.hash);
        if (maxAmmo <= 0) maxAmmo = 999;
        WEAPON::SET_PED_AMMO_BY_TYPE(me, ammoType, maxAmmo, 0);
    }
    WEAPON::SET_CURRENT_PED_WEAPON(me, entry.hash, TRUE, 0, FALSE, FALSE, 0);
    SetBanner("Equipped: " + entry.name, true);
}

void StarNativeEngine::GiveEquipmentByEntry(const EquipmentEntry& entry) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    std::string err;
    if (!spawner::GiveWeaponItem(me, entry.hash, &err)) {
        SetBanner("Give item failed: " + (err.empty() ? entry.name : err), false);
        return;
    }
    SetBanner("Added to inventory: " + entry.name, true);
}

void StarNativeEngine::RefillAmmoNow(const std::vector<WeaponEntry>& allWeapons) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    int refilled = 0;

    // Refill currently held weapon first.
    alignas(16) uint32_t curWep[4] = {};
    if (WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(curWep), 0, FALSE) && curWep[0] != 0) {
        const Hash ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(me, curWep[0]);
        if (ammoType != 0) {
            int maxAmmo = 0;
            vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ULL, me, &maxAmmo, curWep[0]);
            if (maxAmmo <= 0) maxAmmo = 999;
            WEAPON::SET_PED_AMMO_BY_TYPE(me, ammoType, maxAmmo, 0);
            ++refilled;
        }
    }

    for (const auto& w : allWeapons) {
        if (!WEAPON::IS_WEAPON_VALID(w.hash)) continue;
        const Hash ammoType = WEAPON::GET_PED_AMMO_TYPE_FROM_WEAPON(me, w.hash);
        if (ammoType != 0) {
            int maxAmmo = 0;
            vh::invoke<uint64_t>(0x85DF36CC23E9EDD3ULL, me, &maxAmmo, w.hash);
            if (maxAmmo <= 0) maxAmmo = 999;
            WEAPON::SET_PED_AMMO_BY_TYPE(me, ammoType, maxAmmo, 0);
            ++refilled;
        }
    }
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Refilled ammo (%d types)", refilled);
    SetBanner(buf, true);
}

void StarNativeEngine::SetInfAmmoClip(bool on) {
    st_.infAmmoClip = on;
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        WEAPON::SET_PED_INFINITE_AMMO_CLIP(me, on ? TRUE : FALSE);
    }
    SetToggle("Infinite Clip", on);
}

void StarNativeEngine::StepImpactMode(int delta) {
    const int count = static_cast<int>(ImpactGunMode::Count);
    int idx = (static_cast<int>(st_.impactMode) + delta) % count;
    if (idx < 0) idx += count;
    st_.impactMode = static_cast<ImpactGunMode>(idx);
    SetBanner(std::string("Special Gun: ") + ImpactModeName(st_.impactMode), true);
}

void StarNativeEngine::ClearSilentAimTracking() noexcept {
    silentCandidates_.clear();
    silentInFlight_.clear();
    silentLockedPed_ = Ped{};
    silentLockedPos_ = {};
    silentHeldWeapon_ = 0;
    silentScanTimer_ = 0.0f;
    silentSelectTimer_ = 0.0f;
    silentShotCooldown_ = 0.0f;
    st_.silentAimArmed = false;
    st_.silentAimLocked = false;
    st_.silentAimLockDist = 0.0f;
}

void StarNativeEngine::StepSilentAimMode(int delta) {
    const int count = static_cast<int>(SilentAimMode::Count);
    int idx = (static_cast<int>(st_.silentAimMode) + delta) % count;
    if (idx < 0) idx += count;
    st_.silentAimMode = static_cast<SilentAimMode>(idx);
    ClearSilentAimTracking();
    if (st_.silentAimMode == SilentAimMode::Off) {
        SetToggle("Silent Aim", false);
    } else {
        SetBanner(std::string("Silent Aim: ") + SilentAimModeName(st_.silentAimMode), true);
    }
}

void StarNativeEngine::StepSilentAimPart(int delta) {
    const int count = static_cast<int>(SilentAimPart::Count);
    int idx = (static_cast<int>(st_.silentAimPart) + delta) % count;
    if (idx < 0) idx += count;
    st_.silentAimPart = static_cast<SilentAimPart>(idx);
    SetBanner(std::string("Silent Aim Target: ") + SilentAimPartName(st_.silentAimPart), true);
}

void StarNativeEngine::StepSilentAimFilter(int delta) {
    const int count = static_cast<int>(SilentAimFilter::Count);
    int idx = (static_cast<int>(st_.silentAimFilter) + delta) % count;
    if (idx < 0) idx += count;
    st_.silentAimFilter = static_cast<SilentAimFilter>(idx);
    SetBanner(std::string("Silent Aim Filter: ") + SilentAimFilterName(st_.silentAimFilter), true);
}

void StarNativeEngine::AdjustSilentAimFov(float delta) {
    st_.silentAimFovDeg = std::clamp(st_.silentAimFovDeg + delta, 3.0f, 45.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Silent Aim FOV: %.0f deg", st_.silentAimFovDeg);
    SetBanner(buf, true);
}

void StarNativeEngine::AdjustSilentAimMaxDist(float delta) {
    st_.silentAimMaxDist = std::clamp(st_.silentAimMaxDist + delta, 25.0f, 250.0f);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Silent Aim Range: %.0f m", st_.silentAimMaxDist);
    SetBanner(buf, true);
}

void StarNativeEngine::AdjustSilentAimDamage(int delta) {
    st_.silentAimDamage = std::clamp(st_.silentAimDamage + delta, 20, 500);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Silent Aim Damage: %d", st_.silentAimDamage);
    SetBanner(buf, true);
}

void StarNativeEngine::SetSilentAimLos(bool on) {
    st_.silentAimLos = on;
    SetToggle("Silent Aim LOS Check", on);
}

void StarNativeEngine::SetSilentAimShowFov(bool on) {
    st_.silentAimShowFov = on;
    SetToggle("Silent Aim FOV Circle", on);
}

void StarNativeEngine::SetSilentAimShowLock(bool on) {
    st_.silentAimShowLock = on;
    SetToggle("Silent Aim Lock Reticle", on);
}

bool StarNativeEngine::TeleportToCoords(
    const Vec3& rawTarget,
    bool hasValidZ,
    const std::string& label,
    bool recordUndo) {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
        SetBanner("Teleport: player ped unavailable", false);
        return false;
    }

    Entity target = me;
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
        const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        if (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) target = v;
    }

    const Vec3 prevPos = FromV3(ENTITY::GET_ENTITY_COORDS(target, TRUE));
    if (recordUndo && IsPlausibleWorldPos(prevPos)) {
        lastTpOrigin_ = prevPos;
    }

    Vec3 dest = rawTarget;
    if (!hasValidZ || std::fabs(dest.z) <= 0.05f) {
        // Move briefly to sky so collision streams in, then probe true ground Z!
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(target, Vector3{dest.x, dest.y, 180.0f, 0.0f}, FALSE, FALSE, FALSE, 0.0f);
        ENTITY::FREEZE_ENTITY_POSITION(target, TRUE);
        float groundZ = 0.0f;
        bool foundGround = false;
        for (int attempt = 0; attempt < 20; ++attempt) {
            WAIT(0);
            if (ProbeGroundZ(dest.x, dest.y, &groundZ)) {
                foundGround = true;
                break;
            }
        }
        if (!st_.noClip) {
            ENTITY::FREEZE_ENTITY_POSITION(target, FALSE);
        }
        dest.z = foundGround ? (groundZ + 1.25f) : 45.0f;
    } else {
        dest.z += 1.0f;
    }

    if (!IsPlausibleWorldPos(dest)) {
        SetBanner("Teleport: destination out of bounds", false);
        return false;
    }

    ENTITY::SET_ENTITY_VELOCITY(target, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(target, ToV3(dest), FALSE, FALSE, FALSE, 0.0f);
    ENTITY::SET_ENTITY_VELOCITY(target, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
    if (st_.noClip) {
        noClipPos_ = dest;
        hasNoClipPos_ = true;
    }

    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "TP: %.32s (%.0f, %.0f, %.0f)", label.c_str(), dest.x, dest.y, dest.z);
    SetBanner(buf, true);
    return true;
}

bool StarNativeEngine::TeleportToWaypoint() {
    if (HUD::IS_WAYPOINT_ACTIVE() == FALSE) {
        SetBanner("Map Teleport: place a waypoint on the map first", false);
        return false;
    }
    const Vector3 wp = MAP::_GET_WAYPOINT_COORDS();
    const Vec3 pos = FromV3(wp);
    const bool hasZ = (std::fabs(pos.z) > 0.05f);
    return TeleportToCoords(pos, hasZ, "Waypoint", true);
}

bool StarNativeEngine::UndoLastTeleport() {
    if (!lastTpOrigin_.has_value()) {
        SetBanner("Undo Teleport: no previous location saved yet", false);
        return false;
    }
    const Vec3 origin = *lastTpOrigin_;
    return TeleportToCoords(origin, true, "Undo", true);
}

void StarNativeEngine::StepClockHour(int delta) {
    int h = (CLOCK::GET_CLOCK_HOURS() + delta) % 24;
    if (h < 0) h += 24;
    const int m = CLOCK::GET_CLOCK_MINUTES();
    CLOCK::SET_CLOCK_TIME(h, m, 0, TRUE);
    st_.clockHour = h;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "Time set to %02d:%02d", h, m);
    SetBanner(buf, true);
}

void StarNativeEngine::SetClockPreset(int hour, int minute, const char* label) {
    CLOCK::SET_CLOCK_TIME(hour, minute, 0, TRUE);
    st_.clockHour = hour;
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Time: %s (%02d:%02d)", label, hour, minute);
    SetBanner(buf, true);
}

void StarNativeEngine::SetPauseClock(bool on) {
    st_.pauseClock = on;
    CLOCK::PAUSE_CLOCK(on ? TRUE : FALSE, TRUE);
    SetToggle("Pause Clock", on);
}

void StarNativeEngine::ApplyWeatherPreset(int index) {
    const auto& presets = WeatherPresets();
    if (index < 0 || index >= static_cast<int>(presets.size())) return;
    st_.weatherIdx = index;
    const Hash h = JoaatHash(presets[static_cast<size_t>(index)].id);
    MISC::SET_WEATHER_TYPE(h, TRUE, TRUE, FALSE, 0.0f, TRUE, FALSE);
    SetBanner(std::string("Weather: ") + presets[static_cast<size_t>(index)].label, true);
}

void StarNativeEngine::ClearWeatherPersist() {
    st_.weatherIdx = -1;
    MISC::CLEAR_WEATHER_TYPE_PERSIST();
    SetBanner("Weather restored to dynamic cycle", true);
}

void StarNativeEngine::StepTimeScale(int delta) {
    static constexpr float kScales[5] = {1.0f, 0.75f, 0.50f, 0.25f, 0.10f};
    int cur = 0;
    for (int i = 0; i < 5; ++i) {
        if (std::fabs(st_.timeScale - kScales[i]) < 0.03f) {
            cur = i;
            break;
        }
    }
    cur = std::clamp(cur + delta, 0, 4);
    st_.timeScale = kScales[cur];
    MISC::SET_TIME_SCALE(st_.timeScale);
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "Game Speed: %.0f%%", st_.timeScale * 100.0f);
    SetBanner(buf, true);
}

void StarNativeEngine::ClearNearbyArea() {
    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    const Vector3 pos = ENTITY::GET_ENTITY_COORDS(me, TRUE);
    MISC::CLEAR_AREA(pos, 85.0f, 0);
    SetBanner("Cleared nearby area (85m)", true);
}

void StarNativeEngine::HandleImpactGunTick(const Ped& me, float dt) {
    if (impactCooldown_ > 0.0f) {
        impactCooldown_ -= dt;
        return;
    }
    if (st_.impactMode == ImpactGunMode::Off) return;
    if (PED::IS_PED_SHOOTING(me) == FALSE) return;

    BasisVectors camBasis{};
    if (!ReadInProcessCameraBasis(camBasis)) return;
    const Vec3 camPos = FromV3(CAM::GET_FINAL_RENDERED_CAM_COORD());
    const Vec3 aimEnd = camPos + camBasis.forward * 220.0f;

    const int probeHandle = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(
        ToV3(camPos), ToV3(aimEnd), -1, me, 7);
    alignas(16) uint64_t hit[2] = {};
    alignas(16) uint64_t endPos[2] = {};
    alignas(16) uint64_t normal[2] = {};
    alignas(16) uint64_t hitEntRaw[2] = {};
    const uint32_t status = vh::invoke<uint32_t>(
        0xAEF704E212175383ULL, probeHandle, hit, endPos, normal, hitEntRaw, FALSE);
    if (status != 2U || (hit[0] & 0xFFULL) == 0ULL) return;

    Vector3 hitV3{};
    std::memcpy(&hitV3, endPos, sizeof(hitV3));
    Entity hitEnt{hitEntRaw[0], hitEntRaw[1]};

    impactCooldown_ = 0.14f;
    switch (st_.impactMode) {
    case ImpactGunMode::Explosive:
        FIRE::ADD_EXPLOSION(hitV3, 2, 1.5f, TRUE, FALSE, 0.35f);
        break;
    case ImpactGunMode::Incendiary:
        FIRE::START_SCRIPT_FIRE(hitV3, 0.0f, 0, 0.0f, 0);
        break;
    case ImpactGunMode::FirePool:
        FIRE::ADD_EXPLOSION(hitV3, 3, 1.2f, TRUE, FALSE, 0.2f);
        FIRE::START_SCRIPT_FIRE(hitV3, 0.0f, 0, 0.0f, 0);
        FIRE::START_SCRIPT_FIRE(Vector3{hitV3.x + 1.1f, hitV3.y, hitV3.z, 0.0f}, 0.0f, 0, 0.0f, 0);
        FIRE::START_SCRIPT_FIRE(Vector3{hitV3.x - 1.1f, hitV3.y, hitV3.z, 0.0f}, 0.0f, 0, 0.0f, 0);
        break;
    case ImpactGunMode::ShockEmp:
        FIRE::ADD_EXPLOSION(hitV3, 29, 2.0f, TRUE, FALSE, 0.25f);
        if (hitEnt.valid() && hitEnt != me && ENTITY::DOES_ENTITY_EXIST(hitEnt)) {
            if (ENTITY::IS_ENTITY_A_PED(hitEnt) != FALSE) {
                PED::SET_PED_CAN_RAGDOLL(hitEnt, TRUE);
                ENTITY::APPLY_FORCE_TO_ENTITY(
                    hitEnt, 1, Vector3{0.0f, 0.0f, 6.0f, 0.0f}, Vector3{0, 0, 0, 0},
                    0, FALSE, TRUE, TRUE, FALSE, TRUE);
            } else if (ENTITY::IS_ENTITY_A_VEHICLE(hitEnt) != FALSE) {
                ENTITY::SET_ENTITY_VELOCITY(hitEnt, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
            }
        }
        break;
    case ImpactGunMode::RagdollLaunch:
        if (hitEnt.valid() && hitEnt != me && ENTITY::DOES_ENTITY_EXIST(hitEnt)) {
            if (ENTITY::IS_ENTITY_A_PED(hitEnt) != FALSE) {
                PED::SET_PED_CAN_RAGDOLL(hitEnt, TRUE);
                PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(hitEnt, 0xFFFFFFFFU);
            }
            const Vec3 launch = camBasis.forward * 45.0f + Vec3{0.0f, 0.0f, 38.0f};
            ENTITY::APPLY_FORCE_TO_ENTITY(
                hitEnt, 1, ToV3(launch), Vector3{0, 0, 0, 0}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        }
        break;
    case ImpactGunMode::OneShotKill:
        if (hitEnt.valid() && hitEnt != me && ENTITY::DOES_ENTITY_EXIST(hitEnt)) {
            if (ENTITY::IS_ENTITY_A_PED(hitEnt) != FALSE) {
                ENTITY::SET_ENTITY_HEALTH(hitEnt, 0, me, FALSE, FALSE);
            } else if (ENTITY::IS_ENTITY_A_VEHICLE(hitEnt) != FALSE) {
                FIRE::ADD_EXPLOSION(hitV3, 7, 1.5f, TRUE, FALSE, 0.3f);
            }
        }
        break;
    case ImpactGunMode::HealShot:
        if (hitEnt.valid() && ENTITY::DOES_ENTITY_EXIST(hitEnt)) {
            if (ENTITY::IS_ENTITY_A_PED(hitEnt) != FALSE) {
                const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(hitEnt, FALSE);
                if (maxHp > 0) ENTITY::SET_ENTITY_HEALTH(hitEnt, maxHp, Entity{}, FALSE, FALSE);
                PED::CLEAR_PED_BLOOD_DAMAGE(hitEnt);
            } else if (ENTITY::IS_ENTITY_A_VEHICLE(hitEnt) != FALSE) {
                VEHICLE::SET_VEHICLE_FIXED(hitEnt);
            }
        }
        break;
    case ImpactGunMode::TeleportGun:
        TeleportToCoords(FromV3(hitV3), true, "Bullet Spot", true);
        break;
    case ImpactGunMode::DeleteGun:
        if (hitEnt.valid() && hitEnt != me) {
            DeleteEntitySafe(hitEnt);
        }
        break;
    case ImpactGunMode::ForceGun:
        if (hitEnt.valid() && hitEnt != me && ENTITY::DOES_ENTITY_EXIST(hitEnt)) {
            const Vec3 impulse = camBasis.forward * 65.0f + Vec3{0.0f, 0.0f, 18.0f};
            ENTITY::APPLY_FORCE_TO_ENTITY(
                hitEnt, 1, ToV3(impulse), Vector3{0, 0, 0, 0}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        }
        break;
    default:
        break;
    }
}

namespace {

bool IsHeldWeaponGun(uint32_t w) noexcept {
    if (w == 0 || w == 0x5595784Fu) return false;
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
    if (cache.size() < 256) cache.push_back({w, gun});
    return gun;
}

bool IsPedAliveSafe(const Ped& p) noexcept {
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return false;
    if (ENTITY::IS_ENTITY_DEAD(p) != FALSE) return false;
    // Never call IS_PED_DEAD_OR_DYING in per-tick scans (can hang GTA VI 1.0.2.1).
    return ENTITY::GET_ENTITY_HEALTH(p) > 10;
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
        if (e.valid()) {
            if (!accept(e)) break;
        }
    }
    return true;
}

} // namespace

bool StarNativeEngine::ProjectWorldToScreen(
    const Vec3& worldPos,
    const Vec3& camPos,
    const BasisVectors& camBasis,
    float camFovDeg,
    float& outSx,
    float& outSy) const noexcept {
    alignas(16) float sx[4] = {};
    alignas(16) float sy[4] = {};
    if (GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(
            ToV3(worldPos), reinterpret_cast<Any>(sx), reinterpret_cast<Any>(sy)) != FALSE) {
        if (std::isfinite(sx[0]) && std::isfinite(sy[0]) &&
            sx[0] >= 0.0f && sx[0] <= 1.0f && sy[0] >= 0.0f && sy[0] <= 1.0f) {
            outSx = sx[0];
            outSy = sy[0];
            return true;
        }
    }

    const Vec3 d = worldPos - camPos;
    const float zf = Dot(d, camBasis.forward);
    if (zf < 0.2f) return false;
    const float fov = (std::isfinite(camFovDeg) && camFovDeg > 10.0f && camFovDeg < 150.0f) ? camFovDeg : 55.0f;
    const float th = std::tan(fov * 0.5f * kDegToRad);
    if (th <= 1e-4f) return false;
    constexpr float kAspect = 16.0f / 9.0f;
    const float nx = Dot(d, camBasis.right) / (zf * th * kAspect);
    const float ny = Dot(d, camBasis.up) / (zf * th);
    const float px = 0.5f + 0.5f * nx;
    const float py = 0.5f - 0.5f * ny;
    if (px < 0.0f || px > 1.0f || py < 0.0f || py > 1.0f) return false;
    outSx = px;
    outSy = py;
    return true;
}

void StarNativeEngine::HandleSilentAimTick(const Ped& me, const Vehicle& myVeh, float dt) {
    if (st_.silentAimMode == SilentAimMode::Off) {
        if (st_.silentAimArmed || st_.silentAimLocked || !silentCandidates_.empty()) {
            ClearSilentAimTracking();
        }
        return;
    }

    if (st_.noClip || !IsPedAliveSafe(me)) {
        ClearSilentAimTracking();
        return;
    }

    // 1. Settle previously fired bullets (0.15s health-check fallback so shots always register).
    for (size_t i = 0; i < silentInFlight_.size();) {
        silentInFlight_[i].remainSec -= dt;
        if (silentInFlight_[i].remainSec > 0.0f) {
            ++i;
            continue;
        }
        const SilentShotInFlight shot = silentInFlight_[i];
        silentInFlight_.erase(silentInFlight_.begin() + static_cast<ptrdiff_t>(i));
        if (!IsPedAliveSafe(shot.target)) continue;
        const int hp = ENTITY::GET_ENTITY_HEALTH(shot.target);
        if (hp < shot.hpBefore) continue; // bullet already landed
        const int nextHp = (hp > shot.damage) ? (hp - shot.damage) : 0;
        ENTITY::SET_ENTITY_HEALTH(shot.target, nextHp, me, FALSE, FALSE);
        if (nextHp == 0) {
            const Vec3 imp = shot.dir * 6.0f + Vec3{0.0f, 0.0f, 1.5f};
            ENTITY::APPLY_FORCE_TO_ENTITY(
                shot.target, 1, ToV3(imp), Vector3{0, 0, 0, 0}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);
            if (silentLockedPed_ == shot.target) {
                silentLockedPed_ = Ped{};
                st_.silentAimLocked = false;
            }
        }
        for (auto& other : silentInFlight_) {
            if (other.target == shot.target) other.hpBefore -= (hp - nextHp);
        }
    }

    if (silentShotCooldown_ > 0.0f) silentShotCooldown_ -= dt;
    silentScanTimer_ -= dt;
    silentSelectTimer_ -= dt;

    // 2. Refresh held gun & candidate ped list (4 Hz).
    if (silentScanTimer_ <= 0.0f) {
        silentScanTimer_ = 0.25f;
        alignas(16) uint64_t curWep[2] = {};
        WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(curWep), 0, FALSE);
        silentHeldWeapon_ = static_cast<uint32_t>(curWep[0]);
        st_.silentAimArmed = IsHeldWeaponGun(silentHeldWeapon_);

        silentCandidates_.clear();
        if (st_.silentAimArmed) {
            const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
            const float reach = st_.silentAimMaxDist + 20.0f;
            auto addCand = [&](const Entity& e) -> bool {
                if (silentCandidates_.size() >= 64U) return false;
                if (!e.valid() || e == me) return true;
                for (const Ped& ex : silentCandidates_) {
                    if (ex == e) return true;
                }
                if (!ENTITY::DOES_ENTITY_EXIST(e) || !ENTITY::IS_ENTITY_A_PED(e)) return true;
                if (PED::IS_PED_A_PLAYER(e) != FALSE) return true;
                if (!IsPedAliveSafe(e) || PED::IS_PED_HUMAN(e) == FALSE) return true;
                const Vec3 pPos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
                if (Distance(pPos, mePos) > reach) return true;
                silentCandidates_.push_back(e);
                return silentCandidates_.size() < 64U;
            };
            (void)ScanManagedNearbyPeds(me, addCand);
            const size_t initialCount = silentCandidates_.size();
            if (initialCount >= 12U) {
                const size_t start = initialCount - 4U;
                for (size_t i = start; i < initialCount && silentCandidates_.size() < 64U; ++i) {
                    const Ped seed = silentCandidates_[i];
                    (void)ScanManagedNearbyPeds(seed, addCand);
                }
            }
        }
    }

    if (!st_.silentAimArmed) {
        silentLockedPed_ = Ped{};
        st_.silentAimLocked = false;
        return;
    }

    const Vec3 camPos = FromV3(CAM::GET_FINAL_RENDERED_CAM_COORD());
    const float camFov = CAM::GET_FINAL_RENDERED_CAM_FOV();
    st_.silentAimFovRadiusY = SilentAimScreenRadiusY(st_.silentAimFovDeg, camFov);

    BasisVectors camBasis{};
    if (!ReadInProcessCameraBasis(camBasis)) return;

    const bool shooting = (silentShotCooldown_ <= 0.0f) && (PED::IS_PED_SHOOTING(me) != FALSE);
    const bool needVisualLock = st_.silentAimShowFov || st_.silentAimShowLock;
    if (!shooting && !needVisualLock) {
        silentLockedPed_ = Ped{};
        st_.silentAimLocked = false;
        return;
    }

    // 3. Pick best target within adjustable FOV cone & selected body part (Head / Chest / Arms / Legs).
    if (shooting || silentSelectTimer_ <= 0.0f) {
        silentSelectTimer_ = 1.0f / 20.0f;
        const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
        Vec3 localOffsets[2]{};
        const int offCount = GetSilentAimLocalOffsets(static_cast<int>(st_.silentAimPart), localOffsets);

        struct RankedCandidate {
            Ped ped{};
            Vec3 aimPos{};
            float angleDeg = 180.0f;
            float dist = 0.0f;
            float sx = 0.5f;
            float sy = 0.5f;
        };
        std::vector<RankedCandidate> ranked;
        ranked.reserve(silentCandidates_.size());

        for (const Ped& p : silentCandidates_) {
            if (!IsPedAliveSafe(p)) continue;
            if (myVeh.valid() && PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) != FALSE &&
                PED::GET_VEHICLE_PED_IS_USING(p, FALSE) == myVeh) {
                continue;
            }
            if (st_.silentAimFilter == SilentAimFilter::HostileOnly &&
                PED::IS_PED_IN_COMBAT(p, me) == FALSE) {
                continue;
            }
            const Vec3 pOrigin = FromV3(ENTITY::GET_ENTITY_COORDS(p, TRUE));
            const float dist = Distance(pOrigin, mePos);
            if (!(dist >= 0.5f && dist <= st_.silentAimMaxDist)) continue;

            float bestAngle = 180.0f;
            Vec3 bestPt{};
            for (int k = 0; k < offCount; ++k) {
                const Vec3 pt = FromV3(ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p, ToV3(localOffsets[k])));
                const float ang = SilentAimAngleDeg(camPos, camBasis.forward, pt);
                if (ang < bestAngle) {
                    bestAngle = ang;
                    bestPt = pt;
                }
            }
            if (!(bestAngle <= st_.silentAimFovDeg)) continue;

            float sx = 0.5f, sy = 0.5f;
            if (!ProjectWorldToScreen(bestPt, camPos, camBasis, camFov, sx, sy)) continue;
            ranked.push_back({p, bestPt, bestAngle, dist, sx, sy});
        }

        std::sort(ranked.begin(), ranked.end(), [](const RankedCandidate& a, const RankedCandidate& b) {
            return a.angleDeg < b.angleDeg;
        });

        silentLockedPed_ = Ped{};
        st_.silentAimLocked = false;
        const Entity losIgnore = myVeh.valid() ? static_cast<Entity>(myVeh) : static_cast<Entity>(me);
        int probes = 0;
        for (const auto& cand : ranked) {
            if (st_.silentAimLos) {
                if (probes++ >= 3) break;
                const int h = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(
                    ToV3(camPos), ToV3(cand.aimPos), -1, losIgnore, 7);
                alignas(16) uint64_t hit[2] = {}, endP[2] = {}, norm[2] = {}, entRaw[2] = {};
                const uint32_t st = vh::invoke<uint32_t>(
                    0xAEF704E212175383ULL, h, hit, endP, norm, entRaw, FALSE);
                if (st == 2U && (hit[0] & 0xFFULL) != 0ULL) {
                    Entity hitEnt{entRaw[0], entRaw[1]};
                    Vector3 hitV3{};
                    std::memcpy(&hitV3, endP, sizeof(hitV3));
                    const bool hitTarget = (hitEnt == cand.ped) ||
                        (Distance(FromV3(hitV3), cand.aimPos) <= 0.65f) ||
                        (hitEnt.valid() && PED::IS_PED_IN_ANY_VEHICLE(cand.ped, FALSE, FALSE, FALSE) != FALSE &&
                         PED::GET_VEHICLE_PED_IS_USING(cand.ped, FALSE) == hitEnt);
                    if (!hitTarget) continue;
                }
            }
            silentLockedPed_ = cand.ped;
            silentLockedPos_ = cand.aimPos;
            st_.silentAimLocked = true;
            st_.silentAimLockSx = cand.sx;
            st_.silentAimLockSy = cand.sy;
            st_.silentAimLockDist = cand.dist;
            break;
        }
    } else if (st_.silentAimLocked && silentLockedPed_.valid()) {
        // Track locked ped smoothly between full re-selects.
        if (!IsPedAliveSafe(silentLockedPed_)) {
            silentLockedPed_ = Ped{};
            st_.silentAimLocked = false;
        } else {
            Vec3 localOffsets[2]{};
            const int offCount = GetSilentAimLocalOffsets(static_cast<int>(st_.silentAimPart), localOffsets);
            float bestAngle = 180.0f;
            Vec3 bestPt{};
            for (int k = 0; k < offCount; ++k) {
                const Vec3 pt = FromV3(ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(
                    silentLockedPed_, ToV3(localOffsets[k])));
                const float ang = SilentAimAngleDeg(camPos, camBasis.forward, pt);
                if (ang < bestAngle) {
                    bestAngle = ang;
                    bestPt = pt;
                }
            }
            float sx = 0.5f, sy = 0.5f;
            if (bestAngle <= st_.silentAimFovDeg &&
                ProjectWorldToScreen(bestPt, camPos, camBasis, camFov, sx, sy)) {
                silentLockedPos_ = bestPt;
                st_.silentAimLockSx = sx;
                st_.silentAimLockSy = sy;
            } else {
                silentLockedPed_ = Ped{};
                st_.silentAimLocked = false;
                silentSelectTimer_ = 0.0f;
            }
        }
    }

    // 4. Fire Silent Aim shot when player shoots!
    if (shooting && st_.silentAimLocked && silentLockedPed_.valid()) {
        silentShotCooldown_ = 0.05f;
        const Vec3 dir = NormalizeOrDefault(silentLockedPos_ - camPos, camBasis.forward);
        float mult = 1.0f;
        if (st_.silentAimPart == SilentAimPart::Head) mult = 2.0f;
        else if (st_.silentAimPart == SilentAimPart::Arms || st_.silentAimPart == SilentAimPart::Legs) mult = 0.75f;
        const int dmg = std::max(10, static_cast<int>(std::round(static_cast<float>(st_.silentAimDamage) * mult)));
        const int hpBefore = ENTITY::GET_ENTITY_HEALTH(silentLockedPed_);

        if (st_.silentAimMode == SilentAimMode::DirectHit) {
            const int nextHp = (hpBefore > dmg) ? (hpBefore - dmg) : 0;
            ENTITY::SET_ENTITY_HEALTH(silentLockedPed_, nextHp, me, FALSE, FALSE);
            if (nextHp == 0) {
                const Vec3 imp = dir * 6.0f + Vec3{0.0f, 0.0f, 1.5f};
                ENTITY::APPLY_FORCE_TO_ENTITY(
                    silentLockedPed_, 1, ToV3(imp), Vector3{0, 0, 0, 0}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);
                silentLockedPed_ = Ped{};
                st_.silentAimLocked = false;
            }
        } else {
            // Bullet mode: fire a real bullet across the selected hitbox point + queue 0.15s settlement.
            const Vec3 from = silentLockedPos_ - dir * 0.60f;
            const Vec3 through = silentLockedPos_ + dir * 1.20f;
            MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS(
                ToV3(from), ToV3(through), dmg, TRUE, silentHeldWeapon_, me, TRUE, 300.0f, FALSE);
            if (silentInFlight_.size() < 16U) {
                silentInFlight_.push_back({silentLockedPed_, silentHeldWeapon_, hpBefore, dmg, dir, 0.15f});
            }
        }
    }
}

namespace {

// Verified GTA VI 1.0.2.1 script struct layout from game_scarlett_master.exe
// 0x1437C0750 (field copier) + 0x1444DFCE0 (CTaskMelee grapple builder).
// CRITICAL: at 0x1444E000D, r9b = [rsi+0x20] ^ 1, so flag20 MUST be 0 to initiate
// the grapple as attacker! And actionHash (+0x24) MUST be a live CActionResult hash
// from g_ActionManager (GAME_BASE + 0xABB6490) or 0x1444DFE2F skips StartAction.
struct alignas(16) GrappleTaskArgs1021 {
    Entity ped{};            // +0x00 (16 bytes): initiating ped
    Entity targetPed{};      // +0x10 (16 bytes): target ped
    uint8_t flag20 = 0;      // +0x20: 0 => r9b = 1 (initiator/attacker role)
    uint8_t forceInstant = 0;// +0x21: passed to CTaskMelee::StartAction for immediate entry
    uint8_t flag22 = 0;      // +0x22
    uint8_t pad23 = 0;       // +0x23
    uint32_t actionHash = 0; // +0x24: verified CActionResult hash in g_ActionManager
    uint32_t field28 = 0;    // +0x28
    uint32_t field2C = 0;    // +0x2C
    uint32_t field30 = 0;    // +0x30
    uint32_t field34 = 0;    // +0x34
    uint32_t field38 = 0;    // +0x38
    uint32_t styleHash = 0;  // +0x3C: optional grapple style hash (0 = contextual auto)
    uint32_t flags = 0;      // +0x40: OR'd with 0x22000 by TASK_GRAPPLE / TASK_PUT_PED_DIRECTLY_INTO_GRAPPLE
    uint32_t pad44[3]{};     // pad to 0x50
};
static_assert(sizeof(GrappleTaskArgs1021) == 0x50, "GrappleTaskArgs1021 layout mismatch");

uint32_t MmaBrawlingHash(MmaStyle style) noexcept {
    // Verified hashes from fight_club.dll style table (RVA 0x13AD2C):
    //   joaat("bs_bjj") = 0xC4C51224, joaat("bs_lucia") = 0x1F1BEC15, joaat("bs_counter") = 0xA32F6271.
    switch (style) {
    case MmaStyle::Bjj:      return 0xC4C51224U;
    case MmaStyle::LuciaMma: return 0x1F1BEC15U;
    case MmaStyle::Counter:  return 0xA32F6271U;
    default:                 return 0xC4C51224U;
    }
}

void StartGrappleTask(const Ped& attacker, const Ped& target, uint32_t actionHash, bool directInstant) noexcept {
    GrappleTaskArgs1021 args{};
    args.ped = attacker;
    args.targetPed = target;
    args.flag20 = 0;
    args.forceInstant = directInstant ? 1 : 0;
    args.actionHash = actionHash;
    const uint64_t ptr = reinterpret_cast<uintptr_t>(&args);
    if (directInstant) {
        vh::invoke<void>(0x776285A45FA0C0DFULL, ptr); // TASK_PUT_PED_DIRECTLY_INTO_GRAPPLE
    } else {
        (void)vh::invoke<int>(0x310515848865D005ULL, ptr); // TASK_GRAPPLE
    }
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

} // namespace

void StarNativeEngine::HandleMmaTick(const Ped& me, bool menuOpen, float dt) {
    if (!st_.mmaEnabled) {
        if (st_.mmaInFight || st_.mmaChoking || mmaOpponent_.valid() || mmaAiDamageModActive_) {
            ClearMmaTracking();
        }
        return;
    }

    if (st_.inVehicle || st_.noClip || !IsPedAliveSafe(me)) {
        st_.mmaInFight = false;
        st_.mmaOppGrounded = false;
        st_.mmaChoking = false;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
        return;
    }

    // Only active when unarmed or holding melee (never interfere with gunplay).
    alignas(16) uint64_t curWep[2] = {};
    WEAPON::GET_CURRENT_PED_WEAPON(me, reinterpret_cast<Any>(curWep), 0, FALSE);
    if (IsHeldWeaponGun(static_cast<uint32_t>(curWep[0]))) {
        st_.mmaInFight = false;
        st_.mmaOppGrounded = false;
        st_.mmaChoking = false;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
        return;
    }

    const Vec3 mePos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
    const std::optional<FightClubVenue> activeVenue = FindFightClubVenue(mePos, 12.0f);
    if (st_.mmaScope == MmaScope::FightClubOnly && !IsNearFightClubVenue(mePos, 32.0f)) {
        st_.mmaInFight = false;
        st_.mmaOppGrounded = false;
        st_.mmaChoking = false;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
        return;
    }

    const MmaDifficultyTuning tuning = GetMmaDifficultyTuning(static_cast<int>(st_.mmaDifficulty));

    // Apply BJJ/MMA brawling style to player once when enabled/changed.
    if (!mmaPlayerStyled_) {
        PED::_SET_PED_BRAWLING_STYLE(me, MmaBrawlingHash(st_.mmaStyle));
        mmaPlayerStyled_ = true;
    }

    if (mmaMoveCooldown_ > 0.0f) mmaMoveCooldown_ -= dt;
    if (mmaGroundPoundCooldown_ > 0.0f) mmaGroundPoundCooldown_ -= dt;
    if (mmaAiGroundStrikeCooldown_ > 0.0f) mmaAiGroundStrikeCooldown_ -= dt;
    mmaScanTimer_ -= dt;
    mmaCrowdCleanTimer_ -= dt;

    // 1. Find active melee / Fight Club opponent.
    // Inside a Fight Club ring, accept any living human ped standing inside the ropes even if
    // fight_club.dll temporarily drops IS_PED_IN_COMBAT during guard/stance pauses.
    if (!IsPedAliveSafe(mmaOpponent_) || mmaScanTimer_ <= 0.0f) {
        mmaScanTimer_ = 0.18f;
        Ped best{};
        float bestScore = 1e6f;

        const Entity meleeTarget = PED::GET_MELEE_TARGET_FOR_PED(me);
        if (meleeTarget.valid() && meleeTarget != me && ENTITY::IS_ENTITY_A_PED(meleeTarget) &&
            IsPedAliveSafe(meleeTarget) && PED::IS_PED_HUMAN(meleeTarget) != FALSE &&
            PED::IS_PED_A_PLAYER(meleeTarget) == FALSE) {
            const float d = Distance(mePos, FromV3(ENTITY::GET_ENTITY_COORDS(meleeTarget, TRUE)));
            if (d <= 5.5f) {
                best = meleeTarget;
                bestScore = d - 20.0f;
            }
        }

        (void)ScanManagedNearbyPeds(me, [&](const Entity& e) -> bool {
            if (!e.valid() || e == me || !ENTITY::IS_ENTITY_A_PED(e)) return true;
            if (PED::IS_PED_A_PLAYER(e) != FALSE || !IsPedAliveSafe(e) || PED::IS_PED_HUMAN(e) == FALSE) return true;
            const Vec3 pPos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
            const float d = Distance(mePos, pPos);
            if (d > 5.8f) return true;

            const bool fighting = (PED::IS_PED_IN_COMBAT(e, me) != FALSE) ||
                                  (PED::IS_PED_IN_MELEE_COMBAT(e) != FALSE) ||
                                  (PED::GET_PED_IS_BEING_GRAPPLED(e) != FALSE);
            bool inRing = false;
            if (activeVenue.has_value()) {
                const float rDist = std::hypot(pPos.x - activeVenue->center.x, pPos.y - activeVenue->center.y);
                inRing = (rDist <= activeVenue->radius + 0.55f) &&
                         (std::fabs(pPos.z - activeVenue->center.z) <= 2.2f);
            }
            if (!fighting && !inRing) return true;

            const float score = d - (inRing ? 10.0f : 0.0f) - (fighting ? 5.0f : 0.0f);
            if (score < bestScore) {
                bestScore = score;
                best = e;
            }
            return true;
        });

        if (best != mmaOpponent_) {
            mmaOpponent_ = best;
            mmaOppStuckTimer_ = 0.0f;
        }
    }

    if (!IsPedAliveSafe(mmaOpponent_)) {
        st_.mmaInFight = false;
        st_.mmaOppGrounded = false;
        st_.mmaChoking = false;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
        return;
    }

    const Vec3 oppPos = FromV3(ENTITY::GET_ENTITY_COORDS(mmaOpponent_, TRUE));
    const float dist = Distance(mePos, oppPos);
    if (dist > 6.5f) {
        st_.mmaInFight = false;
        st_.mmaOppGrounded = false;
        st_.mmaChoking = false;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
        return;
    }

    st_.mmaInFight = true;

    // Upgrade opponent to BJJ/MMA style + difficulty scaling (aggression, AI melee dmg, HP).
    if (mmaStyledOpp_ != mmaOpponent_) {
        PED::_SET_PED_BRAWLING_STYLE(mmaOpponent_, MmaBrawlingHash(st_.mmaStyle));
        PED::SET_PED_CAN_RAGDOLL(mmaOpponent_, TRUE);
        PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(mmaOpponent_, TRUE);
        PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(mmaOpponent_, 0xFFFFFFFFU);
        PED::SET_PED_COMBAT_ABILITY(mmaOpponent_, 2);  // Professional
        PED::SET_PED_COMBAT_MOVEMENT(mmaOpponent_, 3); // Aggressive close-in
        PED::SET_PED_COMBAT_RANGE(mmaOpponent_, 0);    // Near / clinch range
        // Verified 1.0.2.1 combat attributes (b1794606036.h): AlwaysFight=7, CanCharge=16, CanChaseTargetOnFoot=17, DisableFleeFromCombat=43.
        PED::SET_PED_COMBAT_ATTRIBUTES(mmaOpponent_, 7, TRUE);
        PED::SET_PED_COMBAT_ATTRIBUTES(mmaOpponent_, 16, TRUE);
        PED::SET_PED_COMBAT_ATTRIBUTES(mmaOpponent_, 17, TRUE);
        PED::SET_PED_COMBAT_ATTRIBUTES(mmaOpponent_, 43, TRUE);
        PED::SET_AI_MELEE_WEAPON_DAMAGE_MODIFIER(tuning.aiMeleeDmgMult);
        mmaAiDamageModActive_ = true;

        if (mmaBoostedOpp_ != mmaOpponent_ && tuning.oppHpScale > 1.01f) {
            const int curHp = ENTITY::GET_ENTITY_HEALTH(mmaOpponent_);
            const int curMax = ENTITY::GET_ENTITY_MAX_HEALTH(mmaOpponent_, FALSE);
            if (curHp > 50 && curMax > 0 && curMax < 900) {
                const int newMax = std::clamp(
                    static_cast<int>(std::round(static_cast<float>(curMax) * tuning.oppHpScale)),
                    curMax, 1500);
                const int newHp = std::clamp(
                    static_cast<int>(std::round(static_cast<float>(curHp) * tuning.oppHpScale)),
                    curHp, newMax);
                ENTITY::SET_ENTITY_MAX_HEALTH(mmaOpponent_, newMax);
                ENTITY::SET_ENTITY_HEALTH(mmaOpponent_, newHp, Entity{}, FALSE, FALSE);
            }
            mmaBoostedOpp_ = mmaOpponent_;
        }

        mmaStyledOpp_ = mmaOpponent_;
        mmaAiGrappleTimer_ = std::min(mmaAiGrappleTimer_, tuning.aiGrappleBaseSec * 0.75f);
    }

    const bool oppRagdoll = (PED::IS_PED_RAGDOLL(mmaOpponent_) != FALSE);
    const bool oppGettingUp = (TASK::IS_PED_GETTING_UP(mmaOpponent_) != FALSE);
    const bool oppLow = (oppPos.z < mePos.z - 0.38f);
    st_.mmaOppGrounded = oppRagdoll || oppGettingUp || oppLow;

    const bool anyGrapple =
        (PED::GET_PED_GRAPPLE_STATE(me) != 0) ||
        (PED::GET_PED_IS_BEING_GRAPPLED(me) != FALSE) ||
        (PED::GET_PED_IS_BEING_GRAPPLED(mmaOpponent_) != FALSE);

    // 2. Ring Rope & Crowd Anti-Stuck Recovery inside Fight Club venues.
    if (st_.mmaAntiStuck && activeVenue.has_value()) {
        if (!st_.mmaOppGrounded && !anyGrapple && dist > 1.75f) {
            const float oppSpeed = ENTITY::GET_ENTITY_SPEED(mmaOpponent_);
            const float oppRingDist = std::hypot(
                oppPos.x - activeVenue->center.x, oppPos.y - activeVenue->center.y);
            if (oppSpeed < 0.14f || oppRingDist > activeVenue->radius - 0.20f) {
                mmaOppStuckTimer_ += dt;
                if (mmaOppStuckTimer_ >= 1.1f) {
                    mmaOppStuckTimer_ = 0.0f;
                    const Vec3 safePos = ComputeRingCenterNudge(oppPos, *activeVenue, 0.80f);
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(mmaOpponent_, ToV3(safePos), FALSE, FALSE, FALSE, 0.0f);
                    TASK::CLEAR_PED_TASKS(mmaOpponent_, FALSE, FALSE);
                    TASK::TASK_COMBAT_PED(mmaOpponent_, me, 0U, 0, 0, 0);
                }
            } else {
                mmaOppStuckTimer_ = std::max(0.0f, mmaOppStuckTimer_ - dt * 2.0f);
            }
        } else {
            mmaOppStuckTimer_ = 0.0f;
        }

        if (mmaCrowdCleanTimer_ <= 0.0f) {
            mmaCrowdCleanTimer_ = 1.0f;
            (void)ScanManagedNearbyPeds(me, [&](const Entity& e) -> bool {
                if (!e.valid() || e == me || e == mmaOpponent_ || !ENTITY::IS_ENTITY_A_PED(e)) return true;
                if (PED::IS_PED_A_PLAYER(e) != FALSE || !IsPedAliveSafe(e) || PED::IS_PED_HUMAN(e) == FALSE) return true;
                if (PED::IS_PED_IN_COMBAT(e, me) != FALSE || PED::GET_PED_IS_BEING_GRAPPLED(e) != FALSE) return true;
                const Vec3 pPos = FromV3(ENTITY::GET_ENTITY_COORDS(e, TRUE));
                if (std::fabs(pPos.z - activeVenue->center.z) > 2.0f) return true;
                const float rDist = std::hypot(pPos.x - activeVenue->center.x, pPos.y - activeVenue->center.y);
                if (rDist < activeVenue->radius - 0.15f) {
                    const Vec3 pushed = ComputeCrowdPushOut(pPos, *activeVenue, 0.65f);
                    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, ToV3(pushed), FALSE, FALSE, FALSE, 0.0f);
                }
                return true;
            });
        }
    }

    // 3. Read player MMA move inputs (only when Star menu is closed).
    bool clinchPressed = false;
    bool takedownPressed = false;
    bool groundPressed = false;
    bool chokeHeld = false;
    if (!menuOpen) {
        VhPad pad{};
        const bool hasPad = PollViceHookPad(pad);
        const bool lb = hasPad && ((pad.buttons & 0x0100U) != 0U);

        const bool clinchDown = ((GetAsyncKeyState('G') & 0x8000) != 0) ||
                                ((GetAsyncKeyState(VK_XBUTTON1) & 0x8000) != 0) ||
                                (lb && ((pad.buttons & 0x2000U) != 0U));
        const bool takedownDown = ((GetAsyncKeyState('T') & 0x8000) != 0) ||
                                  ((GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0) ||
                                  (lb && ((pad.buttons & 0x1000U) != 0U));
        const bool groundDown = ((GetAsyncKeyState('F') & 0x8000) != 0) ||
                                (st_.mmaOppGrounded && (((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                                                        (hasPad && !lb && ((pad.buttons & 0x2000U) != 0U))));
        chokeHeld = ((GetAsyncKeyState('H') & 0x8000) != 0) || (lb && ((pad.buttons & 0x4000U) != 0U));

        clinchPressed = clinchDown && !mmaPrevClinchKey_;
        takedownPressed = takedownDown && !mmaPrevTakedownKey_;
        groundPressed = groundDown && !mmaPrevGroundKey_;
        mmaPrevClinchKey_ = clinchDown;
        mmaPrevTakedownKey_ = takedownDown;
        mmaPrevGroundKey_ = groundDown;
    }

    const float oppHeading = WrapHeading360(ENTITY::GET_ENTITY_HEADING(mmaOpponent_));
    const Vec3 toOppDir = NormalizeOrDefault({oppPos.x - mePos.x, oppPos.y - mePos.y, 0.0f}, {0.0f, 1.0f, 0.0f});
    const float faceOppYaw = WrapHeading360(std::atan2(-toOppDir.x, toOppDir.y) * 57.29577951308232f);

    // 4. Active Grapple Finisher / Heavy Strike (press T/Mouse5/LB+A while already clinched!)
    if (anyGrapple && takedownPressed && mmaMoveCooldown_ <= 0.0f) {
        mmaMoveCooldown_ = 1.15f;
        const uint32_t finHash = SelectDirectionalGrappleAction(mePos, oppPos, oppHeading, 3);
        (void)PED::_SET_PED_MELEE_ACTION(me, finHash);
        SetBanner(finHash == 0xD665CDEFU ? "MMA: Back Suplex Takedown!" : "MMA: Heavy Grapple Strike!", true);
        return;
    }

    // 5. Wrestling Clinch / Mount Grapple (G / Mouse4 / LB+B) - no player warp!
    if (clinchPressed && mmaMoveCooldown_ <= 0.0f && !st_.mmaOppGrounded && !anyGrapple && dist <= 3.2f) {
        mmaMoveCooldown_ = 0.95f;
        PED::SET_PED_DESIRED_HEADING(me, faceOppYaw);
        const uint32_t clinchHash = SelectDirectionalGrappleAction(mePos, oppPos, oppHeading, 0);
        StartGrappleTask(me, mmaOpponent_, clinchHash, true);
        SetBanner("MMA: Wrestling Clinch!", true);
        return;
    }

    // 6. Double-Leg / Rear Takedown (T / Mouse5 / LB+A) - tight downward slam, no player warp!
    if (st_.mmaTakedowns && takedownPressed && mmaMoveCooldown_ <= 0.0f && !st_.mmaOppGrounded && !anyGrapple && dist <= 3.4f) {
        mmaMoveCooldown_ = 1.55f;
        PED::SET_PED_DESIRED_HEADING(me, faceOppYaw);
        const uint32_t tdHash = SelectDirectionalGrappleAction(mePos, oppPos, oppHeading, 1);
        StartGrappleTask(me, mmaOpponent_, tdHash, false);
        PED::SET_PED_CAN_RAGDOLL(mmaOpponent_, TRUE);
        PED::CLEAR_RAGDOLL_BLOCKING_FLAGS(mmaOpponent_, 0xFFFFFFFFU);
        const Vec3 slamImp = ComputeTakedownImpulse(mePos, oppPos);
        ENTITY::APPLY_FORCE_TO_ENTITY(
            mmaOpponent_, 1, ToV3(slamImp), Vector3{0.0f, 0.0f, -0.35f, 0.0f},
            0, FALSE, TRUE, TRUE, FALSE, TRUE);
        const int hp = ENTITY::GET_ENTITY_HEALTH(mmaOpponent_);
        const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(mmaOpponent_, FALSE);
        const int nextHp = ComputeTakedownPostHp(hp, maxHp, tuning.takedownDmg);
        if (nextHp < hp) {
            ENTITY::SET_ENTITY_HEALTH(mmaOpponent_, nextHp, me, FALSE, FALSE);
        }
        SetBanner("MMA: Takedown! F/LMB Ground & Pound or Hold H Choke", true);
        return;
    }

    // 7. Ground-and-Pound (F / LMB / Pad B over downed opponent within 2.5m) - pure downward pin!
    if (st_.mmaGroundPound && st_.mmaOppGrounded && groundPressed &&
        mmaGroundPoundCooldown_ <= 0.0f && dist <= 2.5f) {
        mmaGroundPoundCooldown_ = 0.46f;
        PED::SET_PED_DESIRED_HEADING(me, faceOppYaw);
        ENTITY::APPLY_FORCE_TO_ENTITY(
            mmaOpponent_, 1, Vector3{0.0f, 0.0f, -4.5f, 0.0f},
            Vector3{0.0f, 0.0f, 0.20f, 0.0f}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);
        const int hp = ENTITY::GET_ENTITY_HEALTH(mmaOpponent_);
        const int nextHp = ComputeGroundPoundPostHp(hp, tuning.groundPoundDmg);
        ENTITY::SET_ENTITY_HEALTH(mmaOpponent_, nextHp, me, FALSE, FALSE);
        if (nextHp == 0) {
            SetBanner("MMA: TKO by Ground & Pound!", true);
            mmaOpponent_ = Ped{};
            st_.mmaOppGrounded = false;
        }
        return;
    }

    // 8. Choke / Submission Hold (Hold H or LB+X within 2.3m) with opponent counter-resistance!
    const bool canChoke = st_.mmaChokeHolds && chokeHeld && dist <= 2.3f;
    if (canChoke) {
        if (!st_.mmaChoking && !anyGrapple && mmaMoveCooldown_ <= 0.0f) {
            mmaMoveCooldown_ = 0.85f;
            PED::SET_PED_DESIRED_HEADING(me, faceOppYaw);
            const uint32_t chokeHash = SelectDirectionalGrappleAction(mePos, oppPos, oppHeading, 2);
            StartGrappleTask(me, mmaOpponent_, chokeHash, true);
        }
        st_.mmaChoking = true;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, true, tuning.chokeSeconds);
        // Opponent actively resists the choke: drains stamina & chips minor counter-damage.
        if (!st_.infStamina) {
            (void)PED::_CHANGE_PED_STAMINA(me, -12.0f * dt);
        }
        if (!st_.godMode) {
            mmaChokeChipAccum_ += tuning.chokeCounterDps * dt;
            if (mmaChokeChipAccum_ >= 2.0f) {
                const int chip = static_cast<int>(mmaChokeChipAccum_);
                mmaChokeChipAccum_ -= static_cast<float>(chip);
                const int myHp = ENTITY::GET_ENTITY_HEALTH(me);
                if (myHp > 25) {
                    ENTITY::SET_ENTITY_HEALTH(me, std::max(25, myHp - chip), mmaOpponent_, FALSE, FALSE);
                }
            }
        }
        if (st_.mmaChokeProgress >= 0.999f) {
            ENTITY::SET_ENTITY_HEALTH(mmaOpponent_, 0, me, FALSE, FALSE);
            st_.mmaChoking = false;
            st_.mmaChokeProgress = 0.0f;
            mmaChokeChipAccum_ = 0.0f;
            mmaOpponent_ = Ped{};
            SetBanner("MMA: Opponent Tapped Out! (Submission)", true);
            return;
        }
    } else {
        if (st_.mmaChoking && st_.mmaChokeProgress > 0.20f) {
            // Releasing a choke partway lets the opponent scramble and counter quickly.
            mmaAiGrappleTimer_ = std::min(mmaAiGrappleTimer_, 0.9f);
        }
        st_.mmaChoking = false;
        mmaChokeChipAccum_ = 0.0f;
        st_.mmaChokeProgress = AdvanceChokeProgress(st_.mmaChokeProgress, dt, false);
    }

    // 9. Active Opponent AI Grapples, Takedowns & Ground Strikes against YOU!
    const bool meRagdoll = (PED::IS_PED_RAGDOLL(me) != FALSE);
    if (meRagdoll && !st_.mmaOppGrounded && dist <= 2.4f && mmaAiGroundStrikeCooldown_ <= 0.0f) {
        mmaAiGroundStrikeCooldown_ = 0.78f;
        if (!st_.godMode) {
            const int myHp = ENTITY::GET_ENTITY_HEALTH(me);
            const int nextMyHp = ComputeGroundPoundPostHp(myHp, tuning.aiGroundStrikeDmg);
            ENTITY::SET_ENTITY_HEALTH(me, nextMyHp, mmaOpponent_, FALSE, FALSE);
        }
    } else if (st_.mmaAiGrapple != MmaAiAggression::Off && !anyGrapple && !st_.mmaOppGrounded &&
               !meRagdoll && dist <= 2.75f) {
        mmaAiGrappleTimer_ -= dt;
        if (mmaAiGrappleTimer_ <= 0.0f) {
            const float aggScale = (st_.mmaAiGrapple == MmaAiAggression::High) ? 0.65f
                                 : (st_.mmaAiGrapple == MmaAiAggression::Low)  ? 1.45f
                                 : 1.00f;
            mmaAiGrappleTimer_ = tuning.aiGrappleBaseSec * aggScale;

            const float meHeading = WrapHeading360(ENTITY::GET_ENTITY_HEADING(me));
            const bool shootTakedown = ((mmaAiMoveCounter_++ & 1U) != 0U);
            const uint32_t aiHash = SelectDirectionalGrappleAction(oppPos, mePos, meHeading, shootTakedown ? 1 : 0);
            StartGrappleTask(mmaOpponent_, me, aiHash, !shootTakedown);
            if (shootTakedown && !st_.noRagdoll && dist <= 2.15f) {
                const Vec3 aiImp = ComputeTakedownImpulse(oppPos, mePos);
                ENTITY::APPLY_FORCE_TO_ENTITY(
                    me, 1, ToV3(aiImp), Vector3{0.0f, 0.0f, -0.35f, 0.0f},
                    0, FALSE, TRUE, TRUE, FALSE, TRUE);
            }
        }
    }
}

namespace {

struct CharRosterLive {
    const char* name = "";
    uint32_t keyHash = 0;  // RosterByKey (0x141b36c20) key: 0x257E5BAC Jason / 0x2FE5AF54 Lucia
    uint32_t charHash = 0; // RosterByHash (0x140c18350) hash: 0x072B3FF4 Jason / 0xD058819F Lucia
    uint32_t catHash = 0;  // CStatsDataMgr category hash
    uint64_t entry = 0;    // Swiss-table slot base (CCharacterProfile* starts at entry + 0x08)
    uint64_t pedPtr = 0;
    uint64_t attrComp = 0;
};

// Verified GTA VI 1.0.2.1 script natives operating directly on CCharacterProfile (via RosterByKey 0x141b36c20):
//   0x4FA3A918D3A62600 -> 0x14450FB70(keyHash, float score)    : sets [val + 0x144] (entry + 0x14C)
//   0xB99BA0E3611EFFBB -> 0x14450FBE0(keyHash, int lockState)  : sets [val + 0x148] (entry + 0x150)
//   0x7EC277E8679C958F -> 0x14450FBA0(keyHash, BOOL lockFlag)  : sets [val + 0x14C] (entry + 0x154)
//   0xDBC5FD94E329B1B7 -> 0x144516290(keyHash) -> float        : reads [val + 0x144] (entry + 0x14C)
//   0x6FD083FFCF8D1155 -> 0x1445162C0(keyHash) -> int          : RankClassifier([val + 0x144])
//   0xC9441974E6FA0BD7 -> 0x144C03DC0(keyHash, attrIdx, rank)  : writes SaveAttrs[attrIdx], updates live CPed
//                                                                (mod1/mod2/listeners/nextPts/BODYMUSCLE), and
//                                                                dispatches RAGE Event 0x233 (AttributesChanged).
constexpr uint64_t kNativeSetCharProfileScore = 0x4FA3A918D3A62600ULL;
constexpr uint64_t kNativeSetCharProfileState = 0xB99BA0E3611EFFBBULL;
constexpr uint64_t kNativeSetCharProfileLock  = 0x7EC277E8679C958FULL;
constexpr uint64_t kNativeGetCharProfileScore = 0xDBC5FD94E329B1B7ULL;
constexpr uint64_t kNativeGetCharProfileRank  = 0x6FD083FFCF8D1155ULL;
constexpr uint64_t kNativeSetCharSaveAttr     = 0xC9441974E6FA0BD7ULL;

struct StatSlotDef {
    const char* label;
    int primaryIdx;
    int pairedIdx;
    uint32_t statKey;
};

const StatSlotDef* GetStatSlotDef(int slot, const OffsetsConfig& off) noexcept {
    static StatSlotDef defs[8]{};
    static bool init = false;
    if (!init) {
        defs[0] = {"Health",      off.attrIdxHealth,     off.attrIdxSkillBase + 0, off.skillStatKeys[0]};
        defs[1] = {"Stamina",     off.attrIdxStamina,    off.attrIdxSkillBase + 1, off.skillStatKeys[1]};
        defs[2] = {"Endurance",   off.attrIdxEndurance,  off.attrIdxSkillBase + 2, off.skillStatKeys[2]};
        defs[3] = {"Focus",       off.attrIdxFocus,      off.attrIdxSkillBase + 3, off.skillStatKeys[3]};
        defs[4] = {"Strength",    off.attrIdxStrength,   -1,                       0U};
        defs[5] = {"Muscle",      off.attrIdxBodyMuscle, -1,                       0U};
        defs[6] = {"Grit",        off.attrIdxGrit,       -1,                       0U};
        defs[7] = {"Body Weight", off.attrIdxBodyWeight, -1,                       0U};
        init = true;
    }
    if (slot < 0 || slot >= 8) return nullptr;
    return &defs[slot];
}

uint64_t ResolvePedAttrCompLive(uint64_t base, uint32_t compHandle, const OffsetsConfig& off) noexcept {
    if ((compHandle & 0x3E0000U) != 0x60000U) return 0;
    if (!off.rvaPedEcsStride || !off.rvaPedEcsSlotTable || !off.rvaPedEcsPoolArr) return 0;
    uint32_t stride = 0;
    uint64_t tbl = 0, pool = 0;
    if (!ReadMemT(base + *off.rvaPedEcsStride, stride) || stride == 0 || stride > 256U) return 0;
    if (!ReadMemT(base + *off.rvaPedEcsSlotTable, tbl) || tbl < 0x10000ULL) return 0;
    if (!ReadMemT(base + *off.rvaPedEcsPoolArr, pool) || pool < 0x10000ULL) return 0;
    const uint32_t idx = compHandle & 0x1FFFFU;
    uint16_t slot = 0xFFFFU;
    if (!ReadMemT(tbl + (static_cast<uint64_t>(idx) * stride + off.pedEcsCompIdxAttributes) * 2ULL, slot)) return 0;
    if (slot == 0xFFFFU) return 0;
    uint64_t baseArr = 0, elemSz = 0;
    if (!ReadMemT(pool + static_cast<uint64_t>(off.pedEcsCompIdxAttributes) * 16ULL, baseArr)) return 0;
    if (!ReadMemT(pool + static_cast<uint64_t>(off.pedEcsCompIdxAttributes) * 16ULL + 8ULL, elemSz)) return 0;
    if (baseArr < 0x10000ULL || elemSz == 0 || elemSz > 0x10000ULL) return 0;
    return baseArr + static_cast<uint64_t>(slot) * elemSz;
}

bool QueryReadableRegionEnd(uint64_t addr, uint64_t& outRegionEnd) noexcept {
    if (addr < 0x10000ULL) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    if ((mbi.Protect & 0xEEU) == 0) return false;
    outRegionEnd = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return outRegionEnd > addr;
}

bool LookupCharacterLive(
    uint64_t base,
    uint64_t roster,
    uint32_t charHash,
    const OffsetsConfig& off,
    CharRosterLive& out) noexcept {
    out.entry = 0;
    out.pedPtr = 0;
    out.attrComp = 0;

    uint32_t cntBlocks = 0;
    uint64_t blocks = 0;
    if (!ReadMemT(roster + off.rosterBlockCountOff, cntBlocks)) return false;
    if (!ReadMemT(roster + off.rosterBlocksPtrOff, blocks) || blocks < 0x10000ULL) return false;
    const uint32_t numBlocks = std::min<uint32_t>(cntBlocks & 0x0FFFFFFFU, 256U);

    uint64_t validEnd = 0;
    for (uint32_t b = 0; b < numBlocks; ++b) {
        const uint64_t blk = blocks + static_cast<uint64_t>(b) * off.rosterBlockStride;
        if (blk + off.rosterBlockStride > validEnd) {
            if (!QueryReadableRegionEnd(blk, validEnd) || blk + off.rosterBlockStride > validEnd) break;
        }
        const auto* rawBlk = reinterpret_cast<const uint8_t*>(blk);
        for (uint32_t s = 0; s < off.rosterEntriesPerBlock; ++s) {
            if (static_cast<int8_t>(rawBlk[s]) < 0) continue;
            const uint64_t entry = blk + off.rosterEntriesStartOff + static_cast<uint64_t>(s) * off.rosterEntryStride;
            uint32_t hh = 0;
            std::memcpy(&hh, reinterpret_cast<const void*>(entry + off.rosterEntryCharHashOff), sizeof(hh));
            if (hh != charHash) continue;

            out.entry = entry;
            uint32_t pedHandle = 0x1FFFFU;
            std::memcpy(&pedHandle, reinterpret_cast<const void*>(entry + off.rosterEntryPedHandleOff), sizeof(pedHandle));
            if (pedHandle != 0x1FFFFU && off.rvaPedPool) {
                uint64_t pedPool = 0;
                if (ReadMemT(base + *off.rvaPedPool, pedPool) && pedPool >= 0x10000ULL) {
                    uint64_t arr = 0, flagsArr = 0;
                    uint32_t elemSz = 0, mask = 0;
                    if (ReadMemT(pedPool + off.poolArrayOff, arr) &&
                        ReadMemT(pedPool + off.poolElemSizeOff, elemSz) &&
                        ReadMemT(pedPool + off.poolFlagsArrOff, flagsArr) &&
                        ReadMemT(pedPool + off.poolFlagsMaskOff, mask) &&
                        arr >= 0x10000ULL && elemSz > 0 && elemSz <= 0x10000U) {
                        const uint32_t pedIdx = pedHandle & 0x1FFFFU;
                        uint32_t fval = 0;
                        if (ReadMemT(flagsArr + static_cast<uint64_t>(pedIdx) * 4ULL, fval) &&
                            (((~fval) & mask) == 0U) &&
                            ((fval & 0x07FE0000U) == (pedHandle & 0xFFFE0000U))) {
                            out.pedPtr = arr + static_cast<uint64_t>(pedIdx) * elemSz;
                            uint32_t compHandle = 0;
                            if (ReadMemT(out.pedPtr + off.entityComponentHandleOff, compHandle)) {
                                out.attrComp = ResolvePedAttrCompLive(base, compHandle, off);
                            }
                        }
                    }
                }
            }
            return true;
        }
    }
    return false;
}

bool LookupSwissInt32(uint64_t groupsPtr, uint32_t numGroups, int32_t key, int32_t& outVal) noexcept {
    if (groupsPtr < 0x10000ULL || numGroups == 0U || numGroups > 256U) return false;
    const uint64_t totalBytes = static_cast<uint64_t>(numGroups) * 0x90ULL;
    if (!IsMemReadable(groupsPtr, static_cast<size_t>(totalBytes))) return false;
    const uint32_t h = MurmurMix32(static_cast<uint32_t>(key));
    const uint8_t h2 = static_cast<uint8_t>(h & 0x7FU);
    const bool pow2 = (numGroups & (numGroups - 1U)) == 0U;
    uint32_t grpIdx = pow2 ? ((h >> 7) & (numGroups - 1U)) : ((h >> 7) % numGroups);
    for (uint32_t probe = 0; probe < numGroups; ++probe) {
        const auto* grp = reinterpret_cast<const uint8_t*>(groupsPtr + static_cast<uint64_t>(grpIdx) * 0x90ULL);
        bool sawEmpty = false;
        for (int s = 0; s < 16; ++s) {
            if (grp[s] == h2) {
                int32_t k = 0, v = 0;
                std::memcpy(&k, grp + 0x10 + s * 8, sizeof(k));
                if (k == key) {
                    std::memcpy(&v, grp + 0x14 + s * 8, sizeof(v));
                    outVal = v;
                    return true;
                }
            } else if (grp[s] == 0x80U) {
                sawEmpty = true;
            }
        }
        if (sawEmpty) return false;
        grpIdx = pow2 ? ((grpIdx + 1U) & (numGroups - 1U)) : ((grpIdx + 1U) % numGroups);
    }
    return false;
}

void ReadLiveProfileThresholds(uint64_t roster, const OffsetsConfig& off, CriminalProfileThresholds& out) noexcept {
    out = CriminalProfileThresholds{};
    uint64_t cfgPtr = 0;
    if (!ReadMemT(roster + off.rosterProfileCfgOff, cfgPtr) || cfgPtr < 0x10000ULL) return;
    if (!IsMemReadable(cfgPtr, 0x38)) return;
    float mn = -100.0f, mx = 100.0f;
    std::memcpy(&mn, reinterpret_cast<const void*>(cfgPtr + off.profileCfgMinScoreOff), sizeof(mn));
    std::memcpy(&mx, reinterpret_cast<const void*>(cfgPtr + off.profileCfgMaxScoreOff), sizeof(mx));
    if (std::isfinite(mn) && std::isfinite(mx) && mn >= -500.0f && mx <= 500.0f && mn < mx) {
        out.minScore = mn;
        out.maxScore = mx;
    }
    uint32_t numGroups = 0;
    uint64_t groupsPtr = 0;
    std::memcpy(&numGroups, reinterpret_cast<const void*>(cfgPtr + off.profileCfgNumGroupsOff), sizeof(numGroups));
    std::memcpy(&groupsPtr, reinterpret_cast<const void*>(cfgPtr + off.profileCfgGroupsPtrOff), sizeof(groupsPtr));
    if (numGroups > 0U && numGroups <= 256U && groupsPtr >= 0x10000ULL) {
        int32_t t2 = out.t2, t4 = out.t4, t5 = out.t5;
        const bool ok2 = LookupSwissInt32(groupsPtr, numGroups, 2, t2);
        const bool ok4 = LookupSwissInt32(groupsPtr, numGroups, 4, t4);
        const bool ok5 = LookupSwissInt32(groupsPtr, numGroups, 5, t5);
        if (ok2 && ok4 && ok5 && t2 < t4 && t4 < t5) {
            out.t2 = t2;
            out.t4 = t4;
            out.t5 = t5;
            out.hasLiveCfg = true;
        }
    }
}

void SyncPedAttributeFallback(
    uint64_t base,
    uint64_t localPed,
    const CharRosterLive& ch,
    int attrIdx,
    int targetRank,
    const OffsetsConfig& off,
    int* outFinalRank,
    int* outFinalPts) noexcept {
    if (attrIdx < 0 || attrIdx >= 37) return;
    const int clamped = ClampCharacterStatRank(targetRank, 0, 100);
    int finalRank = clamped;
    int finalPts = clamped;
    uint32_t defHash = 0;

    if (ch.attrComp >= 0x10000ULL) {
        uint64_t attrPtr = 0;
        if (ReadMemT(ch.attrComp + off.attrCompPtrArrayOff + static_cast<uint64_t>(attrIdx) * 8ULL, attrPtr) &&
            IsMemReadable(attrPtr, 0x38)) {
            int32_t baseR = clamped, bonusR = 0, pts = clamped;
            uint64_t defPtr = 0;
            std::memcpy(&baseR, reinterpret_cast<const void*>(attrPtr + off.attrBaseRankOff), sizeof(baseR));
            std::memcpy(&bonusR, reinterpret_cast<const void*>(attrPtr + off.attrBonusRankOff), sizeof(bonusR));
            std::memcpy(&pts, reinterpret_cast<const void*>(attrPtr + off.attrPointsOff), sizeof(pts));
            std::memcpy(&defPtr, reinterpret_cast<const void*>(attrPtr + off.attrDefPtrOff), sizeof(defPtr));
            finalRank = ClampCharacterStatRank(baseR + bonusR, 0, 100);
            finalPts = pts;
            if (IsMemReadable(defPtr, 0x18)) {
                std::memcpy(&defHash, reinterpret_cast<const void*>(defPtr + off.attrDefHashOff), sizeof(defHash));
            }
            // Keep HUD skill cache coherent when editing the active character's skill attrs (30..33).
            if (ch.pedPtr != 0 && ch.pedPtr == localPed && defHash != 0U &&
                attrIdx >= off.attrIdxSkillBase && attrIdx < off.attrIdxSkillBase + 4 &&
                off.rvaHudSkillCacheCtx.has_value()) {
                const uint64_t uiCtx = base + *off.rvaHudSkillCacheCtx;
                uint64_t uiBuckets = 0;
                uint32_t uiCnt = 0;
                if (ReadMemT(uiCtx + 0x58ULL, uiBuckets) && ReadMemT(uiCtx + 0x60ULL, uiCnt) &&
                    uiBuckets >= 0x10000ULL && uiCnt > 0U && uiCnt <= 64U) {
                    uint64_t node = 0;
                    (void)ReadMemT(uiBuckets + static_cast<uint64_t>(defHash % uiCnt) * 8ULL, node);
                    int guard = 0;
                    while (IsMemReadable(node, 0x10) && guard++ < 16) {
                        uint32_t nh = 0;
                        uint64_t nxt = 0;
                        std::memcpy(&nh, reinterpret_cast<const void*>(node), sizeof(nh));
                        std::memcpy(&nxt, reinterpret_cast<const void*>(node + 8ULL), sizeof(nxt));
                        if (nh == defHash) {
                            const int32_t uiVal = finalRank;
                            (void)WriteMemT(node + 4ULL, uiVal);
                            break;
                        }
                        node = nxt;
                    }
                }
            }
        }
    } else if (ch.entry >= 0x10000ULL) {
        // Inactive unspawned character: 0xC9441974E6FA0BD7 already wrote SaveAttrs[attrIdx].
        int32_t sv = clamped;
        if (ReadMemT(ch.entry + off.rosterEntrySaveAttrsOff + static_cast<uint64_t>(attrIdx) * 4ULL, sv)) {
            finalRank = ClampCharacterStatRank(sv, 0, 100);
            finalPts = finalRank;
        }
    }

    if (outFinalRank) *outFinalRank = finalRank;
    if (outFinalPts) *outFinalPts = finalPts;
}

struct StatBatchTarget {
    uint32_t catHash = 0;
    uint32_t statKey = 0;
    int32_t rankVal = 0;
    int32_t ptsVal = 0;
    int hits = 0;
};

// Single-pass CStatsDataMgr updater with region-level VirtualQuery caching (1-2 syscalls total
// instead of hundreds of thousands, preventing any frame hitch or application hang).
void UpdateStatsDataMgrBatch(
    uint64_t base,
    StatBatchTarget* targets,
    size_t targetCount,
    const OffsetsConfig& off) noexcept {
    if (!targets || targetCount == 0U || !off.rvaStatsDataMgr.has_value()) return;
    uint64_t smgr = 0;
    if (!ReadMemT(base + *off.rvaStatsDataMgr, smgr) || smgr < 0x10000ULL) return;
    uint32_t numGroups = 0;
    uint64_t groupsPtr = 0;
    if (!ReadMemT(smgr + 0x18ULL, numGroups) || !ReadMemT(smgr + 0x20ULL, groupsPtr)) return;
    if (numGroups == 0U || numGroups > 16384U || groupsPtr < 0x10000ULL) return;

    const size_t goalHits = targetCount * 2U;
    size_t totalHits = 0;
    uint64_t validEnd = 0;
    for (uint32_t g = 0; g < numGroups && totalHits < goalHits; ++g) {
        const uint64_t grpAddr = groupsPtr + static_cast<uint64_t>(g) * 0x190ULL;
        if (grpAddr + 0x190ULL > validEnd) {
            if (!QueryReadableRegionEnd(grpAddr, validEnd) || grpAddr + 0x190ULL > validEnd) break;
        }
        const auto* grp = reinterpret_cast<const uint8_t*>(grpAddr);
        for (int s = 0; s < 16; ++s) {
            if (grp[s] >= 0x80U) continue;
            const uint8_t* ent = grp + 0x10 + s * 0x18;
            uint32_t baseH = 0, keyH = 0, cH = 0;
            std::memcpy(&baseH, ent + 0, sizeof(baseH));
            if (baseH != off.statBaseRank && baseH != off.statBasePoints) continue;
            std::memcpy(&keyH, ent + 4, sizeof(keyH));
            std::memcpy(&cH, ent + 8, sizeof(cH));
            for (size_t t = 0; t < targetCount; ++t) {
                if (targets[t].hits >= 2) continue;
                if (targets[t].catHash != cH || targets[t].statKey != keyH) continue;
                uint64_t statP = 0;
                std::memcpy(&statP, ent + 16, sizeof(statP));
                if (statP < 0x10000ULL) continue;
                const uint64_t fieldAddr = statP + 0x18ULL;
                const int32_t val = (baseH == off.statBaseRank) ? targets[t].rankVal : targets[t].ptsVal;
                const uint32_t enc = static_cast<uint32_t>(val) ^ static_cast<uint32_t>(fieldAddr);
                if (WriteMemT(fieldAddr, enc)) {
                    ++targets[t].hits;
                    ++totalHits;
                }
            }
        }
    }
}

Ped GetActivePedHandleIfMatch(const CharRosterLive& ch, uint64_t localPed) noexcept {
    if (ch.pedPtr != 0 && ch.pedPtr == localPed) {
        const Ped me = PLAYER::PLAYER_PED_ID();
        if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) return me;
    }
    return Ped{};
}

} // namespace

void StarNativeEngine::RefreshCharacterTelemetry() {
    if (getGameVersion() != kBuild1021) {
        st_.liveCharDataValid = false;
        return;
    }
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    const OffsetsConfig off = DefaultOffsets();
    if (base == 0 || !off.rvaCharacterRoster.has_value()) {
        st_.liveCharDataValid = false;
        return;
    }
    uint64_t roster = 0;
    if (!ReadMemT(base + *off.rvaCharacterRoster, roster) || roster < 0x10000ULL) {
        st_.liveCharDataValid = false;
        return;
    }

    ReadLiveProfileThresholds(roster, off, cachedProfileCfg_);

    CharRosterLive jason{"Jason", off.keyJason, off.hashJason, off.catJason};
    CharRosterLive lucia{"Lucia", off.keyLucia, off.hashLucia, off.catLucia};
    const bool hasJ = LookupCharacterLive(base, roster, off.hashJason, off, jason);
    const bool hasL = LookupCharacterLive(base, roster, off.hashLucia, off, lucia);
    st_.liveCharDataValid = hasJ || hasL;

    if (hasJ && jason.entry >= 0x10000ULL) {
        const float sc = vh::invoke<float>(kNativeGetCharProfileScore, off.keyJason);
        if (std::isfinite(sc)) {
            st_.jasonCrimScore = sc;
            st_.jasonCrimRank = vh::invoke<int>(kNativeGetCharProfileRank, off.keyJason);
        }
    }
    if (hasL && lucia.entry >= 0x10000ULL) {
        const float sc = vh::invoke<float>(kNativeGetCharProfileScore, off.keyLucia);
        if (std::isfinite(sc)) {
            st_.luciaCrimScore = sc;
            st_.luciaCrimRank = vh::invoke<int>(kNativeGetCharProfileRank, off.keyLucia);
        }
    }

    // Sample displayed stat readouts from the selected target character (or active player when Both).
    uint64_t localPed = 0;
    if (off.rvaLocalPlayerPed.has_value()) (void)ReadMemT(base + *off.rvaLocalPlayerPed, localPed);
    const CharRosterLive* src = nullptr;
    if (st_.charTarget == ProfileTarget::Jason && hasJ) src = &jason;
    else if (st_.charTarget == ProfileTarget::Lucia && hasL) src = &lucia;
    else if (hasJ && jason.pedPtr == localPed) src = &jason;
    else if (hasL && lucia.pedPtr == localPed) src = &lucia;
    else if (hasJ) src = &jason;
    else if (hasL) src = &lucia;

    if (src != nullptr && src->entry >= 0x10000ULL) {
        auto readAttr = [&](int idx, int fallback) -> int {
            if (src->attrComp >= 0x10000ULL) {
                uint64_t ap = 0;
                int32_t r = 0;
                if (ReadMemT(src->attrComp + off.attrCompPtrArrayOff + static_cast<uint64_t>(idx) * 8ULL, ap) &&
                    ap >= 0x10000ULL && ReadMemT(ap + off.attrBaseRankOff, r)) {
                    return ClampCharacterStatRank(r, 0, 100);
                }
            }
            int32_t sv = 0;
            if (ReadMemT(src->entry + off.rosterEntrySaveAttrsOff + static_cast<uint64_t>(idx) * 4ULL, sv)) {
                return ClampCharacterStatRank(sv, 0, 100);
            }
            return fallback;
        };
        st_.statHealth    = readAttr(off.attrIdxHealth, st_.statHealth);
        st_.statStamina   = readAttr(off.attrIdxStamina, st_.statStamina);
        st_.statEndurance = readAttr(off.attrIdxEndurance, st_.statEndurance);
        st_.statFocus     = readAttr(off.attrIdxFocus, st_.statFocus);
        st_.statStrength  = readAttr(off.attrIdxStrength, st_.statStrength);
        st_.statMuscle    = readAttr(off.attrIdxBodyMuscle, st_.statMuscle);
        st_.statGrit      = readAttr(off.attrIdxGrit, st_.statGrit);
        st_.statWeight    = readAttr(off.attrIdxBodyWeight, st_.statWeight);
        if (!st_.autoCrimProfile) {
            const float sc = (src->keyHash == off.keyLucia) ? st_.luciaCrimScore : st_.jasonCrimScore;
            if (std::isfinite(sc)) {
                st_.targetCrimScore = sc;
            }
        }
    }
}

bool StarNativeEngine::ApplyCriminalProfileScoreInternal(float score, bool setIrredeemableLock, bool silent) {
    if (getGameVersion() != kBuild1021) {
        if (!silent) SetBanner("Criminal Profile requires GTA VI build 1.0.2.1", false);
        return false;
    }
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    const OffsetsConfig off = DefaultOffsets();
    if (base == 0 || !off.rvaCharacterRoster.has_value()) {
        if (!silent) SetBanner("Criminal Profile: game base unavailable", false);
        return false;
    }
    uint64_t roster = 0;
    if (!ReadMemT(base + *off.rvaCharacterRoster, roster) || roster < 0x10000ULL) {
        if (!silent) SetBanner("Criminal Profile: character roster not loaded yet", false);
        return false;
    }

    ReadLiveProfileThresholds(roster, off, cachedProfileCfg_);
    const float clamped = std::clamp(score, cachedProfileCfg_.minScore, cachedProfileCfg_.maxScore);
    const int32_t lockVal = setIrredeemableLock ? 3 : 0;

    int applied = 0;
    auto applyOne = [&](uint32_t keyHash, uint32_t charHash, uint32_t cat, const char* name) {
        CharRosterLive ch{name, keyHash, charHash, cat};
        if (!LookupCharacterLive(base, roster, charHash, off, ch) || ch.entry < 0x10000ULL) return;
        // Official GTA VI 1.0.2.1 script natives (verified at 0x14450FB70 / 0x14450FBE0 / 0x14450FBA0):
        // write to [val + 0x144 / +0x148 / +0x14C] (entry + 0x14C / +0x150 / +0x154) under game mutex.
        // HudProfileUpdate (0x140BF0580) polls [activeVal + 0x144] every frame and notifies the UI.
        vh::invoke<void>(kNativeSetCharProfileLock, keyHash, FALSE);
        vh::invoke<void>(kNativeSetCharProfileState, keyHash, lockVal);
        vh::invoke<void>(kNativeSetCharProfileScore, keyHash, clamped);
        ++applied;
    };

    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Jason) {
        applyOne(off.keyJason, off.hashJason, off.catJason, "Jason");
    }
    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Lucia) {
        applyOne(off.keyLucia, off.hashLucia, off.catLucia, "Lucia");
    }

    if (applied == 0) {
        if (!silent) SetBanner("Criminal Profile: failed to locate Jason/Lucia entry", false);
        return false;
    }

    st_.targetCrimScore = clamped;
    RefreshCharacterTelemetry();
    if (!silent) {
        const int rank = ClassifyCriminalProfileRank(clamped, cachedProfileCfg_);
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "%s Profile: %s (%.0f)",
                      ProfileTargetName(st_.charTarget), CriminalRankShortName(rank, clamped), clamped);
        SetBanner(buf, true);
    }
    return true;
}

bool StarNativeEngine::ApplySingleStatInternal(int statSlot, int value, bool silent) {
    const OffsetsConfig off = DefaultOffsets();
    const StatSlotDef* def = GetStatSlotDef(statSlot, off);
    if (!def) return false;
    const int clamped = ClampCharacterStatRank(value, 0, 100);

    // Update UI state immediately even offline.
    switch (statSlot) {
    case 0: st_.statHealth = clamped; break;
    case 1: st_.statStamina = clamped; break;
    case 2: st_.statEndurance = clamped; break;
    case 3: st_.statFocus = clamped; break;
    case 4: st_.statStrength = clamped; break;
    case 5: st_.statMuscle = clamped; break;
    case 6: st_.statGrit = clamped; break;
    case 7: st_.statWeight = clamped; break;
    default: break;
    }

    if (getGameVersion() != kBuild1021) {
        if (!silent) SetBanner("Stats editor requires GTA VI build 1.0.2.1", false);
        return false;
    }
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (base == 0 || !off.rvaCharacterRoster.has_value()) return false;
    uint64_t roster = 0;
    if (!ReadMemT(base + *off.rvaCharacterRoster, roster) || roster < 0x10000ULL) return false;

    uint64_t localPed = 0;
    if (off.rvaLocalPlayerPed.has_value()) (void)ReadMemT(base + *off.rvaLocalPlayerPed, localPed);

    StatBatchTarget batch[2]{};
    size_t batchCount = 0;
    int applied = 0;
    auto applyOne = [&](uint32_t keyHash, uint32_t charHash, uint32_t cat, const char* name) {
        CharRosterLive ch{name, keyHash, charHash, cat};
        if (!LookupCharacterLive(base, roster, charHash, off, ch) || ch.entry < 0x10000ULL) return;

        // Official GTA VI 1.0.2.1 native 0xC9441974E6FA0BD7 (0x144C03DC0 -> 0x145CD0D30):
        // atomically writes SaveAttrs[attrIdx], updates the live ped via SetAttributeBaseRank
        // (preserving curve[rank+1] nextPts, running mod1/mod2/listeners/BODYMUSCLE), and
        // dispatches RAGE Event 0x233 (AttributesChangedEvent) to the engine and UI.
        vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(keyHash), def->primaryIdx, clamped);
        if (def->pairedIdx >= 0) {
            vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(keyHash), def->pairedIdx, clamped);
        }

        // Also invoke ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK on the active ped in case SaveAttrs.pedHandle
        // has not bound yet during a transition.
        const Ped pedHandle = GetActivePedHandleIfMatch(ch, localPed);
        if (pedHandle.valid()) {
            ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(pedHandle, def->primaryIdx, clamped);
            if (def->pairedIdx >= 0) {
                ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(pedHandle, def->pairedIdx, clamped);
            }
        }

        int finalRank = clamped, finalPts = clamped;
        SyncPedAttributeFallback(base, localPed, ch, def->primaryIdx, clamped, off, &finalRank, &finalPts);
        if (def->pairedIdx >= 0) {
            SyncPedAttributeFallback(base, localPed, ch, def->pairedIdx, clamped, off, &finalRank, &finalPts);
        }
        if (def->statKey != 0U && batchCount < 2U) {
            batch[batchCount++] = {cat, def->statKey, finalRank, finalPts, 0};
        }
        ++applied;
    };

    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Jason) {
        applyOne(off.keyJason, off.hashJason, off.catJason, "Jason");
    }
    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Lucia) {
        applyOne(off.keyLucia, off.hashLucia, off.catLucia, "Lucia");
    }
    if (batchCount > 0U) {
        UpdateStatsDataMgrBatch(base, batch, batchCount, off);
    }

    if (applied > 0) {
        RefreshCharacterTelemetry();
        if (!silent) {
            int shown = clamped;
            switch (statSlot) {
            case 0: shown = st_.statHealth; break;
            case 1: shown = st_.statStamina; break;
            case 2: shown = st_.statEndurance; break;
            case 3: shown = st_.statFocus; break;
            case 4: shown = st_.statStrength; break;
            case 5: shown = st_.statMuscle; break;
            case 6: shown = st_.statGrit; break;
            case 7: shown = st_.statWeight; break;
            default: break;
            }
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "%s %s set to %d",
                          ProfileTargetName(st_.charTarget), def->label, shown);
            SetBanner(buf, true);
        }
    }
    return applied > 0;
}

bool StarNativeEngine::MaxAllStatsInternal(bool silent) {
    // Update UI readouts for all 7 performance & fitness stats (leave Body Weight untouched).
    st_.statHealth = 100;
    st_.statStamina = 100;
    st_.statEndurance = 100;
    st_.statFocus = 100;
    st_.statStrength = 100;
    st_.statMuscle = 100;
    st_.statGrit = 100;

    if (getGameVersion() != kBuild1021) {
        if (!silent) SetBanner("Max All Stats requires GTA VI build 1.0.2.1", false);
        return false;
    }
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    const OffsetsConfig off = DefaultOffsets();
    if (base == 0 || !off.rvaCharacterRoster.has_value()) {
        if (!silent) SetBanner("Max All Stats: game base unavailable", false);
        return false;
    }
    uint64_t roster = 0;
    if (!ReadMemT(base + *off.rvaCharacterRoster, roster) || roster < 0x10000ULL) {
        if (!silent) SetBanner("Max All Stats: character roster not loaded yet", false);
        return false;
    }

    uint64_t localPed = 0;
    if (off.rvaLocalPlayerPed.has_value()) (void)ReadMemT(base + *off.rvaLocalPlayerPed, localPed);

    StatBatchTarget batch[8]{};
    size_t batchCount = 0;
    int appliedChars = 0;

    auto maxChar = [&](uint32_t keyHash, uint32_t charHash, uint32_t cat, const char* name) {
        CharRosterLive ch{name, keyHash, charHash, cat};
        if (!LookupCharacterLive(base, roster, charHash, off, ch) || ch.entry < 0x10000ULL) return;
        const Ped pedHandle = GetActivePedHandleIfMatch(ch, localPed);

        for (int slot = 0; slot <= 6; ++slot) {
            const StatSlotDef* def = GetStatSlotDef(slot, off);
            if (!def) continue;
            vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(keyHash), def->primaryIdx, 100);
            if (def->pairedIdx >= 0) {
                vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(keyHash), def->pairedIdx, 100);
            }
            if (pedHandle.valid()) {
                ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(pedHandle, def->primaryIdx, 100);
                if (def->pairedIdx >= 0) {
                    ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(pedHandle, def->pairedIdx, 100);
                }
            }
            int finalRank = 100, finalPts = 100;
            SyncPedAttributeFallback(base, localPed, ch, def->primaryIdx, 100, off, &finalRank, &finalPts);
            if (def->pairedIdx >= 0) {
                SyncPedAttributeFallback(base, localPed, ch, def->pairedIdx, 100, off, &finalRank, &finalPts);
            }
            if (def->statKey != 0U && batchCount < 8U) {
                batch[batchCount++] = {cat, def->statKey, finalRank, finalPts, 0};
            }
        }
        ++appliedChars;
    };

    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Jason) {
        maxChar(off.keyJason, off.hashJason, off.catJason, "Jason");
    }
    if (st_.charTarget == ProfileTarget::Both || st_.charTarget == ProfileTarget::Lucia) {
        maxChar(off.keyLucia, off.hashLucia, off.catLucia, "Lucia");
    }

    if (batchCount > 0U) {
        UpdateStatsDataMgrBatch(base, batch, batchCount, off);
    }

    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE);
        if (maxHp > 0) ENTITY::SET_ENTITY_HEALTH(me, maxHp, Entity{}, FALSE, FALSE);
        PED::_RESTORE_PED_STAMINA(me, 100.0f);
        PLAYER::VI_CHARGE_SPECIAL_ABILITY(me, 0, 100.0f, TRUE, TRUE);
    }

    if (!silent) {
        if (appliedChars > 0) {
            SetBanner(std::string(ProfileTargetName(st_.charTarget)) + ": All Stats Maxed (100)", true);
        } else {
            SetBanner("Max All Stats: failed to locate Jason/Lucia entry", false);
        }
    }
    return appliedChars > 0;
}

void StarNativeEngine::StepCharTarget(int delta) {
    const int count = static_cast<int>(ProfileTarget::Count);
    int idx = (static_cast<int>(st_.charTarget) + delta) % count;
    if (idx < 0) idx += count;
    st_.charTarget = static_cast<ProfileTarget>(idx);
    RefreshCharacterTelemetry();
    SetBanner(std::string("Target Character: ") + ProfileTargetName(st_.charTarget), true);
}

void StarNativeEngine::StepCriminalProfilePreset(int delta) {
    const int count = static_cast<int>(CriminalProfilePreset::Count);
    int idx = (static_cast<int>(st_.crimPreset) + delta) % count;
    if (idx < 0) idx += count;
    st_.crimPreset = static_cast<CriminalProfilePreset>(idx);
    ApplyCriminalProfilePresetNow();
}

void StarNativeEngine::ApplyCriminalProfilePresetNow() {
    RefreshCharacterTelemetry();
    const int presetIdx = static_cast<int>(st_.crimPreset);
    const float targetScore = ComputeCriminalProfilePresetScore(presetIdx, cachedProfileCfg_);
    const bool lockIrred = (st_.crimPreset == CriminalProfilePreset::Irredeemable);
    st_.targetCrimScore = targetScore;
    (void)ApplyCriminalProfileScoreInternal(targetScore, lockIrred, false);
}

void StarNativeEngine::AdjustCriminalProfileScore(float delta) {
    const float lo = cachedProfileCfg_.minScore;
    const float hi = cachedProfileCfg_.maxScore;
    const float next = std::clamp(std::round(st_.targetCrimScore + delta), lo, hi);
    const bool lockIrred = (ClassifyCriminalProfileRank(next, cachedProfileCfg_) == 2);
    st_.targetCrimScore = next;
    (void)ApplyCriminalProfileScoreInternal(next, lockIrred, false);
}

void StarNativeEngine::SetAutoCriminalProfile(bool on) {
    st_.autoCrimProfile = on;
    charProfileHoldTimer_ = 0.0f;
    if (on) {
        const bool lockIrred = (ClassifyCriminalProfileRank(st_.targetCrimScore, cachedProfileCfg_) == 2);
        (void)ApplyCriminalProfileScoreInternal(st_.targetCrimScore, lockIrred, true);
    }
    SetToggle("Auto-Hold Criminal Profile", on);
}

void StarNativeEngine::MaxAllCharacterStatsNow() {
    (void)MaxAllStatsInternal(false);
}

void StarNativeEngine::SetAutoMaxStats(bool on) {
    st_.autoMaxStats = on;
    charStatsHoldTimer_ = 0.0f;
    if (on) {
        (void)MaxAllStatsInternal(true);
    }
    SetToggle("Lock Max Stats (No Decay)", on);
}

void StarNativeEngine::AdjustCharacterStat(int statSlot, int delta) {
    int cur = 100;
    switch (statSlot) {
    case 0: cur = st_.statHealth; break;
    case 1: cur = st_.statStamina; break;
    case 2: cur = st_.statEndurance; break;
    case 3: cur = st_.statFocus; break;
    case 4: cur = st_.statStrength; break;
    case 5: cur = st_.statMuscle; break;
    case 6: cur = st_.statGrit; break;
    case 7: cur = st_.statWeight; break;
    default: return;
    }
    (void)ApplySingleStatInternal(statSlot, ClampCharacterStatRank(cur + delta, 0, 100), false);
}

void StarNativeEngine::SetCharacterStatExact(int statSlot, int value) {
    (void)ApplySingleStatInternal(statSlot, ClampCharacterStatRank(value, 0, 100), false);
}

void StarNativeEngine::HandleCharProfileTick(const Ped&, float dt) {
    if (st_.autoCrimProfile) {
        charProfileHoldTimer_ -= dt;
        if (charProfileHoldTimer_ <= 0.0f) {
            charProfileHoldTimer_ = 1.0f;
            const bool lockIrred = (ClassifyCriminalProfileRank(st_.targetCrimScore, cachedProfileCfg_) == 2);
            (void)ApplyCriminalProfileScoreInternal(st_.targetCrimScore, lockIrred, true);
        }
    }
    if (st_.autoMaxStats) {
        charStatsHoldTimer_ -= dt;
        if (charStatsHoldTimer_ <= 0.0f) {
            charStatsHoldTimer_ = 1.5f;
            (void)MaxAllStatsInternal(true);
        }
    }
}

void StarNativeEngine::HandleStayingAliveTick(const Ped& me, float dt) {
    if (!st_.stayingAlive) return;
    stayingAliveTimer_ -= dt;
    if (stayingAliveTimer_ > 0.0f) return;
    stayingAliveTimer_ = 1.25f;

    // Gentle natural recovery (no hard invincibility flag so ragdoll/physics stay natural).
    const int curHp = ENTITY::GET_ENTITY_HEALTH(me);
    const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE);
    if (maxHp > 0 && curHp > 0 && curHp < maxHp) {
        ENTITY::SET_ENTITY_HEALTH(me, maxHp, Entity{}, FALSE, FALSE);
    }
    PED::_RESTORE_PED_STAMINA(me, 100.0f);
    PLAYER::VI_CHARGE_SPECIAL_ABILITY(me, 0, 100.0f, TRUE, TRUE);
    PED::CLEAR_PED_BLOOD_DAMAGE(me);

    if (getGameVersion() != kBuild1021) return;
    const OffsetsConfig off = DefaultOffsets();
    // Lock Hunger (attr 9 = 100), Fatigue (attr 10 = 100), Dirtiness (attr 17 & 23 = 0),
    // and prevent Weight (attr 14) / Muscle (attr 29) decay for both Jason & Lucia.
    const uint32_t keys[2] = {off.keyJason, off.keyLucia};
    for (uint32_t k : keys) {
        vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(k), off.attrIdxHunger, 100);
        vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(k), off.attrIdxFatigue, 100);
        vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(k), off.attrIdxDirtiness, 0);
        vh::invoke<void>(kNativeSetCharSaveAttr, static_cast<int>(k), off.attrIdxDirtiness2, 0);
    }
    ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxHunger, 100);
    ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxFatigue, 100);
    ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxDirtiness, 0);
    ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxDirtiness2, 0);

    // Prevent weight or muscle drop below the captured Staying Alive baseline.
    const int curWeight = ATTRIBUTE::GET_ATTRIBUTE_RANK(me, off.attrIdxBodyWeight);
    const int curMuscle = ATTRIBUTE::GET_ATTRIBUTE_RANK(me, off.attrIdxBodyMuscle);
    if (curWeight > 0 && curWeight < stayingAliveWeightJ_) {
        ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxBodyWeight, stayingAliveWeightJ_);
    }
    if (curMuscle > 0 && curMuscle < stayingAliveMuscleJ_) {
        ATTRIBUTE::SET_ATTRIBUTE_BASE_RANK(me, off.attrIdxBodyMuscle, stayingAliveMuscleJ_);
    }
}

void StarNativeEngine::Tick(float dtSeconds, bool menuOpen) {
    if (st_.statusTimer > 0.0f && std::isfinite(dtSeconds) && dtSeconds > 0.0f) {
        st_.statusTimer -= dtSeconds;
        if (st_.statusTimer <= 0.0f) {
            st_.statusTimer = 0.0f;
            st_.statusBanner.clear();
        }
    }

    // Consume any Star Radio track-change banner (pure memory, 0 game API calls).
    std::string radioBanner;
    if (radio_.ConsumeTrackChangeBanner(radioBanner)) {
        SetBanner(radioBanner, true);
    }

    // Only the open menu consumes telemetry. Keep active gameplay work at
    // script frequency, including movement, vehicle state and input.
    st_.canUndoTeleport = lastTpOrigin_.has_value();
    telemetryWait_ = menuOpen ? telemetryWait_ - dtSeconds : 0.0f;
    const bool sample = menuOpen && telemetryWait_ <= 0.0f;
    const bool radioActive = (radio_.Mode() != StarRadioMode::Off);
    const bool handlingActive = handling_.AnyActive();
    const bool sandboxActive = sandbox_.AnyActive();
    const bool bodyguardsActive = (bodyguards_.ActiveCount() > 0);
    const bool needVehicle = st_.noClip || st_.runSpeedMult > 1.01f ||
        st_.vehIndestructible || st_.vehAutoRepair || st_.vehPowerMult > 1.01f ||
        st_.silentAimMode != SilentAimMode::Off || st_.mmaEnabled ||
        radioActive || handlingActive || sandboxActive || bodyguardsActive;
    const bool active = needVehicle || st_.godMode || st_.stayingAlive || st_.noRagdoll ||
        st_.infStamina || st_.unlimitedFocus || st_.neverWanted || st_.invisible ||
        st_.vehSeatbelt || st_.infAmmoClip || st_.impactMode != ImpactGunMode::Off ||
        st_.fovEnabled || st_.autoCrimProfile || st_.autoMaxStats;
    if (!sample && !active) return;

    const Ped me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return;
    if (sample) {
        telemetryWait_ = 0.10f;
        st_.playerPos = FromV3(ENTITY::GET_ENTITY_COORDS(me, TRUE));
        st_.waypointActive = HUD::IS_WAYPOINT_ACTIVE() != FALSE;
        st_.clockHour = CLOCK::GET_CLOCK_HOURS();
        if (!st_.neverWanted)
            st_.wantedLevel = vh::invoke<int>(0xF6740262543ACD06ULL, PLAYER::GET_PLAYER_INDEX());
        ++st_.telemetryId;
    }
    if (!active) return;
    const Vehicle veh = needVehicle && PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)
                            ? PED::GET_VEHICLE_PED_IS_USING(me, FALSE)
                            : Vehicle{};
    st_.inVehicle = veh.valid() && ENTITY::DOES_ENTITY_EXIST(veh);

    // 1. Player keep-alive toggles
    if (st_.godMode) {
        ENTITY::SET_ENTITY_INVINCIBLE(me, TRUE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, FALSE);
        ENTITY::SET_ENTITY_PROOFS(me, -1, TRUE);
        const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(me, FALSE);
        if (maxHp > 0 && ENTITY::GET_ENTITY_HEALTH(me) < maxHp) {
            ENTITY::SET_ENTITY_HEALTH(me, maxHp, Entity{}, FALSE, FALSE);
        }
        PED::CLEAR_PED_BLOOD_DAMAGE(me);
    }
    if (st_.noRagdoll) {
        PED::SET_PED_CAN_RAGDOLL(me, FALSE);
        PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(me, FALSE);
    }
    if (st_.infStamina) {
        PED::_RESTORE_PED_STAMINA(me, 100.0f);
        PED::_SET_STAMINA_DEPLETION_MULTIPLIER(me, 0.0f);
    }
    if (st_.unlimitedFocus) {
        PLAYER::VI_CHARGE_SPECIAL_ABILITY(me, 0, 100.0f, TRUE, TRUE);
    }
    if (st_.neverWanted) {
        PLAYER::SET_MAX_WANTED_LEVEL(0);
        PLAYER::CLEAR_PLAYER_WANTED_LEVEL(me);
        st_.wantedLevel = 0;
    }
    if (st_.invisible) {
        ENTITY::SET_ENTITY_VISIBLE(me, FALSE);
    }
    if (st_.runSpeedMult > 1.01f && !st_.inVehicle) {
        PED::SET_PED_MOVE_RATE_OVERRIDE(me, st_.runSpeedMult);
    }

    // 2. NoClip free-flight tick (WASD + Space/Ctrl + LShift fast + LAlt slow)
    if (st_.noClip) {
        Entity target = st_.inVehicle ? static_cast<Entity>(veh) : static_cast<Entity>(me);
        if (!hasNoClipPos_) {
            noClipPos_ = FromV3(ENTITY::GET_ENTITY_COORDS(target, TRUE));
            hasNoClipPos_ = true;
        }
        BasisVectors basis{};
        (void)ReadInProcessCameraBasis(basis);

        NoClipInput in{};
        if (!menuOpen) {
            in.forward  = (GetAsyncKeyState('W') & 0x8000) != 0;
            in.backward = (GetAsyncKeyState('S') & 0x8000) != 0;
            in.left     = (GetAsyncKeyState('A') & 0x8000) != 0;
            in.right    = (GetAsyncKeyState('D') & 0x8000) != 0;
            in.up       = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
            in.down     = (GetAsyncKeyState(VK_LCONTROL) & 0x8000) != 0;
            in.fast     = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0;
            in.slow     = (GetAsyncKeyState(VK_LMENU) & 0x8000) != 0;
        }

        NoClipConfig cfg{};
        cfg.baseSpeedMps = st_.noClipSpeedMps;
        noClipPos_ = IntegrateNoClipStep(noClipPos_, basis, in, dtSeconds, cfg);

        ENTITY::SET_ENTITY_COLLISION(target, FALSE, FALSE, FALSE);
        ENTITY::FREEZE_ENTITY_POSITION(target, TRUE);
        ENTITY::SET_ENTITY_VELOCITY(target, Vector3{0.0f, 0.0f, 0.0f, 0.0f});
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(target, ToV3(noClipPos_), FALSE, FALSE, FALSE, 0.0f);
    }

    // 3. Vehicle keep-alive toggles
    if (st_.vehSeatbelt) {
        PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me, 1);
    }
    if (st_.inVehicle) {
        if (st_.vehIndestructible) {
            ENTITY::SET_ENTITY_INVINCIBLE(veh, TRUE);
            ENTITY::SET_ENTITY_CAN_BE_DAMAGED(veh, FALSE);
            VEHICLE::SET_VEHICLE_CAN_BE_VISIBLY_DAMAGED(veh, FALSE);
            VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(veh, FALSE);
        }
        if (st_.vehAutoRepair) {
            const int hp = ENTITY::GET_ENTITY_HEALTH(veh);
            const int maxHp = ENTITY::GET_ENTITY_MAX_HEALTH(veh, FALSE);
            if (maxHp > 0 && hp < maxHp) {
                VEHICLE::SET_VEHICLE_FIXED(veh);
            }
        }
        if (st_.vehPowerMult > 1.01f) {
            VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(veh, st_.vehPowerMult);
            VEHICLE::MODIFY_VEHICLE_TOP_SPEED(veh, (st_.vehPowerMult - 1.0f) * 18.0f);
        }
    }

    // 4. Weapon keep-alive toggles, special impact gun, Silent Aim, MMA, Profile/Stats,
    //    Staying Alive, Car Handling/Armor, Star Radio, Sandbox & Bodyguards
    if (st_.infAmmoClip) {
        WEAPON::SET_PED_INFINITE_AMMO_CLIP(me, TRUE);
    }
    HandleImpactGunTick(me, dtSeconds);
    HandleSilentAimTick(me, veh, dtSeconds);
    HandleMmaTick(me, menuOpen, dtSeconds);
    HandleCharProfileTick(me, dtSeconds);
    HandleStayingAliveTick(me, dtSeconds);

    if (handlingActive) {
        handling_.Tick(veh, dtSeconds);
    }
    if (radioActive) {
        radio_.Tick(st_.inVehicle, dtSeconds);
        const bool shouldMuteGame = st_.radioAutoMuteGame && st_.inVehicle && radio_.IsPlaying();
        if (shouldMuteGame != gameRadioMutedByStar_) {
            vh::invoke<void>(0x40AAB1CCD2216464ULL, shouldMuteGame ? TRUE : FALSE);
            gameRadioMutedByStar_ = shouldMuteGame;
        }
    } else if (gameRadioMutedByStar_) {
        vh::invoke<void>(0x40AAB1CCD2216464ULL, FALSE);
        gameRadioMutedByStar_ = false;
    }
    if (sandboxActive) {
        BasisVectors camBasis{};
        if (ReadInProcessCameraBasis(camBasis)) {
            const Vec3 camPos = FromV3(CAM::GET_FINAL_RENDERED_CAM_COORD());
            const float camFov = CAM::GET_FINAL_RENDERED_CAM_FOV();
            sandbox_.Tick(me, veh, camPos, camBasis, camFov, menuOpen, st_.noClip, dtSeconds);
        }
    }
    if (bodyguardsActive) {
        bodyguards_.Tick(me, veh, dtSeconds);
    }

    // 5. Camera FOV keep-alive
    if (st_.fovEnabled) {
        (void)ApplyInProcessFovPatch(st_.targetFovDegrees);
    }
}

void StarNativeEngine::RestoreAll() {
    RestoreInProcessFovPatch();
    st_.fovEnabled = false;

    const Ped me = PLAYER::PLAYER_PED_ID();
    if (me.valid() && ENTITY::DOES_ENTITY_EXIST(me)) {
        if (st_.noClip) {
            Entity target = me;
            if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
                const Vehicle v = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
                if (v.valid() && ENTITY::DOES_ENTITY_EXIST(v)) target = v;
            }
            ENTITY::FREEZE_ENTITY_POSITION(target, FALSE);
            ENTITY::SET_ENTITY_COLLISION(target, TRUE, TRUE, TRUE);
        }
        ENTITY::SET_ENTITY_INVINCIBLE(me, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(me, TRUE);
        ENTITY::SET_ENTITY_PROOFS(me, 0, FALSE);
        ENTITY::SET_ENTITY_VISIBLE(me, TRUE);
        PED::SET_PED_CAN_RAGDOLL(me, TRUE);
        PED::SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(me, TRUE);
        PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me, 0);
        PED::_SET_STAMINA_DEPLETION_MULTIPLIER(me, 1.0f);
        WEAPON::SET_PED_INFINITE_AMMO_CLIP(me, FALSE);
        PLAYER::SET_MAX_WANTED_LEVEL(5);
    }
    if (st_.pauseClock) CLOCK::PAUSE_CLOCK(FALSE, TRUE);
    if (st_.weatherIdx >= 0) MISC::CLEAR_WEATHER_TYPE_PERSIST();
    if (std::fabs(st_.timeScale - 1.0f) > 0.01f) MISC::SET_TIME_SCALE(1.0f);

    st_.godMode = false;
    st_.stayingAlive = false;
    st_.noClip = false;
    st_.noRagdoll = false;
    st_.infStamina = false;
    st_.unlimitedFocus = false;
    st_.neverWanted = false;
    st_.invisible = false;
    st_.runSpeedMult = 1.0f;
    st_.vehIndestructible = false;
    st_.vehAutoRepair = false;
    st_.vehSeatbelt = false;
    st_.vehPowerMult = 1.0f;
    st_.infAmmoClip = false;
    st_.impactMode = ImpactGunMode::Off;
    st_.silentAimMode = SilentAimMode::Off;
    ClearSilentAimTracking();
    st_.mmaEnabled = false;
    ClearMmaTracking();
    handling_.RestoreAll(GetCurrentPlayerVehicle());
    sandbox_.ClearAll();
    bodyguards_.DismissAll();
    blips_.ClearAll();
    radio_.SetMode(StarRadioMode::Off);
    if (gameRadioMutedByStar_) {
        vh::invoke<void>(0x40AAB1CCD2216464ULL, FALSE);
        gameRadioMutedByStar_ = false;
    }
    st_.autoCrimProfile = false;
    st_.autoMaxStats = false;
    st_.pauseClock = false;
    st_.weatherIdx = -1;
    st_.timeScale = 1.0f;
    hasNoClipPos_ = false;
}

} // namespace gta6
