// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// AIUpdateInterface (lane MOVE-1): the AI module of a live object. It owns the AI state machine (GameLogic/AI/AIStateMachine.h), the
// locomotors of the object's LocomotorSet, PATH-1's AIMover and the LocomotorHost / AIMoveHost the movement code needs, so a unit orders,
// paths, moves and stops exactly as the merged pieces do.
//
// TARGET FACTS (RotWK game.dat, caveat S-001; B1 = Open-BFME-1 AIUpdate.cpp, whose matched bodies the addresses below agree with):
//   * the constructor chooses LOCOMOTORSET_NORMAL and wakes the module (B1 AIUpdateInterfaceCtorThunk, ZH AIUpdate.cpp ctor); the state
//     machine is made in onObjectCreated (B1 AIUpdate.cpp:2006) and its default state (idle) entered there;
//   * update (RW 0x6695EF, B1 AIUpdate.cpp:2547): the state machine, the movement-complete bookkeeping, the due path-request timer, the
//     dead check and doLocomotor (RW 0x669932); the result is the smallest sleep any part asks for;
//   * a command (aiDoCommand, B1 :4248) reaches privateMoveToPosition (B1 :4511: a CMD_FROM_AI move of a busy unit runs as a temporary
//     state for 20 seconds, everything else clears the machine and sets AI_MOVE_TO), privateIdle (:4722), privateFollowPath (:5039);
//   * the model condition MOVING is what AIMoveToState sets and clears (RW 0x74DADA / 0x748D8A), the Locomotor sets WALKING / TURN_* and
//     friends itself (HORDE-1);
//   * isIdle RW 0x6643FC, isMoving RW 0x664485 (AIMover::isMoving), isContained RW 0x6939DF, isDoingGroundMovement and
//     isAircraftThatAdjustsDestination as B1 AIUpdate.cpp:3978-4040.
// DONOR: ZH AIUpdate.cpp (AICommandInterface, the private commands).
//
// WHAT IS INFERENCE / NOT PORTED (stop S-222, docs/STOPS.md): see AIUpdate.cpp (the command set beyond move / idle / follow path, the
// attack machine, turrets, moods, stealth, special layers); `unportedCommands()` counts every command asked and not executed.
//
// Determinism: no pointer values, no unordered containers; every float is float32 and the file is built with -ffp-contract=off.

#pragma once

#include "Common/GameCommon.h"
#include "GameLogic/AI/AIAttack.h"
#include <array>
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/CollideModule.h"
#include "GameLogic/Module/UpdateModule.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

class AIWorld;
class AttackPriorityInfo;
class ModuleFactory;
class TurretAI;
class Team;
struct TriggerArea;
class Object;
bool cancelBloodthirstyCommand(Object &object, int command, Object *target);
struct TurretAIData;
class ObjectPathfindAdapter;
struct ObjectMovementInfo;

// lane PHYS-1 (AIUpdateAllies.cpp): AI_MOVE_OUT_OF_THE_WAY (26), the move-away path of RW 0x66DA5F followed to its end
std::unique_ptr<class AIState> makeMoveOutOfTheWayState(class AIStateMachine &machine);

class AIUpdateInterface : public UpdateModule, public AIMoveHost, public CollideModuleInterface
{
public:
	// lane SMOOTH-1 (client snapshot only): the movers' pending position (RW obj+0x198) when it was set during logic frame `frame`
	bool pendingPositionOfFrame(unsigned frame, Coord3D &out) const
	{
		if (!m_pendingValid || m_pendingFrame != frame)
		{
			return false;
		}
		out = m_pendingPosition;
		return true;
	}
	// lane SMOOTH-2 (S-812 resolved): RW 0x62618F, the end of recordTransform (RW 0x6260E1, logic phase 2), clears +0x1A6, the pending position's valid flag
	void clearPendingPosition() { m_pendingValid = false; }
	// lane COMBAT-3: PhysicsBehavior's flight step (RW 0x79350E) writes obj + 0x198 (the next curve point) and sets + 0x1A6, as the movers do
	void setPendingPosition(const Coord3D &p, unsigned frame)
	{
		m_pendingPosition = p;
		m_pendingValid = true;
		m_pendingFrame = frame;
	}
	AIUpdateInterface(Thing *thing, const ModuleData *data);
	~AIUpdateInterface() override;

	// binds the runtime class to every AI module class of the binary's registry (AIUpdateInterface, HordeAIUpdate, ...); classes whose own
	// behaviour is not ported run as the base class and report it (S-222)
	static void registerClasses(ModuleFactory &modules);

	// ---- BehaviorModule / UpdateModule ----
	AIUpdateInterface *getAIUpdateInterface() override { return this; }
	void onObjectCreated() override;
	void onDelete() override;
	void crc(StateHasher &hasher) const override;
	// lane SAVE-4c (AIUpdateSnapshot.cpp): the AI module's state in the obfme:AIWorld block (the object's other modules are obfme:Objects'): every field crc
	// covers but the update module's sleep (the scheduler's), the locomotor set made again from its id, the turret, the mover and the state machine. A subclass
	// adds its own fields after the base's. A load goes into the module of the same object, made from the same template
	void xferAIState(class Xfer &x); ///< the module as one transaction (a refused load leaves it as it was: AIXfer::transaction)
	virtual void xferAIStateBody(class Xfer &x);
	// lane SAVE-4e: the module's part of Object::xfer's module list (obfme:Objects): its own version, then UpdateModule's (the next call frame); every
	// other field is xferAIState's in obfme:AIWorld (SAVE-4c), which a subclass extends through xferAIStateBody. Native (S-4220: retail's
	// AIUpdateInterface::xfer RW 0x667416 holds the AI state here)
	OBFME_MODULE_XFER(AIUpdateInterface)
	UpdateSleepTime update() override;
	void prefetchUpdate() const override; // lane UBER-MT
	// lane IDLE-1 r2: every AI update class's vslot 0x30 is RW 0x851E97 (`xor eax, eax; ret`): the scheduler files it in updates[0] (phases 3 / 4), so the
	// AI (and the horde member update RW 0x66C748) runs before the horde contains of updates[1] (tools/rw_object_model/update_phases.py)
	SleepyUpdatePhase getUpdatePhase() const override { return PHASE_INITIAL; }

