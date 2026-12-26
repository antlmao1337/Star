#include "MenuUI.hpp"

#include <algorithm>
#include <cstdio>

namespace gta6 {

namespace {

std::wstring Utf8ToWideLocal(const std::string& s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring ToUpperAscii(std::wstring s) {
    for (wchar_t& ch : s) {
        if (ch >= L'a' && ch <= L'z') {
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        }
    }
    return s;
}

} // namespace

MenuController::MenuController() {
    stack_.push_back(NavFrame{MenuPageId::Main, 0, 0, 0, 0});
}

void MenuController::InitializeData(
    StarSettings initialSettings,
    std::vector<SavedBookmark> initialBookmarks,
    LandmarkCatalog catalog,
    std::wstring settingsPath,
    std::wstring bookmarksPath) {
    settings_ = initialSettings;
    pendingRememberedApply_ = settings_.rememberOptions;
    bookmarks_ = std::move(initialBookmarks);
    catalog_ = std::move(catalog);
    settingsPath_ = std::move(settingsPath);
    bookmarksPath_ = std::move(bookmarksPath);
}

void MenuController::ApplyRememberedOptionsIfPending(ModFeatures& features, const ProcessMemory& mem) {
    if (!pendingRememberedApply_ || !mem.IsAttached()) return;
    pendingRememberedApply_ = false;

    features.SetNoClipSpeedMps(settings_.savedNoClipSpeedMps);
    features.SetPartnerAutoTp(settings_.savedPartnerAutoTp);
    if (settings_.savedGodMode) {
        features.SetGodMode(true, mem);
    }
    features.SetFovDegrees(settings_.savedFovDegrees, mem, settings_.savedFovEnabled);
}

void MenuController::SaveSettingsSnapshot(const ModFeatures& features) {
    if (settingsPath_.empty()) return;
    if (settings_.rememberOptions) {
        settings_.savedGodMode = features.IsGodModeEnabled();
        settings_.savedFovEnabled = features.IsFovEnabled();
        settings_.savedFovDegrees = features.TargetFovDegrees();
        settings_.savedNoClipSpeedMps = features.NoClipSpeedMps();
        settings_.savedPartnerAutoTp = features.IsPartnerAutoTpEnabled();
    }
    (void)SaveStarSettingsFile(settingsPath_, settings_);
}

bool MenuController::RisingEdge(int slot, int vkPrimary, int vkSecondary) noexcept {
    const bool downPrimary = (GetAsyncKeyState(vkPrimary) & 0x8000) != 0;
    const bool downSecondary = (vkSecondary != 0) && ((GetAsyncKeyState(vkSecondary) & 0x8000) != 0);
    const bool now = downPrimary || downSecondary;
    const bool edge = now && !prevDown_[static_cast<size_t>(slot)];
    prevDown_[static_cast<size_t>(slot)] = now;
    return edge;
}

MenuKeyState MenuController::PollKeys(bool allowMenuNavigation) {
    MenuKeyState keys{};
    keys.toggleMenu = RisingEdge(0, VK_F4, VK_INSERT);
    keys.quitApp = RisingEdge(5, VK_END);

    if (allowMenuNavigation && isOpen_) {
        keys.navUp = RisingEdge(1, VK_UP, VK_NUMPAD8);
        keys.navDown = RisingEdge(2, VK_DOWN, VK_NUMPAD2);
        keys.activate = RisingEdge(3, VK_RETURN, VK_NUMPAD5);
        keys.back = RisingEdge(4, VK_BACK, VK_NUMPAD0);
        keys.navLeft = RisingEdge(6, VK_LEFT, VK_NUMPAD4);
        keys.navRight = RisingEdge(7, VK_RIGHT, VK_NUMPAD6);
        keys.pageUp = RisingEdge(8, VK_PRIOR);
        keys.pageDown = RisingEdge(9, VK_NEXT);
    } else {
        (void)RisingEdge(1, VK_UP, VK_NUMPAD8);
        (void)RisingEdge(2, VK_DOWN, VK_NUMPAD2);
        (void)RisingEdge(3, VK_RETURN, VK_NUMPAD5);
        (void)RisingEdge(4, VK_BACK, VK_NUMPAD0);
        (void)RisingEdge(6, VK_LEFT, VK_NUMPAD4);
        (void)RisingEdge(7, VK_RIGHT, VK_NUMPAD6);
        (void)RisingEdge(8, VK_PRIOR);
        (void)RisingEdge(9, VK_NEXT);
    }
    return keys;
}

NoClipInput MenuController::PollNoClipInput(bool gameIsForeground) noexcept {
    NoClipInput in{};
    if (!gameIsForeground) return in;
    in.forward  = (GetAsyncKeyState('W') & 0x8000) != 0;
    in.backward = (GetAsyncKeyState('S') & 0x8000) != 0;
    in.left     = (GetAsyncKeyState('A') & 0x8000) != 0;
    in.right    = (GetAsyncKeyState('D') & 0x8000) != 0;
    in.up       = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    in.down     = (GetAsyncKeyState(VK_LCONTROL) & 0x8000) != 0;
    in.fast     = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0;
    in.slow     = (GetAsyncKeyState(VK_LMENU) & 0x8000) != 0;
    return in;
}

void MenuController::PushPage(MenuPageId page, size_t regionIdx, size_t districtIdx) {
    stack_.push_back(NavFrame{page, 0, 0, regionIdx, districtIdx});
}

void MenuController::PopPage() {
    if (stack_.size() > 1) {
        stack_.pop_back();
    } else {
        isOpen_ = false;
    }
}

int MenuController::CurrentItemCount() const {
    if (stack_.empty()) return 0;
    const NavFrame& f = stack_.back();
    switch (f.page) {
    case MenuPageId::Main:     return 4;
    case MenuPageId::Player:   return 5;
    case MenuPageId::Camera:   return 5;
    case MenuPageId::Teleport: return 4;
    case MenuPageId::SavedSpots:
        return static_cast<int>(bookmarks_.size()) + (bookmarks_.empty() ? 1 : 2);
    case MenuPageId::LocationsRegions:
        return catalog_.regions.empty() ? 1 : static_cast<int>(catalog_.regions.size());
    case MenuPageId::LocationsDistricts:
        if (f.regionIdx < catalog_.regions.size()) {
            return static_cast<int>(catalog_.regions[f.regionIdx].districts.size());
        }
        return 0;
    case MenuPageId::LocationsPlaces:
        if (f.regionIdx < catalog_.regions.size() &&
            f.districtIdx < catalog_.regions[f.regionIdx].districts.size()) {
            return static_cast<int>(catalog_.regions[f.regionIdx].districts[f.districtIdx].places.size());
        }
        return 0;
    case MenuPageId::Settings: return 4;
    default:                   return 0;
    }
}

void MenuController::AdjustScroll(int itemCount) {
    if (stack_.empty()) return;
    NavFrame& f = stack_.back();
    if (itemCount <= 0) {
        f.selected = 0;
        f.scroll = 0;
        return;
    }
    if (f.selected < 0) f.selected = itemCount - 1;
    if (f.selected >= itemCount) f.selected = 0;

    if (itemCount <= kMaxVisibleRows) {
        f.scroll = 0;
        return;
    }
    if (f.selected < f.scroll) {
        f.scroll = f.selected;
    } else if (f.selected >= f.scroll + kMaxVisibleRows) {
        f.scroll = f.selected - kMaxVisibleRows + 1;
    }
    const int maxScroll = itemCount - kMaxVisibleRows;
    if (f.scroll < 0) f.scroll = 0;
    if (f.scroll > maxScroll) f.scroll = maxScroll;
}

void MenuController::ClampSelection(int itemCount) {
    if (stack_.empty()) return;
    NavFrame& f = stack_.back();
    if (itemCount <= 0) {
        f.selected = 0;
        f.scroll = 0;
        return;
    }
    if (f.selected >= itemCount) f.selected = itemCount - 1;
    if (f.selected < 0) f.selected = 0;
    AdjustScroll(itemCount);
}

bool MenuController::HandleInput(
    const MenuKeyState& keys,
    ModFeatures& features,
    const ProcessMemory& mem) {
    if (keys.quitApp) {
        SaveSettingsSnapshot(features);
        return true;
    }

    if (keys.toggleMenu) {
        isOpen_ = !isOpen_;
    }
    if (!isOpen_) return false;

    if (keys.back) {
        PopPage();
        return false;
    }

    if (stack_.empty()) {
        stack_.push_back(NavFrame{MenuPageId::Main, 0, 0, 0, 0});
    }

    const int count = CurrentItemCount();
    ClampSelection(count);
    NavFrame& frame = stack_.back();

    if (count > 0) {
        if (keys.navUp) {
            frame.selected = (frame.selected + count - 1) % count;
            AdjustScroll(count);
        }
        if (keys.navDown) {
            frame.selected = (frame.selected + 1) % count;
            AdjustScroll(count);
        }
        if (keys.pageUp) {
            frame.selected = std::max(0, frame.selected - kMaxVisibleRows);
            AdjustScroll(count);
        }
        if (keys.pageDown) {
            frame.selected = std::min(count - 1, frame.selected + kMaxVisibleRows);
            AdjustScroll(count);
        }
    }

    const int sel = frame.selected;
    const bool stepLeft = keys.navLeft;
    const bool stepRight = keys.navRight;
    const bool act = keys.activate;

    switch (frame.page) {
    case MenuPageId::Main:
        if (act) {
            if (sel == 0) PushPage(MenuPageId::Player);
            else if (sel == 1) PushPage(MenuPageId::Camera);
            else if (sel == 2) PushPage(MenuPageId::Teleport);
            else if (sel == 3) PushPage(MenuPageId::Settings);
        }
        break;

    case MenuPageId::Player:
        if (sel == 0 && act) {
            features.ToggleGodMode(mem);
            SaveSettingsSnapshot(features);
        } else if (sel == 1 && act) {
            features.ToggleNoClip(mem);
        } else if (sel == 2 && (stepLeft || stepRight)) {
            features.AdjustNoClipSpeed(stepLeft ? -4.0f : +4.0f);
            SaveSettingsSnapshot(features);
        } else if (sel == 3 && (act || stepLeft || stepRight)) {
            features.TogglePartnerAutoTp();
            features.SetStatusBanner(
                features.IsPartnerAutoTpEnabled() ? "Partner Auto-TP enabled" : "Partner Auto-TP disabled",
                true);
            SaveSettingsSnapshot(features);
        } else if (sel == 4 && act) {
            (void)features.HealCharactersNow(mem);
        }
        break;

    case MenuPageId::Camera:
        if (sel == 0) {
            if (act) {
                features.ToggleFov(mem);
                SaveSettingsSnapshot(features);
            } else if (stepLeft || stepRight) {
                features.AdjustFovDegrees(stepLeft ? -5.0f : +5.0f, mem);
                SaveSettingsSnapshot(features);
            }
        } else if (act) {
            constexpr float kPresets[4] = {55.0f, 80.0f, 100.0f, 125.0f};
            if (sel >= 1 && sel <= 4) {
                features.SetFovDegrees(kPresets[sel - 1], mem, true);
                SaveSettingsSnapshot(features);
            }
        }
        break;

    case MenuPageId::Teleport:
        if (act) {
            if (sel == 0) {
                (void)features.TriggerMapTeleport(mem);
            } else if (sel == 1) {
                (void)features.UndoLastTeleport(mem);
            } else if (sel == 2) {
                PushPage(MenuPageId::SavedSpots);
            } else if (sel == 3) {
                PushPage(MenuPageId::LocationsRegions);
            }
        }
        break;

    case MenuPageId::SavedSpots:
        if (act) {
            if (sel == 0) {
                const auto curPos = features.Telemetry().currentPos;
                if (!curPos.has_value() || !IsPlausibleWorldPos(*curPos)) {
                    features.SetStatusBanner("Save Spot: player position unavailable", false);
                } else if (bookmarks_.size() >= 24) {
                    features.SetStatusBanner("Save Spot: maximum 24 saved spots reached", false);
                } else {
                    char nameBuf[48]{};
                    std::snprintf(nameBuf, sizeof(nameBuf), "Star Spot #%zu", bookmarks_.size() + 1);
                    bookmarks_.push_back(SavedBookmark{nameBuf, *curPos});
                    if (!bookmarksPath_.empty()) {
                        (void)SaveBookmarksFile(bookmarksPath_, bookmarks_);
                    }
                    features.SetStatusBanner(std::string("Saved ") + nameBuf, true);
                }
            } else if (!bookmarks_.empty() && sel == 1) {
                const std::string removed = bookmarks_.back().name;
                bookmarks_.pop_back();
                if (!bookmarksPath_.empty()) {
                    (void)SaveBookmarksFile(bookmarksPath_, bookmarks_);
                }
                ClampSelection(CurrentItemCount());
                features.SetStatusBanner("Removed " + removed, true);
            } else if (!bookmarks_.empty() && sel >= 2) {
                const size_t idx = static_cast<size_t>(sel - 2);
                if (idx < bookmarks_.size()) {
                    const auto& bm = bookmarks_[idx];
                    (void)features.TeleportToCoords(mem, bm.position, true, bm.name, true);
                }
            }
        }
        break;

    case MenuPageId::LocationsRegions:
        if (act && static_cast<size_t>(sel) < catalog_.regions.size()) {
            PushPage(MenuPageId::LocationsDistricts, static_cast<size_t>(sel), 0);
        }
        break;

    case MenuPageId::LocationsDistricts:
        if (stepLeft) {
            frame.selected = std::max(0, frame.selected - kMaxVisibleRows);
            AdjustScroll(count);
        } else if (stepRight) {
            frame.selected = std::min(count - 1, frame.selected + kMaxVisibleRows);
            AdjustScroll(count);
        } else if (act && frame.regionIdx < catalog_.regions.size()) {
            const auto& reg = catalog_.regions[frame.regionIdx];
            if (static_cast<size_t>(sel) < reg.districts.size()) {
                PushPage(MenuPageId::LocationsPlaces, frame.regionIdx, static_cast<size_t>(sel));
            }
        }
        break;

    case MenuPageId::LocationsPlaces:
        if (stepLeft) {
            frame.selected = std::max(0, frame.selected - kMaxVisibleRows);
            AdjustScroll(count);
        } else if (stepRight) {
            frame.selected = std::min(count - 1, frame.selected + kMaxVisibleRows);
            AdjustScroll(count);
        } else if (act && frame.regionIdx < catalog_.regions.size()) {
            const auto& reg = catalog_.regions[frame.regionIdx];
            if (frame.districtIdx < reg.districts.size()) {
                const auto& dist = reg.districts[frame.districtIdx];
                if (static_cast<size_t>(sel) < dist.places.size()) {
                    const auto& loc = dist.places[static_cast<size_t>(sel)];
                    (void)features.TeleportToCoords(mem, loc.position, loc.hasZ, loc.name, true);
                }
            }
        }
        break;

    case MenuPageId::Settings:
        if (sel == 0 && (act || stepLeft || stepRight)) {
            const int delta = stepLeft ? -1 : +1;
            settings_.theme = StepStarTheme(settings_.theme, delta);
            const auto& pal = GetStarTheme(settings_.theme);
            features.SetStatusBanner(std::string("Theme: ") + pal.configKey, true);
            SaveSettingsSnapshot(features);
        } else if (sel == 1 && (act || stepLeft || stepRight)) {
            settings_.rememberOptions = !settings_.rememberOptions;
            features.SetStatusBanner(
                settings_.rememberOptions ? "Remember Options: ON (saved to star_settings.ini)"
                                          : "Remember Options: OFF",
                true);
            SaveSettingsSnapshot(features);
        } else if (sel == 2 && act) {
            replayIntroRequested_ = true;
        } else if (sel == 3 && act) {
            features.RestoreAll(mem);
            features.SetNoClipSpeedMps(18.0f);
            features.SetPartnerAutoTp(true);
            features.SetFovDegrees(90.0f, mem, false);
            settings_ = StarSettings{};
            SaveSettingsSnapshot(features);
            features.SetStatusBanner("Reset Star: all patches restored & defaults applied", true);
        }
        break;
    }

    return false;
}

MenuPageView MenuController::BuildCurrentPageView(const FeatureTelemetry& telemetry) const {
    MenuPageView view{};
    view.maxVisibleRows = kMaxVisibleRows;
    if (stack_.empty()) return view;

    const NavFrame& f = stack_.back();
    view.selectedIndex = f.selected;
    view.scrollOffset = f.scroll;

    switch (f.page) {
    case MenuPageId::Main:
        view.title = L"MAIN MENU";
        view.breadcrumb = L"STAR";
        view.rows = {
            {
                L"Player",
                L"\x203A",
                RowPillStyle::SubmenuArrow,
                false,
                L"God Mode for Lucia & Jason, NoClip flight, flight speed, Partner Auto-TP, and instant heal."
            },
            {
                L"Camera & View",
                L"\x203A",
                RowPillStyle::SubmenuArrow,
                false,
                L"Ultra-Wide vertical FOV override (45 to 130 deg) with quick presets and clean default restore."
            },
            {
                L"Teleport",
                L"\x203A",
                RowPillStyle::SubmenuArrow,
                false,
                L"Map Waypoint teleport, Undo Last Teleport, Saved Spots, and 1,414 categorized Leonida landmarks."
            },
            {
                L"Settings",
                L"\x203A",
                RowPillStyle::SubmenuArrow,
                false,
                L"Switch Star themes live, configure Remember Options persistence, replay the intro, or Reset Star."
            }
        };
        break;

    case MenuPageId::Player: {
        wchar_t speedBuf[32]{};
        swprintf_s(speedBuf, L"< %.0f m/s >", telemetry.noClipSpeedMps);
        view.title = L"PLAYER";
        view.breadcrumb = L"STAR  \x203A  PLAYER";
        view.rows = {
            {
                L"God Mode (Lucia & Jason)",
                telemetry.godModeEnabled ? L"ON" : L"OFF",
                telemetry.godModeEnabled ? RowPillStyle::On : RowPillStyle::Off,
                false,
                L"Native invincibility + proofs + obfuscated CHealth lock so both leads take zero damage and no wound decals."
            },
            {
                L"NoClip (Free Fly)",
                telemetry.noClipEnabled ? L"ON" : L"OFF",
                telemetry.noClipEnabled ? RowPillStyle::On : RowPillStyle::Off,
                false,
                L"Complete collision disable + zero gravity (WASD move, Space up, LCtrl down, LShift boost, LAlt slow)."
            },
            {
                L"NoClip Flight Speed",
                speedBuf,
                RowPillStyle::Accent,
                false,
                L"Adjust base NoClip flight speed (6 to 60 m/s) using LEFT / RIGHT arrows (or Numpad 4 / 6)."
            },
            {
                L"Partner Auto-TP",
                telemetry.partnerAutoTp ? L"ON" : L"OFF",
                telemetry.partnerAutoTp ? RowPillStyle::On : RowPillStyle::Off,
                false,
                L"Automatically teleports your partner beside you on NoClip landing or Teleport if within 40 m."
            },
            {
                L"Heal Characters Now",
                L"HEAL",
                RowPillStyle::Accent,
                false,
                L"Instantly refills Lucia and Jason to maximum health without keeping God Mode active."
            }
        };
        break;
    }

    case MenuPageId::Camera: {
        wchar_t fovBuf[32]{};
        if (telemetry.fovEnabled) {
            swprintf_s(fovBuf, L"< %.0f\x00B0 >", telemetry.targetFovDegrees);
        } else {
            swprintf_s(fovBuf, L"OFF %.0f\x00B0", telemetry.targetFovDegrees);
        }
        view.title = L"CAMERA & VIEW";
        view.breadcrumb = L"STAR  \x203A  CAMERA & VIEW";
        view.rows = {
            {
                L"Ultra-Wide FOV",
                fovBuf,
                telemetry.fovEnabled ? RowPillStyle::On : RowPillStyle::Off,
                false,
                L"Overrides FocalLengthToFov (45 to 130 deg vertical). ENTER toggles ON/OFF; LEFT/RIGHT steps 5 deg."
            },
            {
                L"Preset: Standard",
                L"55\x00B0",
                RowPillStyle::Accent,
                false,
                L"Applies a subtle 55 deg vertical FOV (~85 deg horizontal on 16:9)."
            },
            {
                L"Preset: Wide",
                L"80\x00B0",
                RowPillStyle::Accent,
                false,
                L"Applies an 80 deg vertical FOV (~112 deg horizontal on 16:9)."
            },
            {
                L"Preset: Ultra-Wide",
                L"100\x00B0",
                RowPillStyle::Accent,
                false,
                L"Applies a 100 deg vertical FOV (~130 deg horizontal on 16:9)."
            },
            {
                L"Preset: Super Wide",
                L"125\x00B0",
                RowPillStyle::Accent,
                false,
                L"Applies an extreme 125 deg vertical FOV (~149 deg horizontal on 16:9)."
            }
        };
        break;
    }

    case MenuPageId::Teleport: {
        wchar_t locCountBuf[32]{};
        swprintf_s(locCountBuf, L"%zu \x203A", catalog_.totalPlaces);
        wchar_t spotCountBuf[32]{};
        swprintf_s(spotCountBuf, L"%zu \x203A", bookmarks_.size());
        view.title = L"TELEPORT";
        view.breadcrumb = L"STAR  \x203A  TELEPORT";
        view.rows = {
            {
                L"Map Waypoint",
                telemetry.mapWaypointActive ? L"READY" : L"NO MARK",
                telemetry.mapWaypointActive ? RowPillStyle::Accent : RowPillStyle::Muted,
                false,
                telemetry.mapWaypointActive
                    ? L"Active waypoint detected. Press ENTER to teleport with 4s landing grace and Partner Auto-TP."
                    : L"Place a marker on the pause map first, then press ENTER to teleport straight there."
            },
            {
                L"Undo Last Teleport",
                telemetry.canUndoTeleport ? L"UNDO" : L"NONE",
                telemetry.canUndoTeleport ? RowPillStyle::Accent : RowPillStyle::Muted,
                false,
                L"Snaps you (and your nearby partner) back to the position you teleported from."
            },
            {
                L"Saved Spots",
                spotCountBuf,
                RowPillStyle::SubmenuArrow,
                false,
                L"Save your current coordinates to star_bookmarks.ini and teleport back anytime."
            },
            {
                L"Locations (Leonida)",
                locCountBuf,
                RowPillStyle::SubmenuArrow,
                false,
                L"Browse 1,414 named GTA VI locations by Region & District (CC BY 4.0 gtadb.org / Kerosene catalog)."
            }
        };
        break;
    }

    case MenuPageId::SavedSpots: {
        view.title = L"SAVED SPOTS";
        view.breadcrumb = L"STAR  \x203A  TELEPORT  \x203A  SAVED SPOTS";
        view.rows.push_back({
            L"Save Current Position",
            L"SAVE",
            RowPillStyle::Accent,
            false,
            L"Captures your current world position and appends it to star_bookmarks.ini."
        });
        if (!bookmarks_.empty()) {
            view.rows.push_back({
                L"Delete Last Saved Spot",
                L"DEL",
                RowPillStyle::Off,
                false,
                L"Removes the most recently added bookmark from star_bookmarks.ini."
            });
            for (const auto& bm : bookmarks_) {
                wchar_t descBuf[128]{};
                swprintf_s(
                    descBuf,
                    L"Saved coordinates: (%.1f, %.1f, %.1f). Press ENTER to teleport here.",
                    bm.position.x,
                    bm.position.y,
                    bm.position.z);
                view.rows.push_back({
                    Utf8ToWideLocal(bm.name),
                    L"TP",
                    RowPillStyle::Accent,
                    false,
                    descBuf
                });
            }
        }
        break;
    }

    case MenuPageId::LocationsRegions:
        view.title = L"LOCATIONS";
        view.breadcrumb = L"STAR  \x203A  TELEPORT  \x203A  LOCATIONS";
        if (catalog_.regions.empty()) {
            view.rows.push_back({
                L"No locations.txt loaded",
                L"N/A",
                RowPillStyle::Muted,
                false,
                L"Place data\\locations.txt beside Star.exe to enable the 1,414-location browser."
            });
        } else {
            for (const auto& r : catalog_.regions) {
                wchar_t countBuf[32]{};
                swprintf_s(countBuf, L"%zu \x203A", r.totalPlaces);
                wchar_t descBuf[160]{};
                swprintf_s(
                    descBuf,
                    L"%zu districts, %zu landmarks. Press ENTER to browse districts in this region.",
                    r.districts.size(),
                    r.totalPlaces);
                view.rows.push_back({
                    Utf8ToWideLocal(r.name),
                    countBuf,
                    RowPillStyle::SubmenuArrow,
                    false,
                    descBuf
                });
            }
        }
        break;

    case MenuPageId::LocationsDistricts:
        view.title = L"DISTRICTS";
        if (f.regionIdx < catalog_.regions.size()) {
            const auto& reg = catalog_.regions[f.regionIdx];
            view.breadcrumb = L"LOCATIONS  \x203A  " + ToUpperAscii(Utf8ToWideLocal(reg.name));
            for (const auto& d : reg.districts) {
                wchar_t countBuf[32]{};
                swprintf_s(countBuf, L"%zu \x203A", d.places.size());
                wchar_t descBuf[160]{};
                swprintf_s(
                    descBuf,
                    L"%zu landmarks in %s. Use LEFT/RIGHT or PgUp/PgDn to jump pages.",
                    d.places.size(),
                    Utf8ToWideLocal(d.name).c_str());
                view.rows.push_back({
                    Utf8ToWideLocal(d.name),
                    countBuf,
                    RowPillStyle::SubmenuArrow,
                    false,
                    descBuf
                });
            }
        }
        break;

    case MenuPageId::LocationsPlaces:
        view.title = L"LANDMARKS";
        if (f.regionIdx < catalog_.regions.size() &&
            f.districtIdx < catalog_.regions[f.regionIdx].districts.size()) {
            const auto& dist = catalog_.regions[f.regionIdx].districts[f.districtIdx];
            view.breadcrumb = L"LOCATIONS  \x203A  " + ToUpperAscii(Utf8ToWideLocal(dist.name));
            for (const auto& loc : dist.places) {
                wchar_t descBuf[220]{};
                const std::wstring areaW = Utf8ToWideLocal(loc.area.empty() ? loc.category : loc.area);
                swprintf_s(
                    descBuf,
                    L"%s  (%.0f, %.0f)  |  %s  Use LEFT/RIGHT to page-jump.",
                    areaW.c_str(),
                    loc.position.x,
                    loc.position.y,
                    loc.unconfirmed
                        ? L"Community position (EXP): uses 45m safe drop + 4s GodMode grace."
                        : L"Press ENTER to teleport with 4s landing grace + Partner Auto-TP.");
                view.rows.push_back({
                    Utf8ToWideLocal(loc.name),
                    L"TP",
                    RowPillStyle::Accent,
                    loc.unconfirmed,
                    descBuf
                });
            }
        }
        break;

    case MenuPageId::Settings: {
        const auto& pal = GetStarTheme(settings_.theme);
        std::wstring themePill = std::wstring(L"< ") + pal.displayName + L" >";
        view.title = L"SETTINGS";
        view.breadcrumb = L"STAR  \x203A  SETTINGS";
        view.rows = {
            {
                L"Theme",
                themePill,
                RowPillStyle::Accent,
                false,
                L"Cycle between 6 smooth Star themes (Royal Amethyst, Pearl Violet, Vice Sunset, Starlight Gold, Midnight Ocean, Obsidian Crimson)."
            },
            {
                L"Remember Options",
                settings_.rememberOptions ? L"ON" : L"OFF",
                settings_.rememberOptions ? RowPillStyle::On : RowPillStyle::Off,
                false,
                L"Saves your theme, God Mode, FOV, NoClip speed, and Partner Auto-TP to star_settings.ini between sessions."
            },
            {
                L"Replay Startup Intro",
                L"PLAY",
                RowPillStyle::Accent,
                false,
                L"Replays the Star cosmic Vice City Direct2D startup animation right now."
            },
            {
                L"Reset Star",
                L"RESET",
                RowPillStyle::Off,
                false,
                L"Cleanly restores all memory patches and flags, disables active cheats, and resets Star to defaults."
            }
        };
        break;
    }
    }

    return view;
}

} // namespace gta6
