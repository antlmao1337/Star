#include "ModFeatures.hpp"

#include <cmath>
#include <cstdio>

namespace gta6 {

void ModFeatures::SetStatusBanner(const std::string& message, bool succeeded) {
    lastActionStatus_ = message;
    lastActionSucceeded_ = succeeded;
    lastActionTimerSeconds_ = kActionBannerSeconds;
}

void ModFeatures::OnProcessLost() {
    savedInvincibility_.clear();
    savedCollision_ = {};
    hasNoClipPos_ = false;
    wasWithPartner_ = false;
    noClipEnabled_ = false;
    noClipLandingGraceSeconds_ = 0.0f;
    fovEnabled_ = false;
    hasSavedFovOrigBytes_ = false;
    lastTeleportOrigin_ = std::nullopt;
    lastActionStatus_.clear();
    lastActionTimerSeconds_ = 0.0f;
    telemetry_.attached = false;
    telemetry_.pid = 0;
    telemetry_.activeCharacter = "None";
    telemetry_.jasonProtected = false;
    telemetry_.luciaProtected = false;
    telemetry_.noClipEnabled = false;
    telemetry_.noClipCollisionDisabled = false;
    telemetry_.noClipSpeedMps = noClipSpeedMps_;
    telemetry_.partnerAutoTp = partnerAutoTp_;
    telemetry_.partnerLockedForLanding = false;
    telemetry_.fovEnabled = false;
    telemetry_.liveFovDegrees = std::nullopt;
    telemetry_.mapWaypointActive = false;
    telemetry_.mapWaypointPos = std::nullopt;
    telemetry_.canUndoTeleport = false;
    telemetry_.lastActionStatus.clear();
    telemetry_.currentPos = std::nullopt;
}

void ModFeatures::SetNoClipSpeedMps(float speedMps) noexcept {
    if (!std::isfinite(speedMps)) speedMps = 18.0f;
    if (speedMps < kMinNoClipSpeedMps) speedMps = kMinNoClipSpeedMps;
    if (speedMps > kMaxNoClipSpeedMps) speedMps = kMaxNoClipSpeedMps;
    noClipSpeedMps_ = speedMps;
}

void ModFeatures::AdjustNoClipSpeed(float deltaMps) noexcept {
    SetNoClipSpeedMps(noClipSpeedMps_ + deltaMps);
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "NoClip speed: %.0f m/s", noClipSpeedMps_);
    SetStatusBanner(buf, true);
}

bool ModFeatures::HealCharactersNow(const ProcessMemory& mem) {
    if (!mem.IsAttached()) {
        SetStatusBanner("Heal: waiting for larp.exe", false);
        return false;
    }
    const CharacterSnapshot chars = world_.ReadCharacters(mem);
    bool healedAny = false;
    if (chars.jasonPed.valid) healedAny |= RefillPedHealthOnly(mem, chars.jasonPed);
    if (chars.luciaPed.valid) healedAny |= RefillPedHealthOnly(mem, chars.luciaPed);
    if (!healedAny && chars.localPed.valid) healedAny |= RefillPedHealthOnly(mem, chars.localPed);

    if (healedAny) {
        SetStatusBanner("Restored Lucia & Jason to full health", true);
    } else {
        SetStatusBanner("Heal failed: character peds not loaded", false);
    }
    return healedAny;
}

void ModFeatures::SetGodMode(bool enabled, const ProcessMemory& mem) {
    if (godModeEnabled_ == enabled) return;
    godModeEnabled_ = enabled;
    if (!godModeEnabled_ && !noClipEnabled_ && noClipLandingGraceSeconds_ <= 0.0f && mem.IsAttached()) {
        RestoreGodModeFlags(mem);
    }
}

void ModFeatures::SetNoClip(bool enabled, const ProcessMemory& mem) {
    if (noClipEnabled_ == enabled) return;
    if (!mem.IsAttached()) {
        noClipEnabled_ = false;
        return;
    }

    const CharacterSnapshot chars = world_.ReadCharacters(mem);
    if (enabled) {
        if (!chars.localPed.valid) {
            noClipEnabled_ = false;
            return;
        }
        EnterNoClip(mem, chars);
    } else {
        ExitNoClip(mem, chars, true);
    }
}

