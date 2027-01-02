// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// AIGroup (lane MOVE-1): a player's selected objects as an order target (ZH AIGroup.h / AIGroup.cpp; RW creates one per message from the player's selection,
// RW 0x779A9E). The group move is ZH's AIGroup::groupMoveToPosition (AIGroup.cpp:1552-1760) in its plain, non-formation form: every unit keeps its offset from the
// nearest unit and the destinations are adjusted by the pathfinder.
//
// TARGET FACTS (RotWK game.dat, caveat S-001): MSG_DO_MOVETO (RW 0x77BAAA) takes the group, releases its temporary weapon locks (RW 0x76FB64(group, 1)) and then
// either hands the group to the BFME group manager (RW 0x75748C, when GameData byte +0x11CA is set) or to the generic group command (RW 0x774897, the ZH
// AIGroup path); MSG_DO_STOP (RW 0x77ABF7) is the group manager's stop (RW 0x756E5C(mgr, 3, group)), the weapon-lock release and groupIdle (RW 0x771F49(group, 0)).
//
// WHAT IS INFERENCE / NOT PORTED (stop S-223): the BFME group manager and its formation layout (RW 0x94FCBA: FormationWidth x FormationDepth slots bucketed by
// locomotor FormationPriority, AIData FormationColumns / FormationSquadSpacing / FormationRowDepth / FormationColumnWidth, the swap optimisation) and the ZH
// column / tighten moves (friend_computeGroundPath, groupTightenToPosition) are not ported: the group moves with ZH's individual destinations; the weapon locks do
// not exist yet. The order of units with equal distance to the goal is the order of the group (ZH's sort is unspecified).
//
// Determinism: members are kept in message order; the sort is a stable sort on (distance squared, id); floats are float32 through SimMath.

#pragma once

#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/ObjectTypes.h"

#include "Common/GameEdition.h"
#include "Common/INIDataTypes.h"

#include <memory>
#include <vector>

class AIWorld;
class GameLogic;
class Object;

class AIGroup
{
public:
	// the members that still exist and have an AI; others are left out
	AIGroup(GameLogic &logic, const std::vector<ObjectID> &ids);

	size_t size() const { return m_members.size(); }
	const std::vector<Object *> &members() const { return m_members; }
	// RW 0x76EDA7 (AIGroup::getCenter) over any member list: also the team copy of RW 0x755B77 (AIWaypointPath.cpp)
	static bool centerOf(const std::vector<Object *> &members, Coord3D &center);