	// ---- the command interface (ZH AICommandInterface) ----
	void aiMoveToPosition(const Coord3D &pos, CommandSourceType source);
	// lane BACKLOG2: RW 0x79664F AICommandInterface::aiMoveToPositionEvenIfSleeping (BFME2 decomp AICommandInterface_aiMoveToPositionEvenIfSleeping.cpp, tier A): AI command 0x36 with the position; the
	// gate RW 0x667174 lets it through a sleeping mood (BFME2 decomp AIUpdateInterfacePrivateCommands.cpp:isAllowedToRespondToAiCommands); the command runs the
	// move to the position (ZH AIUpdateInterface::aiDoCommand AICMD_MOVE_TO_POSITION_EVEN_IF_SLEEPING -> privateMoveToPosition: donor fact)
	void aiMoveToPositionEvenIfSleeping(const Coord3D &pos, CommandSourceType source);
	// observation only (not state, not hashed): the commands 0x36 this AI took and the last one's position as given (the move state may adjust its goal)
	unsigned evenIfSleepingOrders() const { return m_evenIfSleepingOrders; }
	const Coord3D &lastEvenIfSleepingGoal() const { return m_lastEvenIfSleepingGoal; }
	void aiMoveToObject(Object *obj, CommandSourceType source);
	// RW 0x770C2C (MSG_DO_MOVE_AND_ORIENTATE_OBJECTTO): a move that ends facing `angle`. False when the gate or the mobility test refuses it (nothing
	// changed); true when the base installed the move (`takenGoal`: its clipped goal) or a subclass took it (`takenGoal`: `pos`)
	bool aiMoveToPositionAndOrientate(const Coord3D &pos, float angle, CommandSourceType source, Coord3D *takenGoal = nullptr);
	// Enhanced (docs/BATTLE-LINES.md, HordeFiles.cpp): the same order to a place the caller knows to be free of the units around it: no search for another one,
	// unless the middle of the place is no open ground or has no way to it
	bool aiMoveToPlace(const Coord3D &pos, float angle, CommandSourceType source, Coord3D *takenGoal = nullptr);
	// lane SIEGE-1: AI command 0x27 (RW 0x7C821E -> AI vslot 0x118 RW 0x667290): the unit turns to face `pos` (state 0x25, GameLogic/Module/SiegeModules.cpp)
	void aiFacePosition(const Coord3D &pos, CommandSourceType source);
	void aiIdle(CommandSourceType source);
	// TARGET RW 0x6643B6 / 0x667290: face commands 0x26 / 0x27 enter
	// states 36 / 37 and turn through the locomotor before returning to idle.
	void aiFaceObject(Object *target, CommandSourceType source);
	void aiFollowPath(const std::vector<Coord3D> &path, Object *ignoreObject, CommandSourceType source, bool exitProduction);
	void aiFollowPathAppend(const Coord3D &pos, CommandSourceType source);
	void aiBusy(CommandSourceType source);
	// lane FLANK-1: RW 0x852E2A(frames, source) -> aiDoCommand command 0x31 -> RW 0x66498A with frames > 0: the goal is saved (RW 0x741675) and the busy state 0x2A runs
	// as the machine's temporary state for `frames` (RW 0x74168E); frames 0 is aiBusy
	void aiBusyFor(unsigned frames, CommandSourceType source);
	// ---- lane COMBAT-1: attack commands, the victim, the mood, death ----
	// B1 aiAttackObject (AIUpdate.cpp privateAttackObject): clears the machine and enters AI_ATTACK_OBJECT with the victim as the goal; false when this object cannot attack it
	// `maxShotsToFire`: the command's shot limit (AICommandParms m_intValue, RW 0x66C536), set on the current weapon once the state is entered
	bool aiAttackObject(Object *victim, CommandSourceType source, int maxShotsToFire = 0x7FFFFFFF);
	void aiGetHealed(Object *healDepot, CommandSourceType source);
	bool aiForceAttackObject(Object *victim, CommandSourceType source, int maxShotsToFire = 0x7FFFFFFF); // retail callers pass NO_MAX_SHOTS_LIMIT or forward one
	// lane PLAY-2: aiAttackPosition (RW 0x6961F1, AICommandType 0xE) -> privateAttackPosition (RW 0x66DE02; BFME2 decomp
	// AIUpdateInterfacePrivateCommands.cpp:AIUpdateInterface::privateAttackPosition, tier B "edited": the RotWK differences are offsets and branch targets).
	// The unit attacks the ground at `pos` (state AI_ATTACK_POSITION) firing at most `maxShotsToFire` shots; a weapon with a ContinueAttackRange first looks
	// for an object it can attack near the spot and attacks it instead. False when the order is refused or skipped
	bool aiAttackPosition(const Coord3D &pos, int maxShotsToFire, CommandSourceType source);
	// ZH AIUpdateInterface::getCurrentVictim / setCurrentVictim / notifyVictimIsDead
	Object *currentVictim() const;
	ObjectID currentVictimId() const { return m_currentVictim; }
	void setCurrentVictim(Object *victim);
	// lane BFME2CAMP1: RW 0x66826E (ZH AIUpdateInterface::transferAttack): the current victim (AI + 0x40) and the machine's goal object, when they are
	// `from`, become `to` (the goal by object, null when `to` is gone): a rebuild hole and its structure pass their attackers on (RebuildHoleModules)
	void transferAttack(ObjectID from, ObjectID to);
	void notifyVictimIsDead() { m_currentVictim = INVALID_ID; }
	// the machine is in an attack state (AI_ATTACK_OBJECT / AI_FORCE_ATTACK_OBJECT / AI_ATTACK_POSITION)
	// the module is being destroyed: the machine's exits run on an object whose drawable the world hooks already removed (they must not touch its model condition)
	bool isDestroying() const { return m_destroying; }
	bool isAttacking() const;
	// ZH AIAttackMoveToState (stop S-328): the unit marches to `goal` and attacks what it meets, then resumes; any other order ends it
	// lane MODULES-3 r2: the attack-move order passes aiDoCommand's gate (RW 0x667174) before anything changes: a refused order arms nothing (false)
	// RW 0x696266: direct command 0xF, with the unlimited shot count used by targetless tactics.
	bool aiAttackMoveToPosition(const Coord3D &goal, CommandSourceType source);
	// RW 0x007C80EF / BFME2 0x007C7653 (AICommandInterface::aiAttackMoveToObject, command 0x49 with m_obj = goal).
	// INFERENCE: routed through RoutedCommand type 0xF with target populated so existing subclass deferral paths handle it.
	bool aiAttackMoveToObject(Object *goal, CommandSourceType source);
	bool armAttackMove(const Coord3D &goal, CommandSourceType source = CMD_FROM_PLAYER);
	bool attackMoveActive() const { return m_attackMoveActive; }
	Object *attackMoveTarget();
	// the idle state's resume after an attack interrupted the march: false when there is no march (ended or cancelled), or while its retry sleep lasts
	bool resumeAttackMove();
	// lane ATTACKMOVE-2: AIAttackMoveToState's retry tail (RW 0x755798 .. 0x755A18, BFME2 0x753C8B; ZH AIAttackMoveToState::update ATTACK_RETRY_COUNT): the
	// march's move ended with `result` (success or failure). With a retry left (+ 0x5C >= 1) and the unit at least 80 from the path goal (6400.0 <= dy^2 +
	// dx^2, RW 0xC2B3B0, SSE) one retry goes and the march sleeps 3 x LOGICFRAMES_PER_SECOND (RW 0xD9F608 = 5) frames: true. Else the attack-move is over: false
	bool attackMoveRetry(const Coord3D &pathGoal);
	static constexpr int kAttackMoveRetries = 5; // RW 0x75060F (onEnter, + 0x5C)
	int attackMoveRetries() const { return m_attackMoveRetries; }
	UnsignedInt attackMoveSleepUntil() const { return m_attackMoveSleepUntil; }
	// the march's continuation (a player's move): false, nothing changed, when the gate refuses it (a locked temporary state, PreventPlayerCommands)
	bool aiMoveToPositionFromAttackMove(const Coord3D &goal);
	// the next member of the horde this unit was ordered against when its victim died; null when the horde is gone
	Object *replacementVictim();
	ObjectID targetHordeId() const { return m_targetHorde; }
	// RW 0x698F06 -> the AI part: the unit is dead (its machine goes to AI_DEAD, its movers stop)
	void onDie();
	bool isAiInDeadState() const { return m_mover->isAiDead(); }
	// RW 0x771726 (command 0x1D) -> acceptCommand -> privateGoProne (BFME2 0x00262F5E -> ProneUpdate::goProne)
	void aiGoProne(const struct DamageInfo &damageInfo, CommandSourceType source);
	// the AI module's fields the mood scan reads (the module data is raw: S-326)
	struct CombatSettings
	{
		unsigned moodAttackCheckRate = 2u * (unsigned)LOGICFRAMES_PER_SECOND; ///< + 0x18 frames (INI MoodAttackCheckRate, ms); lane TARGET-1: the module data constructor RW 0x66E8FF sets 2 seconds
		unsigned autoAcquire = 0;          ///< ZH AutoAcquireEnemiesWhenIdle flags: 1 Yes, 2 STEALTHED, 4 No, 8 NOTWHILEATTACKING, 16 ATTACK_BUILDINGS
		float stopChaseDistance = 500.0f; ///< + 0x20 (INI StopChaseDistance); lane APPROACHGIVEUP-1: the module data constructor RW 0x66E92A sets 500 (RW 0xBDD97C)
		bool standGround = false;
		bool canAttackWhileContained = false; ///< lane IDLE-1: CanAttackWhileContained (RW field table 0xC0F530, + 0x25, parseBool RW 0x42E558)
		std::string attackPriority = "DefaultAttackPriority"; ///< lane TARGET-1: + 0x44, the module data constructor RW 0x66E8FF
		float holdGroundCloseRangeDistance = 0.0f; ///< lane TARGET-1: HoldGroundCloseRangeDistance (RW field table 0xC0F530, + 0x28, parseReal)
		std::vector<std::string> specialContactPoints;
		unsigned burningDeathTime = 0; // RW 0xC0F530 +0x40 (ms -> ceil(ms * 0.005f)) ///< lane BUILD-3: SpecialContactPoints (RW field table 0xC0F640, + 0x58, RW 0x42E59E: every token appended)
	};
	const CombatSettings &combatSettings() const { return m_combat; }
	// lane BUILD-3, RW 0x667C76 AIUpdateInterface::findNearestLabeledContactPointOnTarget(target, out, callerPos, preferred): the SpecialContactPoints labels in order;
	// the first for which the target has a contact point (Object::getWorldspaceBestContactPoint RW 0x690BD2, mode 0) gives `out`; false when none has one
	bool findNearestLabeledContactPointOnTarget(const Object &target, Coord3D &out, const Coord3D &callerPos, bool preferred) const;
	// lane TARGET-1: RotWK's getNextMoodTarget(calledByAI, calledDuringIdle) (RW 0x66844A): the target the unit's mood suggests (AI::findClosestEnemy with
	// the mood's qualifiers and attack priority info), null when it looks for none now; calledByAI keeps the cadence (AI + 0x21C, MoodAttackCheckRate)
	Object *getNextMoodTarget(bool calledByAI, bool calledDuringIdle);
	// AI + 0x70: the attack priority info (AttackPriority.h); null for an empty AttackPriority name
	const AttackPriorityInfo *attackInfo();
	// lane BFME2CAMP1: AI + 0x70 set to a set of the script engine's table (NAMED_ / TEAM_APPLY_ATTACK_PRIORITY_SET RW 0x7BBC5B / 0x7BF864, a team prototype's
	// name when the object joins its team RW 0x697D8B / is built RW 0x69A5xx): kept by the set's name (the save's, RW 0x667BEF) and looked up again after a
	// table reset or a load
	void setAttackInfo(const AttackPriorityInfo *info);
	bool hasAttackInfoOverride() const { return m_attackInfoOverride; }
	// RW 0x662DD9 / 0x662DB3 (see AIUpdateCombat.cpp)
	void resetNextMoodCheckTime();
	void wakeUpAndAttemptToTarget();
	// ---- lane SCRIPT-3: the attitude (RW AI + 0x218, 0 at creation, RW 0x66EF64): -3 (RotWK's mood 0x2000), -2 sleep, -1 passive, 0 normal, 1 alert,
	// 2 aggressive (the scripts' AI_MOOD) ----
	// RW 0x66E12A: stored; -3 also drops a current victim (the machine's goal object cleared, vslot 0x38(0), and aiIdle(CMD_FROM_AI), RW 0x5E821A)
	// and clears the victim (RW 0x6682B1(0))
	void setAttitude(int attitude);
	// lane SCRIPT-3: AI command 0x12 (RW 0x6AF150): aiDoCommand's gate, then privateHunt RW 0x6644E6 (AIHunt.cpp); false when nothing changed
	bool aiHunt(CommandSourceType source);
	// TOP20 #21: AI command 0x53 (RW 0x8C3EC3, made only by ActiveBody::attemptDamage's burning death): aiDoCommand's gate, then privateBurningDeath (AI vslot
	// 0x134, RW 0x6648B6: an immobile object nothing, else the machine cleared, the source kept, state 0x4A); false when nothing changed (AIBurningDeathState.cpp)
	bool aiBurningDeath(CommandSourceType source);
	// lane BFME2CAMP1: AI command 0x23 (RW 0x77145C aiAttackArea) -> aiDoCommand's gate, then privateAttackArea RW 0x66C24E (AIHunt.cpp): attack the enemies inside
	// `area` (the state 0x1F, AIAttackAreaState); false when nothing changed
	bool aiAttackArea(const TriggerArea &area, CommandSourceType source);
	// lane BFME2CAMP1: AI command 0xD (RW 0x7713EE aiAttackTeam) -> aiDoCommand's gate, then privateAttackTeam RW 0x66C03D (AIHunt.cpp): attack the members of
	// `team` (the machine's goal squad, AIAttackSquadState)
	bool aiAttackTeam(const Team &team, int maxShotsToFire, CommandSourceType source);
	// RW AI + 0x6C (AI vslot 0x1E4): the area the AI attacks or guards, null for none; set by privateAttackArea, kept until another area replaces it
	const TriggerArea *areaToGuard() const;
	std::int32_t areaToGuardIndex() const { return m_areaToGuard; }
	// lane BFME2CAMP1: AI command 0x20 (RW 0x771873 aiGuardTeam; AIGroup RW 0x772777) -> aiDoCommand's gate, then privateGuardTeam RW 0x664B93 (AI vslot
	// 0x104, AIGuardCommands.cpp): guard the team's members' mean position
	bool aiGuardTeam(const Team &team, int mode, CommandSourceType source);
	// RW AI + 0x68 (BFME2 getGuardTeam, AI vslot 120): the team privateGuardTeam set (its id, 0 none)
	std::uint32_t guardTeam() const { return m_guardTeam; }
	// AI command 0x1F (RW 0x771805 aiGuardObject; AIGroup RW 0x772736) -> aiDoCommand's gate, then privateGuardObject RW 0x664B19 (AI vslot 0x100,
	// AIGuardCommands.cpp): guard `target` in `mode`
	bool aiGuardObject(const Object &target, int mode, CommandSourceType source);
	// RW AI + 0x64 (AI vslot 0x1DC): the object privateGuardObject set (its id, 0 none); privateGuardTeam / privateGuardAreaFromPosition clear it
	ObjectID guardObject() const { return m_guardObject; }
	// lane BFME2CAMP1: AI commands 0x21 / 0x44 (RW 0x7718E1 aiGuardArea / RW 0x77194F aiGuardAreaFromPosition) -> aiDoCommand's gate, then vslot 0x10C,
	// privateGuardAreaFromPosition RW 0x664C11 (AI/AIGuardCommands.cpp): guard `area` in `mode` around `pos` (null: the area's centre); false when nothing changed
	bool aiGuardArea(const TriggerArea &area, int mode, CommandSourceType source, const Coord3D *pos);
	// lane PLAY-4: RW 0x662A21 (AIGuard.cpp): guard this spot in `mode` (GuardMode: the stances' 0 battle / 1 hold ground): the guard mode (+ 0x4C), the target
	// type LOCATION unless AREA (+ 0x54), the location and angle (+ 0x58 / + 0x1A0), the machine to AI_GUARD (16)
	void guardHere(int mode);
	// lane SCRIPT-4: AI command 0x1E (RW 0x771790 aiGuardPosition, BFME2 decomp AICommandInterfaceAttackCommands.cpp tier A) -> aiDoCommand's gate, then
	// privateGuardPosition (RW 0x6649C6, tier A; AI/AIGuardCommands.cpp): guard `pos` in `mode`; false when nothing changed
	bool aiGuardPosition(const Coord3D &pos, int mode, CommandSourceType source);
	int guardMode() const { return m_guardMode; }                      // AI vslot 125
	int guardTargetType() const { return m_guardTargetType; }          // AI vslot 123
	const Coord3D &guardLocation() const { return m_guardLocation; }   // AI vslot 118
	unsigned autoAcquireFlags() const { return m_combat.autoAcquire; }
	// RW 0x662E01 (AI + 0x21C; ZH AIUpdateInterface::setNextMoodCheckTime): the frame of the next mood check, without the random offset (+ 0x3BC cleared)
	void setNextMoodCheckTime(unsigned frame)
	{
		m_nextMoodCheck = frame;
		m_randomlyOffsetMoodCheck = false;
	}
	unsigned nextMoodCheckTime() const { return m_nextMoodCheck; }
	bool randomlyOffsetMoodCheck() const { return m_randomlyOffsetMoodCheck; } ///< lane TARGET-1: AI + 0x3BC
	ObjectID orderedMeleeTarget() const { return m_orderedMeleeTarget; }      ///< lane TARGET-1: AI + 0x1A4
	// lane SCRIPT-3: AI commands 6 / 7 / 0x32 / 0x33 (RW 0x770FA8 / 0x771072 / 0x77100D / 0x7710D7): the waypoint path states from `waypointId`
	// (AIWaypointPath.cpp); false when nothing changed
	bool aiFollowWaypointPath(int waypointId, CommandSourceType source, bool asTeam, bool exact);
	bool aiWander(int waypointId, CommandSourceType source);
	bool aiWanderInPlace(CommandSourceType source); // AICMD_WANDER_IN_PLACE 0x2C (RW 0x7C82EF -> privateWanderInPlace RW 0x66488A)
	// lane WARG-1: AI commands 0x10 / 0x11 (RW 0x754A3C / 0x754AAA -> RW 0x66C1C9): the attack-follow state 0x22 / 0x23 from the waypoint (AIWaypointPath.h)
	bool aiAttackFollowWaypointPath(int waypointId, int maxShotsToFire, CommandSourceType source, bool asTeam);
	// RW 0x664CD6: a HORDE_MEMBER (status 0x26) reads its horde's AI (RW 0x693A1A(0), the horde's AI + 0x260), up the chain
	int attitude() const;
	// RW 0x664D7E: 0 without a machine or a controlling player; 1 (MM_Controller_Player) for a human player (+ 0x5C == 0); else 2 (MM_Controller_AI) |
	// the mood bit of the attitude (-3 0x2000, -2 0x100, -1 0x200, 0 0x400, 1 0x800, 2 0x1000, anything else 0x400). INFERENCE: the unit type bits
	// (0x10 / 0x20 / 0x40 from + 0x1DC and the turret + 0x20C) are not computed: no reader ported here uses them
	unsigned moodMatrixValue() const;
	// RW 0x664E18 getMoodMatrixActionAdjustment(action 0 idle, 1 move, 2 attack, 3 ...): 1 (Ok) for an INFANTRY + IGNORED_IN_GUI template or a
	// player-controlled unit; else by the mood bits (idle: sleep 0x11, passive 0x21, normal 1, alert 0x41, aggressive 0x81; move: sleep 0x12, passive
	// 0x21, alert 0x44, aggressive 0x84; attack: sleep and -3 0x12; 3: sleep and -3 0x12, alert 0x41, aggressive 0x81; anything else 1)
	unsigned moodAdjustment(int action) const;
	// the attack machine the AIAttackState builds for this module (the horde object builds the horde machine)
	virtual AttackMachineKind attackMachineKind() const { return ATTACK_MACHINE_NORMAL; }
	// lane SAVE-4c: `melee` -1 decides by the current weapon (the attack's entry), 1 / 0 makes the melee / ranged states (a load makes the saved machine again);
	// `madeMelee` receives which states were made
	virtual std::unique_ptr<AIStateMachine> makeHordeAttackMachine(AIAttackState *, int melee = -1, bool *madeMelee = nullptr)
	{
		(void)melee;
		(void)madeMelee;
		return nullptr;
	}
	// lane FLY-1: the AI machine's vslot 0x24, the attack-then-idle machine of the hunt state (the base RW 0x74D3F4 -> RW 0x74D326, which AIHuntState builds when
	// this returns null; GiantBirdAIUpdate's machine RW 0x769C31 -> RW 0x769335 AIAttackSwoopThenIdleStateMachine). `attackStateId` is the id the caller sets for
	// the attack
	virtual std::unique_ptr<AIStateMachine> makeAttackThenIdleMachine(unsigned attackStateId) { (void)attackStateId; return nullptr; }

