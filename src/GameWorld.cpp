#include "GameWorld.hpp"

#include <array>
#include <cmath>
#include <cstring>

namespace gta6 {

namespace {

constexpr uint32_t kMaxRosterBlocks = 64;
constexpr uint32_t kMaxPoolElemSize = 0x10000;
constexpr uint32_t kMaxEcsStride = 512;
constexpr uint32_t kMaxMultiColEntries = 64;
constexpr uint32_t kMaxExtensions = 64;
constexpr size_t kMaxSavedPhInsts = 64;

} // namespace

PedHandleInfo GameWorld::ValidatePed(const ProcessMemory& mem, uint64_t pedPtr) const noexcept {
    PedHandleInfo info{};
    if (!IsPlausibleUserPtr(pedPtr)) return info;

    const auto entType = mem.Read<uint8_t>(pedPtr + offsets_.entityTypeOff);
    if (!entType.has_value() || *entType != offsets_.entityTypePed) return info;

    const auto compHandle = mem.Read<uint32_t>(pedPtr + offsets_.entityComponentHandleOff);
    if (!compHandle.has_value() || *compHandle == 0 || *compHandle == 0xFFFFFFFFU) return info;

    info.pedPtr = pedPtr;
    info.componentHandle = *compHandle;
    info.valid = true;
    return info;
}

std::optional<uint64_t> GameWorld::ResolvePedHandle(
    const ProcessMemory& mem,
    uint32_t pedHandle) const noexcept {
    if (!offsets_.rvaPedPool.has_value()) return std::nullopt;
    const uint32_t idx = pedHandle & 0x1FFFFU;
    if (idx == 0x1FFFFU) return std::nullopt;

    const auto poolPtr = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaPedPool);
    if (!poolPtr.has_value() || !IsPlausibleUserPtr(*poolPtr)) return std::nullopt;

    const auto arrayPtr = mem.Read<uint64_t>(*poolPtr + offsets_.poolArrayOff);
    const auto elemSize = mem.Read<uint32_t>(*poolPtr + offsets_.poolElemSizeOff);
    const auto flagsArr = mem.Read<uint64_t>(*poolPtr + offsets_.poolFlagsArrOff);
    const auto mask = mem.Read<uint32_t>(*poolPtr + offsets_.poolFlagsMaskOff);
    if (!arrayPtr || !elemSize || !flagsArr || !mask) return std::nullopt;
    if (!IsPlausibleUserPtr(*arrayPtr) || !IsPlausibleUserPtr(*flagsArr)) return std::nullopt;
    if (*elemSize == 0 || *elemSize > kMaxPoolElemSize) return std::nullopt;

    const auto fval = mem.Read<uint32_t>(*flagsArr + static_cast<uint64_t>(idx) * 4ULL);
    if (!fval.has_value()) return std::nullopt;

    // Generation and liveness validation matching 0x143C29F10 / live larp.exe pool checks.
    if ((*fval & 0x07FE0000U) != (pedHandle & 0xFFFE0000U)) return std::nullopt;
    if (((~(*fval)) & *mask) != 0) return std::nullopt;

    const uint64_t pedPtr = *arrayPtr + static_cast<uint64_t>(idx) * static_cast<uint64_t>(*elemSize);
    return IsPlausibleUserPtr(pedPtr) ? std::optional<uint64_t>(pedPtr) : std::nullopt;
}

std::optional<uint64_t> GameWorld::LookupRosterPed(
    const ProcessMemory& mem,
    uint32_t charHash) const noexcept {
    if (!offsets_.rvaCharacterRoster.has_value()) return std::nullopt;

    const auto rosterPtr = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaCharacterRoster);
    if (!rosterPtr.has_value() || !IsPlausibleUserPtr(*rosterPtr)) return std::nullopt;

    const auto blockCount = mem.Read<uint32_t>(*rosterPtr + offsets_.rosterBlockCountOff);
    const auto blocksPtr = mem.Read<uint64_t>(*rosterPtr + offsets_.rosterBlocksPtrOff);
    if (!blockCount.has_value() || !blocksPtr.has_value()) return std::nullopt;
    if (*blockCount == 0 || *blockCount > kMaxRosterBlocks || !IsPlausibleUserPtr(*blocksPtr)) {
        return std::nullopt;
    }

    for (uint32_t b = 0; b < *blockCount; ++b) {
        const uint64_t blockAddr = *blocksPtr + static_cast<uint64_t>(b) * offsets_.rosterBlockStride;
        std::array<uint8_t, 16> slotFlags{};
        if (!mem.ReadRaw(blockAddr, slotFlags.data(), slotFlags.size())) continue;

        for (uint32_t s = 0; s < offsets_.rosterEntriesPerBlock; ++s) {
            if (slotFlags[s] == 0) continue;
            const uint64_t entryAddr =
                blockAddr + offsets_.rosterEntriesStartOff +
                static_cast<uint64_t>(s) * offsets_.rosterEntryStride;

            const auto hash = mem.Read<uint32_t>(entryAddr + offsets_.rosterEntryCharHashOff);
            if (!hash.has_value() || *hash != charHash) continue;

            const auto pedHandle = mem.Read<uint32_t>(entryAddr + offsets_.rosterEntryPedHandleOff);
            if (!pedHandle.has_value()) continue;

            return ResolvePedHandle(mem, *pedHandle);
        }
    }

    return std::nullopt;
}

CharacterSnapshot GameWorld::ReadCharacters(const ProcessMemory& mem) const noexcept {
    CharacterSnapshot snap{};
    if (!mem.IsAttached()) return snap;

    if (offsets_.rvaLocalPlayerPed.has_value()) {
        if (const auto localPtr = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaLocalPlayerPed)) {
            snap.localPed = ValidatePed(mem, *localPtr);
        }
    }

    if (const auto jasonPtr = LookupRosterPed(mem, offsets_.hashJason)) {
        snap.jasonPed = ValidatePed(mem, *jasonPtr);
    }
    if (const auto luciaPtr = LookupRosterPed(mem, offsets_.hashLucia)) {
        snap.luciaPed = ValidatePed(mem, *luciaPtr);
    }

    if (snap.localPed.valid) {
        snap.localIsJason = (snap.jasonPed.valid && snap.localPed.pedPtr == snap.jasonPed.pedPtr);
        snap.localIsLucia = (snap.luciaPed.valid && snap.localPed.pedPtr == snap.luciaPed.pedPtr);
    }

    return snap;
}

