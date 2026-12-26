#include "StarSpawner.hpp"

#include <algorithm>
#include <cstring>
#include <intrin.h>

namespace gta6 {
namespace spawner {

namespace {

constexpr uint32_t kBuild1021 = 1794606036u;
constexpr uint64_t kPinRva = 0x381A110ULL;
constexpr uint64_t kUnpinRva = 0x205D410ULL;
constexpr uint64_t kVehicleTaskHash = 0xB160382E3F59FF92ULL;
constexpr uint64_t kCreateVehicleNative = 0xE964952958DEF7B3ULL;
constexpr uint64_t kGiveItemNative = 0xF6B90B9A3B4F8493ULL;
constexpr int kMaxSpawnFrames = 240;
constexpr int kMaxGiveFrames = 90;

uint64_t g_imgLo = 0;
uint64_t g_imgHi = 0;
int g_tlsSlot = -1;

bool IsReadable(uint64_t addr, size_t n) noexcept {
    if (addr < 0x10000ULL || addr + n < addr) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    for (uint64_t q = addr & ~0xFFFULL; q < addr + n; q += 0x1000ULL) {
        if (!VirtualQuery(reinterpret_cast<const void*>(q), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
        if ((mbi.Protect & 0xEEU) == 0) return false;
    }
    return true;
}

uint64_t Rd64(uint64_t p) noexcept {
    return IsReadable(p, 8) ? *reinterpret_cast<const uint64_t*>(p) : 0ULL;
}

uint32_t Rd32(uint64_t p) noexcept {
    return IsReadable(p, 4) ? *reinterpret_cast<const uint32_t*>(p) : 0U;
}

bool EnsureImageRange() noexcept {
    if (g_imgHi != 0) return true;
    const uint64_t base = reinterpret_cast<uint64_t>(getGameBase());
    if (base == 0 || !IsReadable(base, 0x400)) return false;
    const uint32_t pe = Rd32(base + 0x3C);
    if (pe < 0x40 || pe > 0x1000) return false;
    const uint32_t size = Rd32(base + pe + 0x18 + 0x38);
    if (size == 0) return false;
    g_imgLo = base;
    g_imgHi = base + size;
    return true;
}

bool InImage(uint64_t p) noexcept {
    return p >= g_imgLo && p < g_imgHi;
}

uint64_t TlsBlockAt(int slot) noexcept {
    if (slot < 0 || slot >= 128) return 0ULL;
    const uint64_t tlsArr = __readgsqword(0x58);
    return Rd64(tlsArr + static_cast<uint64_t>(slot) * 8ULL);
}

uint64_t ProgramViaSlot(int slot) noexcept {
    const uint64_t blk = TlsBlockAt(slot);
    const uint64_t ctx = blk ? Rd64(blk + 0x1478) : 0ULL;
    const uint64_t vt = ctx ? Rd64(ctx) : 0ULL;
    const uint64_t f4 = (vt && InImage(vt)) ? Rd64(vt + 0x20) : 0ULL;
    if (!f4 || !InImage(f4)) return 0ULL;
    const uint64_t prog = reinterpret_cast<uint64_t (*)(uint64_t)>(f4)(ctx);
    const uint32_t count = prog ? Rd32(prog + 0x144) : 0U;
    return (count > 0 && count <= 64 && IsReadable(Rd64(prog + 0x148), 24)) ? prog : 0ULL;
}

uint64_t CurrentScriptProgram() noexcept {
    if (!EnsureImageRange()) return 0ULL;
    if (g_tlsSlot >= 0) {
        if (const uint64_t p = ProgramViaSlot(g_tlsSlot)) return p;
    }
    for (int k = 0; k < 128; ++k) {
        if (const uint64_t p = ProgramViaSlot(k)) {
            g_tlsSlot = k;
            return p;
        }
    }
    return 0ULL;
}

uint32_t FindTaskToken(uint64_t prog, uint64_t typeHash) noexcept {
    static uint64_t sProg = 0;
    static uint64_t sHash = 0;
    static uint32_t sTok = 0;
    if (prog == sProg && typeHash == sHash && sTok != 0) return sTok;

    const uint64_t tab = Rd64(prog + 0x148);
    const uint32_t count = Rd32(prog + 0x144);
    for (uint32_t i = 0; i < count && i < 64; ++i) {
        const uint64_t e = tab + static_cast<uint64_t>(i) * 24ULL;
        if (!IsReadable(e, 24)) break;
        const uint64_t recs = Rd64(Rd64(e) + 0x30);
        const uint32_t base = Rd32(e + 0x10);
        const uint32_t end = Rd32(e + 0x14);
        if (!recs || end <= base || end - base > 200000U) continue;
        for (uint32_t first = base; first < end; first += 1024U) {
            const uint32_t n = std::min<uint32_t>(1024U, end - first);
            const uint64_t blk = recs + static_cast<uint64_t>(first - base) * 136ULL;
            if (!IsReadable(blk, static_cast<size_t>(n) * 136U)) break;
            for (uint32_t t = 0; t < n; ++t) {
                if (*reinterpret_cast<const uint64_t*>(blk + static_cast<uint64_t>(t) * 136ULL + 0x10) == typeHash) {
                    sProg = prog;
                    sHash = typeHash;
                    sTok = first + t;
                    return sTok;
                }
            }
        }
    }
    return 0U;
}

uint64_t ResolveStrongHandle(uint32_t handle) noexcept {
    const uint64_t blk = TlsBlockAt(g_tlsSlot);
    const uint64_t heap = blk ? Rd64(blk + 0x1470) : 0ULL;
    if (!heap) return 0ULL;
    const uint64_t slots = Rd64(heap + 0x1610);
    const uint32_t stride = Rd32(heap + 0x161C);
    if (!slots || !stride) return 0ULL;
    return Rd64(slots + static_cast<uint64_t>((handle >> 4) & 0xFFFFFFU) * stride) & 0x00FFFFFFFFFFFFFFULL;
}

} // namespace

bool SpawnVehicle(uint64_t modelKey, Vector3 pos, float heading, Vehicle* out, std::string* errOut) {
    if (!out) return false;
    *out = Vehicle{};

    // Try ViceHook's built-in spawnVehicle first.
    if (spawnVehicle(modelKey, pos, heading, out) && out->valid()) {
        return true;
    }

    // Fallback: TLS-slot auto-discovery for build 1.0.2.1.
    if (getGameVersion() != kBuild1021) {
        if (errOut) *errOut = "Unsupported game build for fallback spawner";
        return false;
    }
    const uint64_t prog = CurrentScriptProgram();
    if (!prog) {
        if (errOut) *errOut = "Script program not found in TLS";
        return false;
    }
    const uint32_t token = FindTaskToken(prog, kVehicleTaskHash);
    if (!token) {
        if (errOut) *errOut = "Vehicle task token unavailable";
        return false;
    }

    uint64_t cells[14] = {modelKey, 0, 0, 0xFFFFFFFF00000000ULL};
    std::memcpy(&cells[4], &pos, 12);
    std::memcpy(&cells[6], &heading, 4);
    cells[7] = 0x10100ULL;
    cells[10] = 0xBF80000000000000ULL;
    cells[13] = token;

    nativeInit(kCreateVehicleNative);
    for (uint64_t c : cells) nativePush64(c);
    const uint64_t task = nativeCall()[0];
    if (!IsReadable(task, 0x40)) {
        if (errOut) *errOut = "Create vehicle native returned no task";
        return false;
    }

    uint64_t holder[4] = {};
    reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kPinRva)(holder, reinterpret_cast<void*>(task));
    const uint32_t handle = static_cast<uint32_t>(holder[0]);
    if (!handle) {
        if (errOut) *errOut = "Failed to pin vehicle task";
        return false;
    }

    for (int frame = 0; frame < kMaxSpawnFrames; ++frame) {
        const uint64_t at = ResolveStrongHandle(handle);
        if (at && IsReadable(at, 0x40)) {
            const auto* q = reinterpret_cast<const uint64_t*>(at);
            if (((q[2] >> 16) & 0xFFU) == 5U) {
                const uint64_t err = q[4];
                const uint64_t a = q[5];
                const uint64_t b = q[6];
                reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kUnpinRva)(holder, nullptr);
                if (err != 0 || (a == 0 && b == 0)) {
                    if (errOut) *errOut = "Game refused vehicle spawn";
                    return false;
                }
                out->a = a;
                out->b = b;
                return true;
            }
        }
        WAIT(0);
    }