	// ---- lane BACKLOG4 (S-1222): the state machine kept across a temporary defection (RW AI + 0x38) ----
	// RW 0x663128 (BFME2 decomp AIUpdateInterface::BeginDefectedStateMachine, tier A): nothing when a machine is kept already; the current state, when it
	// is active (State slot 0x24) or there is none, gets machine slot 0x34 (RW 0x8DB749 -> the state's slot 0x40: nothing for the plain states, RW
	// 0x63F3BF; the attack states' is not read and reported); then the machine is kept at + 0x38, a new one is made (vslot 0x258) and started (slot 0x1C)
	void beginDefectedStateMachine();
	// RW 0x663171 (decomp AIUpdateInterface::rva002633B6, tier A): with a kept machine, the current one halts (slot 0x3C, RW 0x8DB758) and is deleted and
	// the kept one is the machine again: the object goes on with what it did before it defected
	void endDefectedStateMachine();
	bool hasDefectedStateMachine() const { return m_defectedMachine != nullptr; }

	// ---- lane MODCOMPAT-MOD1 (S-1422): the temporary state machine (RW AI + 0x34, the machine kept while a temporary one runs) ----
	// RW 0x6630A9 (BFME2 decomp AIUpdateInterface::BeginTemporaryStateMachine, AIUpdateInterface_predicates.cpp, tier A): nothing when a machine is kept
	// already; else AI vslot 0x160 (RW 0x63F3BF, nothing, in every AI class's vtable), the machine is kept at + 0x34, a new one is made (vslot 0x258) and
	// started (machine slot 0x1C). Its callers: PickupStuffUpdate RW 0x895715 and SpecialAbilityUpdate's initiate RW 0x852FB1 (not wired here: S-859)
	void beginTemporaryStateMachine();
	// RW 0x6630D7 (decomp AIUpdateInterface::rva0026331C, tier A): nothing without a kept machine; else the current machine is halted (machine slot 0x3C)
	// and deleted unless it is the one whose update runs now (AI + 0x3E0: set around the machine's update while a machine is kept, RW 0x669725 ..
	// 0x66974E; retail then drops the pointer without deleting the machine), the kept machine is the machine again and AI vslot 0x164 runs (RW 0x63F3BF,
	// nothing, but GiantBirdAIUpdate's RW 0x76D3B1). Callers: aiDoCommand (RW 0x66A928: an order that is not CMD_FROM_AI), Object::defect /
	// endDefection (RW 0x6993A4 / 0x69AC55), PhysicsBehavior's fling (RW 0x792E0E), PickupStuffUpdate (RW 0x895572), SpecialAbilityUpdate's finish
	// (RW 0x853105, not wired: S-859)
	void endTemporaryStateMachine();
	bool hasTemporaryStateMachine() const { return m_temporaryKeptMachine != nullptr; } // RW AI + 0x34 != 0