std::optional<uint64_t> GameWorld::ResolveEntityComponent(
    const ProcessMemory& mem,
    uint32_t componentHandle,
    uint32_t compIdxByteOffset) const noexcept {
    if (!offsets_.rvaEntityEcsTable.has_value()) return std::nullopt;

    const uint32_t entityTypeIdx = (componentHandle >> 17) & 0x1FU;
    const uint64_t typeEntry =
        mem.ImageBase() + *offsets_.rvaEntityEcsTable +
        static_cast<uint64_t>(entityTypeIdx) * offsets_.ecsTypeEntryStride;

    const auto stride = mem.Read<uint32_t>(typeEntry + offsets_.ecsTypeStrideOff);
    if (!stride.has_value() || *stride == 0 || *stride > kMaxEcsStride) return std::nullopt;

    const auto compIdx = mem.Read<uint8_t>(typeEntry + compIdxByteOffset);
    if (!compIdx.has_value() || *compIdx == 0xFFU || *compIdx >= *stride) return std::nullopt;

    const auto slotTable = mem.Read<uint64_t>(typeEntry + offsets_.ecsTypeSlotTableOff);
    const auto poolArr = mem.Read<uint64_t>(typeEntry + offsets_.ecsTypePoolArrOff);
    if (!slotTable.has_value() || !poolArr.has_value()) return std::nullopt;
    if (!IsPlausibleUserPtr(*slotTable) || !IsPlausibleUserPtr(*poolArr)) return std::nullopt;

    const uint64_t entityIdx = static_cast<uint64_t>(componentHandle & 0x1FFFFU);
    const uint64_t slotOff = (entityIdx * static_cast<uint64_t>(*stride) + *compIdx) * 2ULL;
    const auto slot = mem.Read<uint16_t>(*slotTable + slotOff);
    if (!slot.has_value() || *slot == 0xFFFFU) return std::nullopt;

    const uint64_t poolDescAddr = *poolArr + static_cast<uint64_t>(*compIdx) * 16ULL;
    const auto poolBase = mem.Read<uint64_t>(poolDescAddr);
    const auto elemSize = mem.Read<uint64_t>(poolDescAddr + 8ULL);
    if (!poolBase.has_value() || !elemSize.has_value()) return std::nullopt;
    if (!IsPlausibleUserPtr(*poolBase) || *elemSize == 0 || *elemSize > kMaxPoolElemSize) {
        return std::nullopt;
    }

    const uint64_t compPtr = *poolBase + static_cast<uint64_t>(*slot) * (*elemSize);
    return IsPlausibleUserPtr(compPtr) ? std::optional<uint64_t>(compPtr) : std::nullopt;
}

std::optional<uint64_t> GameWorld::ResolvePedEcsComponent(
    const ProcessMemory& mem,
    uint32_t componentHandle,
    uint32_t compIdx) const noexcept {
    if (!offsets_.rvaPedEcsStride.has_value() ||
        !offsets_.rvaPedEcsSlotTable.has_value() ||
        !offsets_.rvaPedEcsPoolArr.has_value()) {
        return std::nullopt;
    }
    // 0x144DA6540 / 0x144E63D10 / 0x144D9F7C0: strictly PED entityTypeIdx == 3 ((handle & 0x3E0000) == 0x60000).
    if ((componentHandle & 0x3E0000U) != 0x60000U) return std::nullopt;

    const auto stride = mem.Read<uint32_t>(mem.ImageBase() + *offsets_.rvaPedEcsStride);
    const auto slotTable = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaPedEcsSlotTable);
    const auto poolArr = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaPedEcsPoolArr);
    if (!stride || !slotTable || !poolArr) return std::nullopt;
    if (*stride == 0 || *stride > kMaxEcsStride || compIdx >= *stride) return std::nullopt;
    if (!IsPlausibleUserPtr(*slotTable) || !IsPlausibleUserPtr(*poolArr)) return std::nullopt;

    const uint64_t entityIdx = static_cast<uint64_t>(componentHandle & 0x1FFFFU);
    const uint64_t slotOff = (entityIdx * static_cast<uint64_t>(*stride) + compIdx) * 2ULL;
    const auto slot = mem.Read<uint16_t>(*slotTable + slotOff);
    if (!slot.has_value() || *slot == 0xFFFFU) return std::nullopt;

    const uint64_t poolDescAddr = *poolArr + static_cast<uint64_t>(compIdx) * 16ULL;
    const auto poolBase = mem.Read<uint64_t>(poolDescAddr);
    const auto elemSize = mem.Read<uint64_t>(poolDescAddr + 8ULL);
    if (!poolBase.has_value() || !elemSize.has_value()) return std::nullopt;
    if (!IsPlausibleUserPtr(*poolBase) || *elemSize == 0 || *elemSize > kMaxPoolElemSize) {
        return std::nullopt;
    }

    const uint64_t compPtr = *poolBase + static_cast<uint64_t>(*slot) * (*elemSize);
    return IsPlausibleUserPtr(compPtr) ? std::optional<uint64_t>(compPtr) : std::nullopt;
}

std::optional<uint64_t> GameWorld::GetMultiCollisionComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxMultiColOff);
}

std::optional<uint64_t> GameWorld::GetDamageComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxDamageOff);
}

std::optional<uint64_t> GameWorld::GetProofsComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxProofsOff);
}

std::optional<uint64_t> GameWorld::GetScriptFlagsComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxScriptFlagsOff);
}

std::optional<uint64_t> GameWorld::GetPhysicsObjectComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxPhysObjOff);
}

std::optional<uint64_t> GameWorld::GetPhysicsComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolveEntityComponent(mem, ped.componentHandle, offsets_.ecsCompIdxPhysicsOff);
}

std::optional<uint64_t> GameWorld::GetPedConfigFlagsComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolvePedEcsComponent(mem, ped.componentHandle, offsets_.pedEcsCompIdxConfigFlags);
}

std::optional<uint64_t> GameWorld::GetPlayerInfoComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolvePedEcsComponent(mem, ped.componentHandle, offsets_.pedEcsCompIdxPlayerInfo);
}

