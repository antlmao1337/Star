#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace gta6 {

enum class StarRadioMode : int {
    Off = 0,
    VehicleOnly = 1,
    Everywhere = 2,
    Count = 3
};

struct StarRadioTrack {
    std::wstring path;
    std::string displayName;
    std::string extension;
};

// Pure helper functions (offline-testable without opening audio devices)
const char* StarRadioModeName(StarRadioMode mode) noexcept;
StarRadioMode StepRadioMode(StarRadioMode current, int delta) noexcept;

bool IsSupportedRadioExtension(std::string_view ext) noexcept;
bool IsSupportedRadioExtension(std::wstring_view ext) noexcept;

std::string FormatRadioTrackTitle(std::string_view fileNameOrStem);

size_t SelectNextRadioTrackIndex(
    size_t currentIndex,
    size_t trackCount,
    bool shuffle,
    bool repeatOne,
    uint64_t rngValue) noexcept;

size_t SelectPrevRadioTrackIndex(
    size_t currentIndex,
    size_t trackCount,
    bool repeatOne) noexcept;

int ClampRadioVolumePercent(int percent) noexcept;
int VolumePercentToMciLevel(int percent) noexcept;

class StarRadio {
public:
    StarRadio();
    ~StarRadio();

    StarRadio(const StarRadio&) = delete;
    StarRadio& operator=(const StarRadio&) = delete;
    StarRadio(StarRadio&&) = delete;
    StarRadio& operator=(StarRadio&&) = delete;

    // Lifecycle
    void Initialize(const std::wstring& radioDir);
    void Shutdown();

    // Per-frame hook from script fiber (non-blocking: never performs MCI or file I/O)
    void Tick(bool inVehicle, float dt);

    // Controls (thread-safe, non-blocking)
    void SetMode(StarRadioMode mode);
    void StepMode(int delta);
    void TogglePlayPause();
    void NextTrack();
    void PrevTrack();
    void SetShuffle(bool enabled);
    void ToggleShuffle();
    void SetRepeatOne(bool enabled);
    void ToggleRepeatOne();
    void SetVolumePercent(int percent);
    void AdjustVolume(int deltaPercent);
    void RefreshTracks();
    void SelectTrack(size_t index);

    // Thread-safe telemetry snapshots
    size_t TrackCount() const;
    std::string CurrentTrackName() const;
    size_t CurrentTrackIndex() const;
    bool IsPlaying() const;
    bool IsPaused() const;
    int VolumePercent() const;
    StarRadioMode Mode() const;
    bool Shuffle() const;
    bool RepeatOne() const;
    std::vector<StarRadioTrack> Tracks() const;
    std::wstring RadioDirectory() const;
    std::string LastError() const;

    // Returns true and writes "STAR RADIO: <Track Name>" when a new track started playing
    bool ConsumeTrackChangeBanner(std::string& outBanner);

private:
    enum class CommandKind {
        SyncState,
        NextTrack,
        PrevTrack,
        SelectTrack,
        SetVolume,
        RefreshTracks
    };

    struct Command {
        CommandKind kind = CommandKind::SyncState;
        size_t index = 0;
    };

    void WorkerLoop();
    void PushCommandLocked(Command cmd);
    bool ShouldBeActiveLocked() const noexcept;
    bool ShouldPauseLocked() const noexcept;
    void RecordHistoryLocked(size_t index);
    uint64_t NextRngLocked() noexcept;

    static std::vector<StarRadioTrack> ScanDirectoryAndEnsureReadme(const std::wstring& radioDir);

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::thread m_worker;
    bool m_running = false;
    bool m_stopRequested = false;

    std::wstring m_radioDir;
    std::wstring m_mciAlias;

    StarRadioMode m_mode = StarRadioMode::Off;
    bool m_inVehicle = false;
    bool m_userPaused = false;
    bool m_shuffle = false;
    bool m_repeatOne = false;
    int m_volumePercent = 70;

    std::vector<StarRadioTrack> m_tracks;
    size_t m_currentIndex = 0;
    std::vector<size_t> m_history;

    bool m_isPlaying = false;
    bool m_isPaused = false;
    bool m_allTracksFailed = false;

    std::string m_pendingBanner;
    bool m_hasPendingBanner = false;
    std::string m_lastError;

    uint64_t m_rngState = 0x9E3779B97F4A7C15ULL;
    std::deque<Command> m_commands;
};

} // namespace gta6
