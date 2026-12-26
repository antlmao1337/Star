#include "StarHandling.hpp"

#include "Offsets.hpp"
#include "main.h"
#include "natives.h"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gta6 {

namespace {

constexpr uint32_t kBuild1021 = 1794606036U;
constexpr uint64_t kNativeSetVehReduceGrip = 0x119635536CC86D8EULL;

bool IsReadableRange(uint64_t addr, size_t len) noexcept {
    if (addr < 0x10000ULL || len == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    if ((mbi.Protect & 0xEEU) == 0) return false;
    const uint64_t end = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + len) <= end;
}

bool IsWritableRange(uint64_t addr, size_t len) noexcept {
    if (addr < 0x10000ULL || len == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    constexpr DWORD kWriteMask = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & kWriteMask) == 0) return false;
    const uint64_t end = reinterpret_cast<uint64_t>(mbi.BaseAddress) + static_cast<uint64_t>(mbi.RegionSize);
    return (addr + len) <= end;
}

template <typename T>
bool ReadT(uint64_t addr, T& out) noexcept {
    if (!IsReadableRange(addr, sizeof(T))) return false;
    std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
    return true;
}

template <typename T>
bool WriteT(uint64_t addr, const T& val) noexcept {
    if (!IsWritableRange(addr, sizeof(T))) return false;
    std::memcpy(reinterpret_cast<void*>(addr), &val, sizeof(T));
    return true;
}

uint64_t ResolveVehiclePtr(uint64_t base, const Vehicle& veh, const OffsetsConfig& off) noexcept {
    if (!veh.valid() || !off.rvaResolveVehicleHandle.has_value()) return 0;
    using ResolveFn = uint64_t (*)(const Entity*);
    const uint64_t fnAddr = base + *off.rvaResolveVehicleHandle;
    if (!IsReadableRange(fnAddr, 16)) return 0;
    const auto fn = reinterpret_cast<ResolveFn>(fnAddr);
    const Entity ent = veh;
    const uint64_t ptr = fn(&ent);
    return (ptr >= 0x10000ULL) ? ptr : 0;
}

uint64_t ResolveVehEcsComp(uint64_t base, uint32_t compHandle, uint32_t compIdx, const OffsetsConfig& off) noexcept {
    if ((compHandle & 0x3E0000U) != 0x40000U) return 0;
    if (!off.rvaVehEcsStride || !off.rvaVehEcsSlotTable || !off.rvaVehEcsPoolArr) return 0;
    uint32_t stride = 0;
    uint64_t slotTbl = 0, poolArr = 0;
    if (!ReadT(base + *off.rvaVehEcsStride, stride) || stride == 0 || stride > 256U) return 0;
    if (!ReadT(base + *off.rvaVehEcsSlotTable, slotTbl) || slotTbl < 0x10000ULL) return 0;
    if (!ReadT(base + *off.rvaVehEcsPoolArr, poolArr) || poolArr < 0x10000ULL) return 0;
    const uint32_t idx = compHandle & 0x1FFFFU;
    uint16_t slot = 0xFFFFU;
    if (!ReadT(slotTbl + (static_cast<uint64_t>(idx) * stride + compIdx) * 2ULL, slot)) return 0;
    if (slot == 0xFFFFU) return 0;
    uint64_t arrBase = 0, elemSz = 0;
    if (!ReadT(poolArr + static_cast<uint64_t>(compIdx) * 16ULL, arrBase)) return 0;
    if (!ReadT(poolArr + static_cast<uint64_t>(compIdx) * 16ULL + 8ULL, elemSz)) return 0;
    if (arrBase < 0x10000ULL || elemSz == 0 || elemSz > 0x20000ULL) return 0;
    return arrBase + static_cast<uint64_t>(slot) * elemSz;
}

