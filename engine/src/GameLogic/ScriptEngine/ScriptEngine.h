// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (GameLogic/ScriptEngine/ScriptEngine.cpp,
// ScriptConditions.cpp, ScriptActions.cpp), as RotWK changes it.
//
// ScriptEngine (lane SCRIPT-1): the LOGIC map script engine. It runs the script lists of every side (the map's own scripts plus the script
// libraries of the side's PlayerAIType and LibraryMaps) once per logic frame, keeps the counters, flags and timers, and executes the
// conditions and actions this port has (ScriptConditions.cpp / ScriptActions.cpp). Its state is logic state: hashed, deterministic, logic RNG
// only where retail draws.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; static disassembly / Ghidra):
//   * update = ScriptEngine vslot 0x28, RW 0x60CC67, the FIRST of GameLogic's phase-1 subsystem row (RW 0x62E6AF: [0xDE3BAC] vslot 0x28): runs when
//     the game is not a War of the Ring battle (RW 0x5DC46C) or the battle's per-player bit is set; the first update runs RW 0x60A3CB (the named
//     object cache); the close-window (+ 0x1A208) and end-game (+ 0x1A204, MSG_CLEAR_GAME_DATA at 0) timers count down; the fades (+ 0x1A238);
//     then, only while the end-game timer is < 0: TheScriptActions and TheScriptConditions vslot 0x28, every countdown counter (a std::map at
//     + 0x191A0, node + 0x18 value, + 0x1C countdown flag) with value >= 0 decrements, then for i < TheSidesList->getNumSides() (RW 0xDE77A0 + 0x3C):
//     current player = ThePlayerList->getNthPlayer(i) (+ 0x1A230), current side name (+ 0x1A20C) = its name, the side's ScriptList (RW 0x602F20:
//     sides + 0x40 + i * 0x60, + 8): its scripts (RW 0x60A377, list + 0x10) then its groups (RW 0x60BCE5, list + 0xC; a group runs when active
//     (+ 0xC) and not a subroutine (+ 0xD): its scripts (+ 8), then its child groups (+ 4), recursively). A script runs when it is not a subroutine
//     (+ 0x2A). Then ThePlayerList->updateTeamStates (RW 0x6A8541), RW 0x862535, the sequential scripts (RW 0x60C441), the update counter.
//   * executeScript RW 0x60A15C: RW 0x603878 (+ 0x4C = 0; inactive (+ 0x40) -> no; the difficulty of the current player (RW 0x6AA61B; the game's
//     + 0x1A5C4 without one): 0 -> easy (+ 0x2B), 1 -> normal (+ 0x2C), 2 / 3 -> hard (+ 0x2D) must be set; then frame >= + 0x3C (the War of the
//     Ring clock otherwise)); a delay (+ 0x20) > 0 sets + 0x3C = 5 * delay + frame (RW 0xD9F608 = 5, LOGICFRAMES_PER_SECOND); then the
//     sequential (+ 0x10, RW 0x609C3A) or the normal path (RW 0x6099DC): conditions true -> the actions (+ 0x34), one-shot (+ 0x29) -> inactive;
//     false -> the false actions (+ 0x38). A script with a condition team (RW 0x4DD1F4) runs once per member object of that team (not ported, S-1183).
//   * evaluateConditions RW 0x60930F: the OR of the OrConditions (+ 0x30); an OrCondition is true when its AND list is NOT EMPTY and every ENABLED
//     condition (+ 0x4C) of it is true (a disabled one is skipped); no OrCondition, or only empty ones: false (ZH treats an empty AND list as true).
//   * evaluateCondition RW 0x6092A9: the template's mode mask (+ 0x00) against the game mode (RW 0x602FDD: 2 War of the Ring, else 1), else false;
//     0 false, 1 COUNTER (RW 0x608B28), 2 FLAG (RW 0x608F49), 3 true, 4 TIMER_EXPIRED (RW 0x60904D), anything else TheScriptConditions vslot 0x38
//     (RW 0x7EB7CD).
//   * executeActions RW 0x60C1C9: per action with a matching mode mask: RW 0x7B48A5 (not ported), then the engine's own actions (SET_FLAG 1,
//     SET_COUNTER 2, NO_OP 5, SET_TIMER 6, ENABLE_SCRIPT 8, DISABLE_SCRIPT 9, CALL_SUBROUTINE 10, INCREMENT / DECREMENT_COUNTER 15 / 16,
//     SET_MILLISECOND_TIMER 20, SET_RANDOM_TIMER 150, SET_RANDOM_MSEC_TIMER 151, STOP_TIMER 152, RESTART_TIMER 153, ADD_TO / SUB_FROM_MSEC_TIMER
//     154 / 155, SET_RANDOM_COUNTER 373, SET_COUNTER_TO_COUNTER 374, SET_FLAG_TO_FLAG 375, SET_COUNTER_IN_SECONDS 415, SET_RANDOM_COUNTER_IN_SECONDS
//     416, SET_COUNTER_TO_CLIENT_RANDOM_VALUE 508; the tree sway, fades and attack priorities 103, 124 .. 127, 132 .. 134 are engine-owned too;
//     the threat counters SET_COUNTER_TO_UNIT_THREAT / SET_COUNTER_TO_TEAM_THREAT 439 / 440 are RW 0x608BCA setCounterToThreat, lane THREATLEVEL-1),
//     everything else TheScriptActions vslot 0x38 (RW 0x7CAFA5, which skips an action whose + 0x41 is 0).
//   * names are side-qualified (RW 0x72C43C): "Side/name" names the side's counter / flag / script, a plain name the current side's. Counters and
//     flags live per (side, name) (RW 0x60817A get-or-create, RW 0x6080F4 find; flags RW 0x6082CF / 0x608249); scripts and groups are found in
//     the named side's list (RW 0x604986, 0x604A5D, 0x6049DD).
//   * COUNTER / COUNTER_COUNTER / COUNTER_SECONDS compare with ops 0 <, 1 <=, 2 ==, 3 >=, 4 >, 5 != (anything else false); FLAG is true when the
//     flag equals the value or the flag's name is a UI interaction of this frame (+ 0x1A364); TIMER_EXPIRED: countdown and value < 1.
//   * seconds -> frames (RW 0x60911C, 0x608E7B, 0x6089A7): ceil((double)(0.005f * seconds * 1000.0f)) under the PC24 x87 state, stored as float,
//     FISTP. The random variants draw GetGameLogicRandomValue((int)lo, (int)hi) (RW 0x6D328E; seconds: GetGameLogicRandomValueReal RW 0x6D332C);
//     SET_COUNTER_TO_CLIENT_RANDOM_VALUE draws the CLIENT generator (RW 0x6D32E4: not logic state, stop S-1184).
//   * ENABLE_SCRIPT / DISABLE_SCRIPT (RW 0x604ADD / 0x604BA1) set the group (+ 0xC) AND the script (+ 0x40) of that name; CALL_SUBROUTINE
//     (RW 0x60BFBD): a group of that name that is a subroutine runs its scripts when active; else a script that is a subroutine runs
//     (executeScript); anything else is reported ("Attempting to call script that is not a subroutine", "Script not defined").
//
// INFERENCE / NOT PORTED (stops S-1180 .. S-1189, docs/STOPS.md): which side runs which library in a skirmish (S-1181), the condition-team
// iteration (S-1183), the sequential scripts (S-1185), the conditions / actions without a port here (counted by name: S-1180), the client
// (camera, UI, audio) actions as client requests (S-1182).

