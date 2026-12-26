#pragma once

#include "Math.hpp"
#include "Offsets.hpp"
#include "ProcessMemory.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gta6 {

struct PedHandleInfo {
    uint64_t pedPtr = 0;
    uint32_t componentHandle = 0;
    bool valid = false;
};

struct CharacterSnapshot {
    PedHandleInfo localPed{};
    PedHandleInfo jasonPed{};
    PedHandleInfo luciaPed{};

    bool localIsJason = false;
    bool localIsLucia = false;

    PedHandleInfo PartnerPed() const noexcept {
        if (localIsJason) return luciaPed;
        if (localIsLucia) return jasonPed;
        return {};
    }

    std::string ActiveName() const {
        if (localIsJason) return "Jason";
        if (localIsLucia) return "Lucia";
        if (localPed.valid) return "Player";
        return "None";
    }
};

struct MapWaypointInfo {
    Vec3 position{};
    bool hasZ = false;
    bool active = false;
};

struct SavedPhInstCollision {
    uint64_t phInstPtr = 0;
    uint8_t origFlags18 = 0;
    uint8_t origFlags19 = 0;
    uint64_t origTypeFlags = 0;
    uint64_t origIncludeFlags = 0;
};

struct SavedMultiColEntry {
    uint64_t entryPtr = 0;
    uint64_t origIncludeMask = 0;
};

struct PedCollisionSnapshot {
    uint64_t pedPtr = 0;

    uint8_t origEntityColState = 0;
    bool hasEntityColState = false;

    uint8_t origEntityColReason = 0;
    bool hasEntityColReason = false;

    uint64_t pedCollisionCompPtr = 0;
    uint32_t origPedColFlags234 = 0;
    uint32_t origPedColFlags238 = 0;
    bool hasPedColFlags234 = false;
    bool hasPedColFlags238 = false;

    std::vector<SavedPhInstCollision> savedPhInsts;
    std::vector<SavedMultiColEntry> savedMultiColEntries;

    uint64_t pedConfigCompPtr = 0;
    uint64_t origPedConfigFlags = 0;
    bool hasPedConfigFlags = false;

    uint64_t scriptFlagsCompPtr = 0;
    uint32_t origScriptFlags = 0;
    bool hasScriptFlags = false;

    uint64_t gravityExtPtr = 0;
    uint8_t origGravityByte = 0;
    bool hasGravityExt = false;
};

class GameWorld {
public:
    explicit GameWorld(const OffsetsConfig& offsets = DefaultOffsets()) noexcept
        : offsets_(offsets) {}

    CharacterSnapshot ReadCharacters(const ProcessMemory& mem) const noexcept;

    std::optional<uint64_t> ResolveEntityComponent(
        const ProcessMemory& mem,
        uint32_t componentHandle,
        uint32_t compIdxByteOffset) const noexcept;

    std::optional<uint64_t> ResolvePedEcsComponent(
        const ProcessMemory& mem,
        uint32_t componentHandle,
        uint32_t compIdx) const noexcept;

    std::optional<uint64_t> GetMultiCollisionComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetDamageComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetProofsComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetScriptFlagsComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPhysicsObjectComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPhysicsComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPedConfigFlagsComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPlayerInfoComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPedCollisionComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPedMotionComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> GetPedRagdollComponent(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<uint64_t> FindGravityExtension(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;

    std::optional<Vec3> ReadPedPosition(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    bool WritePedPosition(const ProcessMemory& mem, const PedHandleInfo& ped, const Vec3& worldPos) const noexcept;

    std::optional<BasisVectors> ReadPedBasis(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;
    std::optional<BasisVectors> ReadGameplayCameraBasis(const ProcessMemory& mem) const noexcept;
    std::optional<float> ReadCurrentCameraFov(const ProcessMemory& mem) const noexcept;

    bool ApplyFovOverride(
        const ProcessMemory& mem,
        float fovDegrees,
        std::array<uint8_t, 10>& savedOrigBytes,
        bool& hasSavedOrig) const noexcept;
    void RestoreFovOverride(
        const ProcessMemory& mem,
        const std::array<uint8_t, 10>& savedOrigBytes,
        bool hasSavedOrig) const noexcept;

    std::optional<MapWaypointInfo> ReadMapWaypoint(const ProcessMemory& mem) const noexcept;

    bool SaveAndDisableCollision(
        const ProcessMemory& mem,
        const PedHandleInfo& ped,
        PedCollisionSnapshot& outSaved) const noexcept;
    bool EnforceCollisionDisabled(
        const ProcessMemory& mem,
        const PedHandleInfo& ped,
        PedCollisionSnapshot* snapshotToRecord = nullptr) const noexcept;
    void RestoreCollision(
        const ProcessMemory& mem,
        const PedHandleInfo& ped,
        const PedCollisionSnapshot& saved) const noexcept;

    bool ZeroPedVelocity(const ProcessMemory& mem, const PedHandleInfo& ped) const noexcept;

    const OffsetsConfig& Offsets() const noexcept { return offsets_; }

private:
    PedHandleInfo ValidatePed(const ProcessMemory& mem, uint64_t pedPtr) const noexcept;
    std::optional<uint64_t> ResolvePedHandle(const ProcessMemory& mem, uint32_t pedHandle) const noexcept;
    std::optional<uint64_t> LookupRosterPed(const ProcessMemory& mem, uint32_t charHash) const noexcept;

    const OffsetsConfig& offsets_;
};

} // namespace gta6