std::optional<uint64_t> GameWorld::GetPedCollisionComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolvePedEcsComponent(mem, ped.componentHandle, offsets_.pedEcsCompIdxCollision);
}

std::optional<uint64_t> GameWorld::GetPedMotionComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolvePedEcsComponent(mem, ped.componentHandle, offsets_.pedEcsCompIdxMotion);
}

std::optional<uint64_t> GameWorld::GetPedRagdollComponent(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    return ResolvePedEcsComponent(mem, ped.componentHandle, offsets_.pedEcsCompIdxRagdoll);
}

std::optional<uint64_t> GameWorld::FindGravityExtension(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;

    // Exact match to 0x140D0F1F4 -> 0x1450705C0 -> 0x1450705D0.
    const auto extContainer = mem.Read<uint64_t>(ped.pedPtr + offsets_.entityExtensionsPtrOff);
    if (!extContainer.has_value() || !IsPlausibleUserPtr(*extContainer)) return std::nullopt;

    const uint64_t listAddr = *extContainer + offsets_.extListContainerOff;
    const auto maskWord = mem.Read<uint64_t>(listAddr + offsets_.extListMaskOff);
    if (!maskWord.has_value()) return std::nullopt;

    const uint32_t bit = 1U << offsets_.extGravityId;
    if ((static_cast<uint32_t>(*maskWord >> 31) & bit) == 0U) return std::nullopt;

    const auto count = mem.Read<uint32_t>(listAddr + offsets_.extListCountOff);
    const auto arrPtr = mem.Read<uint64_t>(listAddr + offsets_.extListArrayOff);
    if (!count.has_value() || !arrPtr.has_value()) return std::nullopt;
    if (*count == 0U || *count > kMaxExtensions || !IsPlausibleUserPtr(*arrPtr)) return std::nullopt;

    for (uint32_t i = 0; i < *count; ++i) {
        const auto extPtr = mem.Read<uint64_t>(*arrPtr + static_cast<uint64_t>(i) * 8ULL);
        if (!extPtr.has_value() || !IsPlausibleUserPtr(*extPtr)) continue;
        const auto extId = mem.Read<uint32_t>(*extPtr + offsets_.extEntryIdOff);
        if (extId.has_value() && *extId == offsets_.extGravityId) {
            return extPtr;
        }
    }
    return std::nullopt;
}

std::optional<Vec3> GameWorld::ReadPedPosition(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    const auto packed = mem.Read<PackedWorldPos>(ped.pedPtr + offsets_.entityPackedPosOff);
    if (!packed.has_value()) return std::nullopt;

    const Vec3 world = UnpackWorldPos(*packed, offsets_.worldCellSizeXY);
    return IsPlausibleWorldPos(world) ? std::optional<Vec3>(world) : std::nullopt;
}

bool GameWorld::WritePedPosition(
    const ProcessMemory& mem,
    const PedHandleInfo& ped,
    const Vec3& worldPos) const noexcept {
    if (!ped.valid || !IsPlausibleWorldPos(worldPos)) return false;
    const PackedWorldPos packed = PackWorldPos(worldPos, offsets_.worldCellSizeXY);
    if (!mem.Write(ped.pedPtr + offsets_.entityPackedPosOff, packed)) return false;

    const BasisVectors pedBasis = ReadPedBasis(mem, ped).value_or(BasisVectors{});

    const auto syncPhInstAndCollider = [&](uint64_t phInst) {
        if (!IsPlausibleUserPtr(phInst)) return;
        if (offsets_.phInstPackedPosOff.has_value()) {
            (void)mem.Write(phInst + *offsets_.phInstPackedPosOff, packed);
        }
        if (offsets_.phInstWorldPosOff.has_value()) {
            (void)mem.Write(phInst + *offsets_.phInstWorldPosOff, worldPos);
        }
        if (const auto collider = mem.Read<uint64_t>(phInst + offsets_.phInstColliderPtrOff)) {
            if (IsPlausibleUserPtr(*collider)) {
                // Sync BOTH live collider COM position (+0xC0, 0x1403B37EB) and previous-frame
                // world position (+0x210, 0x1413CF611) so physics never yanks the ped back.
                const Vec3 localCom =
                    mem.Read<Vec3>(*collider + offsets_.phColliderLocalComOff).value_or(Vec3{});
                const Vec3 comWorldPos = ComputeColliderWorldPos(worldPos, pedBasis, localCom);
                const PackedWorldPos comPacked = PackWorldPos(comWorldPos, offsets_.worldCellSizeXY);
                (void)mem.Write(*collider + offsets_.phColliderMatrixPosOff, comPacked);
                (void)mem.Write(*collider + offsets_.phColliderWorldPosOff, worldPos);
            }
        }
    };

    uint64_t primaryPhInst = 0;
    if (const auto phInst = mem.Read<uint64_t>(ped.pedPtr + offsets_.entityPhInstOff)) {
        if (IsPlausibleUserPtr(*phInst)) {
            primaryPhInst = *phInst;
            syncPhInstAndCollider(primaryPhInst);
        }
    }

    if (const auto pedCol = GetPedCollisionComponent(mem, ped)) {
        if (const auto capsulePhInst =
                mem.Read<uint64_t>(*pedCol + offsets_.pedCollisionCompCapsulePhInstOff)) {
            if (IsPlausibleUserPtr(*capsulePhInst) && *capsulePhInst != primaryPhInst) {
                syncPhInstAndCollider(*capsulePhInst);
            }
        }
    }

    return true;
}

std::optional<BasisVectors> GameWorld::ReadPedBasis(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return std::nullopt;
    struct alignas(16) Vec4 { float x, y, z, w; };
    const auto r = mem.Read<Vec4>(ped.pedPtr + offsets_.entityRightVecOff);
    const auto f = mem.Read<Vec4>(ped.pedPtr + offsets_.entityForwardVecOff);
    const auto u = mem.Read<Vec4>(ped.pedPtr + offsets_.entityUpVecOff);
    if (!r || !f || !u) return std::nullopt;

    BasisVectors basis{
        {r->x, r->y, r->z},
        {f->x, f->y, f->z},
        {u->x, u->y, u->z}
    };
    return IsPlausibleBasis(basis) ? std::optional<BasisVectors>(basis) : std::nullopt;
}

