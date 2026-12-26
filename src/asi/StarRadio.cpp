#include "StarRadio.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <fstream>

namespace gta6 {

namespace {

std::atomic<uint32_t> g_radioAliasCounter{1};

using MciSendStringWFn = DWORD(WINAPI*)(LPCWSTR, LPWSTR, UINT, HWND);
using MciGetErrorStringWFn = BOOL(WINAPI*)(DWORD, LPWSTR, UINT);
using CoInitializeExFn = HRESULT(WINAPI*)(LPVOID, DWORD);
using CoUninitializeFn = void(WINAPI*)();

constexpr DWORD kCoInitApartmentThreaded = 0x2;

// Dynamically binds ole32.dll so linking Star.asi needs zero extra .lib entries.
class ScopedComSta {
public:
    ScopedComSta() {
        m_ole32 = LoadLibraryW(L"ole32.dll");
        if (m_ole32 == nullptr) {
            return;
        }
        auto initFn = reinterpret_cast<CoInitializeExFn>(
            GetProcAddress(m_ole32, "CoInitializeEx"));
        m_uninitFn = reinterpret_cast<CoUninitializeFn>(
            GetProcAddress(m_ole32, "CoUninitialize"));
        if (initFn != nullptr) {
            const HRESULT hr = initFn(nullptr, kCoInitApartmentThreaded);
            m_initialized = SUCCEEDED(hr);
        }
    }

    ~ScopedComSta() {
        if (m_initialized && m_uninitFn != nullptr) {
            m_uninitFn();
        }
        if (m_ole32 != nullptr) {
            FreeLibrary(m_ole32);
        }
    }

    ScopedComSta(const ScopedComSta&) = delete;
    ScopedComSta& operator=(const ScopedComSta&) = delete;

private:
    HMODULE m_ole32 = nullptr;
    CoUninitializeFn m_uninitFn = nullptr;
    bool m_initialized = false;
};

constexpr size_t kMaxHistoryEntries = 64;
constexpr auto kPlaybackPollInterval = std::chrono::milliseconds(250);

char ToLowerAsciiChar(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

wchar_t ToLowerAsciiWide(wchar_t c) noexcept {
    if (c >= L'A' && c <= L'Z') {
        return static_cast<wchar_t>(c - L'A' + L'a');
    }
    return c;
}

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(ToLowerAsciiChar(c));
    }
    return out;
}

std::string WideToUtf8(std::wstring_view ws) {
    if (ws.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8,
        0,
        ws.data(),
        static_cast<int>(ws.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8,
        0,
        ws.data(),
        static_cast<int>(ws.size()),
        out.data(),
        needed,
        nullptr,
        nullptr);
    return out;
}

bool CaseInsensitiveLess(std::string_view a, std::string_view b) noexcept {
    const size_t n = (a.size() < b.size()) ? a.size() : b.size();
    for (size_t i = 0; i < n; ++i) {
        const unsigned char ca = static_cast<unsigned char>(ToLowerAsciiChar(a[i]));
        const unsigned char cb = static_cast<unsigned char>(ToLowerAsciiChar(b[i]));
        if (ca != cb) {
            return ca < cb;
        }
    }
    return a.size() < b.size();
}

bool EqualsIgnoreCaseWide(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAsciiWide(a[i]) != ToLowerAsciiWide(b[i])) {
            return false;
        }
    }
    return true;
}

void WriteDefaultReadmeIfMissing(const std::filesystem::path& radioPath) {
    std::error_code ec;
    const std::filesystem::path readmePath = radioPath / L"README.txt";
    if (std::filesystem::exists(readmePath, ec)) {
        return;
    }
    std::ofstream out(readmePath, std::ios::out | std::ios::trunc);
    if (!out) {
        return;
    }
    out << "Star Radio - Custom Music Station\n"
        << "=================================\n\n"
        << "Drop your downloaded songs into this folder to listen to them in-game!\n\n"
        << "Supported audio formats:\n"
        << "  .mp3, .wav, .m4a, .wma, .aac, .flac\n\n"
        << "How to use:\n"
        << "  1. Copy your audio files into this folder.\n"
        << "  2. In Star, open Star Radio and click Refresh Tracks (or reopen Star).\n"
        << "  3. Set Radio Mode to Vehicle Only or Everywhere.\n"
        << "  4. Control playback with Play/Pause, Next/Prev, Shuffle, Repeat, and Volume.\n\n"
        << "Note: Playback uses built-in Windows audio codecs (MP3, WAV, M4A, WMA work out\n"
        << "of the box on Windows 11). Unplayable or unsupported files are skipped cleanly.\n";
}

