#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace gta6 {

// Single source of truth for all build-dependent RVAs, struct offsets, and bitmasks.
// Every verified value below was confirmed against:
//   Binary : C:\Games\Grand Theft Auto VI\game\game_scarlett_master.exe
//   SHA256 : b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93
//   Preferred ImageBase : 0x140000000
//   Live runtime base   : loaded dynamically from <launcher>\logs\play.log
//                         ("mapped at 0x... (preferred 0x140000000)").
//
// Any field whose exact runtime meaning was NOT statically proven is stored as
// std::nullopt so "unset / unverified" is strictly distinguishable from 0.

struct BitMaskSpec {
    uint32_t offset = 0;
    uint32_t mask = 0;
    bool setToEnable = true;
};

struct OffsetsConfig {
    static constexpr std::string_view kExpectedBuildSha256 =
        "b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93";
    static constexpr uint64_t kPreferredImageBase = 0x140000000ULL;
    static constexpr uint32_t kMinPlausibleImageSize = 0x06000000U;
    static constexpr uint32_t kMaxPlausibleImageSize = 0x20000000U;

    // -------------------------------------------------------------------------
    // Core globals (RVAs relative to mapped game_scarlett_master.exe base)
    // -------------------------------------------------------------------------
    // Verified in live larp.exe & disassembly (0x1404B0334 GetPlayerPed).
    std::optional<uint64_t> rvaLocalPlayerPed = 0x0AB56E38ULL;

    // Verified in live larp.exe & disassembly (0x143CDFA1A).
    std::optional<uint64_t> rvaPedPool = 0x0ABB6918ULL;

    // Verified in live larp.exe (character roster manager: Jason & Lucia).
    std::optional<uint64_t> rvaCharacterRoster = 0x0A94B7A8ULL;

    // Verified in live larp.exe (CStatsDataMgr* & HUD skill tracker hash map at +0x58/+0x60).
    std::optional<uint64_t> rvaStatsDataMgr = 0x0A922F98ULL;
    std::optional<uint64_t> rvaHudSkillCacheCtx = 0x076D0328ULL;

    // Verified from 0x145049640 / 0x144DB7B80 / 0x1412B3D10 / 0x1452F71A0 (generic Entity ECS table).
    std::optional<uint64_t> rvaEntityEcsTable = 0x0ABBF3B0ULL;

    // Verified from 0x144DA6540 / 0x144E63D10 / 0x144D9F7C0 & live larp.exe PID 21348 (CPed ECS table).
    std::optional<uint64_t> rvaPedEcsStride = 0x0ABBEECCULL;
    std::optional<uint64_t> rvaPedEcsSlotTable = 0x0ABBEED8ULL;
    std::optional<uint64_t> rvaPedEcsPoolArr = 0x0ABBEEE8ULL;

    // Verified from 0x140D35050 / 0x144DB7A10 / 0x144FE37F0 / 0x144F1BF10 (CVehicle resolver & ECS table).
    std::optional<uint64_t> rvaResolveVehicleHandle = 0x00D35050ULL;
    std::optional<uint64_t> rvaVehEcsStride = 0x0ABBDFE4ULL;
    std::optional<uint64_t> rvaVehEcsSlotTable = 0x0ABBDFF0ULL;
    std::optional<uint64_t> rvaVehEcsPoolArr = 0x0ABBE000ULL;

    // Verified parStructure slots for modular CHandlingData Swiss-table (compIdx 0x17, 0x14020A1C0):
    std::optional<uint64_t> rvaParStructBaseHandling = 0x06DC9DC8ULL;       // hash 0xB4E0F8B0 (+0x08 fMass, +0x0C fDrag)
    std::optional<uint64_t> rvaParStructWheelCarHandling = 0x06DC9BC0ULL;   // hash 0xEDF48412 (+0x08 steer, +0x58/5C/60 driveBias, +0xB4 brake, +0xC4 handbrake, +0xF8 tracBias, +0x100 lowSpdLoss)
    std::optional<uint64_t> rvaParStructSuspensionHandling = 0x06C3C4F8ULL; // hash 0xBDAF2DC0 (+0x08 compDamp, +0x0C rebDamp, +0x9C raise, +0xAC antiRoll)
    std::optional<uint64_t> rvaParStructAeroHandling = 0x06C3A2A0ULL;       // hash 0x0DA11ED9 (+0x18 minDF, +0x1C maxDF, +0x20 maxSpd)