std::optional<BasisVectors> GameWorld::ReadGameplayCameraBasis(const ProcessMemory& mem) const noexcept {
    if (!offsets_.rvaGameplayCamDirector.has_value()) return std::nullopt;

    const auto camDir = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaGameplayCamDirector);
    if (!camDir.has_value() || !IsPlausibleUserPtr(*camDir)) return std::nullopt;

    const auto activeCam = mem.Read<uint64_t>(*camDir + offsets_.camDirActiveCamOff);
    if (!activeCam.has_value() || !IsPlausibleUserPtr(*activeCam)) return std::nullopt;

    const auto frameFlag = mem.Read<uint8_t>(*activeCam + offsets_.camUseAltFrameFlagOff);
    if (!frameFlag.has_value()) return std::nullopt;

    const uint32_t frameOff =
        ((*frameFlag & offsets_.camUseAltFrameBit) != 0) ? offsets_.camAltFrameOff : offsets_.camPrimaryFrameOff;

    struct alignas(16) Vec4 { float x, y, z, w; };
    const auto r = mem.Read<Vec4>(*activeCam + frameOff + 0x00ULL);
    const auto f = mem.Read<Vec4>(*activeCam + frameOff + 0x10ULL);
    const auto u = mem.Read<Vec4>(*activeCam + frameOff + 0x20ULL);
    if (!r || !f || !u) return std::nullopt;

    BasisVectors basis{
        {r->x, r->y, r->z},
        {f->x, f->y, f->z},
        {u->x, u->y, u->z}
    };
    return IsPlausibleBasis(basis) ? std::optional<BasisVectors>(basis) : std::nullopt;
}

std::optional<float> GameWorld::ReadCurrentCameraFov(const ProcessMemory& mem) const noexcept {
    if (!offsets_.rvaGameplayCamDirector.has_value()) return std::nullopt;

    const auto camDir = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaGameplayCamDirector);
    if (!camDir.has_value() || !IsPlausibleUserPtr(*camDir)) return std::nullopt;

    const auto activeCam = mem.Read<uint64_t>(*camDir + offsets_.camDirActiveCamOff);
    if (!activeCam.has_value() || !IsPlausibleUserPtr(*activeCam)) return std::nullopt;

    const auto frameFlag = mem.Read<uint8_t>(*activeCam + offsets_.camUseAltFrameFlagOff);
    const uint32_t frameOff =
        (frameFlag.has_value() && ((*frameFlag & offsets_.camUseAltFrameBit) != 0))
            ? offsets_.camAltFrameOff
            : offsets_.camPrimaryFrameOff;

    const auto fov = mem.Read<float>(*activeCam + frameOff + offsets_.camFrameFovOff);
    if (!fov.has_value() || !std::isfinite(*fov) || *fov < 1.0f || *fov > 170.0f) {
        return std::nullopt;
    }
    return fov;
}

bool GameWorld::ApplyFovOverride(
    const ProcessMemory& mem,
    float fovDegrees,
    std::array<uint8_t, 10>& savedOrigBytes,
    bool& hasSavedOrig) const noexcept {
    if (!mem.IsAttached() || !offsets_.rvaFocalLengthToFov.has_value()) return false;

    const uint64_t fnAddr = mem.ImageBase() + *offsets_.rvaFocalLengthToFov;
    std::array<uint8_t, 10> curBytes{};
    if (!mem.ReadRaw(fnAddr, curBytes.data(), curBytes.size())) return false;

    const bool matchesOrig = (curBytes == offsets_.focalLengthToFovOrigPrologue);
    const bool matchesPatched =
        (curBytes[0] == 0xB8 && curBytes[5] == 0x66 && curBytes[6] == 0x0F &&
         curBytes[7] == 0x6E && curBytes[8] == 0xC0 && curBytes[9] == 0xC3);

    if (!matchesOrig && !matchesPatched) {
        // Refuse to patch unknown bytes if binary/build does not match expected prologue.
        return false;
    }

    if (!hasSavedOrig) {
        savedOrigBytes = offsets_.focalLengthToFovOrigPrologue;
        hasSavedOrig = true;
    }

    const std::array<uint8_t, 10> patch = BuildFovOverridePatchBytes(fovDegrees);
    if (curBytes == patch) return true;
    return mem.WriteProtectedCode(fnAddr, patch.data(), patch.size());
}

void GameWorld::RestoreFovOverride(
    const ProcessMemory& mem,
    const std::array<uint8_t, 10>& savedOrigBytes,
    bool hasSavedOrig) const noexcept {
    if (!hasSavedOrig || !mem.IsAttached() || !offsets_.rvaFocalLengthToFov.has_value()) return;
    const uint64_t fnAddr = mem.ImageBase() + *offsets_.rvaFocalLengthToFov;
    (void)mem.WriteProtectedCode(fnAddr, savedOrigBytes.data(), savedOrigBytes.size());
}