#pragma once

#include "Common/GameCommon.h"
#include "Common/INIDataTypes.h"
#include "Common/PlayerScience.h"
#include "GameLogic/ObjectTypes.h"
#include "GameLogic/ScriptEngine/AttackPriority.h"
#include "GameLogic/ScriptEngine/Scripts.h"

#include <array>
#include <functional>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class GameLogic;
class Object;
class Player;
class StateHasher;
class Team;
class TeamFactory;
class TeamPrototype;
class ThingTemplate;
struct TriggerArea;
struct NamedCamera;

// What the script engine needs from the game beyond GameLogic (the live game implements it; a test may install its own)
class ScriptEngineHost
{
public:
	virtual ~ScriptEngineHost() = default;
	// ZH ScriptActions::doCreateObject: a full object of `tt` on `team` at `pos` (ground height applied) facing `angle`, registered with the
	// pathfinder like every creation site; null when it cannot be made
	virtual Object *createObject(const ThingTemplate &tt, Team &team, const Coord3D &pos, float angle) = 0;
	// lane SCRIPT-3: TheAudio's getAudioLengthMS (RW 0x4541FF) of the event `name`, as a logic-side model: false when the event has no info (TheAudio
	// vslot 0x12C null), else `ms` = the attack, main and decay files' lengths summed (RW 0x454186: a whole ms each, 0 for a file that does not open).
	// Retail picks a multi-file list's file with the audio generator (RW 0x6DB821 / 0x6DA80E); the port's model takes the first so every peer
	// agrees (`picked` true then; stop S-1187). The default host knows no audio
	virtual bool audioLengthMs(const std::string &name, std::int32_t &ms, bool &picked)
	{
		(void)name;
		ms = 0;
		picked = false;
		return false;
	}
	// lane BFME2CAMP1 (the tutorials, stop S-1182): the local client's view, read by the logic the way retail does: CAMERA_SCROLL_DISTANCE reads the
	// distance the player scrolled the camera since its last reset (TheTacticalView vslot 0x23C = RW 0x48731A: W3DView + 0x24F4) and
	// OBJECTIVES_SCREEN_IS_OPEN whether the objectives screen exists (RW 0xDE9EA8). Client state: a replay does not reproduce what they answered (nor
	// does retail's); the port answers false in a multiplayer game. False here: no local client (a headless game)
	virtual bool cameraScrollDistance(float &distance)
	{
		distance = 0.0f;
		return false;
	}
	virtual bool objectivesScreenOpen() { return false; }
};

// lane BFME2CAMP1: what the local client's HUD tells the script host (GameClient/InGameHud registers itself with LiveGame)
class ScriptLocalView
{
public:
	virtual ~ScriptLocalView() = default;
	virtual float cameraScrollDistance() const = 0; ///< the camera's scroll total since its last reset (W3DView + 0x24F4)
	virtual bool objectivesScreenOpen() const = 0; ///< the objectives screen is up (RW 0xDE9EA8 not null)
};

// One client-facing script action (camera, UI, audio, input ...): executed in the logic frame, applied by the client (stop S-1182). Never read
// back by the logic, not hashed.
struct ScriptClientRequest
{
	UnsignedInt frame = 0;
	std::string action;      ///< the template's internal name ("MOVE_CAMERA_TO", "SHOW_MILITARY_CAPTION", ...)
	int playerIndex = -1;    ///< the current side's player (whose script ran it)
	std::vector<ScriptParameter> params;
	bool hasPosition = false; ///< `position` was resolved from a waypoint / named camera parameter
	Coord3D position;
	std::string script;      ///< the script that ran it
	std::uint32_t objectId = 0; ///< lane SCRIPT-2: the object of the first named-unit parameter (resolved when the logic ran the action; 0 none)
	/// lane PORT-439: FOCAL_LENGTH_CAMERA's parameter 0, the focal length in millimetres (the action's first real); the client's view takes it
	float focalMm = 0.0f;
	/// NAMED_FLASH / TEAM_FLASH and their _WHITE forms (RW 0x7BC013, 0x7C09E3): retail writes the objects' Drawable flash count (+ 0x168) and colour
	/// (+ 0x16C) from the logic frame; hasFlash says it would. The count may be 0 or negative: retail stores it as is (a 0 ends a running flash). The
	/// drawables take it as client events (ObjectClientHooks::flashDrawable, lane TINT-1)
	bool hasFlash = false;
	int flashCount = 0;
};

class ScriptEngine
{
public:
	explicit ScriptEngine(GameLogic &logic);
	~ScriptEngine();
	ScriptEngine(const ScriptEngine &) = delete;
	ScriptEngine &operator=(const ScriptEngine &) = delete;