    // Verified from 0x140686700 / 0x1454AA3E0 (g_DoorSystem Swiss-table & g_ObjectPool for Open Nearest Vault).
    std::optional<uint64_t> rvaDoorMapGroupCount = 0x07C22880ULL;
    std::optional<uint64_t> rvaDoorMapGroupsPtr = 0x07C22888ULL;
    std::optional<uint64_t> rvaObjectPool = 0x0ABBE2E8ULL;

    // Vehicle ECS component indices (verified statically against game_scarlett_master.exe 1.0.2.1):
    uint32_t vehEcsCompIdxPhysics = 0x01U;     // +0x444 friction override, +0x460 top-speed mod
    uint32_t vehEcsCompIdxCheatCtrl = 0x0CU;   // +0xB8 cheat power, +0xFC bit 0x20 reduce grip
    uint32_t vehEcsCompIdxWindow = 0x0FU;      // +0x4CC..+0x4D7 window shatter immunity bytes (0x14528A800)
    uint32_t vehEcsCompIdxDrivetrain = 0x10U;  // +0x18->+0x9C fInitialDriveMaxFlatVel, +0x8C topSpdMult, +0xE4 topGear
    uint32_t vehEcsCompIdxHandling = 0x17U;    // +0x28 blockPtrs, +0x30 groupCount, +0x38 groups (stride 0x90)
    uint32_t vehEcsCompIdxWheel = 0x32U;       // +0x10 bit 0x20 tyresCannotBurst

    // Verified additional attribute indices (live Lucia attrComp + JOAAT verification):
    int attrIdxHunger = 9;       // 0x29734F72 HUNGER (0..100, default 50)
    int attrIdxFatigue = 10;     // 0x8642286D FATIGUE (0..100, default 50)
    int attrIdxDirtiness = 17;   // 0xB233D437 DIRTINESS (0..100, curve 0..10000)
    int attrIdxDirtiness2 = 23;  // 0xCB9621BA paired dirtiness/grime attribute

    // Verified from 0x145073C10 / 0x14422C83D (camGameplayDirector*).
    std::optional<uint64_t> rvaGameplayCamDirector = 0x099FECE8ULL;

    // Verified statically (0x140FBCF70) & live on larp.exe PID 11032:
    //   float FocalLengthToFov(float focalLength_mm) — only 3 callers (all cam*::Update).
    std::optional<uint64_t> rvaFocalLengthToFov = 0x00FBCF70ULL;

    // Verified statically (0x140D8A760, 0x140D8A770, 0x1422ADAB0, 0x1422E03C8) & live on PID 11032:
    //   g_WaypointMgr* global & CBlipCoordPosition vtable.
    std::optional<uint64_t> rvaWaypointMgr = 0x074FC268ULL;
    std::optional<uint64_t> rvaBlipCoordPosVtable = 0x066E0090ULL;