	// ---- lane GARRISON-2: the turret (GameLogic/AI/TurretAI.h; RW AI + 0x20C, one slot) ----
	TurretAI *turret() const { return m_turret.get(); }
	// RW 0x66243F getWhichTurretForCurWeapon: the turret that holds the current weapon, null when none
	TurretAI *turretForCurWeapon() const;
	// RW 0x662411 getTurretTurnRate
	float turretTurnRate() const;

	// ---- lane GARRISON-1 (GameLogic/AI/AIGarrisonStates.h): the enter / exit commands of RotWK's aiDoCommand (RW 0x66A7EC) ----
	// AI command 0x42 -> RW 0x66D85F privateEnter: a mobile unit goes to AIMoveToPositionAndEnterState (56) with the container as the goal (MSG_ENTER's group,
	// RW 0x774EDF -> 0x770EDE). Returns false when the unit is not mobile (RW 0x66D86E)
	// the stop line S-4321 (noted by a plain move of a unit whose locomotor can move backwards)
	static const char *preferredPointStopLine();
	virtual bool aiEnter(Object *container, CommandSourceType source); // HordeWorkerAIUpdate: RW 0x89E9F8 -> RW 0x89E990
	// AI command 0x17 -> RW 0x664579 privateEnterObject: a horde enters through its contain (horde slot 0x80); another unit that may enter goes to AIEnterState (15)
	void aiEnterObject(Object *container, CommandSourceType source);
	// AI command 0x3D -> RW 0x6645F3: AIHordeEnterState (52)
	void aiHordeEnter(Object *container, CommandSourceType source);
	// AI command 0x1A -> RW 0x66468F privateExit (the container: the argument, else the object's own); a horde exits through its contain (slot 0x84); else AIExitState (38)
	void aiExit(Object *container, CommandSourceType source);
	// AI command 0x3E -> RW 0x664767: AIHordeExitState (53)
	void aiHordeExit(Object *container, CommandSourceType source);
	// lane COMBINE-1 (GameLogic/AI/AICombineState.h): RW 0x770F43 aiCombine (AI command 0x45) -> RW 0x66AD2A -> AI vslot 0xC8 privateCombine RW 0x664533: with
	// ActionManager::canCombine (RW 0x82C254) the machine is cleared, `other` is the goal, the source is kept and AICombineState (60) runs
	void aiCombine(Object *other, CommandSourceType source);
	// RW 0x881FF3: AI command 0x2E -> AI vslot 0x13C RW 0x66491A: nothing for an object that cannot move (RW 0x690E97); else the machine is cleared, the source kept, `from` the goal object and state 20 (AI_PANIC) runs, on success 21
	void aiFleeFromObject(Object *from, CommandSourceType source);
	// AI commands 0x38 / 0x41 (GameLogic/AI/AIRunOffMapState.h): to `pos`, then the object is destroyed (0x38) or dies (0x41)
	void aiRunOffMap(const Coord3D &pos, bool dies, CommandSourceType source);

	// ---- lane LUMBER1: the supply commands (GameLogic/AI/AIHarvest.h, GameLogic/AI/AIDock.h) ----
	// RW 0x771655 aiHarvest (AI command 0x19) -> privateHarvest RW 0x664657: a mobile object goes to AI_HARVEST (47) with the position as its goal
	void aiHarvest(const Coord3D &pos, CommandSourceType source);
	// RW 0x66C609 aiDock (AI command 0xD) -> privateDock: AI_DOCK (14) with the dock as the goal object
	void aiDock(Object *dock, CommandSourceType source);
	// AI vslots 0x178 / 0x17C (null but for WorkerAIUpdate, RW 0x82C61B / 0x8AA349) and 0x190 (RW 0x8AA317)
	virtual class SupplyTruckAIInterface *getSupplyTruckAIInterface() { return nullptr; }
	virtual const class SupplyTruckAIInterface *getSupplyTruckAIInterface() const { return nullptr; }
	virtual class WorkerAIInterface *getWorkerAIInterface() { return nullptr; }
	// RW 0x662D70 getAIStateType: the temporary state's id, else the current state's (AI_NO_STATE without either)
	unsigned aiStateType() const
	{
		if (!m_machine)
		{
			return (unsigned)AI_NO_STATE;
		}
		const unsigned t = m_machine->temporaryStateId();
		return t != (unsigned)AI_NO_STATE ? t : m_machine->currentStateId();
	}
	// RW 0x855830 (the update interface's slot 1): the AI runs while the object is DISABLED_HELD (3): a garrisoned rider still fights
	DisabledMaskType getDisabledTypesToProcess() const override { return (DisabledMaskType)(1u << 3); }

	// a command this lane does not execute (attack, guard, hunt, enter, ...): counted by name, never dropped silently
	void aiUnported(const char *command, CommandSourceType source);
	const std::map<std::string, unsigned> &unportedCommands() const { return m_unportedCommands; }

