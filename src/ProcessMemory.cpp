#include "ProcessMemory.hpp"
#include "Math.hpp"

#include <TlHelp32.h>
#include <fstream>
#include <sstream>

namespace gta6 {

namespace {

DWORD FindProcessIdByName(const std::wstring& processName) noexcept {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD foundPid = 0;

    if (Process32FirstW(snap, &entry)) {
        do {
            if (_wcsicmp(entry.szExeFile, processName.c_str()) == 0) {
                foundPid = entry.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &entry));
    }

    CloseHandle(snap);
    return foundPid;
}

std::optional<std::string> ReadFileToString(const std::wstring& path) {
    HANDLE file = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::nullopt;

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart <= 0 ||
        fileSize.QuadPart > 64LL * 1024LL * 1024LL) {
        CloseHandle(file);
        return std::nullopt;
    }

    std::string data(static_cast<size_t>(fileSize.QuadPart), '\0');
    DWORD totalRead = 0;
    while (totalRead < data.size()) {
        DWORD chunk = 0;
        if (!ReadFile(file, data.data() + totalRead, static_cast<DWORD>(data.size() - totalRead), &chunk, nullptr) ||
            chunk == 0) {
            break;
        }
        totalRead += chunk;
    }
    CloseHandle(file);
    data.resize(totalRead);
    return data;
}

struct EnumWinCtx {
    DWORD pid = 0;
    HWND bestHwnd = nullptr;
    LONG bestArea = 0;
};

BOOL CALLBACK EnumMainWindowProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<EnumWinCtx*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;

    DWORD winPid = 0;
    GetWindowThreadProcessId(hwnd, &winPid);
    if (winPid != ctx->pid) return TRUE;

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    const LONG area = (rc.right - rc.left) * (rc.bottom - rc.top);
    if (area > ctx->bestArea) {
        ctx->bestArea = area;
        ctx->bestHwnd = hwnd;
    }
    return TRUE;
}

} // namespace

ProcessMemory::~ProcessMemory() {
    Detach();
}

void ProcessMemory::Detach() {
    if (handle_ != nullptr) {
        CloseHandle(handle_);
        handle_ = nullptr;
    }
    pid_ = 0;
    imageBase_ = 0;
    imageSize_ = 0;
    lastStatus_ = "Waiting for larp.exe";
}

bool ProcessMemory::IsAttached() const noexcept {
    return handle_ != nullptr && imageBase_ != 0 && IsProcessAlive();
}

bool ProcessMemory::IsProcessAlive() const noexcept {
    if (handle_ == nullptr) return false;
    return WaitForSingleObject(handle_, 0) == WAIT_TIMEOUT;
}

bool ProcessMemory::ValidatePeHeader(uint64_t baseAddr, uint32_t& outSizeOfImage) const noexcept {
    IMAGE_DOS_HEADER dos{};
    if (!ReadRaw(baseAddr, &dos, sizeof(dos))) return false;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos.e_lfanew < 0x40 || dos.e_lfanew > 0x1000) return false;

    IMAGE_NT_HEADERS64 nt{};
    if (!ReadRaw(baseAddr + static_cast<uint64_t>(dos.e_lfanew), &nt, sizeof(nt))) return false;
    if (nt.Signature != IMAGE_NT_SIGNATURE) return false;
    if (nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) return false;

    const uint32_t imgSize = nt.OptionalHeader.SizeOfImage;
    if (imgSize < OffsetsConfig::kMinPlausibleImageSize ||
        imgSize > OffsetsConfig::kMaxPlausibleImageSize) {
        return false;
    }

    outSizeOfImage = imgSize;
    return true;
}

