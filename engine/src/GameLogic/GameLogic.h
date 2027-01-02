// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// GameLogic: the object list, the BFME update scheduler, the six-tick logic frame and object destruction (ZH Include/GameLogic/
// GameLogic.h; spec ini-and-object-model.md 5.4-5.5, horde-and-movement.md 3). Lane LOGIC-1.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; every address below was read from the disassembly and matches the B1 decompile named in
// the spec, except where "RW DIFFERS" says otherwise):
//   * State: `updates[4]` (RW GameLogic + 0xC8, 12 bytes per phase vector) and `sleeping` (+0xF8), `current` (+0x104), the destroy list
//     (+0x108), the object list head (+0xAC), the frame (+0x40), the next object id. (B1 has all of these 4 bytes lower.)
//   * registerObject (the module loop at RW 0x62BD6A, the same loop that rebuilds the vectors after a load, RW 0x62BCBF): append the
//     object at the list tail, make it findable by id, `now = max(frame, 1)`; for every behavior with an update interface: a next call
//     frame of 0 becomes `now`; FOREVER goes to `sleeping` (phase -1), anything else to `updates[getUpdatePhase()]`; the module learns
//     its index and phase.
//   * friend_awakenUpdateModule(obj, u, when) RW 0x62B921: ignored when u is the current module, when `when` equals its next call
//     frame, or when now > 0, next == now and when == now + 1; for an object in the list a sleeping module with when < FOREVER is
//     swap-removed from `sleeping` and appended to updates[phase]; the next call frame is set (clamped to FOREVER). An object not in
//     the list yet: a module index other than -1 is a fatal error, else just the frame is set.
//   * update(phase) RW 0x62E4E8, called with 1..6 (one per engine tick; RW DIFFERS: ++frame happens at the START of phase 1, right
//     after the freeze gate, RW 0x62E577, where B1 increments at the end of phase 1; the condition is RW 0x625130: the frame-advance
//     flag +0x44 set, +0xA8 and +0x9D clear):
//       phase 1: logic-debug-frame helper; freeze gate; ++frame; command-only transition (flag +0x125); frame-2 object block;
//                Pathfinder queue (RW 0x6F2364) and setFPMode; subsystem updates (script engine, Lua, terrain logic, victory system);
//                CRC, recorder, statistics; command list; per object the drawable callback; then (after the scheduler work below and
//                the deferred-entries drain RW 0x629DA6) the end-of-frame checks of every object: disabled expiry (RW 0x690A42),
//                IGNORE_AI_COMMAND (0x690AB9), NO_COLLISIONS (0x690AE5), updatePendingDamage (0x697EB6);
//       phase 2: partition and collision managers; every object whose recorded frame is not the frame records its transform (RW 0x6260E1);
//       phase 3: updates[0] over [0, size / 2); phase 4: updates[0] over [size / 2, size), then FOREVER migration (reverse scan,
//                swap-pop, into `sleeping`); phase 5: updates[1], updates[2] (same migration), then the AI update (RW 0xDE4B40 vslot
//                0x28), the deferred-entries drain, the subsystem batch, processDestroyList (RW 0x62A2C9); phase 6: updates[3] + migration.
//     The loop: `i` walks the vector by index while it can grow; the phase 3 stop and the phase 4 start are `size() / 2` evaluated
//     as the code evaluates them (RW 0x62EA12 .. 0x62EA1E / 0x62E9D4 .. 0x62E9E4). Per module: skip when next call frame > frame;
//     sleep = NONE; if the object has no disabled types, or its mask intersects getDisabledTypesToProcess: current = u; sleep =
//     DESTROYED ? FOREVER : max(update(), NONE); current = null; next call frame = min(frame + sleep, FOREVER).
//   * processDestroyList RW 0x62A2C9: for each queued object, in order, including objects appended during the pass: swap-pop its update
//     modules out of their vectors (fixing the moved module's index), remove it from the pathfind map, unlink it from the object list,
//     erase it from the id table, delete it.
// DONOR: ZH GameLogic.cpp (destroyObject, 3959-4010).
//
// Not ported (stop S-143): the phase work that belongs to other lanes is listed in phaseWork() with a `ported` flag; GameLogic runs
// the ported rows, calls a row's installed function when a lane registered one, and reports every other row.
//
// Determinism (PLAN: lockstep multiplayer): the object list, the id table, the scheduler vectors, the destroy list, the team and player
// lists are vectors or intrusive lists walked in a defined order; the logic RNG is the instance below (explicit algorithm); no pointer
// value or hash order reaches any state; all logic floats go through SimMath / plain float arithmetic compiled without FMA contraction.

#pragma once
#include "GameClient/ProjectedShadowManager.h"
#include "Common/StateHashRuns.h"
#include "Common/TextureSwap.h"

#include "GameLogic/LivingWorld/LivingWorldBattleTags.h"
#include "Common/ObserverEvent.h"

#include "Common/MpGameRules.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/GameEdition.h"
#include "Common/SimulationProfile.h"
#include "Common/Team.h"
#include "GameLogic/CampaignCarryover.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/AI/AerialNoFlyZone.h" // PORT-318: GameLogicSettings::noFlyZones
#include "GameLogic/CheatMode.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/LargeGroupAudioLink.h"
#include "GameLogic/ScriptEngine/MissionObjectiveTracker.h"
#include "GameLogic/Map/CastleTemplates.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ProductionSettings.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/System/StealthRevealNotice.h"

#include <array>
#include <atomic>
#include <cfloat>
#include <functional>
#include <map>
#include <unordered_map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Object;
class BehaviorModule;
class TunnelTracker;
class Drawable;
class ModuleFactory;
class CommandStore;
class ThingFactory;
class ThingTemplate;
class UpdateModule;
class ObjectWeapons; // lane PERF-WS
class WeaponBonusSet; // PORT-114: GameData WeaponBonus (GameLogic/Weapon.h)
class TerrainLogic;
class UpgradeTypeTable;
class UpgradeTemplate;
class AIWorld;
class Economy;
class CombatState;
class ExperienceWorld;
class CreateAHeroGame;
class GlobalWeatherSystem;
class VictoryConditions;
class BuildAssistantSell;
class InvisibilityManager;
class DOTManager;
class TerrainTrees;
class ThreatFinderManager; // PORT 17
class TaintManager;
class CaveSystem;
class LogicBridges;
class MineshaftPortalNetworkManager;
class SkirmishAIManager;
class ShroudManager;
class PartitionManager;
class CollisionManager;
class ParallelUpdate; // lane UBER-MT
namespace EvaDamage
{
class ScanMemory; // lane UBER-MT
}
class EmotionWorld;
class ScriptEngine;
class GameState;
class Xfer;
struct CrushTemplateInfo;
struct LuaEventArgs;
struct EvaDamageNotice;

// ZH GameLogic::sendObjectCreated / Object::~Object's sendObjectDestroyed go to the client; the client layer implements this.
// Lane SMOOTH-1 (S-810): the simulation never holds or calls a Drawable. Everything it tells the client is a call on these hooks, which the
// client layer records as ordered, data-only events (GameClient/ClientEvents.h) that the render side applies later, on its own thread. A
// hook that answers the simulation (showModule) answers from logic-owned data (the object's template), never from a drawable's state, so
// the answer cannot depend on whether or when the render side consumed an event.
class ObjectClientHooks
{
public:
	virtual ~ObjectClientHooks() = default;
	virtual void observerEvent(Object &, ObserverEvent::Kind, const Coord3D * = nullptr, const std::string & = {}, float = 0.0f) {}
	// RW 0x628882: make the Drawable of a new object and bind it (Object::friend_bindToClient)
	virtual void objectCreated(Object &obj) = 0;
	// the object is being deleted (processDestroyList): drop its drawable
	virtual void objectDestroyed(Object &obj) = 0;
	// a model condition bit of the object changed (ZH Object::setModelConditionFlags -> Drawable::setModelConditionFlags)
	virtual void modelConditionChanged(Object &obj, int bit, bool on) { (void)obj; (void)bit; (void)on; }
	// lane ANIM-1, RW 0x67449C(0): the drawable's changed flags reach its draw modules now (see Object::flushDrawableModelConditions); without this call they
	// reach them once at the end of the logic frame (RW 0x6759C4)
	virtual void flushModelConditions(Object &obj) { (void)obj; }
	// RW 0x6789B4 Drawable::showModule: true when one of the template's draw modules has the tag (the drawable makes every draw module of its
	// template, S-114, so the template answers exactly what the drawable would); the visibility change goes to the client
	virtual bool showModule(Object &obj, const std::string &tag, bool visible, bool permanent) { (void)obj; (void)tag; (void)visible; (void)permanent; return false; }
	// RW 0x672823 Drawable::showSubObject
	virtual void upgradeTexture(Object &obj, const TextureSwap &swap, bool enabled) { (void)obj;(void)swap;(void)enabled; }
	virtual void showSubObject(Object &obj, const std::string &name, bool visible, bool permanent) { (void)obj; (void)name; (void)visible; (void)permanent; }
	// lane STEALTH-2, RW 0x776F03 (StealthUpdate's disguise): the object's drawable is destroyed (TheGameClient vslot 0x74) and a new one of `tmpl` made
	// (RW 0x6CFE8C) and bound (RW 0x625AA4) at the object's position and orientation with its model conditions, in `color` when `hasColor`
	virtual void replaceDrawable(Object &obj, const ThingTemplate *tmpl, bool hasColor, std::uint32_t color) { (void)obj; (void)tmpl; (void)hasColor; (void)color; }
	// lane BUILD-4, RW 0x670AA2 Drawable::fadeIn(frames) called by the simulation (a wall span's tiles, RW 0x7954A8): the object's drawable fades in over
	// `frames` client frames (0: shown at once)
	virtual void fadeIn(Object &obj, UnsignedInt frames) { (void)obj; (void)frames; }
	// lane PORTERFOG-1, RW 0x670A50 Drawable::fadeOut(frames) called by the simulation (a porter starting its work, RW 0x88DDC1): the drawable fades out over
	// `frames` client frames (0: at once) and is hidden once its opacity * 255 is below 1 (RW 0x675B7E)
	virtual void fadeOut(Object &obj, UnsignedInt frames) { (void)obj; (void)frames; }
	// TOP20 #24, RW 0x672D28 Drawable::setShadowsEnabled called by the simulation (SlowDeathBehavior's beginSlowDeath with ShadowWhenDead No, RW 0x860F44 ..
	// 0x860F58): the drawable's status bit 2 (+ 0x114) and every draw module's vslot 0x30; client only
	virtual void setShadowsEnabled(Object &obj, bool enabled) { (void)obj; (void)enabled; }
	// RW 0x67B78C -> 0x6D4789: a qualifying hit on a local hero, independently of the EVA gate.
	// RW 0x69560B: profile statistics are recorded before the normal kill-score gates.
	virtual void createAHeroKill(Object &, Object &) {}
	virtual void heroAttacked(Object &obj) { (void)obj; }
	// the InGameUI's hero notices HeroInitialSpawn, HeroRespawn and HeroDeath (RW 0x6A1C9E / 0x6A1CC0 / 0x6A1CE2): RespawnUpdate's for every hero (RW 0x8B3923,
	// 0x8B3958, 0x8B381F) and AnnounceBirthAndDeathBehavior's for the ring heroes (RW 0x888439 / 0x888453)
	virtual void announceBirth(Object &obj) { (void)obj; }
	virtual void announceRespawn(Object &obj) { (void)obj; }
	virtual void announceDeath(Object &obj) { (void)obj; }
	virtual void deselectDrawable(Object &obj) { (void)obj; }
	// lane EVADAMAGE-1, RW 0x67B4B7's Eva half: a qualifying hit (ShouldPlayUnderAttackEva) on a local object, with the logic's part of the choice
	// (GameLogic/Object/EvaDamageNotice.h); the client picks the event, keeps the drawable's far frame and reports it to TheEva
	virtual void evaDamaged(Object &obj, const EvaDamageNotice &notice) { (void)obj; (void)notice; }
	virtual void flashHeroButton(const std::string &templateName, int frames) { (void)templateName; (void)frames; }
	// lane TINT-1, RW 0x7BC068: a script's flash writes the drawable's flash count (+ 0x168) and colour (+ 0x16C) from the logic frame; client only
	virtual void flashDrawable(Object &obj, int count, std::uint32_t color) { (void)obj; (void)count; (void)color; }
	// lane CAH-2, RW 0x80AF0B (a Create-a-Hero record's flag 8): the drawable's house colour set (RW 0x80959A: kind 3 and the record's three colours,
	// RW 0x6727B0 -> every draw module's vslot 0x7C); client only (HouseColor.h)
	virtual void setCustomColors(Object &obj, int kind, std::uint32_t c0, std::uint32_t c1, std::uint32_t c2) { (void)obj; (void)kind; (void)c0; (void)c1; (void)c2; }
	// lane PORT-46, RW 0x8B11F0 / 0x8B44F0 (the packing fades of ToggleMountedSpecialAbilityUpdate / SpecialDisguiseUpdate) and RW 0x8B1219 /
	// 0x8B125F (their resets): retail writes the drawable's opacity (+ 0xB0) straight from the ability module. The simulation never holds a drawable
	// (S-810), so the write is a client event here, applied to Drawable::setDrawableOpacity (the BUILD-5 field): INFERENCE on the delivery, the value is
	// RW's. Appended at the end of the interface on purpose: a virtual inserted in the middle of this class while port work went on made a retail Create-a-Hero
	// test crash (stableqa1 cah retail, SIGSEGV after 43 assertions) with no code path of the lane running at all, while the same no-op virtual appended here
	// leaves it green - the later slots' numbers must not move, whatever reads them
	virtual void setDrawableOpacity(Object &obj, float opacity) { (void)obj; (void)opacity; }
	// RW 0x008862E0 (Drawable + 0x118 |= bits) and RW 0x00670913 (Drawable::clearTintStatus)
	virtual void setDrawableTintStatus(Object &obj, UnsignedInt statusBits) { (void)obj; (void)statusBits; }
	virtual void clearDrawableTintStatus(Object &obj, UnsignedInt statusBits) { (void)obj; (void)statusBits; }
	// lane POSTERNPLOT-1, RW 0x85834C .. 0x858389 (FoundationAIUpdate slot 2 on a WALL_UPGRADE foundation): when the object's controlling player is the local
	// player, the client appends MSG_REMOVE_FROM_SELECTED_GROUP (0x3ED) with its id and deselects its drawable (TheInGameUI vslot 0x10C). Appended at the
	// end of the interface (see setDrawableOpacity)
	virtual void deselectLocal(Object &obj) { (void)obj; }
	// RW 0x8ABB78 .. 0x8ABBC4 (StructureToppleUpdate::applyTopplingForce): stop SwayClientUpdate on the drawable.
	// Appended at the end of the interface (see setDrawableOpacity).
	virtual void stopSway(Object &obj) { (void)obj; }
};