	// ---- queries ----
	bool isIdle() const override;             // RW 0x6643FC
	bool isMoving() const;                    // RW 0x664485
	// lane AI-2: RW vslot 0x1BC (RW 0x662B3C): the current state's slot 0x24 (AIState::isActive), true without a current state
	bool isStateActive() const { return !m_machine || !m_machine->currentState() ? true : m_machine->currentState()->isActive(); }
	bool isBlocked() const { return m_mover->isBlocked(); }
	bool isBusy() const { return m_machine && m_machine->currentStateId() == AI_BUSY; }
	// ---- lane EXIT-1: the horde member update (GameLogic/Module/AIUpdateHordeMember.cpp) ----
	// RW 0x66E654 .. 0x66E6F4: a HORDE_MEMBER whose machine is busy (RW 0x741724) or whose locomotor goal is explicit / an angle / explicit with a path (not a
	// DOZER with an angle goal) runs RW 0x66C748 instead of the ordinary update RW 0x6695EF
	bool runsHordeMemberUpdate() const;
	// RW 0x66C748; returns the frames to sleep
	unsigned hordeMemberUpdate();
	unsigned long long memberUpdates() const { return m_memberUpdates; } ///< frames run through RW 0x66C748 (a counter, not state)
	static std::string hordeMemberUpdateStop();
	bool isDoingGroundMovement() const;       // B1 AIUpdate.cpp:3978
	bool isAircraftThatAdjustsDestination() const; // B1 AIUpdate.cpp:4010
	bool canPathThroughUnits() const override { return m_canPathThroughUnits; } // AI + 0x3BA
	void setCanPathThroughUnits(bool v) { m_canPathThroughUnits = v; }
	CommandSourceType lastCommandSource() const { return m_lastCommandSource; }
	void setLastCommandSource(CommandSourceType s) { m_lastCommandSource = s; } // AI + 0x48 (lane HEROCAST-1: public, AIGroup's groupDoSpecialPower* write it)
	unsigned currentStateId() const { return m_machine ? m_machine->currentStateId() : (unsigned)AI_NO_STATE; }

	// ---- locomotors ----
	// B1 :2342 chooseLocomotorSet: LOCOMOTORSET_NORMAL becomes NORMAL_UPGRADED when the upgrade flag is set; false when the object has no such set
	bool chooseLocomotorSet(int set);
	int curLocomotorSet() const { return m_curLocomotorSet; }
	void setLocomotorUpgrade(bool on);
	// B1 :2385 chooseGoodLocomotorFromCurrentSet: the locomotor of the set whose surfaces fit the cell under the unit
	void chooseGoodLocomotorFromCurrentSet();
	Locomotor *curLocomotor() const { return m_curLocomotor; }
	float curLocomotorSpeed() const;          // per frame, at the unit's damage state
	float locomotorSetSpeed() const { return m_locomotorSetSpeed; } // raw distance per second (RW ai+0x1F8)
	const ObjectMovementInfo &movementInfo() const { return *m_info; }

	// lane BACKLOG-8: the formation slot AIGroup::createFormation (RW 0x94FCBA) gives a group member. RW keeps it on the Object (+ 0x42C the formation id, 0 =
	// none; + 0x430 / + 0x434 the offset); every writer and reader goes through an object with an AI, and the port's Object keeps its size (see m_legendaryFactor)
	// lane BACKLOG-8 r2: AI command 0x24 (RW 0x66AB94 -> vslot 0x7C, RW 0x66BB9D): the formation march along `path`, facing `angle` at its end (state 54)
	void aiFollowPathAsTeam(const std::vector<Coord3D> &path, Object *ignoreObject, float angle, CommandSourceType source);
	// lane PORT-13: AI command 0x25 (RW 0x66ABAF -> vslot 0x80, RW 0x66BC68): the formation attack march along `path`, facing `angle` at its end (state 61)
	void aiFollowPathAsTeamAttack(const std::vector<Coord3D> &path, Object *ignoreObject, float angle, CommandSourceType source);
	// AI vslot 0x224 (RW 0x667144): a unit whose current locomotor set is not air-only, that has a locomotor not flying (template surfaces without AIR) and
	// is not held (Object + 0x1C8 bit 3) marches along a path (command 0x24 / 0x25); any other takes a plain move
	bool canFollowTeamPath() const;
	float teamPathAngle() const { return m_teamPathAngle; }               ///< AI + 0x1A0
	int currentGoalPathIndex() const { return m_currentGoalPathIndex; }   ///< AI + 0x194
	void setCurrentGoalPathIndex(int i) { m_currentGoalPathIndex = i; }
	int formationId() const { return m_formationId; }
	void setFormationId(int id) { m_formationId = id; }
	const Coord2D &formationOffset() const { return m_formationOffset; }
	void setFormationOffset(const Coord2D &o) { m_formationOffset = o; }

	// ---- the movement component ----
	AIMover &mover() { return *m_mover; }
	const AIMover &mover() const { return *m_mover; }
	AIStateMachine &stateMachine() { return *m_machine; }
	const AIStateMachine *stateMachineOrNull() const { return m_machine.get(); }
	AIWorld &world() const { return *m_world; }
	ObjectPathfindAdapter &adapter() const { return *m_adapter; }
	// B1 :2513 wakeUpNow
	void wakeUpNow();
	// observation only (tests, lane STEALTHFLY1): the frame this AI's update is next due (UpdateModule::getWakeFrame)
	UnsignedInt nextUpdateFrame() const { return getWakeFrame(); }
	// B1 :2492 setQueueForPathTime
	void setQueueForPathTime(unsigned frames);
	void setDesiredSpeed(float s) { m_mover->setDesiredSpeed(s); }
	// the raw locomotor goal setters the horde member pass uses (B1 AIUpdate.cpp:3925-3975; RW vslots 0x1D8 / 0x1DC / 0x1E4 / 0x1E8)
	void setLocomotorGoalNone();
	void setLocomotorGoalOrientation(float angle);
	void setLocomotorGoalPositionExplicit(const Coord3D &pos);
	// the horde member's move order of the member pass (RW vslot 0x214, B1 0x1DC): a path to `dest`, followed by the locomotor without the
	// state machine
	void hordeMemberMoveTo(const Coord3D &dest);
	// the horde member's straight move (RW vslot 0x210, B1 0x1D8, used while the horde is engaged in melee): an explicit goal
	void hordeMemberMoveExplicit(const Coord3D &dest);
	// RW 0x6631AE: the distance the hub adds to the remaining path length
	void setPathExtraDistance(float d) { m_mover->setPathExtraDistance(d); }

	// the object's model condition by the binary's name (MOVING, CLIMBING, ...); a name the registry lacks is a logic error
	static int modelConditionBit(const char *name);