	AIGroup(const AIGroup &) = delete;
	AIGroup &operator=(const AIGroup &) = delete;
	~AIGroup();
	// ZH AIGroup::groupMoveToPosition. `addWaypoint` appends the destination to the path the units follow. `finalAngle` (when `haveFinalAngle`) is the facing every unit
	// takes on arrival (the BFME formation move's drag direction, S-223). lane BACKLOG-8 r2: RW 0x774897's head first offers a player's group of more than one
	// unit to the formation march (gatherAndMoveInFormation); `attackMove` (the port's plain group attack-move) never marches (a formation attack-move is
	// AIGroup::groupAttackMoveToPosition's, lane PORT-13)
	void groupMoveToPosition(const Coord3D &pos, bool addWaypoint, CommandSourceType source, bool haveFinalAngle = false, float finalAngle = 0.0f,
		bool attackMove = false);
	struct FormationSlotGoal
	{
		ObjectID object = INVALID_ID;
		Coord3D position{};
		bool exact = false; ///< Enhanced, a battalion of a battle line: it goes to this very place where the ground allows it
	};
	// MSG_DO_MOVETO_FORMATION (RW 0x77BB58 / BFME2 0x778CD8 -> MoveToFormationGroupOrder RW 0x94E585 / BFME2 0x947CB6):
	// releases temporary weapon locks (RW 0x77BBB7 -> 0x76FB64(1) / BFME2 0x778D37 -> 0x76D3F2(1)), clears every accepted
	// member's stale goal reservation up front so units shifting or rotating in place do not collide with teammates' old
	// goals, then moves each accepted unit to its optimized formation slot with final facing (and attack-move when requested).
	void groupMoveToFormationSlots(const std::vector<FormationSlotGoal> &slots, CommandSourceType source, float finalAngle, bool attackMove);
	// Edition rule (AGENTS.md): MSG_DO_MOVETO_FORMATION jumps to AIGroup::cohereMoveSpeed(false) in RotWK 2.01
	// (RW 0x77BBED -> 0x77AAEB -> 0x77005F(0)), while BFME2 1.06 skips speed matching and jumps to the group cleanup
	// epilogue (BFME2 0x778D6D -> 0x77A142).
	static constexpr bool formationMoveCoheresSpeed(GameEdition edition) { return edition != GameEdition::BFME2_106; }
	// lane PORT-13: RW 0x774E2F (AIGroup::groupAttackMoveToPosition): with more than one member, AIData AttackMoveUsesFormations (+ 0xBA), a player's order and
	// AIData UseFormations (+ 0xBD), the group is offered to gatherAndMoveInFormation(pos, CMD_FROM_PLAYER, /*mode=*/1, /*ground=*/true) (no tighten rectangle
	// check); else, and when that refuses, every unit that can attack takes the attack-move to the point itself with `maxShots`, any other a plain move
	void groupAttackMoveToPosition(const Coord3D &pos, int maxShots, CommandSourceType source);
	// ---- lane BACKLOG-8 r2: the formation march (AIGroupMarch.cpp) ----
	// RW 0x7747DE (privateGatherAndMoveInFormationToPosition): true when the group took the order (it marched, or every member was invalid)
	bool gatherAndMoveInFormation(const Coord3D &pos, CommandSourceType source, int mode, bool ground);
	// RW 0x76F115
	bool computeGroundPath(const Coord3D &pos);
	// RW 0x77348C (keepFormation: the NO_FORMATION units keep their slot at the end)
	void moveFormationToPos(const Coord3D &pos, CommandSourceType source, int mode, bool ground, bool keepFormation);
	// RW 0x76EEC1: the rectangle and centre of the members not held with an AI; true when the first such member has a formation id and there are two
	bool getMinMaxAndCenter(Coord2D &min, Coord2D &max, Coord3D &center) const;
	const class Path *groundPath() const { return m_groundPath.get(); }
	const Coord3D &pathStart() const { return m_pathStart; }
	const Coord3D &pathEnd() const { return m_pathEnd; }
	static const char *marchStopLine();
	// lane MOVE-3: MSG_DO_MOVETO / MSG_DO_ATTACKMOVETO with GameData + 0x11CA (PlanningModeEnabled, set by the GameData constructor RW 0x643982 and cleared only
	// by a command-line switch RW 0x7B9F93; retail INI never names it): the group manager's move order (RW 0x75748C -> order RW 0x94E232, vtable 0xC81430)
	// executed at once for every object of the group in group order (RW 0x7572FA -> 0x94ED4C -> slot 0x10 RW 0x94E184): an object that is not a horde member
	// (RW 0x6939DF) and has an AI gets its own destination (RW 0x94DF97: a ground mover's is the point adjusted by adjustDestination RW 0x6FE456 with the
	// point as the group destination, its goal reserved there, a LARGE_RECTANGLE_PATHFIND unit's with its heading to it) and the move (RW 0x94DF1B ->
	// aiMoveToPosition RW 0x66C4CA) or attack-move (RW 0x696266) to it. Every unit is sent to the one point: the destinations spread only by the reservations
	void planningMoveToPosition(const Coord3D &pos, bool attackMove, CommandSourceType source);
	// the stop line S-1831 (raised by every planning move)
	static const char *planningStopLine();
	// RW 0x771F49 / BFME2 0x76FC23 (decomp AIGroup.cpp, tier A): AIGroup::groupIdle
	void groupIdle(CommandSourceType source) { idleObjects(m_logic, m_members, source); }
	// the same over any member list: retail's groups also hold what RW 0x770917 / BFME2 0x76E5F1 (AIGroup::add) lets in without an AI, which m_members leaves out
	static void idleObjects(GameLogic &logic, const std::vector<Object *> &members, CommandSourceType source);
	// RW 0x770917 / BFME2 0x76E5F1 (AIGroup::add): an object with an AI, or a STRUCTURE, SPELL_BOOK or ALWAYS_SELECTABLE one
	static bool canJoin(const Object &obj);
	void groupScatter(CommandSourceType source);
	// RW 0x7726F5 / BFME2 0x007703CF (RVA 0x003703CF, tier A): AIGroup::groupGuardPosition
	void groupGuardPosition(const Coord3D &pos, int mode, CommandSourceType source);
	// RW 0x772736 / BFME2 0x00770410 (RVA 0x00370410, tier A): AIGroup::groupGuardObject
	void groupGuardObject(const Object &target, int mode, CommandSourceType source);