std::optional<MapWaypointInfo> GameWorld::ReadMapWaypoint(const ProcessMemory& mem) const noexcept {
    if (!mem.IsAttached() || !offsets_.rvaWaypointMgr.has_value()) return std::nullopt;

    // Verified against 0x140D8A760 (GetWaypointManager), 0x140D8A770 (IsWaypointActive),
    // 0x1422ADAB0 (GetWaypointCoords), and 0x1422E03C8 (SetWaypoint XY).
    const auto wpMgr = mem.Read<uint64_t>(mem.ImageBase() + *offsets_.rvaWaypointMgr);
    if (!wpMgr.has_value() || !IsPlausibleUserPtr(*wpMgr)) return std::nullopt;

    const auto wpBlip = mem.Read<uint64_t>(*wpMgr + offsets_.waypointSlotBlipPtrOff);
    const auto flag2E = mem.Read<uint8_t>(*wpMgr + offsets_.waypointSlotActiveFlagOff);
    if (!wpBlip.has_value() || !flag2E.has_value()) return std::nullopt;

    const bool active = (*wpBlip != 0ULL) || (*flag2E != 0U);
    if (!active) return std::nullopt;

    MapWaypointInfo info{};
    info.active = true;

    // 1. Primary path: CBlip -> +0xB0 CBlipCoordPosition -> +0x10 Vec3 (includes ground Z).
    if (IsPlausibleUserPtr(*wpBlip)) {
        if (const auto posObj = mem.Read<uint64_t>(*wpBlip + offsets_.blipPosObjPtrOff)) {
            if (IsPlausibleUserPtr(*posObj)) {
                const auto vtbl = mem.Read<uint64_t>(*posObj);
                const bool isCoordPos =
                    vtbl.has_value() && offsets_.rvaBlipCoordPosVtable.has_value() &&
                    (*vtbl == mem.ImageBase() + *offsets_.rvaBlipCoordPosVtable);
                if (isCoordPos) {
                    if (const auto vec = mem.Read<Vec3>(*posObj + offsets_.blipCoordPosVecOff)) {
                        const bool nonZero =
                            (std::fabs(vec->x) > 0.01f) || (std::fabs(vec->y) > 0.01f);
                        if (nonZero && IsPlausibleWorldPos(*vec)) {
                            info.position = *vec;
                            info.hasZ = (std::fabs(vec->z) > 0.05f);
                            return info;
                        }
                    }
                }
            }
        }
    }

    // 2. Fallback path: waypoint manager slot XY floats (+0x14, +0x18).
    const auto wx = mem.Read<float>(*wpMgr + offsets_.waypointSlotPosXOff);
    const auto wy = mem.Read<float>(*wpMgr + offsets_.waypointSlotPosYOff);
    if (wx.has_value() && wy.has_value()) {
        const Vec3 candidate{*wx, *wy, 0.0f};
        const bool nonZero = (std::fabs(*wx) > 0.01f) || (std::fabs(*wy) > 0.01f);
        if (nonZero && IsPlausibleWorldPos(candidate)) {
            info.position = candidate;
            info.hasZ = false;
            return info;
        }
    }

    return std::nullopt;
}

bool GameWorld::SaveAndDisableCollision(
    const ProcessMemory& mem,
    const PedHandleInfo& ped,
    PedCollisionSnapshot& outSaved) const noexcept {
    outSaved = {};
    if (!ped.valid) return false;
    outSaved.pedPtr = ped.pedPtr;
    return EnforceCollisionDisabled(mem, ped, &outSaved);
}

