// Compile the production overlay against the offline ViceHook test doubles below.
// The benchmark excludes actual GPU, game and ViceHook execution time.
#include "StarAsiMain.cpp"
#include <set>
#include <cassert>
#include <iostream>
#include <filesystem>
#include <fstream>
static unsigned calls=0, draws=0, plain=0;
static std::vector<std::string> textures;
std::ofstream output;
void nativeInit(uint64_t){++calls;}
void nativePush64(uint64_t){}
uint64_t* nativeCall(){static uint64_t cells[8]={1}; return cells;}
void scriptRegister(HMODULE,void(*)()){}
void scriptUnregister(HMODULE){}
void scriptWait(DWORD){}
void keyboardHandlerRegister(KeyboardHandler){}
void keyboardHandlerUnregister(KeyboardHandler){}
void blockGameInput(uint32_t){}
uint32_t getGameVersion(){return 0;}
void* getGameBase(){return nullptr;}
BOOL spawnVehicle(uint64_t,Vector3,float,Vehicle*){return FALSE;}
BOOL spawnPed(uint64_t,Vector3,float,Ped*){return FALSE;}
void showNotification(const char*){++plain;}
void logLine(const char*){}
int createTexture(const char* name){
    const auto file=std::filesystem::path(name).filename();
    assert(std::filesystem::exists(std::filesystem::path("data/themes")/file));
    textures.push_back(file.string());
    return static_cast<int>(textures.size()-1);
}
void drawText(const char* s,float x,float y,float h,uint32_t color,int align){
    assert(x>=0&&y>=0&&x<=1&&y+h<=1); ++draws;
    if(output.is_open()) output<<"T\t"<<1920*x<<'\t'<<1080*y<<'\t'<<1080*h<<'\t'<<color<<'\t'<<align<<'\t'<<s<<'\n';
}
void drawRect(float,float,float,float,uint32_t){assert(false);}
void drawImage(int t,float x,float y,float w,float h,float a){
    assert(x>=-0.002f&&y>=0&&x+w<=1.0001f&&y+h<=1.0001f&&a>=0&&a<=1);++draws;
    if(output.is_open())output<<"I\t"<<1920*x<<'\t'<<1080*y<<'\t'<<1920*w<<'\t'<<1080*h<<'\t'<<a<<'\t'<<textures.at(t)<<'\n';
}
int main(){
    StarAsiApp app;
    app.LoadThemeTextures();
    std::cout<<"Startup textures "<<textures.size()<<"\n";
    app.locations=LoadLocationsCatalogFile(L"data/locations.txt");
    app.vehicles=LoadVehiclesCatalogFile(L"data/vehicles.txt");
    app.allWeapons=LoadWeaponsCatalogFile(L"data/weapons.txt");
    app.equipment=LoadEquipmentCatalogFile(L"data/equipment.txt");
    assert(app.vehicles.totalVehicles==361);
    assert(app.allWeapons.size()==130);
    assert(app.equipment.totalItems==60 && app.equipment.categories.size()==3);
    app.stack={{AsiPage::Main}}; app.introActive=false;
    for(int i=0;i<600;i++) app.Frame(1.f/60);
    assert(calls==0 && draws==0);
    std::cout<<"Closed game API calls per 600 ticks "<<calls<<"\n";
    app.menuOpen=true;
    for(auto p:{AsiPage::Main,AsiPage::Player,AsiPage::WeaponList}){
        app.stack={{p}};app.havePage=false;
        for(int i=0;i<60;i++)app.Frame(1.f/60);
        calls=draws=0;
        constexpr int n=8000;
        auto start=std::chrono::steady_clock::now();
        for(int i=0;i<n;i++)app.Frame(1.f/60);
        auto us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/n;
        std::cout<<"Page "<<int(p)<<" rows "<<app.visible.total<<" us/frame "<<us<<" API calls "<<calls<<" draws "<<draws<<"\n";
    }
    assert(textures.size()==41);
    auto key=[&](DWORD k){OnKeyEvent(k,0,0,0,0,0,0);app.Frame(.016f);};
    auto& state=app.engine.State();
    app.stack={{AsiPage::Main}};app.havePage=false;app.Frame(.016f);
    key(VK_RETURN);assert(app.visible.page==AsiPage::Player);
    key(VK_DOWN);key(VK_DOWN);key(VK_DOWN);key(VK_DOWN);key(VK_RETURN);
    assert(state.noRagdoll && state.noticeKind==NoticeKind::Enabled && app.visible.rows[4].pill=="ON");
    key(VK_RETURN);
    assert(!state.noRagdoll && state.noticeKind==NoticeKind::Disabled && app.visible.rows[4].pill=="OFF");
    key(VK_F4);assert(!app.menuOpen);for(int i=0;i<20;i++)app.Frame(.016f);
    draws=0;app.Frame(.016f);assert(draws>0);
    for(int i=0;i<140;i++)app.Frame(.016f);
    draws=calls=0;app.Frame(.016f);assert(!draws&&!calls);
    key(VK_GAMEPAD_RIGHT_SHOULDER);key(VK_GAMEPAD_DPAD_LEFT);assert(app.menuOpen);
    OnKeyEvent(VK_GAMEPAD_RIGHT_SHOULDER,0,0,0,0,0,1);
    key(VK_BACK);assert(app.visible.page==AsiPage::Main);
    g_padHints=false;
    auto view=[&](NavFrame f) {
        app.stack={f};app.havePage=false;app.pagePhase=app.openPhase=1;
        app.DrawOverlay(.016f,GetStarTheme(app.settings.theme));
        assert(app.visible.rows.size()<=10);
    };
    for(int t=0;t<7;t++){
        app.settings.theme=static_cast<StarThemeId>(t);
        for(int p=0;p<31;p++){
            view({static_cast<AsiPage>(p)});
            int count=app.visible.total;
            for(int i=0;i<count;i++)view({static_cast<AsiPage>(p),i});
        }
        auto notice=[&](int n){
            state.statusTimer=state.noticeDuration*.68f;
            output.open(std::filesystem::path("build/tests") / (std::to_string(t)+"-"+std::to_string(n)+".txt"));
            app.DrawNotice(GetStarTheme(app.settings.theme));output.close();
        };
        app.engine.SetToggle("Infinite Stamina",true);notice(0);
        app.engine.SetToggle("Infinite Stamina",false);notice(1);
        app.engine.SetBanner("Place a waypoint on the map first",false);notice(2);
        app.engine.SetBanner("Theme changed");notice(3);
    }
    assert(textures.size()==131 && std::set<std::string>(textures.begin(),textures.end()).size()==131 && plain==0);
    state.statusTimer=0;int places=0;
    for(size_t r=0;r<app.locations.regions.size();r++){
        auto& region=app.locations.regions[r];
        for(size_t d=0;d<region.districts.size();d++){
            auto& district=region.districts[d];
            for(int i=0;i<int(district.places.size());i++){
                view({AsiPage::LocPlaces,i,0,r,d});++places;
                assert(app.visible.rows.at(i-app.visible.scroll).label==district.places[i].name);
            }
        }
    }
    assert(places==int(app.locations.totalPlaces) && places>0);view({AsiPage::WeaponList});key(VK_RIGHT);
    assert(app.visible.selected==10 && app.visible.scroll==1);key(VK_UP);
    assert(app.visible.selected==9);key(VK_PRIOR);key(VK_UP);assert(app.visible.selected==int(app.validWeapons.size())-1);
    view({AsiPage::World});state.clockHour=18;app.UpdatePage(.016f);
    assert(app.visible.rows[3].pill=="< 18:00 >");
    view({AsiPage::Teleport});state.waypointActive=false;app.UpdatePage(.016f);
    assert(app.visible.rows[0].pill=="NO MARK");
    state.waypointActive=true;app.UpdatePage(.016f);assert(app.visible.rows[0].pill=="READY");
    view({AsiPage::Player});state.wantedLevel=4;app.UpdatePage(.016f);
    assert(app.visible.rows[9].pill=="< 4* >");

    // Verify pure Silent Aim math + HUD draw path
    assert(std::fabs(SilentAimAngleDeg({0,0,0}, {0,1,0}, {0,10,0})) < 0.01f);
    assert(std::fabs(SilentAimAngleDeg({0,0,0}, {0,1,0}, {10,10,0}) - 45.0f) < 0.05f);
    assert(SilentAimScreenRadiusY(12.0f, 55.0f) > 0.15f && SilentAimScreenRadiusY(12.0f, 55.0f) < 0.25f);
    Vec3 off2[2]{};
    assert(GetSilentAimLocalOffsets(0, off2) == 1 && off2[0].z > 0.5f);
    assert(GetSilentAimLocalOffsets(1, off2) == 1 && off2[0].z > 0.1f && off2[0].z < 0.4f);
    assert(GetSilentAimLocalOffsets(2, off2) == 2 && off2[0].x < 0.0f && off2[1].x > 0.0f);
    assert(GetSilentAimLocalOffsets(3, off2) == 2 && off2[0].z < -0.2f && off2[1].z < -0.2f);

    state.silentAimMode = SilentAimMode::Bullet;
    state.silentAimArmed = true;
    state.silentAimLocked = true;
    state.silentAimFovRadiusY = SilentAimScreenRadiusY(12.0f, 55.0f);
    state.silentAimLockSx = 0.52f;
    state.silentAimLockSy = 0.48f;
    draws = 0;
    app.DrawSilentAimHud();
    assert(draws == 2);
    state.silentAimMode = SilentAimMode::Off;
    state.silentAimArmed = false;
    state.silentAimLocked = false;

    // Verify Fight Club MMA pure math & HUD rendering
    assert(IsNearFightClubVenue({-1169.4f, 1236.3f, 4.185f}));
    assert(IsNearFightClubVenue({-2820.0f, -3344.0f, 5.4f}));
    assert(IsNearFightClubVenue({305.0f, -1510.0f, 1.4f}));
    assert(!IsNearFightClubVenue({0.0f, 0.0f, 0.0f}));
    const auto cage = FindFightClubVenue({-1169.4f, 1236.3f, 4.185f});
    assert(cage.has_value() && std::fabs(cage->radius - 3.5f) < 0.01f);
    assert(!FindFightClubVenue({0.0f, 0.0f, 0.0f}).has_value());

    // Verified 1.0.2.1 directional CActionResult hash selection (target facing North = 0 deg)
    assert(SelectDirectionalGrappleAction({0, 2, 0}, {0, 0, 0}, 0.0f, 0) == 0xD3002C88U);  // front mount
    assert(SelectDirectionalGrappleAction({0, -2, 0}, {0, 0, 0}, 0.0f, 0) == 0xCB147BECU); // back mount
    assert(SelectDirectionalGrappleAction({2, 0, 0}, {0, 0, 0}, 0.0f, 0) == 0xB9315350U);  // right side
    assert(SelectDirectionalGrappleAction({-2, 0, 0}, {0, 0, 0}, 0.0f, 0) == 0x5729CA1EU); // left side
    assert(SelectDirectionalGrappleAction({0, 2, 0}, {0, 0, 0}, 0.0f, 1) == 0x67FA33F0U);  // front takedown
    assert(SelectDirectionalGrappleAction({0, -2, 0}, {0, 0, 0}, 0.0f, 1) == 0x7D365047U); // rear takedown
    assert(SelectDirectionalGrappleAction({0, -2, 0}, {0, 0, 0}, 0.0f, 2) == 0x5B29E50EU); // rear choke entry
    assert(SelectDirectionalGrappleAction({0, 2, 0}, {0, 0, 0}, 0.0f, 3) == 0xDF8031E7U);  // grapple heavy KO
    assert(SelectDirectionalGrappleAction({0, -2, 0}, {0, 0, 0}, 0.0f, 3) == 0xD665CDEFU); // back suplex takedown

    const MmaDifficultyTuning tNorm = GetMmaDifficultyTuning(0);
    const MmaDifficultyTuning tHard = GetMmaDifficultyTuning(1);
    const MmaDifficultyTuning tChamp = GetMmaDifficultyTuning(2);
    assert(tChamp.oppHpScale > tHard.oppHpScale && tHard.oppHpScale > tNorm.oppHpScale);
    assert(tChamp.aiMeleeDmgMult > tHard.aiMeleeDmgMult && tChamp.aiGrappleBaseSec < tNorm.aiGrappleBaseSec);

    const Vec3 tdImp = ComputeTakedownImpulse({0, 0, 0}, {0, 2, 0});
    assert(tdImp.y > 3.5f && tdImp.y < 5.0f && tdImp.z < -5.0f);
    const Vec3 nudged = ComputeRingCenterNudge({-1166.0f, 1236.3f, 4.185f}, *cage, 0.80f);
    assert(Distance(nudged, cage->center) < Distance({-1166.0f, 1236.3f, 4.185f}, cage->center));
    assert(std::fabs(nudged.z - 4.185f) < 0.001f);
    const Vec3 pushedOut = ComputeCrowdPushOut({-1168.0f, 1236.3f, 4.185f}, *cage, 0.65f);
    assert(Distance(pushedOut, cage->center) > cage->radius + 0.5f);

    assert(ComputeTakedownPostHp(200, 200, 12) == 188);
    assert(ComputeTakedownPostHp(90, 200, 80) == 50); // early slam preserves 25% floor for ground fight
    assert(ComputeTakedownPostHp(50, 200, 60) == 0);  // hurt opponent (<=35% HP) can be finished
    assert(ComputeGroundPoundPostHp(40, 11) == 29 && ComputeGroundPoundPostHp(10, 11) == 0);
    const float c1 = AdvanceChokeProgress(0.0f, 0.1f, true, 4.5f);
    assert(c1 > 0.015f && AdvanceChokeProgress(c1, 0.1f, false) < c1);

    state.mmaEnabled = true;
    state.mmaInFight = true;
    state.mmaOppGrounded = true;
    state.mmaChokeProgress = 0.0f;
    app.menuOpen = false;
    draws = 0;
    app.DrawMmaHud(GetStarTheme(app.settings.theme));
    assert(draws >= 2);
    state.mmaChokeProgress = 0.65f;
    draws = 0;
    app.DrawMmaHud(GetStarTheme(app.settings.theme));
    assert(draws >= 4);
    state.mmaEnabled = false;
    state.mmaInFight = false;
    state.mmaChokeProgress = 0.0f;

    // Verify Criminal Profile & Character Stats pure math and page layout
    assert(MurmurMix32(2U) != 2U && MurmurMix32(4U) != MurmurMix32(5U));
    CriminalProfileThresholds pcfg{-100.0f, 100.0f, -80, -55, -30, true};
    assert(ClassifyCriminalProfileRank(50.0f, pcfg) == 7);
    assert(ClassifyCriminalProfileRank(0.0f, pcfg) == 7);
    assert(ClassifyCriminalProfileRank(-15.0f, pcfg) == 7);
    assert(ClassifyCriminalProfileRank(-40.0f, pcfg) == 5);
    assert(ClassifyCriminalProfileRank(-65.0f, pcfg) == 4);
    assert(ClassifyCriminalProfileRank(-90.0f, pcfg) == 2);
    const float scPro = ComputeCriminalProfilePresetScore(0, pcfg);
    const float scHrd = ComputeCriminalProfilePresetScore(1, pcfg);
    const float scVio = ComputeCriminalProfilePresetScore(2, pcfg);
    const float scPsy = ComputeCriminalProfilePresetScore(3, pcfg);
    const float scIrr = ComputeCriminalProfilePresetScore(4, pcfg);
    assert(scPro > scHrd && scHrd > scVio && scVio > scPsy && scPsy > scIrr);
    assert(ClassifyCriminalProfileRank(scPro, pcfg) == 7);
    assert(ClassifyCriminalProfileRank(scVio, pcfg) == 5);
    assert(ClassifyCriminalProfileRank(scPsy, pcfg) == 4);
    assert(ClassifyCriminalProfileRank(scIrr, pcfg) == 2);
    // Also test exact live 1.0.2.1 ProfileCfg bounds (-100..+10, thresholds -71, -41, -11)
    CriminalProfileThresholds liveCfg{-100.0f, 10.0f, -71, -41, -11, true};
    assert(ClassifyCriminalProfileRank(-89.5f, liveCfg) == 2); // Lucia live Irredeemable
    assert(ClassifyCriminalProfileRank(-54.1f, liveCfg) == 4); // Jason live Psycho
    assert(ClassifyCriminalProfileRank(-26.0f, liveCfg) == 5); // Violent
    assert(ClassifyCriminalProfileRank(10.0f, liveCfg) == 7);  // Professional
    assert(ComputeCriminalProfilePresetScore(0, liveCfg) == 10.0f);
    assert(ComputeCriminalProfilePresetScore(4, liveCfg) == -100.0f);
    assert(ClampCharacterStatRank(-10) == 0 && ClampCharacterStatRank(145) == 100 && ClampCharacterStatRank(65) == 65);
    app.menuOpen = true;
    view({AsiPage::StatsProfile});
    assert(app.visible.total == 14);

    // Verify new mega-update subsystems (pure offline math & parsers)
    // 1. Handling Tuner presets & gear math
    const auto drift = MakeHandlingPreset(HandlingPreset::Drift);
    assert(drift.reduceGrip && drift.steeringMult > 1.2f && drift.surfaceGrip == SurfaceGripPreset::WetStreet);
    const auto heavy = MakeHandlingPreset(HandlingPreset::HeavyRammer);
    assert(heavy.massMult >= 3.0f && heavy.powerMult >= 2.0f);
    assert(ComputeTunedGearCount(6, 2) == 8 && ComputeTunedGearCount(6, 10) == 10 && ComputeTunedGearCount(2, -5) == 1);
    assert(SurfaceGripFrictionValue(SurfaceGripPreset::Stock) < 0.0f);
    assert(SurfaceGripFrictionValue(SurfaceGripPreset::IceDrift) < SurfaceGripFrictionValue(SurfaceGripPreset::TrackSlicks));

    // 2. Star Radio helpers
    assert(IsSupportedRadioExtension(".mp3") && IsSupportedRadioExtension(".WAV") && !IsSupportedRadioExtension(".txt"));
    assert(FormatRadioTrackTitle("01 - Vice_City_Nights.mp3") == "01 - Vice City Nights");
    assert(SelectNextRadioTrackIndex(0, 5, false, false, 0) == 1);
    assert(SelectNextRadioTrackIndex(2, 5, false, true, 0) == 2);
    assert(VolumePercentToMciLevel(50) == 500 && VolumePercentToMciLevel(150) == 1000);

    // 3. Sandbox physics math
    const Vec3 tf = ComputeTornadoForce({5.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 28.0f, 34.0f);
    assert(tf.z > 0.0f && tf.y > 0.0f && tf.x < 0.0f);
    const Vec3 bh = ComputeBlackHoleForce({10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 36.0f, 48.0f);
    assert(bh.x < 0.0f);
    const Vec3 blast = ComputeBlackHoleBlastImpulse({10.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 36.0f, 48.0f);
    assert(blast.x > 0.0f);
    const Vec3 sp = ComputeSuperPunchImpulse({0.0f, 1.0f, 0.0f}, 42.0f);
    assert(sp.y > 20.0f && sp.z > 5.0f);
    assert(VehicleGunPresets().size() >= 8);

    // 4. Minimap Blips category collection & caps
    const auto fcBlips = CollectBlipPointsForCategory(app.locations, BlipCategory::FightClubs);
    assert(fcBlips.size() == 3);
    const auto bankBlips = CollectBlipPointsForCategory(app.locations, BlipCategory::BanksAndVaults);
    assert(!bankBlips.empty() && bankBlips.size() <= BlipCategoryCap(BlipCategory::BanksAndVaults));

    // 5. Bodyguards formation & weapon loadouts
    const Vec3 g0 = ComputeBodyguardWorldSpawnPos({100.0f, 200.0f, 10.0f}, 0.0f, 0, 4, 2.6f);
    assert(Distance(g0, {100.0f, 200.0f, 10.0f}) > 1.5f);
    assert(ShouldWarpBodyguardStraggler(60.0f) && !ShouldWarpBodyguardStraggler(15.0f));
    assert(ResolveBodyguardModelKey(BodyguardModelPreset::TacticalCrew, 0) != 0);
    assert(!GetBodyguardWeaponHashes(BodyguardWeaponPreset::HeavyTactical).empty());

    // 6. Saved Weapons Wheel INI round-trip & templates
    auto slots = MakeDefaultLoadoutSlots();
    slots[0].name = "Bank Raid";
    slots[0].weapons.push_back({"Carbine Rifle", 0x83BF0278u});
    const auto parsedSlots = ParseLoadouts(SerializeLoadouts(slots));
    assert(parsedSlots[0].name == "Bank Raid" && parsedSlots[0].weapons.size() == 1 && parsedSlots[0].weapons[0].hash == 0x83BF0278u);
    assert(LoadoutBuiltInTemplateCount() >= 4);

    // 7. Expanded 11-mode Bullet Modifiers & Kerosene Amber theme
    assert(std::string(StarNativeEngine::ImpactModeName(ImpactGunMode::Explosive)) == "Explosive");
    assert(std::string(StarNativeEngine::ImpactModeName(ImpactGunMode::ForceGun)) == "Force Gun");
    assert(GetStarTheme(StarThemeId::KeroseneAmber).id == StarThemeId::KeroseneAmber);

    std::cout<<"PASS 7 themes, 31 pages, "<<places<<" landmarks, 361 vehicles, 130 weapons, 60 equipment, Handling/Radio/Sandbox/Blips/Bodyguards/Loadouts/SilentAim/MMA/Stats math, 131 unique texture loads\n";
}

