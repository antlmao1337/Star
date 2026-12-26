#pragma once

#include "Offsets.hpp"

#include <Windows.h>
#include <cstdint>
#include <optional>
#include <string>

namespace gta6 {

inline bool IsPlausibleUserPtr(uint64_t addr) noexcept {
    return addr >= 0x10000ULL && addr <= 0x00007FFFFFFFFFFFULL;
}

class ProcessMemory {
public:
    ProcessMemory() = default;
    ~ProcessMemory();

    ProcessMemory(const ProcessMemory&) = delete;
    ProcessMemory& operator=(const ProcessMemory&) = delete;

    // Attempts to attach to larp.exe and validate the mapped GTA 6 PE header
    // using the runtime base address logged in play.log.
    bool Attach(const std::wstring& processName = L"larp.exe",
                const std::wstring& playLogPath = L"");
    void Detach();

    bool IsAttached() const noexcept;
    bool IsProcessAlive() const noexcept;

    DWORD Pid() const noexcept { return pid_; }
    uint64_t ImageBase() const noexcept { return imageBase_; }
    uint32_t ImageSize() const noexcept { return imageSize_; }
    HWND FindMainWindow() const noexcept;
    bool IsTargetForeground() const noexcept;

    bool ReadRaw(uint64_t address, void* buffer, size_t size) const noexcept;
    bool WriteRaw(uint64_t address, const void* buffer, size_t size) const noexcept;
    bool WriteProtectedCode(uint64_t address, const void* buffer, size_t size) const noexcept;

    template <typename T>
    std::optional<T> Read(uint64_t address) const noexcept {
        if (!IsPlausibleUserPtr(address)) return std::nullopt;
        T value{};
        if (!ReadRaw(address, &value, sizeof(T))) return std::nullopt;
        return value;
    }

    template <typename T>
    bool Write(uint64_t address, const T& value) const noexcept {
        if (!IsPlausibleUserPtr(address)) return false;
        return WriteRaw(address, &value, sizeof(T));
    }

    std::string LastStatus() const { return lastStatus_; }

private:
    bool ValidatePeHeader(uint64_t baseAddr, uint32_t& outSizeOfImage) const noexcept;

    HANDLE handle_ = nullptr;
    DWORD pid_ = 0;
    uint64_t imageBase_ = 0;
    uint32_t imageSize_ = 0;
    std::string lastStatus_ = "Waiting for larp.exe";
};

} // namespace gta6