	// ---- loading a game ---------------------------------------------------------------------------------------------------------------------
	// One side of TheSidesList: its name (the player's) and its script list (copied: the map's own list merged with its libraries' lists).
	struct SideScripts
	{
		std::string sideName;
		std::vector<const ScriptList *> lists; ///< the side's own list first, then the libraries' (S-1181); must outlive the engine
		std::vector<std::string> libraries;    ///< the library maps merged in, in load order (reports)
	};
	// Builds the runtime tree. `sides` in TheSidesList order (index i is ThePlayerList's player i). `triggers` and `cameras` are the map's
	// (must outlive the engine). `warOfTheRing`: the game mode for the template masks.
	// `musicLists`: the music script library's lists (AudioSettings MusicScriptLibraryName), which retail appends to the first side without a name
	// (SidesList::addMusicScriptReference RW 0x73173A). The client's MusicScripts runs them; the logic makes the draws they take from the logic generator
	// (firstEvaluationFrames, musicStartDraws), which every peer makes alike.
	void newGame(const std::vector<SideScripts> &sides, const std::vector<TriggerArea> *triggers, const std::vector<NamedCamera> *cameras,
		bool warOfTheRing, const std::vector<const ScriptList *> &musicLists = {});
	void setHost(ScriptEngineHost *host) { m_host = host; }
	// ScriptEngine + 0x1A5C4, the scripts' difficulty (0 easy, 1 normal, 2 hard; the script difficulty filter RW 0x603878, an AIPlayer's difficulty RW 0x8F7FEB).
	// lane CAMP-1H: reset (RW 0x609685) and prepareNewGame (RW 0x77948E -> RW 0x603517(1)) set it to 1 for every game, the campaign's included: the chosen
	// difficulty goes to GameLogic::gameDifficulty (TheGameLogic + 0xA4) instead
	void setGameDifficulty(int d) { m_gameDifficulty = d; }
	int gameDifficulty() const { return m_gameDifficulty; }
	// lane CAMP-1H: ScriptEngine + 0x1A5D5, whether a new object receives the difficulty bonus (Object::initObject RW 0x693D63); reset (RW 0x609685) sets
	// it, OBJECT_ALLOW_BONUSES (RW 0x7BD718) sets every object's flag and this one
	void setObjectsReceiveDifficultyBonus(bool b) { m_objectsReceiveDifficultyBonus = b; }
	bool objectsReceiveDifficultyBonus() const { return m_objectsReceiveDifficultyBonus; }
	// lane SKIRMISH-VALUE: RW 0x603300 (ZH ScriptEngine::notifyOfObjectCreationOrDestruction): + 0x1A25C = TheGameLogic's frame (+ 0x40). Its callers:
	// Object::setEffectivelyDead on either change (RW 0x68D9A5 / 0x68DA4B), Object::initObject and ~Object unless PROJECTILE or INERT (RW 0x693DFA /
	// 0x69A856), AIDeadState::onEnter (RW 0x748AD1), Player::onUnitCreated (RW 0x6AA691), Player::onStructureConstructionComplete (RW 0x6AA735),
	// CastleBehavior's status of the keep and the members (RW 0x79A092) and TEAM_TRANSFER_TO_PLAYER (RW 0x7C9C62). The constructor (RW 0x607F32) and
	// reset (RW 0x609750) zero it; no xfer reads or writes it (not saved, not hashed). SKIRMISH_VALUE_IN_AREA compares it with its condition cache
	void notifyOfObjectCreationOrDestruction();
	UnsignedInt frameObjectCountChanged() const { return m_frameObjectCountChanged; }
	// lane SKIRMISH-VALUE: a condition's cache, Condition + 0x44 (0 unknown, 1 true, -1 false) and + 0x48 (+ 0x1A25C when it was stored). The
	// constructor RW 0x7B3202 zeroes both and Script::xfer (RW 0x7B3063) does not save them: a game, a loaded one too, starts with every cache unknown.
	// INFERENCE: retail's conditions are per script copy (a side's list, a prototype's generic copy RW 0x7B7F2B); this port shares the parsed condition,
	// so the cache is kept per (the running script or generic copy, the condition) and cleared by reset (not saved, not hashed)
	struct ConditionCache
	{
		std::int32_t answer = 0; ///< + 0x44
		UnsignedInt frame = 0;   ///< + 0x48
	};
	ConditionCache &conditionCache(const ScriptCondition &c);
	bool loaded() const { return m_loaded; }
	void reset();
	// lane TARGET-1: the attack priority table (TheScriptEngine + 0x19200, RW 0x605938 getAttackInfo; AttackPriority.h)
	AttackPriorityStore &attackPriorities() { return m_attackPriorities; }

	// ---- the frame ---------------------------------------------------------------------------------------------------------------------------
	// RW 0x60CC67 (see the header). GameLogic calls it first in phase 1's subsystem row.
	void update();

	// ---- the named object cache (ZH ScriptEngine::addObjectToCache; RotWK + 0x1A220 vector of { name, object }) ---------------------------------
	// Object::setName calls it: a name already in the cache gets the new object, a new name is appended. The cache keeps ids: an object that is
	// gone (its id no longer resolves) is the retail entry whose object pointer was cleared
	void objectNamed(Object &obj);
	// RW 0x75A243: lane CASTLE-UNPACK: an object reference of the name (qualified, RW 0x604043 -> 0x72C43C) answers first, with its object or null when
	// that is gone (no further look); else the named cache by name
	Object *getUnitNamed(const std::string &name) const;
	// lane CASTLE-UNPACK: RW 0x608397, the script object references (+ 0x191B8: a map from (the current side + 0x1A20C, the name as given, not
	// qualified) to the object's id + 0x74): the entry is made or re-pointed; the object keeps its name (SET_REF_TO_... and NAMED_BASE_UNPACK)
	void setReference(const std::string &name, const Object &obj);
	// lane MODCOMPAT-AI: RW 0x608504 (SET_UNIT_REFERENCE_TO_REFERENCE): the source reference's object id (its key "Side/name" or the current side,
	// RW 0x72C43C) copied to the reference (the current side, name); nothing when the source is empty or not in the map
	void copyReference(const std::string &name, const std::string &source);
	// RW 0x60A1D5: a named cache entry for `name` (a new name appended, a known one re-pointed) without renaming the object; SET_REF_TO_...
	// writes it after the reference (RW 0x7C3FBB)
	void nameInCache(const std::string &name, const Object &obj);
	// lane BFME2CAMP1: RW 0x759467 (ZH ScriptEngine::transferObjectName): an empty name does nothing; a named `obj` first leaves the cache (its entries
	// point at no object, RW 0x603912); `obj` takes the name and the cache entry of that name points at it (no entry is added: an unnamed map's name
	// stays out of the cache). The former holder's colour reset (RW 0x68B6ED / 0x68B6CB) is the client's
	void transferObjectName(const std::string &name, Object &obj);
	const std::map<std::pair<std::string, std::string>, ObjectID> &references() const { return m_references; }
	// RW 0x608627 (SET_TEAM_REFERENCE, RW 0x7C2B5F): the team references (+ 0x191C4: a map from (the current side + 0x1A20C, the name as given, not
	// qualified) to the team's id + 0x34): the entry is made or re-pointed (RW 0x42C1CC, insert-or-find RW 0x60741E). The team lookup RW 0x759FDA
	// (ScriptConditions::team) asks it by the qualified name; nothing removes an entry before the reset (RW 0x6097B3)
	void setTeamReference(const std::string &name, const Team &team);
	const std::map<std::pair<std::string, std::string>, std::uint32_t> &teamReferences() const { return m_teamReferences; }
	// lane CAMP-1: RW 0x759601: the object has a name (+ 0x88 is not ""), or an object reference names it
	bool isInNamedCache(const Object &obj) const;
	bool didUnitExist(const std::string &name) const;    // RW 0x758F46: an entry whose object is gone