// Verified Swiss-table lookup inside CVehicleHandlingComponent (comp17, 0x14020A1C0).
uint64_t LookupHandlingBlock(uint64_t base, uint64_t comp17, uint64_t parStructSlotRva) noexcept {
    if (comp17 < 0x10000ULL || parStructSlotRva == 0) return 0;
    uint64_t parStruct = 0;
    if (!ReadT(base + parStructSlotRva, parStruct) || parStruct < 0x10000ULL) return 0;
    uint32_t typeKey = 0;
    if (!ReadT(parStruct + 0x68ULL, typeKey) || typeKey == 0) return 0;

    uint64_t blockPtrs = 0, groups = 0;
    uint32_t groupCount = 0;
    if (!ReadT(comp17 + 0x28ULL, blockPtrs) || blockPtrs < 0x10000ULL) return 0;
    if (!ReadT(comp17 + 0x30ULL, groupCount) || groupCount == 0U || groupCount > 128U) return 0;
    if (!ReadT(comp17 + 0x38ULL, groups) || groups < 0x10000ULL) return 0;

    const uint32_t h = HandlingMurmurMix32(typeKey);
    const uint8_t h2 = static_cast<uint8_t>(h & 0x7FU);
    const bool pow2 = (groupCount & (groupCount - 1U)) == 0U;
    uint32_t g = pow2 ? ((h >> 7) & (groupCount - 1U)) : ((h >> 7) % groupCount);

    for (uint32_t probe = 0; probe < groupCount; ++probe) {
        const uint64_t grpAddr = groups + static_cast<uint64_t>(g) * 0x90ULL;
        if (!IsReadableRange(grpAddr, 0x90)) return 0;
        const auto* grp = reinterpret_cast<const uint8_t*>(grpAddr);
        bool sawEmpty = false;
        for (int s = 0; s < 16; ++s) {
            if (grp[s] == h2) {
                uint32_t k = 0, blockIdx = 0;
                std::memcpy(&k, grp + 0x10 + s * 8, 4);
                if (k == typeKey) {
                    std::memcpy(&blockIdx, grp + 0x14 + s * 8, 4);
                    if (blockIdx >= 128U) return 0;
                    uint64_t blk = 0;
                    if (ReadT(blockPtrs + static_cast<uint64_t>(blockIdx) * 8ULL, blk) && blk >= 0x10000ULL) {
                        return blk;
                    }
                    return 0;
                }
            } else if ((grp[s] & 0x80U) != 0U) {
                sawEmpty = true;
            }
        }
        if (sawEmpty) return 0;
        g = pow2 ? ((g + 1U) & (groupCount - 1U)) : ((g + 1U) % groupCount);
    }
    return 0;
}

struct LiveHandlingPtrs {
    uint64_t vehPtr = 0;
    uint64_t baseBlk = 0;
    uint64_t wheelCarBlk = 0;
    uint64_t suspBlk = 0;
    uint64_t aeroBlk = 0;
    uint64_t drivetrainComp = 0;
    uint64_t windowComp = 0;
};

bool ResolveLiveHandling(const Vehicle& veh, LiveHandlingPtrs& out) noexcept {
    out = LiveHandlingPtrs{};
    if (getGameVersion() != kBuild1021) return false;
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (base == 0) return false;
    const OffsetsConfig off = DefaultOffsets();

    out.vehPtr = ResolveVehiclePtr(base, veh, off);
    if (out.vehPtr == 0) return false;
    uint32_t compHandle = 0;
    if (!ReadT(out.vehPtr + off.entityComponentHandleOff, compHandle)) return false;

    const uint64_t comp17 = ResolveVehEcsComp(base, compHandle, off.vehEcsCompIdxHandling, off);
    if (comp17 != 0) {
        if (off.rvaParStructBaseHandling)
            out.baseBlk = LookupHandlingBlock(base, comp17, *off.rvaParStructBaseHandling);
        if (off.rvaParStructWheelCarHandling)
            out.wheelCarBlk = LookupHandlingBlock(base, comp17, *off.rvaParStructWheelCarHandling);
        if (off.rvaParStructSuspensionHandling)
            out.suspBlk = LookupHandlingBlock(base, comp17, *off.rvaParStructSuspensionHandling);
        if (off.rvaParStructAeroHandling)
            out.aeroBlk = LookupHandlingBlock(base, comp17, *off.rvaParStructAeroHandling);
    }
    out.drivetrainComp = ResolveVehEcsComp(base, compHandle, off.vehEcsCompIdxDrivetrain, off);
    out.windowComp = ResolveVehEcsComp(base, compHandle, off.vehEcsCompIdxWindow, off);
    return (out.baseBlk != 0 || out.wheelCarBlk != 0 || out.drivetrainComp != 0 || out.windowComp != 0);
}

