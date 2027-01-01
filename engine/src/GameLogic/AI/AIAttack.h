// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// The attack states of the AI (lane COMBAT-1): AIAttackState and the sub machine it runs (ZH AIStates.cpp AIAttackState / AttackStateMachine, B1 AttackStateMachineCtor.cpp),
// the horde attack machine of the horde object (B1 Rva001812B0AIHordeMachineCtor.cpp) and the dead state.
//
// TARGET FACTS (RotWK 2.01 `RW` and BFME2 1.06 `BFME2` virtual addresses; B1 = Open-BFME-1; the same rules in both games unless a line says otherwise):
//   * the attack sub machines (RW 0x7486FD object, 0x7452CE position / BFME2 0x746D17, 0x7438C7), their Pursue and Approach states and their conditions:
//     AIAttackApproach.h; the exit ids are 0x270E (success) and 0x270F (failure);
//   * AIAttackFireWeaponState (RW vtable 0xC27858): onEnter RW 0x74C258, update RW 0x74C4A7; AIWaitUntilFinishedFiringState (RW vtable 0xC27780): RW 0x7479B7 /
//     0x742CEF / 0x742D42 (BFME2 0x74133E / 0x741391, the last two); the decisions are WEAPON-1's WeaponWaitUntilFinishedFiring* and the current weapon's status;
//   * the ids of the unit's own machine: 10 / 11 choose the weapon (RW 0x747A3A / BFME2 0x746017) and go on to 50 attack object / 51 force attack object.
// DONOR: ZH AIStates.cpp AIAttackState (5358-5700), AIAttackAimAtTargetState (4904-5133), AIAttackFireWeaponState (5161-5330).
//
// WHAT IS INFERENCE / NOT PORTED (stop S-325): view blocking and attack area. The attack on a position (state 9, lane PLAY-2) is ZH's AIAttackState(follow false,
// object false, force false) (AIStates.cpp:710); its constructor row is not read.

#pragma once

#include "Common/GameEdition.h"
#include "GameLogic/AI/AIStateMachine.h"

#include <memory>

class Object;

// parent machine ids (B1)
enum
{
	// lane PLAY-2: privateAttackPosition RW 0x66DE02 enters state 9 (RW 0x66E02D) and tests it (RW 0x66DFB7); ZH AI_ATTACK_POSITION
	AI_ATTACK_POSITION = 9,
	AI_DEAD = 13,
	AI_CHOOSE_WEAPON_ATTACK_OBJECT = 10,       // RW 0x7538A2 (state 0xA, ctor RW 0x740CB3): the weapon choice, then 0x32
	AI_CHOOSE_WEAPON_FORCE_ATTACK_OBJECT = 11, // state 0xB: the same, then 0x33
	AI_ATTACK_OBJECT = 50,
	AI_FORCE_ATTACK_OBJECT = 51
};

// the sub machine's ids (B1 AttackStateMachineCtor.cpp) and the exits
enum AttackSubStateId
{
	ATTACK_PURSUE = 0x64,
	ATTACK_APPROACH = 0x65,
	ATTACK_AIM = 0x66,
	ATTACK_FIRE = 0x67,
	ATTACK_WAIT = 0x68,
	// the horde machine (B1 Rva001812B0AIHordeMachineCtor.cpp)
	HORDE_SQUISH = 0xC8,
	HORDE_APPROACH = 0xC9,
	HORDE_FIRE = 0xCA,
	HORDE_WAIT = 0xCB,
	HORDE_WAIT_PATH = 0xCC,
	HORDE_WAIT_AND_LEAVE = 0xCD, // RW 0x744F44: the ranged battalion that cannot go on finishes its shots, then the machine ends
	// lane PHYS-1: the per-unit melee machine (RW 0x744B71, AIAttackMelee.h)
	MELEE_APPROACH = 0xE1,
	MELEE_ENGAGE = 0xE2,
	MELEE_REACQUIRE = 0xE5,
	MELEE_AIM = 0xE6,
	MELEE_FIRE = 0xE7,
	MELEE_WAIT = 0xE8,
	MELEE_SQUISH = 0xE9,
	MACHINE_DONE_SUCCESS = 0x270E,
	MACHINE_DONE_FAILURE = 0x270F
};