	// ---- counters / flags / timers (side-qualified names, RW 0x72C43C) ------------------------------------------------------------------------
	struct Counter
	{
		std::int32_t value = 0;
		bool countdown = false;   ///< + 4
		bool milliseconds = false; ///< + 5
	};
	const Counter *findCounter(const std::string &qualifiedName) const; // with the current side as the default
	Counter &counter(const std::string &name);                           // get or create (RW 0x60817A)
	bool *findFlag(const std::string &name);
	bool &flag(const std::string &name);                                  // get or create (RW 0x6082CF)
	// lane CAMP-1: every flag / counter by (side, name), for reports and the mission tests' progress logs
	const std::map<std::pair<std::string, std::string>, bool> &allFlags() const { return m_flags; }
	const std::map<std::pair<std::string, std::string>, Counter> &allCounters() const { return m_counters; }
	// the (side, name) key RW 0x72C43C gives a name with the current side as the default
	std::pair<std::string, std::string> qualify(const std::string &name) const;

	// ---- object type lists (ZH ObjectTypes; RotWK: the engine's list of named lists, RW 0x759158 find, RW 0x759D77 add / remove) ----------------
	// OBJECTLIST_ADDOBJECTTYPE / OBJECTLIST_REMOVEOBJECTTYPE: a missing list is made (and appended) first; a type is added once; a list left empty
	// is removed (RW 0x604067)
	void objectListAdd(const std::string &list, const std::string &type, bool add);
	const std::vector<std::string> *findObjectList(const std::string &list) const;
	// Both editions: RW 0x00603B6A (DONOR BFME2 0x00204224 ObjectTypes::getNthInList): returns the Nth type name in the named object list, or "" if out of range.
	std::string objectListGetNth(const std::string &list, int index) const;

	// ---- scripts by name -------------------------------------------------------------------------------------------------------------------
	struct RScript;
	struct RGroup;
	RScript *findScript(const std::string &name);
	RGroup *findGroup(const std::string &name);
	bool scriptActive(const std::string &name) const;

	// ---- the current context (valid inside update) -----------------------------------------------------------------------------------------
	Player *currentPlayer() const { return m_currentPlayer; }
	const std::string &currentSideName() const { return m_currentSide; }
	std::string currentScriptName() const;
	GameLogic &logic() const { return m_logic; }
	ScriptEngineHost *host() const { return m_host; }
	bool warOfTheRing() const { return m_warOfTheRing; }
	bool hasMusicScripts() const { return m_musicSide >= 0 && !m_musicLists.empty(); }
	const TriggerArea *findTrigger(const std::string &name) const;
	// the map's trigger list (null before newGame): Object::updateTriggerAreaFlags walks it in order (RW 0x69264D, the list at RW 0xDA21FC)
	const std::vector<TriggerArea> *triggerAreas() const { return m_triggers; }
	int triggerIndex(const TriggerArea *t) const;
	// lane HUD-5: PolygonTrigger::addPolygonTrigger at run time (AIGateUpdate::loadTrigger RW 0x8B4BB7 adds "AIGateUpdateTrigger_%d"): the trigger joins the global
	// list after the map's ones, with its callback (the polygon's + 0x54 / + 0x58 pair, called with entered 1 / 0 by RW 0x6E4B21 / 0x6E4B3E from the object's
	// trigger update RW 0x69264D). The index of a run-time trigger in the combined list is the map's count + its own index.
	typedef std::function<void(Object &obj, bool entered)> TriggerCallback;
	int addPolygonTrigger(const TriggerArea &area, TriggerCallback callback);
	// lane CASTLEAREA-1: PolygonTrigger::removePolygonTrigger RW 0x6E4ABE (the castle's RW 0x79A37D): the trigger leaves the list, then RW 0x6263AF clears every
	// object's entries of it (Object::removeTriggerEntries: no exit callback runs). The port keeps the slot, empty, so the later indices stay. An index outside the
	// run-time list (one the engine's reset already dropped) is ignored. Retail's vslot 0x180 call on RW 0xDE42FC after the walk was not read
	void removePolygonTrigger(int index);
	// lane CASTLEAREA-1: the run-time triggers in a snapshot load (OpenBFME native, S-4190). retail rebuilds them from its modules' xfers (CastleBehavior RW
	// 0x79B9D6 -> RW 0x79B881); the port's objects block clears the list once the old objects are gone (beginRuntimeTriggerLoad), each owner's xfer puts its
	// triggers back at their saved indices (addPolygonTriggerAt; a slot given twice or a map trigger's index is an error), every slot no owner gave is an
	// empty (removed) one, and endRuntimeTriggerLoad closes the load. In between no callback runs (the objects' saved entries and the owners' saved sets are the
	// state) and addPolygonTrigger is an error
	void beginRuntimeTriggerLoad();
	void addPolygonTriggerAt(int index, const TriggerArea &area, TriggerCallback callback);
	void endRuntimeTriggerLoad();
	size_t triggerAreaCount() const;
	const TriggerArea &triggerAreaAt(size_t i) const;
	void triggerCallback(size_t i, Object &obj, bool entered) const;
	const NamedCamera *findNamedCamera(const std::string &name) const;

	// ---- the acquired sciences (lane AUDIO-4, QA-1 U20) -------------------------------------------------------------------------------------------
	// RW 0x759646 (this, the player index, the science, consume = 1 from PLAYER_ACQUIRED_SCIENCE RW 0x7E4FE0): the player's queue (ScriptEngine +
	// 0x1A3A8 + 0xC * index, filled by RW 0x759A4E, see PlayerScience::ScriptNotice) holds the science: true, the entry erased. Index outside 0 .. 19: false
	bool didPlayerAcquireScience(const Player &p, ScienceType st, bool consume);

	// ---- seconds -> frames (RW 0x60911C) -----------------------------------------------------------------------------------------------------
	static std::int32_t secondsToFrames(float seconds);