    // -------------------------------------------------------------------------
    // Character roster & Criminal Profile layout (verified in live larp.exe & 0x142852bc0, 0x1451ccc70)
    // -------------------------------------------------------------------------
    uint32_t rosterProfileCfgOff = 0x140;     // Criminal Profile tuning config* (0x1451ccc97)
    uint32_t profileCfgMinScoreOff = 0x20;    // float minScore (0x142848b3f)
    uint32_t profileCfgMaxScoreOff = 0x24;    // float maxScore (0x142848b81)
    uint32_t profileCfgNumGroupsOff = 0x28;   // uint32 Swiss-table group count (0x1451ccccc)
    uint32_t profileCfgGroupsPtrOff = 0x30;   // void* Swiss-table groups, stride 0x90 (0x1451ccd00)
    uint32_t rosterBlockCountOff = 0x148;
    uint32_t rosterBlocksPtrOff = 0x150;
    uint32_t rosterBlockStride = 0x1710;
    uint32_t rosterEntriesStartOff = 0x10;
    uint32_t rosterEntriesPerBlock = 16;
    uint32_t rosterEntryStride = 0x170;
    uint32_t rosterEntryPedHandleOff = 0x08;
    uint32_t rosterEntryCharHashOff = 0x14;
    uint32_t rosterEntrySaveAttrsOff = 0xB0;  // int32[37] saved attribute ranks (val+0xA8, CodeSaveBlocks[30])
    uint32_t rosterEntrySaveAttrsPedHandleOff = 0x144; // SaveAttrs.pedHandle (val+0x13C, 0x142852d31 & 0x145cd0d4a)
    uint32_t rosterEntryCrimScoreOff = 0x14C; // float Criminal Profile score (val+0x144, 0x14450fb70 & 0x142848c04)
    uint32_t rosterEntryCrimStateOff = 0x150; // int32 lock state (val+0x148, 3 = Irredeemable lock, 0x14450fbe0)
    uint32_t rosterEntryCrimLockBoolOff = 0x154; // uint8 lock bool (val+0x14C, 0x14450fba0)
    uint32_t keyJason = 0x257E5BACU;          // RosterByKey (0x141b36c20) Swiss-table key for Jason
    uint32_t keyLucia = 0x2FE5AF54U;          // RosterByKey (0x141b36c20) Swiss-table key for Lucia
    uint32_t hashJason = 0x072B3FF4U;
    uint32_t hashLucia = 0xD058819FU;
    uint32_t catJason = 0x25350E5CU;          // CStatsDataMgr category hash for Jason
    uint32_t catLucia = 0xB3634B85U;          // CStatsDataMgr category hash for Lucia
    uint32_t statBaseRank = 0xE118B47EU;      // CStatsDataMgr base hash for skill RANK
    uint32_t statBasePoints = 0x87F41B44U;    // CStatsDataMgr base hash for skill POINTS
    // Verified skill stat keys: HEALTHMAX, STAMINAMAX, group_B Endurance, SPECIALABILITYMAX
    std::array<uint32_t, 4> skillStatKeys = {
        0x9DCAFF51U, 0xBCE54899U, 0x5370CE85U, 0x3FCF821AU
    };
    // CPedAttributeComponent (CPed ECS slot 8, verified live in max_both_skills_live.cpp)
    uint32_t pedEcsCompIdxAttributes = 8U;
    uint32_t attrCompPtrArrayOff = 0x30;      // CAttribute* [37]
    uint32_t attrDefPtrOff = 0x10;
    uint32_t attrDefHashOff = 0x08;
    uint32_t attrDefCurveOff = 0x10;
    uint32_t attrBaseRankOff = 0x18;
    uint32_t attrBonusRankOff = 0x1C;
    uint32_t attrMaxRankOff = 0x28;
    uint32_t attrPointsOff = 0x2C;
    uint32_t attrCurPtsOff = 0x30;
    uint32_t attrNextPtsOff = 0x34;
    // Verified live 1.0.2.1 attribute indices (from PedAttrComp + JOAAT verification):
    int attrIdxHealth = 0;       // paired with 30 (HEALTHMAX)
    int attrIdxStamina = 1;      // paired with 31 (STAMINAMAX)
    int attrIdxEndurance = 2;    // paired with 32 (group_B Endurance)
    int attrIdxFocus = 3;        // paired with 33 (SPECIALABILITYMAX)
    int attrIdxBodyWeight = 14;  // 0x0E1FE309 BODYWEIGHT (0..100, default 40)
    int attrIdxStrength = 19;    // 0xFF1C4627 STRENGTH (0..100, default 50)
    int attrIdxGrit = 20;        // 0xFA13271A GRIT (0..100, default 50)
    int attrIdxBodyMuscle = 29;  // 0x4743F50A BODYMUSCLE (0..100, Jason 100 / Lucia 40)
    int attrIdxSkillBase = 30;   // 30..33 mirror 0..3 and feed HUD skill tracker cache

    // -------------------------------------------------------------------------
    // CPedPool layout (verified in live larp.exe & 0x143C29F10)
    // -------------------------------------------------------------------------
    uint32_t poolArrayOff = 0x00;
    uint32_t poolElemSizeOff = 0x08;
    uint32_t poolFlagsArrOff = 0x28;
    uint32_t poolFlagsMaskOff = 0x30;