    if (errOut) *errOut = "Vehicle spawn timed out";
    return false;
}

bool GiveWeaponItem(const Ped& ped, uint32_t weaponHash, std::string* errOut) {
    if (!ped.valid() || weaponHash == 0) return false;
    if (getGameVersion() != kBuild1021) {
        if (errOut) *errOut = "Item give requires build 1.0.2.1";
        return false;
    }
    const uint64_t prog = CurrentScriptProgram();
    if (!prog) {
        if (errOut) *errOut = "Script program not found";
        return false;
    }
    const uint32_t token = FindTaskToken(prog, kVehicleTaskHash);
    if (!token) {
        if (errOut) *errOut = "Give-item report token unavailable";
        return false;
    }

    // VI_GIVE_ITEM_TO_PED_ASYNC item block (verified 1.0.2.1):
    //   +0x10 item hash, +0x18 count (1) | -1<<32, +0x24 reason "DEFAULT" (0xE4DF46D5), +0x28 fit=1.
    const uint64_t block[6] = {
        0ULL,
        0ULL,
        static_cast<uint64_t>(weaponHash),
        1ULL | (0xFFFFFFFFULL << 32),
        0xE4DF46D5ULL << 32,
        1ULL
    };
    nativeInit(kGiveItemNative);
    nativePush64(ped.a);
    nativePush64(ped.b);
    for (uint64_t c : block) nativePush64(c);
    nativePush64(0ULL);
    nativePush64(token);
    const uint64_t task = nativeCall()[0];
    if (!IsReadable(task, 0x40)) {
        if (errOut) *errOut = "Give item native returned no task";
        return false;
    }

    uint64_t holder[4] = {};
    reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kPinRva)(holder, reinterpret_cast<void*>(task));
    const uint32_t handle = static_cast<uint32_t>(holder[0]);
    if (!handle) return true;

    for (int frame = 0; frame < kMaxGiveFrames; ++frame) {
        const uint64_t at = ResolveStrongHandle(handle);
        if (at && IsReadable(at, 0x40)) {
            const uint32_t st = static_cast<uint32_t>((reinterpret_cast<const uint64_t*>(at)[2] >> 16) & 0xFFU);
            if (st >= 5U) {
                reinterpret_cast<void (*)(void*, void*)>(g_imgLo + kUnpinRva)(holder, nullptr);
                return st == 5U;
            }
        }
        WAIT(0);
    }
    return true;
}

} // namespace spawner
} // namespace gta6