void ModFeatures::SetFovEnabled(bool enabled, const ProcessMemory& mem) {
    if (enabled) {
        if (!mem.IsAttached()) {
            fovEnabled_ = false;
            lastActionStatus_ = "FOV Changer: waiting for larp.exe";
            lastActionSucceeded_ = false;
            lastActionTimerSeconds_ = kActionBannerSeconds;
            return;
        }
        if (world_.ApplyFovOverride(mem, targetFovDegrees_, savedFovOrigBytes_, hasSavedFovOrigBytes_)) {
            fovEnabled_ = true;
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Ultra-Wide FOV locked at %.0f deg", targetFovDegrees_);
            lastActionStatus_ = buf;
            lastActionSucceeded_ = true;
            lastActionTimerSeconds_ = kActionBannerSeconds;
        } else {
            fovEnabled_ = false;
            lastActionStatus_ = "FOV patch failed (prologue mismatch or access denied)";
            lastActionSucceeded_ = false;
            lastActionTimerSeconds_ = kActionBannerSeconds;
        }
    } else {
        if (hasSavedFovOrigBytes_ && mem.IsAttached()) {
            world_.RestoreFovOverride(mem, savedFovOrigBytes_, hasSavedFovOrigBytes_);
        }
        fovEnabled_ = false;
        hasSavedFovOrigBytes_ = false;
        lastActionStatus_ = "Ultra-Wide FOV restored to default";
        lastActionSucceeded_ = true;
        lastActionTimerSeconds_ = kActionBannerSeconds;
    }
}

void ModFeatures::SetFovDegrees(float fovDegrees, const ProcessMemory& mem, bool enableIfOff) {
    targetFovDegrees_ = ClampFovDegrees(fovDegrees);
    if (!fovEnabled_) {
        if (enableIfOff) {
            SetFovEnabled(true, mem);
        }
        return;
    }
    if (mem.IsAttached()) {
        if (world_.ApplyFovOverride(mem, targetFovDegrees_, savedFovOrigBytes_, hasSavedFovOrigBytes_)) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "Ultra-Wide FOV set to %.0f deg", targetFovDegrees_);
            SetStatusBanner(buf, true);
        }
    }
}

void ModFeatures::AdjustFovDegrees(float deltaDegrees, const ProcessMemory& mem) {
    SetFovDegrees(targetFovDegrees_ + deltaDegrees, mem, true);
}