	// ---- output and reports ----------------------------------------------------------------------------------------------------------------
	// the client requests of the frames since the last take (in execution order)
	std::vector<ScriptClientRequest> takeClientRequests();
	const std::vector<ScriptClientRequest> &pendingClientRequests() const { return m_clientRequests; }
	void addClientRequest(ScriptClientRequest r);
	// VICTORY / DEFEAT / QUICKVICTORY executed for a side (the client shows them for its local player)
	struct EndRequest
	{
		UnsignedInt frame = 0;
		int playerIndex = -1;
		bool victory = false;
		std::string action;
	};
	const std::vector<EndRequest> &endRequests() const { return m_endRequests; }
	void addEndRequest(bool victory, const std::string &action);

	struct Stats
	{
		unsigned long long updates = 0, scriptsEvaluated = 0, scriptsFired = 0, falseFired = 0, actionsRun = 0, conditionsEvaluated = 0;
		std::map<std::string, unsigned long long> unportedConditions; ///< by name: evaluated false here (S-1180)
		std::map<std::string, unsigned long long> unportedActions;    ///< by name: did nothing here (S-1180)
		std::map<std::string, unsigned long long> clientRequests;     ///< by name (S-1182)
		std::map<std::string, unsigned long long> notes;              ///< retail's own reports ("Script not defined" ...) and the port's stops met
		size_t sides = 0, scripts = 0, groups = 0;
		// lane CAMP-1H: the team scripts run (runScript, by the team field that asked: "OnCreate", "EnemySighted", ...) and the generic hooks that fired
		std::map<std::string, unsigned long long> teamScripts;
		unsigned long long genericScriptsFired = 0;
		unsigned long long teamCreateActionsRun = 0; ///< lane TEAMEVENTS-1: production-condition action runs of a new team (RW 0x7A6E8E)
	};
	const Stats &stats() const { return m_stats; }
	Stats &mutableStats() { return m_stats; }
	void noteUnportedCondition(const std::string &name) { ++m_stats.unportedConditions[name]; }
	void noteUnportedAction(const std::string &name) { ++m_stats.unportedActions[name]; }
	// lane VISUAL-2: the breeze the trees sway in (RW ScriptEngine + 0x1A5A8; BFME2 + 0x1A4A8, decomp ScriptEngineReset.cpp / ScriptEngine_setSway.cpp).
	// Client state only: read by the tree draw (GameClient/TreeSway.h), never hashed (retail's logic CRC does not read it either: INFERENCE, S-4972)
	struct BreezeInfo
	{
		float direction = 0.0f;              ///< + 0x00
		float directionX = 0.0f;             ///< + 0x04 sin(direction)
		float directionY = 0.0f;             ///< + 0x08 cos(direction)
		float intensity = 0.0f;              ///< + 0x0C
		float lean = 0.0f;                   ///< + 0x10
		float randomness = 0.0f;             ///< + 0x14
		std::int16_t breezePeriod = 0;       ///< + 0x18 logic frames per sway
		std::int16_t breezeVersion = 0;      ///< + 0x1A bumped by every SET_TREE_SWAY
	};
	const BreezeInfo &getBreezeInfo() const { return m_breeze; }
	// RW 0x6031A9 (BFME2 0x60385F ScriptEngine::setSway): direction, intensity, lean, period (at least 1), randomness; the version goes up first
	void setSway(float direction, float intensity, float lean, int breezePeriod, float randomness);
	// RW 0x609685 (BFME2 0x609ABE ScriptEngine::reset) the breeze part: PI/3 (0xBF9F20), 0.035 PI/4 (0xBF9F1C), 0.02 PI/4 (0xBF9F18), 10 *
	// LOGICFRAMES_PER_SECOND (0xD9F608 * 10), 0.2 (0xBDAD78), version 0
	void resetBreeze();
	void note(const std::string &text) { ++m_stats.notes[text]; }
	std::vector<std::string> report() const;
	static std::vector<std::string> stopLines();

	void crc(StateHasher &hasher) const;
	// lane SAVE-4d: the block obfme:ScriptEngine (ScriptEngineXfer.cpp, S-4256): a load goes into a game of the same START (the script tree is the map's and
	// its libraries'); a mismatch is an XferException naming it
	void xfer(class Xfer &x);
	// lane SAVE-4d: the block's post-process, after every block loaded (the teams' included): each staged sequential record's team exists, or an
	// XferException naming it and the engine unchanged; then the engine takes the state xfer staged
	void finishLoad();

	// the runtime tree (public for the tests and reports)
	struct RScript
	{
		const Script *def = nullptr;
		std::string sideName;
		bool active = false;                 ///< + 0x40
		UnsignedInt frameToEvaluateAt = 0;   ///< + 0x3C
	};
	struct RGroup
	{
		std::string name;
		bool active = false;     ///< + 0xC
		bool subroutine = false; ///< + 0xD
		std::vector<std::unique_ptr<RScript>> scripts;
		std::vector<std::unique_ptr<RGroup>> groups;
	};
	// lane SCRIPT-2: a sequential script of a team or a unit (RW record 0x2C bytes, ctor RW 0x604121): + 4 the team, + 8 the object id, + 0xC the side
	// whose names its actions use, + 0x10 the script's name, + 0x14 the script, + 0x18 the action index (-1 before the first), + 0x1C the loops left
	// (-1 forever), + 0x20 frames to wait (-1), + 0x24 the action asked to be run again, + 0x28 the next record of the same team / unit
	struct SequentialScript
	{
		std::uint32_t team = 0; ///< TeamID, 0 none
		ObjectID object = INVALID_ID;
		std::string side;
		std::string scriptName;
		const Script *script = nullptr;
		std::int32_t index = -1;
		std::int32_t loopCount = 0;
		std::int32_t framesToWait = -1;
		bool again = false;
	};
	// the engine's list (+ 0x10 .. + 0x14): one chain per team / unit, in the order they were first given a script
	const std::vector<std::vector<SequentialScript>> &sequentialScripts() const { return m_sequential; }
	// RW 0x606FDA: appended to the chain of the same unit (object id) or team, else a new chain; the copy starts at index -1
	void appendSequentialScript(const SequentialScript &r);
	// RW 0x604C9F / 0x604CD9 (UNIT_ / TEAM_STOP_SEQUENTIAL_SCRIPT)
	void removeSequentialScriptsOf(ObjectID object, std::uint32_t team);
	// lane SCRIPT-4: RW 0x603939 (an object) / RW 0x60396C (a team) ScriptEngine::setSequentialTimer (BFME2 decomp 0x203FCF / 0x204002, tier A): the first
	// slot whose head record is that object's (+ 8 == the object id) or that team's (+ 4) gets its frames to wait (+ 0x20); the later records of a chain
	// are not looked at; nothing when there is none
	void setSequentialTimer(ObjectID object, std::uint32_t team, std::int32_t frames);