bool IsValidVehicleEntity(const Vehicle& veh) noexcept {
    return veh.valid() && ENTITY::DOES_ENTITY_EXIST(veh) != FALSE && ENTITY::IS_ENTITY_A_VEHICLE(veh) != FALSE;
}

} // namespace

uint32_t HandlingMurmurMix32(uint32_t key) noexcept {
    uint32_t h = key;
    h ^= h >> 16;
    h *= 0x85EBCA6BU;
    h ^= h >> 13;
    h *= 0xC2B2AE35U;
    h ^= h >> 16;
    return h;
}

const char* HandlingPresetName(HandlingPreset preset) noexcept {
    switch (preset) {
    case HandlingPreset::Stock:       return "Stock";
    case HandlingPreset::Drift:       return "Drift";
    case HandlingPreset::GripTrack:   return "Grip / Track";
    case HandlingPreset::HeavyRammer: return "Heavy / Rammer";
    case HandlingPreset::SuperArcade: return "Super / Arcade";
    default:                          return "Stock";
    }
}

const char* SurfaceGripPresetName(SurfaceGripPreset grip) noexcept {
    switch (grip) {
    case SurfaceGripPreset::Stock:       return "Stock";
    case SurfaceGripPreset::IceDrift:    return "Ice / Drift (0.35)";
    case SurfaceGripPreset::WetStreet:   return "Wet Street (0.65)";
    case SurfaceGripPreset::SportGrip:   return "Sport Grip (1.45)";
    case SurfaceGripPreset::TrackSlicks: return "Track Slicks (2.20)";
    case SurfaceGripPreset::SuperGlue:   return "Super Glue (3.20)";
    default:                             return "Stock";
    }
}

float SurfaceGripFrictionValue(SurfaceGripPreset grip) noexcept {
    switch (grip) {
    case SurfaceGripPreset::Stock:       return -1.0f;
    case SurfaceGripPreset::IceDrift:    return 0.35f;
    case SurfaceGripPreset::WetStreet:   return 0.65f;
    case SurfaceGripPreset::SportGrip:   return 1.45f;
    case SurfaceGripPreset::TrackSlicks: return 2.20f;
    case SurfaceGripPreset::SuperGlue:   return 3.20f;
    default:                             return -1.0f;
    }
}

float ClampHandlingMult(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return 1.0f;
    return std::clamp(v, lo, hi);
}

int32_t ComputeTunedGearCount(int32_t stockGears, int gearDelta) noexcept {
    const int32_t base = std::clamp<int32_t>(stockGears, 1, 10);
    return std::clamp<int32_t>(base + gearDelta, 1, 10);
}