    // -------------------------------------------------------------------------
    // CEntity / CPed offsets (verified from 0x14011D0A0, 0x144DC3790, 0x140604BF0, 0x140C53250, 0x140D0F1E0)
    // -------------------------------------------------------------------------
    uint32_t entityExtensionsPtrOff = 0x28;  // fwExtensionList* (verified 0x140D0F1F4 -> 0x1450705C0)
    uint32_t entityTypeOff = 0x30;           // uint8_t (3 == PED, verified 0x1400519F8)
    uint8_t entityTypePed = 3;
    // CEntity+0x31 bits 1..2 (mask 0x06):
    //   0x02 = normal collision enabled (0x141827646)
    //   0x00 = partial disable (leaves 0x230000 static world collision active at 0x140C534D8!)
    //   0x04 = complete collision disable (bCompletely=true, 0x140604C04..C2A & 0x140C532A5/47A)
    uint32_t entityCollisionStateOff = 0x31;
    uint8_t entityCollisionStateMask = 0x06;
    uint8_t entityCollisionStateCompleteBit = 0x04;
    uint32_t entityPhInstOff = 0x38;         // phInst* (verified 0x143C277DC, 0x142080961)
    uint32_t entityRightVecOff = 0x40;       // Vec3V right (verified 0x14011D0AE)
    uint32_t entityForwardVecOff = 0x50;     // Vec3V forward (verified 0x14011D0AE)
    uint32_t entityUpVecOff = 0x60;          // Vec3V up (verified 0x14011D0A9)
    uint32_t entityPackedPosOff = 0x70;      // PackedWorldPos (verified 0x144DC3790)
    uint32_t entityComponentHandleOff = 0x9C;// uint32_t ECS handle (verified everywhere)
    uint32_t entityCollisionReasonOff = 0xB9;// uint8_t reason bits; 0x40 = script disable (0x140604D1E, 0x14056AC1B)
    uint8_t entityCollisionReasonScriptBit = 0x40;

    // Verified from 0x144DC3790 + 0x146159C90: worldXY = localXY + int16(cellXY) * 32.0f
    float worldCellSizeXY = 32.0f;

    // -------------------------------------------------------------------------
    // Generic Entity ECS table & CPed ECS table layout (verified 0x145049640, 0x1452F71A0, 0x144DA6540)
    // -------------------------------------------------------------------------
    uint32_t ecsTypeEntryStride = 0x238;
    uint32_t ecsTypeStrideOff = 0x14;        // uint32_t component count per entity
    uint32_t ecsTypeSlotTableOff = 0x20;     // uint16_t* slot indices
    uint32_t ecsTypePoolArrOff = 0x30;       // { uint64_t base; uint64_t elemSize; }[]
    uint32_t ecsCompIdxMultiColOff = 0x45;   // byte compIdx for multi-phInst collision list (0x144E525D0, 0x140C53343)
    uint32_t ecsCompIdxDamageOff = 0x4D;     // byte compIdx for CEntityDamageComponent (0x145049640)
    uint32_t ecsCompIdxProofsOff = 0x4F;     // byte compIdx for Entity Proofs/Invincibility component (0x1452F71A0)
    uint32_t ecsCompIdxScriptFlagsOff = 0x5A;// byte compIdx for Entity freeze/gravity flags (0x140A0AA60)
    uint32_t ecsCompIdxPhysObjOff = 0x66;    // byte compIdx for CPhysicsObjectComponent velocity (0x1450BB780)
    uint32_t ecsCompIdxPhysicsOff = 0x73;    // byte compIdx for CPhysicsComponent (0x1412B3D10)

    // Specialized CPed ECS component indices (table 0x0ABBEECC/D8/E8, verified live on PID 21348 & disassembly)
    uint32_t pedEcsCompIdxConfigFlags = 0x25;// 0x144FA1860 -> +0xE40 bit 8 (0x100) frozen flag (0x140AE22A8)
    uint32_t pedEcsCompIdxMotion = 0x2C;     // 0x144D9F7C0 -> +0x1D30 motion velocity zeroed on warp
    uint32_t pedEcsCompIdxCollision = 0x32;  // 0x144E63D10 -> +0x234/+0x238/+0x860 capsule phInst/+0x8D0 accum vel
    uint32_t pedEcsCompIdxPlayerInfo = 0x33; // 0x144DA6540 -> +0x1008 bit 1 (0x02) player invincibility
    uint32_t pedEcsCompIdxRagdoll = 0x38;    // 0x1450F21C0 -> +0x28 ragdoll phInst* (0x140C532B8)