	// ---- AIMoveHost (PATH-1) ----
	PathfindObject &pathfindObject() override;
	LocomotorHost &locomotorHost() override;
	Locomotor *locomotor() override { return m_curLocomotor; }
	void refreshLocomotor() override { chooseGoodLocomotorFromCurrentSet(); } // RW 0x66997D: before every locomotor pass
	PathfindLocomotorInfo locomotorInfo() const override { return locomotorInfo(true); }
	// lane UBER-MT (performance): withSpeed false leaves fasterThanQuarterSpeed out, which only a path's rebuild reads (Pathfinder::makeMovement does not) and
	// which costs the unit's speed under its modifiers
	PathfindLocomotorInfo locomotorInfo(bool withSpeed) const;
	unsigned frame() const override;
	void setPosition(const Coord3D &p) override;
	float orientation() const override;
	void setOrientation(float angle) override;
	float groundHeightAt(float x, float y) const override;
	// lane WALL-1: TheTerrainLogic->getLayerHeight(x, y, the object's layer): the terrain on the ground, a wall top's or a ramp's height on theirs
	float layerHeightAt(float x, float y) const;
	// lane WALL-4: the object's layer is the ramp's or a raised walkway's (RW 0x5E77C2 .. 0x5E77D0)
	bool isOnRampOrRaisedLayer() const;
	// lane WALL-1 / WALL-4: after the object was put somewhere directly, outside RotWK's movers (the tests' placements; no game code calls it): AdjustLayer (RW 0x6F0741: a
	// surface more than 10 above it, a walkway within 10) and, off the ground, it stands on that layer's surface. Nothing for a ground unit that stays on the ground
	void settleOnLayer();
	void setLayer(PathfindLayerEnum layer) override;
	bool isImmobile() const override;
	bool isStatusImmobile() const override;
	bool isContained() const override;
	bool isDeployedSiegeTower() const override; // RW 0x66E2A4
	void finishExitQuickPath(const Coord3D &destination) override;
	int stateId() const override { return (int)currentStateId(); }
	AIMover *moverOf(PathfindObjectID id) override;
	AIMover *containerMover() override;
	float speedOf(const PathfindObject &o) const override;
	Coord2D unitDirectionOf(const PathfindObject &o) const override;
	int pathPriority() const override;
	PathfindObjectID attackTargetOf(const PathfindObject &o) const override;
	PathfindObjectID enterTargetOf(const PathfindObject &o) const override; // AI vslot 0x1FC, RW 0x664D12
	// lane PORT-9: AI vslot 0x1FC itself (RW 0x664D12), the object this AI is entering or null; enterTargetOf and OpenContain::onCollide (RW 0x865A00) both call it
	const Object *enterTarget() const;
	bool crushOrSquishPolicy(const PathfindObject &other) const override; // lane ATTACK-1: RW 0x69519A(other, 2)
	float wanderFactor() const override;
	float closeEnoughDist() const override;
	float locomotorSpeed() const override;
	bool isProjectile() const override;
	bool treatAsAircraftForLocoDistToGoal() const override; // RW 0x6629D3; GiantBirdAIUpdate overrides it
	Coord3D machineGoalPosition() const override;
	bool movingBackwards() const override;
	bool isInfantryKind() const override;           // lane BUMP-1
	bool isUsingSpecialAbility() const override;
	bool isOffMapObject() const override;
	bool isLargeRectanglePathfind() const override;
	int objectFormationId() const override { return m_formationId; }
	float objectFormationOffsetX() const override { return m_formationOffset.x; }
	bool setModelCondition(const char *name, bool on) override;
	void updateSailModelConditions() override; // lane SAILS-1: RW 0x666FA3
	void setAirborneTarget(bool on) override; // lane AIRBORNE-1: RW 0x62684D(6, on) from doLocomotor
	void revealDisguiseOnClimb() override; // lane WALL-2: RW 0x66A143 (a Climb portal)
	void idleFromAI() override;            // lane WALL-2: RW 0x662A0E's vslot 0x60(2) (a type 7 portal)
	void expectAtMineshaft(PathfindObjectID exit) override;
	void enterContainerFromAI(PathfindObjectID container) override;
	void startMoveSound() override; // lane AUDIO-3: RW 0x748C0B
	void stopMoveSound() override;
	float relativeAngleTo(const Coord3D &p) const override;
	bool moveToPositionFromAI(const Coord3D &p) override { aiMoveToPosition(p, CMD_FROM_AI); return true; } // lane MOVE-2 r3: RW 0x66C4CA from RW 0x66D16E
	bool isCellTypeTwo(const Coord3D &p, PathfindLayerEnum layer) const override;
	// ---- lane PHYS-1 (AIUpdateAllies.cpp) ----
	bool attackRangeFrom(const Coord3D &from, PathfindObjectID victim, const Coord3D &victimPos, float extra) override;
	bool attackRangeFromTo(const Coord3D &from, PathfindObjectID victim, const Coord3D &victimPos, float extra) override;
	float attackDistanceTo(PathfindObjectID victim, const Coord3D &victimPos) override; // lane ATTACKPATH-1: RW 0x6CA974
	bool currentWeaponIsMelee() override;                                               // lane ATTACKPATH-1: RW 0x441B59
	const PathfindObject *findPathfindObject(PathfindObjectID id) override;
	void clearAlliesFromPath(Path &path) override;
	void noteLogicStop(const std::string &line) override;
	// RW 0x66C66E (AI command 0x34 -> RW 0x66DA5F): `unit` asks this unit to step out of its path; `requesterPos` is the start of that path
	void aiMoveAwayFromUnit(Object *unit, const Coord3D &requesterPos, CommandSourceType source);
	// the two requesters remembered by RW 0x66DA5F (AI +0x198 / +0x19C), the retry flag (+0x3BA)
	ObjectID moveAwayRequester(int i) const { return m_moveAwayRequesters[i]; }
	// lane BACKLOG-1: RW 0x7494BF .. 0x7494C6 (ZH clearMoveOutOfWay): AI + 0x198 / + 0x19C = 0
	void clearMoveOutOfWay() { m_moveAwayRequesters[0] = m_moveAwayRequesters[1] = INVALID_ID; }
	// RW 0x662B80 (lane MOVE-3 r2): the unit is moving out of the way (its current or temporary state is AI_MOVE_OUT_OF_THE_WAY, 26) for `requester` (one of the
	// two remembered requesters, AI + 0x198 / + 0x19C)
	bool isMovingAwayFrom(ObjectID requester) const;
	ObjectID lastMoveAwayRequester() const { return m_moveAwayRequesters[0]; } ///< lane MOVE-3 r4: the newest of the two requester slots aiMoveAwayFromUnit records (diagnostics)