bool ModFeatures::TeleportToCoords(
    const ProcessMemory& mem,
    const Vec3& rawTarget,
    bool hasValidZ,
    const std::string& label,
    bool recordUndo) {
    if (!mem.IsAttached()) {
        SetStatusBanner("Teleport: waiting for larp.exe", false);
        return false;
    }

    const CharacterSnapshot chars = world_.ReadCharacters(mem);
    if (!chars.localPed.valid) {
        SetStatusBanner("Teleport: player ped not ready", false);
        return false;
    }

    const auto curPos = world_.ReadPedPosition(mem, chars.localPed);
    const BasisVectors basis =
        world_.ReadGameplayCameraBasis(mem)
            .value_or(world_.ReadPedBasis(mem, chars.localPed).value_or(BasisVectors{}));

    bool teleportPartner = false;
    const PedHandleInfo partner = chars.PartnerPed();
    if (partnerAutoTp_ && partner.valid && curPos.has_value()) {
        if (const auto partnerPos = world_.ReadPedPosition(mem, partner)) {
            if (Distance(*curPos, *partnerPos) <= kPartnerProximityMeters) {
                teleportPartner = true;
            }
        }
    }

    const Vec3 dest = ComputeMapTeleportTarget(rawTarget, hasValidZ);
    if (!IsPlausibleWorldPos(dest)) {
        SetStatusBanner("Teleport: destination coordinates out of bounds", false);
        return false;
    }

    if (recordUndo && curPos.has_value() && IsPlausibleWorldPos(*curPos)) {
        lastTeleportOrigin_ = *curPos;
    }

    (void)ApplyGodModeToPed(mem, chars.localPed);
    if (noClipLandingGraceSeconds_ < kMapTeleportGraceSeconds) {
        noClipLandingGraceSeconds_ = kMapTeleportGraceSeconds;
    }

    (void)world_.ZeroPedVelocity(mem, chars.localPed);
    if (!world_.WritePedPosition(mem, chars.localPed, dest)) {
        SetStatusBanner("Teleport: failed to write player coordinates", false);
        return false;
    }
    (void)world_.ZeroPedVelocity(mem, chars.localPed);

    if (noClipEnabled_) {
        noClipPos_ = dest;
        hasNoClipPos_ = true;
    }

    bool partnerMoved = false;
    if (teleportPartner) {
        (void)ApplyGodModeToPed(mem, partner);
        const Vec3 partnerDest = ComputePartnerLandingPos(dest, basis, 1.6f, 0.35f);
        if (world_.WritePedPosition(mem, partner, partnerDest)) {
            (void)world_.ZeroPedVelocity(mem, partner);
            partnerMoved = true;
            partnerTeleportedOnLastLand_ = true;
        }
    }

    char buf[160]{};
    if (!label.empty()) {
        std::snprintf(
            buf,
            sizeof(buf),
            "TP: %.32s (%.0f, %.0f, %.0f)%s",
            label.c_str(),
            dest.x,
            dest.y,
            dest.z,
            partnerMoved ? " + Partner" : "");
    } else {
        std::snprintf(
            buf,
            sizeof(buf),
            "Teleported to (%.0f, %.0f, %.0f)%s",
            dest.x,
            dest.y,
            dest.z,
            partnerMoved ? " + Partner" : "");
    }
    SetStatusBanner(buf, true);
    return true;
}

bool ModFeatures::TriggerMapTeleport(const ProcessMemory& mem) {
    if (!mem.IsAttached()) {
        SetStatusBanner("Map Teleport: waiting for larp.exe", false);
        return false;
    }
    const auto wp = world_.ReadMapWaypoint(mem);
    if (!wp.has_value() || !wp->active) {
        SetStatusBanner("Map Teleport: place a waypoint on the map first", false);
        return false;
    }
    return TeleportToCoords(mem, wp->position, wp->hasZ, "Waypoint", true);
}

bool ModFeatures::UndoLastTeleport(const ProcessMemory& mem) {
    if (!lastTeleportOrigin_.has_value()) {
        SetStatusBanner("Undo Teleport: no previous location saved yet", false);
        return false;
    }
    const Vec3 origin = *lastTeleportOrigin_;
    // Preserve swap-undo: save current spot before snapping back so you can toggle back and forth!
    return TeleportToCoords(mem, origin, true, "Undo", true);
}

