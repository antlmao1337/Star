#include "Math.hpp"
#include "StarCatalog.hpp"
#include "StarData.hpp"
#include "StarNativeEngine.hpp"

#include <Windows.h>
#include <main.h>
#include <natives.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace gta6;

HMODULE g_module = nullptr;
bool g_unloading = false;

std::wstring GetStarDataDir() {
    wchar_t path[MAX_PATH]{};
    if (g_module != nullptr && GetModuleFileNameW(g_module, path, MAX_PATH) > 0) {
        std::wstring full(path);
        const size_t slash = full.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            return full.substr(0, slash) + L"\\Star";
        }
    }
    return L"mods\\Star";
}

uint32_t PackRgba(const ColorRgba& c, float alphaScale = 1.0f) noexcept {
    auto ch = [](float v) -> uint32_t {
        if (!std::isfinite(v) || v <= 0.0f) return 0U;
        if (v >= 1.0f) return 255U;
        return static_cast<uint32_t>(v * 255.0f + 0.5f);
    };
    return (ch(c.r) << 24) | (ch(c.g) << 16) | (ch(c.b) << 8) | ch(c.a * Clamp01(alphaScale));
}

std::string WideToUtf8(const wchar_t* ws) {
    if (!ws || !*ws) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string ToUpperAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

// ---- Pending key queue (filled on keyboardHandler, consumed on script fiber) -----------------
struct PendingNav {
    bool toggleMenu = false;
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool select = false;
    bool back = false;
    bool pageUp = false;
    bool pageDown = false;
    bool anyKey = false;
};

PendingNav g_nav{};
bool g_rbHeld = false;
bool g_padHints = false;

void OnKeyEvent(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL, BOOL isUpNow) {
    if (key == VK_GAMEPAD_RIGHT_SHOULDER) {
        g_rbHeld = (isUpNow == FALSE);
        return;
    }
    if (isUpNow != FALSE) return;

    // F4 toggles Star on keyboard; RB + D-Pad Left toggles on controller.
    // VK_INSERT is intentionally ignored (and ViceHook reload_key is disabled via ViceHook.ini + setHookKey).
    if (key == VK_INSERT) return;
    // Input prompts follow the last navigation device without consuming a key.
    if (key == VK_GAMEPAD_A || key == VK_GAMEPAD_B ||
        (key >= VK_GAMEPAD_DPAD_UP && key <= VK_GAMEPAD_DPAD_RIGHT)) {
        g_padHints = true;
    } else if (key == VK_F4 || key == VK_RETURN || key == VK_BACK ||
               (key >= VK_PRIOR && key <= VK_DOWN) || (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)) {
        g_padHints = false;
    }
    if (key == VK_F4 || (g_rbHeld && key == VK_GAMEPAD_DPAD_LEFT)) {
        g_nav.toggleMenu = true;
        g_nav.anyKey = true;
        return;
    }

    switch (key) {
    case VK_UP:
    case VK_NUMPAD8:
    case VK_GAMEPAD_DPAD_UP:
        g_nav.up = true;
        g_nav.anyKey = true;
        break;
    case VK_DOWN:
    case VK_NUMPAD2:
    case VK_GAMEPAD_DPAD_DOWN:
        g_nav.down = true;
        g_nav.anyKey = true;
        break;
    case VK_LEFT:
    case VK_NUMPAD4:
    case VK_GAMEPAD_DPAD_LEFT:
        g_nav.left = true;
        g_nav.anyKey = true;
        break;
    case VK_RIGHT:
    case VK_NUMPAD6:
    case VK_GAMEPAD_DPAD_RIGHT:
        g_nav.right = true;
        g_nav.anyKey = true;
        break;
    case VK_RETURN:
    case VK_NUMPAD5:
    case VK_GAMEPAD_A:
        g_nav.select = true;
        g_nav.anyKey = true;
        break;
    case VK_BACK:
    case VK_NUMPAD0:
    case VK_GAMEPAD_B:
        g_nav.back = true;
        g_nav.anyKey = true;
        break;
    case VK_PRIOR:
        g_nav.pageUp = true;
        g_nav.anyKey = true;
        break;
    case VK_NEXT:
        g_nav.pageDown = true;
        g_nav.anyKey = true;
        break;
    default:
        break;
    }
}

// ---- Multi-page Star menu state --------------------------------------------------------------
enum class AsiPage : int {
    Main = 0,
    Player = 1,
    Camera = 2,
    Vehicles = 3,
    VehCategories = 4,
    VehModels = 5,
    Weapons = 6,
    WeaponList = 7,
    Teleport = 8,
    SavedSpots = 9,
    LocRegions = 10,
    LocDistricts = 11,
    LocPlaces = 12,
    World = 13,
    WeatherList = 14,
    Settings = 15,
    WeaponCategories = 16,
    EquipCategories = 17,
    EquipList = 18,
    SilentAim = 19,
    FightClubMma = 20,
    StatsProfile = 21,
    Bodyguards = 22,
    HandlingTuner = 23,
    StarRadio = 24,
    StarRadioTracks = 25,
    SavedWheel = 26,
    SavedWheelSlot = 27,
    SavedWheelEdit = 28,
    Sandbox = 29,
    MinimapBlips = 30
};

enum class PillKind : int {
    None = 0,
    On = 1,
    Off = 2,
    Accent = 3,
    Muted = 4,
    Submenu = 5
};

struct UiRow {
    std::string label;
    std::string pill;
    PillKind kind = PillKind::None;
    bool exp = false;
    std::string desc;
};

struct NavFrame {
    AsiPage page = AsiPage::Main;
    int sel = 0;
    int scroll = 0;
    size_t idxA = 0;
    size_t idxB = 0;
};

struct StarAsiApp {
    static constexpr int kMaxVisible = 10;
    static constexpr float kIntroSec = 2.0f;

    StarNativeEngine engine;
    StarSettings settings{};
    std::vector<SavedBookmark> bookmarks;
    LandmarkCatalog locations{};
    VehicleCatalog vehicles{};
    std::vector<WeaponEntry> allWeapons;
    std::vector<WeaponEntry> validWeapons;
    WeaponCatalog weaponCatalog{};
    EquipmentCatalog equipment{};
    bool weaponsFiltered = false;

    std::wstring dataDir;
    std::wstring settingsPath;
    std::wstring bookmarksPath;
    std::wstring loadoutsPath;

    bool menuOpen = false;
    bool introActive = true;
    float introElapsed = 0.0f;
    std::vector<NavFrame> stack;

    struct ThemeTextures {
        bool loaded = false;
        int banner = -1, intro = -1, sel = -1;
        int top = -1, mid = -1, bottom = -1, info = -1, compact = -1, thumb = -1;
        int pills[2][3] = {{-1, -1, -1}, {-1, -1, -1}};
    };
    ThemeTextures themeTex[static_cast<size_t>(StarThemeId::Count)]{};
    struct Icons {
        int categories[7] = {-1, -1, -1, -1, -1, -1, -1};
        int arrow = -1, spark = -1;
    } icons[2];
    int crest = -1, title = -1, sheen = -1, introShadow = -1, expBadge = -1;
    int fovRingTex = -1, fovRingLockedTex = -1, fovLockTex = -1;

    // Build the active list once. Only the visible window survives a transition.
    struct RowCache {
        NavFrame key{};
        std::vector<UiRow> rows;
        std::string path;
        bool dirty = true;
        int wanted = 0, hour = 0;
        bool waypoint = false, undo = false;
    } cache;
    struct PageView {
        AsiPage page = AsiPage::Main;
        int total = 0, scroll = 0, selected = 0;
        std::string breadcrumb, counter;
        std::vector<std::string> details;
        std::vector<UiRow> rows;
        float thumb = 0;
        float Height() const { return 40.0f * static_cast<float>(rows.size()); }
    };
    PageView visible, outgoing;
    float openPhase = 0, pagePhase = 1, rowPhase = 1;
    float glideFrom = 0, glide = 0, glideTo = 0, oldGlide = 0;
    bool havePage = false;
    uint32_t lastTelemetry = 0;
    char telemetry[128]{};
    bool lastFov = false;
    int lastHour = -1;
    StarThemeId activeTheme = StarThemeId::Count;
    uint32_t lastNotice = 0;
    std::vector<std::string> noticeLines;

    static int LoadArt(const std::string& name) {
        const std::string path = "Star/themes/" + name + ".png";
        const int id = createTexture(path.c_str());
        if (id < 0) logLine(("Star: missing " + path).c_str());
        return id;
    }

    void EnsureTheme(StarThemeId id) {
        if (activeTheme == id) return;
        activeTheme = id;
        auto& t = themeTex[static_cast<size_t>(id)];
        if (t.loaded) return;
        t.loaded = true;
        const std::string suffix = std::string("_") + GetStarTheme(id).configKey;
        t.banner = LoadArt("banner" + suffix);
        t.intro = LoadArt("intro" + suffix);
        t.sel = LoadArt("sel" + suffix);
        t.top = LoadArt("top" + suffix);
        t.mid = LoadArt("mid" + suffix);
        t.bottom = LoadArt("bottom" + suffix);
        t.info = LoadArt("info" + suffix);
        t.compact = LoadArt("compact" + suffix);
        t.thumb = LoadArt("thumb" + suffix);
        for (int wide = 0; wide < 2; ++wide) {
            const std::string prefix = wide ? "wide_" : "";
            t.pills[wide][0] = LoadArt(prefix + "off" + suffix);
            t.pills[wide][1] = LoadArt(prefix + "on" + suffix);
            t.pills[wide][2] = LoadArt(prefix + "action" + suffix);
        }
    }

    void LoadThemeTextures() {
        EnsureTheme(settings.theme);
        static constexpr const char* names[] = {
            "player", "camera", "vehicles", "weapons", "teleport", "world", "settings"
        };
        for (int i = 0; i < 2; ++i) {
            const std::string suffix = i ? "_ink" : "_snow";
            for (int j = 0; j < 7; ++j) icons[i].categories[j] = LoadArt(names[j] + suffix);
            icons[i].arrow = LoadArt("chevron" + suffix);
            icons[i].spark = LoadArt("spark" + suffix);
        }
        crest = LoadArt("crest");
        title = LoadArt("title");
        sheen = LoadArt("sheen");
        introShadow = LoadArt("intro_shadow");
        expBadge = LoadArt("exp_badge");
        fovRingTex = LoadArt("fov_ring");
        fovRingLockedTex = LoadArt("fov_ring_locked");
        fovLockTex = LoadArt("fov_lock");
    }

    void DisableViceHookReloadKey() {
        using SetHookKeyFn = BOOL (*)(int, int);
        if (HMODULE vh = GetModuleHandleW(L"ViceHook.dll")) {
            if (auto fn = reinterpret_cast<SetHookKeyFn>(GetProcAddress(vh, "setHookKey"))) {
                (void)fn(VH_KEY_RELOAD, 0);
            }
        }
    }

    void Init() {
        stack.clear();
        stack.push_back(NavFrame{AsiPage::Main, 0, 0, 0, 0});

        DisableViceHookReloadKey();

        dataDir = GetStarDataDir();
        CreateDirectoryW(dataDir.c_str(), nullptr);
        settingsPath = dataDir + L"\\star_settings.ini";
        bookmarksPath = dataDir + L"\\star_bookmarks.ini";
        loadoutsPath = dataDir + L"\\star_loadouts.ini";

        settings = LoadStarSettingsFile(settingsPath);
        bookmarks = LoadBookmarksFile(bookmarksPath);
        locations = LoadLocationsCatalogFile(dataDir + L"\\locations.txt");
        vehicles = LoadVehiclesCatalogFile(dataDir + L"\\vehicles.txt");
        allWeapons = LoadWeaponsCatalogFile(dataDir + L"\\weapons.txt");
        equipment = LoadEquipmentCatalogFile(dataDir + L"\\equipment.txt");
        engine.InitializeSubsystems(dataDir, &locations);
        LoadThemeTextures();

        // Apply remembered options if enabled.
        if (settings.rememberOptions) {
            engine.State().noClipSpeedMps = settings.savedNoClipSpeedMps;
            if (settings.savedGodMode) engine.SetGodMode(true);
            engine.SetFovDegrees(settings.savedFovDegrees, settings.savedFovEnabled);
        }

        char msg[128]{};
        std::snprintf(
            msg,
            sizeof(msg),
            "Star loaded (%zu vehicles, %zu landmarks) - Press F4",
            vehicles.totalVehicles,
            locations.totalPlaces);
        logLine(msg);
        logLine("Star UI 2.1 ready - cached pages and themed notices");
    }

    void EnsureValidWeaponsFiltered() {
        if (weaponsFiltered) return;
        weaponsFiltered = true;
        validWeapons.clear();
        for (const auto& w : allWeapons) {
            if (WEAPON::IS_WEAPON_VALID(w.hash) != FALSE) {
                validWeapons.push_back(w);
            }
        }
        weaponCatalog = BuildWeaponCategories(validWeapons);
    }

    void SaveSettings() {
        if (settings.rememberOptions) {
            settings.savedGodMode = engine.State().godMode;
            settings.savedFovEnabled = engine.State().fovEnabled;
            settings.savedFovDegrees = engine.State().targetFovDegrees;
            settings.savedNoClipSpeedMps = engine.State().noClipSpeedMps;
        }
        (void)SaveStarSettingsFile(settingsPath, settings);
    }

    void Push(AsiPage p, size_t a = 0, size_t b = 0) {
        stack.push_back(NavFrame{p, 0, 0, a, b});
    }

    void Pop() {
        if (stack.size() > 1) stack.pop_back();
        else menuOpen = false;
    }

    void ClampFrame(int count) {
        if (stack.empty()) return;
        NavFrame& f = stack.back();
        if (count <= 0) {
            f.sel = 0;
            f.scroll = 0;
            return;
        }
        if (f.sel < 0) f.sel = count - 1;
        if (f.sel >= count) f.sel = 0;
        if (count <= kMaxVisible) {
            f.scroll = 0;
            return;
        }
        if (f.sel < f.scroll) f.scroll = f.sel;
        else if (f.sel >= f.scroll + kMaxVisible) f.scroll = f.sel - kMaxVisible + 1;
        f.scroll = std::clamp(f.scroll, 0, count - kMaxVisible);
    }

    void BuildPage(std::string& breadcrumb, std::vector<UiRow>& rows) {
        rows.clear();
        if (stack.empty()) stack.push_back(NavFrame{AsiPage::Main, 0, 0, 0, 0});
        const NavFrame& f = stack.back();
        const StarAsiState& st = engine.State();
        char buf[128]{};

        switch (f.page) {
        case AsiPage::Main:
            breadcrumb = "STAR  >  MAIN MENU";
            rows = {
                {"Player", ">", PillKind::Submenu, false, "God Mode, Staying Alive, NoClip, Police Identity, Bodyguards, Fight Club MMA & Jason/Lucia Stats."},
                {"Camera & View", ">", PillKind::Submenu, false, "Verified Ultra-Wide vertical FOV override (45 to 130 deg) + quick presets."},
                {"Vehicles", ">", PillKind::Submenu, false, "361-vehicle Spawner, Car Handling Tuner, Star Radio, Vehicle Armor, Repair & Turbo."},
                {"Weapons", ">", PillKind::Submenu, false, "Armory, Equipment, Saved Weapons Wheel, Silent Aim & Expanded Bullet Modifiers."},
                {"Teleport", ">", PillKind::Submenu, false, "Map Waypoint with ground probe, Undo Teleport, Saved Spots, and 1,414 Leonida landmarks."},
                {"World", ">", PillKind::Submenu, false, "Sandbox Powers, Minimap Blips, Open Nearest Vault, Clock, Weather & Slow-Mo."},
                {"Settings", ">", PillKind::Submenu, false, "7 live themes (incl. Kerosene Amber), Remember Options, Replay Intro & clean Reset Star."}
            };
            break;

        case AsiPage::Player:
            breadcrumb = "STAR  >  PLAYER";
            std::snprintf(buf, sizeof(buf), "< %.0f m/s >", st.noClipSpeedMps);
            rows.push_back({"God Mode", st.godMode ? "ON" : "OFF", st.godMode ? PillKind::On : PillKind::Off, false, "Native invincibility + proofs + full health & clean wounds every frame."});
            rows.push_back({"Staying Alive (Natural God)", st.stayingAlive ? "ON" : "OFF", st.stayingAlive ? PillKind::On : PillKind::Off, false,
                            "Natural Godmode: locks Hunger/Fatigue/Dirtiness, prevents Weight, Muscle & Stat decay, and keeps health/stamina/focus topped up."});
            rows.push_back({"NoClip (Free Fly)", st.noClip ? "ON" : "OFF", st.noClip ? PillKind::On : PillKind::Off, false, "Fly freely on foot or in a vehicle (WASD, Space up, LCtrl down, LShift boost, LAlt slow)."});
            rows.push_back({"NoClip Speed", buf, PillKind::Accent, false, "Adjust NoClip base flight speed (6 to 60 m/s) with LEFT / RIGHT."});
            rows.push_back({"No Ragdoll", st.noRagdoll ? "ON" : "OFF", st.noRagdoll ? PillKind::On : PillKind::Off, false, "Prevents stumbling and ragdoll knockdowns from impacts."});
            rows.push_back({"Infinite Stamina", st.infStamina ? "ON" : "OFF", st.infStamina ? PillKind::On : PillKind::Off, false, "Zero stamina depletion and continuous stamina refill."});
            rows.push_back({"Unlimited Focus", st.unlimitedFocus ? "ON" : "OFF", st.unlimitedFocus ? PillKind::On : PillKind::Off, false, "Keeps special ability / focus bar topped up continuously."});
            std::snprintf(buf, sizeof(buf), "< %.1fx >", st.runSpeedMult);
            rows.push_back({"Run Speed", buf, st.runSpeedMult > 1.01f ? PillKind::On : PillKind::Accent, false, "Step on-foot movement rate multiplier (1.0x to 5.0x) with LEFT / RIGHT."});
            rows.push_back({"Never Wanted", st.neverWanted ? "ON" : "OFF", st.neverWanted ? PillKind::On : PillKind::Off, false, "Locks max wanted level to 0 and clears police chases continuously."});
            std::snprintf(buf, sizeof(buf), "< %d* >", st.wantedLevel);
            rows.push_back({"Wanted Level", buf, st.wantedLevel > 0 ? PillKind::Accent : PillKind::Off, false, "Set Wanted Stars (0 to 5) with LEFT / RIGHT, or press ENTER to clear."});
            rows.push_back({"Clear Police Identity", "WIPE", PillKind::Accent, false, "Erases active witnesses, police suspect/vehicle descriptions, and active law recognition."});
            rows.push_back({"Invisibility", st.invisible ? "ON" : "OFF", st.invisible ? PillKind::On : PillKind::Off, false, "Makes your character model invisible to the camera."});
            rows.push_back({"Heal & Clean Now", "HEAL", PillKind::Accent, false, "Refills health & stamina to maximum and wipes visible blood/bruises."});
            {
                const int gc = engine.Bodyguards().ActiveCount();
                std::snprintf(buf, sizeof(buf), "%d >", gc);
                rows.push_back({"Bodyguards", buf, PillKind::Submenu, false,
                                "Spawn armed bodyguard squads that protect you, ride in cars, and raid/rob banks with you."});
            }
            rows.push_back({"Fight Club MMA", st.mmaEnabled ? "ON >" : "OFF >", PillKind::Submenu, false,
                            "MMA grappling, takedowns, chokes, ground & pound, BJJ style, opponent takedowns & venue teleports."});
            rows.push_back({"Stats & Criminal Profile",
                            (st.autoCrimProfile || st.autoMaxStats) ? "HOLD >" : ">",
                            PillKind::Submenu, false,
                            "Adjust Jason & Lucia's Criminal Profile (with Auto-Hold) and max or tune Health, Stamina, Endurance, Focus, Strength, Muscle, Grit & Weight."});
            break;

        case AsiPage::Bodyguards: {
            breadcrumb = "PLAYER  >  BODYGUARDS";
            const auto& cfg = engine.Bodyguards().Config();
            const int activeGuards = engine.Bodyguards().ActiveCount();
            std::snprintf(buf, sizeof(buf), "%d / %d", activeGuards, StarBodyguards::kMaxBodyguards);
            rows.push_back({"Spawn Bodyguard (+1)", buf, PillKind::Accent, false,
                            "Spawns one armed bodyguard next to you in formation (up to 7 active)."});
            rows.push_back({"Spawn Crew (4 Guards)", "SPAWN 4", PillKind::Accent, false,
                            "Quickly fills your squad with up to 4 armed bodyguards ready for fights or heists."});
            rows.push_back({"Dismiss All Bodyguards", "CLEAR", activeGuards > 0 ? PillKind::Off : PillKind::Muted, false,
                            "Cleanly removes all active Star bodyguards."});
            rows.push_back({"Guard Preset", std::string("< ") + BodyguardModelPresetName(cfg.modelPreset) + " >",
                            PillKind::Accent, false, "Choose Tactical Crew, Partner Clone, Street Enforcer, or Security Guard."});
            rows.push_back({"Weapon Loadout", std::string("< ") + BodyguardWeaponPresetName(cfg.weaponPreset) + " >",
                            PillKind::Accent, false, "Choose Pistol, SMG, Assault Rifle, Shotgun, or Heavy Tactical loadout."});
            rows.push_back({"Combat Stance", std::string("< ") + BodyguardCombatModeName(cfg.combatMode) + " >",
                            cfg.combatMode == BodyguardCombatMode::RaidAndRob ? PillKind::On : PillKind::Accent, false,
                            "Defend Me protects you from attackers; Raid & Rob aggressively assaults guards/hostiles when you aim or fire."});
            rows.push_back({"Bodyguard God Mode", cfg.bodyguardGodMode ? "ON" : "OFF",
                            cfg.bodyguardGodMode ? PillKind::On : PillKind::Off, false,
                            "Makes your bodyguards invincible with no ragdoll so they survive heavy shootouts."});
            rows.push_back({"Heal & Rearm Squad", "HEAL", PillKind::Accent, false,
                            "Refills every bodyguard's health and re-equips their selected weapon loadout."});
            rows.push_back({"Teleport Squad to Me", "WARP", PillKind::Accent, false,
                            "Regroups all active bodyguards directly into formation around you."});
            break;
        }

        case AsiPage::FightClubMma:
            breadcrumb = "PLAYER  >  FIGHT CLUB MMA";
            rows.push_back({"MMA Combat Mode", st.mmaEnabled ? "ON" : "OFF",
                            st.mmaEnabled ? PillKind::On : PillKind::Off, false,
                            "Turns fist fights into MMA: G/M4/LB+B Clinch, T/M5/LB+A Takedown, F/LMB Ground & Pound, Hold H/LB+X Choke."});
            rows.push_back({"Active Scope",
                            std::string("< ") + StarNativeEngine::MmaScopeName(st.mmaScope) + " >",
                            PillKind::Accent, false,
                            "Use MMA moves everywhere on foot or restrict strictly to the 3 Fight Club rings."});
            rows.push_back({"Fighting Style",
                            std::string("< ") + StarNativeEngine::MmaStyleName(st.mmaStyle) + " >",
                            PillKind::Accent, false,
                            "Applies verified GTA VI brawling styles (bs_bjj, bs_lucia, bs_counter) to you and your opponent."});
            rows.push_back({"Difficulty",
                            std::string("< ") + StarNativeEngine::MmaDifficultyName(st.mmaDifficulty) + " >",
                            st.mmaDifficulty != MmaDifficulty::Normal ? PillKind::On : PillKind::Accent, false,
                            "Scales opponent HP, AI melee damage, grapple frequency, choke resistance, and ground strikes."});
            rows.push_back({"Opponent Grapples",
                            std::string("< ") + StarNativeEngine::MmaAiName(st.mmaAiGrapple) + " >",
                            st.mmaAiGrapple != MmaAiAggression::Off ? PillKind::On : PillKind::Off, false,
                            "Makes opponents actively shoot real directional clinches and takedowns on you during fights."});
            rows.push_back({"Double-Leg Takedowns", st.mmaTakedowns ? "ON" : "OFF",
                            st.mmaTakedowns ? PillKind::On : PillKind::Off, false,
                            "Press T / Mouse5 (or LB+A) to shoot a takedown, or press it mid-clinch for a Heavy Grapple Finisher."});
            rows.push_back({"Ground & Pound", st.mmaGroundPound ? "ON" : "OFF",
                            st.mmaGroundPound ? PillKind::On : PillKind::Off, false,
                            "Press F / LMB (or B on pad) over a downed opponent to pin and strike them on the canvas."});
            rows.push_back({"Choke Submissions", st.mmaChokeHolds ? "ON" : "OFF",
                            st.mmaChokeHolds ? PillKind::On : PillKind::Off, false,
                            "Hold H (or LB+X) close to an opponent to lock a choke; opponents struggle and counter if you let go."});
            rows.push_back({"Ring Anti-Stuck", st.mmaAntiStuck ? "ON" : "OFF",
                            st.mmaAntiStuck ? PillKind::On : PillKind::Off, false,
                            "Detects opponents wedged on Fight Club ropes/corners and keeps stray spectators outside the ring."});
            rows.push_back({"Jump to Fight Night (22:00)", "22:00", PillKind::Accent, false,
                            "Sets the clock to 22:00 so all three Fight Club venues open immediately."});
            rows.push_back({"TP: The Cage", "TP", PillKind::Accent, false,
                            "Teleports directly to The Cage Fight Club venue (-1169, 1236)."});
            rows.push_back({"TP: B.A.M. Backyard", "TP", PillKind::Accent, false,
                            "Teleports directly to B.A.M. Backyard Fight Club venue (-2822, -3346)."});
            rows.push_back({"TP: Under the Causeway", "TP", PillKind::Accent, false,
                            "Teleports directly to Under the Causeway Fight Club venue (306, -1510)."});
            break;

        case AsiPage::StatsProfile: {
            breadcrumb = "PLAYER  >  STATS & PROFILE";
            rows.push_back({"Target Character",
                            std::string("< ") + StarNativeEngine::ProfileTargetName(st.charTarget) + " >",
                            PillKind::Accent, false,
                            "Choose whether Criminal Profile and Stat edits apply to Both Jason & Lucia, Jason only, or Lucia only."});
            rows.push_back({"Criminal Profile",
                            std::string("< ") + StarNativeEngine::CriminalProfilePresetName(st.crimPreset) + " >",
                            PillKind::Accent, false,
                            "LEFT / RIGHT or ENTER immediately sets Professional, Hardened, Violent, Psycho, or Irredeemable using GTA VI's live thresholds."});
            {
                const int dispRank = (st.charTarget == ProfileTarget::Lucia) ? st.luciaCrimRank : st.jasonCrimRank;
                const float dispScore = st.liveCharDataValid && !st.autoCrimProfile
                    ? ((st.charTarget == ProfileTarget::Lucia) ? st.luciaCrimScore : st.jasonCrimScore)
                    : st.targetCrimScore;
                std::snprintf(buf, sizeof(buf), "< %+.0f (%s) >",
                              dispScore, StarNativeEngine::CriminalRankShortName(dispRank, dispScore));
                char descBuf[160]{};
                if (st.liveCharDataValid) {
                    std::snprintf(descBuf, sizeof(descBuf),
                                  "Fine-tune raw Criminal Profile score (+/-5 with LEFT/RIGHT). Live: Jason %+.0f (%s), Lucia %+.0f (%s).",
                                  st.jasonCrimScore, StarNativeEngine::CriminalRankShortName(st.jasonCrimRank, st.jasonCrimScore),
                                  st.luciaCrimScore, StarNativeEngine::CriminalRankShortName(st.luciaCrimRank, st.luciaCrimScore));
                } else {
                    std::snprintf(descBuf, sizeof(descBuf),
                                  "Fine-tune raw Criminal Profile score (+/-5 with LEFT/RIGHT). Positive = Professional, deep negative = Irredeemable.");
                }
                rows.push_back({"Profile Score", buf, PillKind::Accent, false, descBuf});
            }
            rows.push_back({"Auto-Hold Criminal Profile", st.autoCrimProfile ? "ON" : "OFF",
                            st.autoCrimProfile ? PillKind::On : PillKind::Off, false,
                            "Automatically holds Jason & Lucia at your chosen Criminal Profile continuously, even during free-roam chaos."});
            rows.push_back({"Max All Stats Now", "MAX", PillKind::Accent, false,
                            "Sets Health, Stamina, Endurance, Focus, Strength, Muscle & Grit to 100 (leaves Body Weight untouched)."});
            rows.push_back({"Lock Max Stats (No Decay)", st.autoMaxStats ? "ON" : "OFF",
                            st.autoMaxStats ? PillKind::On : PillKind::Off, false,
                            "Prevents GTA VI's workout decay system by automatically maintaining maxed stats at 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statHealth);
            rows.push_back({"Health / Strength Bar", buf, st.statHealth >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Primary Health/Strength fitness bar (attr 0/30, HEALTHMAX). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statStamina);
            rows.push_back({"Stamina / Cardio", buf, st.statStamina >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Max stamina & cardio bar (attr 1/31, STAMINAMAX). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statEndurance);
            rows.push_back({"Endurance / Lung", buf, st.statEndurance >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Physical endurance bar (attr 2/32, Stamina group). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statFocus);
            rows.push_back({"Focus (Special)", buf, st.statFocus >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Focus / Special Ability bar (attr 3/33, SPECIALABILITYMAX). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statStrength);
            rows.push_back({"Strength (Internal)", buf, st.statStrength >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Internal Strength attribute (attr 19, STRENGTH). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statMuscle);
            rows.push_back({"Body Muscle (Carry/Build)", buf, st.statMuscle >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Gameplay BODYMUSCLE stat (attr 29: carry encumbrance, melee/stamina scaling & MUSCLE telemetry). Does not morph the 3D body mesh."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statGrit);
            rows.push_back({"Grit", buf, st.statGrit >= 100 ? PillKind::On : PillKind::Accent, false,
                            "Physical Grit attribute (attr 20, GRIT). LEFT/RIGHT steps by 5; ENTER sets 100."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.statWeight);
            rows.push_back({"Body Weight", buf, PillKind::Accent, false,
                            "Gameplay BODYWEIGHT stat (attr 14: 0 Lean, 40 Fit, 100 Heavy). Persists via SaveAttrs; does not morph the 3D body mesh."});
            break;
        }

        case AsiPage::Camera:
            breadcrumb = "STAR  >  CAMERA & VIEW";
            if (st.fovEnabled) std::snprintf(buf, sizeof(buf), "< %.0f deg >", st.targetFovDegrees);
            else std::snprintf(buf, sizeof(buf), "OFF %.0f deg", st.targetFovDegrees);
            rows = {
                {"Ultra-Wide FOV", buf, st.fovEnabled ? PillKind::On : PillKind::Off, false, "In-process verified FocalLengthToFov patch (45 to 130 deg). ENTER toggles, LEFT/RIGHT steps 5 deg."},
                {"Preset: Standard", "55 deg", PillKind::Accent, false, "Applies 55 deg vertical FOV (~85 deg horizontal on 16:9)."},
                {"Preset: Wide", "80 deg", PillKind::Accent, false, "Applies 80 deg vertical FOV (~112 deg horizontal on 16:9)."},
                {"Preset: Ultra-Wide", "100 deg", PillKind::Accent, false, "Applies 100 deg vertical FOV (~130 deg horizontal on 16:9)."},
                {"Preset: Super Wide", "125 deg", PillKind::Accent, false, "Applies 125 deg vertical FOV (~149 deg horizontal on 16:9)."}
            };
            break;

        case AsiPage::Vehicles:
            breadcrumb = "STAR  >  VEHICLES";
            std::snprintf(buf, sizeof(buf), "%zu >", vehicles.totalVehicles);
            rows.push_back({"Vehicle Spawner", buf, PillKind::Submenu, false, "Browse and spawn 361 GTA VI vehicle models grouped by category."});
            rows.push_back({"Car Handling Tuner",
                            std::string(HandlingPresetName(engine.Handling().Tuning().preset)) + " >",
                            PillKind::Submenu, false,
                            "Tune Weight, Surface Grip, Brakes, Steering, Power, Top Speed, Ride Height, Gears & Drift/Grip/Heavy presets."});
            rows.push_back({"Star Radio (Custom)",
                            engine.Radio().Mode() != StarRadioMode::Off ? "ON >" : "OFF >",
                            PillKind::Submenu, false,
                            "Custom station for your downloaded songs in mods\\Star\\radio\\ (MP3/WAV/M4A/WMA/FLAC)."});
            rows.push_back({"Vehicle Armor", engine.Handling().IsVehicleArmorEnabled() ? "ON" : "OFF",
                            engine.Handling().IsVehicleArmorEnabled() ? PillKind::On : PillKind::Off, false,
                            "Bulletproof windows (shatter-immune), bulletproof tires, strong frame/axles, and fireproof engine/fuel tank."});
            rows.push_back({"Spawn Inside Vehicle", st.vehSpawnInside ? "ON" : "OFF", st.vehSpawnInside ? PillKind::On : PillKind::Off, false, "Automatically warps you into the driver seat when spawning a vehicle."});
            rows.push_back({"Despawn Previous", st.vehDespawnPrev ? "ON" : "OFF", st.vehDespawnPrev ? PillKind::On : PillKind::Off, false, "Deletes your previous Star-spawned vehicle before creating a new one."});
            rows.push_back({"Repair & Wash Now", "FIX", PillKind::Accent, false, "Instantly fixes body/engine damage and washes dirt off your current vehicle."});
            rows.push_back({"Indestructible Vehicle", st.vehIndestructible ? "ON" : "OFF", st.vehIndestructible ? PillKind::On : PillKind::Off, false, "Makes your current vehicle invincible with bulletproof tires."});
            rows.push_back({"Auto-Repair", st.vehAutoRepair ? "ON" : "OFF", st.vehAutoRepair ? PillKind::On : PillKind::Off, false, "Automatically repairs your vehicle whenever its health drops."});
            rows.push_back({"Seatbelt (No Ejection)", st.vehSeatbelt ? "ON" : "OFF", st.vehSeatbelt ? PillKind::On : PillKind::Off, false, "Stops you from being thrown off bikes or ejected in crashes."});
            std::snprintf(buf, sizeof(buf), "< %.0fx >", st.vehPowerMult);
            rows.push_back({"Engine Power Boost", buf, st.vehPowerMult > 1.01f ? PillKind::On : PillKind::Accent, false, "Boosts vehicle acceleration & top speed (1x to 20x) via LEFT / RIGHT."});
            rows.push_back({"Instant Turbo Push", "BOOST", PillKind::Accent, false, "Gives your current vehicle an immediate forward speed surge."});
            rows.push_back({"Flip Vehicle Upright", "FLIP", PillKind::Accent, false, "Places your vehicle cleanly back on all wheels."});
            rows.push_back({"Delete Current Vehicle", "DEL", PillKind::Off, false, "Exits and removes the vehicle you are currently inside."});
            break;

        case AsiPage::HandlingTuner: {
            breadcrumb = "VEHICLES  >  HANDLING TUNER";
            const auto& t = engine.Handling().Tuning();
            rows.push_back({"Handling Preset", std::string("< ") + HandlingPresetName(t.preset) + " >",
                            t.preset != HandlingPreset::Stock ? PillKind::On : PillKind::Accent, false,
                            "Ready-made Drift, Grip / Track, Heavy / Rammer, Super / Arcade, or Stock presets."});
            rows.push_back({"Surface Grip", std::string("< ") + SurfaceGripPresetName(t.surfaceGrip) + " >",
                            t.surfaceGrip != SurfaceGripPreset::Stock ? PillKind::On : PillKind::Accent, false,
                            "Overrides tire-to-road surface friction (Ice/Drift, Wet Street, Sport, Track Slicks, Super Glue)."});
            rows.push_back({"Drift Slip (Reduce Grip)", t.reduceGrip ? "ON" : "OFF",
                            t.reduceGrip ? PillKind::On : PillKind::Off, false,
                            "Toggles GTA VI's native reduce-grip drift flag for effortless power slides."});
            std::snprintf(buf, sizeof(buf), "< %.1fx >", t.massMult);
            rows.push_back({"Weight / Mass", buf, std::fabs(t.massMult - 1.0f) > 0.05f ? PillKind::On : PillKind::Accent, false,
                            "Scales live BaseHandling fMass (0.3x lightweight to 5.0x heavy rammer) with LEFT / RIGHT."});
            std::snprintf(buf, sizeof(buf), "< %.1fx >", t.brakeMult);
            rows.push_back({"Brakes & Handbrake", buf, std::fabs(t.brakeMult - 1.0f) > 0.05f ? PillKind::On : PillKind::Accent, false,
                            "Scales live WheelCarHandling fBrakeForce and fHandBrakeForce (0.3x to 4.0x)."});
            std::snprintf(buf, sizeof(buf), "< %.2fx >", t.steeringMult);
            rows.push_back({"Steering Angle", buf, std::fabs(t.steeringMult - 1.0f) > 0.02f ? PillKind::On : PillKind::Accent, false,
                            "Scales live WheelCarHandling fSteeringLock (0.50x to 2.00x) for sharper drift/track steering."});
            std::snprintf(buf, sizeof(buf), "< %.1fx >", t.powerMult);
            rows.push_back({"Drive Power", buf, std::fabs(t.powerMult - 1.0f) > 0.05f ? PillKind::On : PillKind::Accent, false,
                            "Scales engine torque multiplier (0.5x to 12.0x) via native cheat power."});
            std::snprintf(buf, sizeof(buf), "< %+.0f%% >", t.topSpeedPct);
            rows.push_back({"Top Speed Boost", buf, std::fabs(t.topSpeedPct) > 0.5f ? PillKind::On : PillKind::Accent, false,
                            "Adjusts top speed modifier (-50% to +100%) via MODIFY_VEHICLE_TOP_SPEED."});
            std::snprintf(buf, sizeof(buf), "< %+.2fm >", t.suspensionRaiseDelta);
            rows.push_back({"Suspension / Ride Height", buf, std::fabs(t.suspensionRaiseDelta) > 0.005f ? PillKind::On : PillKind::Accent, false,
                            "Lowers (stance) or lifts SuspensionHandling fSuspensionRaise (-0.15m to +0.25m)."});
            std::snprintf(buf, sizeof(buf), "< %+d >", t.gearDelta);
            rows.push_back({"Gears Offset", buf, t.gearDelta != 0 ? PillKind::On : PillKind::Accent, false,
                            "Adjusts Drivetrain top gear count (-2 to +4 gears, clamped 1..10)."});
            rows.push_back({"Reset Car to Stock", "RESET", PillKind::Off, false,
                            "Restores every saved stock CHandlingData value on the current vehicle."});
            break;
        }

        case AsiPage::StarRadio: {
            breadcrumb = "VEHICLES  >  STAR RADIO";
            const auto& r = engine.Radio();
            const size_t tc = r.TrackCount();
            const std::string curTrack = r.CurrentTrackName();
            rows.push_back({"Radio Mode", std::string("< ") + StarRadioModeName(r.Mode()) + " >",
                            r.Mode() != StarRadioMode::Off ? PillKind::On : PillKind::Off, false,
                            "Off, In Vehicle (auto-plays in cars, pauses on exit), or Everywhere (plays on foot too)."});
            rows.push_back({"Play / Pause", r.IsPlaying() ? "PLAYING" : (r.IsPaused() ? "PAUSED" : "STOPPED"),
                            r.IsPlaying() ? PillKind::On : PillKind::Accent, false,
                            curTrack.empty() ? "Drop MP3/WAV/M4A/WMA/FLAC songs into mods\\Star\\radio\\ and click Refresh."
                                             : ("Now Playing: " + curTrack)});
            rows.push_back({"Next Track", "NEXT", PillKind::Accent, false, "Skips forward to the next song in your Star Radio folder."});
            rows.push_back({"Previous Track", "PREV", PillKind::Accent, false, "Goes back to the previous song in your Star Radio folder."});
            std::snprintf(buf, sizeof(buf), "< %d%% >", r.VolumePercent());
            rows.push_back({"Station Volume", buf, PillKind::Accent, false, "Adjust Star Radio volume (0% to 100%) with LEFT / RIGHT."});
            rows.push_back({"Shuffle Tracks", r.Shuffle() ? "ON" : "OFF", r.Shuffle() ? PillKind::On : PillKind::Off, false,
                            "Plays songs from mods\\Star\\radio\\ in randomized order."});
            rows.push_back({"Repeat Current Track", r.RepeatOne() ? "ON" : "OFF", r.RepeatOne() ? PillKind::On : PillKind::Off, false,
                            "Loops the currently playing song continuously."});
            rows.push_back({"Mute In-Game Car Radio", st.radioAutoMuteGame ? "ON" : "OFF",
                            st.radioAutoMuteGame ? PillKind::On : PillKind::Off, false,
                            "Automatically silences GTA VI's built-in car radio whenever Star Radio is playing in a vehicle."});
            rows.push_back({"Refresh Radio Folder", "SCAN", PillKind::Accent, false,
                            "Rescans mods\\Star\\radio\\ for newly downloaded songs."});
            std::snprintf(buf, sizeof(buf), "%zu >", tc);
            rows.push_back({"Browse Tracks", buf, PillKind::Submenu, false,
                            "Pick any downloaded song in mods\\Star\\radio\\ to play immediately."});
            break;
        }

        case AsiPage::StarRadioTracks: {
            breadcrumb = "STAR RADIO  >  TRACKS";
            const auto tracks = engine.Radio().Tracks();
            const size_t curIdx = engine.Radio().CurrentTrackIndex();
            const bool playing = engine.Radio().IsPlaying();
            if (tracks.empty()) {
                rows.push_back({"No songs in mods\\Star\\radio\\", "EMPTY", PillKind::Muted, false,
                                "Place .mp3, .wav, .m4a, .wma, or .flac files into mods\\Star\\radio\\ and choose Refresh."});
            } else {
                for (size_t i = 0; i < tracks.size(); ++i) {
                    const bool isCur = playing && (i == curIdx);
                    rows.push_back({tracks[i].displayName, isCur ? "PLAYING" : "PLAY",
                                    isCur ? PillKind::On : PillKind::Accent, false,
                                    "Press ENTER to play immediately. LEFT/RIGHT page-jumps."});
                }
            }
            break;
        }

        case AsiPage::VehCategories:
            breadcrumb = "VEHICLES  >  SPAWNER";
            if (vehicles.categories.empty()) {
                rows.push_back({"No vehicles.txt found", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\vehicles.txt is present."});
            } else {
                for (const auto& c : vehicles.categories) {
                    std::snprintf(buf, sizeof(buf), "%zu >", c.vehicles.size());
                    rows.push_back({c.name, buf, PillKind::Submenu, false, "Press ENTER to browse " + c.name + " vehicles."});
                }
            }
            break;

        case AsiPage::VehModels:
            if (f.idxA < vehicles.categories.size()) {
                const auto& c = vehicles.categories[f.idxA];
                breadcrumb = "SPAWNER  >  " + ToUpperAscii(c.name);
                for (const auto& v : c.vehicles) {
                    std::snprintf(buf, sizeof(buf), "Model: %s (0x%llX). Press ENTER to spawn. LEFT/RIGHT page-jumps.",
                                  v.modelName.c_str(), static_cast<unsigned long long>(v.modelKey));
                    rows.push_back({v.displayName, "SPAWN", PillKind::Accent, false, buf});
                }
            }
            break;

        case AsiPage::Weapons:
            breadcrumb = "STAR  >  WEAPONS";
            EnsureValidWeaponsFiltered();
            std::snprintf(buf, sizeof(buf), "%zu >", validWeapons.size());
            rows.push_back({"Weapons Armory", buf, PillKind::Submenu, false, "Browse all verified GTA VI weapons, throwables & gadgets by category."});
            std::snprintf(buf, sizeof(buf), "%zu >", equipment.totalItems);
            rows.push_back({"Equipment & Gear", buf, PillKind::Submenu, false, "Give Parachute, Lockpick, Jammers, Kits, Ammo Packs, Supplies & more."});
            rows.push_back({"Saved Weapons Wheel", "5 >", PillKind::Submenu, false,
                            "Customize, save, and apply 5 persistent Weapon Wheel loadout presets to your character."});
            rows.push_back({"Silent Aim",
                            st.silentAimMode != SilentAimMode::Off
                                ? (std::string(StarNativeEngine::SilentAimPartName(st.silentAimPart)) + " >")
                                : std::string("OFF >"),
                            PillKind::Submenu, false,
                            "Redirect shots to NPCs inside an adjustable FOV cone (Head, Chest, Arms, or Legs)."});
            rows.push_back({"Refill All Ammo", "FILL", PillKind::Accent, false, "Tops up ammunition for your active and carried weapons."});
            rows.push_back({"Infinite Clip (No Reload)", st.infAmmoClip ? "ON" : "OFF", st.infAmmoClip ? PillKind::On : PillKind::Off, false, "Disables magazine consumption so you never need to reload."});
            rows.push_back({"Bullet Modifiers", std::string("< ") + StarNativeEngine::ImpactModeName(st.impactMode) + " >",
                            st.impactMode != ImpactGunMode::Off ? PillKind::On : PillKind::Off, false,
                            "Explosive, Incendiary, Fire Pool, Shock/EMP, Ragdoll Launch, One-Shot Kill, Heal Shot, Teleport, Delete & Force bullets."});
            break;

        case AsiPage::SavedWheel: {
            breadcrumb = "WEAPONS  >  SAVED WHEEL";
            for (size_t i = 0; i < kLoadoutSlotCount; ++i) {
                const auto& slot = engine.Loadouts().Slot(i);
                std::snprintf(buf, sizeof(buf), "%zu >", slot.weapons.size());
                rows.push_back({slot.name, buf, PillKind::Submenu, false,
                                "Press ENTER to apply, capture, or customize weapons in " + slot.name + " (saved to star_loadouts.ini)."});
            }
            break;
        }

        case AsiPage::SavedWheelSlot: {
            const size_t slotIdx = (f.idxA < kLoadoutSlotCount) ? f.idxA : 0;
            const auto& slot = engine.Loadouts().Slot(slotIdx);
            breadcrumb = "SAVED WHEEL  >  " + ToUpperAscii(slot.name);
            std::snprintf(buf, sizeof(buf), "%zu GUNS", slot.weapons.size());
            rows.push_back({"Apply Preset to Character", buf, slot.weapons.empty() ? PillKind::Muted : PillKind::On, false,
                            "Replaces your character's weapon wheel with the saved weapons in this preset and refills ammo."});
            rows.push_back({"Capture Current Wheel", "SAVE", PillKind::Accent, false,
                            "Snapshots every weapon currently on your character's wheel into this preset slot."});
            rows.push_back({"Customize Weapons in Slot", "EDIT >", PillKind::Submenu, false,
                            "Toggle individual weapons from the Armory ON or OFF inside this preset (max 16)."});
            for (int ti = 0; ti < LoadoutBuiltInTemplateCount(); ++ti) {
                rows.push_back({std::string("Template: ") + LoadoutBuiltInTemplateName(ti), "LOAD", PillKind::Accent, false,
                                "Populates this slot with the built-in " + std::string(LoadoutBuiltInTemplateName(ti)) + " preset."});
            }
            rows.push_back({"Clear Slot", "CLEAR", PillKind::Off, false, "Removes all saved weapons from this preset slot."});
            break;
        }

        case AsiPage::SavedWheelEdit: {
            EnsureValidWeaponsFiltered();
            const size_t slotIdx = (f.idxA < kLoadoutSlotCount) ? f.idxA : 0;
            const auto& slot = engine.Loadouts().Slot(slotIdx);
            breadcrumb = "EDIT SLOT  >  " + ToUpperAscii(slot.name);
            if (validWeapons.empty()) {
                rows.push_back({"No weapons loaded", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\weapons.txt is present."});
            } else {
                for (const auto& w : validWeapons) {
                    const bool inSlot = engine.Loadouts().SlotContainsWeapon(slotIdx, w.hash);
                    rows.push_back({w.name, inSlot ? "IN" : "ADD", inSlot ? PillKind::On : PillKind::Off, false,
                                    "Press ENTER to toggle in preset (" + std::to_string(slot.weapons.size()) + "/16). LEFT/RIGHT page-jumps."});
                }
            }
            break;
        }

        case AsiPage::WeaponCategories:
            breadcrumb = "WEAPONS  >  ARMORY";
            EnsureValidWeaponsFiltered();
            if (validWeapons.empty()) {
                rows.push_back({"No valid weapons found", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\weapons.txt is present."});
            } else {
                std::snprintf(buf, sizeof(buf), "%zu >", validWeapons.size());
                rows.push_back({"All Weapons", buf, PillKind::Submenu, false, "Browse every valid weapon in a single list."});
                for (const auto& c : weaponCatalog.categories) {
                    std::snprintf(buf, sizeof(buf), "%zu >", c.weapons.size());
                    rows.push_back({c.name, buf, PillKind::Submenu, false, "Press ENTER to browse " + c.name + "."});
                }
            }
            break;

        case AsiPage::WeaponList:
            EnsureValidWeaponsFiltered();
            if (f.idxA == 0) {
                breadcrumb = "ARMORY  >  ALL WEAPONS";
                if (validWeapons.empty()) {
                    rows.push_back({"No valid weapons found", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\weapons.txt is present."});
                } else {
                    for (const auto& w : validWeapons) {
                        std::snprintf(buf, sizeof(buf), "%s | Hash 0x%08X. ENTER equips. LEFT/RIGHT page-jumps.",
                                      w.category.c_str(), w.hash);
                        rows.push_back({w.name, "GIVE", PillKind::Accent, false, buf});
                    }
                }
            } else if ((f.idxA - 1) < weaponCatalog.categories.size()) {
                const auto& c = weaponCatalog.categories[f.idxA - 1];
                breadcrumb = "ARMORY  >  " + ToUpperAscii(c.name);
                for (const auto& w : c.weapons) {
                    std::snprintf(buf, sizeof(buf), "Hash 0x%08X. Press ENTER to add & equip. LEFT/RIGHT page-jumps.", w.hash);
                    rows.push_back({w.name, "GIVE", PillKind::Accent, false, buf});
                }
            }
            break;

        case AsiPage::EquipCategories:
            breadcrumb = "WEAPONS  >  EQUIPMENT & GEAR";
            if (equipment.categories.empty()) {
                rows.push_back({"No equipment.txt found", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\equipment.txt is present."});
            } else {
                for (const auto& c : equipment.categories) {
                    std::snprintf(buf, sizeof(buf), "%zu >", c.items.size());
                    rows.push_back({c.name, buf, PillKind::Submenu, false, "Press ENTER to browse " + c.name + " items."});
                }
            }
            break;

        case AsiPage::EquipList:
            if (f.idxA < equipment.categories.size()) {
                const auto& c = equipment.categories[f.idxA];
                breadcrumb = "EQUIPMENT  >  " + ToUpperAscii(c.name);
                for (const auto& it : c.items) {
                    std::snprintf(buf, sizeof(buf), "Item hash 0x%08X. Press ENTER to add to inventory. LEFT/RIGHT page-jumps.", it.hash);
                    rows.push_back({it.name, "GIVE", PillKind::Accent, false, buf});
                }
            }
            break;

        case AsiPage::SilentAim:
            breadcrumb = "WEAPONS  >  SILENT AIM";
            rows.push_back({"Silent Aim Mode",
                            std::string("< ") + StarNativeEngine::SilentAimModeName(st.silentAimMode) + " >",
                            st.silentAimMode != SilentAimMode::Off ? PillKind::On : PillKind::Off, false,
                            "Bullet fires a real bullet to the target bone when you shoot; Direct Hit applies damage instantly."});
            rows.push_back({"Target Hitbox",
                            std::string("< ") + StarNativeEngine::SilentAimPartName(st.silentAimPart) + " >",
                            PillKind::Accent, false,
                            "Choose Head (2x dmg), Chest, Arms (nearest L/R arm), or Legs (nearest L/R leg) with LEFT / RIGHT."});
            std::snprintf(buf, sizeof(buf), "< %.0f deg >", st.silentAimFovDeg);
            rows.push_back({"FOV Cone", buf, PillKind::Accent, false,
                            "Adjust the bullet search cone around your crosshair (3 to 45 degrees) with LEFT / RIGHT."});
            rows.push_back({"Target Filter",
                            std::string("< ") + StarNativeEngine::SilentAimFilterName(st.silentAimFilter) + " >",
                            PillKind::Accent, false,
                            "All NPCs locks any living human ped in FOV; Hostile Only locks enemies actively fighting you."});
            std::snprintf(buf, sizeof(buf), "< %.0f m >", st.silentAimMaxDist);
            rows.push_back({"Max Distance", buf, PillKind::Accent, false,
                            "Maximum range to acquire Silent Aim targets (25 to 250 m) with LEFT / RIGHT."});
            std::snprintf(buf, sizeof(buf), "< %d >", st.silentAimDamage);
            rows.push_back({"Base Damage", buf, PillKind::Accent, false,
                            "Base damage per shot (Head deals 2x, Arms & Legs deal 0.75x). Step with LEFT / RIGHT."});
            rows.push_back({"Line-of-Sight Check", st.silentAimLos ? "ON" : "OFF",
                            st.silentAimLos ? PillKind::On : PillKind::Off, false,
                            "Only lock onto NPCs visible from your camera (prevents locking through walls)."});
            rows.push_back({"Show FOV Circle", st.silentAimShowFov ? "ON" : "OFF",
                            st.silentAimShowFov ? PillKind::On : PillKind::Off, false,
                            "Draws a smooth ring around your crosshair matching the active Silent Aim FOV while holding a gun."});
            rows.push_back({"Show Lock Reticle", st.silentAimShowLock ? "ON" : "OFF",
                            st.silentAimShowLock ? PillKind::On : PillKind::Off, false,
                            "Draws a reticle directly on the locked NPC body part (Head, Chest, Arm, or Leg)."});
            break;

        case AsiPage::Teleport:
            breadcrumb = "STAR  >  TELEPORT";
            std::snprintf(buf, sizeof(buf), "%zu >", bookmarks.size());
            rows.push_back({"Map Waypoint", st.waypointActive ? "READY" : "NO MARK",
                            st.waypointActive ? PillKind::Accent : PillKind::Muted, false,
                            "Teleports you (and your vehicle) to your map marker with live ground-Z probing."});
            rows.push_back({"Undo Last Teleport", st.canUndoTeleport ? "UNDO" : "NONE",
                            st.canUndoTeleport ? PillKind::Accent : PillKind::Muted, false,
                            "Snaps back to the exact coordinates you teleported from."});
            rows.push_back({"Saved Spots", buf, PillKind::Submenu, false, "Save custom positions to mods\\Star\\star_bookmarks.ini."});
            std::snprintf(buf, sizeof(buf), "%zu >", locations.totalPlaces);
            rows.push_back({"Locations (Leonida)", buf, PillKind::Submenu, false, "Browse 1,414 named GTA VI landmarks by Region & District (CC BY 4.0)."} );
            break;

        case AsiPage::SavedSpots:
            breadcrumb = "TELEPORT  >  SAVED SPOTS";
            rows.push_back({"Save Current Position", "SAVE", PillKind::Accent, false, "Saves your live coordinates to star_bookmarks.ini."});
            if (!bookmarks.empty()) {
                rows.push_back({"Delete Last Saved Spot", "DEL", PillKind::Off, false, "Removes the most recently saved bookmark."});
                for (const auto& bm : bookmarks) {
                    std::snprintf(buf, sizeof(buf), "(%.1f, %.1f, %.1f) - Press ENTER to teleport here.",
                                  bm.position.x, bm.position.y, bm.position.z);
                    rows.push_back({bm.name, "TP", PillKind::Accent, false, buf});
                }
            }
            break;

        case AsiPage::LocRegions:
            breadcrumb = "TELEPORT  >  LOCATIONS";
            if (locations.regions.empty()) {
                rows.push_back({"No locations.txt found", "N/A", PillKind::Muted, false, "Ensure mods\\Star\\locations.txt is present."});
            } else {
                for (const auto& r : locations.regions) {
                    std::snprintf(buf, sizeof(buf), "%zu >", r.totalPlaces);
                    rows.push_back({r.name, buf, PillKind::Submenu, false, "Browse districts in " + r.name + "."});
                }
            }
            break;

        case AsiPage::LocDistricts:
            if (f.idxA < locations.regions.size()) {
                const auto& r = locations.regions[f.idxA];
                breadcrumb = "LOCATIONS  >  " + ToUpperAscii(r.name);
                for (const auto& d : r.districts) {
                    std::snprintf(buf, sizeof(buf), "%zu >", d.places.size());
                    rows.push_back({d.name, buf, PillKind::Submenu, false, "Browse landmarks in " + d.name + ". LEFT/RIGHT page-jumps."});
                }
            }
            break;

        case AsiPage::LocPlaces:
            if (f.idxA < locations.regions.size() && f.idxB < locations.regions[f.idxA].districts.size()) {
                const auto& d = locations.regions[f.idxA].districts[f.idxB];
                breadcrumb = "LOCATIONS  >  " + ToUpperAscii(d.name);
                for (const auto& p : d.places) {
                    std::snprintf(buf, sizeof(buf), "%s (%.0f, %.0f). Probes ground Z automatically.",
                                  p.area.empty() ? p.category.c_str() : p.area.c_str(), p.position.x, p.position.y);
                    rows.push_back({p.name, "TP", PillKind::Accent, p.unconfirmed, buf});
                }
            }
            break;

        case AsiPage::World:
            breadcrumb = "STAR  >  WORLD";
            rows.push_back({"Sandbox Powers", engine.Sandbox().AnyActive() ? "ON >" : ">", PillKind::Submenu, false,
                            "Tornado Spawner, Black Hole, Vehicle Gun, Super Punch, Meteor Shower & Telekinesis."});
            {
                const size_t bc = engine.Blips().ActiveBlipCount();
                std::snprintf(buf, sizeof(buf), "%zu >", bc);
                rows.push_back({"Minimap Blips", buf, PillKind::Submenu, false,
                                "Toggle map blips for Fight Clubs, Banks & Vaults, Airports, Gun Shops & Vice Landmarks."});
            }
            rows.push_back({"Open Nearest Vault", "OPEN", PillKind::Accent, false,
                            "Removes key/lock restrictions and opens the closest vault or locked door within 25m."});
            std::snprintf(buf, sizeof(buf), "< %02d:00 >", st.clockHour);
            rows.push_back({"Time of Day (Hour)", buf, PillKind::Accent, false, "Step the clock backward/forward by 1 hour with LEFT / RIGHT."});
            rows.push_back({"Pause Clock", st.pauseClock ? "ON" : "OFF", st.pauseClock ? PillKind::On : PillKind::Off, false, "Freezes the in-game time of day."});
            rows.push_back({"Preset: Sunrise (06:30)", "SET", PillKind::Accent, false, "Sets the sky to golden Vice City sunrise."});
            rows.push_back({"Preset: Noon (12:00)", "SET", PillKind::Accent, false, "Sets the clock to bright midday."});
            rows.push_back({"Preset: Vice Sunset (19:00)", "SET", PillKind::Accent, false, "Sets the sky to neon Vice sunset."});
            rows.push_back({"Preset: Midnight (00:00)", "SET", PillKind::Accent, false, "Sets the clock to midnight."});
            rows.push_back({"Weather Presets", "16 >", PillKind::Submenu, false, "Force any GTA VI weather type persistently or restore dynamic weather."});
            std::snprintf(buf, sizeof(buf), "< %.0f%% >", st.timeScale * 100.0f);
            rows.push_back({"Game Speed (Slow-Mo)", buf, st.timeScale < 0.99f ? PillKind::On : PillKind::Accent, false, "Step world time scale (100% down to 10%) with LEFT / RIGHT."});
            rows.push_back({"Clear Nearby Area", "CLEAR", PillKind::Accent, false, "Clears nearby traffic, debris, and peds within 85 meters."});
            break;

        case AsiPage::Sandbox: {
            breadcrumb = "WORLD  >  SANDBOX";
            const auto& sb = engine.Sandbox();
            rows.push_back({"Tornado Spawner", sb.tornadoActive ? "ACTIVE" : "OFF",
                            sb.tornadoActive ? PillKind::On : PillKind::Off, false,
                            "Spawns a roaming swirling vortex ahead of you that lifts nearby vehicles and peds."});
            std::snprintf(buf, sizeof(buf), "< %.0f >", sb.tornadoStrength);
            rows.push_back({"Tornado Strength", buf, PillKind::Accent, false, "Adjust vortex pull & lift force with LEFT / RIGHT."});
            rows.push_back({"Black Hole", sb.blackHoleActive ? "ACTIVE" : "OFF",
                            sb.blackHoleActive ? PillKind::On : PillKind::Off, false,
                            "Spawns a floating singularity that sucks nearby vehicles and peds into orbit."});
            rows.push_back({"Black Hole Shockwave", "BLAST", sb.blackHoleActive ? PillKind::Accent : PillKind::Muted, false,
                            "Detonates the active Black Hole outward, blasting every captured entity away."});
            rows.push_back({"Vehicle Gun", sb.vehicleGunActive ? "ON" : "OFF",
                            sb.vehicleGunActive ? PillKind::On : PillKind::Off, false,
                            "Firing any gun launches vehicles forward from your barrel (8-vehicle ring buffer)."});
            rows.push_back({"Vehicle Gun Model", std::string("< ") + sb.CurrentVehicleGunLabel() + " >",
                            PillKind::Accent, false, "Cycle 9 fun vehicle gun models (Banshee, Tempesta, Emerus, Bus, Tank, Caddy...) with LEFT / RIGHT."});
            rows.push_back({"Super Punch", sb.superPunchActive ? "ON" : "OFF",
                            sb.superPunchActive ? PillKind::On : PillKind::Off, false,
                            "Unarmed and melee hits send targets flying with massive ragdoll knockback."});
            rows.push_back({"Meteor Shower", sb.meteorShowerActive ? "ON" : "OFF",
                            sb.meteorShowerActive ? PillKind::On : PillKind::Off, false,
                            "Rains fiery meteor strikes around your position (safe 10m inner deadzone)."});
            rows.push_back({"Meteor Intensity", std::string("< ") + sb.MeteorIntensityLabel() + " >",
                            PillKind::Accent, false, "Cycle Light, Heavy, or Apocalypse meteor strike cadence with LEFT / RIGHT."});
            rows.push_back({"Telekinesis", sb.telekinesisActive ? "ON" : "OFF",
                            sb.telekinesisActive ? PillKind::On : PillKind::Off, false,
                            "Aim & press E / RMB (or RB+Y) to grab & levitate vehicles/peds, Q/R to pull/push, LMB/F to throw!"});
            rows.push_back({"Clear All Sandbox", "STOP ALL", PillKind::Off, false,
                            "Disables all active Sandbox powers and deletes spawned Vehicle Gun cars."});
            break;
        }

        case AsiPage::MinimapBlips: {
            breadcrumb = "WORLD  >  MINIMAP BLIPS";
            const auto& bl = engine.Blips();
            for (int ci = 0; ci < static_cast<int>(BlipCategory::Count); ++ci) {
                const auto cat = static_cast<BlipCategory>(ci);
                const bool on = bl.IsCategoryEnabled(cat);
                const size_t cnt = on ? bl.ActiveBlipCount(cat) : bl.PlannedPoints(cat).size();
                std::snprintf(buf, sizeof(buf), "%s (%zu)", on ? "ON" : "OFF", cnt);
                rows.push_back({BlipCategoryName(cat), buf, on ? PillKind::On : PillKind::Off, false,
                                std::string("Toggle map & minimap blips for ") + BlipCategoryName(cat) + " (capped cleanly at 64 total)."});
            }
            rows.push_back({"Enable All Blip Categories", "ALL ON", PillKind::Accent, false,
                            "Places blips for all 5 POI categories across Leonida."});
            rows.push_back({"Clear All Minimap Blips", "CLEAR", bl.ActiveBlipCount() > 0 ? PillKind::Off : PillKind::Muted, false,
                            "Removes every Star minimap blip cleanly with zero leaked handles."});
            break;
        }

        case AsiPage::WeatherList:
            breadcrumb = "WORLD  >  WEATHER";
            rows.push_back({"Back to Dynamic Cycle", st.weatherIdx < 0 ? "ACTIVE" : "RESET",
                            st.weatherIdx < 0 ? PillKind::On : PillKind::Accent, false,
                            "Hands weather control back to the game's natural cycle."});
            {
                const auto& presets = StarNativeEngine::WeatherPresets();
                for (int i = 0; i < static_cast<int>(presets.size()); ++i) {
                    const bool active = (st.weatherIdx == i);
                    rows.push_back({presets[static_cast<size_t>(i)].label, active ? "ON" : "SET",
                                    active ? PillKind::On : PillKind::Accent, false,
                                    std::string("Applies persistent GTA VI weather: ") + presets[static_cast<size_t>(i)].id});
                }
            }
            break;

        case AsiPage::Settings: {
            breadcrumb = "STAR  >  SETTINGS";
            const auto& pal = GetStarTheme(settings.theme);
            const std::string themeLabel = "< " + WideToUtf8(pal.displayName) + " >";
            rows = {
                {"Theme", themeLabel, PillKind::Accent, false, "Use Left or Right to preview all seven themes (including Kerosene Amber). Saved automatically."},
                {"Remember Options", settings.rememberOptions ? "ON" : "OFF", settings.rememberOptions ? PillKind::On : PillKind::Off, false,
                 "Saves theme, God Mode, FOV, and NoClip speed to mods\\Star\\star_settings.ini."},
                {"Replay Startup Intro", "PLAY", PillKind::Accent, false, "Replays the smooth Star startup animation right now."},
                {"Reset Star", "RESET", PillKind::Off, false, "Cleanly restores all native flags & memory patches and resets Star to defaults."}
            };
            break;
        }
        }
    }

    void HandleNav(const PendingNav& nav) {
        if (introActive) {
            if (nav.anyKey) {
                introActive = false;
                if (nav.toggleMenu) menuOpen = true;
            }
            return;
        }

        if (nav.toggleMenu) {
            menuOpen = !menuOpen;
            return;
        }
        if (!menuOpen || !nav.anyKey) return;

        if (nav.back) {
            Pop();
            return;
        }

        const int count = havePage && !stack.empty() && visible.page == stack.back().page
                              ? visible.total : RefreshRows();
        ClampFrame(count);
        if (stack.empty()) return;
        NavFrame& f = stack.back();

        if (count > 0) {
            if (nav.up) { f.sel = (f.sel + count - 1) % count; ClampFrame(count); }
            if (nav.down) { f.sel = (f.sel + 1) % count; ClampFrame(count); }
            if (nav.pageUp) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            if (nav.pageDown) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
        }

        const int sel = f.sel;
        const bool L = nav.left;
        const bool R = nav.right;
        const bool A = nav.select;
        if (!A && !L && !R) return;
        // Browsing a long catalog never changes the list itself.
        if (f.page == AsiPage::Player || f.page == AsiPage::Bodyguards ||
            f.page == AsiPage::Camera || f.page == AsiPage::Vehicles ||
            f.page == AsiPage::HandlingTuner || f.page == AsiPage::StarRadio ||
            f.page == AsiPage::StarRadioTracks || f.page == AsiPage::Weapons ||
            f.page == AsiPage::SavedWheel || f.page == AsiPage::SavedWheelSlot ||
            f.page == AsiPage::SavedWheelEdit || f.page == AsiPage::SilentAim ||
            f.page == AsiPage::FightClubMma || f.page == AsiPage::StatsProfile ||
            f.page == AsiPage::SavedSpots || f.page == AsiPage::World ||
            f.page == AsiPage::Sandbox || f.page == AsiPage::MinimapBlips ||
            f.page == AsiPage::WeatherList || f.page == AsiPage::Settings)
            cache.dirty = true;
        StarAsiState& st = engine.State();

        switch (f.page) {
        case AsiPage::Main:
            if (A) {
                static constexpr AsiPage kTargets[7] = {
                    AsiPage::Player, AsiPage::Camera, AsiPage::Vehicles,
                    AsiPage::Weapons, AsiPage::Teleport, AsiPage::World, AsiPage::Settings
                };
                if (sel >= 0 && sel < 7) Push(kTargets[sel]);
            }
            break;

        case AsiPage::Player:
            if (sel == 0 && A) { engine.SetGodMode(!st.godMode); SaveSettings(); }
            else if (sel == 1 && A) { engine.SetStayingAlive(!st.stayingAlive); }
            else if (sel == 2 && A) { engine.SetNoClip(!st.noClip); }
            else if (sel == 3 && (L || R)) { engine.AdjustNoClipSpeed(L ? -4.0f : +4.0f); SaveSettings(); }
            else if (sel == 4 && A) { engine.SetNoRagdoll(!st.noRagdoll); }
            else if (sel == 5 && A) { engine.SetInfStamina(!st.infStamina); }
            else if (sel == 6 && A) { engine.SetUnlimitedFocus(!st.unlimitedFocus); }
            else if (sel == 7 && (L || R)) { engine.AdjustRunSpeed(L ? -0.5f : +0.5f); }
            else if (sel == 8 && A) { engine.SetNeverWanted(!st.neverWanted); }
            else if (sel == 9) {
                if (A) engine.ClearWantedNow();
                else if (L) engine.SetWantedStars(st.wantedLevel - 1);
                else if (R) engine.SetWantedStars(st.wantedLevel + 1);
            }
            else if (sel == 10 && A) { engine.ClearPoliceIdentityNow(); }
            else if (sel == 11 && A) { engine.SetInvisible(!st.invisible); }
            else if (sel == 12 && A) { engine.HealAndCleanNow(); }
            else if (sel == 13 && A) { Push(AsiPage::Bodyguards); }
            else if (sel == 14 && A) { Push(AsiPage::FightClubMma); }
            else if (sel == 15 && A) { engine.RefreshCharacterTelemetry(); Push(AsiPage::StatsProfile); }
            break;

        case AsiPage::Bodyguards: {
            std::string msg;
            if (sel == 0 && A) {
                const bool ok = engine.Bodyguards().SpawnBodyguard(&msg);
                if (!msg.empty()) engine.SetBanner(msg, ok);
            } else if (sel == 1 && A) {
                const int n = engine.Bodyguards().SpawnSquad(4, &msg);
                if (!msg.empty()) engine.SetBanner(msg, n > 0);
            } else if (sel == 2 && A) {
                engine.Bodyguards().DismissAll(&msg);
                if (!msg.empty()) engine.SetBanner(msg, true);
            } else if (sel == 3 && (A || L || R)) {
                engine.Bodyguards().StepModelPreset(L ? -1 : +1);
                engine.SetBanner(std::string("Guard Preset: ") + BodyguardModelPresetName(engine.Bodyguards().Config().modelPreset));
            } else if (sel == 4 && (A || L || R)) {
                engine.Bodyguards().StepWeaponPreset(L ? -1 : +1);
                engine.SetBanner(std::string("Guard Loadout: ") + BodyguardWeaponPresetName(engine.Bodyguards().Config().weaponPreset));
            } else if (sel == 5 && (A || L || R)) {
                engine.Bodyguards().StepCombatMode(L ? -1 : +1);
                engine.SetBanner(std::string("Guard Stance: ") + BodyguardCombatModeName(engine.Bodyguards().Config().combatMode));
            } else if (sel == 6 && (A || L || R)) {
                const bool on = !engine.Bodyguards().Config().bodyguardGodMode;
                engine.Bodyguards().SetGodMode(on);
                engine.SetToggle("Bodyguard God Mode", on);
            } else if (sel == 7 && A) {
                const int n = engine.Bodyguards().HealAndRearmAll(&msg);
                if (!msg.empty()) engine.SetBanner(msg, n > 0);
            } else if (sel == 8 && A) {
                const int n = engine.Bodyguards().TeleportAllToPlayer(&msg);
                if (!msg.empty()) engine.SetBanner(msg, n > 0);
            }
            break;
        }

        case AsiPage::FightClubMma:
            if (sel == 0 && (A || L || R)) engine.SetMmaEnabled(!st.mmaEnabled);
            else if (sel == 1 && (A || L || R)) engine.StepMmaScope(L ? -1 : +1);
            else if (sel == 2 && (A || L || R)) engine.StepMmaStyle(L ? -1 : +1);
            else if (sel == 3 && (A || L || R)) engine.StepMmaDifficulty(L ? -1 : +1);
            else if (sel == 4 && (A || L || R)) engine.StepMmaAiGrapple(L ? -1 : +1);
            else if (sel == 5 && (A || L || R)) engine.SetMmaTakedowns(!st.mmaTakedowns);
            else if (sel == 6 && (A || L || R)) engine.SetMmaGroundPound(!st.mmaGroundPound);
            else if (sel == 7 && (A || L || R)) engine.SetMmaChokeHolds(!st.mmaChokeHolds);
            else if (sel == 8 && (A || L || R)) engine.SetMmaAntiStuck(!st.mmaAntiStuck);
            else if (sel == 9 && A) engine.SetClockPreset(22, 0, "Fight Night");
            else if (sel == 10 && A) (void)engine.TeleportToCoords({-1169.4f, 1236.3f, 4.185f}, true, "The Cage", true);
            else if (sel == 11 && A) (void)engine.TeleportToCoords({-2822.0f, -3345.5f, 5.4f}, true, "B.A.M. Backyard", true);
            else if (sel == 12 && A) (void)engine.TeleportToCoords({305.6f, -1510.1f, 1.4f}, true, "Under the Causeway", true);
            break;

        case AsiPage::StatsProfile:
            if (sel == 0 && (A || L || R)) engine.StepCharTarget(L ? -1 : +1);
            else if (sel == 1) {
                if (L || R) engine.StepCriminalProfilePreset(L ? -1 : +1);
                else if (A) engine.ApplyCriminalProfilePresetNow();
            }
            else if (sel == 2) {
                if (L || R) engine.AdjustCriminalProfileScore(L ? -5.0f : +5.0f);
                else if (A) engine.ApplyCriminalProfilePresetNow();
            }
            else if (sel == 3 && (A || L || R)) engine.SetAutoCriminalProfile(!st.autoCrimProfile);
            else if (sel == 4 && A) engine.MaxAllCharacterStatsNow();
            else if (sel == 5 && (A || L || R)) engine.SetAutoMaxStats(!st.autoMaxStats);
            else if (sel >= 6 && sel <= 12) {
                if (L || R) engine.AdjustCharacterStat(sel - 6, L ? -5 : +5);
                else if (A) engine.SetCharacterStatExact(sel - 6, 100);
            }
            else if (sel == 13) {
                if (L || R) engine.AdjustCharacterStat(7, L ? -5 : +5);
                else if (A) engine.SetCharacterStatExact(7, 40);
            }
            break;

        case AsiPage::Camera:
            if (sel == 0) {
                if (A) { engine.SetFovEnabled(!st.fovEnabled); SaveSettings(); }
                else if (L || R) { engine.AdjustFovDegrees(L ? -5.0f : +5.0f); SaveSettings(); }
            } else if (A && sel >= 1 && sel <= 4) {
                constexpr float kFov[4] = {55.0f, 80.0f, 100.0f, 125.0f};
                engine.SetFovDegrees(kFov[sel - 1], true);
                SaveSettings();
            }
            break;

        case AsiPage::Vehicles:
            if (sel == 0 && A) Push(AsiPage::VehCategories);
            else if (sel == 1 && A) Push(AsiPage::HandlingTuner);
            else if (sel == 2 && A) Push(AsiPage::StarRadio);
            else if (sel == 3 && A) {
                const Vehicle v = engine.GetCurrentPlayerVehicle();
                const bool on = !engine.Handling().IsVehicleArmorEnabled();
                std::string msg;
                engine.Handling().SetVehicleArmor(v, on, &msg);
                engine.SetToggle("Vehicle Armor", on);
            }
            else if (sel == 4 && A) { st.vehSpawnInside = !st.vehSpawnInside; engine.SetToggle("Spawn Inside", st.vehSpawnInside); }
            else if (sel == 5 && A) { st.vehDespawnPrev = !st.vehDespawnPrev; engine.SetToggle("Despawn Previous", st.vehDespawnPrev); }
            else if (sel == 6 && A) engine.RepairAndWashVehicle();
            else if (sel == 7 && A) engine.SetVehIndestructible(!st.vehIndestructible);
            else if (sel == 8 && A) engine.SetVehAutoRepair(!st.vehAutoRepair);
            else if (sel == 9 && A) engine.SetVehSeatbelt(!st.vehSeatbelt);
            else if (sel == 10 && (L || R)) engine.AdjustVehiclePower(L ? -1.0f : +1.0f);
            else if (sel == 11 && A) engine.BoostVehicleForward();
            else if (sel == 12 && A) engine.FlipVehicleUpright();
            else if (sel == 13 && A) engine.DeleteCurrentVehicle();
            break;

        case AsiPage::HandlingTuner: {
            const Vehicle v = engine.GetCurrentPlayerVehicle();
            std::string msg;
            bool ok = true;
            if (sel == 0 && (A || L || R)) {
                ok = engine.Handling().StepPreset(v, L ? -1 : +1, &msg);
            } else if (sel == 1 && (A || L || R)) {
                ok = engine.Handling().StepSurfaceGrip(v, L ? -1 : +1, &msg);
            } else if (sel == 2 && (A || L || R)) {
                const bool on = !engine.Handling().Tuning().reduceGrip;
                (void)engine.Handling().SetReduceGrip(v, on, &msg);
                engine.SetToggle("Drift Slip", on);
                break;
            } else if (sel == 3 && (L || R)) {
                ok = engine.Handling().AdjustMassMult(v, L ? -0.1f : +0.1f, &msg);
            } else if (sel == 4 && (L || R)) {
                ok = engine.Handling().AdjustBrakeMult(v, L ? -0.2f : +0.2f, &msg);
            } else if (sel == 5 && (L || R)) {
                ok = engine.Handling().AdjustSteeringMult(v, L ? -0.05f : +0.05f, &msg);
            } else if (sel == 6 && (L || R)) {
                ok = engine.Handling().AdjustPowerMult(v, L ? -0.5f : +0.5f, &msg);
            } else if (sel == 7 && (L || R)) {
                ok = engine.Handling().AdjustTopSpeedPct(v, L ? -10.0f : +10.0f, &msg);
            } else if (sel == 8 && (L || R)) {
                ok = engine.Handling().AdjustSuspensionRaise(v, L ? -0.02f : +0.02f, &msg);
            } else if (sel == 9 && (L || R)) {
                ok = engine.Handling().AdjustGearDelta(v, L ? -1 : +1, &msg);
            } else if (sel == 10 && A) {
                ok = engine.Handling().ResetCurrentVehicleToStock(v, &msg);
            }
            if (!msg.empty()) engine.SetBanner(msg, ok);
            break;
        }

        case AsiPage::StarRadio:
            if (sel == 0 && (A || L || R)) {
                engine.Radio().StepMode(L ? -1 : +1);
                engine.SetBanner(std::string("Star Radio: ") + StarRadioModeName(engine.Radio().Mode()));
            } else if (sel == 1 && A) {
                engine.Radio().TogglePlayPause();
                engine.SetBanner(engine.Radio().IsPaused() ? "Star Radio: Paused" : "Star Radio: Playing");
            } else if (sel == 2 && A) {
                engine.Radio().NextTrack();
            } else if (sel == 3 && A) {
                engine.Radio().PrevTrack();
            } else if (sel == 4 && (L || R)) {
                engine.Radio().AdjustVolume(L ? -5 : +5);
            } else if (sel == 5 && (A || L || R)) {
                engine.Radio().ToggleShuffle();
                engine.SetToggle("Radio Shuffle", engine.Radio().Shuffle());
            } else if (sel == 6 && (A || L || R)) {
                engine.Radio().ToggleRepeatOne();
                engine.SetToggle("Radio Repeat", engine.Radio().RepeatOne());
            } else if (sel == 7 && (A || L || R)) {
                engine.SetRadioAutoMuteGame(!st.radioAutoMuteGame);
            } else if (sel == 8 && A) {
                engine.Radio().RefreshTracks();
                engine.SetBanner("Rescanning mods\\Star\\radio\\...", true);
            } else if (sel == 9 && A) {
                Push(AsiPage::StarRadioTracks);
            }
            break;

        case AsiPage::StarRadioTracks:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && static_cast<size_t>(sel) < engine.Radio().TrackCount()) {
                if (engine.Radio().Mode() == StarRadioMode::Off) {
                    engine.Radio().SetMode(StarRadioMode::Everywhere);
                }
                engine.Radio().SelectTrack(static_cast<size_t>(sel));
            }
            break;

        case AsiPage::VehCategories:
            if (A && static_cast<size_t>(sel) < vehicles.categories.size()) {
                Push(AsiPage::VehModels, static_cast<size_t>(sel));
            }
            break;

        case AsiPage::VehModels:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && f.idxA < vehicles.categories.size()) {
                const auto& list = vehicles.categories[f.idxA].vehicles;
                if (static_cast<size_t>(sel) < list.size()) {
                    engine.SpawnVehicleByEntry(list[static_cast<size_t>(sel)]);
                }
            }
            break;

        case AsiPage::Weapons:
            if (sel == 0 && A) Push(AsiPage::WeaponCategories);
            else if (sel == 1 && A) Push(AsiPage::EquipCategories);
            else if (sel == 2 && A) Push(AsiPage::SavedWheel);
            else if (sel == 3 && A) Push(AsiPage::SilentAim);
            else if (sel == 4 && A) engine.RefillAmmoNow(validWeapons);
            else if (sel == 5 && A) engine.SetInfAmmoClip(!st.infAmmoClip);
            else if (sel == 6 && (L || R || A)) engine.StepImpactMode(L ? -1 : +1);
            break;

        case AsiPage::SavedWheel:
            if (A && sel >= 0 && static_cast<size_t>(sel) < kLoadoutSlotCount) {
                Push(AsiPage::SavedWheelSlot, static_cast<size_t>(sel));
            }
            break;

        case AsiPage::SavedWheelSlot: {
            EnsureValidWeaponsFiltered();
            const size_t slotIdx = (f.idxA < kLoadoutSlotCount) ? f.idxA : 0;
            const int tmplCount = LoadoutBuiltInTemplateCount();
            if (sel == 0 && A) {
                std::string msg;
                const bool ok = engine.Loadouts().ApplySlotToPed(PLAYER::PLAYER_PED_ID(), slotIdx, &validWeapons, &msg);
                if (!msg.empty()) engine.SetBanner(msg, ok);
            } else if (sel == 1 && A) {
                std::string msg;
                const size_t n = engine.Loadouts().CaptureCurrentWheel(PLAYER::PLAYER_PED_ID(), validWeapons, slotIdx, &msg);
                (void)engine.Loadouts().SaveToFile(loadoutsPath);
                if (!msg.empty()) engine.SetBanner(msg, n > 0);
            } else if (sel == 2 && A) {
                Push(AsiPage::SavedWheelEdit, slotIdx);
            } else if (A && sel >= 3 && sel < 3 + tmplCount) {
                const int ti = sel - 3;
                const int n = engine.Loadouts().LoadBuiltInPreset(slotIdx, ti, validWeapons);
                (void)engine.Loadouts().SaveToFile(loadoutsPath);
                engine.SetBanner(std::string("Loaded ") + LoadoutBuiltInTemplateName(ti) +
                                 " (" + std::to_string(n) + " weapons)", n > 0);
            } else if (A && sel == 3 + tmplCount) {
                engine.Loadouts().ClearSlot(slotIdx);
                (void)engine.Loadouts().SaveToFile(loadoutsPath);
                engine.SetBanner("Cleared " + engine.Loadouts().Slot(slotIdx).name, true);
            }
            break;
        }

        case AsiPage::SavedWheelEdit:
            EnsureValidWeaponsFiltered();
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && static_cast<size_t>(sel) < validWeapons.size()) {
                const size_t slotIdx = (f.idxA < kLoadoutSlotCount) ? f.idxA : 0;
                bool added = false;
                const auto& w = validWeapons[static_cast<size_t>(sel)];
                if (engine.Loadouts().ToggleWeaponInSlot(slotIdx, w, &added)) {
                    (void)engine.Loadouts().SaveToFile(loadoutsPath);
                    engine.SetBanner((added ? "Added to wheel: " : "Removed from wheel: ") + w.name, true);
                } else {
                    engine.SetBanner("Slot full (max 16 weapons)", false);
                }
            }
            break;

        case AsiPage::WeaponCategories:
            if (A) {
                if (sel == 0) Push(AsiPage::WeaponList, 0);
                else if (static_cast<size_t>(sel - 1) < weaponCatalog.categories.size()) {
                    Push(AsiPage::WeaponList, static_cast<size_t>(sel));
                }
            }
            break;

        case AsiPage::WeaponList:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A) {
                if (f.idxA == 0) {
                    if (static_cast<size_t>(sel) < validWeapons.size()) {
                        engine.GiveWeaponByEntry(validWeapons[static_cast<size_t>(sel)]);
                    }
                } else if ((f.idxA - 1) < weaponCatalog.categories.size()) {
                    const auto& list = weaponCatalog.categories[f.idxA - 1].weapons;
                    if (static_cast<size_t>(sel) < list.size()) {
                        engine.GiveWeaponByEntry(list[static_cast<size_t>(sel)]);
                    }
                }
            }
            break;

        case AsiPage::EquipCategories:
            if (A && static_cast<size_t>(sel) < equipment.categories.size()) {
                Push(AsiPage::EquipList, static_cast<size_t>(sel));
            }
            break;

        case AsiPage::EquipList:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && f.idxA < equipment.categories.size()) {
                const auto& list = equipment.categories[f.idxA].items;
                if (static_cast<size_t>(sel) < list.size()) {
                    engine.GiveEquipmentByEntry(list[static_cast<size_t>(sel)]);
                }
            }
            break;

        case AsiPage::SilentAim:
            if (sel == 0 && (A || L || R)) engine.StepSilentAimMode(L ? -1 : +1);
            else if (sel == 1 && (A || L || R)) engine.StepSilentAimPart(L ? -1 : +1);
            else if (sel == 2 && (L || R)) engine.AdjustSilentAimFov(L ? -1.0f : +1.0f);
            else if (sel == 3 && (A || L || R)) engine.StepSilentAimFilter(L ? -1 : +1);
            else if (sel == 4 && (L || R)) engine.AdjustSilentAimMaxDist(L ? -15.0f : +15.0f);
            else if (sel == 5 && (L || R)) engine.AdjustSilentAimDamage(L ? -20 : +20);
            else if (sel == 6 && (A || L || R)) engine.SetSilentAimLos(!st.silentAimLos);
            else if (sel == 7 && (A || L || R)) engine.SetSilentAimShowFov(!st.silentAimShowFov);
            else if (sel == 8 && (A || L || R)) engine.SetSilentAimShowLock(!st.silentAimShowLock);
            break;

        case AsiPage::Teleport:
            if (sel == 0 && A) (void)engine.TeleportToWaypoint();
            else if (sel == 1 && A) (void)engine.UndoLastTeleport();
            else if (sel == 2 && A) Push(AsiPage::SavedSpots);
            else if (sel == 3 && A) Push(AsiPage::LocRegions);
            break;

        case AsiPage::SavedSpots:
            if (A) {
                if (sel == 0) {
                    if (bookmarks.size() >= 24) {
                        engine.SetBanner("Maximum 24 saved spots reached", false);
                    } else {
                        char nBuf[48]{};
                        std::snprintf(nBuf, sizeof(nBuf), "Star Spot #%zu", bookmarks.size() + 1);
                        const Ped me = PLAYER::PLAYER_PED_ID();
                        if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) {
                            engine.SetBanner("Position unavailable", false);
                            break;
                        }
                        const auto pos = ENTITY::GET_ENTITY_COORDS(me, TRUE);
                        bookmarks.push_back(SavedBookmark{nBuf, {pos.x, pos.y, pos.z}});
                        (void)SaveBookmarksFile(bookmarksPath, bookmarks);
                        engine.SetBanner(std::string("Saved ") + nBuf, true);
                    }
                } else if (!bookmarks.empty() && sel == 1) {
                    const std::string rem = bookmarks.back().name;
                    bookmarks.pop_back();
                    (void)SaveBookmarksFile(bookmarksPath, bookmarks);
                    engine.SetBanner("Removed " + rem, true);
                } else if (!bookmarks.empty() && sel >= 2) {
                    const size_t idx = static_cast<size_t>(sel - 2);
                    if (idx < bookmarks.size()) {
                        (void)engine.TeleportToCoords(bookmarks[idx].position, true, bookmarks[idx].name, true);
                    }
                }
            }
            break;

        case AsiPage::LocRegions:
            if (A && static_cast<size_t>(sel) < locations.regions.size()) {
                Push(AsiPage::LocDistricts, static_cast<size_t>(sel));
            }
            break;

        case AsiPage::LocDistricts:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && f.idxA < locations.regions.size()) {
                if (static_cast<size_t>(sel) < locations.regions[f.idxA].districts.size()) {
                    Push(AsiPage::LocPlaces, f.idxA, static_cast<size_t>(sel));
                }
            }
            break;

        case AsiPage::LocPlaces:
            if (L) { f.sel = std::max(0, f.sel - kMaxVisible); ClampFrame(count); }
            else if (R) { f.sel = std::min(count - 1, f.sel + kMaxVisible); ClampFrame(count); }
            else if (A && f.idxA < locations.regions.size() &&
                     f.idxB < locations.regions[f.idxA].districts.size()) {
                const auto& places = locations.regions[f.idxA].districts[f.idxB].places;
                if (static_cast<size_t>(sel) < places.size()) {
                    const auto& loc = places[static_cast<size_t>(sel)];
                    (void)engine.TeleportToCoords(loc.position, loc.hasZ, loc.name, true);
                }
            }
            break;

        case AsiPage::World:
            if (sel == 0 && A) Push(AsiPage::Sandbox);
            else if (sel == 1 && A) Push(AsiPage::MinimapBlips);
            else if (sel == 2 && A) engine.OpenNearestVaultNow();
            else if (sel == 3 && (L || R)) engine.StepClockHour(L ? -1 : +1);
            else if (sel == 4 && A) engine.SetPauseClock(!st.pauseClock);
            else if (sel == 5 && A) engine.SetClockPreset(6, 30, "Sunrise");
            else if (sel == 6 && A) engine.SetClockPreset(12, 0, "Noon");
            else if (sel == 7 && A) engine.SetClockPreset(19, 0, "Vice Sunset");
            else if (sel == 8 && A) engine.SetClockPreset(0, 0, "Midnight");
            else if (sel == 9 && A) Push(AsiPage::WeatherList);
            else if (sel == 10 && (L || R)) engine.StepTimeScale(L ? -1 : +1);
            else if (sel == 11 && A) engine.ClearNearbyArea();
            break;

        case AsiPage::Sandbox: {
            auto& sb = engine.Sandbox();
            if (sel == 0 && (A || L || R)) {
                const bool on = sb.ToggleTornado();
                engine.SetToggle("Tornado Spawner", on);
            } else if (sel == 1 && (L || R)) {
                sb.AdjustTornadoStrength(L ? -5.0f : +5.0f);
            } else if (sel == 2 && (A || L || R)) {
                const bool on = sb.ToggleBlackHole();
                engine.SetToggle("Black Hole", on);
            } else if (sel == 3 && A) {
                const int n = sb.ReleaseBlackHoleExplosive();
                engine.SetBanner(sb.LastStatus().empty() ? "Black Hole Shockwave" : sb.LastStatus(), n >= 0);
            } else if (sel == 4 && (A || L || R)) {
                sb.SetVehicleGun(!sb.vehicleGunActive);
                engine.SetToggle("Vehicle Gun", sb.vehicleGunActive);
            } else if (sel == 5 && (A || L || R)) {
                sb.StepVehicleGunModel(L ? -1 : +1);
                engine.SetBanner(std::string("Vehicle Gun: ") + sb.CurrentVehicleGunLabel());
            } else if (sel == 6 && (A || L || R)) {
                sb.SetSuperPunch(!sb.superPunchActive);
                engine.SetToggle("Super Punch", sb.superPunchActive);
            } else if (sel == 7 && (A || L || R)) {
                sb.SetMeteorShower(!sb.meteorShowerActive);
                engine.SetToggle("Meteor Shower", sb.meteorShowerActive);
            } else if (sel == 8 && (A || L || R)) {
                sb.StepMeteorIntensity(L ? -1 : +1);
                engine.SetBanner(std::string("Meteor Shower: ") + sb.MeteorIntensityLabel());
            } else if (sel == 9 && (A || L || R)) {
                sb.SetTelekinesis(!sb.telekinesisActive);
                engine.SetToggle("Telekinesis", sb.telekinesisActive);
            } else if (sel == 10 && A) {
                sb.ClearAll();
                engine.SetBanner("Cleared all Sandbox powers", true);
            }
            break;
        }

        case AsiPage::MinimapBlips: {
            const int catCount = static_cast<int>(BlipCategory::Count);
            if (sel >= 0 && sel < catCount && (A || L || R)) {
                const auto cat = static_cast<BlipCategory>(sel);
                const bool on = engine.Blips().ToggleCategory(cat);
                engine.SetToggle(BlipCategoryName(cat), on);
            } else if (sel == catCount && A) {
                engine.Blips().EnableAll();
                engine.SetBanner(engine.Blips().LastStatus().empty() ? "Enabled all Minimap Blips" : engine.Blips().LastStatus(), true);
            } else if (sel == catCount + 1 && A) {
                engine.Blips().ClearAll();
                engine.SetBanner("Cleared all Minimap Blips", true);
            }
            break;
        }

        case AsiPage::WeatherList:
            if (A) {
                if (sel == 0) engine.ClearWeatherPersist();
                else engine.ApplyWeatherPreset(sel - 1);
            }
            break;

        case AsiPage::Settings:
            if (sel == 0 && (A || L || R)) {
                settings.theme = StepStarTheme(settings.theme, L ? -1 : +1);
                engine.SetBanner(std::string("Theme: ") + WideToUtf8(GetStarTheme(settings.theme).displayName));
                SaveSettings();
            } else if (sel == 1 && (A || L || R)) {
                settings.rememberOptions = !settings.rememberOptions;
                engine.SetToggle("Remember Options", settings.rememberOptions);
                SaveSettings();
            } else if (sel == 2 && A) {
                introActive = true;
                introElapsed = 0.0f;
            } else if (sel == 3 && A) {
                engine.RestoreAll();
                settings = StarSettings{};
                SaveSettings();
                engine.SetBanner("Reset Star: all patches restored & defaults applied", true);
            }
            break;
        }
    }

    // Layout is authored in a 1920 x 1080 reference frame. All text passes
    // through one width-aware path, including fallbacks and keyboard hints.
    static float Smooth(float t) noexcept {
        t = Clamp01(t);
        return t * t * (3.0f - 2.0f * t);
    }

    struct Canvas {
        float x, y, opacity, scale = 1.0f;

        float X(float offset) const { return (x + offset * scale) / 1920.0f; }
        float Y(float offset) const { return (y + offset * scale) / 1080.0f; }
        static size_t Budget(float width, float size) {
            return static_cast<size_t>(std::max(0.0f, width - 4.0f) * 100.0f / size);
        }
        bool Image(int id, float left, float top, float w, float h, float alpha = 1) const {
            if (id < 0) return false;
            const float a = Clamp01(opacity * alpha);
            if (a > 0.001f) drawImage(id, X(left), Y(top), w * scale / 1920, h * scale / 1080, a);
            return true;
        }
        void Surface(int id, float left, float top, float w, float h, ColorRgba fallback) const {
            if (!Image(id, left, top, w, h))
                drawRect(X(left), Y(top), w * scale / 1920, h * scale / 1080, PackRgba(fallback, opacity));
        }
        void Text(std::string_view value, float left, float centerY, float width, float size,
                  ColorRgba color, int align = 0) const {
            if (opacity < 0.005f || value.empty()) return;
            const auto line = TruncateUtf8(value, Budget(width, size), TextUnits::HundredthsEm);
            if (line.empty()) return;
            const float anchor = align == 0 ? left : align == 1 ? left + width * 0.5f : left + width;
            drawText(line.c_str(), X(anchor), Y(centerY - size * 0.58f), size * scale / 1080,
                     PackRgba(color, opacity), align);
        }
    };

    void DrawIntro(float progress, const StarThemePalette& th) const {
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        const float enter = EaseOutCubic(progress / 0.24f);
        const float exit = Smooth((progress - 0.76f) / 0.24f);
        const float scale = 0.94f + enter * 0.06f + exit * 0.015f;
        Canvas c{302 - 234 * scale, 176 - 117 * scale + 16 * (1 - enter) - 9 * exit,
                 enter * (1 - exit), scale};
        c.Image(introShadow, -24, -24, 516, 282);
        c.Surface(tex.intro, 0, 0, 468, 234, th.bannerTop);
        const float reveal = EaseOutCubic((progress - 0.04f) / 0.30f);
        const float side = 98 + 30 * reveal;
        c.Image(crest, 234 - side / 2, 75 - side / 2 + 12 * (1 - reveal), side, side, reveal);
        Canvas word = c;
        word.opacity *= Smooth((progress - 0.10f) / 0.22f);
        if (!word.Image(title, 134, 119 + 8 * (1 - reveal), 200, 60))
            word.Text("S T A R", 74, 150, 320, 36, ColorRgba{}, 1);
        const float sweep = Smooth((progress - 0.23f) / 0.47f);
        c.Image(sheen, 40 + 284 * sweep, 21, 104, 160, 4 * sweep * (1 - sweep));
        word.opacity *= Smooth((progress - 0.20f) / 0.13f);
        word.Text("F4   /   RB + D-Pad Left", 66, 202, 336, 14, ColorRgba{}, 1);
    }

    bool NeedsRows(const NavFrame& f) const {
        const auto& st = engine.State();
        return cache.dirty || cache.key.page != f.page || cache.key.idxA != f.idxA ||
            cache.key.idxB != f.idxB ||
            (f.page == AsiPage::Player && cache.wanted != st.wantedLevel) ||
            (f.page == AsiPage::World && cache.hour != st.clockHour) ||
            (f.page == AsiPage::Teleport &&
                (cache.waypoint != st.waypointActive || cache.undo != st.canUndoTeleport));
    }

    int RefreshRows() {
        if (stack.empty()) stack.push_back({});
        if (NeedsRows(stack.back())) {
            const auto& st = engine.State();
            cache.path.clear();
            BuildPage(cache.path, cache.rows);
            cache.key = stack.back();
            cache.wanted = st.wantedLevel;
            cache.hour = st.clockHour;
            cache.waypoint = st.waypointActive;
            cache.undo = st.canUndoTeleport;
            cache.dirty = false;
        }
        return static_cast<int>(cache.rows.size());
    }

    void UpdatePage(float dt) {
        const bool rebuild = !havePage || stack.empty() || NeedsRows(stack.back());
        const int total = rebuild ? RefreshRows() : visible.total;
        ClampFrame(total);
        const NavFrame& f = stack.back();
        const bool changed = havePage && f.page != visible.page;
        if (changed) {
            std::swap(outgoing, visible);
            oldGlide = glide;
            pagePhase = 0;
        }
        const bool windowChanged = rebuild || f.scroll != visible.scroll;
        if (windowChanged) {
            visible.page = f.page;
            visible.breadcrumb = cache.path;
            visible.scroll = f.scroll;
            visible.total = total;
            const int end = std::min(total, f.scroll + kMaxVisible);
            visible.rows.assign(cache.rows.begin() + f.scroll, cache.rows.begin() + end);
        }
        if (windowChanged || visible.selected != f.sel) {
            visible.selected = f.sel;
            visible.counter = std::to_string(total ? f.sel + 1 : 0) + " / " + std::to_string(total);
            visible.details.clear();
            if (total) visible.details = WrapUtf8Lines(cache.rows[static_cast<size_t>(f.sel)].desc,
                Canvas::Budget(464, 14), 3, TextUnits::HundredthsEm);
        }
        const auto& st = engine.State();
        if (lastTelemetry != st.telemetryId || st.fovEnabled != lastFov || st.clockHour != lastHour) {
            lastTelemetry = st.telemetryId;
            lastFov = st.fovEnabled;
            lastHour = st.clockHour;
            std::snprintf(telemetry, sizeof(telemetry), "Pos  %.0f, %.0f, %.0f    /    %02d:00    /    %s",
                st.playerPos.x, st.playerPos.y, st.playerPos.z, lastHour, lastFov ? "FOV on" : "FOV default");
        }
        if (!rebuild && rowPhase >= 1 && pagePhase >= 1 &&
            glideTo == static_cast<float>(f.sel - f.scroll) * 40 &&
            total <= kMaxVisible) return;
        const float scroll = total <= kMaxVisible ? 0.0f :
            static_cast<float>(f.scroll) / static_cast<float>(total - kMaxVisible);
        if (!havePage || changed || std::abs(scroll - visible.thumb) < 0.0001f)
            visible.thumb = scroll;
        else
            visible.thumb = std::lerp(visible.thumb, scroll, 1.0f - std::exp(-32.0f * dt));

        const float target = static_cast<float>(f.sel - f.scroll) * 40;
        if (!havePage || changed) {
            glideFrom = glideTo = glide = target;
            rowPhase = 1;
        } else if (target != glideTo) {
            glideFrom = glide;
            glideTo = target;
            rowPhase = 0;
        }
        havePage = true;
        rowPhase = Clamp01(rowPhase + dt / 0.090f);
        glide = std::lerp(glideFrom, glideTo, EaseOutCubic(rowPhase));
        pagePhase = Clamp01(pagePhase + dt / 0.135f);
    }

    void DrawRow(const Canvas& c, const StarThemePalette& th, const PageView& page, int slot) const {
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        const bool light = th.id == StarThemeId::PearlViolet;
        const auto& art = icons[light ? 1 : 0];
        const auto& row = page.rows[static_cast<size_t>(slot)];
        const int index = slot + page.scroll;
        const bool selected = index == page.selected;
        const float cy = 180 + static_cast<float>(slot) * 40;
        float left = 30, right = page.total > kMaxVisible ? 486.0f : 494.0f;
        if (page.page == AsiPage::Main && index >= 0 && index < 7) {
            if (c.Image(art.categories[index], left, cy - 11, 22, 22, selected ? 1.0f : 0.84f)) left += 35;
        }
        if (row.kind == PillKind::Submenu) {
            if (!c.Image(art.arrow, right - 19, cy - 9.5f, 19, 19, selected ? 1.0f : 0.72f))
                c.Text(">", right - 20, cy, 20, 14, th.textPrimary, 1);
            right -= 26;
            std::string_view count = row.pill;
            while (!count.empty() && (count.back() == '>' || count.back() == ' ')) count.remove_suffix(1);
            if (!count.empty()) {
                c.Text(count, right - 94, cy, 94, 14, th.textPrimary, 2);
                right -= 94;
            }
        } else if (!row.pill.empty()) {
            const bool wide = row.pill.size() > 5 || row.pill.starts_with('<');
            const float w = wide ? 178.0f : 70.0f;
            const int kind = row.kind == PillKind::On ? 1 : row.kind == PillKind::Accent ? 2 : 0;
            right -= w;
            c.Surface(tex.pills[wide ? 1 : 0][kind], right, cy - 12, w, 24,
                      kind == 1 ? th.accent1 : light ? th.breadcrumbBg :
                      kind == 2 ? th.pillActionBg : th.pillOffBg);
            const ColorRgba ink = kind == 1 ? th.rowBg : th.textPrimary;
            c.Text(row.pill, right + 5, cy, w - 10, wide ? 12.5f : 12.0f, ink, 1);
        }
        if (row.exp) {
            right -= 56;
            c.Surface(expBadge, right, cy - 11, 48, 22, th.badgeExpBg);
            c.Text("EXP", right + 4, cy, 40, 11.5f, ColorRgba{}, 1);
        }
        c.Text(row.label, left, cy, right - left - 12, 17, selected ? th.selectedText : th.textPrimary);
    }

    void DrawPage(Canvas c, const StarThemePalette& th, const PageView& page,
                  float highlight, float listH, bool leaving) const {
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        // Stagger the crossfade by slot. Only one text layer occupies a slot
        // at a time. Never draw a row into the moving description panel.
        auto fade = [&](float delay) {
            const float mix = (pagePhase - delay) / 0.70f;
            return leaving ? 1 - Smooth(mix * 2) : Smooth((mix - 0.5f) * 2);
        };
        Canvas head = c;
        head.opacity *= fade(0);
        std::string_view crumb = page.breadcrumb;
        if (crumb.starts_with("STAR  >  ")) crumb.remove_prefix(9);
        head.Text(crumb, 26, 138, 326, 14, th.accent1);
        head.Text(page.counter, 364, 138, 130, 14, th.textPrimary, 2);
        const float layer = Smooth(pagePhase);
        Canvas bar = c;
        bar.opacity *= leaving ? 1 - layer : layer;
        const bool scrolling = page.total > kMaxVisible;
        if (!page.rows.empty() && highlight + 40 <= listH + 0.01f) {
            const float w = scrolling ? 498.0f : 508.0f;
            if (!bar.Image(tex.sel, 6, 156 + highlight, w, 48))
                bar.Surface(-1, 12, 162 + highlight, w - 12, 36, th.selectedRowBg);
        }
        const int slots = static_cast<int>(page.rows.size());
        for (int slot = 0; slot < slots; ++slot) {
            if (static_cast<float>(slot + 1) * 40 > listH + 0.01f) break;
            Canvas line = c;
            if (leaving && slot >= static_cast<int>(visible.rows.size()))
                line.opacity *= 1 - Smooth(pagePhase / 0.27f);
            else if (!leaving && slot >= static_cast<int>(outgoing.rows.size()))
                line.opacity *= Smooth((pagePhase - 0.73f) / 0.27f);
            else
                line.opacity *= fade(0.032f * static_cast<float>(slot));
            if (line.opacity > 0.005f) DrawRow(line, th, page, slot);
        }
        if (scrolling && listH >= 48) {
            const float track = listH - 8;
            const float h = std::max(28.0f, track * kMaxVisible / static_cast<float>(page.total));
            bar.Image(tex.thumb, 504, 164, 4, track, 0.15f);
            bar.Surface(tex.thumb, 504, 164 + page.thumb * (track - h), 4, h, th.accent1);
        }
        const int selected = page.selected - page.scroll;
        if (selected >= 0 && selected < slots) {
            Canvas info = c;
            info.opacity *= fade(0.15f);
            float cy = 191 + listH;
            for (const auto& line : page.details) {
                info.Text(line, 28, cy, 464, 14, th.textPrimary);
                cy += 19;
            }
        }
    }

    void DrawMenu(const StarThemePalette& th, float alpha) const {
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        // Fade surplus rows before contraction, and expose new slots only
        // once the expanding panel has room for their full line boxes.
        const bool shrinking = outgoing.Height() > visible.Height();
        const float resize = Smooth((pagePhase - (shrinking ? 0.27f : 0.0f)) / 0.73f);
        const float listH = std::lerp(outgoing.Height(), visible.Height(), resize);
        const float infoY = 170 + listH;
        const float height = infoY + 142;
        Canvas c{44 - 20 * (1 - alpha), 44 + 10 * (1 - alpha), alpha};
        if (tex.top >= 0 && tex.mid >= 0 && tex.bottom >= 0) {
            c.Image(tex.top, -24, -24, 568, 72);
            c.Image(tex.mid, -24, 48, 568, height - 96);
            c.Image(tex.bottom, -24, height - 48, 568, 72);
        } else {
            c.Surface(-1, 0, 0, 520, height, th.rowBg);
        }
        if (!c.Image(tex.banner, 0, 0, 520, 116)) {
            c.Surface(-1, 0, 0, 520, 116, th.bannerTop);
            c.Text("S T A R", 30, 56, 460, 34, ColorRgba{});
        }
        c.Surface(tex.info, 12, infoY, 496, 98, th.descBg);
        if (pagePhase < 1) DrawPage(c, th, outgoing, oldGlide, listH, true);
        DrawPage(c, th, visible, glide, listH, false);

        const auto& art = icons[th.id == StarThemeId::PearlViolet ? 1 : 0];
        c.Image(art.spark, 27, infoY + 70, 16, 16, 0.86f);
        c.Text(telemetry, 50, infoY + 78, 442, 13, th.textMuted);
        const float footer = infoY + 119;
        if (g_padHints) {
            c.Text("RB + Left  Menu", 26, footer, 134, 12, th.textMuted);
            c.Text("D-Pad  Move / Step", 161, footer, 156, 12, th.textMuted);
            c.Text("A  Select", 321, footer, 84, 12, th.textMuted);
            c.Text("B  Back", 408, footer, 86, 12, th.textMuted, 2);
            return;
        }
        c.Text("F4  Menu", 26, footer, 80, 12, th.textMuted);
        c.Text("Arrows  Move", 107, footer, 108, 12, th.textMuted);
        c.Text("L/R  Step", 215, footer, 79, 12, th.textMuted);
        c.Text("Enter  Select", 294, footer, 102, 12, th.textMuted);
        c.Text("Bksp  Back", 396, footer, 98, 12, th.textMuted, 2);
    }

    void DrawCompactPill(const StarThemePalette& th, float alpha) const {
        const auto& st = engine.State();
        const bool armorOn = engine.Handling().IsVehicleArmorEnabled();
        const bool tuneOn = engine.Handling().AnyActive() && !armorOn;
        const bool radioOn = engine.Radio().IsPlaying();
        const bool sandboxOn = engine.Sandbox().AnyActive();
        const int guards = engine.Bodyguards().ActiveCount();
        if (!st.godMode && !st.stayingAlive && !st.noClip && !st.fovEnabled &&
            st.impactMode == ImpactGunMode::Off &&
            st.silentAimMode == SilentAimMode::Off &&
            !st.mmaEnabled && !st.autoCrimProfile && !st.autoMaxStats &&
            !armorOn && !tuneOn && !radioOn && !sandboxOn && guards <= 0) return;
        std::string label;
        auto add = [&](std::string_view item) {
            if (!label.empty()) label += "  /  ";
            label += item;
        };
        if (st.godMode) add("GOD");
        if (st.stayingAlive) add("ALIVE");
        if (st.noClip) add("NOCLIP");
        if (armorOn) add("ARMOR");
        if (tuneOn) add("TUNE");
        if (radioOn) add("RADIO");
        if (sandboxOn) add("SANDBOX");
        if (guards > 0) {
            char gbuf[24]{};
            std::snprintf(gbuf, sizeof(gbuf), "%d GUARDS", guards);
            add(gbuf);
        }
        if (st.mmaEnabled) add("MMA");
        if (st.autoCrimProfile) add("PROFILE");
        if (st.autoMaxStats) add("MAX STATS");
        if (st.silentAimMode != SilentAimMode::Off) {
            add(std::string("SILENT ") + ToUpperAscii(StarNativeEngine::SilentAimPartName(st.silentAimPart)));
        }
        if (st.fovEnabled) {
            char value[24]{};
            std::snprintf(value, sizeof(value), "FOV %.0f", st.targetFovDegrees);
            add(value);
        }
        if (st.impactMode != ImpactGunMode::Off) add(StarNativeEngine::ImpactModeName(st.impactMode));
        const Canvas c{44, 28 - 6 * (1 - alpha), alpha};
        c.Surface(themeTex[static_cast<size_t>(th.id)].compact, 0, 0, 520, 42, th.subBarBg);
        c.Image(icons[th.id == StarThemeId::PearlViolet ? 1 : 0].spark, 14, 10, 22, 22);
        c.Text("STAR", 43, 21, 54, 14, th.accent1);
        c.Text(label, 103, 21, g_padHints ? 310.0f : 356.0f, g_padHints ? 12.0f : 13.0f, th.textPrimary);
        c.Text(g_padHints ? "RB + Left" : "F4", 422, 21, 79, 12, th.accent1, 2);
    }

    void DrawSandboxHud(const StarThemePalette& th) const {
        const auto& sb = engine.Sandbox();
        if (!sb.AnyActive()) return;
        const auto& hud = sb.HudSnapshot();
        auto drawMarker = [&](float sx, float sy) {
            if (fovLockTex < 0) return;
            constexpr float w = 24.0f / 1920.0f;
            constexpr float h = 24.0f / 1080.0f;
            const float x = std::clamp(sx - w * 0.5f, 0.0f, 1.0f - w);
            const float y = std::clamp(sy - h * 0.5f, 0.0f, 1.0f - h);
            drawImage(fovLockTex, x, y, w, h, 0.90f);
        };
        if (hud.tornadoActive && hud.tornadoScreenValid) drawMarker(hud.tornadoSx, hud.tornadoSy);
        if (hud.blackHoleActive && hud.blackHoleScreenValid) drawMarker(hud.blackHoleSx, hud.blackHoleSy);
        if (hud.tkHolding && hud.tkScreenValid) drawMarker(hud.tkSx, hud.tkSy);

        if (sb.telekinesisActive && !menuOpen && !engine.State().mmaInFight) {
            const auto& tex = themeTex[static_cast<size_t>(th.id)];
            const Canvas c{640, 992, 0.90f};
            c.Surface(tex.compact, 0, 0, 640, 42, th.subBarBg);
            const char* hint = hud.tkHolding
                ? (g_padHints ? "TK HOLDING:  LB/RB Distance   /   RT Throw   /   RB+Y Drop"
                              : "TK HOLDING:  Q / R Distance   /   LMB / F Throw   /   E Drop")
                : (g_padHints ? "TELEKINESIS:  Aim + RB+Y Grab Vehicle or Ped"
                              : "TELEKINESIS:  Aim + E / RMB Grab Vehicle or Ped");
            c.Text(hint, 16, 21, 608, 13.5f, th.textPrimary, 1);
        }
    }

    void DrawSilentAimHud() const {
        const auto& st = engine.State();
        if (st.silentAimMode == SilentAimMode::Off || !st.silentAimArmed) return;

        if (st.silentAimShowFov) {
            const int ring = st.silentAimLocked ? fovRingLockedTex : fovRingTex;
            if (ring >= 0) {
                const float h = std::clamp(st.silentAimFovRadiusY * 2.0f, 0.025f, 0.96f);
                const float w = std::clamp(h * (1080.0f / 1920.0f), 0.014f, 0.96f);
                const float x = std::clamp(0.5f - w * 0.5f, 0.0f, 1.0f - w);
                const float y = std::clamp(0.5f - h * 0.5f, 0.0f, 1.0f - h);
                drawImage(ring, x, y, w, h, st.silentAimLocked ? 0.92f : 0.72f);
            }
        }

        if (st.silentAimShowLock && st.silentAimLocked && fovLockTex >= 0) {
            constexpr float w = 24.0f / 1920.0f;
            constexpr float h = 24.0f / 1080.0f;
            const float x = std::clamp(st.silentAimLockSx - w * 0.5f, 0.0f, 1.0f - w);
            const float y = std::clamp(st.silentAimLockSy - h * 0.5f, 0.0f, 1.0f - h);
            drawImage(fovLockTex, x, y, w, h, 0.95f);
        }
    }

    void DrawMmaHud(const StarThemePalette& th) const {
        const auto& st = engine.State();
        if (!st.mmaEnabled || (!st.mmaInFight && st.mmaChokeProgress <= 0.01f)) return;
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        if (st.mmaChokeProgress > 0.01f) {
            const Canvas c{754, 916, 0.96f};
            c.Surface(tex.info, 0, 0, 412, 74, th.descBg);
            char pct[48]{};
            std::snprintf(pct, sizeof(pct), "SUBMISSION HOLD   %.0f%%", st.mmaChokeProgress * 100.0f);
            c.Text(pct, 20, 26, 372, 16, th.accent1, 1);
            c.Image(tex.thumb, 20, 50, 372, 8, 0.20f);
            c.Image(tex.thumb, 20, 50, 372.0f * Clamp01(st.mmaChokeProgress), 8, 0.95f);
            return;
        }
        if (menuOpen) return;
        const Canvas c{670, 992, 0.90f};
        c.Surface(tex.compact, 0, 0, 580, 42, th.subBarBg);
        const char* hint = st.mmaOppGrounded
            ? (g_padHints ? "MMA MAT:  B Ground & Pound   /   Hold LB+X Choke"
                          : "MMA MAT:  F / LMB Ground & Pound   /   Hold H Choke")
            : (g_padHints ? "MMA:  LB+B Clinch   /   LB+A Takedown   /   Hold LB+X Choke"
                          : "MMA:  G/M4 Clinch   /   T/M5 Takedown   /   Hold H Choke");
        c.Text(hint, 16, 21, 548, 13.5f, th.textPrimary, 1);
    }

    // One replaceable card so rapid steps always show the latest setting.
    void DrawNotice(const StarThemePalette& th) {
        const auto& st = engine.State();
        if (st.statusTimer <= 0 || st.noticeDuration <= 0 || st.statusBanner.empty()) return;
        const auto& tex = themeTex[static_cast<size_t>(th.id)];
        const bool enabled = st.noticeKind == NoticeKind::Enabled;
        const bool toggle = enabled || st.noticeKind == NoticeKind::Disabled;
        const bool warning = st.noticeKind == NoticeKind::Warning;
        const ColorRgba accent = warning ? th.warnColor : th.accent1;
        if (lastNotice != st.noticeId) {
            lastNotice = st.noticeId;
            noticeLines = WrapUtf8Lines(st.statusBanner, Canvas::Budget(toggle ? 277.0f : 370.0f, toggle ? 19.0f : 16.0f),
                                        toggle ? 1 : 2, TextUnits::HundredthsEm);
        }
        const float enter = EaseOutCubic((st.noticeDuration - st.statusTimer) / 0.13f);
        const float leave = 1 - Smooth(st.statusTimer / 0.18f);
        const float h = noticeLines.size() > 1 ? 102.0f : 83.0f;
        Canvas c{1464 + 22 * (1 - enter + leave), 44 - 5 * leave, enter * (1 - leave)};
        c.Surface(tex.info, 0, 0, 412, h, th.descBg);
        c.Image(icons[th.id == StarThemeId::PearlViolet ? 1 : 0].spark, 19, 12, 17, 17);
        c.Text(warning ? "STAR   /   ATTENTION" : toggle ? "STAR   /   SETTING" : "STAR   /   UPDATE",
               43, 21, 252, 11.5f, accent);
        float y = 48;
        for (const auto& line : noticeLines) {
            c.Text(line, 20, y, toggle ? 277.0f : 370.0f, toggle ? 19.0f : 16.0f, th.textPrimary);
            y += 20;
        }
        if (toggle) {
            c.Surface(tex.pills[0][enabled ? 1 : 0], 301, 33, 92, 28, enabled ? accent : th.pillOffBg);
            c.Text(enabled ? "ENABLED" : "DISABLED", 304, 47, 86, 12, enabled ? th.rowBg : th.textPrimary, 1);
        }
        const float progress = Clamp01(st.statusTimer / st.noticeDuration);
        c.Image(tex.thumb, 20, h - 12, 372, 2, 0.15f);
        c.Image(tex.thumb, 20, h - 12, 372 * progress, 2, 0.88f);
    }

    void DrawOverlay(float dt, const StarThemePalette& th) {
        EnsureTheme(th.id);
        if (introActive) {
            openPhase = 0;
            havePage = false;
            pagePhase = 1;
            DrawIntro(Clamp01(introElapsed / kIntroSec), th);
            return;
        }
        const float step = std::clamp(dt, 0.0f, 0.05f);
        openPhase = Clamp01(openPhase + step * (menuOpen ? 8.0f : -10.0f));
        if (menuOpen) UpdatePage(step);
        const float alpha = Smooth((openPhase - 0.20f) / 0.80f);
        if (havePage && alpha > 0) DrawMenu(th, alpha);
        if (openPhase == 0) {
            havePage = false;
            pagePhase = 1;
        }
        if (openPhase < 0.20f) DrawCompactPill(th, 1 - Smooth(openPhase / 0.20f));
        DrawSilentAimHud();
        DrawSandboxHud(th);
        DrawMmaHud(th);
        DrawNotice(th);
    }


    void Frame(float dt) {
        PendingNav nav = g_nav;
        g_nav = PendingNav{};
        HandleNav(nav);

        if (introActive) {
            introElapsed += std::min(dt, 0.05f);
            if (introElapsed >= kIntroSec) {
                introActive = false;
                introElapsed = kIntroSec;
            }
        }

        if (menuOpen) {
            blockGameInput(VH_BLOCK_PAD_NAV);
        }

        engine.Tick(dt, menuOpen);

        DrawOverlay(dt, GetStarTheme(settings.theme));
    }
};

StarAsiApp* g_app = nullptr;

void ScriptMain() {
    StarAsiApp app;
    g_app = &app;
    app.Init();

    using Clock = std::chrono::steady_clock;
    auto prev = Clock::now();
    while (!g_unloading) {
        const auto now = Clock::now();
        const float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        app.Frame(dt);
        WAIT(0);
    }

    app.SaveSettings();
    app.engine.RestoreAll();
    app.engine.ShutdownSubsystems();
    g_app = nullptr;
}

} // namespace

BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        g_module = hModule;
        g_unloading = false;
        DisableThreadLibraryCalls(hModule);
        keyboardHandlerRegister(OnKeyEvent);
        scriptRegister(hModule, ScriptMain);
        break;
    case DLL_PROCESS_DETACH:
        g_unloading = true;
        if (g_app != nullptr) {
            g_app->engine.RestoreMemoryPatchesOnly();
        }
        keyboardHandlerUnregister(OnKeyEvent);
        scriptUnregister(hModule);
        break;
    default:
        break;
    }
    return TRUE;
}