    // -------------------------------------------------------------------------
    // CEntityDamageComponent & CHealth (verified 0x145049640, 0x141A596C0, 0x1454130C0)
    // -------------------------------------------------------------------------
    uint32_t dmgCompHealthObjOff = 0x20;     // CHealth* (verified 0x141A596E8)
    uint32_t dmgCompLegacyHealthOff = 0x4D4; // float (verified 0x144BE34A7, 0x1400C03C1)
    uint32_t healthObjContainerOff = 0x68;   // CHealthValueContainer* (verified 0x141A596EC)
    uint32_t healthContainerCountOff = 0x04; // uint32_t modifier entry count (0x1408DC4BF)
    uint32_t healthContainerEntriesOff = 0x08; // pointer to 0x44-byte entries (0x1408DC4BB)
    uint32_t healthEntryStride = 0x44;       // verified 0x1454130E5
    uint32_t healthEntryCurValOff = 0x04;    // obfuscated uint32 (verified 0x1454130E0)
    uint32_t healthEntryCurKeyOff = 0x08;    // key uint32 (verified 0x1454130D8)
    uint32_t healthEntryMaxValOff = 0x0C;    // obfuscated uint32 (verified 0x145413216)
    uint32_t healthEntryMaxKeyOff = 0x10;    // key uint32 (verified 0x14541322D)
    uint32_t healthEntryFracValOff = 0x1C;   // obfuscated uint32 (verified 0x14541321B)
    uint32_t healthEntryFracKeyOff = 0x20;   // key uint32 (verified 0x145413241)
    uint32_t healthContainerCachedMaxOff = 0x38; // float m_MaxHealth (verified 0x1450DBEF4)
    uint32_t healthContainerCachedCurOff = 0x40; // float m_CurrentHealth (verified 0x144E3FA84)

    // Native pre-damage invincibility & all-proofs flags (verified statically + live PID 21348):
    //   1) Entity Proofs component (comp4F via 0x1452F71A0):
    //      +0x10 bitmask (GET_ENTITY_PROOFS 0x143C2FCA0 + GET_ENTITY_CAN_BE_DAMAGED 0x143C30B50):
    //        0x0001 bullet | 0x0002 fire | 0x0004 collision/fall | 0x0008 melee |
    //        0x0010 !CanBeDamaged | 0x0040 explosion | 0x0100 steam | 0x0200 water | 0x0800 drown
    //        = 0x0B5F total.
    //      +0x14 parallel runtime proofs bitmask checked by 0x142B812DC/0x1432AC28C/0x143BADC5D
    //        (0x001F = bullet/fire/collision/melee/!CanBeDamaged).
    //   2) CPlayerInfo (pedEcs 0x33 via 0x144DA6540):
    //      +0x1008 bit 0x02 = SET_PLAYER_INVINCIBLE (checked at 0x142B812FB & 0x144696C71
    //      before health subtraction and before blood/wound decal application).
    //   Note: CHealth+0x218 bit 0x8000 is the fatal/dead flag (0x1426D3910) and is NEVER touched.
    uint32_t proofsScriptFlagsOff = 0x10;
    uint32_t proofsRuntimeFlagsOff = 0x14;
    uint32_t proofsAllMask = 0x0B5FU;
    uint32_t proofsRuntimeAllMask = 0x001FU;
    uint32_t playerInfoInvincibleOff = 0x1008;
    uint8_t playerInfoInvincibleBit = 0x02;

