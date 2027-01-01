// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// How a ranged attack gets within reach: the Pursue and Approach states of the attack machines and the conditions that send the aim and fire states to them
// (ZH AIStates.cpp AIAttackPursueTargetState, AIAttackApproachTargetState, outOfWeaponRangeObject, wantToSquishTarget).
//
// Both games run them. The BFME2 1.06 functions have the same code with other field offsets (`BFME2` virtual addresses): the object machine 0x746D17, the position
// machine 0x7438C7, their conditions 0x743DD8 / 0x743EE5 / 0x743EFA / 0x73FDEB / 0x73FD98 and equal condition tables, Pursue 0x74D345 (onEnter), 0x7495A1 -> 0x74939E
// (update), 0x7495FD (onExit), Approach 0x74CD3A (onEnter), 0x74804E (computePath), 0x7488AF -> 0x748356 (update), 0x74894C (onExit).
//
// TARGET FACTS (`RW`: RotWK 2.01 game.dat virtual addresses, caveat S-001):
//   * the machine for an object target RW 0x7486FD (attack kind 3) defines Aim 0x66 first, so an attack starts by aiming: out of reach, the aim's condition sends it
//     on in the same frame. Aim: success Fire, failure exit. Fire 0x67: success Wait, failure Pursue. Wait 0x68: success Aim, failure exit. Pursue 0x64: Approach
//     either way. Approach 0x65: success Aim, failure exit. An IMMOBILE owner has a state that fails at once as its 0x64 (RW 0x8DB845) and no 0x65; a
//     PORTABLE_STRUCTURE that CAN_ATTACK has one that waits there (RW 0x8DB860) until its target is within reach (RW 0x7458EC);
//   * the conditions of its aim and fire states: out of reach -> Pursue (RW 0x7457DF); wants to crush the target -> Pursue (RW 0x745901); cannot attack -> exit
//     (RW 0x741798); a forced attack asks the last two in the other order (tables RW 0xC29DD4 / 0xC29E04). A HORDE_MEMBER with an AI has only the last
//     (0xC29DBC), before it with a turret "out of reach -> exit" (0xC29D98): its horde walks, not the member;
//   * the machine for a position target RW 0x7452CE (attack kind 4) has no Pursue: Aim 0x259 first, Fire 0x25A (failure Approach), Wait 0x25B, Approach 0x258; one
//     condition, the position out of reach (RW 0x741745) -> Approach. The port gives both machines the ids of the first;
//   * AIAttackPursueTargetState (vtable 0xC28D90): onEnter RW 0x74ECD9, computePath RW 0x746C69, update RW 0x74AF91 -> 0x74AD8E, onExit RW 0x74AFED. Only a turreted
//     attacker that can keep up with a target driving away from it pursues (RW 0x746058); every other goes on to Approach at once;
//   * AIAttackApproachTargetState (vtable 0xC28C70): onEnter RW 0x74E6CE, computePath RW 0x749A3E, update RW 0x74A29F -> 0x749D46, onExit RW 0x74A33C. The position
//     target's class (vtable 0xC28CD8: RW 0x74E9DD, 0x7499FF, 0x74A49B -> 0x74A3E2, 0x74A4EE) asks the same without the target's tests: one class here.
//
// NOT PORTED: the AI byte + 0x3CC (stands its ground like the status STAND_GROUND; written by no ported code), Object + 0x251 (charge ordered).

#pragma once

#include "GameLogic/AI/AIAttack.h"
#include "GameLogic/AI/AIMove.h"

class PathfindObject;
class Pathfinder;
struct PathfindLocomotorInfo;
struct WeaponTemplate;

// RW 0x744AAA: the attacker sees the target: no weapon, a MeleeWeapon, an attacker that is neither ATTACK_NEEDS_LINE_OF_SIGHT nor CAN_SHOOT_OVER_WALLS, or the line of
// sight filter (RW 0x6616AC)
bool AttackSeesTarget(const Object &source, const Object &victim, const WeaponTemplate *weapon);
// RW 0x744B25: the target (its horde, for a horde member) is inside another object
bool AttackTargetInsideContainer(const Object &victim);
// RW 0x792973 on the target's physics: flung through the air
bool AttackTargetFlung(Object &victim);