bool ModFeatures::ApplyGodModeToPed(const ProcessMemory& mem, const PedHandleInfo& ped) {
    if (!ped.valid) return false;

    const OffsetsConfig& off = world_.Offsets();
    bool appliedAny = false;

    auto& saved = savedInvincibility_[ped.pedPtr];

    // 1. Pre-damage native Entity Proofs + !CanBeDamaged (comp4F: 0x1452F71A0).
    //    Blocks bullet, fire, collision/fall, melee, explosion, steam, water, drown & visible wound decals.
    if (const auto proofsComp = world_.GetProofsComponent(mem, ped)) {
        const auto curScript = mem.Read<uint32_t>(*proofsComp + off.proofsScriptFlagsOff);
        const auto curRuntime = mem.Read<uint32_t>(*proofsComp + off.proofsRuntimeFlagsOff);
        if (curScript && curRuntime) {
            if (!saved.hasProofs || saved.proofsCompPtr != *proofsComp) {
                saved.proofsCompPtr = *proofsComp;
                saved.origProofsScript = *curScript;
                saved.origProofsRuntime = *curRuntime;
                saved.hasProofs = true;
            }
            const uint32_t desiredScript = *curScript | off.proofsAllMask;
            if (desiredScript != *curScript) {
                (void)mem.Write(*proofsComp + off.proofsScriptFlagsOff, desiredScript);
            }
            const uint32_t desiredRuntime = *curRuntime | off.proofsRuntimeAllMask;
            if (desiredRuntime != *curRuntime) {
                (void)mem.Write(*proofsComp + off.proofsRuntimeFlagsOff, desiredRuntime);
            }
            appliedAny = true;
        }
    }

    // 2. Pre-damage native Player Invincibility (CPlayerInfo+0x1008 bit 0x02: 0x144DA6540).
    //    Short-circuits damage & visible character blood/bruise decals before health subtraction.
    if (const auto playerInfo = world_.GetPlayerInfoComponent(mem, ped)) {
        if (const auto curByte = mem.Read<uint8_t>(*playerInfo + off.playerInfoInvincibleOff)) {
            if (!saved.hasPlayerInfo || saved.playerInfoPtr != *playerInfo) {
                saved.playerInfoPtr = *playerInfo;
                saved.origPlayerInvincibleByte = *curByte;
                saved.hasPlayerInfo = true;
            }
            const uint8_t desired = static_cast<uint8_t>(*curByte | off.playerInfoInvincibleBit);
            if (desired != *curByte) {
                (void)mem.Write(*playerInfo + off.playerInfoInvincibleOff, desired);
            }
            appliedAny = true;
        }
    }

    // 3. Verified CHealth -> CHealthValueContainer obfuscated modifier entries & cached health refill.
    appliedAny |= RefillPedHealthOnly(mem, ped);
    return appliedAny;
}