class StateHasher;

// What the creation path of an object needs from the game's data (read by the loaders from the mounted INI files, never hard coded).
struct ObjectFilter;

struct GameLogicSettings
{
	// lane AIDATA-1: every AIData default below is the AIData constructor's (RW 0x6FFBEF; BFME2 decomp AIConstructor_Unresolved.cpp TAiData::TAiData), so a mod
	// aidata.ini that leaves a field out gets retail's value; no AIData field is required (retail's parser RW 0x7017AA requires none)
	bool enableRepulsors = false;                    ///< AIData EnableRepulsors (RW 0xDE4B40 + 0x18 + 0x64, ctor 0): the RepulsorHelper condition
	float repulsedDistance = 0.0f;                   ///< AIData RepulsedDistance (+ 0x60, lane MODULES-3): the safe path radius beyond the vision range
	bool useFormations = true;                       ///< AIData UseFormations (+ 0xBD, row RW 0xC1CE90 parseBool; the constructor RW 0x6FFDE5 stores 1; lane BACKLOG6): AIGroup RW 0x774897's formation gate
	float minDistanceForGroup = 100.0f;              ///< AIData MinDistanceForGroup (+ 0x6C, row RW 0xC1D390 parseReal; the constructor stores RW 0xBD88D8 = 100.0f at RW 0x6FFD56; lane BACKLOG6): RW 0x76F115's group move distance
	// lane PLAY-4: the guard machine's AIData rows (table RW 0xC1CC00 ..: GuardChaseUnitsDuration + 0x3C, GuardEnemyScanRate + 0x40, GuardEnemyReturnScanRate
	// + 0x44 through parseDurationUnsignedInt RW 0x73A429 (frames); AlertRangeModifier + 0x4C, AggressiveRangeModifier + 0x50 through parseReal RW 0x42ED00).
	// lane AIDATA-1: the constructor's defaults (RW 0x6FFBEF: + 0x3C = 0, + 0x40 = LOGICFRAMES_PER_SECOND / 2 = [RW 0xD9F608] / 2, + 0x44 = [RW 0xD9F608],
	// + 0x4C = + 0x50 = 0.0). guardRulesLoaded only records that the loader read the three durations (a diagnostic: the guard machine uses the values either way;
	// still hashed, so the settings hash of a game with retail data is unchanged)
	bool guardRulesLoaded = false;
	unsigned guardChaseUnitsFrames = 0;
	unsigned guardEnemyScanRate = 5 / 2;
	unsigned guardEnemyReturnScanRate = 5;
	float alertRangeModifier = 0.0f;
	float aggressiveRangeModifier = 0.0f;
	// lane BACKLOG-8: AIGroup::createFormation's AIData rows (table RW 0xC1CDF0 ..: FormationColumnWidth + 0xA0, FormationRowDepth + 0xA4, FormationSquadSpacing
	// + 0xA8 through parseReal RW 0x42ED00, FormationColumns + 0xB4 through parseInt RW 0x42EC5E); the defaults are the AIData constructor's (RW 0x6FFCAD ..
	// 0x6FFD87: 65.0 RW 0xC1D710 twice, 30.0 RW 0xBDAE54, 2)
	float formationColumnWidth = 65.0f;
	float formationRowDepth = 65.0f;
	float formationSquadSpacing = 30.0f;
	int formationColumns = 2;
	// lane BACKLOG-8 r2: the formation march's rows: AIData FormationEnemyDistance + 0x70, NarrowPassageScale + 0xAC (parseReal), WaitForOthers + 0xB8
	// (parseBool; MinDistanceForGroup + 0x6C and UseFormations + 0xBD are lane BACKLOG6's, above); GameData GroupMoveClickToGatherAreaFactor + 0xB60 (row
	// RW 0xC00600, parseReal). Defaults: the constructors' (AIData RW 0x6FFD0E .. 0x6FFDE5: 600.0 RW 0xBF24F8, 1.0, false; GameData RW 0x643167: 1.0)
	float formationEnemyDistance = 600.0f;
	float narrowPassageScale = 1.0f;
	bool waitForOthers = false;
	// lane PORT-13: AIData AttackMoveUsesFormations (+ 0xBA, row RW 0xC1CE50, parseBool RW 0x42E558; the constructor RW 0x6FFD9E stores 1 and both editions'
	// default\aidata.ini set Yes): the gate of AIGroup::groupAttackMoveToPosition's formation march (RW 0x774E6B). Hashed only when a mod turns it off
	bool attackMoveUsesFormations = true;
	// lane STEALTHFLY1: AIData MinFlightHeight (+ 0xB0, row RW 0xC1CE60 parseReal RW 0x42ED00; the constructor's FLT_MAX RW 0xBD1910 = none): the flight ground
	// height's floor (RW 0x777ED7). No retail aidata.ini sets it; a map's map.ini AIData block does (map wor dol guldur 76, map evil rivendell 300)
	float minFlightHeight = FLT_MAX;
	// PORT-318: TheAerialPathfinder's no-fly zones of this game's map (RW 0xDE7958 + 0x10), filled by the map.ini's AerialPathfindNoFlyZone blocks
	// (RW 0x60095C -> RW 0x777F76). Per game, not process state: a second map loaded alongside has its own, and the pointers die with their map.
	// Not hashed or saved: map data that every peer and every reload of the map rebuilds alike (as MinFlightHeight above)
	std::vector<AerialPathfinder::NoFlyZone> noFlyZones;
	float groupMoveClickToGatherAreaFactor = 1.0f;
	// lane TARGET-1: the target search's AIData rows (table RW 0xC1CB20 .., parser RW 0x7017AA; defaults the AIData constructor's, RW 0x6FFBEF):
	// ForceIdleMSEC + 0x14 (parseDurationUnsignedInt RW 0x73A429: frames), AttackPriorityDistanceModifier + 0x54 (parseReal RW 0x42ED00, ctor 0.0),
	// AttackUsesLineOfSight + 0x67 (parseBool RW 0x42E558, ctor 1), AttackIgnoreInsignificantBuildings + 0x68 (ctor 0), ArtilleryMaxFriendlyFire + 0xF0
	// (parsePercentToReal RW 0x42EEFA, ctor 1.0); the AttackPriority blocks (+ 0xFC, RW 0x70153B: see AttackPriorityDef)
	unsigned forceIdleFrames = 1; // lane AIDATA-1: the constructor's 1 (RW 0x6FFBEF: + 0x14)
	float attackPriorityDistanceModifier = 0.0f;
	bool attackUsesLineOfSight = true;
	bool attackIgnoreInsignificantBuildings = false;
	float artilleryMaxFriendlyFire = 1.0f;
	// lane AIDATA-1: ChaseFromBehindLimit + 0xD0 (row RW 0xC1CEF0, parseReal RW 0x42ED00; ctor 50.0 = RW 0xBD88C4): a melee unit that is
	// RUNNING_DOWN_FROM_BEHIND (status 0x4B) is in range of its victim within this distance (isWithinAttackRange RW 0x6CC07C). SkirmishGroupFudgeDistance
	// + 0x58 (row RW 0xC1CC30, parseReal, ctor 0.0): a skirmish AI team on a waypoint path counts a waypoint reached when the team centre is within members x this of the goal
	// (AIFollowWaypointPathState::update RW 0x755A20, asm RW 0x755B77 .. 0x755C08)
	float chaseFromBehindLimit = 50.0f;
	float skirmishGroupFudgeDistance = 0.0f;
	// AICrushesInfantry + 0x8C (row RW 0xC1CDA0 / BFME2 0xC068D0, parseBool; ctor 1 RW 0x6FFD70): a computer player's turreted crushers drive over what they
	// shoot at (RW 0x745901 / 0x746058). AllowForestFires + 0xBC (row RW 0xC1CE80 / BFME2 0xC069B0): a TREE is an enemy (RW 0x6C9390)
	bool aiCrushesInfantry = true;
	bool allowForestFires = false;
	// lane PORT-40: AIData MaxRecruitRadius + 0x5C (row RW 0xC1CCD0, parseReal RW 0x42ED00; the constructor's 0.0, RW 0x6FFD04 with xmm0 zeroed at
	// RW 0x6FFC01): the radius a team recruits units within — the script action TEAM_RECRUIT_UNITS (RW 0x7C2BFB -> Team RW 0x7A491C); the AI player
	// reads it for its own team building too (RW 0x8F8E2C / RW 0x8F9530 -> Team RW 0x7A41D4), which is not ported (S-412)
	float maxRecruitRadius = 0.0f;
	// lane AIDATA-1: the pathfinder's AIData rows (before: PathfindConfigLoader's own text scan; now the shared table, so a map.ini / solo.ini AIData block
	// reaches the pathfinder too: PathfindConfigLoader::applyAIData). Rows and constructor values (RW 0x6FFBEF): WadeWaterDepth + 0x98 (row RW 0xC1CDD0, 5.0 RW
	// 0xBDAE58), DeepWaterDepth + 0x9C (RW 0xC1CDE0, 50.0 RW 0xBD88C4), MeleeApproachTolerance + 0x90 (RW 0xC1CDB0, 20.0 RW 0xBDBC6C), MeleeApproachDist + 0x94
	// (RW 0xC1CDC0, 60.0 RW 0xBDC1F8), CastleSiegeStandBackDistance + 0xD4 (RW 0xC1CF00, 100.0 RW 0xBD88D8), all parseReal; HordesWaitForHordes + 0xB9 (RW
	// 0xC1CE40, parseBool, 1); AttackUsesLineOfSight is above
	float wadeWaterDepth = 5.0f;
	float deepWaterDepth = 50.0f;
	float meleeApproachTolerance = 20.0f;
	float meleeApproachDist = 60.0f;
	float castleSiegeStandBackDistance = 100.0f;
	bool hordesWaitForHordes = true;
	// AIData ForceHordesToLowLOD (row RW 0xC1CE70, parseBool RW 0x42E558, AIData + 0xBB; ctor RW 0x6FFBEF -> RW 0x6FFDA5: true):
	// sets OBJECT_STATUS_CREATE_DRAWABLE_WITH_LOW_DETAIL (bit 55) on produced units (RW 0x8A1B9F -> 0x8A25E4) and horde payloads / upgrade
	// creation triggers (RW 0x86A104 -> 0x86A151, RW 0x86B169 -> 0x86B282; excluding HERO and MONSTER templates).
	bool forceHordesToLowLOD = true;
	// AIData low-LOD trees (rows RW 0xC1CF50 UseLowLODTrees + 0xD8 parseBool, RW 0xC1CF70..0xC1CF90 LowLodTreeName / NoGrab /
	// NoHarvest + 0xDC/+0xE0/+0xE4 parseAsciiString, RW 0xC1CFA0 LowLodTreeScale + 0xE8 parseReal; ctor RW 0x6FFBEF -> RW 0x6FFE0C..0x6FFE4A:
	// false, "", "", "", 0.55f from RW 0xBDAE10). Read by RW 0x62DCE4 (MapObjectCreation::build) when staticLODLevel <= 0. Presentation only: not in crc.
	bool useLowLODTrees = false;
	std::string lowLodTreeName;
	std::string lowLodTreeNameNoGrab;
	std::string lowLodTreeNameNoHarvest;
	float lowLodTreeScale = 0.55f;
	// RW 0x70153B: an `AttackPriority <name>` block of AIData (def 0x14 bytes, ctor RW 0x701323: Default 1). A repeated name re-parses the same def (its
	// targets cleared, Default kept unless the block sets it); a new one is pushed at the list head. `Target = <template> <int>` (RW 0x7013C2) lines in
	// file order (RW inserts each at the front of its list: TARGET 0x7004B4; the store applies them back to front)
	struct AttackPriorityDef
	{
		std::string name;
		int defaultPriority = 1;
		std::vector<std::pair<std::string, int>> targets;
	};
	std::vector<AttackPriorityDef> attackPriorityDefs; ///< the AIData list (+ 0xFC) head first
	// lane PORT-39: an `SideInfo <side>` block of AIData (0x1C0 bytes, ctor RW 0x6FFF8C, vtable RW 0xC1D734; the list is AIData + 0xF4, each entry's
	// + 0x1BC the next). The only fields the port reads are the three gatherer counts; the block's other rows (BaseDefenseStructure1 + 0x1B8 and the five
	// SkillSet lists + 0x14 / + 0x68 / + 0xBC / + 0x110 / + 0x164) are not ported (stop S-4194). A later block of the same side re-parses the entry.
	struct AISideInfo
	{
		std::string side;                ///< + 0x4 the block's name
		int resourceGatherers[3] = { 0, 1, 2 }; ///< + 0x8 Easy, + 0xC Normal, + 0x10 Hard (RW 0x6FFFB2 .. 0x6FFFBC: 0, 1, 2)
	};
	std::vector<AISideInfo> sideInfos; ///< the AIData list, the newest block first (each new SideInfo is pushed at the head, RW 0x70011F)
	bool forceModelsToFollowTimeOfDay = false;       ///< GameData ForceModelsToFollowTimeOfDay (a new drawable gets NIGHT)
	bool forceModelsToFollowWeather = false;         ///< GameData ForceModelsToFollowWeather (SNOW)
	bool bodyThresholdsLoaded = false;               ///< the two thresholds below were read from GameData (an ActiveBody that needs them throws when not)
	float unitDamagedThreshold = 0.0f;               ///< GameData UnitDamagedThreshold (ActiveBody fallback fraction, stop S-149)
	float unitReallyDamagedThreshold = 0.0f;         ///< GameData UnitReallyDamagedThreshold
	bool startingCashLoaded = false;                 ///< the three below were read from GameData / MultiplayerSettings
	unsigned defaultStartingCash = 0;                ///< GameData DefaultStartingCash: a faction without StartMoney starts with it (ZH Player::init)
	// lane BUILD-1 / PORT-12 (BuildAssistant, GameData): AllowedHeightVariationForBuilding (ZH: the footprint's highest minus lowest ground), SupplyBuildBorder,
	// MaxLineBuildObjects and MinDistFromEdgeOfMapForBuild (RotWK GlobalData +0xA68; RW 0x794BF2 .. 0x794C5A samples it against the active playable boundary).
	// GameData loading sets buildRulesLoaded only after all four fields; later separate AIData / multiplayer passes preserve it.
	bool buildRulesLoaded = false;
	float allowedHeightVariationForBuilding = 0.0f;
	float supplyBuildBorder = 0.0f;
	int maxLineBuildObjects = 0;
	float minDistFromEdgeOfMapForBuild = 0.0f;
	bool maxCastleRadiusLoaded = false; ///< lane BUILDCLEAR-1: GameData read MaxCastleRadius (BFME1's GameData has no such row)
	float maxCastleRadius = 0.0f;       ///< GameData MaxCastleRadius (GlobalData + 0x1220): isLocationClearOfObjects' range
	// lane BUILD-3 (GameData, RW GlobalData + 0x11E4): BuilderMoveFromNewStructureDistance, the walk of a porter out of the structure it built (RW 0x88D6AE); loaded when a block read it
	bool builderMoveLoaded = false;
	float builderMoveFromNewStructureDistance = 0.0f;
	// lane PORTERFOG-1 (GameData BuilderFadeOutTime / BuilderFadeInTime, RW GlobalData + 0x11DC / + 0x11E0, parseDurationUnsignedInt): the frames of the porter's drawable
	// fades (RW 0x88DDC1 -> 0x670A50, RW 0x88D6CE -> 0x670AA2); client values (the drawable's fade), not part of the settings hash
	bool builderFadeLoaded = false;
	unsigned builderFadeOutFrames = 0;
	unsigned builderFadeInFrames = 0;
	// RotWK GlobalData +0xA88, parseUnsignedInt (seconds); the constructor at RW 0x642F8D sets 10.
	bool repairDamageDelayLoaded = false;
	unsigned timeAfterDamageUntilRepairAllowed = 10;
	// lane FACT-A (GameData SellPercentage, RW GlobalData + 0xB94): a sold structure's refund share (BuildAssistant::update RW 0x79468B); loaded when a block read it
	bool sellPercentageLoaded = false;
	float sellPercentage = 0.0f;
	// lane COMBAT-2 (GameData): Gravity (per frame^2, negative) for the structure collapse and DefaultStructureRubbleHeight for a structure that reaches the rubble state; structureRulesLoaded is true
	// when the loader read both (a collapse or a rubble state without them is reported)
	bool structureRulesLoaded = false;
	float gravity = 0.0f;
	float defaultStructureRubbleHeight = 0.0f;
	// lane COMBAT-2 (GameData, RW GlobalData + 0xEBC / + 0xEC0 / + 0x110C): the object filters that decide whether a player still has a base (VictoryConditionStructureObjectFilter) or an
	// army (VictoryConditionUnitObjectFilter) and SecondsBeforeBaseCheckActive (a RotWK game.dat default 5.0, RW 0x6438FD; gamedata.ini sets none) in seconds; victoryRulesLoaded is true
	// when the loader read both filters
	bool victoryRulesLoaded = false;
	std::shared_ptr<const ObjectFilter> victoryStructureFilter;
	std::shared_ptr<const ObjectFilter> victoryUnitFilter;
	float secondsBeforeBaseCheckActive = 5.0f;
	// lane END-1 (GameData, RW GlobalData + 0x1168 .. + 0x11B8, rows RW 0xC00F00 .. 0xC01040, parseReal RW 0x42ED00 / ObjectFilter RW 0x76392F): the ScoreKeeper's
	// object filter (ObjectsThatScore) and multipliers; the GlobalData constructor zeroes the twenty floats (RW 0x643D3C rep stosd), so a GameData without them
	// starts every multiplier at 1.0 (RW 0x643D31 / 0x643D42: `rep stosd` of 1.0f over the twenty floats) and PlayerEliminatedMultiplier at 0.1 (RW 0x643D24 loads
	// the float RW 0xBD83D4 = 0.1f, RW 0x643D48 stores it at + 0x11B8); a gamedata.ini row overrides each
	std::shared_ptr<const ObjectFilter> objectsThatScore; ///< + 0x1168
	struct ScoreMultipliers
	{
		float unitsBuilt = 1.0f;            ///< + 0x116C
		float unitsDestroyed = 1.0f;        ///< + 0x1170
		float structuresBuilt = 1.0f;       ///< + 0x1174
		float structuresDestroyed = 1.0f;   ///< + 0x1178
		float heroesVetted = 1.0f;          ///< + 0x117C
		float unitsVetted = 1.0f;           ///< + 0x1180
		float objectivesCompleted = 1.0f;   ///< + 0x1184
		float suppliesCollected = 1.0f;     ///< + 0x1188
		float powerPoints = 1.0f;           ///< + 0x118C
		float regionCommandPoints = 1.0f;   ///< + 0x1190
		float regionResources = 1.0f;       ///< + 0x1194
		float regionPowerPoints = 1.0f;     ///< + 0x1198
		float timeTakenMultiplier = 1.0f;   ///< + 0x119C
		float timeTakenMaximumScore = 1.0f; ///< + 0x11A0
		float timeTakenMinimumScore = 1.0f; ///< + 0x11A4
		float totalVictoryRequiredScore = 1.0f;  ///< + 0x11A8
		float normalVictoryRequiredScore = 1.0f; ///< + 0x11AC
		float normalVictoryRequiredObjectivesPercentage = 1.0f; ///< + 0x11B0
		float skillPoints = 1.0f;           ///< + 0x11B4
		float playerEliminated = 0.1f;      ///< + 0x11B8
	} score;
	// lane RENDER-2 (GameData StandardPublicBone, row RW 0xC006D0, parser RW 0x42E59E = parseAsciiStringVectorAppend, GlobalData + 0xBA8): the bones every model's pristine bone
	// set looks for first (RW 0x4BD9A7 walks [0xDE4364] + 0xBA8); an empty list when gamedata.ini names none
	std::vector<std::string> standardPublicBones;
	// lane SPELL-2 (GameData SpecialPowerViewObject, row RW 0xC006C0, parseAsciiString, GlobalData + 0xBA4): the object a special power with a ViewObjectDuration /
	// ViewObjectRange leaves at its target (RW 0x896FD9); empty when gamedata.ini names none
	std::string specialPowerViewObject;
	// lane NUGGET-1 (GameData GenericDamageFieldName, row RW 0xBFF5D0, parseAsciiString RW 0x42EE5E, GlobalData + 0x14): the object a DamageFieldNugget makes
	// (RW 0x90F600); empty when gamedata.ini names none. Not in the settings hash: it holds no state and a mod changing it changes the INI checksum
	std::string genericDamageFieldName;
	// lane OWNERFIX-1 (GameData DefaultUnitHealingBuffFxList, row RW 0xBFF8C0, parseAsciiString RW 0x42EE5E, GlobalData + 0x9DC): the FXList every
	// ActiveBodyModuleData starts with as its HealingBuffFx (constructor RW 0x8C373F: findFXList of this name when it is not empty); RotWK's gamedata.ini
	// names FX_DefaultUnitHealBuff (the HealingBuff glow). Client effect only: not part of the settings hash
	std::string defaultUnitHealingBuffFxList;
	// lane STEALTH-1 (GameData, RW GlobalData + 0xEB4 / + 0x11CC / + 0x11D0 / + 0x11D4 / + 0x11D8; rows RW 0xC00C30, 0xC01070, 0xC01080, 0xC01090, 0xC010A0): the camouflage
	// detectors' filter (RW 0x76392F), the frames before a revealed object may turn invisible again (ReinvisibityDelay [sic], parseDurationUnsignedInt RW 0x73A429) and the
	// client's opacity pulse of an own invisible object (InvisibilityOpacityMin / Max parseReal, InvisibilityOpacityCycleFrames parseUnsignedInt RW 0x42ECB2);
	// invisibilityRulesLoaded is true when the loader read all five (the InvisibilityManager reports their absence)
	bool invisibilityRulesLoaded = false;
	std::shared_ptr<const ObjectFilter> camouflageDetectorFilter;
	unsigned reinvisibilityDelay = 0;
	float invisibilityOpacityMin = 0.0f;
	float invisibilityOpacityMax = 0.0f;
	unsigned invisibilityOpacityCycleFrames = 0;
	// lane LOS-1: ClampedLOSHeightForCastleStructures (GameData row RW 0xC01060, parseReal RW 0x42ED00, + 0x11C4; the GlobalData constructor's 40.0f, RW 0x64395E):
	// the aim height of an INSIDE_CASTLE structure in the weapon's terrain line (RW 0x6CB944). Retail 2.01 gamedata.ini does not set it
	float clampedLOSHeightForCastleStructures = 40.0f;
	// lane GARRISON-1 (GameData rows RW 0xC011D0 GarrisonedRangeMultiplier + 0x1224 parseReal RW 0x42ED00, RW 0xC011F0 MaxNumMembersToForceToImmediatelyEnter
	// + 0x1230 and RW 0xC01200 WaitToForceMemberToEnterDelay + 0x1234, parseUnsignedInt RW 0x42ECB2): optional rows; the defaults are the GlobalData constructor's
	// (RW 0x6439DE / 0x643A48: -1.0 = no range change; RW 0x643A5D: 1; RW 0x6439B7 / 0x643A67: 5 frames). Retail 2.01 gamedata.ini sets only the multiplier (1.25)
	float garrisonedRangeMultiplier = -1.0f;
	unsigned maxNumMembersToForceToImmediatelyEnter = 1;
	unsigned waitToForceMemberToEnterDelay = 5;
	// lane GARRISON-2: MaxTunnelCapacity (GameData row RW 0xC00360, parseInt RW 0x42EC5E, + 0xA98; the GlobalData constructor's 0, RW 0x642FB5): the riders a
	// player's tunnel network holds (TunnelTracker RW 0x8FA152)
	int maxTunnelCapacity = 0;
	// lane OCCLUDE-1: the behind-building marker's GameData rows: UseBehindBuildingMarker (row RW 0xBFF830, parseBool RW 0x42E558, + 0x68),
	// DefaultOcclusionDelay (row RW 0xBFF9E0, parseDurationUnsignedInt RW 0x73A429, + 0xCC), OccludedColorLuminanceScale (row RW 0xBFFFE0, parseReal RW 0x42ED00,
	// + 0x984). Defaults: the GlobalData constructor's (RW 0x642A63: 1; RW 0x642B5F: LOGICFRAMES_PER_SECOND (RW 0xD9F608 = 5) * 3 = 15 frames; RW 0x642D18:
	// 0.5f, RW 0xBD869C). Retail 2.01 gamedata.ini sets Yes / 3000 ms / 0.5. Read by the renderer's occluded-object pass (GameClient/RTS3DSceneOcclusion.h) and
	// the objects' safe occlusion frame (Object + 0x444); presentation only: not in the settings hash
	bool useBehindBuildingMarker = true;
	unsigned defaultOcclusionDelay = 15;
	float occludedColorLuminanceScale = 0.5f;
	// PORT-114 (fork issue 298): GameData's global WeaponBonus set (row RW 0xC004D0, parser RW 0x6CB559, GlobalData + 0xAD0).
	std::shared_ptr<WeaponBonusSet> globalWeaponBonusSet;
	bool weaponBonusLoaded = false;
	// GameData AttributeModifierArmorMaxBonus (row RW 0xC00490 / BFME2 0xBE9430, parsePercentToReal RW 0x42EEFA / BFME2 0x42F1BA, GlobalData + 0xAE8):
	// upper cap on summed ARMOR attribute modifiers in AdjustDamage (RW 0x5D8AE9). The GlobalData constructor sets 1.0f (RW 0x643054 .. 0x643079 /
	// BFME2 0x6369C3 .. 0x6369E8); both BFME2 1.06 and RotWK 2.01 gamedata.ini set 75% (0.75f). Hashed in crc() whenever != 0.75f.
	float attributeModifierArmorMaxBonus = 1.0f;
	unsigned initialCredits[5] = { 0, 0, 0, 0, 0 };  ///< MultiplayerSettings InitialCreditsVeryLow .. VeryHigh: the lobby's money choices
	// lane CHAT-1: MultiplayerSettings MaxBeaconsPerPlayer (+ 0x18): a player's beacons at most (retail multiplayer.ini: 3). INFERENCE: the default is ZH's
	// MultiplayerSettings constructor value (RotWK's constructor was not read). Not hashed (crc below): data every peer of a game reads alike (the profile)
	int maxBeaconsPerPlayer = 3;
	// MultiplayerSettings colours (`MultiplayerColor <Name>` blocks of data\\ini\\multiplayer.ini, lane START-1): the lobby's colour list, in file order; the index is the
	// slot's colour. ZH MultiplayerColorDefinition: RGBColor and RGBNightColor are the day and night player colours (0xRRGGBB here; Player::setPlayerColor
	// takes 0xFF000000 | rgb), TooltipName a game text label, AvailableInWotR whether the strategic (War of the Ring) lobby offers it.
	struct MultiplayerColorDef
	{
		std::string name;
		std::uint32_t rgb = 0, nightRgb = 0, livingWorldRgb = 0, livingWorldBannerRgb = 0;
		std::string tooltipName;
		bool availableInWotR = true;
	};
	std::vector<MultiplayerColorDef> multiplayerColors;
	bool night = false;                              ///< the map's time of day is night (TerrainLogic / GlobalLighting)
	bool snowy = false;                              ///< the map's weather is snow
	// not simulation inputs: what the loader read from and left unread (stop S-152); never hashed
	std::set<std::string> unappliedFields;           ///< "Block.Field" of the GameData / AIData / MultiplayerSettings fields no row of this lane reads
	std::vector<std::string> filesLoaded;
	// the mutable simulation settings in explicit order (lockstep hash): everything above except the two diagnostics
	void crc(StateHasher &hasher) const;
};