// Thread-confined MCI wrapper: every call MUST happen on StarRadio's worker thread.
class MciBackend {
public:
    explicit MciBackend(std::wstring alias)
        : m_alias(std::move(alias)) {
        m_winmm = LoadLibraryW(L"winmm.dll");
        if (m_winmm != nullptr) {
            m_sendString = reinterpret_cast<MciSendStringWFn>(
                GetProcAddress(m_winmm, "mciSendStringW"));
            m_getErrorString = reinterpret_cast<MciGetErrorStringWFn>(
                GetProcAddress(m_winmm, "mciGetErrorStringW"));
        }
    }

    ~MciBackend() {
        Close();
        if (m_winmm != nullptr) {
            FreeLibrary(m_winmm);
            m_winmm = nullptr;
        }
    }

    MciBackend(const MciBackend&) = delete;
    MciBackend& operator=(const MciBackend&) = delete;

    bool IsAvailable() const noexcept {
        return m_sendString != nullptr;
    }

    bool IsOpen() const noexcept {
        return m_open;
    }

    const std::wstring& OpenedPath() const noexcept {
        return m_openedPath;
    }

    void PumpThreadMessages() const noexcept {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    bool Open(const std::wstring& path, std::string& outError) {
        Close();
        if (!IsAvailable()) {
            outError = "winmm.dll mciSendStringW unavailable";
            return false;
        }

        auto tryOpen = [&](const std::wstring& candidatePath, bool useMpegVideo) -> DWORD {
            std::wstring cmd = L"open \"";
            cmd += candidatePath;
            cmd += useMpegVideo ? L"\" type mpegvideo alias " : L"\" alias ";
            cmd += m_alias;
            return Send(cmd);
        };

        DWORD err = tryOpen(path, true);
        if (err != 0) {
            // Fallback 1: short 8.3 path in case of long or unusual Unicode paths
            std::wstring shortPath = TryGetShortPath(path);
            if (!shortPath.empty() && shortPath != path) {
                err = tryOpen(shortPath, true);
            }
        }
        if (err != 0) {
            // Fallback 2: let MCI auto-select device type
            err = tryOpen(path, false);
        }

        if (err != 0) {
            outError = DescribeError(err);
            return false;
        }

        m_open = true;
        m_openedPath = path;
        return true;
    }

    bool Play(int volumePercent, std::string& outError) {
        if (!m_open) {
            outError = "MCI device not open";
            return false;
        }
        SetVolume(volumePercent);
        const DWORD err = Send(L"play " + m_alias);
        if (err != 0) {
            outError = DescribeError(err);
            return false;
        }
        return true;
    }

    bool Restart(int volumePercent, std::string& outError) {
        if (!m_open) {
            outError = "MCI device not open";
            return false;
        }
        SetVolume(volumePercent);
        DWORD err = Send(L"seek " + m_alias + L" to start");
        if (err == 0) {
            err = Send(L"play " + m_alias);
        }
        if (err != 0) {
            // Some codecs prefer explicit play from 0
            err = Send(L"play " + m_alias + L" from 0");
        }
        if (err != 0) {
            outError = DescribeError(err);
            return false;
        }
        return true;
    }

    bool Pause() {
        if (!m_open) {
            return false;
        }
        return Send(L"pause " + m_alias) == 0;
    }

    bool Resume(int volumePercent, std::string& outError) {
        if (!m_open) {
            outError = "MCI device not open";
            return false;
        }
        SetVolume(volumePercent);
        DWORD err = Send(L"resume " + m_alias);
        if (err != 0) {
            err = Send(L"play " + m_alias);
        }
        if (err != 0) {
            outError = DescribeError(err);
            return false;
        }
        return true;
    }

    void SetVolume(int volumePercent) {
        if (!m_open) {
            return;
        }
        const int level = VolumePercentToMciLevel(volumePercent);
        const std::wstring cmd =
            L"setaudio " + m_alias + L" volume to " + std::to_wstring(level);
        // Ignore non-fatal volume errors on devices that do not support setaudio
        (void)Send(cmd);
    }

    void Close() {
        if (!m_open) {
            return;
        }
        (void)Send(L"stop " + m_alias);
        (void)Send(L"close " + m_alias);
        m_open = false;
        m_openedPath.clear();
    }

    // Returns true if MCI reports the currently opened track has finished ("stopped").
    bool HasTrackFinished() const {
        if (!m_open || !IsAvailable()) {
            return false;
        }
        wchar_t buf[64]{};
        const std::wstring cmd = L"status " + m_alias + L" mode";
        if (m_sendString(cmd.c_str(), buf, static_cast<UINT>(std::size(buf)), nullptr) != 0) {
            return false;
        }
        return EqualsIgnoreCaseWide(buf, L"stopped");
    }

private:
    DWORD Send(const std::wstring& cmd) const {
        if (!IsAvailable()) {
            return 1;
        }
        return m_sendString(cmd.c_str(), nullptr, 0, nullptr);
    }

    std::string DescribeError(DWORD err) const {
        if (m_getErrorString != nullptr) {
            wchar_t buf[256]{};
            if (m_getErrorString(err, buf, static_cast<UINT>(std::size(buf))) != FALSE) {
                std::string text = WideToUtf8(buf);
                if (!text.empty()) {
                    return text;
                }
            }
        }
        return "MCI error " + std::to_string(err);
    }

    static std::wstring TryGetShortPath(const std::wstring& path) {
        const DWORD needed = GetShortPathNameW(path.c_str(), nullptr, 0);
        if (needed == 0) {
            return {};
        }
        std::wstring shortPath(static_cast<size_t>(needed), L'\0');
        const DWORD written = GetShortPathNameW(path.c_str(), shortPath.data(), needed);
        if (written == 0 || written >= needed) {
            return {};
        }
        shortPath.resize(written);
        return shortPath;
    }

    std::wstring m_alias;
    HMODULE m_winmm = nullptr;
    MciSendStringWFn m_sendString = nullptr;
    MciGetErrorStringWFn m_getErrorString = nullptr;
    bool m_open = false;
    std::wstring m_openedPath;
};

} // namespace