bool ModFeatures::RefillPedHealthOnly(const ProcessMemory& mem, const PedHandleInfo& ped) {
    if (!ped.valid) return false;
    const OffsetsConfig& off = world_.Offsets();
    bool appliedAny = false;

    const auto dmgCompOpt = world_.GetDamageComponent(mem, ped);
    if (!dmgCompOpt.has_value()) return false;
    const uint64_t dmgComp = *dmgCompOpt;

    const auto healthObj = mem.Read<uint64_t>(dmgComp + off.dmgCompHealthObjOff);
    if (healthObj.has_value() && IsPlausibleUserPtr(*healthObj)) {
        const auto container = mem.Read<uint64_t>(*healthObj + off.healthObjContainerOff);
        if (container.has_value() && IsPlausibleUserPtr(*container)) {
            const auto cachedMaxOpt = mem.Read<float>(*container + off.healthContainerCachedMaxOff);
            const auto cachedCurOpt = mem.Read<float>(*container + off.healthContainerCachedCurOff);
            const bool hasValidCachedMax =
                cachedMaxOpt.has_value() && std::isfinite(*cachedMaxOpt) &&
                *cachedMaxOpt > 0.0f && *cachedMaxOpt <= 100000.0f;

            const auto entryCount = mem.Read<uint32_t>(*container + off.healthContainerCountOff);
            const auto entriesPtr = mem.Read<uint64_t>(*container + off.healthContainerEntriesOff);

            if (entryCount.has_value() && entriesPtr.has_value() &&
                *entryCount > 0 && *entryCount <= kMaxHealthEntries &&
                IsPlausibleUserPtr(*entriesPtr)) {
                struct EntryData {
                    uint64_t addr = 0;
                    uint32_t curKey = 0;
                    float cur = 0.0f;
                    float max = 0.0f;
                    bool valid = false;
                };
                EntryData entries[kMaxHealthEntries]{};
                float sumEntryMax = 0.0f;
                uint32_t lastValidIdx = 0;
                bool anyValidEntry = false;

                for (uint32_t i = 0; i < *entryCount; ++i) {
                    const uint64_t entry = *entriesPtr + static_cast<uint64_t>(i) * off.healthEntryStride;
                    const auto curEnc = mem.Read<uint32_t>(entry + off.healthEntryCurValOff);
                    const auto curKey = mem.Read<uint32_t>(entry + off.healthEntryCurKeyOff);
                    const auto maxEnc = mem.Read<uint32_t>(entry + off.healthEntryMaxValOff);
                    const auto maxKey = mem.Read<uint32_t>(entry + off.healthEntryMaxKeyOff);
                    if (!curEnc || !curKey || !maxEnc || !maxKey) continue;

                    const float entryMax = DecodeHealthMax(*maxEnc, *maxKey);
                    const float entryCur = DecodeHealthCurrent(*curEnc, *curKey);
                    if (!std::isfinite(entryMax) || entryMax <= 0.0f || entryMax > 100000.0f) {
                        continue;
                    }

                    entries[i] = EntryData{entry, *curKey, entryCur, entryMax, true};
                    sumEntryMax += entryMax;
                    lastValidIdx = i;
                    anyValidEntry = true;
                }

                // Live larp.exe observation: when max health exceeds the sum of base entryMax
                // values (e.g. 25 + 24.5 + 50.5 = 100 vs cachedMax = 200), the extra pool lives
                // on the final health entry (cur = 150.5, frac = 150.5 / 50.5 = 2.98).
                const float bonusPool =
                    (anyValidEntry && hasValidCachedMax && (*cachedMaxOpt > sumEntryMax + 0.01f))
                        ? (*cachedMaxOpt - sumEntryMax)
                        : 0.0f;

                for (uint32_t i = 0; i < *entryCount; ++i) {
                    if (!entries[i].valid) continue;

                    float targetCur = entries[i].max;
                    if (i == lastValidIdx && bonusPool > 0.0f) {
                        targetCur += bonusPool;
                    }
                    if (std::isfinite(entries[i].cur) && entries[i].cur > targetCur &&
                        (!hasValidCachedMax || entries[i].cur <= *cachedMaxOpt + 0.01f)) {
                        targetCur = entries[i].cur;
                    }

                    if (!std::isfinite(entries[i].cur) || entries[i].cur < targetCur - 0.01f) {
                        const uint32_t reencoded = EncodeHealthCurrent(targetCur, entries[i].curKey);
                        (void)mem.Write(entries[i].addr + off.healthEntryCurValOff, reencoded);
                    }

                    const float targetFrac = targetCur / entries[i].max;
                    const auto fracEnc = mem.Read<uint32_t>(entries[i].addr + off.healthEntryFracValOff);
                    const auto fracKey = mem.Read<uint32_t>(entries[i].addr + off.healthEntryFracKeyOff);
                    if (fracEnc && fracKey) {
                        const float frac = DecodeHealthFrac(*fracEnc, *fracKey);
                        if (!std::isfinite(frac) || frac < targetFrac - 0.002f) {
                            const uint32_t fullFrac = EncodeHealthFrac(targetFrac, *fracKey);
                            (void)mem.Write(entries[i].addr + off.healthEntryFracValOff, fullFrac);
                        }
                    }
                    appliedAny = true;
                }
            }

            // Keep cached current health synced to cached max health.
            if (hasValidCachedMax) {
                if (!cachedCurOpt.has_value() || !std::isfinite(*cachedCurOpt) || *cachedCurOpt < *cachedMaxOpt) {
                    (void)mem.Write(*container + off.healthContainerCachedCurOff, *cachedMaxOpt);
                }
                const auto legacyHp = mem.Read<float>(dmgComp + off.dmgCompLegacyHealthOff);
                if (legacyHp.has_value() && std::isfinite(*legacyHp) &&
                    *legacyHp >= 0.0f && *legacyHp < *cachedMaxOpt) {
                    (void)mem.Write(dmgComp + off.dmgCompLegacyHealthOff, *cachedMaxOpt);
                }
                appliedAny = true;
            }
        }
    }

    return appliedAny;
}