class ArchiveFileSystem;

namespace GameLogicSettingsLoader
{
// Reads data\ini\gamedata.ini (GameData: ForceModelsToFollowTimeOfDay, ForceModelsToFollowWeather, UnitDamagedThreshold, UnitReallyDamagedThreshold,
// DefaultStartingCash), data\ini\default\aidata.ini then data\ini\aidata.ini (TheAI's two InitFiles in SubsystemLegendExpansion1.ini; AIData: no field is
// required, a field left out keeps the AIData constructor's value) and data\ini\multiplayer.ini (InitialCredits*) through the shared INI pipeline (macros,
// retail field parsers, later blocks override). A missing file, a missing required key or a malformed value is an error (*error), never a default (PLAN
// rule 10). The scan* forms read one block's text (tests, tools).
bool load(ArchiveFileSystem &fs, GameLogicSettings &out, std::string *error);
// lane AIDATA-1: only the AIData files (default\aidata.ini, then aidata.ini): the pathfinder's configuration without the rest of the settings
bool loadAIData(ArchiveFileSystem &fs, GameLogicSettings &out, std::string *error);
bool scanGameData(const std::string &text, GameLogicSettings &out, std::string *error);
bool scanAIData(const std::string &text, GameLogicSettings &out, std::string *error);
bool scanMultiplayer(const std::string &text, GameLogicSettings &out, std::string *error);
// lane STEALTHFLY1: the AIData block of the map directory's map.ini and solo.ini (RW 0x627224 / 0x627290) applied over `out` (retail data: MinFlightHeight,
// and the client's LowLodTreeName, which stays unapplied). A file that cannot be read or parsed adds its error to `errors` (false); a missing file is none
bool applyMapAIData(ArchiveFileSystem &fs, const std::string &mapDir, GameLogicSettings &out, std::vector<std::string> &errors);
} // namespace GameLogicSettingsLoader

