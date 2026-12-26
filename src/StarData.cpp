#include "StarData.hpp"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace gta6 {

namespace {

constexpr ColorRgba HexRgba(uint32_t rgb, float a = 1.0f) noexcept {
    return {
        static_cast<float>((rgb >> 16) & 0xFFU) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFFU) / 255.0f,
        static_cast<float>(rgb & 0xFFU) / 255.0f,
        a
    };
}

std::string_view TrimView(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string StripOuterQuotes(std::string_view s) {
    s = TrimView(s);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') {
        s.remove_prefix(1);
        s.remove_suffix(1);
    }
    return std::string(s);
}

bool ParseFloatStrict(std::string_view s, float& out) noexcept {
    s = TrimView(s);
    if (s.empty() || s.size() >= 64) return false;
    char buf[64]{};
    std::memcpy(buf, s.data(), s.size());
    char* end = nullptr;
    const float v = std::strtof(buf, &end);
    if (end == buf || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool ParseBoolValue(std::string_view s) noexcept {
    s = TrimView(s);
    return (s == "1" || s == "true" || s == "TRUE" || s == "yes" || s == "on");
}

std::string ReadEntireFileUtf8(const std::wstring& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool WriteEntireFileUtf8(const std::wstring& filePath, const std::string& content) {
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

} // namespace

const StarThemePalette& GetStarTheme(StarThemeId id) noexcept {
    static const StarThemePalette kThemes[static_cast<size_t>(StarThemeId::Count)] = {
        {
            StarThemeId::RoyalAmethyst, L"Royal Amethyst", "royal_amethyst",
            HexRgba(0xD5BBFF), HexRgba(0xFFFAFF), HexRgba(0x5421A2), HexRgba(0x9154FC),
            HexRgba(0x160F2B, 0.96f), HexRgba(0x271846, 0.96f), HexRgba(0x160F2B, 0.96f), HexRgba(0x271846, 0.96f),
            HexRgba(0x6536B5), HexRgba(0xFBF9FF), HexRgba(0x271846), HexRgba(0x160F2B),
            HexRgba(0xFBF9FF), HexRgba(0xD3C8E7), HexRgba(0x6536B5), HexRgba(0x332A4A),
            HexRgba(0x45257C), HexRgba(0x773E14), HexRgba(0xD5BBFF, 0.54f), HexRgba(0xFFCA86)
        },
        {
            StarThemeId::PearlViolet, L"Pearl Violet", "pearl_violet",
            HexRgba(0x5633A8), HexRgba(0xFFFAFF), HexRgba(0x54349E), HexRgba(0x9972DC),
            HexRgba(0xF8F6FF, 0.96f), HexRgba(0xEDE7FF, 0.96f), HexRgba(0xF8F6FF, 0.96f), HexRgba(0xEDE7FF, 0.96f),
            HexRgba(0xC8B5FF), HexRgba(0x24153E), HexRgba(0xEDE7FF), HexRgba(0xF8F6FF),
            HexRgba(0x24153E), HexRgba(0x594A71), HexRgba(0xC8B5FF), HexRgba(0x64577B),
            HexRgba(0x5633A8), HexRgba(0x773E14), HexRgba(0x5633A8, 0.54f), HexRgba(0x923609)
        },
        {
            StarThemeId::ViceSunset, L"Vice Sunset", "vice_sunset",
            HexRgba(0xFFB1CE), HexRgba(0xFFF3CA), HexRgba(0x96205F), HexRgba(0xF5498E),
            HexRgba(0x200F24, 0.96f), HexRgba(0x3B1634, 0.96f), HexRgba(0x200F24, 0.96f), HexRgba(0x3B1634, 0.96f),
            HexRgba(0x94265C), HexRgba(0xFFF8FC), HexRgba(0x3B1634), HexRgba(0x200F24),
            HexRgba(0xFFF8FC), HexRgba(0xE4C5DB), HexRgba(0x94265C), HexRgba(0x46273E),
            HexRgba(0x651940), HexRgba(0x773E14), HexRgba(0xFFB1CE, 0.54f), HexRgba(0xFFD187)
        },
        {
            StarThemeId::StarlightGold, L"Starlight Gold", "starlight_gold",
            HexRgba(0xFFDA8D), HexRgba(0xFFFCE1), HexRgba(0x574127), HexRgba(0xC28B40),
            HexRgba(0x121421, 0.96f), HexRgba(0x232333, 0.96f), HexRgba(0x121421, 0.96f), HexRgba(0x232333, 0.96f),
            HexRgba(0x705129), HexRgba(0xFFFBF4), HexRgba(0x232333), HexRgba(0x121421),
            HexRgba(0xFFFBF4), HexRgba(0xD0CFDF), HexRgba(0x705129), HexRgba(0x30313E),
            HexRgba(0x483724), HexRgba(0x773E14), HexRgba(0xFFDA8D, 0.54f), HexRgba(0xFFBE98)
        },
        {
            StarThemeId::MidnightOcean, L"Midnight Ocean", "midnight_ocean",
            HexRgba(0x89E5FF), HexRgba(0xE8FFFF), HexRgba(0x084A87), HexRgba(0x078ED9),
            HexRgba(0x07192C, 0.96f), HexRgba(0x0E2B45, 0.96f), HexRgba(0x07192C, 0.96f), HexRgba(0x0E2B45, 0.96f),
            HexRgba(0x075B90), HexRgba(0xF7FCFF), HexRgba(0x0E2B45), HexRgba(0x07192C),
            HexRgba(0xF7FCFF), HexRgba(0xBAD9ED), HexRgba(0x075B90), HexRgba(0x203A50),
            HexRgba(0x0B3E60), HexRgba(0x773E14), HexRgba(0x89E5FF, 0.54f), HexRgba(0xFFD399)
        },
        {
            StarThemeId::ObsidianCrimson, L"Obsidian Crimson", "obsidian_crimson",
            HexRgba(0xFFABB6), HexRgba(0xFFE7DE), HexRgba(0x74122C), HexRgba(0xE42346),
            HexRgba(0x140F17, 0.96f), HexRgba(0x30151F, 0.96f), HexRgba(0x140F17, 0.96f), HexRgba(0x30151F, 0.96f),
            HexRgba(0x942037), HexRgba(0xFFF7F8), HexRgba(0x30151F), HexRgba(0x140F17),
            HexRgba(0xFFF7F8), HexRgba(0xE8C8D3), HexRgba(0x942037), HexRgba(0x402331),
            HexRgba(0x5A182C), HexRgba(0x773E14), HexRgba(0xFFABB6, 0.54f), HexRgba(0xFFCC91)
        },
        {
            StarThemeId::KeroseneAmber, L"Kerosene Amber", "kerosene_amber",
            HexRgba(0xFFB347), HexRgba(0xFFD580), HexRgba(0x732D0B), HexRgba(0xFF7A18),
            HexRgba(0x0C0B0E, 0.96f), HexRgba(0x161210, 0.96f), HexRgba(0x0C0B0E, 0.96f), HexRgba(0x161210, 0.96f),
            HexRgba(0x9E4410), HexRgba(0xFFF7EC), HexRgba(0x161210), HexRgba(0x0C0B0E),
            HexRgba(0xFFF7EC), HexRgba(0xD8C3AE), HexRgba(0x9E4410), HexRgba(0x28201C),
            HexRgba(0x5C280D), HexRgba(0x773E14), HexRgba(0xFFB347, 0.54f), HexRgba(0xFF9457)
        }
    };

    const int idx = static_cast<int>(id);
    if (idx < 0 || idx >= static_cast<int>(StarThemeId::Count)) {
        return kThemes[0];
    }
    return kThemes[idx];
}

StarThemeId ParseStarThemeKey(std::string_view key) noexcept {
    key = TrimView(key);
    for (int i = 0; i < static_cast<int>(StarThemeId::Count); ++i) {
        const auto id = static_cast<StarThemeId>(i);
        if (key == GetStarTheme(id).configKey) return id;
    }
    return StarThemeId::RoyalAmethyst;
}

StarThemeId StepStarTheme(StarThemeId current, int delta) noexcept {
    const int count = static_cast<int>(StarThemeId::Count);
    int idx = (static_cast<int>(current) + delta) % count;
    if (idx < 0) idx += count;
    return static_cast<StarThemeId>(idx);
}

std::string SerializeStarSettings(const StarSettings& s) {
    char buf[512]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "# Star Mod Menu Settings\n"
        "theme=%s\n"
        "remember_options=%d\n"
        "god_mode=%d\n"
        "fov_enabled=%d\n"
        "fov_degrees=%.1f\n"
        "noclip_speed=%.1f\n"
        "partner_auto_tp=%d\n",
        GetStarTheme(s.theme).configKey,
        s.rememberOptions ? 1 : 0,
        s.savedGodMode ? 1 : 0,
        s.savedFovEnabled ? 1 : 0,
        ClampFovDegrees(s.savedFovDegrees),
        s.savedNoClipSpeedMps,
        s.savedPartnerAutoTp ? 1 : 0);
    return std::string(buf);
}

StarSettings ParseStarSettings(std::string_view text) noexcept {
    StarSettings s{};
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimView(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const std::string_view key = TrimView(line.substr(0, eq));
        const std::string_view val = TrimView(line.substr(eq + 1));

        if (key == "theme") {
            s.theme = ParseStarThemeKey(val);
        } else if (key == "remember_options") {
            s.rememberOptions = ParseBoolValue(val);
        } else if (key == "god_mode") {
            s.savedGodMode = ParseBoolValue(val);
        } else if (key == "fov_enabled") {
            s.savedFovEnabled = ParseBoolValue(val);
        } else if (key == "fov_degrees") {
            float v = 90.0f;
            if (ParseFloatStrict(val, v)) s.savedFovDegrees = ClampFovDegrees(v);
        } else if (key == "noclip_speed") {
            float v = 18.0f;
            if (ParseFloatStrict(val, v) && v >= 6.0f && v <= 60.0f) s.savedNoClipSpeedMps = v;
        } else if (key == "partner_auto_tp") {
            s.savedPartnerAutoTp = ParseBoolValue(val);
        }
    }
    return s;
}

bool SaveStarSettingsFile(const std::wstring& filePath, const StarSettings& s) {
    return WriteEntireFileUtf8(filePath, SerializeStarSettings(s));
}

StarSettings LoadStarSettingsFile(const std::wstring& filePath) {
    const std::string text = ReadEntireFileUtf8(filePath);
    if (text.empty()) return StarSettings{};
    return ParseStarSettings(text);
}

std::string SerializeBookmarks(const std::vector<SavedBookmark>& bookmarks) {
    std::string out = "# Star Saved Teleport Spots (name|x|y|z)\n";
    for (const auto& b : bookmarks) {
        std::string cleanName = b.name;
        for (char& c : cleanName) {
            if (c == '|' || c == '\r' || c == '\n') c = ' ';
        }
        char line[256]{};
        std::snprintf(
            line,
            sizeof(line),
            "%s|%.3f|%.3f|%.3f\n",
            cleanName.c_str(),
            b.position.x,
            b.position.y,
            b.position.z);
        out += line;
    }
    return out;
}

std::vector<SavedBookmark> ParseBookmarks(std::string_view text) {
    std::vector<SavedBookmark> result;
    size_t pos = 0;
    while (pos < text.size() && result.size() < 24) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimView(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;

        const size_t p1 = line.find('|');
        if (p1 == std::string_view::npos) continue;
        const size_t p2 = line.find('|', p1 + 1);
        if (p2 == std::string_view::npos) continue;
        const size_t p3 = line.find('|', p2 + 1);
        if (p3 == std::string_view::npos) continue;

        std::string name(TrimView(line.substr(0, p1)));
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (name.empty()) continue;
        if (!ParseFloatStrict(line.substr(p1 + 1, p2 - p1 - 1), x)) continue;
        if (!ParseFloatStrict(line.substr(p2 + 1, p3 - p2 - 1), y)) continue;
        if (!ParseFloatStrict(line.substr(p3 + 1), z)) continue;

        const Vec3 v{x, y, z};
        if (!IsPlausibleWorldPos(v)) continue;
        result.push_back(SavedBookmark{std::move(name), v});
    }
    return result;
}

bool SaveBookmarksFile(const std::wstring& filePath, const std::vector<SavedBookmark>& bookmarks) {
    return WriteEntireFileUtf8(filePath, SerializeBookmarks(bookmarks));
}

std::vector<SavedBookmark> LoadBookmarksFile(const std::wstring& filePath) {
    const std::string text = ReadEntireFileUtf8(filePath);
    if (text.empty()) return {};
    return ParseBookmarks(text);
}

LandmarkCatalog ParseLocationsCatalog(std::string_view text) {
    LandmarkCatalog cat{};
    std::unordered_map<std::string, size_t> regionIdxMap;

    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = TrimView(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line.front() == '#') continue;

        // Split into 10 pipe-separated columns:
        // 0:id | 1:x | 2:y | 3:z | 4:region | 5:district | 6:category | 7:flags | 8:name | 9:area
        std::string_view cols[10]{};
        int colCount = 0;
        size_t start = 0;
        while (colCount < 10) {
            const size_t sep = line.find('|', start);
            if (sep == std::string_view::npos) {
                cols[colCount++] = line.substr(start);
                break;
            }
            cols[colCount++] = line.substr(start, sep - start);
            start = sep + 1;
        }
        if (colCount < 9) continue;

        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (!ParseFloatStrict(cols[1], x) || !ParseFloatStrict(cols[2], y) ||
            !ParseFloatStrict(cols[3], z)) {
            continue;
        }
        const Vec3 worldPos{x, y, z};
        if (!IsPlausibleWorldPos(worldPos)) continue;

        LandmarkEntry entry{};
        entry.id = std::string(TrimView(cols[0]));
        entry.position = worldPos;
        entry.hasZ = (std::fabs(z) > 0.05f);
        entry.region = std::string(TrimView(cols[4]));
        entry.district = std::string(TrimView(cols[5]));
        entry.category = std::string(TrimView(cols[6]));
        const std::string_view flags = cols[7];
        entry.unconfirmed = (flags.find("unconfirmed") != std::string_view::npos) ||
                            (flags.find("may-not-exist") != std::string_view::npos);
        entry.name = StripOuterQuotes(cols[8]);
        if (colCount >= 10) {
            entry.area = StripOuterQuotes(cols[9]);
        }
        if (entry.region.empty()) entry.region = "Other";
        if (entry.district.empty()) entry.district = "General";
        if (entry.name.empty()) continue;

        size_t rIdx = 0;
        auto rIt = regionIdxMap.find(entry.region);
        if (rIt == regionIdxMap.end()) {
            rIdx = cat.regions.size();
            regionIdxMap[entry.region] = rIdx;
            cat.regions.push_back(LandmarkRegion{entry.region, {}, 0});
        } else {
            rIdx = rIt->second;
        }

        auto& region = cat.regions[rIdx];
        LandmarkDistrict* targetDistrict = nullptr;
        for (auto& d : region.districts) {
            if (d.name == entry.district) {
                targetDistrict = &d;
                break;
            }
        }
        if (targetDistrict == nullptr) {
            region.districts.push_back(LandmarkDistrict{entry.district, {}});
            targetDistrict = &region.districts.back();
        }
        targetDistrict->places.push_back(std::move(entry));
        ++region.totalPlaces;
        ++cat.totalPlaces;
    }

    // Preferred region order: Vice City, Vice Beach, Keys & Islands, Towns, Counties & Wilderness
    auto regionOrder = [](const std::string& r) -> int {
        if (r == "Vice City") return 0;
        if (r == "Vice Beach") return 1;
        if (r == "Keys & Islands") return 2;
        if (r == "Towns") return 3;
        if (r == "Counties & Wilderness") return 4;
        return 5;
    };
    std::sort(cat.regions.begin(), cat.regions.end(), [&](const LandmarkRegion& a, const LandmarkRegion& b) {
        const int oa = regionOrder(a.name);
        const int ob = regionOrder(b.name);
        if (oa != ob) return oa < ob;
        return a.name < b.name;
    });

    for (auto& r : cat.regions) {
        std::sort(r.districts.begin(), r.districts.end(),
                  [](const LandmarkDistrict& a, const LandmarkDistrict& b) { return a.name < b.name; });
        for (auto& d : r.districts) {
            std::sort(d.places.begin(), d.places.end(),
                      [](const LandmarkEntry& a, const LandmarkEntry& b) { return a.name < b.name; });
        }
    }

    return cat;
}

LandmarkCatalog LoadLocationsCatalogFile(const std::wstring& filePath) {
    const std::string text = ReadEntireFileUtf8(filePath);
    if (text.empty()) return LandmarkCatalog{};
    return ParseLocationsCatalog(text);
}

std::wstring GetExecutableDirectory() {
    wchar_t path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return L".";
    std::wstring full(path, len);
    const size_t slash = full.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? L"." : full.substr(0, slash);
}

std::wstring ResolveLocationsFilePath() {
    const std::wstring exeDir = GetExecutableDirectory();
    const std::wstring candidates[3] = {
        exeDir + L"\\data\\locations.txt",
        exeDir + L"\\..\\data\\locations.txt",
        L"data\\locations.txt"
    };
    for (const auto& c : candidates) {
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return c;
        }
    }
    return candidates[0];
}