    // -------------------------------------------------------------------------
    // NoClip: Collision, Collider, Freeze, Gravity & Velocity
    // Verified: 0x140604BF0, 0x141827630, 0x140C53250, 0x1420833E0, 0x1403B3750,
    //           0x144F46BD0, 0x140AE2200, 0x140D0F070, 0x141A0F640, 0x140DD27A0
    // -------------------------------------------------------------------------
    uint32_t phInstCollisionFlagsOff = 0x18; // bit 6 (0x40) cleared -> disables collision flag (0x143C277E5)
    uint8_t phInstDisableCollisionBit = 0x40;
    bool phInstDisableCollisionClearBit = true;
    uint32_t phInstDisableByteOff = 0x19;    // bit 4 (0x10) set on disable -> blocks engine overwrite of +0x100 (0x140C53607)
    uint8_t phInstDisableByteBit = 0x10;
    uint32_t phInstColliderPtrOff = 0x20;    // phCollider* (verified 0x1413CF5C0)

    // Live-verified on larp.exe PID 21348 (phInst 0x27D5E7060) & 0x140C53600..0x140C5360F:
    //   +0x80  = PackedWorldPos mirror of CEntity+0x70
    //   +0x90  = unpacked world-space float Vec3 (bounding/broadphase position)
    //   +0xF8  = uint64 m_TypeFlags (zeroed by CPed::UpdateCollisionIncludeFlags when complete-disabled)
    //   +0x100 = uint64 m_IncludeFlags (0x210000 normal, 0 disabled)
    std::optional<uint32_t> phInstPackedPosOff = 0x80U;
    std::optional<uint32_t> phInstWorldPosOff = 0x90U;
    uint32_t phInstTypeFlagsOff = 0xF8;
    uint32_t phInstCollisionMaskOff = 0x100;

    // phCollider live physics state (verified 0x1403B376F..0x1403B37EB, 0x144F46BD0..E4, 0x1413CF611):
    //   +0xC0  = PackedWorldPos live physics COM position (m_Matrix.d)
    //   +0xD0  = Vec4 m_Velocity (linear velocity)
    //   +0xE0  = Vec4 m_AngVelocity (angular velocity)
    //   +0x140 = Vec3 local COM offset used when transforming inst pos -> +0xC0
    //   +0x210 = Vec3V m_LastInstanceMatrix.d (previous-frame world pos)
    uint32_t phColliderMatrixPosOff = 0xC0;
    uint32_t phColliderLinVelOff = 0xD0;
    uint32_t phColliderAngVelOff = 0xE0;
    uint32_t phColliderLocalComOff = 0x140;
    uint32_t phColliderWorldPosOff = 0x210;

    // CPed collision ECS comp (0x32) (verified 0x142083492..D1, 0x140C5345C..91, 0x140DD27A4):
    uint32_t pedCollisionCompFlagsOff = 0x234;
    uint32_t pedCollisionCompDisableBit = 0x00200000U;         // bit 21: SET_ENTITY_COLLISION disable
    uint32_t pedCollisionCompDisableCompleteBit = 0x00400000U; // bit 22: bCompletely=true
    uint32_t pedCollisionCompFlag238Off = 0x238;
    uint32_t pedCollisionCompNoColBit238 = 0x00000200U;        // bit 9: forces capsule +0xF8/+0x100 = 0
    uint32_t pedCollisionCompCapsulePhInstOff = 0x860;         // phInst* ped capsule instance
    uint32_t pedCollisionCompAccumVelOff = 0x8D0;              // 32-byte fall/ground velocity accumulator

    // CPed ragdoll ECS comp (0x38) (verified 0x1450F21C0, 0x140C532B8):
    uint32_t pedRagdollCompPhInstOff = 0x28;

    // Multi-phInst collision ECS comp (0x45) (verified 0x144E525D0, 0x140C53351..BF, 0x145310DA0):
    uint32_t multiColCompCountOff = 0x1C;
    uint32_t multiColCompArrayOff = 0x20;
    uint32_t multiColCompEnabledOff = 0x92;
    uint32_t multiColEntryPhInstOff = 0x00;
    uint32_t multiColEntryIncludeMaskOff = 0x28;