enum AttackMachineKind
{
	ATTACK_MACHINE_NORMAL = 0,
	ATTACK_MACHINE_HORDE = 1
};

// ZH NotifyWeaponFiredInterface (lane GARRISON-2): what AIAttackFireWeaponState asks its owner (RW + 0x20 of the fire state; the turret's view RW 0xC7799C: slot 0
// notifyFired, 4 notifyNewVictimChosen, 8 isWeaponSlotOkToFire, 0xC isAttackingObject). AIAttackState and TurretAI implement it.
class AttackFireNotify
{
public:
	virtual ~AttackFireNotify() {}
	virtual void notifyFired() = 0;
	virtual void notifyNewVictimChosen(Object *victim) = 0;
	virtual bool isWeaponSlotOkToFire(int slot) const = 0;
	virtual bool isAttackingObject() const = 0;
	virtual const Coord3D *originalVictimPos() const { return nullptr; } // slot 0x10: a turret has none
};

// ZH AttackExitConditionsInterface (lane PLAY-4, the guard machine's exit conditions): AIAttackState::update ends with STATE_SUCCESS first thing when it says so
class AttackExitConditions
{
public:
	virtual ~AttackExitConditions() {}
	virtual bool shouldExit(const AIStateMachine &machine) const = 0;
};

// ZH AIAttackState: the parent state. It owns the attack sub machine and runs it every frame (the sub machine's sleeps are converted to continue).
class AIAttackState : public AIState, public AttackFireNotify
{
public:
	AIAttackState(AIStateMachine &m, bool follow, bool attackingObject, bool forceAttacking, const AttackExitConditions *exitConditions = nullptr);
	~AIAttackState() override;
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override; // lane SAVE-4c (AIAttackSnapshot.cpp)
	// RW 0x740ECD: !(slot 0x20 RW 0x742DD0: no machine -> false; the machine's current state (none: true) isIdle)
	bool isActive() const override;

	// ZH AIAttackState::notifyNewVictimChosen: the machine's goal moves to the new victim
	void notifyNewVictimChosen(Object *victim) override;
	bool isAttackingObject() const override { return m_isAttackingObject; }
	bool isWeaponSlotOkToFire(int) const override { return true; } // ZH AIAttackState: any slot
	bool isForceAttacking() const { return m_isForceAttacking; }
	bool follows() const { return m_follow; } ///< lane SAVE-4c: the constructor's `follow` (a holder that made the state makes it again at a load)
	AIStateMachine *attackMachine() const { return m_attackMachine.get(); }
	const Coord3D *originalVictimPos() const override { return &m_originalVictimPos; }
	void notifyFired() override { ++m_shotsFired; }
	unsigned shotsFired() const { return m_shotsFired; }
	// Edition rule (AGENTS.md): RotWK's update (RW 0x75110F .. 0x7511D7) frees a human player's unit from its group's speed near the target; BFME2 1.06's
	// (BFME2 0x74F758) has no such step
	static constexpr bool leavesGroupSpeedNearTarget(GameEdition edition) { return edition != GameEdition::BFME2_106; }
	// lane PHYS-1: the sub machine is the melee machine RW 0x744B71 (attack kind 2)
	bool usesMeleeMachine() const { return m_meleeMachine; }

