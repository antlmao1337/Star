#pragma once

#include "Math.hpp"
#include "types.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace gta6 {

enum class HandlingPreset : int {
    Stock = 0,
    Drift = 1,
    GripTrack = 2,
    HeavyRammer = 3,
    SuperArcade = 4,
    Count = 5
};

enum class SurfaceGripPreset : int {
    Stock = 0,
    IceDrift = 1,
    WetStreet = 2,
    SportGrip = 3,
    TrackSlicks = 4,
    SuperGlue = 5,
    Count = 6
};

// Pure handling multipliers & parameters (1.0f = stock).
// Every field maps to a verified GTA VI 1.0.2.1 CHandlingData / CVehicle ECS field or native.
struct HandlingTuning {
    HandlingPreset preset = HandlingPreset::Stock;
    SurfaceGripPreset surfaceGrip = SurfaceGripPreset::Stock;
    bool reduceGrip = false;           // VEHICLE::_0x119635536CC86D8E (comp0C + 0xFC bit 0x20)
    float massMult = 1.0f;             // BaseHandling + 0x08 (fMass)
    float brakeMult = 1.0f;            // WheelCarHandling + 0xB4 (fBrakeForce) & +0xC4 (fHandBrakeForce)
    float steeringMult = 1.0f;         // WheelCarHandling + 0x08 (fSteeringLock)
    float driveBias = -1.0f;           // WheelCarHandling + 0x58/5C/60 (<0 = stock, 0=RWD, 0.5=AWD, 1=FWD)
    float tractionBias = -1.0f;        // WheelCarHandling + 0xF8 (<0 = stock, 0.25..0.75)
    float lowSpeedLossMult = 1.0f;     // WheelCarHandling + 0x100 (fLowSpeedTractionLossMult)
    float powerMult = 1.0f;            // SET_VEHICLE_CHEAT_POWER_INCREASE (1.0..12.0)
    float topSpeedPct = 0.0f;          // MODIFY_VEHICLE_TOP_SPEED (-50..+100%)
    float suspensionRaiseDelta = 0.0f; // SuspensionHandling + 0x9C (-0.15..+0.25 m)
    float antiRollMult = 1.0f;         // SuspensionHandling + 0xAC (fAntiRollBarForce)
    float downforceMult = 1.0f;        // AeroHandling + 0x18/+0x1C
    int gearDelta = 0;                 // CVehicleDrivetrainComponent + 0xE4 (-2..+4 gears)
};

// Stock baseline captured once per unique BaseHandling* / vehicle before mutating.
struct HandlingStockBaseline {
    bool hasBase = false;
    float mass = 1500.0f;
    float drag = 1.0f;

    bool hasWheelCar = false;
    float steeringLock = 0.65f;
    float driveBias = 0.0f;
    float driveBiasFront = 0.0f;
    float driveBiasRear = 1.0f;
    float brakeForce = 0.8f;
    float handBrakeForce = 0.6f;
    float tractionBias = 0.5f;
    float lowSpeedLoss = 1.0f;

    bool hasSuspension = false;
    float compDamp = 1.0f;
    float reboundDamp = 1.0f;
    float suspensionRaise = 0.0f;
    float antiRoll = 0.5f;

    bool hasAero = false;
    float minDownforce = 1.0f;
    float maxDownforce = 1.0f;

    bool hasDrivetrain = false;
    int32_t topGear = 6;
};

// Pure offline-testable helpers
const char* HandlingPresetName(HandlingPreset preset) noexcept;
const char* SurfaceGripPresetName(SurfaceGripPreset grip) noexcept;
float SurfaceGripFrictionValue(SurfaceGripPreset grip) noexcept; // < 0 means stock / no override
HandlingTuning MakeHandlingPreset(HandlingPreset preset) noexcept;
float ClampHandlingMult(float v, float lo, float hi) noexcept;
int32_t ComputeTunedGearCount(int32_t stockGears, int gearDelta) noexcept;
uint32_t HandlingMurmurMix32(uint32_t key) noexcept;

class StarHandling {
public:
    StarHandling() = default;

    // Applies live handling tuning & Vehicle Armor to the current vehicle (zero work when inactive).
    void Tick(const Vehicle& veh, float dtSeconds);

    // Handling Tuner actions
    bool ApplyPreset(const Vehicle& veh, HandlingPreset preset, std::string* outStatus = nullptr);
    bool StepPreset(const Vehicle& veh, int delta, std::string* outStatus = nullptr);
    bool StepSurfaceGrip(const Vehicle& veh, int delta, std::string* outStatus = nullptr);
    bool SetReduceGrip(const Vehicle& veh, bool on, std::string* outStatus = nullptr);
    bool AdjustMassMult(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustBrakeMult(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustSteeringMult(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustPowerMult(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustTopSpeedPct(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustSuspensionRaise(const Vehicle& veh, float delta, std::string* outStatus = nullptr);
    bool AdjustGearDelta(const Vehicle& veh, int delta, std::string* outStatus = nullptr);
    bool ResetCurrentVehicleToStock(const Vehicle& veh, std::string* outStatus = nullptr);

    // Vehicle Armor (bulletproof windows + bulletproof tires + reinforced frame/axles/tank)
    void SetVehicleArmor(const Vehicle& veh, bool on, std::string* outStatus = nullptr);
    bool IsVehicleArmorEnabled() const noexcept { return vehicleArmor_; }

    bool AnyActive() const noexcept;
    const HandlingTuning& Tuning() const noexcept { return tuning_; }
    void RestoreAll(const Vehicle& curVeh);

private:
    bool ApplyTuningToVehicle(const Vehicle& veh, bool forceWrite);
    void ApplyArmorToVehicle(const Vehicle& veh, bool enable);
    void RestoreArmorOnVehicle(const Vehicle& veh);

    HandlingTuning tuning_{};
    bool vehicleArmor_ = false;
    bool handlingDirty_ = false;
    Vehicle lastTunedVeh_{};
    Vehicle lastArmoredVeh_{};
    float reapplyTimer_ = 0.0f;

    // Stock snapshots keyed by BaseHandling* address (persists across vehicle spawns of same model).
    std::unordered_map<uint64_t, HandlingStockBaseline> stockByBase_;
};

} // namespace gta6
