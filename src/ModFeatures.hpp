#pragma once

#include "GameWorld.hpp"
#include "Math.hpp"
#include "ProcessMemory.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>

namespace gta6 {

struct FeatureTelemetry {
    bool attached = false;
    DWORD pid = 0;
    std::string attachStatus;
    std::string activeCharacter = "None";

    bool godModeEnabled = false;
    bool jasonProtected = false;
    bool luciaProtected = false;
    bool nativeInvincibleBitConfigured = false;

    bool noClipEnabled = false;
    bool noClipCollisionDisabled = false;
    float noClipSpeedMps = 18.0f;
    bool partnerAutoTp = true;
    bool partnerLockedForLanding = false;
    bool partnerTeleportedOnLastLand = false;

    bool fovEnabled = false;
    float targetFovDegrees = 90.0f;
    std::optional<float> liveFovDegrees;

    bool mapWaypointActive = false;
    std::optional<Vec3> mapWaypointPos;
    bool canUndoTeleport = false;
    std::string lastActionStatus;
    bool lastActionSucceeded = true;

    std::optional<Vec3> currentPos;
};

class ModFeatures {
public:
    explicit ModFeatures(const GameWorld& world) noexcept : world_(world) {}

    void SetGodMode(bool enabled, const ProcessMemory& mem);
    void ToggleGodMode(const ProcessMemory& mem) { SetGodMode(!godModeEnabled_, mem); }
    bool IsGodModeEnabled() const noexcept { return godModeEnabled_; }
    bool HealCharactersNow(const ProcessMemory& mem);

    void SetNoClip(bool enabled, const ProcessMemory& mem);
    void ToggleNoClip(const ProcessMemory& mem) { SetNoClip(!noClipEnabled_, mem); }
    bool IsNoClipEnabled() const noexcept { return noClipEnabled_; }

    void SetNoClipSpeedMps(float speedMps) noexcept;
    void AdjustNoClipSpeed(float deltaMps) noexcept;
    float NoClipSpeedMps() const noexcept { return noClipSpeedMps_; }

    void SetPartnerAutoTp(bool enabled) noexcept { partnerAutoTp_ = enabled; }
    void TogglePartnerAutoTp() noexcept { partnerAutoTp_ = !partnerAutoTp_; }
    bool IsPartnerAutoTpEnabled() const noexcept { return partnerAutoTp_; }

    void SetFovEnabled(bool enabled, const ProcessMemory& mem);
    void ToggleFov(const ProcessMemory& mem) { SetFovEnabled(!fovEnabled_, mem); }
    void SetFovDegrees(float fovDegrees, const ProcessMemory& mem, bool enableIfOff = true);
    void AdjustFovDegrees(float deltaDegrees, const ProcessMemory& mem);
    bool IsFovEnabled() const noexcept { return fovEnabled_; }
    float TargetFovDegrees() const noexcept { return targetFovDegrees_; }

    bool TriggerMapTeleport(const ProcessMemory& mem);
    bool TeleportToCoords(
        const ProcessMemory& mem,
        const Vec3& rawTarget,
        bool hasValidZ,
        const std::string& label,
        bool recordUndo = true);
    bool UndoLastTeleport(const ProcessMemory& mem);
    bool CanUndoTeleport() const noexcept { return lastTeleportOrigin_.has_value(); }

    void SetStatusBanner(const std::string& message, bool succeeded = true);

    void Tick(const ProcessMemory& mem, const NoClipInput& flyInput, float dtSeconds);

    // Restores all patched flags cleanly when exiting or before detaching.
    void RestoreAll(const ProcessMemory& mem);

    // Resets cached runtime handles/state when the game process exits unexpectedly.
    void OnProcessLost();

    const FeatureTelemetry& Telemetry() const noexcept { return telemetry_; }

private:
    struct SavedInvincibilityState {
        uint64_t proofsCompPtr = 0;
        uint32_t origProofsScript = 0;
        uint32_t origProofsRuntime = 0;
        bool hasProofs = false;

        uint64_t playerInfoPtr = 0;
        uint8_t origPlayerInvincibleByte = 0;
        bool hasPlayerInfo = false;
    };

    bool ApplyGodModeToPed(const ProcessMemory& mem, const PedHandleInfo& ped);
    bool RefillPedHealthOnly(const ProcessMemory& mem, const PedHandleInfo& ped);
    void RestoreGodModeFlags(const ProcessMemory& mem);

    void EnterNoClip(const ProcessMemory& mem, const CharacterSnapshot& chars);
    void ExitNoClip(const ProcessMemory& mem, const CharacterSnapshot& chars, bool teleportPartner);

    static constexpr float kPartnerProximityMeters = 40.0f;
    static constexpr float kNoClipLandingGraceSeconds = 1.5f;
    static constexpr float kMapTeleportGraceSeconds = 4.0f;
    static constexpr float kActionBannerSeconds = 4.5f;
    static constexpr float kMinNoClipSpeedMps = 6.0f;
    static constexpr float kMaxNoClipSpeedMps = 60.0f;
    static constexpr uint32_t kMaxHealthEntries = 32;

    const GameWorld& world_;

    bool godModeEnabled_ = false;
    bool noClipEnabled_ = false;
    float noClipSpeedMps_ = 18.0f;
    bool partnerAutoTp_ = true;
    float noClipLandingGraceSeconds_ = 0.0f;

    bool fovEnabled_ = false;
    float targetFovDegrees_ = 90.0f;
    std::array<uint8_t, 10> savedFovOrigBytes_{};
    bool hasSavedFovOrigBytes_ = false;

    std::optional<Vec3> lastTeleportOrigin_;
    std::string lastActionStatus_;
    bool lastActionSucceeded_ = true;
    float lastActionTimerSeconds_ = 0.0f;

    std::unordered_map<uint64_t, SavedInvincibilityState> savedInvincibility_;

    PedCollisionSnapshot savedCollision_{};
    Vec3 noClipPos_{};
    bool hasNoClipPos_ = false;
    BasisVectors lastBasis_{};
    bool wasWithPartner_ = false;
    bool partnerTeleportedOnLastLand_ = false;

    FeatureTelemetry telemetry_{};
};

} // namespace gta6