HandlingTuning MakeHandlingPreset(HandlingPreset preset) noexcept {
    HandlingTuning t{};
    t.preset = preset;
    switch (preset) {
    case HandlingPreset::Drift:
        t.surfaceGrip = SurfaceGripPreset::WetStreet;
        t.reduceGrip = true;
        t.massMult = 0.90f;
        t.brakeMult = 1.35f;
        t.steeringMult = 1.45f;
        t.driveBias = 0.0f;       // Pure RWD
        t.tractionBias = 0.62f;   // Front-biased grip so rear steps out smoothly
        t.lowSpeedLossMult = 1.80f;
        t.powerMult = 2.4f;
        t.topSpeedPct = 20.0f;
        t.suspensionRaiseDelta = -0.04f;
        t.antiRollMult = 1.25f;
        t.downforceMult = 0.85f;
        t.gearDelta = 0;
        break;
    case HandlingPreset::GripTrack:
        t.surfaceGrip = SurfaceGripPreset::TrackSlicks;
        t.reduceGrip = false;
        t.massMult = 0.95f;
        t.brakeMult = 1.85f;
        t.steeringMult = 1.25f;
        t.driveBias = 0.45f;      // Balanced AWD
        t.tractionBias = 0.50f;
        t.lowSpeedLossMult = 0.35f;
        t.powerMult = 2.8f;
        t.topSpeedPct = 45.0f;
        t.suspensionRaiseDelta = -0.06f;
        t.antiRollMult = 1.90f;
        t.downforceMult = 2.40f;
        t.gearDelta = 1;
        break;
    case HandlingPreset::HeavyRammer:
        t.surfaceGrip = SurfaceGripPreset::SportGrip;
        t.reduceGrip = false;
        t.massMult = 3.50f;
        t.brakeMult = 2.20f;
        t.steeringMult = 1.10f;
        t.driveBias = 0.50f;      // 50/50 AWD traction
        t.tractionBias = 0.50f;
        t.lowSpeedLossMult = 0.45f;
        t.powerMult = 3.6f;
        t.topSpeedPct = 25.0f;
        t.suspensionRaiseDelta = 0.06f;
        t.antiRollMult = 1.75f;
        t.downforceMult = 1.50f;
        t.gearDelta = 0;
        break;
    case HandlingPreset::SuperArcade:
        t.surfaceGrip = SurfaceGripPreset::SuperGlue;
        t.reduceGrip = false;
        t.massMult = 0.85f;
        t.brakeMult = 2.50f;
        t.steeringMult = 1.35f;
        t.driveBias = 0.50f;
        t.tractionBias = 0.50f;
        t.lowSpeedLossMult = 0.20f;
        t.powerMult = 5.0f;
        t.topSpeedPct = 85.0f;
        t.suspensionRaiseDelta = -0.05f;
        t.antiRollMult = 2.20f;
        t.downforceMult = 3.00f;
        t.gearDelta = 2;
        break;
    case HandlingPreset::Stock:
    default:
        break;
    }
    return t;
}

bool StarHandling::AnyActive() const noexcept {
    if (vehicleArmor_) return true;
    if (tuning_.preset != HandlingPreset::Stock) return true;
    if (tuning_.surfaceGrip != SurfaceGripPreset::Stock) return true;
    if (tuning_.reduceGrip) return true;
    if (std::fabs(tuning_.massMult - 1.0f) > 0.01f) return true;
    if (std::fabs(tuning_.brakeMult - 1.0f) > 0.01f) return true;
    if (std::fabs(tuning_.steeringMult - 1.0f) > 0.01f) return true;
    if (std::fabs(tuning_.powerMult - 1.0f) > 0.01f) return true;
    if (std::fabs(tuning_.topSpeedPct) > 0.5f) return true;
    if (std::fabs(tuning_.suspensionRaiseDelta) > 0.005f) return true;
    if (tuning_.gearDelta != 0) return true;
    return false;
}