	// lane BACKLOG4 (S-529): the special powers triggered, RW ScriptEngine + 0x1A368: per player (20) a list of { CRC_String(the template's name) (RW
	// 0x7ED86B), the caster's object id }. SpecialPowerModule::aboutToDoSpecialPower (RW 0x89713F) appends (RW 0x759986, the list's end); the conditions
	// PLAYER_TRIGGERED_SPECIAL_POWER / _FROM_NAMED (RW 0x7E4E08) ask RW 0x758CBF, which removes the entry it finds. Nothing else removes entries (the reset
	// and the destructor, RW 0x607FB3 / 0x609FCF): a game whose scripts never ask keeps every entry, as retail does. DONOR: the BFME2 decomp's
	// ScriptEngineRva00357E7B.cpp / ScriptEngineRva003571B8.cpp (the same code at + 0x1A268; the map pairs the four sibling lists ambiguously, so the
	// offsets were read from the RotWK code)
	struct TriggeredSpecialPower
	{
		std::uint32_t nameCrc = 0;
		ObjectID source = INVALID_ID;
	};
	static constexpr int kSpecialPowerListPlayers = 20; // RW 0x758CCB: cmp eax, 0x14
	static std::uint32_t specialPowerNameCrc(const std::string &name);
	// RW 0x759986. Retail does not test the index; one outside the 20 lists is refused here and noted (S-529)
	void notifyOfTriggeredSpecialPower(int playerIndex, const std::string &name, ObjectID source);
	// RW 0x758CBF: the first entry of the player's list with the name's CRC and, when `source` is not 0, that source; removed when `remove`
	bool isSpecialPowerTriggered(int playerIndex, const std::string &name, bool remove, ObjectID source);
	const std::vector<TriggeredSpecialPower> &triggeredSpecialPowers(int playerIndex) const { return m_triggeredSpecialPowers[(size_t)playerIndex]; }
	// NAMED_SET_TOPPLE_DIRECTION's points, RW ScriptEngine + 0x1A598: a list of { CRC_String(a unit name) (RW 0x7ED86B), a point }. Only the constructor
	// and the destructor touch the list besides these three (RW 0x608031, 0x6099C2, 0x609F5E): retail neither resets, saves nor checksums it, so it lasts
	// as long as the script engine, across games. The port keeps the lifetime (reset leaves it), but saves and hashes it (OpenBFME's own, review of
	// PR #553: obfme:ScriptEngine version 10 and ScriptEngine::crc, once it has an entry): a loaded game takes the snapshot's list, so a game resumed in a
	// fresh process falls the same way as the uninterrupted one (SAVES.md section 6); retail's loaded game kept whatever its session held
	struct ToppleDirection
	{
		std::uint32_t nameCrc = 0;
		Coord3D point{ 0.0f, 0.0f, 0.0f };
	};
	// RW 0x759C9C: an empty name does nothing; a name already in the list gets the new point (a null point keeps it); else an entry is appended
	void setToppleDirection(const std::string &unitName, const Coord3D *point);
	// RW 0x758E47: for a named object with an entry, `dir` becomes the entry's point minus the object's position (single subtracts), normalized
	// (Coord3D::normalize RW 0x403175); otherwise it is left alone
	void adjustToppleDirection(const Object &obj, Coord3D &dir) const;
	// RW 0x75972A: the same through a Coord3D whose z retail leaves uninitialized (only read when an entry replaces all three components); x and y
	// come back, not normalized again in 2D
	void adjustToppleDirection(const Object &obj, float &x, float &y) const;
	const std::vector<ToppleDirection> &toppleDirections() const { return m_toppleDirections; }
	// lane MODCOMPAT-AI: the upgrades completed, RW ScriptEngine + 0x1A458, the sibling list of the same shape (per player (20) { CRC_String(the upgrade's
	// name), the producer's object id }). ProductionUpdate::update (RW 0x8A1B9F) appends when an upgrade entry completes (RW 0x8A2065 .. 0x8A207B ->
	// RW 0x759A1C: the producer's controlling player's index (+ 0x54), UpgradeTemplate + 8, the producer's id); PLAYER_BUILT_UPGRADE[_FROM_NAMED]
	// (RW 0x7E4F6A) asks RW 0x758DE5, which removes the entry it finds (the same walk as RW 0x758CBF). Nothing else removes entries
	void notifyOfCompletedUpgrade(int playerIndex, const std::string &name, ObjectID source);
	// RW 0x758DE5: the first entry of the player's list with the name's CRC and, when `source` is not 0, that source; removed when `remove`
	bool isUpgradeCompleted(int playerIndex, const std::string &name, bool remove, ObjectID source);
	const std::vector<TriggeredSpecialPower> &completedUpgrades(int playerIndex) const { return m_completedUpgrades[(size_t)playerIndex]; }
	// BFME2 1.06 0x00486B01: the death callback's completed special power entries, kept for the next script evaluation and snapshot.
	void notifyOfCompletedSpecialPower(int playerIndex, const std::string &name, ObjectID source);
	bool isSpecialPowerCompleted(int playerIndex, const std::string &name, bool remove, ObjectID source);
	const std::vector<TriggeredSpecialPower> &completedSpecialPowers(int playerIndex) const { return m_completedSpecialPowers[(size_t)playerIndex]; }
	// LOCAL-94: PLAYER_LOST_OBJECT_TYPE per-player object counts (RW + 0x1A264) & skirmish enemy
	int getObjectCount(int playerIndex, const std::string &typeName) const;          // RW 0x605DB0 (DONOR BFME2 0x00206255)
	void setObjectCount(int playerIndex, const std::string &typeName, int newCount); // RW 0x607822 (DONOR BFME2 0x00207DF4)
	// LOCAL-94: deterministic logic-side last-played EVA event positions for Condition 187 (avoids reading client-side AudioApi::currentEva)
	void recordEvaEventLocation(const std::string &eventName, const Coord3D &pos);
	bool lastEvaEventLocation(const std::string &eventName, Coord3D *outPos) const;
	Player *getSkirmishEnemyPlayer();                                                // RW 0x758AB1 (DONOR BFME2 0x00357900)