bool ProcessMemory::Attach(const std::wstring& processName, const std::wstring& playLogPath) {
    Detach();

    const DWORD pid = FindProcessIdByName(processName);
    if (pid == 0) {
        lastStatus_ = "Waiting for larp.exe";
        return false;
    }

    HANDLE proc = OpenProcess(
        PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION |
            PROCESS_QUERY_INFORMATION | SYNCHRONIZE,
        FALSE,
        pid);
    if (proc == nullptr) {
        lastStatus_ = "OpenProcess failed (run as Administrator if elevated)";
        return false;
    }

    handle_ = proc;
    pid_ = pid;

    std::wstring resolvedLogPath = playLogPath;
    if (resolvedLogPath.empty()) {
        wchar_t expanded[MAX_PATH]{};
        const DWORD n = ExpandEnvironmentStringsW(L"%USERPROFILE%\\Larp\\logs\\play.log", expanded, MAX_PATH);
        resolvedLogPath = (n > 0 && n < MAX_PATH) ? std::wstring(expanded) : L"logs\\play.log";
    }

    const auto logText = ReadFileToString(resolvedLogPath);
    if (!logText.has_value()) {
        Detach();
        lastStatus_ = "Cannot read Larp play.log for mapped base";
        return false;
    }

    const auto mappedBase = ParseMappedBaseFromPlayLog(*logText);
    if (!mappedBase.has_value()) {
        Detach();
        lastStatus_ = "Mapped base not found in play.log yet";
        return false;
    }

    uint32_t imgSize = 0;
    if (!ValidatePeHeader(*mappedBase, imgSize)) {
        Detach();
        lastStatus_ = "PE validation failed at mapped base";
        return false;
    }

    imageBase_ = *mappedBase;
    imageSize_ = imgSize;
    lastStatus_ = "Attached (PE validated)";
    return true;
}

HWND ProcessMemory::FindMainWindow() const noexcept {
    if (pid_ == 0) return nullptr;
    EnumWinCtx ctx{};
    ctx.pid = pid_;
    EnumWindows(EnumMainWindowProc, reinterpret_cast<LPARAM>(&ctx));
    return ctx.bestHwnd;
}

bool ProcessMemory::IsTargetForeground() const noexcept {
    if (pid_ == 0) return false;
    HWND fg = GetForegroundWindow();
    if (fg == nullptr) return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    return fgPid == pid_;
}

bool ProcessMemory::ReadRaw(uint64_t address, void* buffer, size_t size) const noexcept {
    if (handle_ == nullptr || buffer == nullptr || size == 0) return false;
    if (!IsPlausibleUserPtr(address)) return false;
    SIZE_T bytesRead = 0;
    const BOOL ok = ReadProcessMemory(
        handle_,
        reinterpret_cast<LPCVOID>(address),
        buffer,
        size,
        &bytesRead);
    return ok != FALSE && bytesRead == size;
}

bool ProcessMemory::WriteRaw(uint64_t address, const void* buffer, size_t size) const noexcept {
    if (handle_ == nullptr || buffer == nullptr || size == 0) return false;
    if (!IsPlausibleUserPtr(address)) return false;
    SIZE_T bytesWritten = 0;
    const BOOL ok = WriteProcessMemory(
        handle_,
        reinterpret_cast<LPVOID>(address),
        buffer,
        size,
        &bytesWritten);
    return ok != FALSE && bytesWritten == size;
}

bool ProcessMemory::WriteProtectedCode(uint64_t address, const void* buffer, size_t size) const noexcept {
    if (handle_ == nullptr || buffer == nullptr || size == 0 || size > 64) return false;
    if (!IsPlausibleUserPtr(address)) return false;

    DWORD oldProtect = 0;
    if (!VirtualProtectEx(
            handle_,
            reinterpret_cast<LPVOID>(address),
            size,
            PAGE_EXECUTE_READWRITE,
            &oldProtect)) {
        return false;
    }

    const bool wrote = WriteRaw(address, buffer, size);
    if (wrote) {
        (void)FlushInstructionCache(handle_, reinterpret_cast<LPCVOID>(address), size);
    }

    DWORD dummy = 0;
    (void)VirtualProtectEx(
        handle_,
        reinterpret_cast<LPVOID>(address),
        size,
        oldProtect,
        &dummy);
    return wrote;
}

} // namespace gta6