	// ---- lane PLAY-2: the force-attack commands (RW 0x77AED3 / 0x77AF93 in GameLogicDispatch RW 0x779A3D) ----
	// RW 0x76FCBF (BFME2 decomp AIGroup.cpp:AIGroup::isIdle, tier B same-shape): every member's AI is idle or the member is effectively dead
	bool isIdle() const;
	// RW 0x76FAB7 (BFME2 decomp AIGroupAttackTeam.cpp:AIGroup::setWeaponLockForGroup, tier A): Object::setWeaponLock (RW 0x69121A) on every member; a
	// member whose weapon before the lock had ShareTimers (template + 0x16A) and was not ready to fire (RW 0x6CD142 != 0) passes that weapon's next fire frame
	// (+ 0x18) to its new current weapon and marks it OUT_OF_AMMO (RW 0x6CA232(1)). True when any member locked
	bool setWeaponLockForGroup(int slot, WeaponLockType type);
	// RW 0x76FB64 (decomp AIGroup::releaseWeaponLockForGroup, tier A): Object::releaseWeaponLock (RW 0x68DF11) on every member
	void releaseWeaponLockForGroup(WeaponLockType type);
	// RW 0x77229A (decomp AIGroupAttackTeam.cpp:AIGroup::groupAttackPosition, tier B same-shape; ZH AIGroup.cpp:2223): every member attacks the position
	// (aiAttackPosition RW 0x6961F1)
	void groupAttackPosition(const Coord3D &pos, int maxShotsToFire, CommandSourceType source);
	// RW 0x76FD04 (RotWK only): every member's current locomotor (AI + 0x1F0) loses its temporary speed cap (+ 0x2C = -1.0, RW 0xBD19DC). The attack
	// commands end with it (RW 0x77B00A -> 0x77A342). Nothing in a BFME2 1.06 game (CombatEditionRules::ordersMatchAndFreeGroupSpeeds)
	void clearTemporarySpeedCaps();
	// RW 0x77005F (stop S-1301), the group's speed matching (see AIGroup.cpp): every member's current locomotor gets the
	// temporary speed cap (+ 0x2C) of the group's slowest member, with the leader bands when `withLeader`
	void cohereMoveSpeed(bool withLeader);
	// the stop line of the force-attack commands (S-2480)
	static const char *forceAttackStopLine();
	// the stop line S-223 (raised by every group move)
	static const char *stopLine();
	// lane BACKLOG6: RW 0x774897's gate to the formation group manager (RW 0x7747DE) and what the manager does with the group. OFFERED_NOT: the gate is shut
	// (the generic path runs); NOTHING: the manager's member filter RW 0x76FFF0 refused the last member (RW returns 1 and nothing moves); REJECTED: the manager
	// returns 0 (no FormationPriority member, or the group ground path RW 0x76F115 refuses) and the generic path runs on the group the filter left;
	// TAKEN: the manager makes the formation move, which is not ported (the port's individual destinations stand in). The filter removes the members it
	// refuses from the group (RW leaveGroup), so this is not const
	enum FormationVerdict
	{
		FORMATION_NOT_OFFERED,
		FORMATION_NOTHING,
		FORMATION_REJECTED,
		FORMATION_TAKEN
	};
	FormationVerdict formationManager(const Coord3D &pos, bool addWaypoint, CommandSourceType source, bool haveFormationType);
	static const char *formationStopLine();

private:
	// ZH AIGroup::computeIndividualDestination (non-formation): the offset of the unit from `center` (clamped to six bounding radii) added to the group's goal
	Coord3D computeIndividualDestination(const Coord3D &groupDest, Object &obj, const Coord3D &center) const;
	// ZH clampWaypointPosition: the goal stays inside the map minus four cells
	Coord3D clampWaypointPosition(const Coord3D &pos) const;
	// RW 0x76F115 (BFME2 decomp AIGroupGetCenter.cpp AIGroup::computeGroundPath, byte-matched, tier B same-shape): false when the group is refused by the checks the
	// port can make (see AIGroup.cpp); true otherwise, which includes the checks it cannot (formationStopLine)
	bool groupGroundPathAccepts(const Coord3D &pos) const;
	// RW 0x774C6D .. 0x774D04: the stealth delay of a player-source order (one logic random draw at AIGroup.cpp 0x874)
	static void delayMoodCheckForStealth(GameLogic &logic, Object &obj, AIUpdateInterface &ai, int line);

	// lane BACKLOG-8 r2 (AIGroupMarch.cpp)
	bool getCenter(Coord3D &center) const;
	void releaseGroundPath(); // RW 0x76EBA1
	bool removeInvalidMembers(); // RW 0x76FFF0

	GameLogic &m_logic;
	std::vector<Object *> m_members;
	Coord3D m_pathStart{ 0.0f, 0.0f, 0.0f }; ///< + 0x18 (the group constructor RW 0x7707ED)
	Coord3D m_pathEnd{ 10.0f, 0.0f, 0.0f };  ///< + 0x24
	std::unique_ptr<class Path> m_groundPath; ///< + 0x14
};