namespace {
// Approximate upper bounds in hundredths of an em, rounded up from the
// widest advance across Segoe UI, Arial, Tahoma and Verdana, regular/bold.
// ViceHook exposes neither glyph measurement nor a scissor rectangle.
size_t Advance(unsigned char ch, TextUnits units) noexcept {
    if (units == TextUnits::Codepoints) return 1;
    static constexpr unsigned char widths[] = {
        37,42,62,91,74,133,90,35,57,57,74,91,38,50,38,72,
        74,74,74,74,74,74,74,74,74,74,48,48,91,91,91,65,
        106,81,80,76,87,72,68,85,88,57,58,81,67,100,89,89,
        77,89,82,74,71,85,80,118,80,77,72,57,72,57,91,74,
        74,70,73,62,73,70,44,73,75,36,42,70,36,111,75,72,
        73,73,52,62,48,75,68,102,70,68,63,74,67,74,91
    };
    return ch >= 32 && ch <= 126 ? widths[ch - 32] : 150;
}

// Treat malformed sequences and control characters in user-provided names
// as single-line text. A bounded snprintf may end mid-codepoint.
std::string SingleLine(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        const auto c = static_cast<unsigned char>(text.front());
        if (c < 128) {
            result += c < 32 || c == 127 ? ' ' : text.front();
            text.remove_prefix(1);
            continue;
        }
        const size_t n = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        bool valid = c >= 0xc2 && c <= 0xf4 && text.size() >= n;
        for (size_t j = 1; valid && j < n; ++j) valid = (text[j] & 0xc0) == 0x80;
        if (valid) {
            const auto b = static_cast<unsigned char>(text[1]);
            valid = !(c == 0xe0 && b < 0xa0) && !(c == 0xed && b >= 0xa0) &&
                    !(c == 0xf0 && b < 0x90) && !(c == 0xf4 && b >= 0x90);
        }
        if (!valid) {
            result += '?';
            text.remove_prefix(1);
            continue;
        }
        if (text.starts_with("\xe2\x80\xa8") || text.starts_with("\xe2\x80\xa9") ||
            text.starts_with("\xc2\x85")) result += ' ';
        else result.append(text.substr(0, n));
        text.remove_prefix(n);
    }
    return result;
}

