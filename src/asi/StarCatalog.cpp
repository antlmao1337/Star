#include "StarCatalog.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace gta6 {

namespace {

inline uint64_t Rotl64(uint64_t x, int r) noexcept {
    return (x << r) | (x >> (64 - r));
}

inline uint64_t Fmix64(uint64_t k) noexcept {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    k ^= k >> 33;
    return k;
}

std::string_view TrimSv(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool ParseHexU64(std::string_view s, uint64_t& out) noexcept {
    s = TrimSv(s);
    if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
    }
    if (s.empty() || s.size() > 16) return false;
    uint64_t v = 0;
    for (char c : s) {
        uint64_t n = 0;
        if (c >= '0' && c <= '9') n = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') n = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') n = static_cast<uint64_t>(c - 'A' + 10);
        else return false;
        v = (v << 4) | n;
    }
    out = v;
    return true;
}

std::string ReadFileUtf8(const std::wstring& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string ExtractMetaField(std::string_view meta, std::string_view keyEq) {
    size_t pos = meta.find(keyEq);
    if (pos == std::string_view::npos) return {};
    pos += keyEq.size();
    size_t end = meta.find(';', pos);
    if (end == std::string_view::npos) end = meta.size();
    return std::string(TrimSv(meta.substr(pos, end - pos)));
}

} // namespace