// ============================================================================
// Pure helper functions
// ============================================================================

const char* StarRadioModeName(StarRadioMode mode) noexcept {
    switch (mode) {
        case StarRadioMode::Off:         return "Off";
        case StarRadioMode::VehicleOnly: return "Vehicle Only";
        case StarRadioMode::Everywhere:  return "Everywhere";
        default:                         return "Off";
    }
}

StarRadioMode StepRadioMode(StarRadioMode current, int delta) noexcept {
    constexpr int count = static_cast<int>(StarRadioMode::Count);
    int idx = static_cast<int>(current);
    if (idx < 0 || idx >= count) {
        idx = 0;
    }
    int next = (idx + delta) % count;
    if (next < 0) {
        next += count;
    }
    return static_cast<StarRadioMode>(next);
}

bool IsSupportedRadioExtension(std::string_view ext) noexcept {
    if (ext.empty()) {
        return false;
    }
    if (ext.front() == '.') {
        ext.remove_prefix(1);
    }
    if (ext.empty() || ext.size() > 8) {
        return false;
    }

    char lower[8]{};
    for (size_t i = 0; i < ext.size(); ++i) {
        lower[i] = ToLowerAsciiChar(ext[i]);
    }
    const std::string_view normalized(lower, ext.size());

    static constexpr std::array<std::string_view, 6> kSupported = {
        "mp3", "wav", "wma", "m4a", "aac", "flac"
    };
    for (std::string_view allowed : kSupported) {
        if (normalized == allowed) {
            return true;
        }
    }
    return false;
}

bool IsSupportedRadioExtension(std::wstring_view ext) noexcept {
    if (ext.empty()) {
        return false;
    }
    if (ext.front() == L'.') {
        ext.remove_prefix(1);
    }
    if (ext.empty() || ext.size() > 8) {
        return false;
    }

    char ascii[8]{};
    for (size_t i = 0; i < ext.size(); ++i) {
        if (ext[i] > 127) {
            return false;
        }
        ascii[i] = static_cast<char>(ext[i]);
    }
    return IsSupportedRadioExtension(std::string_view(ascii, ext.size()));
}