	// ---- lane MODULES-3: the emotion AI (AIUpdateEmotion.cpp, AIEmotionStates.cpp) ----
	// RW 0x662FC8 (the nugget start, RW 0x8E0F98): EmotionAIState BACK_AWAY / IDLE / RUN_AWAY_PANIC run the temporary state 48 / 42 / 20 LOCKED (-1), FACE_OBJECT /
	// QUARREL the state 59 / 58 until replaced (-2); AVOID_SCARER and unknown values nothing. Nothing either when that state already is the temporary state. The
	// object's horde makes its members busy (horde interface slot 0x13C, RW 0x876D4E), the goal is saved (RW 0x741675), the source becomes the goal object
	void emotionEnterAIState(int aiState, Object *source);
	// RW 0x663053 (the nugget update once AILockDuration ran out): a locked temporary state is re-entered until replaced (-2)
	void emotionLockElapsed();
	// RW 0x66309C (the nugget stop): the temporary state leaves (RW 0x751DA9)
	void emotionLeaveAIState();
	// RW 0x667174 (aiDoCommand's gate): `command` is the AICommandType number (0 move to position, 1 move to object, ...; -1 unknown); false when the object is dead,
	// a PLAYER order meets PreventPlayerCommands (+ 0x3C5) or the model condition 206, a SCRIPT order meets + 0x3C6, the temporary state is locked, or a PLAYER
	// move order meets a locomotor set speed of 0. Every ai* command of this class asks it first
	// (virtual: AI vtable slot 148, isAllowedToRespondToAiCommands; lane SIEGE-1: SiegeAIUpdate overrides it, RW 0x893C80)
	virtual bool allowedToRespondToCommand(CommandSourceType source, int command) const;
	// lane AUDIO-3 r2: aiDoCommand's entry: the gate, then (passed) the module's own reaction before the command runs (commandAccepted). Every ai* command calls this
	// `position`: the command's position, for the commands a subclass reads it of before the gate (the attack-move 0xF)
	bool acceptCommand(CommandSourceType source, int command, Object *target = nullptr, const Coord3D *position = nullptr)
	{
		commandArriving(source, command, target, position); // lane LUMBER1: what a subclass's aiDoCommand does before the gate (WorkerAIUpdate RW 0x8AE798)
		if (!allowedToRespondToCommand(source, command))
		{
			return false;
		}
		if (source != CMD_FROM_AI)
		{
			endTemporaryStateMachine(); // lane MODCOMPAT-MOD1: RW 0x66A91A .. 0x66A92A: an order that is not the AI's own ends the temporary machine
		}
		stancesOnCommand(source);
		cancelBloodthirstyCommand(*getObject(), command, target);
		m_victimAutoAcquired = false; // lane APPROACHGIVEUP-1: RW 0x66A9EE (this + 0x3A7 on the secondary base = AI + 0x3C7), every command past the gate
		commandAccepted(source, command, target);
		return true;
	}
	// lane PLAY-4: RW 0x66A923 .. 0x66A948 (aiDoCommand after its gate): an order that is not the AI's own (source != CMD_FROM_AI) tells the object's
	// StancesBehavior that a move starts (RW 0x862275: HoldGround -> HoldGroundMoving, Porcupine -> Battle). AIGuard.cpp
	void stancesOnCommand(CommandSourceType source);
	// lane MOVE-2: the command number of a move variant whose RotWK number is not identified (the group move with a final angle, a queued waypoint): the gate
	// treats it as an unknown command (-1), HordeAIUpdate's member hand-off (RW 0x89E169) as a move (INFERENCE, S-1501)
	static const int kCommandUnidentifiedMove = -2;
	static const int kCommandIdle = 5; // AICMD_IDLE (AICommandInterface::aiIdle RW 0x5E821A / BFME2 0x5E8A38)
	// a command passed the gate and is about to run (RotWK DozerAIUpdate::aiDoCommand RW 0x88E44F cancels its task on a player command; HordeAIUpdate::aiDoCommand
	// RW 0x89E169 makes its members busy, lane MOVE-2); `target` is the command's object (attack commands 0xB / 0xC), else null; default nothing
	virtual void commandAccepted(CommandSourceType source, int command, Object *target) { (void)source; (void)command; (void)target; }
	// lane LUMBER1: a command arrives, before aiDoCommand's gate (WorkerAIUpdate RW 0x8AE798 clears its harvest model conditions there, AssaultTransportAIUpdate
	// RW 0x892E3C notes what its members have to do); default nothing
	virtual void commandArriving(CommandSourceType source, int command, Object *target, const Coord3D *position)
	{
		(void)source;
		(void)command;
		(void)target;
		(void)position;
	}
	// RW AI + 0x3C1 (BFME2 the same offset), "allowed to chase": false from the constructor (RW 0x66EDE5), set by an AssaultTransportAIUpdate on the members it
	// sends out (setter RW 0x8929E8 / BFME2 0x88F358) and cleared when they leave its list. With it a human player's unit that the AI commands also picks targets
	// out of its weapon's reach (the mood scan's filter RW 0x662E2B) and follows them (RW 0x7459B7). Saved (AI snapshot version 12), hashed while set
	bool isAllowedToChase() const { return m_allowedToChase; }
	void setAllowedToChase(bool on) { m_allowedToChase = on; }
	// lane APPROACHGIVEUP-1: RW AI + 0x3C7, "the victim came from a mood scan": set (1) right after a scan hands its target to an attack (the idle state RW
	// 0x755539, the attack-move RW 0x7558AB, the attack-follow waypoint path RW 0x755E77, the formation march RW 0x750067, the giant bird's follow path RW
	// 0x76B428; the approach's turret retarget RW 0x74A32D / 0x74A4E1 / 0x74AFDE is not ported, S-7162), cleared by the constructor (RW 0x66F001) and by
	// every command (acceptCommand). The attack approach applies StopChaseDistance only to such a victim (RW 0x749FDC). Saved (AI snapshot version 6)
	bool victimAutoAcquired() const { return m_victimAutoAcquired; }
	void setVictimAutoAcquired() { m_victimAutoAcquired = true; }
	// RW AI + 0x13C, the completed waypoint (the id of a Waypoint, -1 none; ZH AIUpdateInterface::m_completedWaypoint): set by RW 0x66803C (which also
	// fires the Lua OnArrived event, not wired: LUA_STOP_SOURCES) when a waypoint path ends: AIFollowWaypointPathState::update RW 0x755C52 (the last
	// waypoint reached; the attack-follow states run it too), AIWanderState::update RW 0x74BC2E, AIFollowWaypointPathExactState::onExit RW 0x74BB2E (the
	// path's first waypoint, + 0x4C, on any exit) and the waypoint AIPanicState RW 0x74BDE7 (not ported, S-7730). Cleared by every ordinary AI update
	// before its machine runs (RW 0x66971E); an update that ends with one set sleeps no frame (RW 0x669916), so it holds until the next AI update.
	// TEAM_REACHED_WAYPOINTS_END (RW 0x7EA83D) reads it. Saved (AI snapshot version 11), hashed while set
	int completedWaypoint() const { return m_completedWaypoint; }
	void setCompletedWaypoint(int waypointId) { m_completedWaypoint = waypointId; }
	void setPreventPlayerCommands(bool on) { m_preventPlayerCommands = on; } // RW + 0x3C5 (the nugget start / stop with PreventPlayerCommands)
	bool preventPlayerCommands() const { return m_preventPlayerCommands; }
	// RW + 0x3C4: the panic cower's short cower (MinCowerTime / 4); its writer is not identified (S-1027), only state 21's exit clears it
	bool fastCower() const { return m_fastCower; }
	void setFastCower(bool on) { m_fastCower = on; }
	// AI module data + 0x34 / + 0x30 (MinCowerTime / MaxCowerTime, parseDurationUnsignedInt, default 0: RW ctor 0x66E8FF)
	unsigned minCowerTime() const { return m_minCowerTime; }
	unsigned maxCowerTime() const { return m_maxCowerTime; }
	// lane CASTLEAREA-1: AI vslot 0x180, the animal interface: the base answers null; AnimalAIUpdate's (RW 0x88C915) its + 0x4A8 interface, whose slot 0 (RW
	// 0x881EEE) answers the module data's + 0x7C, AfraidOfCastles (field table RW 0xC04EE8, parseBool RW 0x42E558; the data constructor RW 0x64BB2C sets it to
	// 1, and no retail INI sets it: natureunits.ini has it commented out). The rest of AnimalAIUpdate is AmbientAIUpdate
	bool hasAnimalInterface() const { return m_animalInterface; }
	bool animalAfraidOfCastles() const { return m_animalAfraidOfCastles; }
	// RW 0x68E43B: the object's vision range (Object + 0x1B0, the template's VisionRange: S-1027) x (1 + the attribute modifier sum of type 16) x the height bonus
	float objectVisionRange() const;
	static float objectVisionRangeOf(Object &object); ///< the same for any object (RW 0x68E43B is Object's; lane CAMP-1H)
	// AIMoveHost (lane MODULES-3: the safe path of the run-away-panic state)
	bool repulsorPosition(PathfindObjectID id, Coord3D &out) override;
	float safePathRadius() override;
	// the emotion states' stop lines (S-1021 / S-1027)
	static std::vector<std::string> emotionStops();

	// ZH Object::reactToTransformChange -> Pathfinder::updatePos: the unit's position cell follows it (RW 0x8E26B7); true when it took a new cell (lane
	// VISIONDEF-1: Object::updateTriggerAreaFlags samples the vision ground ring again then, RW 0x6926F6)
	bool reactToTransformChange();
	// RW 0x66E233 through the collision pass of AIWorld (Enhanced mode)
	void onCollide(PathfindObject &other) { m_mover->onCollide(other); }
	// the AI's collide interface (AI + 0x24, onCollide RW 0x66E233), asked by the collision manager only. An object without an AI ends at the first test of RW
	// 0x66D16E and is never kept as a collider: nothing happens for it
	CollideModuleInterface *getContact() override { return this; }
	void onCollide(Object *other, const Coord3D *loc, const Coord3D *normal) override;
	bool wouldLikeToCollideWith(const Object &) const override { return false; } // not asked: getCollide does not answer this interface

	// the stops the movers of this unit raised (AIMover, Locomotor), each once
	std::vector<std::string> stopsRaised() const;
	// the stop lines of the AI module itself (S-221, S-222): each applies to every AI in a game
	static std::vector<std::string> allStops();
	// the OpenBFME state hash of the movement state of this unit
	// (crc() above)

protected:
	// lane FLY-1: a subclass with its own aiDoCommand (GiantBirdAIUpdate RW 0x76D995) takes the commands it handles once the gate (RW 0x667174) passed; true:
	// handled, the base body does not run. `type` is the AICommandType number (0 move, 6 / 7 / 0x32 / 0x33 waypoint paths, 0xB / 0xC attack (force) object,
	// 0xE attack position, 0xF attack move; kCommandUnidentifiedMove the move with a final angle)
	struct RoutedCommand
	{
		int type = -1;
		Coord3D position{ 0.0f, 0.0f, 0.0f };
		Object *target = nullptr;
		CommandSourceType source = CMD_FROM_AI;
		int waypointId = -1;
		float angle = 0.0f;          // lane SIEGE-1: the move with an angle's final angle (DeployStyleAIUpdate gives a kept command again)
		int maxShots = 0x7FFFFFFF;   // lane SIEGE-1: the attack commands' shot limit (AICommandParms m_intValue)
		std::vector<Coord3D> path; // lane STEALTHFLY1: a follow path the bird keeps while attacking (GiantBirdAIUpdate::deferWhileAttacking)
	};
	virtual bool routeCommand(const RoutedCommand &command) { (void)command; return false; }
	// lane STEALTHFLY1: the bodies of aiFollowPath / aiFollowPathAppend once aiDoCommand's gate (RW 0x667174) passed: AIUpdateInterface vslots 0x78
	// (privateFollowPath) and 0x84 (privateFollowPathAppend), which GiantBirdAIUpdate overrides (RW 0x76B491 / 0x76D659: its own follow path state 0x3F6)
	virtual void privateFollowPath(const std::vector<Coord3D> &path, Object *ignoreObject, CommandSourceType source, bool exitProduction);
	virtual void privateFollowPathAppend(const Coord3D &pos, CommandSourceType source);
	// the hook HordeAIUpdate adds its per-frame work to (B1 HordeAIUpdate_update.cpp:261-293, RW 0x89E2D0)
	virtual void updateBeforeBase() {}
	virtual const char *machineName() const { return "AIUpdateInterfaceMachine"; }
	// the state machine of the class (ZH makeStateMachine): the base states; a subclass adds its own
	virtual std::unique_ptr<AIStateMachine> makeStateMachine();
	// lane MODCOMPAT-MOD1: AI vslot 0x164, run by endTemporaryStateMachine (RW 0x66311F) once the kept machine is back: nothing (RW 0x63F3BF) but for
	// GiantBirdAIUpdate (RW 0x76D3B1, not ported: S-4040)
	virtual void onTemporaryStateMachineEnded() {}