void ModFeatures::RestoreGodModeFlags(const ProcessMemory& mem) {
    const OffsetsConfig& off = world_.Offsets();
    for (const auto& [pedPtr, saved] : savedInvincibility_) {
        if (saved.hasProofs && IsPlausibleUserPtr(saved.proofsCompPtr)) {
            if (const auto curScript = mem.Read<uint32_t>(saved.proofsCompPtr + off.proofsScriptFlagsOff)) {
                const uint32_t restored =
                    (*curScript & ~off.proofsAllMask) | (saved.origProofsScript & off.proofsAllMask);
                (void)mem.Write(saved.proofsCompPtr + off.proofsScriptFlagsOff, restored);
            }
            if (const auto curRuntime = mem.Read<uint32_t>(saved.proofsCompPtr + off.proofsRuntimeFlagsOff)) {
                const uint32_t restored =
                    (*curRuntime & ~off.proofsRuntimeAllMask) |
                    (saved.origProofsRuntime & off.proofsRuntimeAllMask);
                (void)mem.Write(saved.proofsCompPtr + off.proofsRuntimeFlagsOff, restored);
            }
        }
        if (saved.hasPlayerInfo && IsPlausibleUserPtr(saved.playerInfoPtr)) {
            if (const auto curByte = mem.Read<uint8_t>(saved.playerInfoPtr + off.playerInfoInvincibleOff)) {
                const uint8_t mask = off.playerInfoInvincibleBit;
                const uint8_t restored = static_cast<uint8_t>(
                    (*curByte & ~mask) | (saved.origPlayerInvincibleByte & mask));
                (void)mem.Write(saved.playerInfoPtr + off.playerInfoInvincibleOff, restored);
            }
        }
    }
    savedInvincibility_.clear();
}

void ModFeatures::EnterNoClip(const ProcessMemory& mem, const CharacterSnapshot& chars) {
    const auto pos = world_.ReadPedPosition(mem, chars.localPed);
    if (!pos.has_value()) {
        noClipEnabled_ = false;
        return;
    }

    noClipPos_ = *pos;
    hasNoClipPos_ = true;
    noClipEnabled_ = true;
    noClipLandingGraceSeconds_ = 0.0f;
    partnerTeleportedOnLastLand_ = false;

    if (const auto cam = world_.ReadGameplayCameraBasis(mem)) {
        lastBasis_ = *cam;
    } else if (const auto pedBasis = world_.ReadPedBasis(mem, chars.localPed)) {
        lastBasis_ = *pedBasis;
    }

    // Save and disable ALL verified collision, gravity, and physics-freeze layers cleanly.
    (void)world_.SaveAndDisableCollision(mem, chars.localPed, savedCollision_);
    (void)world_.ZeroPedVelocity(mem, chars.localPed);

    // Protect the player against collision/fall damage & visible wound decals while NoClipping.
    (void)ApplyGodModeToPed(mem, chars.localPed);

    // Check whether the player is currently accompanied by their partner (Lucia <-> Jason).
    wasWithPartner_ = false;
    const PedHandleInfo partner = chars.PartnerPed();
    if (partner.valid) {
        if (const auto partnerPos = world_.ReadPedPosition(mem, partner)) {
            if (Distance(*pos, *partnerPos) <= kPartnerProximityMeters) {
                wasWithPartner_ = true;
            }
        }
    }
}