bool StarHandling::ApplyTuningToVehicle(const Vehicle& veh, bool forceWrite) {
    if (!IsValidVehicleEntity(veh)) return false;

    LiveHandlingPtrs ptrs{};
    const bool hasLiveStruct = ResolveLiveHandling(veh, ptrs);

    if (hasLiveStruct && ptrs.baseBlk != 0) {
        auto it = stockByBase_.find(ptrs.baseBlk);
        if (it == stockByBase_.end()) {
            HandlingStockBaseline snap{};
            if (ReadT(ptrs.baseBlk + 0x08ULL, snap.mass) && std::isfinite(snap.mass) && snap.mass > 10.0f) {
                (void)ReadT(ptrs.baseBlk + 0x0CULL, snap.drag);
                snap.hasBase = true;
            }
            if (ptrs.wheelCarBlk != 0) {
                if (ReadT(ptrs.wheelCarBlk + 0x08ULL, snap.steeringLock) && std::isfinite(snap.steeringLock)) {
                    (void)ReadT(ptrs.wheelCarBlk + 0x58ULL, snap.driveBias);
                    (void)ReadT(ptrs.wheelCarBlk + 0x5CULL, snap.driveBiasFront);
                    (void)ReadT(ptrs.wheelCarBlk + 0x60ULL, snap.driveBiasRear);
                    (void)ReadT(ptrs.wheelCarBlk + 0xB4ULL, snap.brakeForce);
                    (void)ReadT(ptrs.wheelCarBlk + 0xC4ULL, snap.handBrakeForce);
                    (void)ReadT(ptrs.wheelCarBlk + 0xF8ULL, snap.tractionBias);
                    (void)ReadT(ptrs.wheelCarBlk + 0x100ULL, snap.lowSpeedLoss);
                    snap.hasWheelCar = true;
                }
            }
            if (ptrs.suspBlk != 0) {
                if (ReadT(ptrs.suspBlk + 0x9CULL, snap.suspensionRaise) && std::isfinite(snap.suspensionRaise)) {
                    (void)ReadT(ptrs.suspBlk + 0x08ULL, snap.compDamp);
                    (void)ReadT(ptrs.suspBlk + 0x0CULL, snap.reboundDamp);
                    (void)ReadT(ptrs.suspBlk + 0xACULL, snap.antiRoll);
                    snap.hasSuspension = true;
                }
            }
            if (ptrs.aeroBlk != 0) {
                if (ReadT(ptrs.aeroBlk + 0x18ULL, snap.minDownforce) && std::isfinite(snap.minDownforce)) {
                    (void)ReadT(ptrs.aeroBlk + 0x1CULL, snap.maxDownforce);
                    snap.hasAero = true;
                }
            }
            if (ptrs.drivetrainComp != 0) {
                int32_t g = 0;
                if (ReadT(ptrs.drivetrainComp + 0xE4ULL, g) && g >= 1 && g <= 10) {
                    snap.topGear = g;
                    snap.hasDrivetrain = true;
                }
            }
            it = stockByBase_.emplace(ptrs.baseBlk, snap).first;
        }

        const HandlingStockBaseline& baseSnap = it->second;
        if (forceWrite || veh != lastTunedVeh_) {
            if (baseSnap.hasBase) {
                const float mass = std::clamp(baseSnap.mass * tuning_.massMult, 250.0f, 35000.0f);
                (void)WriteT(ptrs.baseBlk + 0x08ULL, mass);
            }
            if (baseSnap.hasWheelCar && ptrs.wheelCarBlk != 0) {
                const float steer = std::clamp(baseSnap.steeringLock * tuning_.steeringMult, 0.25f, 1.35f);
                const float brake = std::clamp(baseSnap.brakeForce * tuning_.brakeMult, 0.1f, 6.0f);
                const float hbrake = std::clamp(baseSnap.handBrakeForce * tuning_.brakeMult, 0.1f, 6.0f);
                const float loss = std::clamp(baseSnap.lowSpeedLoss * tuning_.lowSpeedLossMult, 0.05f, 4.0f);
                (void)WriteT(ptrs.wheelCarBlk + 0x08ULL, steer);
                (void)WriteT(ptrs.wheelCarBlk + 0xB4ULL, brake);
                (void)WriteT(ptrs.wheelCarBlk + 0xC4ULL, hbrake);
                (void)WriteT(ptrs.wheelCarBlk + 0x100ULL, loss);
                if (tuning_.driveBias >= 0.0f) {
                    const float fwd = std::clamp(tuning_.driveBias, 0.0f, 1.0f);
                    const float rwd = 1.0f - fwd;
                    (void)WriteT(ptrs.wheelCarBlk + 0x58ULL, fwd);
                    (void)WriteT(ptrs.wheelCarBlk + 0x5CULL, fwd);
                    (void)WriteT(ptrs.wheelCarBlk + 0x60ULL, rwd);
                } else {
                    (void)WriteT(ptrs.wheelCarBlk + 0x58ULL, baseSnap.driveBias);
                    (void)WriteT(ptrs.wheelCarBlk + 0x5CULL, baseSnap.driveBiasFront);
                    (void)WriteT(ptrs.wheelCarBlk + 0x60ULL, baseSnap.driveBiasRear);
                }
                const float tBias = (tuning_.tractionBias >= 0.0f)
                                        ? std::clamp(tuning_.tractionBias, 0.20f, 0.80f)
                                        : baseSnap.tractionBias;
                (void)WriteT(ptrs.wheelCarBlk + 0xF8ULL, tBias);
            }
            if (baseSnap.hasSuspension && ptrs.suspBlk != 0) {
                const float raise = std::clamp(baseSnap.suspensionRaise + tuning_.suspensionRaiseDelta, -0.25f, 0.35f);
                const float antiRoll = std::clamp(baseSnap.antiRoll * tuning_.antiRollMult, 0.05f, 5.0f);
                (void)WriteT(ptrs.suspBlk + 0x9CULL, raise);
                (void)WriteT(ptrs.suspBlk + 0xACULL, antiRoll);
            }
            if (baseSnap.hasAero && ptrs.aeroBlk != 0) {
                const float minDf = std::clamp(baseSnap.minDownforce * tuning_.downforceMult, 0.1f, 8.0f);
                const float maxDf = std::clamp(baseSnap.maxDownforce * tuning_.downforceMult, 0.1f, 10.0f);
                (void)WriteT(ptrs.aeroBlk + 0x18ULL, minDf);
                (void)WriteT(ptrs.aeroBlk + 0x1CULL, maxDf);
            }
            if (baseSnap.hasDrivetrain && ptrs.drivetrainComp != 0) {
                const int32_t gears = ComputeTunedGearCount(baseSnap.topGear, tuning_.gearDelta);
                (void)WriteT(ptrs.drivetrainComp + 0xE4ULL, gears);
            }
        }
    }

    // Verified official natives for power, top speed, surface grip, and reduce-grip drift flag:
    if (std::fabs(tuning_.powerMult - 1.0f) > 0.01f || forceWrite) {
        VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(veh, tuning_.powerMult);
    }
    if (std::fabs(tuning_.topSpeedPct) > 0.5f || forceWrite) {
        VEHICLE::MODIFY_VEHICLE_TOP_SPEED(veh, std::clamp(tuning_.topSpeedPct, -50.0f, 100.0f));
    }
    const float fric = SurfaceGripFrictionValue(tuning_.surfaceGrip);
    if (fric > 0.0f) {
        VEHICLE::SET_VEHICLE_FRICTION_OVERRIDE(veh, fric);
    } else if (forceWrite) {
        VEHICLE::SET_VEHICLE_FRICTION_OVERRIDE(veh, 1.0f);
    }
    vh::invoke<void>(kNativeSetVehReduceGrip, veh, tuning_.reduceGrip ? TRUE : FALSE);

    lastTunedVeh_ = veh;
    handlingDirty_ = false;
    return true;
}