	// lane LUMBER1: the command bodies WorkerAIUpdate extends (RW 0x8ACE75 / 0x8ACE4A)
	virtual void privateHarvest(const Coord3D &pos, CommandSourceType source);
	virtual void privateDock(Object *dock, CommandSourceType source);
	// the bodies of aiFaceObject / aiFacePosition once the gate (RW 0x667174) passed: AI vslots 0x114 (privateFaceObject, base RW 0x6643B6) and 0x118
	// (privateFacePosition, base RW 0x667290); GiantBirdAIUpdate overrides both (RW 0x76B543 / 0x76B559 -> RW 0x76AB4E: its turn states 0x3FF / 0x3FC)
	virtual void privateFaceObject(Object *target, CommandSourceType source);
	virtual void privateFacePosition(const Coord3D &pos, CommandSourceType source);
	// the bodies of aiEnter (RW 0x66D85F) and aiMoveToPosition (RW 0x661F85) for a class that runs them without giving a command (HordeWorkerAIUpdate)
	bool privateEnter(Object *container, CommandSourceType source);
	void moveWithoutCommand(const Coord3D &pos, CommandSourceType source);

private:
	class ObjectLocomotorHost;
	void privateMoveToPosition(const Coord3D &pos, CommandSourceType source);
	void goalPositionClipped(const Coord3D &pos, CommandSourceType source, Coord3D &out) const;
	void doMovementCompleteBookkeeping();
	void readCombatSettings(const ModuleData *data);

	AIWorld *m_world = nullptr;
	PathfindObjectID m_id = PATHFIND_INVALID_ID; // the object id, kept for the destructor (the adapter leaves with the object)
	ObjectPathfindAdapter *m_adapter = nullptr;
	const ObjectMovementInfo *m_info = nullptr;
	std::unique_ptr<AIMover> m_mover;
	std::unique_ptr<ObjectLocomotorHost> m_locoHost;
	std::unique_ptr<AIStateMachine> m_machine;
	std::unique_ptr<AIStateMachine> m_defectedMachine; ///< lane BACKLOG4: RW AI + 0x38
	std::unique_ptr<AIStateMachine> m_temporaryKeptMachine; ///< lane MODCOMPAT-MOD1: RW AI + 0x34 (beginTemporaryStateMachine)
	bool m_updatingWithTemporaryMachine = false; ///< RW AI + 0x3E0: set around the machine's update while a machine is kept (RW 0x669725 .. 0x66974E)
	std::unique_ptr<AIStateMachine> m_retiredMachine; ///< the machine endTemporaryStateMachine replaced during its own update (retail drops the pointer)
	std::vector<std::unique_ptr<Locomotor>> m_locomotors; // the current set, in set order (B1 m_locomotorSet)
	Locomotor *m_curLocomotor = nullptr;
	int m_formationId = 0;        ///< Object + 0x42C (hashed with the offset once either is set)
	float m_teamPathAngle = 0.0f;     ///< lane BACKLOG-8 r2: AI + 0x1A0 (hashed when the march used it)
	int m_currentGoalPathIndex = -1;  ///< AI + 0x194
	Coord2D m_formationOffset{};  ///< Object + 0x430 / + 0x434
	int m_curLocomotorSet = -1;
	float m_locomotorSetSpeed = 0.0f;
	bool m_upgradedLocomotors = false;
	bool m_canPathThroughUnits = false;
	ObjectID m_moveAwayRequesters[2] = { INVALID_ID, INVALID_ID }; // lane PHYS-1: RW AI +0x198 / +0x19C (RW 0x66DA5F)
	bool m_isInUpdate = false;
	bool m_movingAwaySearch = false; // lane WALL-2: RW AI + 0x3CF (set around the move-away searches, RW 0x66DBFB / 0x66DC4B)
public:
	bool movingAwaySearch() const { return m_movingAwaySearch; }
private:
	unsigned long long m_memberUpdates = 0; // lane EXIT-1 (a counter, not hashed)
	std::array<std::uint32_t, 19> m_luaConditionSnapshot{}; ///< lane HERO-2: + 0x290, the ModelCondition script events' snapshot (RW 0x663E32)
	bool m_moveLoopPosted = false; // lane AUDIO-3: a move loop is kept for this object on the audio side (audio bookkeeping only: no logic reads it, not hashed)
	bool m_destroying = false; // set by the destructor: the machine's exits run on an object whose drawable the world hooks already removed
	CommandSourceType m_lastCommandSource = CMD_FROM_AI;
	unsigned m_evenIfSleepingOrders = 0;           ///< lane BACKLOG2: observation only
	Coord3D m_lastEvenIfSleepingGoal{ 0.0f, 0.0f, 0.0f };
	ObjectID m_currentVictim = INVALID_ID;
	ObjectID m_targetHorde = INVALID_ID;
	bool m_attackMoveActive = false;
	Coord3D m_attackMoveGoal{ 0.0f, 0.0f, 0.0f };
	int m_attackMoveRetries = kAttackMoveRetries; ///< lane ATTACKMOVE-2: AIAttackMoveToState + 0x5C
	UnsignedInt m_attackMoveSleepUntil = 0;      ///< lane ATTACKMOVE-2: AIAttackMoveToState + 0x58 (the frame the retry sleep ends; 0 none)
	bool attackMoveRetryStateSet() const { return m_attackMoveActive && (m_attackMoveRetries != kAttackMoveRetries || m_attackMoveSleepUntil != 0); }
	CombatSettings m_combat;
	int m_guardMode = 0;                              ///< RW AI + 0x4C (lane PLAY-4)
	int m_guardTargetType = 0;                        ///< RW AI + 0x54
	Coord3D m_guardLocation{ 0.0f, 0.0f, 0.0f };      ///< RW AI + 0x58
	float m_guardAngle = 0.0f;                        ///< RW AI + 0x1A0
	std::uint32_t m_guardTeam = 0;                    ///< lane BFME2CAMP1: RW AI + 0x68, a TeamID (0 none)
	ObjectID m_guardObject = INVALID_ID;              ///< RW AI + 0x64, the guarded object's id (privateGuardObject; 0 none)
	std::int32_t m_areaToGuard = -1;                  ///< lane BFME2CAMP1: RW AI + 0x6C, as the area's index in the script engine's trigger list (-1 none)
	unsigned m_nextMoodCheck = 0;                     ///< RW AI + 0x21C
	bool m_randomlyOffsetMoodCheck = false;           ///< lane TARGET-1: RW AI + 0x3BC (0 from the constructor RW 0x66ECFE)
	ObjectID m_orderedMeleeTarget = INVALID_ID;       ///< lane TARGET-1: RW AI + 0x1A4 (RW 0x66BD33 sets it, the mood scan reads and clears it)
	const AttackPriorityInfo *m_attackInfo = nullptr; ///< lane TARGET-1: RW AI + 0x70 (derived: the module data's name through the script engine's table)
	unsigned m_attackInfoGeneration = 0xFFFFFFFFu;    ///< the table generation m_attackInfo was looked up in (a cache key, not state)
	bool m_attackInfoOverride = false;                ///< lane BFME2CAMP1: + 0x70 set by a script or the team (state: saved and hashed when set)
	std::string m_attackInfoName;                     ///< the set's name (the default info's is "")
	int m_attitude = 0; ///< lane SCRIPT-3: RW + 0x218
	std::map<std::string, unsigned> m_unportedCommands;
	// RW obj+0x198 / +0x1A6: the movers' "pending position"
	Coord3D m_pendingPosition{ 0.0f, 0.0f, 0.0f };
	bool m_pendingValid = false;
	// lane SMOOTH-1: the logic frame of the last setPendingPosition. NOT hashed and never read by the simulation: the client's render snapshot matches
	// it against the snapshot's frame. Lane SMOOTH-2: Object::recordTransform now clears m_pendingValid as RW 0x62618F clears +0x1A6 (S-812 resolved), so
	// the stamp only guards an object whose transform was not recorded in the frame
	unsigned m_pendingFrame = 0;
	bool m_stateMachineMade = false;
	std::vector<std::string> m_locomotorNotes;
	// lane MODULES-3
	bool m_preventPlayerCommands = false; // RW + 0x3C5
	bool m_victimAutoAcquired = false;    // RW + 0x3C7 (lane APPROACHGIVEUP-1)
	int m_completedWaypoint = -1;         // RW + 0x13C (completedWaypoint above)
	bool m_fastCower = false;             // RW + 0x3C4
	bool m_allowedToChase = false;        // RW + 0x3C1 (isAllowedToChase above)
	unsigned m_minCowerTime = 0, m_maxCowerTime = 0;
	bool m_animalInterface = false, m_animalAfraidOfCastles = true; ///< lane CASTLEAREA-1 (see hasAnimalInterface)
	// lane GARRISON-2: the turret's data (the AI module's `Turret` block, the raw module data) and the turret (RW AI + 0x20C, made by the AI constructor RW 0x66ECFE)
	std::unique_ptr<TurretAIData> m_turretData;
	std::unique_ptr<TurretAI> m_turret;
};