void ModFeatures::ExitNoClip(
    const ProcessMemory& mem,
    const CharacterSnapshot& chars,
    bool teleportPartner) {
    if (!noClipEnabled_) return;

    if (chars.localPed.valid) {
        // Zero velocity and pin landing coordinates BEFORE restoring collision so no fall impulse fires.
        (void)world_.ZeroPedVelocity(mem, chars.localPed);
        if (hasNoClipPos_) {
            (void)world_.WritePedPosition(mem, chars.localPed, noClipPos_);
        }
        world_.RestoreCollision(mem, chars.localPed, savedCollision_);
        (void)world_.ZeroPedVelocity(mem, chars.localPed);
    }

    // If the player started NoClip with their partner (and Partner Auto-TP is enabled),
    // teleport the partner beside the landing spot.
    partnerTeleportedOnLastLand_ = false;
    if (teleportPartner && partnerAutoTp_ && wasWithPartner_ && hasNoClipPos_) {
        const PedHandleInfo partner = chars.PartnerPed();
        if (partner.valid) {
            (void)ApplyGodModeToPed(mem, partner);
            const Vec3 partnerDest = ComputePartnerLandingPos(noClipPos_, lastBasis_, 1.6f, 0.25f);
            if (world_.WritePedPosition(mem, partner, partnerDest)) {
                (void)world_.ZeroPedVelocity(mem, partner);
                partnerTeleportedOnLastLand_ = true;
            }
        }
    }

    savedCollision_ = {};
    hasNoClipPos_ = false;
    wasWithPartner_ = false;
    noClipEnabled_ = false;
    // Keep brief landing immunity so dropping onto ground after NoClip cannot deal fall damage or bruises.
    noClipLandingGraceSeconds_ = teleportPartner ? kNoClipLandingGraceSeconds : 0.0f;
}