	// lane SAVE-4c: the sub machine's kind (0 none, 1 the generic machine, 2 the melee machine RW 0x744B71, 3 / 4 the horde machine with its melee / ranged
	// states): a load makes the same machine again before it loads it (bookkeeping, not hashed: the machine's states say the same)
	enum AttackMachineMade
	{
		MADE_NONE = 0,
		MADE_GENERIC = 1,
		MADE_MELEE = 2,
		MADE_HORDE_MELEE = 3,
		MADE_HORDE_RANGED = 4,
		MADE_CHARGE = 5 // RW kind 8 (RW 0x74D02A), AIAttackCharge.h
	};

private:
	bool chooseWeapon();
	std::unique_ptr<AIStateMachine> createAttackMachine(Object *victim);
	std::unique_ptr<AIStateMachine> makeGenericAttackMachine();
	int m_machineMade = MADE_NONE;
	std::unique_ptr<AIStateMachine> m_attackMachine;
	KeptSubMachines<AIStateMachine> m_keptMachines; // review of #64: the attack machine dropped during its own update (see KeptSubMachines)
	bool m_follow, m_isAttackingObject, m_isForceAttacking;
	Coord3D m_originalVictimPos{ 0.0f, 0.0f, 0.0f };
	ObjectID m_victimTeam = 0;
	int m_lockedSlotOnEnter = -1;
	unsigned m_shotsFired = 0;
	bool m_weaponWasMelee = false; ///< RW + 0x48: the weapon chosen on entry is a MeleeWeapon; another kind restarts the state (RW 0x7514A2)
	bool m_meleeMachine = false;
	bool m_victimWasEnemyOnEnter = false; ///< ATKSTATE-1a: BFME2 + 0x49, the victim was an enemy at onEnter (BFME2 0x74B692 / 0x74B6E5)
	const AttackExitConditions *m_exitConditions = nullptr; ///< ZH m_attackParameters
};

// RW 0x740CB3 (vtable 0xC274A8; ids 0xA / 0xB of the unit's machine): the weapon for the goal object is chosen and the attack state follows
class AIChooseWeaponState : public AIState
{
public:
	explicit AIChooseWeaponState(AIStateMachine &m) : AIState(m, "AIChooseWeaponState") {}
	StateReturnType onEnter() override; // RW 0x747A3A
	StateReturnType update() override { return STATE_CONTINUE; } // RW 0x851E97
	void xfer(class Xfer &x) override { xferNoFields(x); }
};

// ZH AIDeadState: the unit is dead; it does nothing (the die modules finish the job)
class AIDeadState : public AIState
{
public:
	explicit AIDeadState(AIStateMachine &m) : AIState(m, "AIDeadState") {}
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void xfer(class Xfer &x) override { xferNoFields(x); }
};

// the sub machine's states (ZH AIStates.cpp; ids above)
class AIAttackAimState : public AIState
{
public:
	// `approachId`: the state a victim out of reach sends the melee machine to (0xE1); the generic machine's conditions do it (AIAttackApproach.h)
	AIAttackAimState(AIStateMachine &m, AIAttackState *parent, unsigned approachId = INVALID_STATE_ID);
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

private:
	StateReturnType aim(bool firstCall); // RW 0x75232F (lane AIMAIM-1)

	AIAttackState *m_att;
	unsigned m_approachId;
	bool m_setLocomotor = false;
	bool m_canTurnInPlace = false;
};

class AIAttackFireState : public AIState
{
public:
	// `notify`: the attack state, or the turret whose machine runs this state (TurretAI's FIRE, lane GARRISON-2)
	AIAttackFireState(AIStateMachine &m, AttackFireNotify *notify);
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void crc(class StateHasher &hasher) const override;
	void xfer(class Xfer &x) override;

private:
	void turnTowardsVictim(const Object &victim, const class WeaponTemplate &t);
	void continueWithNextVictim(const Object &victim, float range);

	AttackFireNotify *m_att;
	bool m_deferred = false; ///< a horde member on an odd frame waits one frame (RW 0x74C258)
};

class AIWaitUntilFinishedFiringState : public AIState
{
public:
	explicit AIWaitUntilFinishedFiringState(AIStateMachine &m) : AIState(m, "AIWaitUntilFinishedFiringState") {}
	StateReturnType onEnter() override;
	StateReturnType update() override;
	void onExit(StateExitType status) override;
	void xfer(class Xfer &x) override { xferNoFields(x); }
};

// the exact AIAttackApproachTargetState distance test the machines share: the victim is in the current weapon's range
bool AttackVictimInRange(const AIStateMachine &machine);