    // Native FREEZE_ENTITY_POSITION & SET_ENTITY_HAS_GRAVITY flags:
    //   pedComp25 + 0xE40 bit 8 (0x100): 1 = frozen, 0 = unfrozen (0x144BC6DC0 -> 0x144BEF3C5 -> 0x140AE22A8)
    //   comp5A    + 0x180 bit 5 (0x20):  1 = frozen, 0 = unfrozen (0x140AE22E8..0x140AE230A)
    //   comp5A    + 0x180 bit 10 (0x400): 0 = no gravity, 1 = has gravity (0x141A0F6EF..0x141A0F711)
    uint32_t pedConfigFlagsOff = 0xE40;
    uint64_t pedConfigFrozenBit = 0x100ULL;
    uint32_t scriptFlagsWordOff = 0x180;
    uint32_t scriptFlagsFrozenBit = 0x20U;
    uint32_t scriptFlagsHasGravityBit = 0x0400U;

    // Gravity extension lookup ([ped + 0x28] -> 0x1450705C0 -> 0x144F426E0 -> 0x1450B6BD0):
    uint32_t extListContainerOff = 0x18;
    uint32_t extListCountOff = 0x04;
    uint32_t extListArrayOff = 0x08;
    uint32_t extListMaskOff = 0x10;
    uint32_t extEntryParentOff = 0x08;
    uint32_t extEntryIdOff = 0x10;
    uint32_t extEntryParentDirtyOff = 0x17;
    uint8_t extEntryParentDirtyBit = 0x80;
    uint32_t extEntryDirtyFlagsOff = 0x18;
    uint8_t extEntryDirtyBit = 0x02;
    uint32_t extGravityId = 9U;
    uint32_t extGravityQuantizedByteOff = 0x27; // top byte of uint32 [ext+0x24]; 0 = zero gravity

    // Verified velocity components: 0x143C28B68 (physComp+0x70), 0x1401E3C24 (comp66+0x90), 0x141A3A967 (pedComp2C+0x1D30).
    uint32_t physCompVelocityOff = 0x70;
    uint32_t physObjCompVelocityOff = 0x90;
    uint32_t pedMotionCompVelOff = 0x1D30;

    // -------------------------------------------------------------------------
    // Gameplay Camera basis vectors & FOV (verified 0x145073C10, 0x14422C842..75, 0x140FBCF70)
    // -------------------------------------------------------------------------
    uint32_t camDirActiveCamOff = 0x238;     // camBaseCamera*
    uint32_t camUseAltFrameFlagOff = 0x29C;  // byte & 0x02 selects +0xD0 vs +0x20
    uint8_t camUseAltFrameBit = 0x02;
    uint32_t camPrimaryFrameOff = 0x20;      // Right (+0x00), Forward (+0x10), Up (+0x20)
    uint32_t camAltFrameOff = 0xD0;
    uint32_t camFrameFovOff = 0x50;          // float vertical FOV degrees inside camFrame (+0x70 / +0x120)

    // Verified 10-byte prologue at GAME_BASE + 0x00FBCF70 (FocalLengthToFov) on build SHA256 above.
    std::array<uint8_t, 10> focalLengthToFovOrigPrologue = {
        0x48, 0x83, 0xEC, 0x28, 0xC4, 0xE2, 0x79, 0x18, 0x0D, 0xCF
    };

    // -------------------------------------------------------------------------
    // Map Waypoint Manager (verified 0x140D8A760, 0x140D8A770, 0x1422ADAB0, 0x1422E03C8)
    // -------------------------------------------------------------------------
    uint32_t waypointSlotBlipPtrOff = 0x08;  // CBlip* (non-null when waypoint blip exists)
    uint32_t waypointSlotPosXOff = 0x14;     // float world X fallback (0x1422E03C8)
    uint32_t waypointSlotPosYOff = 0x18;     // float world Y fallback (0x1422E03C8)
    uint32_t waypointSlotActiveFlagOff = 0x2E; // uint8_t (0x140D8A778: active if blip!=0 || flag2E!=0)
    uint32_t blipPosObjPtrOff = 0xB0;        // CBlipCoordPosition* (0x1422ADAC9)
    uint32_t blipCoordPosVecOff = 0x10;      // Vec3 world (X, Y, Z) on CBlipCoordPosition (0x1422E0542)
};

inline const OffsetsConfig& DefaultOffsets() {
    static const OffsetsConfig kConfig{};
    return kConfig;
}

} // namespace gta6