size_t FittingBytes(std::string_view text, size_t budget, TextUnits units) {
    size_t i = 0;
    while (i < text.size()) {
        const auto c = static_cast<unsigned char>(text[i]);
        const size_t cost = Advance(c, units);
        if (cost > budget) break;
        budget -= cost;
        i += c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    }
    return i;
}
} // namespace

std::string TruncateUtf8(std::string_view text, size_t budget, TextUnits units) {
    std::string clean = SingleLine(text);
    const size_t end = FittingBytes(clean, budget, units);
    if (end == clean.size()) return clean;
    const size_t dots = 3 * Advance('.', units);
    if (budget <= dots) return clean.substr(0, end);
    clean.resize(FittingBytes(clean, budget - dots, units));
    while (!clean.empty() && clean.back() == ' ') clean.pop_back();
    clean += "...";
    return clean;
}

std::vector<std::string> WrapUtf8Lines(std::string_view text, size_t budget, size_t maxLines, TextUnits units) {
    std::vector<std::string> lines;
    if (!budget || !maxLines) return lines;
    const std::string clean = SingleLine(text);
    std::string_view rest = TrimView(clean);
    while (!rest.empty() && lines.size() < maxLines) {
        if (lines.size() + 1 == maxLines) {
            lines.push_back(TruncateUtf8(rest, budget, units));
            break;
        }
        size_t end = FittingBytes(rest, budget, units);
        if (!end) break;
        if (end < rest.size()) {
            const size_t space = rest.rfind(' ', end);
            if (space != std::string_view::npos && space > 0) end = space;
        }
        lines.emplace_back(TrimView(rest.substr(0, end)));
        rest = TrimView(rest.substr(end));
    }
    return lines;
}

} // namespace gta6