	// lane SCRIPT-3: HAS_FINISHED_AUDIO's list (RW ScriptEngine + 0x1A35C, a list of { name key, end frame }, appended at the end, RW 0x759903)
	struct AudioTimer
	{
		std::string name;
		UnsignedInt endFrame = 0;
	};
	const std::vector<AudioTimer> &audioTimers() const { return m_audioTimers; }
	// RW 0x759B84(name, consume): the first query starts the timer (the event's length in logic frames from now); true once the frame reached it,
	// and the entry removed when `consume`. An event without info is finished at once (no entry)
	bool hasFinishedAudio(const std::string &name, bool consume);
	// lane SCRIPT-3: RW + 0x1A218, the team "<This Team>" names (RW 0x759FDA) while a sequential script's action runs (RW 0x60C674); 0 none
	std::uint32_t conditionTeam() const { return m_conditionTeam; }
	// lane CAMP-1H: RW + 0x1A210, the team of a team script ("<This Team>" asks it first, RW 0x759FDA): set by runScript (RW 0x60BD42) around the script,
	// by the generic scripts around their conditions (RW 0x60930F) and actions (RW 0x60D053); a script's own conditions see none (RW 0x60930F with no team)
	Team *thisTeam() const { return m_thisTeam; }
	// lane CAMP-1H r2: runs inside a scope with + 0x1A210 = team (restored after); runScript and the generic scripts do the same inline (tests use it)
	struct ThisTeamScope
	{
		ScriptEngine &engine;
		Team *saved;
		ThisTeamScope(ScriptEngine &e, Team *t) : engine(e), saved(e.m_thisTeam) { e.m_thisTeam = t; }
		~ThisTeamScope() { engine.m_thisTeam = saved; }
		ThisTeamScope(const ThisTeamScope &) = delete;
		ThisTeamScope &operator=(const ThisTeamScope &) = delete;
	};
	// lane CAMP-1H: RW 0x60BD42 ScriptEngine::runScript(side, name, team): "" / "<none>" nothing; `side` current (+ 0x1A20C); the team context (+ 0x1A210 = team, + 0x1A218 = 0, the current
	// player (+ 0x1A230) = the team's controlling player, RW 0x79FD6F) around the call of a subroutine group (its scripts, RW 0x60A377) or subroutine script
	// (RW 0x60A15C) of that name, the names' side current (RW 0x604243); all restored after. "***Script not defined: ***" / "***Attempting to call script
	// that is not a subroutine***" are noted
	void runScript(const std::string &side, const std::string &name, Team *team);
	// lane CAMP-1H: ThePlayerList->updateTeamStates (RW 0x6A8541, after the side scripts of ScriptEngine::update): the 20 player slots in index order, each
	// player's team prototypes (Player + 0x34C) and their instances from the list head (the newest), Team::updateState (RW 0x7A208C)
	void updateTeamStates();
	void updateTeamState(Team &t);
	// lane CAMP-1H: Player::update's team pass (RW 0x6AF269 -> RW 0x7A267D Team::updateGenericScripts) for one player
	void updateGenericScripts(Player &p);
	void updateGenericScripts(Team &t);
	// lane TEAMEVENTS-1: TeamFactory's create-actions hook (RW 0x7A6E8E, prototype + 0x240 set): RW 0x758ECB makes the prototype owner's side current
	// (RW 0x604243) around RW 0x604A5D, which finds the production-condition script (+ 0x23C) by its side-qualified name and answers that side; then
	// RW 0x60D053 runs the script's TRUE actions (Script + 0x34, RW 0x60C1C9) with that side current, no team (+ 0x1A210 = 0) and so no current player
	// (+ 0x1A230 = 0), whatever the script's active flag, difficulty or conditions; all restored after. False (nothing run) while no scripts are loaded
	bool runTeamCreateActions(TeamPrototype &proto);

	struct RSide
	{
		std::string name;
		RGroup root; ///< the list: root.scripts (+ 0x10) and root.groups (+ 0xC); root.active / subroutine unused
	};
	const std::vector<RSide> &sides() const { return m_sides; }

	// RW 0x6092A9 (the mode mask, then the engine's own or TheScriptConditions' case) and one action of RW 0x60C1C9 (the sequential runner, the coverage
	// test): public for the tests
	bool evaluateCondition(const ScriptCondition &c);
	void executeAction(const ScriptActionRec &a);

private:
	BreezeInfo m_breeze; ///< lane VISUAL-2
	void buildGroup(const std::vector<ScriptItem> &items, const std::string &side, RGroup &out);
	void executeScripts(std::vector<std::unique_ptr<RScript>> &scripts);
	void executeGroups(std::vector<std::unique_ptr<RGroup>> &groups);
	void executeScript(RScript &s);
	bool shouldEvaluate(RScript &s) const;
	bool evaluateConditions(const Script &s);
	bool evaluateConditions(const Script &s, Team *team); // lane CAMP-1H: RW 0x60930F with a team (+ 0x1A210, the team's player current)
	bool evaluateConditionsNoContext(const Script &s);    // the OR of ANDs itself
	bool teamReady(const Team &t) const;                  // lane CAMP-1H: RW 0x7A09E4
	void handTeamToDefault(Team &t);                      // lane CAMP-1H: RW 0x7A12F4
	void noteOtherEdition(const struct ScriptTemplate *t);
	void executeActions(const std::vector<ScriptActionRec> &actions, RScript &s);
	void updateSequentialScripts(); // RW 0x60C441
	bool startSequentialScript(RScript &s); // RW 0x609C3A's record
	bool executeEngineAction(const ScriptActionRec &a);
	RSide *findSide(const std::string &name);
	RScript *findScriptIn(RGroup &g, const std::string &name);
	RGroup *findGroupIn(RGroup &g, const std::string &name);
	int gameMode() const { return m_warOfTheRing ? 2 : 1; }

	// the engine's counter / flag / timer conditions and actions (RW 0x608B28 ...)
	bool evaluateCounter(const ScriptCondition &c);
	bool evaluateFlag(const ScriptCondition &c);
	bool evaluateTimer(const ScriptCondition &c);
	void setTimer(const ScriptActionRec &a, bool milliseconds, bool random);
	void setCounter(const ScriptActionRec &a, int randomMode, bool fromCounter, bool seconds);
	void adjustMsecTimer(const ScriptActionRec &a, bool milliseconds, bool add);
	void setCounterToThreat(const ScriptActionRec &a, bool team); // lane THREATLEVEL-1: RW 0x608BCA (actions 439 / 440)
	void enableScript(const ScriptActionRec &a, bool enable);
	void callSubroutine(const ScriptActionRec &a);