bool GameWorld::EnforceCollisionDisabled(
    const ProcessMemory& mem,
    const PedHandleInfo& ped,
    PedCollisionSnapshot* snapshotToRecord) const noexcept {
    if (!ped.valid) return false;
    bool appliedAny = false;

    const auto markGravityDirty = [&](uint64_t extPtr) {
        if (const auto dirty = mem.Read<uint8_t>(extPtr + offsets_.extEntryDirtyFlagsOff)) {
            if ((*dirty & offsets_.extEntryDirtyBit) == 0U) {
                if (const auto parent = mem.Read<uint64_t>(extPtr + offsets_.extEntryParentOff)) {
                    if (IsPlausibleUserPtr(*parent)) {
                        if (const auto pDirty = mem.Read<uint8_t>(*parent + offsets_.extEntryParentDirtyOff)) {
                            const uint8_t desired = static_cast<uint8_t>(*pDirty | offsets_.extEntryParentDirtyBit);
                            if (desired != *pDirty) {
                                (void)mem.Write(*parent + offsets_.extEntryParentDirtyOff, desired);
                            }
                        }
                    }
                }
                const uint8_t desired = static_cast<uint8_t>(*dirty | offsets_.extEntryDirtyBit);
                (void)mem.Write(extPtr + offsets_.extEntryDirtyFlagsOff, desired);
            }
        }
    };

    const auto disablePhInst = [&](uint64_t phInst) {
        if (!IsPlausibleUserPtr(phInst)) return;
        const auto f18 = mem.Read<uint8_t>(phInst + offsets_.phInstCollisionFlagsOff);
        const auto f19 = mem.Read<uint8_t>(phInst + offsets_.phInstDisableByteOff);
        const auto typeFlags = mem.Read<uint64_t>(phInst + offsets_.phInstTypeFlagsOff);
        const auto includeFlags = mem.Read<uint64_t>(phInst + offsets_.phInstCollisionMaskOff);
        if (!f18 || !f19 || !typeFlags || !includeFlags) return;

        if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
            snapshotToRecord->savedPhInsts.size() < kMaxSavedPhInsts) {
            bool alreadySaved = false;
            for (const auto& entry : snapshotToRecord->savedPhInsts) {
                if (entry.phInstPtr == phInst) {
                    alreadySaved = true;
                    break;
                }
            }
            if (!alreadySaved) {
                snapshotToRecord->savedPhInsts.push_back(SavedPhInstCollision{
                    phInst, *f18, *f19, *typeFlags, *includeFlags
                });
            }
        }

        const uint8_t bit18 = offsets_.phInstDisableCollisionBit;
        const uint8_t desired18 = offsets_.phInstDisableCollisionClearBit
            ? static_cast<uint8_t>(*f18 & ~bit18)
            : static_cast<uint8_t>(*f18 | bit18);
        if (desired18 != *f18) {
            (void)mem.Write(phInst + offsets_.phInstCollisionFlagsOff, desired18);
        }

        const uint8_t desired19 = static_cast<uint8_t>(*f19 | offsets_.phInstDisableByteBit);
        if (desired19 != *f19) {
            (void)mem.Write(phInst + offsets_.phInstDisableByteOff, desired19);
        }

        constexpr uint64_t kZeroMask = 0ULL;
        if (*typeFlags != 0ULL) {
            (void)mem.Write(phInst + offsets_.phInstTypeFlagsOff, kZeroMask);
        }
        if (*includeFlags != 0ULL) {
            (void)mem.Write(phInst + offsets_.phInstCollisionMaskOff, kZeroMask);
        }
        appliedAny = true;
    };

    // 1. CEntity+0x31 = (cur & ~0x06) | 0x04 -> COMPLETE collision disable (0x140604C04..C2A, 0x140C532A5/47A).
    //    Clearing both bits (0x00) leaves 0x230000 static map collision active in CPed::UpdateCollisionIncludeFlags!
    if (const auto colState = mem.Read<uint8_t>(ped.pedPtr + offsets_.entityCollisionStateOff)) {
        if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
            !snapshotToRecord->hasEntityColState) {
            snapshotToRecord->origEntityColState = *colState;
            snapshotToRecord->hasEntityColState = true;
        }
        const uint8_t desired = static_cast<uint8_t>(
            (*colState & ~offsets_.entityCollisionStateMask) | offsets_.entityCollisionStateCompleteBit);
        if (desired != *colState) {
            (void)mem.Write(ped.pedPtr + offsets_.entityCollisionStateOff, desired);
        }
        appliedAny = true;
    }

    // 2. CEntity+0xB9 bit 0x40 = script collision disable reason (0x140604D1E).
    if (const auto reason = mem.Read<uint8_t>(ped.pedPtr + offsets_.entityCollisionReasonOff)) {
        if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
            !snapshotToRecord->hasEntityColReason) {
            snapshotToRecord->origEntityColReason = *reason;
            snapshotToRecord->hasEntityColReason = true;
        }
        const uint8_t desired = static_cast<uint8_t>(*reason | offsets_.entityCollisionReasonScriptBit);
        if (desired != *reason) {
            (void)mem.Write(ped.pedPtr + offsets_.entityCollisionReasonOff, desired);
        }
    }

    // 3. Primary entity phInst ([ped+0x38]).
    if (const auto phInst = mem.Read<uint64_t>(ped.pedPtr + offsets_.entityPhInstOff)) {
        disablePhInst(*phInst);
    }

    // 4. CPed collision ECS comp (0x32): +0x234 bits 21|22, +0x238 bit 9, and capsule phInst ([+0x860]).
    if (const auto pedCol = GetPedCollisionComponent(mem, ped)) {
        if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
            snapshotToRecord->pedCollisionCompPtr == 0) {
            snapshotToRecord->pedCollisionCompPtr = *pedCol;
        }
        if (const auto f234 = mem.Read<uint32_t>(*pedCol + offsets_.pedCollisionCompFlagsOff)) {
            if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                !snapshotToRecord->hasPedColFlags234) {
                snapshotToRecord->pedCollisionCompPtr = *pedCol;
                snapshotToRecord->origPedColFlags234 = *f234;
                snapshotToRecord->hasPedColFlags234 = true;
            }
            const uint32_t bits =
                offsets_.pedCollisionCompDisableBit | offsets_.pedCollisionCompDisableCompleteBit;
            const uint32_t desired = *f234 | bits;
            if (desired != *f234) {
                (void)mem.Write(*pedCol + offsets_.pedCollisionCompFlagsOff, desired);
            }
            appliedAny = true;
        }
        if (const auto f238 = mem.Read<uint32_t>(*pedCol + offsets_.pedCollisionCompFlag238Off)) {
            if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                !snapshotToRecord->hasPedColFlags238) {
                snapshotToRecord->pedCollisionCompPtr = *pedCol;
                snapshotToRecord->origPedColFlags238 = *f238;
                snapshotToRecord->hasPedColFlags238 = true;
            }
            const uint32_t desired = *f238 | offsets_.pedCollisionCompNoColBit238;
            if (desired != *f238) {
                (void)mem.Write(*pedCol + offsets_.pedCollisionCompFlag238Off, desired);
            }
            appliedAny = true;
        }
        if (const auto capsulePhInst =
                mem.Read<uint64_t>(*pedCol + offsets_.pedCollisionCompCapsulePhInstOff)) {
            disablePhInst(*capsulePhInst);
        }
    }

    // 5. CPed ragdoll ECS comp (0x38): ragdoll phInst ([+0x28], verified 0x140C532B8).
    if (const auto ragdollComp = GetPedRagdollComponent(mem, ped)) {
        if (const auto ragdollPhInst =
                mem.Read<uint64_t>(*ragdollComp + offsets_.pedRagdollCompPhInstOff)) {
            disablePhInst(*ragdollPhInst);
        }
    }

    // 6. Multi-phInst collision ECS comp (0x45, verified 0x140C53343..BF & 0x145310DA0).
    if (const auto multiCol = GetMultiCollisionComponent(mem, ped)) {
        const auto enabled = mem.Read<uint8_t>(*multiCol + offsets_.multiColCompEnabledOff);
        const auto count = mem.Read<uint32_t>(*multiCol + offsets_.multiColCompCountOff);
        const auto arrPtr = mem.Read<uint64_t>(*multiCol + offsets_.multiColCompArrayOff);
        if (enabled && *enabled == 1U && count && *count > 0U && *count <= kMaxMultiColEntries &&
            arrPtr && IsPlausibleUserPtr(*arrPtr)) {
            for (uint32_t i = 0; i < *count; ++i) {
                const auto entryPtr = mem.Read<uint64_t>(*arrPtr + static_cast<uint64_t>(i) * 8ULL);
                if (!entryPtr.has_value() || !IsPlausibleUserPtr(*entryPtr)) continue;

                if (const auto entryMask =
                        mem.Read<uint64_t>(*entryPtr + offsets_.multiColEntryIncludeMaskOff)) {
                    if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                        snapshotToRecord->savedMultiColEntries.size() < kMaxMultiColEntries) {
                        bool alreadySaved = false;
                        for (const auto& savedEntry : snapshotToRecord->savedMultiColEntries) {
                            if (savedEntry.entryPtr == *entryPtr) {
                                alreadySaved = true;
                                break;
                            }
                        }
                        if (!alreadySaved) {
                            snapshotToRecord->savedMultiColEntries.push_back(
                                SavedMultiColEntry{*entryPtr, *entryMask});
                        }
                    }
                    if (*entryMask != 0ULL) {
                        constexpr uint64_t kZeroMask = 0ULL;
                        (void)mem.Write(*entryPtr + offsets_.multiColEntryIncludeMaskOff, kZeroMask);
                    }
                }
                if (const auto subPhInst =
                        mem.Read<uint64_t>(*entryPtr + offsets_.multiColEntryPhInstOff)) {
                    disablePhInst(*subPhInst);
                }
            }
        }
    }

    // 7. Native FREEZE_ENTITY_POSITION flags (0x144BC6DC0 -> 0x144BEF3C5 -> 0x140AE2200)
    //    and SET_ENTITY_HAS_GRAVITY(false) (0x140D0F070 -> 0x141A0F6EF / 0x144F426E0).
    if (const auto pedCfg = GetPedConfigFlagsComponent(mem, ped)) {
        if (const auto flags = mem.Read<uint64_t>(*pedCfg + offsets_.pedConfigFlagsOff)) {
            if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                !snapshotToRecord->hasPedConfigFlags) {
                snapshotToRecord->pedConfigCompPtr = *pedCfg;
                snapshotToRecord->origPedConfigFlags = *flags;
                snapshotToRecord->hasPedConfigFlags = true;
            }
            const uint64_t desired = *flags | offsets_.pedConfigFrozenBit;
            if (desired != *flags) {
                (void)mem.Write(*pedCfg + offsets_.pedConfigFlagsOff, desired);
            }
            appliedAny = true;
        }
    }

    if (const auto scriptFlags = GetScriptFlagsComponent(mem, ped)) {
        if (const auto word = mem.Read<uint32_t>(*scriptFlags + offsets_.scriptFlagsWordOff)) {
            if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                !snapshotToRecord->hasScriptFlags) {
                snapshotToRecord->scriptFlagsCompPtr = *scriptFlags;
                snapshotToRecord->origScriptFlags = *word;
                snapshotToRecord->hasScriptFlags = true;
            }
            // Bit 5 (0x20) = frozen (1), bit 10 (0x400) = hasGravity (0).
            const uint32_t desired =
                (*word | offsets_.scriptFlagsFrozenBit) & ~offsets_.scriptFlagsHasGravityBit;
            if (desired != *word) {
                (void)mem.Write(*scriptFlags + offsets_.scriptFlagsWordOff, desired);
            }
            appliedAny = true;
        }
    }

    if (const auto gravExt = FindGravityExtension(mem, ped)) {
        if (const auto gravByte = mem.Read<uint8_t>(*gravExt + offsets_.extGravityQuantizedByteOff)) {
            if (snapshotToRecord != nullptr && snapshotToRecord->pedPtr == ped.pedPtr &&
                !snapshotToRecord->hasGravityExt) {
                snapshotToRecord->gravityExtPtr = *gravExt;
                snapshotToRecord->origGravityByte = *gravByte;
                snapshotToRecord->hasGravityExt = true;
            }
            if (*gravByte != 0U) {
                constexpr uint8_t kZeroGravity = 0U;
                if (mem.Write(*gravExt + offsets_.extGravityQuantizedByteOff, kZeroGravity)) {
                    markGravityDirty(*gravExt);
                }
            }
            appliedAny = true;
        }
    }

    return appliedAny;
}