class GameLogic
{
public:
	GameLogic(ThingFactory &things, ModuleFactory &modules, PlayerList &players, RandomAlgorithm rng);
	~GameLogic();
	ProjectedShadowManager &projectedShadows() { return m_projectedShadows; }
	GameLogic(const GameLogic &) = delete;
	GameLogic &operator=(const GameLogic &) = delete;

	ThingFactory &things() const { return m_things; }
	ModuleFactory &modules() const { return m_modules; }
	PlayerList &players() const { return m_players; }
	// the command store of this game's world: the live one (TheCommandStore) when it was made for this logic's ThingFactory, else null. With several
	// worlds the live store can be another game's (a LiveGame torn down while a newer world is selected); its control bar overrides aren't this game's
	CommandStore *commandStore() const;
	GameLogicRandom &random() { return m_random; }
	GameLogicSettings &settings() { return m_settings; }
	// lane BUILD-1: the castle base layouts (.bse files of Bases.big), loaded on first use by the CastleBehavior that unpacks one
	CastleTemplateStore &castleTemplates() { return m_castleTemplates; }
	// lane ECON-1: the world-level economy (GameData values, the game context, the TerrainResourceManager, the PlayerEconomyHost)
	Economy &economy() { return *m_economy; }
	const Economy &economy() const { return *m_economy; }
	// lane COMBAT-1: the in-flight shots, the counters and the projectile seam of this game
	CombatState &combat() { return *m_combat; }
	// lane COMBAT-2: the skirmish win / lose rules (init() after the players and their bases exist; update() runs in the logic frame's first phase)
	VictoryConditions &victory() { return *m_victory; }
	// WOTR2 milestone 7: a War of the Ring battle's army tags (GameLogic/LivingWorld/LivingWorldBattleTags.h; hashed while in use, obfme:GameLogic version 4)
	LivingWorldBattleTags &livingWorldTags() { return m_livingWorldTags; }
	const LivingWorldBattleTags &livingWorldTags() const { return m_livingWorldTags; }
	BuildAssistantSell &sellList() { return *m_sell; } // lane FACT-A: TheBuildAssistant's sell list (RW 0x7966BB / 0x79468B)
	const VictoryConditions &victory() const { return *m_victory; }
	// lane AI-1: TheSkirmishAIManager (newGame after the starting bases; update() runs in phase 5 after the destroy list)
	SkirmishAIManager &skirmishAI() { return *m_skirmishAI; }
	const SkirmishAIManager &skirmishAI() const { return *m_skirmishAI; }
	// lane XP-1: TheDelayedExperienceLevelGrantSystem (update in phase 5 after the destroy list, RW 0x62EBD9) and the skill point awards
	ExperienceWorld &experience() { return *m_experience; }
	const ExperienceWorld &experience() const { return *m_experience; }
	// lane HERO-2: the players' Create-a-Heroes (TheCreateAHeroSystem's game side: the slot records, RW 0x61B17D / 0x809FFB / 0x73C28F)
	CreateAHeroGame &createAHeroes() { return *m_createAHeroes; }
	const CreateAHeroGame &createAHeroes() const { return *m_createAHeroes; }
	GlobalWeatherSystem &weather() { return *m_weather; } // lane SPELL-2: TheGlobalWeatherSystem (RW 0xDE772C)
	const GlobalWeatherSystem &weather() const { return *m_weather; }
	// lane SCRIPT-1: TheScriptEngine (RW 0xDE3BAC), the map script engine: idle until a game loads its scripts (ScriptEngine::newGame); its update runs
	// first in phase 1's subsystem row (RW 0x62E6AF); hashed (section "script engine") once loaded
	ScriptEngine &scriptEngine() { return *m_scriptEngine; }
	const ScriptEngine &scriptEngine() const { return *m_scriptEngine; }
	// lane STEALTH-1: TheGameLogic + 0x178, the InvisibilityManager (update in phase 1 before the command list, RW 0x62E8DA)
	InvisibilityManager &invisibility() { return *m_invisibility; }
	const InvisibilityManager &invisibility() const { return *m_invisibility; }
	// lane DECOMP-1: TheGameLogic + 0x174, the DOTManager (DOTNugget's damage over time; update in phase 1 after the weather, RW 0x62E8CF)
	DOTManager &dot() { return *m_dot; }
	const DOTManager &dot() const { return *m_dot; }
	// lane SPELL-3: TheTerrainLogic + 0x578, the map's optimized trees (GameLogic/Map/TerrainTrees.h); filled by MapObjectLoop, hashed once a tree changed
	TerrainTrees &trees() { return *m_trees; }
	const TerrainTrees &trees() const { return *m_trees; }
	// PORT 17 (issue #73): TheThreatFinderManager (RW 0xDE8888), the named threat areas of a map (GameLogic/System/ThreatFinder.h). Not a subsystem
	// with an update: retail only adds and removes finders and looks them up by name (RW 0x7EE260); a finder scans when it is asked. Its state is
	// the finders' and it travels with them (each finder's module xfers it, RW 0x7EDF70), so it is not a state-hash section of its own
	ThreatFinderManager &threatFinders() { return *m_threatFinders; }
	const ThreatFinderManager &threatFinders() const { return *m_threatFinders; }
	// lane TAINTAREA-1: TheTaintManager (RW 0xDE435C, GameLogic/System/TaintManager.h): the taint / elven wood grid; hashed (section "taint manager")
	// while a cell is painted
	TaintManager &taint() { return *m_taint; }
	const TaintManager &taint() const { return *m_taint; }
	// TheCaveSystem (GameLogic/System/CaveSystem.h), TheTerrainLogic's bridges (GameLogic/Map/LogicBridge.h) and TheMineshaftPortalNetworkManager
	// (GameLogic/Module/MineshaftPortalNetworkManager.h): each is hashed (its own section) and saved (block obfme:TunnelTracker) only while it is not empty
	CaveSystem &caves() { return *m_caves; }
	const CaveSystem &caves() const { return *m_caves; }
	LogicBridges &bridges() { return *m_bridges; }
	const LogicBridges &bridges() const { return *m_bridges; }
	MineshaftPortalNetworkManager &mineshafts() { return *m_mineshafts; }
	const MineshaftPortalNetworkManager &mineshafts() const { return *m_mineshafts; }
	// lane TAINTAREA-1: TheTerrainLogic's radius clear RW 0x683393 (BFME2 TerrainLogic::rva00282CFB): the grid's cells of `mode` (every painter's for -1)
	// within `radius` turn neutral, the TAINTEFFECT objects within it are destroyed and the map's trees within it are retired (GameLogic/Map/TerrainTaint.cpp)
	void clearTaintArea(const Coord3D &pos, float radius, int mode);
	// lane TAINTAREA-1: RW 0x683955 (BFME2 TerrainLogic::rva00283262): every TAINT object within `radius` clears the radius around itself (every
	// painter's) and is destroyed, then the radius clear at `pos` (the castle unpack, RW 0x79BF36)
	void clearTaintObjects(const Coord3D &pos, float radius);
	const CombatState &combat() const { return *m_combat; }
	const GameLogicSettings &settings() const { return m_settings; }
	void setClientHooks(ObjectClientHooks *hooks) { m_clientHooks = hooks; }
	// lane FX-2: the logic's calls into the client effect system (FireFX, death / damage / collapse FX ...), forwarded to the client's sink at the moment
	// of the call; not hashed, never read back (GameLogic/FXEvents.h). The frame's list is dropped at the start of each logic frame
	FXEventLog &fxEvents() { return m_fxEvents; }
	const FXEventLog &fxEvents() const { return m_fxEvents; }
	ObjectClientHooks *clientHooks() const { return m_clientHooks; }
	// lane AUDIO-4: TheLargeGroupAudio's face to the logic (the gate the LargeGroupAudioUpdate modules read, their calls forwarded to the client's sink;
	// GameLogic/LargeGroupAudioLink.h). The gate is set once at the new game (RW 0x62FD90); the events are not hashed
	// lane CAMPUI-1: TheMissionObjectiveTracker (RW 0xDE8C94; ScriptEngine/MissionObjectiveTracker.h): the map's objectives, reset with the game (RW 0x835E03)
	MissionObjectiveTracker &missionObjectives() { return m_missionObjectives; }
	const MissionObjectiveTracker &missionObjectives() const { return m_missionObjectives; }
	LargeGroupAudioLink &largeGroupAudio() { return m_largeGroupAudio; }
	const LargeGroupAudioLink &largeGroupAudio() const { return m_largeGroupAudio; }

	// ---- terrain and error reporting ----------------------------------------------------------------------------------------
	// the map's terrain (TerrainLogic::getGroundHeight); null until a map is loaded: ground height is then 0 everywhere and hasTerrain() says so
	void setTerrain(const TerrainLogic *terrain) { m_terrain = terrain; }
	bool hasTerrain() const { return m_terrain != nullptr; }
	const TerrainLogic *terrain() const { return m_terrain; }
	// MAP_SWITCH_BORDER: TheTerrainLogic's active boundary (W3DTerrainLogic + 0x3C; 0 from the constructor, RW 0x6847F9, and from every map load, RW
	// 0x4629AA). It lives here because the port's TerrainLogic is the immutable map view (as the trees, TheTerrainLogic + 0x578). Atomic: the client
	// (TacticalCamera, the placement's snap view) reads it while the logic worker runs (GameLogic/Map/ActiveBoundary.cpp)
	int activeBoundary() const { return m_activeBoundary.load(std::memory_order_relaxed); }
	// TerrainLogic vslot 0x20 (RW 0x462637, W3DTerrainLogic::getExtent): lo (0, 0), hi the active boundary's cells * 10.0f; false without a terrain or
	// without boundaries (retail: hi (0, 0))
	bool getActiveExtent(float &hiX, float &hiY) const;
	// RW 0x680E15 TerrainLogic::setActiveBoundary: true when the boundary changed (an index out of range, the active one or a boundary of zero width or
	// height changes nothing); then ThePartitionManager's region, TheShroudManager's grid, TheTerrainResourceManager's grid and every object follow it
	bool setActiveBoundary(int boundary);
	// GameData PartitionCellSize (GlobalData + 0xD4): the cell size setActiveBoundary gives TheTerrainResourceManager's new grid (RW 0x680E9B); 0 (a
	// logic no game configured) leaves that grid alone
	void setPartitionCellSize(float size) { m_partitionCellSize = size; }
	float partitionCellSize() const { return m_partitionCellSize; }
	// lane PROD-1: what production asks the produced objects' AI to do (GameLogic/AI/AICommandSink.h)
	AICommandSink &aiCommands() { return m_aiCommands; }
	// lane PROD-1: the producer of the NEXT object newObject makes (consumed by its constructor, so the creation modules already see it: HordeContain
	// makes no payload for a produced horde, B1 HordeContainCreatePayload.cpp)
	// the GameData numbers of the build arithmetic and command points (ProductionSettings::load), and the upgrade name -> type table the CommandSet
	// availability test needs (stop S-205); both must be set before production runs (PLAN rule 10)
	ProductionSettings &productionSettings() { return m_productionSettings; }
	const ProductionSettings &productionSettings() const { return m_productionSettings; }
	void setUpgradeTypes(const UpgradeTypeTable *table) { m_upgradeTypes = table; }
	const UpgradeTypeTable *upgradeTypes() const { return m_upgradeTypes; }
	void setPendingProducer(ObjectID id) { m_pendingProducer = id; }
	ObjectID takePendingProducer()
	{
		const ObjectID id = m_pendingProducer;
		m_pendingProducer = INVALID_ID;
		return id;
	}
	float getGroundHeight(float x, float y) const;
	// lane WALL-1: ZH TerrainLogic::getHighestLayerForDestination + getLayerHeight: the highest walkable surface at (x, y), a wall top or a ramp over the
	// terrain (the pathfinder's ground-grid layers); the terrain without an AI world
	// lane WALL-2: the height of the layer a point at (x, y, z) stands on (TheTerrainLogic vslot 0x1C with RW 0x680A75's layer): a wall top's, a ramp's or a
	// walkway's, the terrain elsewhere
	float getLayerHeightForDestination(float x, float y, float z) const;
	// lane WALL-3: TerrainLogic::alignOnTerrain's height with stickToGround (RW 0x6819D9 / BFME2 0x2811DD, vslot 0x48): the height of the layer RW 0x680A75
	// names at (x, y, z), 2.5 (RW 0xBE5AE8) above it on any layer but the ground; the terrain without an AI world. The move hint stands there (RW 0x48EDED)
	float getAlignOnTerrainHeight(float x, float y, float z) const;
	float getHighestLayerHeight(float x, float y) const;
	// problems nothing explains; each distinct text is kept once and reaches report().errors
	void reportError(const std::string &text);
	// lane BUILD-1: a rule met at runtime that is registered as a stop but not ported (a castle's PreBuiltList ...): each distinct text reaches report().stops once
	// (a view: the hot callers pass literals, and a noted text is found without building a std::string)
	void noteStop(std::string_view text)
	{
		if (t_deferredStops) // lane UBER-MT: a chunk of the job pool keeps its lines for the logic thread
		{
			if (t_deferredStops->empty() || t_deferredStops->back() != text)
			{
				t_deferredStops->emplace_back(text);
			}
			return;
		}
		// performance (diagnostics only): hot callers note the same literal every frame (eight times per stepping amoeba member); a text seen before is
		// found by its address and its content confirmed, instead of two ordered-tree walks over keys of ~250 characters. The ordered maps are never
		// cleared, so the kept iterator stays valid
		const auto fast = m_notedStopFast.find(text.data());
		if (fast != m_notedStopFast.end() && fast->second->first.size() == text.size() && fast->second->first == text)
		{
			++fast->second->second;
			return;
		}
		if (m_notedStops.find(text) == m_notedStops.end())
		{
			m_notedStops.emplace(text);
		}
		// lane QA-1: how often a game meets each stop (diagnostics, not simulation state)
		const auto hit = m_notedStopHits.find(text);
		if (hit != m_notedStopHits.end())
		{
			++hit->second;
		}
		else
		{
			m_notedStopHits.emplace(std::string(text), 1u);
		}
		if (m_notedStopFast.size() >= kNotedStopFastMax)
		{
			m_notedStopFast.clear(); // a caller that notes a temporary string brings a new address each time
		}
		m_notedStopFast[text.data()] = m_notedStopHits.find(text);
	}
	const std::map<std::string, unsigned, std::less<>> &notedStopHits() const { return m_notedStopHits; }