void StarHandling::ApplyArmorToVehicle(const Vehicle& veh, bool enable) {
    if (!IsValidVehicleEntity(veh)) return;

    // 1. Bulletproof tires + fix any currently flat tyres
    VEHICLE::SET_VEHICLE_TYRES_CAN_BURST(veh, enable ? FALSE : TRUE);
    if (enable) {
        for (int wheel = 0; wheel < 8; ++wheel) {
            if (VEHICLE::IS_VEHICLE_TYRE_BURST(veh, wheel, FALSE) != FALSE) {
                VEHICLE::SET_VEHICLE_TYRE_FIXED(veh, wheel);
            }
        }
    }

    // 2. Reinforced frame, axles, engine bullet immunity, fuel tank & light armor (all verified natives)
    VEHICLE::SET_VEHICLE_STRONG(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_VEHICLE_HAS_STRONG_AXLES(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_VEHICLE_WHEELS_CAN_BREAK_OFF_WHEN_BLOW_UP(veh, enable ? FALSE : TRUE);
    VEHICLE::SET_VEHICLE_HAS_UNBREAKABLE_LIGHTS(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_DISABLE_VEHICLE_ENGINE_FIRES(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_DAMAGE(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_FIRES(veh, enable ? TRUE : FALSE);
    VEHICLE::SET_FORCE_VEHICLE_ENGINE_DAMAGE_BY_BULLET(veh, FALSE);

    // 3. Bulletproof / shatter-immune windows via verified CVehicleWindowComponent (compIdx 0x0F):
    //    bytes [comp0F + 0x4CC .. +0x4D7] checked by 0x14528A800 at entry of shatter handler 0x1404579F0.
    LiveHandlingPtrs ptrs{};
    if (ResolveLiveHandling(veh, ptrs) && ptrs.windowComp != 0) {
        const uint8_t flag = enable ? 1U : 0U;
        for (uint32_t off = 0x4CCU; off <= 0x4D7U; ++off) {
            (void)WriteT(ptrs.windowComp + off, flag);
        }
    }
    lastArmoredVeh_ = enable ? veh : Vehicle{};
}

void StarHandling::RestoreArmorOnVehicle(const Vehicle& veh) {
    if (IsValidVehicleEntity(veh)) {
        ApplyArmorToVehicle(veh, false);
    }
    lastArmoredVeh_ = Vehicle{};
}

void StarHandling::Tick(const Vehicle& veh, float dtSeconds) {
    if (!AnyActive()) return;
    if (!IsValidVehicleEntity(veh)) return;

    reapplyTimer_ -= dtSeconds;
    const bool vehChanged = (veh != lastTunedVeh_);
    if (handlingDirty_ || vehChanged || reapplyTimer_ <= 0.0f) {
        reapplyTimer_ = 0.5f;
        if (tuning_.preset != HandlingPreset::Stock ||
            tuning_.surfaceGrip != SurfaceGripPreset::Stock ||
            tuning_.reduceGrip ||
            std::fabs(tuning_.massMult - 1.0f) > 0.01f ||
            std::fabs(tuning_.brakeMult - 1.0f) > 0.01f ||
            std::fabs(tuning_.steeringMult - 1.0f) > 0.01f ||
            std::fabs(tuning_.powerMult - 1.0f) > 0.01f ||
            std::fabs(tuning_.topSpeedPct) > 0.5f ||
            std::fabs(tuning_.suspensionRaiseDelta) > 0.005f ||
            tuning_.gearDelta != 0) {
            (void)ApplyTuningToVehicle(veh, handlingDirty_ || vehChanged);
        }
        if (vehicleArmor_) {
            ApplyArmorToVehicle(veh, true);
        }
    }
}

bool StarHandling::ApplyPreset(const Vehicle& veh, HandlingPreset preset, std::string* outStatus) {
    tuning_ = MakeHandlingPreset(preset);
    handlingDirty_ = true;
    const bool ok = IsValidVehicleEntity(veh) ? ApplyTuningToVehicle(veh, true) : true;
    if (outStatus) {
        *outStatus = std::string("Handling Preset: ") + HandlingPresetName(preset) +
                     (IsValidVehicleEntity(veh) ? "" : " (applies when in vehicle)");
    }
    return ok;
}

bool StarHandling::StepPreset(const Vehicle& veh, int delta, std::string* outStatus) {
    const int count = static_cast<int>(HandlingPreset::Count);
    int idx = (static_cast<int>(tuning_.preset) + delta) % count;
    if (idx < 0) idx += count;
    return ApplyPreset(veh, static_cast<HandlingPreset>(idx), outStatus);
}

bool StarHandling::StepSurfaceGrip(const Vehicle& veh, int delta, std::string* outStatus) {
    const int count = static_cast<int>(SurfaceGripPreset::Count);
    int idx = (static_cast<int>(tuning_.surfaceGrip) + delta) % count;
    if (idx < 0) idx += count;
    tuning_.surfaceGrip = static_cast<SurfaceGripPreset>(idx);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) *outStatus = std::string("Surface Grip: ") + SurfaceGripPresetName(tuning_.surfaceGrip);
    return true;
}

bool StarHandling::SetReduceGrip(const Vehicle& veh, bool on, std::string* outStatus) {
    tuning_.reduceGrip = on;
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) *outStatus = on ? "Drift Slip (Reduce Grip): ON" : "Drift Slip (Reduce Grip): OFF";
    return true;
}

bool StarHandling::AdjustMassMult(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.massMult = ClampHandlingMult(std::round((tuning_.massMult + delta) * 10.0f) * 0.1f, 0.3f, 5.0f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Car Weight: %.1fx stock", tuning_.massMult);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustBrakeMult(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.brakeMult = ClampHandlingMult(std::round((tuning_.brakeMult + delta) * 10.0f) * 0.1f, 0.3f, 4.0f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Brakes & Handbrake: %.1fx", tuning_.brakeMult);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustSteeringMult(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.steeringMult = ClampHandlingMult(std::round((tuning_.steeringMult + delta) * 20.0f) * 0.05f, 0.5f, 2.0f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Steering Angle: %.2fx", tuning_.steeringMult);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustPowerMult(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.powerMult = ClampHandlingMult(std::round((tuning_.powerMult + delta) * 10.0f) * 0.1f, 0.5f, 12.0f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Drive Power: %.1fx", tuning_.powerMult);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustTopSpeedPct(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.topSpeedPct = ClampHandlingMult(std::round(tuning_.topSpeedPct + delta), -50.0f, 100.0f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Top Speed Boost: %+.0f%%", tuning_.topSpeedPct);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustSuspensionRaise(const Vehicle& veh, float delta, std::string* outStatus) {
    tuning_.suspensionRaiseDelta = ClampHandlingMult(
        std::round((tuning_.suspensionRaiseDelta + delta) * 100.0f) * 0.01f, -0.15f, 0.25f);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Ride Height: %+.2f m", tuning_.suspensionRaiseDelta);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::AdjustGearDelta(const Vehicle& veh, int delta, std::string* outStatus) {
    tuning_.gearDelta = std::clamp(tuning_.gearDelta + delta, -2, 4);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) (void)ApplyTuningToVehicle(veh, true);
    if (outStatus) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "Gears Offset: %+d", tuning_.gearDelta);
        *outStatus = buf;
    }
    return true;
}

bool StarHandling::ResetCurrentVehicleToStock(const Vehicle& veh, std::string* outStatus) {
    tuning_ = MakeHandlingPreset(HandlingPreset::Stock);
    handlingDirty_ = true;
    if (IsValidVehicleEntity(veh)) {
        (void)ApplyTuningToVehicle(veh, true);
    }
    if (outStatus) *outStatus = "Handling reset to Stock";
    return true;
}

void StarHandling::SetVehicleArmor(const Vehicle& veh, bool on, std::string* outStatus) {
    vehicleArmor_ = on;
    if (IsValidVehicleEntity(veh)) {
        ApplyArmorToVehicle(veh, on);
    } else if (!on && lastArmoredVeh_.valid()) {
        RestoreArmorOnVehicle(lastArmoredVeh_);
    }
    if (outStatus) {
        *outStatus = on
            ? "Vehicle Armor ON (Bulletproof Windows, Tires & Frame)"
            : "Vehicle Armor OFF";
    }
}

void StarHandling::RestoreAll(const Vehicle& curVeh) {
    if (IsValidVehicleEntity(curVeh)) {
        tuning_ = MakeHandlingPreset(HandlingPreset::Stock);
        (void)ApplyTuningToVehicle(curVeh, true);
        if (vehicleArmor_) ApplyArmorToVehicle(curVeh, false);
    }
    if (lastArmoredVeh_.valid() && lastArmoredVeh_ != curVeh) {
        RestoreArmorOnVehicle(lastArmoredVeh_);
    }
    tuning_ = MakeHandlingPreset(HandlingPreset::Stock);
    vehicleArmor_ = false;
    handlingDirty_ = false;
    lastTunedVeh_ = Vehicle{};
    lastArmoredVeh_ = Vehicle{};
}

} // namespace gta6