void GameWorld::RestoreCollision(
    const ProcessMemory& mem,
    const PedHandleInfo& ped,
    const PedCollisionSnapshot& saved) const noexcept {
    if (!ped.valid || saved.pedPtr != ped.pedPtr) return;

    // 1. Restore CEntity+0x31 and CEntity+0xB9.
    if (saved.hasEntityColState) {
        if (const auto cur = mem.Read<uint8_t>(ped.pedPtr + offsets_.entityCollisionStateOff)) {
            const uint8_t mask = offsets_.entityCollisionStateMask;
            const uint8_t restored = static_cast<uint8_t>(
                (*cur & ~mask) | (saved.origEntityColState & mask));
            (void)mem.Write(ped.pedPtr + offsets_.entityCollisionStateOff, restored);
        }
    }
    if (saved.hasEntityColReason) {
        if (const auto cur = mem.Read<uint8_t>(ped.pedPtr + offsets_.entityCollisionReasonOff)) {
            const uint8_t mask = offsets_.entityCollisionReasonScriptBit;
            const uint8_t restored = static_cast<uint8_t>(
                (*cur & ~mask) | (saved.origEntityColReason & mask));
            (void)mem.Write(ped.pedPtr + offsets_.entityCollisionReasonOff, restored);
        }
    }

    // 2. Restore all saved phInst instances (primary, capsule, ragdoll, and multi-col entries).
    for (const auto& s : saved.savedPhInsts) {
        if (!IsPlausibleUserPtr(s.phInstPtr)) continue;
        if (const auto cur18 = mem.Read<uint8_t>(s.phInstPtr + offsets_.phInstCollisionFlagsOff)) {
            const uint8_t mask = offsets_.phInstDisableCollisionBit;
            const uint8_t restored = static_cast<uint8_t>(
                (*cur18 & ~mask) | (s.origFlags18 & mask));
            (void)mem.Write(s.phInstPtr + offsets_.phInstCollisionFlagsOff, restored);
        }
        if (const auto cur19 = mem.Read<uint8_t>(s.phInstPtr + offsets_.phInstDisableByteOff)) {
            const uint8_t mask = offsets_.phInstDisableByteBit;
            const uint8_t restored = static_cast<uint8_t>(
                (*cur19 & ~mask) | (s.origFlags19 & mask));
            (void)mem.Write(s.phInstPtr + offsets_.phInstDisableByteOff, restored);
        }
        if (mem.Read<uint64_t>(s.phInstPtr + offsets_.phInstTypeFlagsOff).has_value()) {
            (void)mem.Write(s.phInstPtr + offsets_.phInstTypeFlagsOff, s.origTypeFlags);
        }
        if (mem.Read<uint64_t>(s.phInstPtr + offsets_.phInstCollisionMaskOff).has_value()) {
            (void)mem.Write(s.phInstPtr + offsets_.phInstCollisionMaskOff, s.origIncludeFlags);
        }
    }

    // 3. Restore multi-phInst collision entry include masks (comp45).
    for (const auto& entry : saved.savedMultiColEntries) {
        if (!IsPlausibleUserPtr(entry.entryPtr)) continue;
        if (mem.Read<uint64_t>(entry.entryPtr + offsets_.multiColEntryIncludeMaskOff).has_value()) {
            (void)mem.Write(entry.entryPtr + offsets_.multiColEntryIncludeMaskOff, entry.origIncludeMask);
        }
    }

    // 4. Restore CPed collision ECS comp (0x32) flags (+0x234 & +0x238).
    if (saved.hasPedColFlags234 || saved.hasPedColFlags238) {
        if (const auto pedCol = GetPedCollisionComponent(mem, ped)) {
            if (*pedCol == saved.pedCollisionCompPtr) {
                if (saved.hasPedColFlags234) {
                    if (const auto cur = mem.Read<uint32_t>(*pedCol + offsets_.pedCollisionCompFlagsOff)) {
                        const uint32_t mask =
                            offsets_.pedCollisionCompDisableBit | offsets_.pedCollisionCompDisableCompleteBit;
                        const uint32_t restored = (*cur & ~mask) | (saved.origPedColFlags234 & mask);
                        (void)mem.Write(*pedCol + offsets_.pedCollisionCompFlagsOff, restored);
                    }
                }
                if (saved.hasPedColFlags238) {
                    if (const auto cur = mem.Read<uint32_t>(*pedCol + offsets_.pedCollisionCompFlag238Off)) {
                        const uint32_t mask = offsets_.pedCollisionCompNoColBit238;
                        const uint32_t restored = (*cur & ~mask) | (saved.origPedColFlags238 & mask);
                        (void)mem.Write(*pedCol + offsets_.pedCollisionCompFlag238Off, restored);
                    }
                }
            }
        }
    }

    // 5. Restore native freeze & gravity flags (pedComp25+0xE40, comp5A+0x180, gravity extension).
    if (saved.hasPedConfigFlags) {
        if (const auto pedCfg = GetPedConfigFlagsComponent(mem, ped)) {
            if (*pedCfg == saved.pedConfigCompPtr) {
                if (const auto cur = mem.Read<uint64_t>(*pedCfg + offsets_.pedConfigFlagsOff)) {
                    const uint64_t mask = offsets_.pedConfigFrozenBit;
                    const uint64_t restored = (*cur & ~mask) | (saved.origPedConfigFlags & mask);
                    (void)mem.Write(*pedCfg + offsets_.pedConfigFlagsOff, restored);
                }
            }
        }
    }

    if (saved.hasScriptFlags) {
        if (const auto scriptFlags = GetScriptFlagsComponent(mem, ped)) {
            if (*scriptFlags == saved.scriptFlagsCompPtr) {
                if (const auto cur = mem.Read<uint32_t>(*scriptFlags + offsets_.scriptFlagsWordOff)) {
                    const uint32_t mask = offsets_.scriptFlagsFrozenBit | offsets_.scriptFlagsHasGravityBit;
                    const uint32_t restored = (*cur & ~mask) | (saved.origScriptFlags & mask);
                    (void)mem.Write(*scriptFlags + offsets_.scriptFlagsWordOff, restored);
                }
            }
        }
    }

    if (saved.hasGravityExt) {
        if (const auto gravExt = FindGravityExtension(mem, ped)) {
            if (*gravExt == saved.gravityExtPtr) {
                if (mem.Write(*gravExt + offsets_.extGravityQuantizedByteOff, saved.origGravityByte)) {
                    if (const auto dirty = mem.Read<uint8_t>(*gravExt + offsets_.extEntryDirtyFlagsOff)) {
                        if ((*dirty & offsets_.extEntryDirtyBit) == 0U) {
                            if (const auto parent = mem.Read<uint64_t>(*gravExt + offsets_.extEntryParentOff)) {
                                if (IsPlausibleUserPtr(*parent)) {
                                    if (const auto pDirty =
                                            mem.Read<uint8_t>(*parent + offsets_.extEntryParentDirtyOff)) {
                                        const uint8_t desired =
                                            static_cast<uint8_t>(*pDirty | offsets_.extEntryParentDirtyBit);
                                        if (desired != *pDirty) {
                                            (void)mem.Write(*parent + offsets_.extEntryParentDirtyOff, desired);
                                        }
                                    }
                                }
                            }
                            const uint8_t desired = static_cast<uint8_t>(*dirty | offsets_.extEntryDirtyBit);
                            (void)mem.Write(*gravExt + offsets_.extEntryDirtyFlagsOff, desired);
                        }
                    }
                }
            }
        }
    }
}