std::string FormatRadioTrackTitle(std::string_view fileNameOrStem) {
    // Strip any directory components
    const size_t slashPos = fileNameOrStem.find_last_of("/\\");
    if (slashPos != std::string_view::npos) {
        fileNameOrStem.remove_prefix(slashPos + 1);
    }

    // Trim surrounding whitespace first so extension detection sees the real suffix
    auto isSpace = [](char c) noexcept {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    while (!fileNameOrStem.empty() && isSpace(fileNameOrStem.front())) {
        fileNameOrStem.remove_prefix(1);
    }
    while (!fileNameOrStem.empty() && isSpace(fileNameOrStem.back())) {
        fileNameOrStem.remove_suffix(1);
    }

    // Strip known audio extension if present (preserves dots inside titles like "Mr. Brightside")
    const size_t dotPos = fileNameOrStem.rfind('.');
    if (dotPos != std::string_view::npos && dotPos > 0) {
        const std::string_view ext = fileNameOrStem.substr(dotPos);
        if (IsSupportedRadioExtension(ext)) {
            fileNameOrStem = fileNameOrStem.substr(0, dotPos);
        }
    }

    // Replace underscores with spaces and collapse consecutive whitespace
    std::string result;
    result.reserve(fileNameOrStem.size());
    bool prevWasSpace = true;
    for (char c : fileNameOrStem) {
        const bool treatAsSpace = (c == '_' || isSpace(c));
        if (treatAsSpace) {
            if (!prevWasSpace) {
                result.push_back(' ');
                prevWasSpace = true;
            }
        } else {
            result.push_back(c);
            prevWasSpace = false;
        }
    }
    if (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }

    if (result.empty()) {
        return "Untitled Track";
    }
    return result;
}

size_t SelectNextRadioTrackIndex(
    size_t currentIndex,
    size_t trackCount,
    bool shuffle,
    bool repeatOne,
    uint64_t rngValue) noexcept {
    if (trackCount == 0) {
        return 0;
    }
    const size_t current = currentIndex % trackCount;
    if (repeatOne || trackCount == 1) {
        return current;
    }
    if (!shuffle) {
        return (current + 1) % trackCount;
    }
    const size_t offset = static_cast<size_t>(rngValue % (trackCount - 1));
    return (offset >= current) ? (offset + 1) : offset;
}

size_t SelectPrevRadioTrackIndex(
    size_t currentIndex,
    size_t trackCount,
    bool repeatOne) noexcept {
    if (trackCount == 0) {
        return 0;
    }
    const size_t current = currentIndex % trackCount;
    if (repeatOne || trackCount == 1) {
        return current;
    }
    return (current == 0) ? (trackCount - 1) : (current - 1);
}

int ClampRadioVolumePercent(int percent) noexcept {
    return std::clamp(percent, 0, 100);
}

int VolumePercentToMciLevel(int percent) noexcept {
    return ClampRadioVolumePercent(percent) * 10;
}

// ============================================================================
// StarRadio implementation
// ============================================================================

StarRadio::StarRadio() {
    const uint32_t id = g_radioAliasCounter.fetch_add(1, std::memory_order_relaxed);
    m_mciAlias = L"star_radio_" + std::to_wstring(id);
    const auto nowTicks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    m_rngState ^= nowTicks + (static_cast<uint64_t>(id) << 32);
    if (m_rngState == 0) {
        m_rngState = 0x9E3779B97F4A7C15ULL;
    }
}

StarRadio::~StarRadio() {
    Shutdown();
}

void StarRadio::Initialize(const std::wstring& radioDir) {
    Shutdown();

    std::vector<StarRadioTrack> initialTracks = ScanDirectoryAndEnsureReadme(radioDir);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_radioDir = radioDir;
        m_tracks = std::move(initialTracks);
        m_currentIndex = 0;
        m_history.clear();
        m_commands.clear();
        m_isPlaying = false;
        m_isPaused = false;
        m_allTracksFailed = false;
        m_userPaused = false;
        m_hasPendingBanner = false;
        m_pendingBanner.clear();
        m_lastError.clear();
        m_stopRequested = false;
        m_running = true;
    }

    m_worker = std::thread(&StarRadio::WorkerLoop, this);
}

void StarRadio::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_running) {
            return;
        }
        m_stopRequested = true;
        m_commands.clear();
    }
    m_cv.notify_all();

    if (m_worker.joinable()) {
        m_worker.join();
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_running = false;
    m_isPlaying = false;
    m_isPaused = false;
}