	// lane BACKLOG3 (S-2452): a radar event the logic's code makes for the client's radar. Retail calls TheRadar->createEvent (RW 0x6D98FA) from inside the
	// logic frame (the scripts' radar actions RW 0x7BC221 / 0x7BC250 / 0x7C0B61, the dozer's finished building RW 0x88E125); here the logic records the event
	// and the client's Radar reads it between frames (Radar::noteLogicEvents). Client notices only: never read back by the logic, not hashed. The list keeps
	// the last kRadarEventNotices (the radar's own 64 records, RW Radar + 0x2C); `seq` counts every notice of the game.
	struct RadarEventNotice
	{
		enum Source : std::uint8_t
		{
			SCRIPT = 0,       ///< a script's radar event action: an event and TheEva's position (RW 0x5DD1F3) for every client
			CONSTRUCTION = 1  ///< a dozer's finished building: for the client whose local player controls the dozer (RW 0x88DFC9 -> RW 0x68B749 isLocallyControlled)
		};
		std::uint32_t seq = 0;
		UnsignedInt frame = 0;
		int type = 0;          ///< RadarEventType as retail passes it (a script's parameter is not checked there either)
		Coord3D position{ 0.0f, 0.0f, 0.0f };
		Source source = SCRIPT;
		int playerIndex = -1;  ///< CONSTRUCTION: the dozer's controlling player
	};
	static constexpr size_t kRadarEventNotices = 64;
	// lane CHAT-1: what MSG_PLACE_BEACON did (RW 0x77C634), for the clients' presentation of it (the message lines, the sounds, the radar event, the EVA,
	// an enemy's hidden beacon): the logic decides the object, each client what its local player sees. Never hashed, never saved (presentation only)
	struct BeaconNotice
	{
		enum Kind : std::uint8_t
		{
			PLACED = 0,   ///< the beacon object was made
			TOO_MANY = 1, ///< the player already has MaxBeaconsPerPlayer beacons (the placer's client says so)
			FAILED = 2    ///< no beacon template, or the player is defeated (every client says so)
		};
		std::uint32_t seq = 0;
		UnsignedInt frame = 0;
		Kind kind = PLACED;
		int playerIndex = -1;
		ObjectID object = INVALID_ID;
		Coord3D position{ 0.0f, 0.0f, 0.0f };
	};
	static constexpr size_t kBeaconNotices = 64;
	void noteBeacon(BeaconNotice::Kind kind, int playerIndex, ObjectID object, const Coord3D &position);
	const std::vector<BeaconNotice> &beaconNotices() const { return m_beaconNotices; }
	// Presentation only: an upgrade completed in ProductionUpdate (RW 0x8A2080 .. 0x8A223B).
	// Consumed by the issuing player's HUD to display the completion message, play sounds, and emit radar event.
	struct UpgradeCompleteNotice
	{
		std::uint32_t seq = 0;
		int playerIndex = -1;
		ObjectID producerID = INVALID_ID;
		const UpgradeTemplate *upgrade = nullptr;
		Coord3D position{ 0.0f, 0.0f, 0.0f };
	};
	static constexpr size_t kUpgradeCompleteNotices = 64;
	void noteUpgradeComplete(int playerIndex, ObjectID producerID, const UpgradeTemplate *upgrade, const Coord3D &position);
	const std::vector<UpgradeCompleteNotice> &upgradeCompleteNotices() const { return m_upgradeCompleteNotices; }
	void noteRadarEvent(int type, const Coord3D &position, RadarEventNotice::Source source, int playerIndex);
	const std::vector<RadarEventNotice> &radarEventNotices() const { return m_radarEventNotices; }
	// S-2452: the reveals of hidden objects for the client's radar (GameLogic/System/StealthRevealNotice.h), as the radar events above: the last 64, read
	// between frames, never read back by the logic, not hashed, not saved. `seq` and `frame` are set here
	static constexpr size_t kStealthRevealNotices = 64;
	void noteStealthReveal(StealthRevealNotice notice);
	const std::vector<StealthRevealNotice> &stealthRevealNotices() const { return m_stealthRevealNotices; }
	// bumped when a logic-side radar input is written (an attack frame, a script or construction notice). The HUD reads those once per
	// logic frame and again when this changes, so a write after that frame was already sampled is not dropped, and a render frame with no write does not
	// walk every object.
	void noteRadarLogicWrite() { ++m_radarLogicWrites; }
	std::uint32_t radarLogicWrites() const { return m_radarLogicWrites; }

	// lane CAMP-1H: TheGameLogic + 0xA4, the game's difficulty (0 easy, 1 normal, 2 hard, 3 brutal): reset to 1 (GameLogic::reset RW 0x62D3EB),
	// prepareNewGame (RW 0x77948E) stores the new game message's difficulty here (the script engine's stays 1). Read by the difficulty bonus of a computer
	// player's objects outside a multiplayer game (Player::applyDifficultyBonusesForObject RW 0x6AC3E3) and the mission restart (RW 0x9221B6). Hashed.
	void setGameDifficulty(int d) { m_gameDifficulty = d; }
	int getGameDifficulty() const { return m_gameDifficulty; }
	// lane OCCLUDE-1: TheGameLogic + 0x99, the behind-building markers' switch: script action 298 OPTIONS_SET_OCCLUSION_MODE writes it (RW 0x7CE207 ->
	// RW 0x7BD549), GameLogic::init / reset / startNewGame set it (RW 0x62D1D2 / 0x62D3D6 / 0x62A22F); the renderer draws the occluded colours only while it
	// and GameData UseBehindBuildingMarker are set (RW 0x47074D). Not hashed and not saved (no GameLogic xfer reads it): presentation only
	void setShowBehindBuildingMarkers(bool on) { m_showBehindBuildingMarkers = on; }
	bool getShowBehindBuildingMarkers() const { return m_showBehindBuildingMarkers; }
	// PORT-301: TheGameLogic + 0x9F, the hero-experience-sharing switch: the GameLogic constructor sets it to 1 (RW 0x62D299: mov byte ptr [esi + 0x9F], 1), script
	// action 538 SET_HERO_EXPERIENCE_SHARING writes it (RW 0x7CDF99 -> RW 0x7BD3D1: the parameter's int (+ 8) != 0), and ShareExperienceBehavior::share reads it
	// (RW 0x883428: cmp byte ptr [eax + 0x9F], 0) to skip a HERO candidate when it is clear. Saved in obfme:GameLogic v6 (when off; older saves default true)
	// and included in the native state hash when off (SAVES.md §6).
	void setHeroExperienceSharing(bool on) { m_heroExperienceSharing = on; }
	bool getHeroExperienceSharing() const { return m_heroExperienceSharing; }
	// LOCAL-94: TheGameLogic + 0x9A (OPTIONS_SET_DRAWICON_UI_MODE, action 300, RW 0x7CE222 -> RW 0x7BD55C, DONOR BFME2 0x003BCA7B;
	// init / reset / startNewGame RW 0x62D1D9 / 0x62D3DD / 0x62A236; read by Drawable::drawIconUI RW 0x679134) and TheGameLogic + 0x9B
	// (OPTIONS_SET_PARTICLE_CAP_MODE, action 301, RW 0x7CE2B6 -> RW 0x7BD56F, DONOR BFME2 0x003BCA8E; init / reset / startNewGame RW 0x62D1E0 /
	// 0x62D3E4 / 0x62A23D; read by GameLogic::getParticleCapMode RW 0x441B52 at RW 0x4438ED). Not hashed (XferCRC skips them, RW 0x630ADF).
	void setShowDrawableIconUI(bool on) { m_showDrawableIconUI = on; }
	bool getShowDrawableIconUI() const { return m_showDrawableIconUI; }
	void setParticleCapMode(bool on) { m_particleCapMode = on; }
	bool getParticleCapMode() const { return m_particleCapMode; }
	// PORT-43: TheGameLogic + 0x118, m_rankLevelLimit: constructor RW 0x6301DD and startNewGame's init helper RW 0x62A20D (RW 0x62A11A, called at
	// RW 0x631555; GameLogic::reset RW 0x62D232 leaves +0x118 untouched) set 1000 (0x3E8); startNewGame's tail helper RW 0x6311ED (called at RW 0x6315A7)
	// copies GlobalData + 0xE94 (GameData PowerLimit, row RW 0xC00C00, EconomySettings::powerLimit) into +0x118 at RW 0x631420 .. 0x631436 when RW 0x625456
	// (isInSkirmishOrMultiplayerGame, Economy::isMultiplayerGame) is true; script action 279 PLAYER_SET_RANKLEVELLIMIT (RW 0x7CE020 -> RW 0x7BD1A8 ->
	// RW 0x7BB04E) sets max(limit, 1); GameLogic::xfer transfers +0x118 at RW 0x630D6F .. 0x630D78 (skipped on XferCRC, RW 0x630ADF). Its sole non-xfer
	// reader in game.dat (RW 0x6B350B inside TheLivingWorldLogic's RW 0x6B34EE) is unreachable dead code: RW 0x7827F6 only calls RW 0x6B34EE after
	// RW 0x602E64(TheGameLogic) != 0, and RW 0x6B34FD .. 0x6B3504 re-tests pure RW 0x602E64(TheGameLogic) and takes RW 0x6B3512 (InitialMaxRingLevel)
	static constexpr int kDefaultRankLevelLimit = 1000;
	void initRankLevelLimit();
	void setRankLevelLimit(int limit);
	int getRankLevelLimit() const { return m_rankLevelLimit; }
	bool isRankLevelLimitScripted() const { return m_rankLevelLimitScripted; }
	// lane RULES-1: the game setup's rules (RotWK TheGameInfo RW 0xDE892C + 0x60; all -1 when the game has no rule block, Common/MpGameRules.h) and
	// OpenBFME's Legendary Heroes factor (1 = off). Both are part of the state hash only when set, so a game without them keeps its hashes
	void setGameRules(const GameRules &rules) { m_gameRules = rules; }
	const GameRules &gameRules() const { return m_gameRules; }
	void setLegendaryHeroes(int factor) { m_legendaryHeroes = factor; }
	int legendaryHeroes() const { return m_legendaryHeroes; }
	// lane BFME2CAMP1: the script's buildability overrides (TECHTREE_MODIFY_BUILDABILITY_OBJECT, RW 0x7BCF6C). TARGET FACTS: GameLogic + 0x10 is a hash map
	// keyed by the template's name (template + 0x64) to a Buildable value (0 Yes, 1 Ignore_Prerequisites, 2 No, 3 Only_By_AI); RW 0x62FEE6 sets the
	// entry (made when absent: RW 0x62F051), RW 0x62EE6D finds it, and ThingTemplate::getBuildable (RW 0x73BFE8) answers the entry when there is one,
	// else the template's own byte + 0x602. A null template sets / finds nothing. Nothing removes an entry within a game. The map is only looked up,
	// so its order is no state (kept sorted here for the save and the hash)
	void setBuildableStatusOverride(const ThingTemplate *tt, std::int32_t status);
	bool findBuildableStatusOverride(const ThingTemplate *tt, std::int32_t &status) const;
	const std::map<std::string, std::int32_t> &buildableStatusOverrides() const { return m_buildableOverrides; }
	// lane BFME2CAMP1: the current campaign's carry-over (TheLinearCampaignManager + 0x10's LinearCampaign, GameLogic/CampaignCarryover.h) while this game
	// is a mission of one: set by the mission's start (before addCarryoverStuffToMap), read and changed by the VICTORY / QUICKVICTORY actions
	// (onCurrentMissionWon RW 0x5EBAEE) and the delayed carry-over script action / condition; the campaign's progress takes it after the game. Retail keeps
	// it outside the logic (the campaign manager); here it lives with the game so its save and hash hold it. None: not a campaign game (or a campaign
	// without the carry-over)
	void setCampaignCarryover(std::optional<CampaignCarryover::State> s) { m_campaignCarryover = std::move(s); }
	CampaignCarryover::State *campaignCarryover() { return m_campaignCarryover ? &*m_campaignCarryover : nullptr; }
	const CampaignCarryover::State *campaignCarryover() const { return m_campaignCarryover ? &*m_campaignCarryover : nullptr; }
	// lane CHEAT-1, OpenBFME: the game's Cheat Mode (GameLogic/CheatMode.h): off unless LiveGame::load configures the cheat seat from the game setup
	CheatMode::State &cheatMode() { return m_cheatMode; }
	const CheatMode::State &cheatMode() const { return m_cheatMode; }
	// lane UBER-1: the simulation profile (Common/SimulationProfile.h; set before the first frame). Hashed only when Uber, so a Faithful game keeps its hash
	void setSimulationProfile(SimulationProfile p) { m_simulationProfile = p; }
	SimulationProfile simulationProfile() const { return m_simulationProfile; }
	bool uber() const { return m_simulationProfile == SimulationProfile::Uber; }
	ParallelUpdate &parallelUpdate() { return *m_parallelUpdate; } ///< lane UBER-MT
	EvaDamage::ScanMemory &evaScans() { return *m_evaScans; }      ///< lane UBER-MT (Enhanced only; the client's, not state)
	// lane BFME2MODE-0 (AGENTS.md, docs/EDITIONS.md): the game edition, decided by the mounted data (Common/GameEdition.h isBfme2Data) when the game loads.
	// The one accessor every edition variant reads (per system, e.g. SkirmishAI/SkirmishAIEditionRules.h); not hashed in Phase 0 (the data identity already
	// differs between the editions)
	void setEdition(GameEdition e) { m_edition = e; }
	GameEdition edition() const { return m_edition; }