void ModFeatures::Tick(const ProcessMemory& mem, const NoClipInput& flyInput, float dtSeconds) {
    telemetry_.attached = mem.IsAttached();
    telemetry_.pid = mem.Pid();
    telemetry_.attachStatus = mem.LastStatus();
    telemetry_.godModeEnabled = godModeEnabled_;
    telemetry_.nativeInvincibleBitConfigured = true;

    if (!mem.IsAttached()) {
        OnProcessLost();
        telemetry_.attachStatus = mem.LastStatus();
        telemetry_.godModeEnabled = godModeEnabled_;
        return;
    }

    const CharacterSnapshot chars = world_.ReadCharacters(mem);
    telemetry_.activeCharacter = chars.ActiveName();

    if (chars.localPed.valid) {
        telemetry_.currentPos = world_.ReadPedPosition(mem, chars.localPed);
    } else {
        telemetry_.currentPos = std::nullopt;
    }

    if (!noClipEnabled_ && noClipLandingGraceSeconds_ > 0.0f) {
        if (std::isfinite(dtSeconds) && dtSeconds > 0.0f) {
            noClipLandingGraceSeconds_ -= dtSeconds;
        }
        if (noClipLandingGraceSeconds_ <= 0.0f) {
            noClipLandingGraceSeconds_ = 0.0f;
            if (!godModeEnabled_ && !savedInvincibility_.empty()) {
                RestoreGodModeFlags(mem);
            }
        }
    }

    // 1. GodMode (or active NoClip / landing-grace protection) for Jason & Lucia.
    const bool protectActive = godModeEnabled_ || noClipEnabled_ || (noClipLandingGraceSeconds_ > 0.0f);
    telemetry_.jasonProtected = false;
    telemetry_.luciaProtected = false;
    if (protectActive) {
        if (chars.jasonPed.valid) {
            telemetry_.jasonProtected = ApplyGodModeToPed(mem, chars.jasonPed);
        }
        if (chars.luciaPed.valid) {
            telemetry_.luciaProtected = ApplyGodModeToPed(mem, chars.luciaPed);
        }
        if (chars.localPed.valid &&
            chars.localPed.pedPtr != chars.jasonPed.pedPtr &&
            chars.localPed.pedPtr != chars.luciaPed.pedPtr) {
            (void)ApplyGodModeToPed(mem, chars.localPed);
        }
    }

    // 2. NoClip tick.
    telemetry_.noClipCollisionDisabled = false;
    if (noClipEnabled_) {
        if (!chars.localPed.valid) {
            ExitNoClip(mem, chars, false);
        } else {
            // Handle character switch or ped reload mid-NoClip safely: restore the previous
            // character's freeze/gravity/collision flags if they are still loaded.
            if (savedCollision_.pedPtr != 0 && savedCollision_.pedPtr != chars.localPed.pedPtr) {
                if (chars.jasonPed.valid && chars.jasonPed.pedPtr == savedCollision_.pedPtr) {
                    world_.RestoreCollision(mem, chars.jasonPed, savedCollision_);
                } else if (chars.luciaPed.valid && chars.luciaPed.pedPtr == savedCollision_.pedPtr) {
                    world_.RestoreCollision(mem, chars.luciaPed, savedCollision_);
                }
                EnterNoClip(mem, chars);
            }

            if (const auto cam = world_.ReadGameplayCameraBasis(mem)) {
                lastBasis_ = *cam;
            } else if (const auto pedBasis = world_.ReadPedBasis(mem, chars.localPed)) {
                lastBasis_ = *pedBasis;
            }

            if (!hasNoClipPos_) {
                if (const auto p = world_.ReadPedPosition(mem, chars.localPed)) {
                    noClipPos_ = *p;
                    hasNoClipPos_ = true;
                }
            }

            telemetry_.noClipCollisionDisabled =
                world_.EnforceCollisionDisabled(mem, chars.localPed, &savedCollision_);

            if (hasNoClipPos_) {
                NoClipConfig cfg{};
                cfg.baseSpeedMps = noClipSpeedMps_;
                noClipPos_ = IntegrateNoClipStep(noClipPos_, lastBasis_, flyInput, dtSeconds, cfg);
                (void)world_.ZeroPedVelocity(mem, chars.localPed);
                (void)world_.WritePedPosition(mem, chars.localPed, noClipPos_);
                telemetry_.currentPos = noClipPos_;
            }
        }
    }

    telemetry_.noClipEnabled = noClipEnabled_;
    telemetry_.noClipSpeedMps = noClipSpeedMps_;
    telemetry_.partnerAutoTp = partnerAutoTp_;
    telemetry_.partnerLockedForLanding = noClipEnabled_ && partnerAutoTp_ && wasWithPartner_;
    telemetry_.partnerTeleportedOnLastLand = partnerTeleportedOnLastLand_;
    telemetry_.canUndoTeleport = lastTeleportOrigin_.has_value();

    // 3. Ultra-Wide FOV telemetry & keep-alive check.
    if (fovEnabled_) {
        (void)world_.ApplyFovOverride(mem, targetFovDegrees_, savedFovOrigBytes_, hasSavedFovOrigBytes_);
    }
    telemetry_.fovEnabled = fovEnabled_;
    telemetry_.targetFovDegrees = targetFovDegrees_;
    telemetry_.liveFovDegrees = world_.ReadCurrentCameraFov(mem);

    // 4. Map Waypoint telemetry.
    if (const auto wp = world_.ReadMapWaypoint(mem)) {
        telemetry_.mapWaypointActive = wp->active;
        telemetry_.mapWaypointPos = wp->position;
    } else {
        telemetry_.mapWaypointActive = false;
        telemetry_.mapWaypointPos = std::nullopt;
    }

    // 5. Timed action feedback banner.
    if (lastActionTimerSeconds_ > 0.0f && std::isfinite(dtSeconds) && dtSeconds > 0.0f) {
        lastActionTimerSeconds_ -= dtSeconds;
        if (lastActionTimerSeconds_ <= 0.0f) {
            lastActionTimerSeconds_ = 0.0f;
            lastActionStatus_.clear();
        }
    }
    telemetry_.lastActionStatus = lastActionStatus_;
    telemetry_.lastActionSucceeded = lastActionSucceeded_;
}

void ModFeatures::RestoreAll(const ProcessMemory& mem) {
    if (!mem.IsAttached()) {
        OnProcessLost();
        return;
    }
    const CharacterSnapshot chars = world_.ReadCharacters(mem);
    if (noClipEnabled_) {
        ExitNoClip(mem, chars, false);
    }
    if (hasSavedFovOrigBytes_) {
        world_.RestoreFovOverride(mem, savedFovOrigBytes_, hasSavedFovOrigBytes_);
        hasSavedFovOrigBytes_ = false;
    }
    fovEnabled_ = false;
    noClipLandingGraceSeconds_ = 0.0f;
    if (!savedInvincibility_.empty()) {
        RestoreGodModeFlags(mem);
    }
    godModeEnabled_ = false;
}

} // namespace gta6