void StarRadio::Tick(bool inVehicle, float dt) {
    (void)dt;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_inVehicle == inVehicle) {
        return;
    }
    m_inVehicle = inVehicle;
    if (m_mode == StarRadioMode::VehicleOnly) {
        PushCommandLocked({CommandKind::SyncState, 0});
    }
}

void StarRadio::SetMode(StarRadioMode mode) {
    if (static_cast<int>(mode) < 0 || static_cast<int>(mode) >= static_cast<int>(StarRadioMode::Count)) {
        mode = StarRadioMode::Off;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_mode == mode) {
        return;
    }
    m_mode = mode;
    m_userPaused = false;
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::SyncState, 0});
}

void StarRadio::StepMode(int delta) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const StarRadioMode next = StepRadioMode(m_mode, delta);
    if (next == m_mode) {
        return;
    }
    m_mode = next;
    m_userPaused = false;
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::SyncState, 0});
}

void StarRadio::TogglePlayPause() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_mode == StarRadioMode::Off || m_tracks.empty()) {
        return;
    }
    if (m_mode == StarRadioMode::VehicleOnly && !m_inVehicle) {
        return;
    }
    m_userPaused = !m_userPaused;
    if (!m_userPaused) {
        m_allTracksFailed = false;
    }
    PushCommandLocked({CommandKind::SyncState, 0});
}

void StarRadio::NextTrack() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_tracks.empty()) {
        return;
    }
    m_userPaused = false;
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::NextTrack, 0});
}

void StarRadio::PrevTrack() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_tracks.empty()) {
        return;
    }
    m_userPaused = false;
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::PrevTrack, 0});
}

void StarRadio::SetShuffle(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_shuffle = enabled;
}

void StarRadio::ToggleShuffle() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_shuffle = !m_shuffle;
}

void StarRadio::SetRepeatOne(bool enabled) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_repeatOne = enabled;
}

void StarRadio::ToggleRepeatOne() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_repeatOne = !m_repeatOne;
}

void StarRadio::SetVolumePercent(int percent) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const int clamped = ClampRadioVolumePercent(percent);
    if (m_volumePercent == clamped) {
        return;
    }
    m_volumePercent = clamped;
    PushCommandLocked({CommandKind::SetVolume, 0});
}

void StarRadio::AdjustVolume(int deltaPercent) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const int clamped = ClampRadioVolumePercent(m_volumePercent + deltaPercent);
    if (m_volumePercent == clamped) {
        return;
    }
    m_volumePercent = clamped;
    PushCommandLocked({CommandKind::SetVolume, 0});
}

void StarRadio::RefreshTracks() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::RefreshTracks, 0});
}

void StarRadio::SelectTrack(size_t index) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (index >= m_tracks.size()) {
        return;
    }
    m_userPaused = false;
    m_allTracksFailed = false;
    PushCommandLocked({CommandKind::SelectTrack, index});
}

size_t StarRadio::TrackCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_tracks.size();
}

std::string StarRadio::CurrentTrackName() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_tracks.empty() || m_currentIndex >= m_tracks.size()) {
        return {};
    }
    return m_tracks[m_currentIndex].displayName;
}

size_t StarRadio::CurrentTrackIndex() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_tracks.empty()) {
        return 0;
    }
    return (m_currentIndex < m_tracks.size()) ? m_currentIndex : 0;
}

bool StarRadio::IsPlaying() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_isPlaying;
}

bool StarRadio::IsPaused() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_isPaused;
}

int StarRadio::VolumePercent() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_volumePercent;
}

StarRadioMode StarRadio::Mode() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_mode;
}

bool StarRadio::Shuffle() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_shuffle;
}

bool StarRadio::RepeatOne() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_repeatOne;
}

std::vector<StarRadioTrack> StarRadio::Tracks() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_tracks;
}

std::wstring StarRadio::RadioDirectory() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_radioDir;
}

std::string StarRadio::LastError() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

bool StarRadio::ConsumeTrackChangeBanner(std::string& outBanner) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_hasPendingBanner) {
        return false;
    }
    outBanner = std::move(m_pendingBanner);
    m_pendingBanner.clear();
    m_hasPendingBanner = false;
    return true;
}