	// ---- frame ------------------------------------------------------------------------------------------------------------
	UnsignedInt getFrame() const { return m_frame; }
	// RW 0x625130: the logic is running (the frame advances in phase 1)
	void setFrameAdvance(bool on) { m_frameAdvance = on; }
	// one engine tick: update(phase) of RW 0x62E4E8, phase 1..6
	void update(int phase);
	// the six phases of one logic frame, back to back
	void runLogicFrame();
	int getLastPhase() const { return m_lastPhase; }
	bool isInUpdate() const { return m_inUpdate; }

	// ---- objects ----------------------------------------------------------------------------------------------------------
	// ZH GameLogic::friend_createObject / ThingFactory::newObject (Common/Thing/ThingFactoryObjects.cpp): the whole creation order
	Object *newObject(const ThingTemplate *tt, Team *team, const ObjectStatusMaskType &status, ObjectID id = INVALID_ID);
	Object *findObjectByID(ObjectID id) const;
	Object *getFirstObject() const { return m_objectHead; }
	Object *getLastObject() const { return m_objectTail; }
	size_t getObjectCount() const { return m_objectCount; }
	ObjectID getNextObjectID() const { return m_nextObjectID; }
	ObjectID allocateObjectID()
	{
		while (isTreeObjectID(m_nextObjectID))
		{
			++m_nextObjectID;
		}
		return m_nextObjectID++;
	}
	// lane MODS-3: edain-unchained.unique-production-id's one counter (pre-increment: the first id is 1)
	unsigned nextSharedProductionID() { return ++m_sharedProductionID; }
	// the four tree stand-ins' own ids (RW 0x62F397 / BFME2 0x646422), outside the counter
	static bool isTreeObjectID(ObjectID id) { return ::isTreeObjectID(id); }
	// tests: size of the dense object-id table (fixed tree stand-in ids must not expand it)
	size_t idTableSizeForTest() const { return m_objectsById.size(); }
	// an object made with an explicit id keeps later allocations above it (retail's constructor leaves the counter alone, RW 0x699E4A; only the trees' ids
	// come from outside it)
	void noteExplicitObjectID(ObjectID id)
	{
		if (id >= m_nextObjectID && !isTreeObjectID(id))
		{
			m_nextObjectID = id + 1;
			while (isTreeObjectID(m_nextObjectID))
			{
				++m_nextObjectID;
			}
		}
	}
	// what the object layer reads from a template, parsed once. The cache is keyed by the final-override template pointer: call reset()
	// (or invalidateTemplateInfo) before ThingFactory::reset deletes a map's overrides.
	const ObjectTemplateInfo &templateInfo(const ThingTemplate *finalOverride);
	void invalidateTemplateInfo();
	// lane MODULES-2 (performance): the crush fields of a template (CrushTemplateInfo::of, about 15 field lookups by name) read once per final-override
	// template, under the same lifetime rule as templateInfo
	const CrushTemplateInfo &crushInfo(const ThingTemplate *finalOverride);
	// RW 0x62BA64 addObjectToLookupTable: the object is findable by id from the moment it has its id (Object::setID, RW 0x68BC01, called by the
	// constructor), BEFORE registerObject; registerObject adds it again (RW 0x62BAAF), which changes nothing
	void friend_addObjectToLookup(Object *obj);
	void friend_removeObjectFromLookup(Object *obj);
	// RW 0x62BA8B (see the header comment)
	void registerObject(Object *obj);
	// RW 0x62B921
	void friend_awakenUpdateModule(Object *obj, UpdateModule *u, UnsignedInt when);
	// lane HORDE-2 (the formation swap): `old` leaves the scheduler and `replacement` joins it as registerObject adds a module (RW keeps the swapped module's own entry)
	void friend_replaceUpdateModule(UpdateModule *old, UpdateModule *replacement);

	// ---- destruction (spec 5.5) -------------------------------------------------------------------------------------------
	// ZH GameLogic::destroyObject: queues the object; it is deleted by processDestroyList (phase 5)
	void destroyObject(Object *obj);
	// RW 0x62A2C9
	void processDestroyList();
	size_t destroyQueueSize() const { return m_objectsToDestroy.size(); }
	// deletes every object at once (a new game: ZH GameLogic::reset); the frame and the id counter restart
	void reset();

	// ---- the scheduler's view (tests, reports, the state hash) ----------------------------------------------------------
	const std::vector<UpdateModule *> &updateVector(int phase) const { return m_updates[phase]; }
	const std::vector<UpdateModule *> &sleepingVector() const { return m_sleeping; }
	UpdateModule *currentUpdate() const { return m_current; }
	// RW 0x62BCBF: rebuild the vectors from the object list (what a load does); exposed for the test that the registration loop and
	// the incremental path agree
	void rebuildUpdateVectors();

	// ---- the phase work table -------------------------------------------------------------------------------------------
	struct PhaseWork
	{
		int phase = 0;
		std::string name;
		std::string source;     ///< the RW address(es) the row was read at
		bool builtin = false;   ///< ported here
		std::function<void()> installed; ///< a lane's implementation (empty for a builtin and for an unported row)
		unsigned long long runs = 0;
	};
	const std::vector<PhaseWork> &phaseWork() const { return m_phaseWork; }
	// installs a lane's implementation of a row (the name must be one of phaseWork()); false when there is no such row or it is builtin
	bool installPhaseWork(const std::string &name, std::function<void()> fn);
	// the rows that have neither a builtin nor an installed function: the stop S-143 report
	std::vector<std::string> unportedPhaseWork() const;

	// ---- sendObjectCreated (RW 0x628882) and the OnCreated dispatch (LUA-1) ------------------------------------------------------
	// TARGET (RW 0x628882, the start of Object::initObject, RW 0x693D2A): the ONE function every creation of a full object goes through: (1)
	// GetGameLogicRandomValue(1, 999, "GameLogic.cpp", 0x19A7), unconditional (the drawable's seed); (2) the Drawable is made and bound; (3) the
	// object enters the script world and OnCreated is dispatched. LuaScriptEngine::sendObjectCreated (lane LUA-1) owns that order for the real
	// script engine; it is installed here as the ObjectCreatedProc, which gets a `bindDrawable` closure (the client hook) to run at step (2) and
	// returns the drawn seed. With no proc installed GameLogic makes the draw and the bind itself, counts the object in `creationsWithoutDispatch`
	// and reports the missing OnCreated dispatch (stop S-147). The live game (LiveGame / LiveScripting) installs the proc: ONE creation path, one
	// creation draw per object.
	typedef std::function<int(Object &, const std::function<void()> &bindDrawable)> ObjectCreatedProc;
	void setObjectCreatedProc(ObjectCreatedProc proc) { m_objectCreatedProc = std::move(proc); }
	bool hasObjectCreatedProc() const { return (bool)m_objectCreatedProc; }
	// RW 0x628882: returns the drawn seed
	int sendObjectCreated(Object &obj);
	// TARGET RW 0x68E31F (the call at the end of the Object constructor, RW 0x69A6C6) and RW 0x68C18F (in the destructor, RW 0x69A89D): an object
	// ENTERS the world (the radar, the partition and script-world registration of LUA-1's objectEnteredWorld) and LEAVES it. The same two functions are
	// called from the contain modules when an object is put inside / taken out of a container. The registrations themselves are not ported here
	// (stop S-142); these are the seams the lanes that port them (and LUA-1's LuaScriptEngine::objectEnteredWorld / objectLeftWorld) install.
	// lane HERO-2: the engine's other dispatch sites of the script engine (RW 0x7379CB(slot, object, args): LuaScriptEngine::dispatchInternal; slot i is the
	// built-in event i of RW 0x73449A, e.g. 8 BeScary from SpecialAbilityUpdate's SPECIAL_SCREECH trigger RW 0x854968). The live game (LiveScripting) installs
	// the proc; with none installed the call is counted and reported (stop S-1220), never dropped silently
	typedef std::function<void(int slot, Object &self, const LuaEventArgs &args)> ScriptEventProc;
	void setScriptEventProc(ScriptEventProc proc) { m_scriptEventProc = std::move(proc); }
	void dispatchScriptEvent(int slot, Object &self, const LuaEventArgs &args);
	void deselectObject(Object &obj, std::uint32_t playerMask, bool affectClient);
	unsigned long long scriptEventsWithoutDispatch() const { return m_scriptEventsWithoutDispatch; }
	// lane NUGGET-1: LuaEventNugget's events by name (RW 0x911EDC): TheLuaScriptEvents' FindEvent (RW 0x735388) answers whether the name is an event (internal slot,
	// scripted event, model condition or object status record); then each receiver gets the dispatch RW 0x735F53. The live game installs both; with none
	// installed the lookup says "unknown" and the delivery is counted in scriptEventsWithoutDispatch (stop S-1220)
	typedef std::function<bool(const std::string &name)> NamedScriptEventFindProc;
	typedef std::function<void(const std::string &name, Object &self, const LuaEventArgs &args)> NamedScriptEventProc;
	void setNamedScriptEventProcs(NamedScriptEventFindProc find, NamedScriptEventProc dispatch)
	{
		m_namedScriptEventFind = std::move(find);
		m_namedScriptEventProc = std::move(dispatch);
	}
	bool hasNamedScriptEvents() const { return (bool)m_namedScriptEventFind && (bool)m_namedScriptEventProc; }
	bool findNamedScriptEvent(const std::string &name) const { return m_namedScriptEventFind && m_namedScriptEventFind(name); }
	void dispatchNamedScriptEvent(const std::string &name, Object &self, const LuaEventArgs &args);
	void countScriptEventWithoutDispatch() { ++m_scriptEventsWithoutDispatch; }
	// lane HERO-2: RW 0x663E32, the ModelCondition script events, called first in the AI update (RW 0x66964D) with the snapshot the AI keeps (+ 0x290):
	// before logic frame 2 only the snapshot is taken; afterwards, when the object's flags (+ 0x10C) differ from it, the installed proc dispatches the
	// ModelConditionEvent records the change entered (RW 0x7378DA) and the snapshot takes the flags. The ObjectStatusEvent half (RW 0x737954 with + 0x2DC)
	// is not ported (S-129)
	typedef std::function<void(Object &self, const std::array<std::uint32_t, 19> &before)> ModelConditionEventProc;
	void setModelConditionEventProc(ModelConditionEventProc proc) { m_modelConditionEventProc = std::move(proc); }
	// S-090 inference: authored animation-state events run before the client flush.
	void setAnimationConditionEventProc(ModelConditionEventProc proc) { m_animationConditionEventProc = std::move(proc); }
	void animationConditionEvents(Object &obj, const std::array<std::uint32_t, 19> &before)
	{
		if (m_animationConditionEventProc) m_animationConditionEventProc(obj, before);
	}
	void scriptModelConditionEvents(Object &self, std::array<std::uint32_t, 19> &snapshot);
	typedef std::function<void(Object &)> WorldHook;
	void setWorldHooks(WorldHook entered, WorldHook left)
	{
		m_enteredWorld = std::move(entered);
		m_leftWorld = std::move(left);
	}
	// MOVE-1: further listeners of the same two seams (the pathfinder world); they run after the one setWorldHooks installed, in the order added
	// returns a token for removeWorldHooks: a listener whose owner is destroyed before the logic must remove itself.
	// lane GARRISON-1: `containment` marks a listener that is part of RW 0x68E31F / 0x68C18F themselves (the shroud registration, RW 0xB4D900 / 0xB4E2A0): it also
	// runs when a contain takes an object out of the world and puts it back (friend_containLeaveWorld / friend_containEnterWorld). The other listeners (the
	// pathfinder's adapters) only see the object's creation and its destruction.
	// lane DECOMP-3: `leaveWhenOut` (with `containment`) also runs `left` at the destruction of an object a contain already took out of the world: RW 0x68C18F calls
	// the skirmish AI manager's RW 0x6A99CB without testing + 0x474 (RW 0x68C1FA); in a contain's transitions such a listener runs last, after the partition
	// and the script world (RW 0x68E42D / 0x68C205), the other containment listeners (the shroud) first
	int addWorldHooks(WorldHook entered, WorldHook left, bool containment = false, bool leaveWhenOut = false)
	{
		const int token = ++m_nextListenerToken;
		m_extraWorldHooks.push_back(ExtraHooks{ token, std::move(entered), std::move(left), containment, leaveWhenOut });
		return token;
	}
	void removeWorldHooks(int token)
	{
		for (size_t i = 0; i < m_extraWorldHooks.size(); ++i)
		{
			if (m_extraWorldHooks[i].token == token)
			{
				m_extraWorldHooks.erase(m_extraWorldHooks.begin() + (long)i);
				return;
			}
		}
	}
	// the Object constructor's world entry (RW 0x69A6C6 -> 0x68E31F) and the destructor's exit (RW 0x69A89D -> 0x68C18F). An object a contain already took out of
	// the world (Object::isInWorld false) does not leave the partition, the script world or the containment listeners a second time; the other listeners still
	// see its destruction
	void friend_objectEnteredWorld(Object &obj);
	void invisibilityNoteCreated(Object &obj); // lane STEALTH-2 (GameLogic.cpp: InvisibilityManager::noteCreated, RW 0x69A6BF just before the world entry)
	void friend_objectLeftWorld(Object &obj);
	// lane GARRISON-1: RW 0x68E31F / 0x68C18F called by a contain module (OpenContain::addOrRemoveObjFromWorld RW 0x865D3D, the horde garrison RW 0x990E5F /
	// 0x990EE6): the partition, the script world and the containment listeners; Object::isInWorld (RW + 0x474) follows. Calling them for an object already in
	// (out of) the world does nothing (the callers test + 0x474 first)
	void friend_containEnterWorld(Object &obj);
	void friend_containLeaveWorld(Object &obj);
	// how many times a contain moved an object into or out of the world (a cache key: TargetFinder rebuilds its grid when it changes within a frame; not game state)
	unsigned containWorldTransitions() const { return m_containWorldTransitions; }
	// lane MODULES-2: ThePartitionManager of this game (GameLogic/Object/PartitionManager.h; RW 0xDE4354): an object enters it with the world (RW 0x68E31F, not an
	// INERT or PROJECTILE template), a transform or team change marks it, the partition row re-links the marked entries before the collisions (RW 0x62E93B)
	PartitionManager &partition() { return *m_partition; }
	const PartitionManager &partition() const { return *m_partition; }
	// TheCollisionManager of this game (GameLogic/Object/CollisionManager.h; RW 0xDE4360): which objects touch. An Original game updates it in the partition
	// row (AIWorld::attach); the Uber profile has its own passes
	CollisionManager &collision() { return *m_collision; }
	const CollisionManager &collision() const { return *m_collision; }
	// the object's place, geometry or owner changed: both spatial managers look at it again in their next update (Object + 0x4E8 -> RW 0xA39570,
	// + 0x4EC -> RW 0xB6C700)
	void markMoved(Object &obj);
	// lane MODULES-2: the game's side of TheEmotionSystem (GameLogic/System/EmotionSystem.h): the SCARY / HERO object list the fear and hero scans walk
	EmotionWorld &emotions() { return *m_emotions; }
	const EmotionWorld &emotions() const { return *m_emotions; }
	// VIS-1: TheShroudManager of this game (GameLogic/System/ShroudManager.h; RW 0xDE4358): null until a game attaches one (ShroudManager::attach)
	void setShroud(ShroudManager *shroud) { m_shroud = shroud; }
	ShroudManager *shroud() const { return m_shroud; }
	// MOVE-1: the pathfinder / AI world of this game (GameLogic/AI/AIWorld.h; TheAI): null until the game that has one installs it
	void setAIWorld(AIWorld *ai) { m_aiWorld = ai; }
	AIWorld *aiWorld() const { return m_aiWorld; }
	// objects created without the OnCreated dispatch (no ObjectCreatedProc installed): counted and reported (S-147)
	unsigned long long creationsWithoutDispatch() const { return m_creationsWithoutDispatch; }