	GameLogic &m_logic;
	AttackPriorityStore m_attackPriorities{ m_logic };
	ScriptEngineHost *m_host = nullptr;
	bool m_loaded = false;
	TeamFactory *m_createActionsTeams = nullptr; ///< lane TEAMEVENTS-1: the factory whose create-actions hook is this engine's (cleared by the destructor)
	// RW 0x607630 (newMap) -> 0x605E03: every script of a side with DelayEvaluationSeconds > 0 is first evaluated on a random frame
	void firstEvaluationFrames(const std::vector<const ScriptList *> &lists, RGroup *root, std::set<std::string> &named);
	void musicStartDraws();
	int m_musicSide = -1;                         ///< the side the music library belongs to (its first without a name), -1 none
	std::vector<const ScriptList *> m_musicLists; ///< the music library's lists: its logic draws only (the client runs the scripts)
	bool m_firstUpdate = true;
	bool m_warOfTheRing = false;
	int m_gameDifficulty = 1;
	bool m_objectsReceiveDifficultyBonus = true; ///< lane CAMP-1H: + 0x1A5D5 (hashed)
	UnsignedInt m_frameObjectCountChanged = 0;   ///< lane SKIRMISH-VALUE: + 0x1A25C (not saved, not hashed)
	const void *m_genericCopy = nullptr;         ///< lane SKIRMISH-VALUE: the generic copy whose conditions run (the cache key; not state)
	std::map<std::pair<const void *, const ScriptCondition *>, ConditionCache> m_conditionCaches; ///< lane SKIRMISH-VALUE (not saved, not hashed)
	std::vector<RSide> m_sides;
	std::map<std::pair<std::string, std::string>, Counter> m_counters;
	std::map<std::pair<std::string, std::string>, bool> m_flags;
	std::vector<std::pair<std::string, ObjectID>> m_namedObjects; ///< insertion order
	struct NamedMapReveal
	{
		std::uint32_t nameCrc = 0;
		std::string target, player;
		float radius = 0;
		bool trigger = false;
	};
	std::vector<NamedMapReveal> m_namedMapReveals; // BFME2 ScriptEngineNamedMapReveal.cpp: insertion order, first CRC match
	void executeMapReveal(const ScriptActionRec &action);
	std::map<std::pair<std::string, std::string>, ObjectID> m_references; ///< lane CASTLE-UNPACK: RW + 0x191B8 (hashed once one exists)
	std::map<std::pair<std::string, std::string>, std::uint32_t> m_teamReferences; ///< RW + 0x191C4: (side, name) -> team id (hashed once one exists)
	std::vector<std::pair<std::string, std::vector<std::string>>> m_objectLists; ///< creation order
	const std::vector<TriggerArea> *m_triggers = nullptr;
	struct RuntimeTrigger
	{
		std::shared_ptr<TriggerArea> area; ///< shared: the type is incomplete here (the deleter is made in ScriptEngine.cpp)
		TriggerCallback callback;
	};
	std::vector<RuntimeTrigger> m_runtimeTriggers; ///< lane HUD-5 (see addPolygonTrigger); a removed slot has an empty area and no callback
	bool m_runtimeTriggerLoad = false;              ///< lane CASTLEAREA-1 (see beginRuntimeTriggerLoad)
	const std::vector<NamedCamera> *m_cameras = nullptr;
	Player *m_currentPlayer = nullptr;
	std::string m_currentSide;
	const RScript *m_currentScript = nullptr;
	int m_callDepth = 0;
	std::vector<ScriptClientRequest> m_clientRequests;
	std::vector<EndRequest> m_endRequests;
	bool m_updatingSequential = false; ///< updateSequentialScripts is running: removals empty slots instead of erasing them (not state)
	std::vector<std::vector<SequentialScript>> m_sequential; ///< lane SCRIPT-2: RW + 0x10 (a chain per slot; an empty chain is retail's null slot)
	std::array<AcquiredScienceQueue, 20> m_acquiredSciences; ///< lane AUDIO-4: + 0x1A3A8, one per player index (RW 0x759646 bound 0x14)
	std::vector<AudioTimer> m_audioTimers;                  ///< lane SCRIPT-3: RW + 0x1A35C
	std::array<std::vector<TriggeredSpecialPower>, kSpecialPowerListPlayers> m_triggeredSpecialPowers; ///< lane BACKLOG4: RW + 0x1A368
	std::array<std::vector<TriggeredSpecialPower>, kSpecialPowerListPlayers> m_completedUpgrades;      ///< lane MODCOMPAT-AI: RW + 0x1A458
	std::array<std::vector<TriggeredSpecialPower>, kSpecialPowerListPlayers> m_completedSpecialPowers; ///< SpecialPowerCompletionDie records (BFME2 1.06 0x00486B01)
	std::vector<ToppleDirection> m_toppleDirections;                                                   ///< RW + 0x1A598 (not reset; saved v10 and hashed)
	std::array<std::map<std::uint32_t, std::int32_t>, kSpecialPowerListPlayers> m_objectCounts;        ///< LOCAL-94: RW + 0x1A264
	std::map<std::uint32_t, Coord3D> m_lastEvaEventPositions;                                          ///< LOCAL-94: logic-side EVA event positions (hashed & saved)
	std::uint32_t m_conditionTeam = 0; ///< lane SCRIPT-3: RW + 0x1A218 while a sequential action runs (the record's team): "<This Team>" (not state)
	Team *m_thisTeam = nullptr;        ///< lane CAMP-1H: RW + 0x1A210 while a team script runs (not state: set and restored inside one call)
	// lane CAMP-1H: the generic scripts of a prototype (RW 0x7A1759: looked up once by name in the prototype owner's side and DUPLICATED, RW 0x7B7F2B: the copy
	// keeps its own active flag + 0x40); keyed by the prototype id, [i] null when the hook names no script
	struct GenericCopy
	{
		const Script *def = nullptr;
		std::string side;
		bool active = false;
	};
	std::map<int, std::vector<GenericCopy>> m_genericScripts;
	Stats m_stats;
	std::function<void()> m_pendingLoad;       ///< lane SAVE-4d: the state a load staged until finishLoad (not state: empty between loads)
	std::vector<std::uint32_t> m_pendingTeams; ///< lane SAVE-4d: the staged sequential records' teams, checked by finishLoad
	friend class ScriptConditions;
	friend class ScriptActions;
};