void StarRadio::PushCommandLocked(Command cmd) {
    if (!m_running || m_stopRequested) {
        return;
    }
    // Coalesce repeated SyncState / SetVolume commands so rapid slider changes stay snappy
    if ((cmd.kind == CommandKind::SyncState || cmd.kind == CommandKind::SetVolume) &&
        !m_commands.empty() && m_commands.back().kind == cmd.kind) {
        return;
    }
    m_commands.push_back(cmd);
    m_cv.notify_one();
}

bool StarRadio::ShouldBeActiveLocked() const noexcept {
    if (m_tracks.empty() || m_allTracksFailed) {
        return false;
    }
    if (m_mode == StarRadioMode::Off) {
        return false;
    }
    if (m_mode == StarRadioMode::VehicleOnly && !m_inVehicle) {
        return false;
    }
    return !m_userPaused;
}

bool StarRadio::ShouldPauseLocked() const noexcept {
    if (m_tracks.empty() || m_allTracksFailed) {
        return false;
    }
    if (m_mode == StarRadioMode::Off) {
        return false;
    }
    if (m_mode == StarRadioMode::VehicleOnly && !m_inVehicle) {
        return true;
    }
    return m_userPaused;
}

void StarRadio::RecordHistoryLocked(size_t index) {
    if (!m_history.empty() && m_history.back() == index) {
        return;
    }
    if (m_history.size() >= kMaxHistoryEntries) {
        m_history.erase(m_history.begin());
    }
    m_history.push_back(index);
}

uint64_t StarRadio::NextRngLocked() noexcept {
    // xorshift64*
    uint64_t x = m_rngState;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    m_rngState = x;
    return x * 0x2545F4914F6CDD1DULL;
}

std::vector<StarRadioTrack> StarRadio::ScanDirectoryAndEnsureReadme(const std::wstring& radioDir) {
    std::vector<StarRadioTrack> found;
    if (radioDir.empty()) {
        return found;
    }

    const std::filesystem::path dirPath(radioDir);
    std::error_code ec;
    std::filesystem::create_directories(dirPath, ec);
    if (ec) {
        return found;
    }

    std::filesystem::directory_iterator it(
        dirPath,
        std::filesystem::directory_options::skip_permission_denied,
        ec);
    if (!ec) {
        for (const auto& entry : it) {
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc) || entryEc) {
                continue;
            }
            const std::filesystem::path p = entry.path();
            const std::wstring extWide = p.extension().wstring();
            if (!IsSupportedRadioExtension(extWide)) {
                continue;
            }

            StarRadioTrack track;
            track.path = p.wstring();
            track.extension = ToLowerAscii(WideToUtf8(extWide));
            track.displayName = FormatRadioTrackTitle(WideToUtf8(p.stem().wstring()));
            found.push_back(std::move(track));
        }
    }

    std::sort(found.begin(), found.end(), [](const StarRadioTrack& a, const StarRadioTrack& b) {
        if (CaseInsensitiveLess(a.displayName, b.displayName)) {
            return true;
        }
        if (CaseInsensitiveLess(b.displayName, a.displayName)) {
            return false;
        }
        return a.path < b.path;
    });

    if (found.empty()) {
        WriteDefaultReadmeIfMissing(dirPath);
    }

    return found;
}