bool GameWorld::ZeroPedVelocity(
    const ProcessMemory& mem,
    const PedHandleInfo& ped) const noexcept {
    if (!ped.valid) return false;
    bool ok = false;
    struct alignas(16) ZeroVec4 { float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f; };
    struct alignas(16) ZeroVec8 { float v[8] = {}; };
    const ZeroVec4 zero{};
    const ZeroVec8 zero32{};

    if (const auto physComp = GetPhysicsComponent(mem, ped)) {
        ok |= mem.Write(*physComp + offsets_.physCompVelocityOff, zero);
    }
    if (const auto physObjComp = GetPhysicsObjectComponent(mem, ped)) {
        ok |= mem.Write(*physObjComp + offsets_.physObjCompVelocityOff, zero);
    }
    if (const auto motionComp = GetPedMotionComponent(mem, ped)) {
        ok |= mem.Write(*motionComp + offsets_.pedMotionCompVelOff, zero);
    }

    const auto zeroColliderVel = [&](uint64_t phInst) {
        if (!IsPlausibleUserPtr(phInst)) return;
        if (const auto collider = mem.Read<uint64_t>(phInst + offsets_.phInstColliderPtrOff)) {
            if (IsPlausibleUserPtr(*collider)) {
                ok |= mem.Write(*collider + offsets_.phColliderLinVelOff, zero);
                ok |= mem.Write(*collider + offsets_.phColliderAngVelOff, zero);
            }
        }
    };

    uint64_t primaryPhInst = 0;
    if (const auto phInst = mem.Read<uint64_t>(ped.pedPtr + offsets_.entityPhInstOff)) {
        if (IsPlausibleUserPtr(*phInst)) {
            primaryPhInst = *phInst;
            zeroColliderVel(primaryPhInst);
        }
    }

    if (const auto pedCol = GetPedCollisionComponent(mem, ped)) {
        // Zero 32-byte accumulated fall/ground velocity block (verified 0x140DD27A4).
        ok |= mem.Write(*pedCol + offsets_.pedCollisionCompAccumVelOff, zero32);
        if (const auto capsulePhInst =
                mem.Read<uint64_t>(*pedCol + offsets_.pedCollisionCompCapsulePhInstOff)) {
            if (IsPlausibleUserPtr(*capsulePhInst) && *capsulePhInst != primaryPhInst) {
                zeroColliderVel(*capsulePhInst);
            }
        }
    }
    return ok;
}

} // namespace gta6