	// OpenBFME seam: listeners run at the very end of each logic frame (the end of phase 6, after the players' per-frame work), in the order added. None by default.
	typedef std::function<void(UnsignedInt frame)> EndOfFrameHook;
	int addEndOfFrameHook(EndOfFrameHook hook)
	{
		const int token = ++m_nextListenerToken;
		m_endOfFrameHooks.push_back(EndOfFrameEntry{ token, std::move(hook) });
		return token;
	}
	void removeEndOfFrameHook(int token)
	{
		for (size_t i = 0; i < m_endOfFrameHooks.size(); ++i)
		{
			if (m_endOfFrameHooks[i].token == token)
			{
				m_endOfFrameHooks.erase(m_endOfFrameHooks.begin() + (long)i);
				return;
			}
		}
	}

	// ---- state hash and reports -------------------------------------------------------------------------------------------
	// MOVE-1: logic state that lives outside the objects (the pathfinder's queues) joins the hash through a contributor; they run after the players, in the order added
	typedef std::function<void(StateHasher &)> StateHashContributor;
	// returns a token for removeStateHashContributor (the contributor's owner removes it when it goes first)
	// `name` (lane MP-1) labels the contributor's section of the desync report's per-subsystem breakdown ("" = "contributor N")
	int addStateHashContributor(StateHashContributor c, std::string name = std::string(), const StateHashRuns *runs = nullptr)
	{
		const int token = ++m_nextListenerToken;
		m_hashContributors.push_back(HashContributor{ token, std::move(c), std::move(name), runs });
		return token;
	}
	void removeStateHashContributor(int token)
	{
		for (size_t i = 0; i < m_hashContributors.size(); ++i)
		{
			if (m_hashContributors[i].token == token)
			{
				m_hashContributors.erase(m_hashContributors.begin() + (long)i);
				return;
			}
		}
	}
	size_t hashContributorCount() const { return m_hashContributors.size(); }
	size_t extraWorldHookCount() const { return m_extraWorldHooks.size(); }
	// the deterministic world state hash (Common/StateHash.h): frame, id counter, RNG state, scheduler vectors, objects in list order,
	// players and teams. O(objects + modules).
	std::uint32_t computeStateHash() const;
	// lane MP-1: the same hash cut into its sections (desync reports name the diverging subsystem): every section hashed on its own, in the order
	// computeStateHash feeds them; `objects` (optional) gets every object's own hash in list order. `total` is computeStateHash().
	struct StateHashSection
	{
		std::string name;
		std::uint32_t value = 0;       ///< the section hashed on its own (from 0)
		// the total's running value before and after this section was fed: consecutive sections chain (before = the previous after, the first starts at 0,
		// the last ends at the total), so the sections cover every word of the total (local diagnostics; not exchanged)
		std::uint32_t chainBefore = 0, chainAfter = 0;
	};
	struct ObjectStateHash
	{
		ObjectID id = 0;
		std::string templateName;
		std::uint32_t value = 0;
	};
	std::uint32_t computeStateHashBreakdown(std::vector<StateHashSection> &sections, std::vector<ObjectStateHash> *objects) const;

	// ---- lane SAVE-4a: the snapshot (Common/GameState.h, docs/SAVES.md; GameLogicSnapshot.cpp) ----------------------------------------------------
	// The registry of every simulation subsystem's block (registerSnapshotBlocks: the core blocks with their xfer, the others declared for the SAVE-4
	// lanes that port them). A save while any block lacks an xfer, or while a section of the state hash has no block, is a named refusal; so is a save
	// during a logic frame. A load needs the game the snapshot came from already started (its START and map: the players, prototypes and objects'
	// templates come from there), then overwrites its state block by block and runs the post-process (the team members are linked again).
	GameState &gameState() { return *m_gameState; }
	const GameState &gameState() const { return *m_gameState; }
	std::vector<std::string> stateHashSectionNames() const; ///< the sections of computeStateHashBreakdown, in order
	// lane SAVE-4c: the acceptance stops of its blocks (S-4220 .. S-4222), reported with the save stops (CommandLogLoad::stopLines)
	static std::vector<std::string> aiSnapshotStopLines();
	bool saveSnapshot(std::vector<std::uint8_t> &out, std::string *error);
	bool loadSnapshot(const std::vector<std::uint8_t> &bytes, std::string *error);
	// the core block obfme:GameLogic: the frame, the frame-advance switch, the difficulty, the game rules, the Legendary Heroes factor, the execution
	// profile and the next object id (OpenBFME native; retail's CHUNK_GameLogic RW 0x6308F3 also holds the objects: SAVE-4b's obfme:Objects)
	void xferCore(Xfer &x);
	// ---- lane SAVE-4b: the objects, the scheduler and the object-side subsystems (GameLogicObjectSnapshot.cpp) -----------------------------------------
	// obfme:Objects: every object in list order (a table of id, template, team and status first, then each object's block, Object::xfer). Loading removes
	// this game's objects, creates the snapshot's with their ids, teams and status (onCreate and initObject run, as ZH's load does), loads each, then
	// removes any object those creations made on their own and loads the core blocks again (an object's creation changes its player and the logic RNG).
	void xferObjects(Xfer &x);
	// obfme:UpdateScheduler: the four phase vectors and the sleeping vector in order (object id, module index), the destroy list
	void xferScheduler(Xfer &x);
	// tests only: the Objects block leaves out the modules `omit` answers (each leaves an empty block, loading skips it); used to test SAVE-4b's part on a
	// game whose other modules belong to a lane not merged yet (the AI update family, SAVE-4c). Off by default; never set in a game
	void setSnapshotModuleFilter(std::function<bool(const BehaviorModule &)> omit) { m_snapshotOmit = std::move(omit); }
	bool snapshotOmitsModule(const BehaviorModule &m) const { return m_snapshotOmit && m_snapshotOmit(m); }
	// the links an Objects load stages (SAVES.md section 8, rules for xfer authors, rule 4): an object's container and a contain's rider / crew lists are
	// read as ids, validated from both sides once every object has loaded, and only then installed (`install` receives the objects, in the saved order)
	struct SnapshotLink
	{
		enum Role
		{
			CONTAINED_BY, ///< the object `owner`'s container (one id, INVALID_ID for none)
			RIDERS        ///< the contain of object `owner` lists these objects (its riders, a horde's members, a siege crew)
		};
		Role role = RIDERS;
		ObjectID owner = INVALID_ID;
		std::vector<ObjectID> ids;
		std::string what;
		std::function<void(const std::vector<Object *> &)> install;
	};
	// while an Objects load runs: the saved object table (an id outside it names no object of the snapshot, even when the creations made one) and the
	// staged links; both null otherwise
	const std::set<ObjectID> *snapshotObjectTable() const { return m_snapshotTable; }
	// true while loadSnapshot makes the saved objects again. Retail makes them for the neutral player (RW 0x630BEC .. 0x630C02, the team RW 0x630CAA hands
	// to newObject) and restores the owner afterwards; the port makes them with their saved team, so an onCreate that tests its owner asks this
	bool creatingSnapshotObjects() const { return m_creatingSnapshotObjects; }
	bool stagingSnapshotLinks() const { return m_snapshotLinks != nullptr; }
	void stageSnapshotLink(SnapshotLink link) { m_snapshotLinks->push_back(std::move(link)); }
	// the acceptance stops of SAVE-4b's blocks (S-4190 .. S-4193), reported with the snapshot's (CommandLogLoad::stopLines)
	static std::vector<std::string> objectSnapshotStopLines();

	struct UnportedClassStat
	{
		size_t modules = 0;  ///< live module instances of the class
		size_t objects = 0;  ///< live objects that have at least one
		int interfaceMask = 0;
	};
	struct Report
	{
		UnsignedInt frame = 0;
		size_t objects = 0;
		size_t destroyed = 0;                                 ///< objects deleted by processDestroyList so far
		size_t updateModules = 0, sleepingModules = 0;
		std::map<std::string, UnportedClassStat> unportedModules; ///< live, by class (stop S-140)
		std::map<std::string, size_t> unportedCreated;            ///< ever made, by class
		std::map<std::string, size_t> helperShells;               ///< live helper shells by name (stop S-141)
		unsigned long long unportedUpdateCalls = 0;
		unsigned long long creationsWithoutDispatch = 0;
		unsigned long long weaponStatusSerialFrames = 0;      ///< lane PERF-WS: frames whose final list held an awake module that is no WeaponStatusHelper (the pass ran serially)
		unsigned long long weaponStatusPooledFrames = 0;      ///< lane PERF-WS: frames whose pre-pass filled at least one entry on the pool for the pass to apply
		std::vector<std::string> errors;                      ///< problems nothing explains (a bad KindOf line, ...), never dropped
		std::vector<std::string> stops;                       ///< the stop lines that apply to this run
		std::map<std::string, unsigned, std::less<>> stopHits; ///< per-stop runtime counts (diagnostics, not simulation state)
	};
	Report report() const;

private:
	friend class Object;
	void linkObject(Object *obj);
	void unlinkObject(Object *obj);
	// the rows of the phase work table, in table order (buildPhaseWorkTable keeps the same order)
	enum Row
	{
		ROW_LOGIC_DEBUG_FRAME, ROW_FREEZE_GATE, ROW_FRAME_ADVANCE, ROW_COMMAND_ONLY, ROW_FRAME2_OBJECT_BLOCK, ROW_PATHFINDER_QUEUE, ROW_SUBSYSTEMS_PHASE1,
		ROW_LOGIC_CRC, ROW_RECORDER_STATS, ROW_COMMAND_LIST, ROW_DRAWABLE_CALLBACK, ROW_PARTITION_COLLISION, ROW_RECORD_TRANSFORMS, ROW_SCHEDULER, ROW_AI_UPDATE,
		ROW_DEFERRED_DRAIN, ROW_SUBSYSTEMS_BEFORE_DESTROY, ROW_PROCESS_DESTROY_LIST, ROW_SUBSYSTEMS_AFTER_DESTROY, ROW_END_OF_FRAME_CHECKS, ROW_PENDING_DAMAGE,
		ROW_LOGIC_TIME_NOTIFY, ROW_COUNT
	};
	void runRow(Row row)
	{
		PhaseWork &w = m_phaseWork[(size_t)row];
		if (w.installed)
		{
			w.installed();
			++w.runs;
		}
	}
	void runModules(int phase);
	void prepareWeaponStatusWork(const std::vector<UpdateModule *> &vec); // lane PERF-WS: the final list's conditions on the logic job pool
	void migrateForeverModules(int vectorIndex);
	void endOfFrameObjectChecks();
	void endOfFrameObjectCheck(Object &obj); ///< of one object
	// lane UBER-MT: the Enhanced frame's work on the logic job pool; asked only when uber()
	friend class ParallelUpdate;
	std::unique_ptr<ParallelUpdate> m_parallelUpdate;
	std::unique_ptr<EvaDamage::ScanMemory> m_evaScans;
	static inline thread_local std::vector<std::string> *t_deferredStops = nullptr; ///< ParallelUpdate::StopScope
	void buildPhaseWorkTable();
	void removeUpdateModule(UpdateModule *u);