uint32_t JoaatHash(std::string_view text) noexcept {
    uint32_t h = 0;
    for (char raw : text) {
        char c = raw;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

uint64_t MurmurModelKey(std::string_view name) noexcept {
    const std::string lower = ToLowerAscii(name);
    const auto* data = reinterpret_cast<const uint8_t*>(lower.data());
    const size_t len = lower.size();
    const size_t nblocks = len / 16;

    uint64_t h1 = 0;
    uint64_t h2 = 0;
    constexpr uint64_t c1 = 0x87c37b91114253d5ULL;
    constexpr uint64_t c2 = 0x4cf5ad432745937fULL;

    for (size_t i = 0; i < nblocks; ++i) {
        uint64_t k1 = 0, k2 = 0;
        std::memcpy(&k1, data + i * 16, 8);
        std::memcpy(&k2, data + i * 16 + 8, 8);

        k1 *= c1; k1 = Rotl64(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = Rotl64(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729ULL;

        k2 *= c2; k2 = Rotl64(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = Rotl64(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5ULL;
    }

    const uint8_t* tail = data + nblocks * 16;
    uint64_t k1 = 0;
    uint64_t k2 = 0;
    switch (len & 15U) {
    case 15: k2 ^= static_cast<uint64_t>(tail[14]) << 48; [[fallthrough]];
    case 14: k2 ^= static_cast<uint64_t>(tail[13]) << 40; [[fallthrough]];
    case 13: k2 ^= static_cast<uint64_t>(tail[12]) << 32; [[fallthrough]];
    case 12: k2 ^= static_cast<uint64_t>(tail[11]) << 24; [[fallthrough]];
    case 11: k2 ^= static_cast<uint64_t>(tail[10]) << 16; [[fallthrough]];
    case 10: k2 ^= static_cast<uint64_t>(tail[9])  << 8;  [[fallthrough]];
    case 9:  k2 ^= static_cast<uint64_t>(tail[8]);
             k2 *= c2; k2 = Rotl64(k2, 33); k2 *= c1; h2 ^= k2; [[fallthrough]];
    case 8:  k1 ^= static_cast<uint64_t>(tail[7])  << 56; [[fallthrough]];
    case 7:  k1 ^= static_cast<uint64_t>(tail[6])  << 48; [[fallthrough]];
    case 6:  k1 ^= static_cast<uint64_t>(tail[5])  << 40; [[fallthrough]];
    case 5:  k1 ^= static_cast<uint64_t>(tail[4])  << 32; [[fallthrough]];
    case 4:  k1 ^= static_cast<uint64_t>(tail[3])  << 24; [[fallthrough]];
    case 3:  k1 ^= static_cast<uint64_t>(tail[2])  << 16; [[fallthrough]];
    case 2:  k1 ^= static_cast<uint64_t>(tail[1])  << 8;  [[fallthrough]];
    case 1:  k1 ^= static_cast<uint64_t>(tail[0]);
             k1 *= c1; k1 = Rotl64(k1, 31); k1 *= c2; h1 ^= k1;
             break;
    default: break;
    }

    h1 ^= static_cast<uint64_t>(len);
    h2 ^= static_cast<uint64_t>(len);
    h1 += h2;
    h2 += h1;
    h1 = Fmix64(h1);
    h2 = Fmix64(h2);
    h1 += h2;
    return h1;
}

VehicleCatalog ParseVehiclesCatalog(std::string_view text) {
    VehicleCatalog cat{};
    std::unordered_map<std::string, size_t> catMap;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimSv(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#') continue;

        // Format: category | modelName | [optional hex key] | [optional title=...;name=...;presets=...]
        std::string_view cols[4]{};
        int colCount = 0;
        size_t start = 0;
        while (colCount < 4) {
            const size_t sep = line.find('|', start);
            if (sep == std::string_view::npos) {
                cols[colCount++] = line.substr(start);
                break;
            }
            cols[colCount++] = line.substr(start, sep - start);
            start = sep + 1;
        }
        if (colCount < 2) continue;

        const std::string category(TrimSv(cols[0]));
        const std::string modelName(TrimSv(cols[1]));
        if (category.empty() || modelName.empty()) continue;

        uint64_t key = 0;
        if (colCount >= 3 && !TrimSv(cols[2]).empty()) {
            if (!ParseHexU64(cols[2], key)) key = MurmurModelKey(modelName);
        } else {
            key = MurmurModelKey(modelName);
        }

        std::string displayName;
        if (colCount >= 4 && !TrimSv(cols[3]).empty()) {
            displayName = ExtractMetaField(cols[3], "name=");
            if (displayName.empty()) {
                displayName = ExtractMetaField(cols[3], "title=");
            }
        }
        if (displayName.empty()) {
            displayName = modelName;
            if (!displayName.empty() && displayName[0] >= 'a' && displayName[0] <= 'z') {
                displayName[0] = static_cast<char>(displayName[0] - 'a' + 'A');
            }
        }

        size_t cIdx = 0;
        auto it = catMap.find(category);
        if (it == catMap.end()) {
            cIdx = cat.categories.size();
            catMap[category] = cIdx;
            cat.categories.push_back(VehicleCategory{category, {}});
        } else {
            cIdx = it->second;
        }

        cat.categories[cIdx].vehicles.push_back(VehicleEntry{category, modelName, displayName, key});
        ++cat.totalVehicles;
    }

    return cat;
}

VehicleCatalog LoadVehiclesCatalogFile(const std::wstring& filePath) {
    const std::string text = ReadFileUtf8(filePath);
    if (text.empty()) return VehicleCatalog{};
    return ParseVehiclesCatalog(text);
}

std::vector<WeaponEntry> ParseWeaponsCatalog(std::string_view text) {
    std::vector<WeaponEntry> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimSv(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#') continue;

        std::string_view cols[4]{};
        int colCount = 0;
        size_t start = 0;
        while (colCount < 4) {
            const size_t sep = line.find('|', start);
            if (sep == std::string_view::npos) {
                cols[colCount++] = line.substr(start);
                break;
            }
            cols[colCount++] = line.substr(start, sep - start);
            start = sep + 1;
        }
        if (colCount < 2) continue;

        uint64_t hashVal = 0;
        if (!ParseHexU64(cols[0], hashVal) || hashVal == 0 || hashVal > 0xFFFFFFFFULL) {
            continue;
        }
        const std::string name(TrimSv(cols[1]));
        if (name.empty()) continue;
        std::string category = (colCount >= 3 && !TrimSv(cols[2]).empty())
                                   ? std::string(TrimSv(cols[2]))
                                   : std::string("All Weapons");

        out.push_back(WeaponEntry{static_cast<uint32_t>(hashVal), name, std::move(category)});
    }
    return out;
}

std::vector<WeaponEntry> LoadWeaponsCatalogFile(const std::wstring& filePath) {
    const std::string text = ReadFileUtf8(filePath);
    if (text.empty()) return {};
    return ParseWeaponsCatalog(text);
}

WeaponCatalog BuildWeaponCategories(const std::vector<WeaponEntry>& weapons) {
    WeaponCatalog cat{};
    std::unordered_map<std::string, size_t> catMap;
    for (const auto& w : weapons) {
        const std::string& cName = w.category.empty() ? std::string("All Weapons") : w.category;
        size_t idx = 0;
        auto it = catMap.find(cName);
        if (it == catMap.end()) {
            idx = cat.categories.size();
            catMap[cName] = idx;
            cat.categories.push_back(WeaponCategory{cName, {}});
        } else {
            idx = it->second;
        }
        cat.categories[idx].weapons.push_back(w);
        ++cat.totalWeapons;
    }
    return cat;
}

EquipmentCatalog ParseEquipmentCatalog(std::string_view text) {
    EquipmentCatalog cat{};
    std::unordered_map<std::string, size_t> catMap;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimSv(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#') continue;

        std::string_view cols[3]{};
        int colCount = 0;
        size_t start = 0;
        while (colCount < 3) {
            const size_t sep = line.find('|', start);
            if (sep == std::string_view::npos) {
                cols[colCount++] = line.substr(start);
                break;
            }
            cols[colCount++] = line.substr(start, sep - start);
            start = sep + 1;
        }
        if (colCount < 2) continue;

        uint64_t hashVal = 0;
        if (!ParseHexU64(cols[0], hashVal) || hashVal == 0 || hashVal > 0xFFFFFFFFULL) {
            continue;
        }
        const std::string name(TrimSv(cols[1]));
        if (name.empty()) continue;
        const std::string category = (colCount >= 3 && !TrimSv(cols[2]).empty())
                                         ? std::string(TrimSv(cols[2]))
                                         : std::string("Tools & Gear");

        size_t idx = 0;
        auto it = catMap.find(category);
        if (it == catMap.end()) {
            idx = cat.categories.size();
            catMap[category] = idx;
            cat.categories.push_back(EquipmentCategory{category, {}});
        } else {
            idx = it->second;
        }
        cat.categories[idx].items.push_back(EquipmentEntry{static_cast<uint32_t>(hashVal), name, category});
        ++cat.totalItems;
    }
    return cat;
}

EquipmentCatalog LoadEquipmentCatalogFile(const std::wstring& filePath) {
    const std::string text = ReadFileUtf8(filePath);
    if (text.empty()) return EquipmentCatalog{};
    return ParseEquipmentCatalog(text);
}

} // namespace gta6