void StarRadio::WorkerLoop() {
    ScopedComSta comSta;
    MciBackend mci(m_mciAlias);

    bool mciPlaying = false;
    bool mciPaused = false;

    auto setPlaybackTelemetry = [&](bool playing, bool paused) {
        mciPlaying = playing;
        mciPaused = paused;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_isPlaying = playing;
        m_isPaused = paused;
    };

    auto openAndPlayFromCurrent = [&](bool emitBanner) {
        std::vector<StarRadioTrack> tracksSnapshot;
        size_t startIdx = 0;
        int vol = 70;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (!ShouldBeActiveLocked()) {
                return;
            }
            tracksSnapshot = m_tracks;
            if (tracksSnapshot.empty()) {
                return;
            }
            if (m_currentIndex >= tracksSnapshot.size()) {
                m_currentIndex = 0;
            }
            startIdx = m_currentIndex;
            vol = m_volumePercent;
        }

        const size_t total = tracksSnapshot.size();
        for (size_t attempt = 0; attempt < total; ++attempt) {
            const size_t idx = (startIdx + attempt) % total;
            const StarRadioTrack& track = tracksSnapshot[idx];

            std::string err;
            if (mci.Open(track.path, err) && mci.Play(vol, err)) {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (idx < m_tracks.size()) {
                    m_currentIndex = idx;
                }
                m_isPlaying = true;
                m_isPaused = false;
                m_allTracksFailed = false;
                m_lastError.clear();
                if (emitBanner) {
                    m_pendingBanner = "STAR RADIO: " + track.displayName;
                    m_hasPendingBanner = true;
                }
                mciPlaying = true;
                mciPaused = false;
                return;
            }

            // Record error and skip gracefully to the next playable track
            mci.Close();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_lastError = track.displayName + ": " + err;
                if (m_stopRequested) {
                    return;
                }
            }
        }

        // Every track failed to open/play; stop cleanly to avoid spinning
        mci.Close();
        mciPlaying = false;
        mciPaused = false;
        std::lock_guard<std::mutex> lock(m_mutex);
        m_isPlaying = false;
        m_isPaused = false;
        m_allTracksFailed = true;
    };

    auto reconcileState = [&]() {
        bool wantActive = false;
        bool wantPause = false;
        int vol = 70;
        std::wstring targetPath;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            wantActive = ShouldBeActiveLocked();
            wantPause = ShouldPauseLocked();
            vol = m_volumePercent;
            if (!m_tracks.empty()) {
                if (m_currentIndex >= m_tracks.size()) {
                    m_currentIndex = 0;
                }
                targetPath = m_tracks[m_currentIndex].path;
            }
        }

        if (wantActive) {
            if (mci.IsOpen() && mci.OpenedPath() == targetPath) {
                if (mciPaused) {
                    std::string err;
                    if (mci.Resume(vol, err)) {
                        setPlaybackTelemetry(true, false);
                    } else {
                        openAndPlayFromCurrent(true);
                    }
                } else if (!mciPlaying) {
                    std::string err;
                    if (mci.Play(vol, err)) {
                        setPlaybackTelemetry(true, false);
                    } else {
                        openAndPlayFromCurrent(true);
                    }
                }
            } else {
                openAndPlayFromCurrent(true);
            }
            return;
        }

        if (wantPause) {
            if (mci.IsOpen()) {
                if (mci.OpenedPath() != targetPath) {
                    // User changed tracks while paused/on foot; close old track so new one loads fresh
                    mci.Close();
                    setPlaybackTelemetry(false, false);
                } else if (mciPlaying) {
                    if (mci.Pause()) {
                        setPlaybackTelemetry(false, true);
                    } else {
                        mci.Close();
                        setPlaybackTelemetry(false, false);
                    }
                }
            }
            return;
        }

        // Mode is Off or no playable tracks
        if (mci.IsOpen() || mciPlaying || mciPaused) {
            mci.Close();
            setPlaybackTelemetry(false, false);
        }
    };

    for (;;) {
        mci.PumpThreadMessages();

        Command cmd{};
        bool hasCommand = false;

        {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (m_commands.empty() && !m_stopRequested) {
                if (mciPlaying) {
                    m_cv.wait_for(lock, kPlaybackPollInterval, [this]() {
                        return m_stopRequested || !m_commands.empty();
                    });
                } else {
                    m_cv.wait(lock, [this]() {
                        return m_stopRequested || !m_commands.empty();
                    });
                }
            }

            if (m_stopRequested) {
                break;
            }

            if (!m_commands.empty()) {
                cmd = m_commands.front();
                m_commands.pop_front();
                hasCommand = true;
            }
        }

        mci.PumpThreadMessages();

        if (hasCommand) {
            switch (cmd.kind) {
                case CommandKind::SyncState:
                    reconcileState();
                    break;

                case CommandKind::SetVolume: {
                    int vol = 70;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        vol = m_volumePercent;
                    }
                    mci.SetVolume(vol);
                    break;
                }

                case CommandKind::NextTrack: {
                    bool shouldPlay = false;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (!m_tracks.empty()) {
                            RecordHistoryLocked(m_currentIndex);
                            const uint64_t rng = NextRngLocked();
                            // Manual Next always advances even if RepeatOne is on
                            m_currentIndex = SelectNextRadioTrackIndex(
                                m_currentIndex,
                                m_tracks.size(),
                                m_shuffle,
                                false,
                                rng);
                            shouldPlay = ShouldBeActiveLocked();
                        }
                    }
                    mci.Close();
                    setPlaybackTelemetry(false, false);
                    if (shouldPlay) {
                        openAndPlayFromCurrent(true);
                    }
                    break;
                }

                case CommandKind::PrevTrack: {
                    bool shouldPlay = false;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (!m_tracks.empty()) {
                            bool usedHistory = false;
                            while (!m_history.empty()) {
                                const size_t prev = m_history.back();
                                m_history.pop_back();
                                if (prev < m_tracks.size() && prev != m_currentIndex) {
                                    m_currentIndex = prev;
                                    usedHistory = true;
                                    break;
                                }
                            }
                            if (!usedHistory) {
                                // Manual Prev always steps back even if RepeatOne is on
                                m_currentIndex = SelectPrevRadioTrackIndex(
                                    m_currentIndex,
                                    m_tracks.size(),
                                    false);
                            }
                            shouldPlay = ShouldBeActiveLocked();
                        }
                    }
                    mci.Close();
                    setPlaybackTelemetry(false, false);
                    if (shouldPlay) {
                        openAndPlayFromCurrent(true);
                    }
                    break;
                }

                case CommandKind::SelectTrack: {
                    bool shouldPlay = false;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        if (cmd.index < m_tracks.size()) {
                            if (cmd.index != m_currentIndex) {
                                RecordHistoryLocked(m_currentIndex);
                            }
                            m_currentIndex = cmd.index;
                            shouldPlay = ShouldBeActiveLocked();
                        }
                    }
                    mci.Close();
                    setPlaybackTelemetry(false, false);
                    if (shouldPlay) {
                        openAndPlayFromCurrent(true);
                    }
                    break;
                }

                case CommandKind::RefreshTracks: {
                    std::wstring dir;
                    std::wstring currentPath;
                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        dir = m_radioDir;
                        if (!m_tracks.empty() && m_currentIndex < m_tracks.size()) {
                            currentPath = m_tracks[m_currentIndex].path;
                        }
                    }

                    // Perform disk I/O without holding m_mutex
                    std::vector<StarRadioTrack> refreshed = ScanDirectoryAndEnsureReadme(dir);

                    bool currentTrackSurvived = false;
                    size_t newIndex = 0;
                    if (!currentPath.empty()) {
                        for (size_t i = 0; i < refreshed.size(); ++i) {
                            if (refreshed[i].path == currentPath) {
                                newIndex = i;
                                currentTrackSurvived = true;
                                break;
                            }
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lock(m_mutex);
                        m_tracks = std::move(refreshed);
                        m_currentIndex = m_tracks.empty() ? 0 : newIndex;
                        m_history.clear();
                        m_allTracksFailed = false;
                    }

                    if (!currentTrackSurvived && mci.IsOpen()) {
                        mci.Close();
                        setPlaybackTelemetry(false, false);
                    }
                    reconcileState();
                    break;
                }
            }
        } else if (mciPlaying && mci.HasTrackFinished()) {
            // Natural end-of-track auto-advance
            bool repeatSame = false;
            bool shouldPlay = false;
            int vol = 70;
            std::string trackName;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                shouldPlay = ShouldBeActiveLocked();
                vol = m_volumePercent;
                if (shouldPlay && !m_tracks.empty()) {
                    const size_t prevIdx = m_currentIndex;
                    const uint64_t rng = NextRngLocked();
                    const size_t nextIdx = SelectNextRadioTrackIndex(
                        prevIdx,
                        m_tracks.size(),
                        m_shuffle,
                        m_repeatOne,
                        rng);
                    if (nextIdx == prevIdx) {
                        repeatSame = true;
                        trackName = m_tracks[nextIdx].displayName;
                    } else {
                        RecordHistoryLocked(prevIdx);
                        m_currentIndex = nextIdx;
                    }
                }
            }

            if (!shouldPlay) {
                reconcileState();
            } else if (repeatSame) {
                std::string err;
                if (mci.Restart(vol, err)) {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    m_isPlaying = true;
                    m_isPaused = false;
                    m_pendingBanner = "STAR RADIO: " + trackName;
                    m_hasPendingBanner = true;
                } else {
                    mci.Close();
                    setPlaybackTelemetry(false, false);
                    openAndPlayFromCurrent(true);
                }
            } else {
                mci.Close();
                setPlaybackTelemetry(false, false);
                openAndPlayFromCurrent(true);
            }
        }
    }

    mci.Close();
}

} // namespace gta6