	ThingFactory &m_things;
	ModuleFactory &m_modules;
	PlayerList &m_players;
	GameLogicRandom m_random;
	GameLogicSettings m_settings;
	ProjectedShadowManager m_projectedShadows; // Per world, survives reset until the modules release their emitters.
	std::unique_ptr<Economy> m_economy;
	std::unique_ptr<CombatState> m_combat;
	FXEventLog m_fxEvents; // lane FX-2 (not hashed)
	LargeGroupAudioLink m_largeGroupAudio; // lane AUDIO-4
	MissionObjectiveTracker m_missionObjectives; // lane CAMPUI-1
	std::unique_ptr<VictoryConditions> m_victory;
	LivingWorldBattleTags m_livingWorldTags;
	void xferLivingWorldTags(Xfer &x);
	void xferControlBarOverrides(Xfer &x); // version 7 of xferCore // WOTR2 milestone 7 (GameLogicSnapshot.cpp)
	std::unique_ptr<BuildAssistantSell> m_sell; // lane FACT-A
	std::unique_ptr<SkirmishAIManager> m_skirmishAI;
	std::unique_ptr<ExperienceWorld> m_experience; // lane XP-1
	std::unique_ptr<CreateAHeroGame> m_createAHeroes; // lane HERO-2
	std::unique_ptr<GlobalWeatherSystem> m_weather; // lane SPELL-2
	std::unique_ptr<InvisibilityManager> m_invisibility; // lane STEALTH-1
	std::unique_ptr<DOTManager> m_dot;                   // lane DECOMP-1
	std::unique_ptr<TerrainTrees> m_trees;               // lane SPELL-3
	std::unique_ptr<ThreatFinderManager> m_threatFinders; // PORT 17: RW 0xDE8888
	std::unique_ptr<TaintManager> m_taint;               // lane TAINTAREA-1
	std::unique_ptr<CaveSystem> m_caves;
	std::unique_ptr<LogicBridges> m_bridges;
	std::unique_ptr<MineshaftPortalNetworkManager> m_mineshafts;
	std::unique_ptr<ScriptEngine> m_scriptEngine;        // lane SCRIPT-1
	CastleTemplateStore m_castleTemplates;
	std::set<std::string, std::less<>> m_notedStops;
	std::map<std::string, unsigned, std::less<>> m_notedStopHits;
	std::unordered_map<const char *, std::map<std::string, unsigned, std::less<>>::iterator> m_notedStopFast; // noteStop's fast path (by text address)
	static constexpr size_t kNotedStopFastMax = 4096;                                                         // the fast path's size bound
	std::vector<RadarEventNotice> m_radarEventNotices; ///< lane BACKLOG3: oldest first, at most kRadarEventNotices
	std::vector<BeaconNotice> m_beaconNotices; ///< lane CHAT-1: oldest first, at most kBeaconNotices
	std::uint32_t m_beaconSeq = 0;
	std::vector<UpgradeCompleteNotice> m_upgradeCompleteNotices;
	std::uint32_t m_upgradeCompleteSeq = 0;
	std::uint32_t m_radarEventSeq = 0;
	std::vector<StealthRevealNotice> m_stealthRevealNotices; ///< S-2452: oldest first, at most kStealthRevealNotices
	std::uint32_t m_stealthRevealSeq = 0;
	std::uint32_t m_radarLogicWrites = 0; // see noteRadarLogicWrite
	ObjectClientHooks *m_clientHooks = nullptr;
	ObjectCreatedProc m_objectCreatedProc;
	ScriptEventProc m_scriptEventProc;
	NamedScriptEventFindProc m_namedScriptEventFind;
	NamedScriptEventProc m_namedScriptEventProc;
	ModelConditionEventProc m_modelConditionEventProc;
	ModelConditionEventProc m_animationConditionEventProc;
	unsigned long long m_scriptEventsWithoutDispatch = 0;
	WorldHook m_enteredWorld, m_leftWorld;
	struct ExtraHooks
	{
		int token;
		WorldHook entered, left;
		bool containment = false;
		bool leaveWhenOut = false;
	};
	std::uint32_t hashState(std::vector<StateHashSection> *sections, std::vector<ObjectStateHash> *objects) const; // lane MP-1
	// lane UBER-1: the Uber profile's "objects" section: every object's own hash on the logic job pool, then (count, id, hash) in list order
	void hashObjectsUber(StateHasher &x) const;
	void chainObjectsUber(StateHasher &x) const;
	void gatherHashObjects() const;
	size_t listHashObjects() const;
	static constexpr size_t kHashObjectsPerJob = 64;
	mutable std::vector<const Object *> m_uberHashObjects;  ///< scratch of hashObjectsUber (the logic owner thread only)
	mutable std::vector<std::pair<ObjectID, std::uint32_t>> m_uberHashValues; ///< scratch: each of those objects' id and hash (hashObjectsUber)
	// lane PERF-HD: the Faithful hash's tapes (StateHasher recording): one per section, one per object (kept between frames for their capacity)
	void hashObjectsTaped(StateHasher &x) const;
	void gatherObjectTapes() const;
	mutable std::vector<std::vector<std::uint32_t>> m_hashSectionTapes;
	mutable std::vector<std::vector<std::uint32_t>> m_hashObjectTapes;
	struct HashContributor
	{
		int token;
		StateHashContributor fn;
		std::string name;
		const StateHashRuns *runs = nullptr;
	};
	std::vector<ExtraHooks> m_extraWorldHooks;
	std::vector<HashContributor> m_hashContributors;
	struct EndOfFrameEntry
	{
		int token;
		EndOfFrameHook hook;
	};
	std::vector<EndOfFrameEntry> m_endOfFrameHooks;
	std::unique_ptr<GameState> m_gameState; // lane SAVE-4a (it owns the core blocks' adapters)
	void registerSnapshotBlocks();
	void registerObjectSnapshotBlocks(); // lane SAVE-4b
	std::function<bool(const BehaviorModule &)> m_snapshotOmit; // lane SAVE-4b (tests)
	const std::set<ObjectID> *m_snapshotTable = nullptr;    // lane SAVE-4b: see snapshotObjectTable
	std::vector<SnapshotLink> *m_snapshotLinks = nullptr;   // lane SAVE-4b: see stagingSnapshotLinks
	bool m_creatingSnapshotObjects = false;                 // see creatingSnapshotObjects
	void installSnapshotLinks(std::vector<SnapshotLink> &links); // lane SAVE-4b: validate both sides of every staged link, then install them
	void validateTunnelNetworks(const std::vector<const TunnelTracker *> &networks, bool ofCaves); // lane SAVE-4b (obfme:TunnelTracker): by player, or by cave index
	void xferSharedNetworks(Xfer &x); // version 2 of obfme:TunnelTracker: the caves, the bridges, the mineshafts
	void deleteObjectForLoad(Object *obj); // lane SAVE-4b: the object goes without its death (GameLogic::reset's per-object step)
	void registerSave4dBlocks(GameState &gs); // lane SAVE-4d (GameLogicSnapshot4d.cpp)
public:
	static std::vector<std::string> save4dStopLines(); ///< lane SAVE-4d: S-4250 .. S-4256 (GameLogicSnapshot4d.cpp)
private:
	int m_nextListenerToken = 0;
	AIWorld *m_aiWorld = nullptr;
	ShroudManager *m_shroud = nullptr;
	std::unique_ptr<PartitionManager> m_partition; // lane MODULES-2
	std::unique_ptr<CollisionManager> m_collision;
	std::unique_ptr<EmotionWorld> m_emotions;      // lane MODULES-2
	int m_inertBit = -1, m_projectileBit = -1;     // the KindOf bits RW 0x68E31F tests (template + 0x110 bit 25, + 0x108 bit 25)
	void partitionEnter(Object &obj);
	void partitionLeave(Object &obj);
	void resetRankLevelLimitFromEconomy();
	unsigned long long m_creationsWithoutDispatch = 0;

	UnsignedInt m_frame = 0;
	int m_gameDifficulty = 1;     ///< lane CAMP-1H: RW GameLogic + 0xA4
	bool m_showBehindBuildingMarkers = true; ///< lane OCCLUDE-1: RW GameLogic + 0x99
	bool m_heroExperienceSharing = true; ///< PORT-301: RW GameLogic + 0x9F (the constructor sets it to 1, RW 0x62D299)
	bool m_showDrawableIconUI = true;        ///< LOCAL-94: RW GameLogic + 0x9A
	bool m_particleCapMode = true;           ///< LOCAL-94: RW GameLogic + 0x9B
	int m_rankLevelLimit = kDefaultRankLevelLimit; ///< PORT-43: RW GameLogic + 0x118 (m_rankLevelLimit)
	bool m_rankLevelLimitScripted = false;         ///< PORT-43: set by PLAYER_SET_RANKLEVELLIMIT (RW 0x7BB04E)
	GameRules m_gameRules = MpGameRules::none(); ///< lane RULES-1
	int m_legendaryHeroes = LegendaryHeroes::kOff; ///< lane RULES-1 (OpenBFME)
	std::map<std::string, std::int32_t> m_buildableOverrides; ///< lane BFME2CAMP1: RW GameLogic + 0x10 (template name -> Buildable)
	std::optional<CampaignCarryover::State> m_campaignCarryover; ///< lane BFME2CAMP1 (OpenBFME: retail's campaign manager)
	CheatMode::State m_cheatMode;                  ///< lane CHEAT-1 (OpenBFME)
	SimulationProfile m_simulationProfile = SimulationProfile::Faithful; ///< lane UBER-1 (OpenBFME)
	GameEdition m_edition = GameEdition::RotWK201;                         ///< lane BFME2MODE-0 (OpenBFME)
	bool m_frameAdvance = true;   ///< RW GameLogic + 0x44
	bool m_inUpdate = false;      ///< RW + 0x70
	int m_lastPhase = 0;          ///< RW + 0x17C
	int m_depth = 0;              ///< RW + 0x1B4 (the reentrancy counter)

	Object *m_objectHead = nullptr, *m_objectTail = nullptr;
	size_t m_objectCount = 0;
	unsigned m_containWorldTransitions = 0;
	ObjectID m_nextObjectID = 1;
	unsigned m_sharedProductionID = 0; ///< lane MODS-3: edain-unchained.unique-production-id (saved and hashed only with the feature)
	std::vector<Object *> m_objectsById; ///< index = id; null for a free or destroyed id
	std::array<Object *, kTreeObjectIDCount> m_treeObjects{}; ///< fixed tree stand-in ids (0x5F5E0FC .. 0x5F5E0FF), kept out of m_objectsById

	std::vector<UpdateModule *> m_updates[PHASE_COUNT];
	// lane PERF-WS: the final list's weapon status conditions, computed on the logic job pool before the pass (runModules): one entry per module
	// index of the list at the pass's start (module null: the pass runs update), the module, its weapons and their conditions (6 =
	// WEAPONSLOT_COUNT). Rewritten every frame (the capacity is kept), cleared with the game (reset)
	struct WeaponStatusWork
	{
		UpdateModule *module = nullptr;
		ObjectWeapons *weapons = nullptr;
		std::array<int, 6> cond{};
		bool settled = false; ///< lane UBER-MT (Enhanced): no condition to change: the pass goes past the module
	};
	std::vector<WeaponStatusWork> m_weaponStatusWork;
	unsigned long long m_weaponStatusSerialFrames = 0; ///< lane PERF-WS: frames the pre-pass was discarded (Report::weaponStatusSerialFrames)
	unsigned long long m_weaponStatusPooledFrames = 0; ///< lane PERF-WS: frames the pre-pass filled at least one entry (Report::weaponStatusPooledFrames)
	std::vector<UpdateModule *> m_sleeping;
	UpdateModule *m_current = nullptr;

	std::vector<Object *> m_objectsToDestroy;
	size_t m_destroyedTotal = 0;

	std::vector<PhaseWork> m_phaseWork;
	std::map<const ThingTemplate *, ObjectTemplateInfo> m_templateInfo; ///< looked up only, never iterated
	std::unordered_map<const ThingTemplate *, std::unique_ptr<CrushTemplateInfo>> m_crushInfo; ///< looked up only, never iterated
	// lane HDPERF-1 (performance: a lookup per colliding pair): the infos by template id, each slot with the template it holds (an override shares its
	// base's id: a slot taken by another template sends the lookup to m_crushInfo); filled only where m_crushInfo is (on the logic thread)
	std::vector<std::pair<const ThingTemplate *, const CrushTemplateInfo *>> m_crushById;
	std::vector<std::string> m_errors;
	const TerrainLogic *m_terrain = nullptr;
	std::atomic<int> m_activeBoundary{ 0 }; ///< MAP_SWITCH_BORDER: TheTerrainLogic + 0x3C
	float m_partitionCellSize = 0.0f;       ///< GlobalData + 0xD4 (setActiveBoundary's resource grid)
	AICommandSink m_aiCommands;
	ObjectID m_pendingProducer = INVALID_ID;
	ProductionSettings m_productionSettings;
	const UpgradeTypeTable *m_upgradeTypes = nullptr;
};