// RW 0x74616C (the attack's approach) and RW 0x745C6C (the ability's, the same body): a goal with no way to it gives way to the first point a path leads to, in
// steps of 20 back towards the unit, and from there back by AIData CastleSiegeStandBackDistance and the unit's bounding circle; both destination adjustments
// follow. False, `dest` untouched, when no step has a path or the unit would gain less than 20. A unit above the ground layer keeps the goal: true
bool AttackStepBackToReachable(Pathfinder &pf, PathfindObject &obj, const PathfindLocomotorInfo &loco, Coord3D *dest);

// The state conditions (AIStateCondition::test)
bool attackTargetOutOfReach(const AIState &state, std::uintptr_t);   // RW 0x7457DF
bool attackTargetWithinReach(const AIState &state, std::uintptr_t);  // RW 0x7458EC
bool attackPositionOutOfReach(const AIState &state, std::uintptr_t); // RW 0x741745
bool attackPositionWithinReach(const AIState &state, std::uintptr_t); // RW 0x741783
bool attackWantsToCrushTarget(const AIState &state, std::uintptr_t); // RW 0x745901

// The two states' common base: the internal move they derive from in the original, kept for the life of the state, whose path request is the state's own
class AIAttackMoveState : public AIState, public AIMovePathMaker
{
public:
	AIAttackMoveState(AIStateMachine &m, const char *name, AIAttackState *parent);
	void onTemporaryStateEnded() override; // RW 0x740C97

protected:
	AIMoveToState &move();
	// RW 0x74E967 / 0x74EF14 / 0x74EE06: the move starts towards the goal computePath left (+ 0x48 = 0 while it does)
	StateReturnType enterMove(bool adjustsAfter);
	// the turret that holds the current weapon shoots at what the mood finds while the unit still drives (RW 0x74A2FD / 0x74AF9E)
	void turretTargetWhileMoving();
	// RW 0x74616C .. the path request throttle both computePaths share: true to go on, `first` with no path yet
	bool pathRequestDue(bool &first);
	void crcMove(class StateHasher &hasher) const;
	void xferCommon(class Xfer &x);

	std::unique_ptr<AIMoveToState> m_move;
	AIAttackState *m_att;
	Coord3D m_prevVictimPos{ 0.0f, 0.0f, 0.0f }; ///< + 0x4C
	unsigned m_pathFrame = 0;                    ///< + 0x64 (Pursue + 0x58)
	bool m_initialApproach = true;               ///< + 0x6F (Pursue + 0x5F)
};

class AIAttackPursueState : public AIAttackMoveState
{
public:
	AIAttackPursueState(AIStateMachine &m, AIAttackState *parent);
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	bool computePath() override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

private:
	StateReturnType updateInternal();
};

class AIAttackApproachState : public AIAttackMoveState
{
public:
	AIAttackApproachState(AIStateMachine &m, AIAttackState *parent, bool follow);
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	bool computePath() override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

private:
	StateReturnType updateInternal();
	StateReturnType waitForTarget(unsigned seconds);
	// lane APPROACHGIVEUP-1: RW 0x749FB2 .. 0x74A0DF, the chase limit of an auto-acquired fleeing victim (true: the approach fails)
	bool chaseLimitExceeded(Object &source, Object &victim);
	// RW 0x6FB754 (Pathfinder::CanApproachToTarget) from the owner to `pos` with the current weapon, stopAtFirstMiss false
	bool canApproachVictim(const Coord3D &pos);

	bool m_follow;                               ///< + 0x6C
	Coord3D m_ownerPosition{ 0.0f, 0.0f, 0.0f }; ///< + 0x58: where the approach began
	bool m_stopIfInRange = false;                ///< + 0x6E
	bool m_waiting = false;                      ///< + 0x71
	unsigned m_waitFrame = 0;                    ///< + 0x68
};
