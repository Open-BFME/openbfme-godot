// OpenBFME. GPL-3.0.
// See GameLogic/AI/AIAttack.h for the target facts and the donors.

#include "GameLogic/AI/AIAttack.h"
#include "GameLogic/AI/AIAttackApproach.h"
#include "GameLogic/AI/AIAttackCharge.h"
#include "GameLogic/AI/AIAttackMelee.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/AI/TurretAI.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include "Common/StateHash.h"
#include "Common/GameCommon.h"
#include "Common/Team.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWaypointPath.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"

namespace
{
const float kRelativeAngleThreshold = 0.035f; // ZH AIAttackAimAtTargetState: about 2 degrees

Object *victimOf(const AIStateMachine &m)
{
	return m.goalObject();
}

ObjectWeapons *weaponsOf(const AIStateMachine &m)
{
	return m.owner().getObject()->getWeapons();
}

// RW 0x44DDEC(0x4B) on the owner
bool isRunningDown(const Object &o)
{
	const int bit = CombatNames::statuses().runningDownFromBehind;
	return bit >= 0 && o.testStatus((unsigned)bit);
}

void setStatusBit(Object &o, int bit, bool on)
{
	o.setStatus((unsigned)bit, on);
}

bool victimGone(const Object *victim)
{
	return !victim || !CombatQueries::isAlive(*victim);
}

bool victimGoneOrFleeing(const Object *victim)
{
	static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP");
	return victimGone(victim) || victim->testStatus((unsigned)kFleeOffMap);
}

// RW 0x644FD0 (two SSE loops, the same as the movers use)
float normalizeAngle(float a)
{
	const float pi = 3.14159274f, twoPi = 6.28318548f;
	if (a > pi)
	{
		do
		{
			a = SimMath::subf32(a, twoPi);
		} while (a > pi);
	}
	if (-pi < a)
	{
		return a;
	}
	do
	{
		a = SimMath::addf32(a, twoPi);
	} while (-pi >= a);
	return a;
}

// RW 0x6939DF: the object is a horde member: with status HORDE_MEMBER (0x26) it has a container id (+ 0x78); without, its container exists and is a HORDE
// (template + 0x115 bit 0x20); its horde is then that container (RW 0x693A1A(0) / the id at + 0x78)
Object *hordeOf(Object &o)
{
	static const int kHordeMember = CombatNames::status("HORDE_MEMBER");
	static const int kHorde = CombatNames::kindOf("HORDE");
	Object *c = o.getContainedBy();
	if (o.testStatus((unsigned)kHordeMember))
	{
		return c;
	}
	return c && c->isKindOf((unsigned)kHorde) ? c : nullptr;
}

const char *const kStopAim =
	"[S-7175] AIAttackAimAtTargetState::updateInternal (RW 0x75232F, lane AIMAIM-1): an owner whose template sets FiringArc (+ 0x54C below 360.0, RW 0xBDC1F4) "
	"is not handled: RW 0x7523B7 .. 0x7523F6 (the victim inside the arc, RW 0x68FA3D, unless AI vslot 0x23C answers 2) and RW 0x752572 .. 0x7525D3 (AI vslot "
	"0x238, Object + 0x1C0) are not ported";

// RW 0x741798 (ZH AIStates.cpp cannotPossiblyAttackObject): the owner cannot attack at all (NO_ATTACK: the Citadel's members while they build, an ordered attack
// included), or not this victim (RW 0x68D6A6 with `userData` as the attack type and the AI's last command source). Without a victim, or with a dead one and a
// weapon that needs none (NoVictimNeeded): false
bool cannotPossiblyAttackObject(const AIState &state, std::uintptr_t userData)
{
	Object &obj = state.owner();
	Object *victim = state.machine().goalObject();
	if (!victim)
	{
		return false; // RW 0x7417D1 .. 0x7417D7
	}
	if (victim->isEffectivelyDead())
	{
		const ObjectWeapons *w = obj.getWeapons();
		const Weapon *cur = w ? w->currentWeapon() : nullptr;
		if (cur && cur->getTemplate() && cur->getTemplate()->m_noVictimNeeded)
		{
			return false; // RW 0x7417AF .. 0x7417CF
		}
	}
	return !CombatQueries::isAbleToAttack(obj) ||
	       !ObjectWeapons::possibleToAttack(obj, (unsigned)userData, victim, obj.getAIUpdateInterface()->lastCommandSource());
}

// team prototype + 0x216 (AttackCommonTarget), as AIHunt.cpp / AIGuard.cpp read it
bool teamAttacksCommonTarget(const Team *t)
{
	return t && t->getPrototype() && t->getPrototype()->getDict().getBool("teamAttackCommonTarget");
}

// lane GARRISON-2: RW 0x66243F / 0x6622C7 / 0x662317: the turret that holds the current weapon aims at the attack's target; false without one
bool aimTurret(AIUpdateInterface &a, const AIAttackState &att, Object *victim, const Coord3D &pos)
{
	TurretAI *t = a.turretForCurWeapon();
	if (!t)
	{
		return false;
	}
	if (att.isAttackingObject())
	{
		t->setTurretTargetObject(victim, att.isForceAttacking());
	}
	else
	{
		t->setTurretTargetPosition(&pos);
	}
	return true;
}
} // namespace

bool AttackVictimInRange(const AIStateMachine &machine)
{
	ObjectWeapons *w = weaponsOf(machine);
	Object *victim = victimOf(machine);
	if (!w)
	{
		return false;
	}
	if (victim)
	{
		return w->isWithinAttackRange(*victim);
	}
	return w->isWithinAttackRange(machine.goalPosition());
}

// ---------------------------------------------------------------------------------------------------------------------------------
// AIAttackState (ZH AIStates.cpp:5358)
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackState::AIAttackState(AIStateMachine &m, bool follow, bool attackingObject, bool forceAttacking, const AttackExitConditions *exitConditions)
	: AIState(m, "AIAttackState")
	, m_follow(follow)
	, m_isAttackingObject(attackingObject)
	, m_isForceAttacking(forceAttacking)
	, m_exitConditions(exitConditions)
{
}

AIAttackState::~AIAttackState() = default;

bool AIAttackState::chooseWeapon()
{
	Object *victim = machine().goalObject(); // RW 0x742D6A (an attack on a position has none: the order cleared the machine)
	if (m_isAttackingObject && !victim)
	{
		return false;
	}
	ObjectWeapons *w = owner().getWeapons();
	if (!w)
	{
		return false;
	}
	const bool found = w->chooseBestWeaponForTarget(victim, PREFER_TEMPLATE_DEFAULT, ai().lastCommandSource()); // RW 0x742D95: criteria 5 (lane DECOMP-1)
	w->updateWeaponStatusConditions(); // ZH Object::adjustModelConditionForWeaponStatus
	return found;
}

void AIAttackState::notifyNewVictimChosen(Object *victim)
{
	machine().setGoalObject(victim ? victim->getID() : (ObjectID)INVALID_ID);
	if (m_attackMachine)
	{
		m_attackMachine->setGoalObject(victim ? victim->getID() : (ObjectID)INVALID_ID);
	}
}

std::unique_ptr<AIStateMachine> AIAttackState::createAttackMachine(Object *victim)
{
	AIUpdateInterface &a = ai();
	std::unique_ptr<AIStateMachine> m;
	if (a.attackMachineKind() == ATTACK_MACHINE_HORDE)
	{
		bool melee = false;
		m = a.makeHordeAttackMachine(this, -1, &melee);
		if (m)
		{
			m_machineMade = melee ? MADE_HORDE_MELEE : MADE_HORDE_RANGED;
			return m;
		}
	}
	// Attack kind 8 of RW 0x74CED6 (RW 0x74D01B .. 0x74D02A: CanFireWhileCharging) makes the charge machine RW 0x74523F (AIAttackCharge.cpp)
	if (AttackUsesChargeMachine(owner()))
	{
		m_meleeMachine = false;
		m_machineMade = MADE_CHARGE;
		return makeChargeAttackMachine(a);
	}
	// lane PHYS-1: attack kind 2 of RW 0x74CED6 makes the melee machine RW 0x744B71 (AIAttackMelee.cpp); the weapon is already chosen
	m_meleeMachine = AttackUsesMeleeMachine(owner(), victim, m_isAttackingObject);
	if (m_meleeMachine)
	{
		m_machineMade = MADE_MELEE;
		return makeMeleeAttackMachine(a, this);
	}
	m_machineMade = MADE_GENERIC;
	return makeGenericAttackMachine();
}

// RW 0x7486FD (an object) / RW 0x7452CE (a position), see AIAttackApproach.h
std::unique_ptr<AIStateMachine> AIAttackState::makeGenericAttackMachine()
{
	struct FailState : AIState // RW 0x8DB845
	{
		explicit FailState(AIStateMachine &mm) : AIState(mm, "FailureState") {}
		StateReturnType onEnter() override { return STATE_FAILURE; }
		StateReturnType update() override { return STATE_FAILURE; }
		void xfer(Xfer &x) override { xferNoFields(x); }
	};
	struct WaitThereState : AIState // RW 0x8DB860
	{
		explicit WaitThereState(AIStateMachine &mm) : AIState(mm, "ContinueState") {}
		StateReturnType update() override { return STATE_CONTINUE; }
		void xfer(Xfer &x) override { xferNoFields(x); }
	};
	std::unique_ptr<AIStateMachine> m = std::make_unique<AIStateMachine>(ai(), "AIAttackMachine");
	Object &self = owner();
	const unsigned outOfReachId = m_isAttackingObject ? ATTACK_PURSUE : ATTACK_APPROACH;
	std::vector<AIStateCondition> conditions;
	if (!m_isAttackingObject)
	{
		conditions = { { &attackPositionOutOfReach, ATTACK_APPROACH, 0 } }; // RW 0xC29800
	}
	else if (self.testStatus((unsigned)CombatNames::statuses().hordeMember) && self.getAIUpdateInterface())
	{
		if (ai().turretForCurWeapon()) // RW 0xC29D98 / BFME2 0xC13738
		{
			conditions.push_back({ &attackTargetOutOfReach, MACHINE_DONE_FAILURE, ATTACK_CONTINUED });
		}
		conditions.push_back({ &cannotPossiblyAttackObject, MACHINE_DONE_FAILURE, ATTACK_CONTINUED }); // RW 0xC29DBC / BFME2 0xC1375C (userData = 2)
	}
	else if (m_isForceAttacking) // RW 0xC29E04 / BFME2 0xC137A4 (userData = 3)
	{
		conditions = { { &attackTargetOutOfReach, ATTACK_PURSUE, 0 }, { &cannotPossiblyAttackObject, MACHINE_DONE_FAILURE, ATTACK_CONTINUED | ATTACK_FORCED },
			{ &attackWantsToCrushTarget, ATTACK_PURSUE, 0 } };
	}
	else // RW 0xC29DD4 / BFME2 0xC13774 (userData = 2)
	{
		conditions = { { &attackTargetOutOfReach, ATTACK_PURSUE, 0 }, { &attackWantsToCrushTarget, ATTACK_PURSUE, 0 },
			{ &cannotPossiblyAttackObject, MACHINE_DONE_FAILURE, ATTACK_CONTINUED } };
	}
	m->defineState(ATTACK_AIM, std::make_unique<AIAttackAimState>(*m, this), ATTACK_FIRE, MACHINE_DONE_FAILURE, conditions); // the first: the default state
	m->defineState(ATTACK_FIRE, std::make_unique<AIAttackFireState>(*m, this), ATTACK_WAIT, outOfReachId, conditions);
	m->defineState(ATTACK_WAIT, std::make_unique<AIWaitUntilFinishedFiringState>(*m), ATTACK_AIM, MACHINE_DONE_FAILURE);
	static const int kPortable = CombatNames::kindOf("PORTABLE_STRUCTURE"), kCanAttack = CombatNames::kindOf("CAN_ATTACK");
	if (self.isKindOf((unsigned)CombatNames::kinds().immobile))
	{
		m->defineState(outOfReachId, std::make_unique<FailState>(*m), MACHINE_DONE_FAILURE, MACHINE_DONE_FAILURE);
	}
	else if (self.isKindOf((unsigned)kPortable) && self.isKindOf((unsigned)kCanAttack))
	{
		m->defineState(outOfReachId, std::make_unique<WaitThereState>(*m), MACHINE_DONE_FAILURE, MACHINE_DONE_FAILURE,
			{ { m_isAttackingObject ? &attackTargetWithinReach : &attackPositionWithinReach, ATTACK_AIM, 0 } }); // RW 0xC29D68 / 0xC297E8
	}
	else
	{
		if (m_isAttackingObject)
		{
			m->defineState(ATTACK_PURSUE, std::make_unique<AIAttackPursueState>(*m, this), ATTACK_APPROACH, ATTACK_APPROACH);
		}
		m->defineState(ATTACK_APPROACH, std::make_unique<AIAttackApproachState>(*m, this, m_follow), ATTACK_AIM, MACHINE_DONE_FAILURE);
	}
	return m;
}

namespace
{
// RW 0x74D182 .. 0x74D228 and RW 0x7514F7 .. 0x751599 (lane ATKSTATE-1a; BFME2 0x74FA79 .. 0x74FB2F): with the inner machine in its state 0xE4 the attack model
// conditions ATTACKING, ATTACKING_STRUCTURE and ATTACKING_POSITION are cleared; in any other state (or none) ATTACKING is set, ATTACKING_STRUCTURE when the
// victim is a STRUCTURE (KindOf bit 7) and ATTACKING_POSITION when `position`; neither of the last two is cleared here. INFERENCE (S-7164): the port's attack
// machines define no state 0xE4, so the clear branch is not reached
void setAttackModelConditions(Object &source, const AIStateMachine &inner, const Object *victim, bool position)
{
	static const int kAttacking = CombatNames::modelCondition("ATTACKING"), kAttackingStructure = CombatNames::modelCondition("ATTACKING_STRUCTURE"),
					 kAttackingPosition = CombatNames::modelCondition("ATTACKING_POSITION");
	const unsigned kInnerState0xE4 = 0xE4;
	if (inner.currentStateId() == kInnerState0xE4)
	{
		source.setModelConditionState(kAttacking, false);
		source.setModelConditionState(kAttackingStructure, false);
		source.setModelConditionState(kAttackingPosition, false);
		return;
	}
	source.setModelConditionState(kAttacking, true);
	if (victim && victim->isKindOf((unsigned)CombatNames::kinds().structure))
	{
		source.setModelConditionState(kAttackingStructure, true);
	}
	if (position)
	{
		source.setModelConditionState(kAttackingPosition, true);
	}
}
} // namespace

StateReturnType AIChooseWeaponState::onEnter()
{
	// RW 0x747A3A: a unit whose mood allows no attack (RW 0x664E18(2) bit 0) and one without a victim go on without a choice
	Object *victim = machine().goalObject();
	if ((ai().moodAdjustment(2) & 1u) == 0 || !victim)
	{
		return STATE_SUCCESS;
	}
	ObjectWeapons *w = owner().getWeapons();
	return w && w->chooseBestWeaponForTarget(victim, PREFER_TEMPLATE_DEFAULT, ai().lastCommandSource()) ? STATE_SUCCESS : STATE_FAILURE; // RW 0x68B619, criteria 5
}

// RW 0x74CED6
StateReturnType AIAttackState::onEnter()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	if ((a.moodAdjustment(2) & 1u) == 0 || (m_exitConditions && m_exitConditions->shouldExit(machine())))
	{
		return STATE_SUCCESS; // RW 0x74CF23
	}
	ObjectWeapons *w = source.getWeapons();
	if (!w || (w->isOutOfAmmo() && !source.isKindOf((unsigned)CombatNames::kinds().projectile)))
	{
		return STATE_FAILURE;
	}
	Object *victim = machine().goalObject();
	// lane PHYS-1: the weapon is chosen before the machine is made (the current weapon decides the attack kind)
	if (!chooseWeapon() || !w->currentWeapon())
	{
		return STATE_FAILURE;
	}
	Weapon *weapon = w->currentWeapon();
	const WeaponTemplate *weaponTemplate = weapon->getTemplate();
	m_weaponWasMelee = weaponTemplate && weaponTemplate->m_meleeWeapon; // + 0x48
	bool melee = false;
	if (m_isAttackingObject && victim)
	{
		melee = m_weaponWasMelee;
		static const int kHorde = CombatNames::kindOf("HORDE");
		if (victim->isKindOf((unsigned)kHorde))
		{
			victim = AI::adjustVictim(*victim, &source, true, 0); // RW 0x74CFA3: the member of the battalion this unit fights; the state's own goal stays the battalion
			a.setCurrentVictim(victim);
		}
	}
	if (source.isKindOf((unsigned)CombatNames::kinds().immobile))
	{
		melee = false; // RW 0x74CFC6
	}
	m_attackMachine = createAttackMachine(victim); // RW 0x74CBBD, for the attack kind of RW 0x74CFCA .. 0x74D050
	if (!m_attackMachine)
	{
		return STATE_FAILURE;
	}
	// ATKSTATE-1a: + 0x49 is cleared (RW 0x74D066), then for an attack on an object set to "the victim is an enemy" (RW 0x74D0B9); update's non-enemy drop
	// reads it (RW 0x7512C6)
	m_victimWasEnemyOnEnter = false;
	if (m_isAttackingObject)
	{
		if (victimGoneOrFleeing(victim))
		{
			a.notifyVictimIsDead(); // RW 0x74D0C3
			return STATE_FAILURE;
		}
		m_victimTeam = victim->getTeam() ? victim->getTeam()->getID() : 0u;
		m_attackMachine->setGoalObject(victim->getID());
		m_originalVictimPos = *victim->getPosition();
		m_victimWasEnemyOnEnter = source.getRelationship(*victim) == ENEMIES;
	}
	else
	{
		m_attackMachine->setGoalPosition(machine().goalPosition());
		m_originalVictimPos = machine().goalPosition();
	}
	setStatusBit(source, CombatNames::statuses().isAttacking, true); // RW 0x74D0F4: before the machine starts
	// lane PLAY-2: RW 0x74D0FC: the current weapon's shot limit is lifted (0x7FFFFFFF); the attack orders set their own limit after the state is entered
	weapon->setMaxShotCount(0x7FFFFFFF);
	if (weaponTemplate && weaponTemplate->m_continueAttackRange > 0.0f) // RW 0x74D106
	{
		static const int kIgnoringStealth = CombatNames::status("IGNORING_STEALTH");
		setStatusBit(source, kIgnoringStealth, true);
	}
	m_lockedSlotOnEnter = w->isCurWeaponLocked() ? w->curSlot() : -1;
	const StateReturnType ret = m_attackMachine->initDefaultState();
	if (ret == STATE_CONTINUE)
	{
		// a horde member with a melee weapon is "melee attacking" while it fights (B1 AIAttackMeleeEngageState): the horde's melee behaviour leaves it alone
		if (!m_meleeMachine && source.testStatus((unsigned)CombatNames::statuses().hordeMember) && w->currentWeapon() && w->currentWeapon()->getTemplate() &&
			w->currentWeapon()->getTemplate()->m_meleeWeapon)
		{
			setStatusBit(source, CombatNames::statuses().isMeleeAttacking, true);
		}
		setAttackModelConditions(source, *m_attackMachine, victim, !melee && !m_isAttackingObject); // RW 0x74D16E .. 0x74D228
	}
	else
	{
		setStatusBit(source, CombatNames::statuses().isAttacking, false); // RW 0x74D251
	}
	return ret;
}

// RW 0x75110F .. 0x7511D7: near its target (600, or its vision range when that is more) a human player's unit no longer keeps to its group's speed. Edition rule:
// BFME2 1.06's update (BFME2 0x74F758) starts with the exit conditions, without this step. The original clears the cap of the whole group (Object + 0x1A8); this
// port's groups end with their order (S-223), so it is the unit's own
static void leaveGroupSpeedNearTarget(Object &source, AIUpdateInterface &a, const Object *goal)
{
	static constexpr float kNear = 600.0f; // RW 0xBF24F8
	if (!AIAttackState::leavesGroupSpeedNearTarget(source.logic().edition()))
	{
		return;
	}
	const Player *player = source.getControllingPlayer();
	if (!player || player->getPlayerType() != PLAYER_HUMAN)
	{
		return;
	}
	Coord3D target;
	if (goal)
	{
		target = *goal->getPosition();
	}
	else if (source.testStatus((unsigned)CombatNames::statuses().isAttacking) && !a.currentVictim()) // RW 0x664CB3
	{
		target = a.stateMachine().goalPosition();
	}
	else
	{
		return;
	}
	const float vision = AIUpdateInterface::objectVisionRangeOf(source); // RW 0x68E43B
	const float reach = kNear > vision ? kNear : vision;
	const Coord3D &p = *source.getPosition();
	const float dx = SimMath::subf32(target.x, p.x), dy = SimMath::subf32(target.y, p.y), dz = SimMath::subf32(target.z, p.z);
	const float distSq = SimMath::addf32(SimMath::addf32(SimMath::mulf32(dz, dz), SimMath::mulf32(dy, dy)), SimMath::mulf32(dx, dx));
	Locomotor *loco = a.curLocomotor();
	if (loco && SimMath::mulf32(reach, reach) >= distSq)
	{
		loco->setTemporarySpeedCap(-1.0f);
	}
}

// RW 0x751387 .. 0x7513B7: the AI drops the target, its team too when it is the team's common one, and it hears the victim is dead
static void dropTarget(Object &source, AIUpdateInterface &a, const Object *victim)
{
	a.stateMachine().setGoalObject((ObjectID)INVALID_ID); // RW 0x6627F0
	if (Team *team = source.getTeam())
	{
		if (AIHuntState::teamTarget(*team, source.logic()) == victim)
		{
			team->setTeamTargetId(0);
		}
	}
	a.notifyVictimIsDead();
}

// RW 0x7510EC
StateReturnType AIAttackState::update()
{
	Object &source = owner();
	AIUpdateInterface &a = ai();
	Object *victim = machine().goalObject();
	leaveGroupSpeedNearTarget(source, a, victim);
	if (m_exitConditions && m_exitConditions->shouldExit(machine()))
	{
		return STATE_SUCCESS;
	}
	static const int kStoned = CombatNames::modelCondition("STONED"); // 129
	if (source.testModelCondition(kStoned))
	{
		return STATE_FAILURE;
	}
	if (victim && victim->testStatus((unsigned)CombatNames::statuses().unattackable))
	{
		machine().setGoalObject(INVALID_ID);
		return STATE_FAILURE;
	}
	if (a.leaveStructureForNearTarget()) // AI vslot 0x260: the goal is another object now, the next update attacks it
	{
		return STATE_CONTINUE;
	}
	ObjectWeapons *w = source.getWeapons();
	if (!w || !m_attackMachine)
	{
		return STATE_FAILURE;
	}
	if (w->isOutOfAmmo() && !source.isKindOf((unsigned)CombatNames::kinds().projectile))
	{
		return STATE_FAILURE;
	}
	if (m_isAttackingObject)
	{
		// RW 0x751272 .. 0x75128E, 0x751438 .. 0x751459, 0x7515C8 .. 0x7515DC: when the victim is null, effectively dead, or FLEE_OFF_MAP (status 0x32) the AI
		// hears the victim is dead (vslot 0x240); an ARMY_OF_DEAD succeeds, any other unit keeps driving its attack machine (so that a crush, a shot begun or the
		// search for another man ends as it should)
		static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP");
		static const int kArmyOfDead = CombatNames::kindOf("ARMY_OF_DEAD");
		if (victimGone(victim) || victim->testStatus((unsigned)kFleeOffMap))
		{
			a.notifyVictimIsDead();
			if (kArmyOfDead >= 0 && source.isKindOf((unsigned)kArmyOfDead))
			{
				return STATE_SUCCESS;
			}
			StateReturnType status;
			{
				KeptSubMachines<AIStateMachine>::Run run(m_keptMachines); // a FinishAttackOnceStarted shot or charge fire can exit this state re-entrantly
				status = m_attackMachine->updateStateMachine();
			}
			return status > STATE_CONTINUE ? STATE_CONTINUE : status;
		}
		// RW 0x7512C6 (BFME2 0x74F82A .. 0x74F8A7): a victim that is no enemy now, that was an enemy at onEnter (+ 0x49), on an attack whose AI's last command
		// source (AI vslot 0x23C) has bit 2 (CMD_FROM_AI), from an attacker that is not IS_MELEE_ATTACKING (status 0x1C), and that is no TREE (KindOf + 0x113
		// bit 6): the attack fails
		static const int kTree = CombatNames::kindOf("TREE");
		const bool isEnemy = source.getRelationship(*victim) == ENEMIES;
		if (!isEnemy && m_victimWasEnemyOnEnter && ((unsigned)a.lastCommandSource() & 2u) != 0 &&
			!source.testStatus((unsigned)CombatNames::statuses().isMeleeAttacking) && !victim->isKindOf((unsigned)kTree))
		{
			dropTarget(source, a, victim);
			return STATE_FAILURE;
		}
		a.setCurrentVictim(victim);
		// RW 0x751325 .. 0x751385: a victim whose team is not the one it had at onEnter (a capture, a defection) is attacked only while it is an enemy
		const ObjectID team = victim->getTeam() ? victim->getTeam()->getID() : 0u;
		if (team != m_victimTeam && !isEnemy)
		{
			dropTarget(source, a, victim);
			return STATE_FAILURE;
		}
		if (victim->getID() != m_attackMachine->goalObjectID())
		{
			m_attackMachine->setGoalObject(victim->getID());
		}
	}
	// RW 0x7513D1 .. 0x7513F3: its container blocks its shot (contain slot 0xC0)
	if (const Object *carrier = source.getContainedBy())
	{
		const ContainModuleInterface *contain = carrier->getContain();
		if (contain && contain->isPassengerShotBlocked(&source, victim))
		{
			return STATE_FAILURE;
		}
	}
	if (!chooseWeapon())
	{
		return STATE_FAILURE;
	}
	// RW 0x751408 .. 0x751482: the weapon was locked at onEnter and is another now: leave attack mode at once. Both games' own code makes one exception, by
	// this template name (the string RW 0xC2B138; BFME2 1.06's update has the same compare)
	if (m_lockedSlotOnEnter >= 0 && w->curSlot() != m_lockedSlotOnEnter && source.getTemplate()->getName() != "GondorTrebuchet")
	{
		return STATE_FAILURE;
	}
	// RW 0x751488 .. 0x751494: no current weapon, or it fired its shot limit (an attack on a position with a limit): the attack ends (ZH AIStates.cpp:5677 "we've
	// shot as many times as we are allowed to")
	if (!w->currentWeapon() || w->currentWeapon()->maxShotCount() <= 0)
	{
		return STATE_FAILURE;
	}
	// RW 0x75149A .. 0x7514DE: the weapon chosen now is of the other kind (melee / ranged) than the one the state was entered with: the attack starts over
	{
		const WeaponTemplate *t = w->currentWeapon()->getTemplate();
		if ((t && t->m_meleeWeapon) != m_weaponWasMelee)
		{
			onExit(EXIT_NORMAL);
			a.setCurrentVictim(victim);
			machine().setGoalObject(victim ? victim->getID() : (ObjectID)INVALID_ID);
			return onEnter();
		}
	}
	setAttackModelConditions(source, *m_attackMachine, machine().goalObject(), !m_isAttackingObject);
	// RW 0x75159E .. 0x7515C2: a machine without a current state (its last one ended) starts at its default state again
	if (!m_attackMachine->currentState() && m_attackMachine->initDefaultState() == STATE_FAILURE)
	{
		return STATE_FAILURE;
	}
	StateReturnType r;
	{
		KeptSubMachines<AIStateMachine>::Run run(m_keptMachines); // the shot can end this state inside the update (onExit below)
		r = m_attackMachine->updateStateMachine();
	}
	if (IS_STATE_SLEEP(r))
	{
		r = STATE_CONTINUE; // ZH CONVERT_SLEEP_TO_CONTINUE
	}
	return r;
}

void AIAttackState::onExit(StateExitType)
{
	m_keptMachines.drop(m_attackMachine); // halted, and kept while its update runs (review of #64)
	Object &obj = owner();
	const CombatNames::Status &st = CombatNames::statuses();
	setStatusBit(obj, st.isFiringWeapon, false);
	setStatusBit(obj, st.isAimingWeapon, false);
	setStatusBit(obj, st.isAttacking, false);
	static const int kIgnoringStealth = CombatNames::status("IGNORING_STEALTH"); // RW 0x74D29E
	setStatusBit(obj, kIgnoringStealth, false);
	setStatusBit(obj, st.isMeleeAttacking, false);
	AIUpdateInterface &a = ai();
	a.setCurrentVictim(nullptr);
	machine().setGoalObject(INVALID_ID);
	if (a.isDestroying())
	{
		return; // the drawable is gone: no model condition is touched
	}
	if (TurretAI *t = a.turret())
	{
		t->setTurretTargetObject(nullptr, false); // lane GARRISON-2: RW 0x74D25D -> 0x6622C7(turret 0, none) (ZH AIStates.cpp:5722)
	}
	// RW onExit (BFME2 0x74B889): the model conditions ATTACKING, ATTACKING_STRUCTURE and ATTACKING_POSITION (+ 0x110 bits 5 .. 7) are cleared
	obj.setModelConditionState(CombatNames::modelCondition("ATTACKING"), false);
	obj.setModelConditionState(CombatNames::modelCondition("ATTACKING_STRUCTURE"), false);
	obj.setModelConditionState(CombatNames::modelCondition("ATTACKING_POSITION"), false);
	if (ObjectWeapons *w = obj.getWeapons())
	{
		w->updateWeaponStatusConditions();
	}
}

void AIAttackState::crc(StateHasher &h) const
{
	h.addBool(m_attackMachine != nullptr);
	if (m_attackMachine)
	{
		m_attackMachine->crc(h);
		if (m_meleeMachine)
		{
			// the machine hashes only its current state; the retained ones (E5's retry timestamp, E2's wait, ...) are hashed here, in the machine's order (review r6)
			for (const unsigned id : { MELEE_APPROACH, MELEE_ENGAGE, MELEE_REACQUIRE, MELEE_AIM, MELEE_FIRE, MELEE_WAIT, MELEE_SQUISH })
			{
				h.addU32(id);
				m_attackMachine->findState(id)->crc(h);
			}
		}
	}
	h.addBool(m_follow);
	h.addBool(m_isAttackingObject);
	h.addBool(m_isForceAttacking);
	h.addFloat(m_originalVictimPos.x);
	h.addFloat(m_originalVictimPos.y);
	h.addFloat(m_originalVictimPos.z);
	h.addU32(m_victimTeam);
	h.addI32(m_lockedSlotOnEnter);
	h.addU32(m_shotsFired);
	h.addBool(m_meleeMachine);
	h.addBool(m_victimWasEnemyOnEnter);
	h.addBool(m_weaponWasMelee);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// Aim (ZH AIAttackAimAtTargetState, AIStates.cpp:4904)
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackAimState::AIAttackAimState(AIStateMachine &m, AIAttackState *parent, unsigned approachId)
	: AIState(m, "AIAttackAimAtTargetState")
	, m_att(parent)
	, m_approachId(approachId)
{
}

StateReturnType AIAttackAimState::onEnter()
{
	AIUpdateInterface &a = ai();
	ObjectWeapons *w = weaponsOf(machine());
	if (!w || !w->currentWeapon())
	{
		return STATE_FAILURE;
	}
	Locomotor *loco = a.curLocomotor();
	m_canTurnInPlace = loco ? loco->getTemplate().m_minSpeed == 0.0f : false;
	m_setLocomotor = false;
	Pathfinder &pf = a.world().pathfinder();
	pf.updateGoal(a.adapter(), owner().getPosition(), AIWorld::objectLayer(owner())); // RW 0x753317 -> 0x68B3BD: the shooter holds its place
	// lane GARRISON-2: RW 0x753295 aims the turret first (RW 0x7533C6 / 0x7533D8, which skip the next test)
	const bool turretAims = aimTurret(a, *m_att, victimOf(machine()), machine().goalPosition());
	// RW 0x753414 .. 0x753424: a melee weapon must reach already; INFERENCE: for a contained owner the container answers (RW 0x753340), not asked here
	if (!turretAims && w->currentWeapon()->getTemplate()->m_meleeWeapon && !owner().getContainedBy() && !AttackVictimInRange(machine()))
	{
		return STATE_FAILURE;
	}
	// lane MODCOMPAT-MOD1 (a pre-existing gap): RW 0x753426 .. 0x753433: an owner with RUNNING_DOWN_FROM_BEHIND (status 0x4B, RW 0x44DDEC) is done aiming at
	// once (STATE_SUCCESS), before IS_AIMING_WEAPON (0x19, RW 0x62684D) is set and the first turn (RW 0x75232F(1)) is made: a unit running a fleeing target
	// down strikes without turning to it
	if (isRunningDown(owner()))
	{
		return STATE_SUCCESS;
	}
	setStatusBit(owner(), CombatNames::statuses().isAimingWeapon, true);
	// lane AIMAIM-1: the FiringArc gates of RW 0x75232F are not ported (reported here, once per aim; no retail template sets FiringArc: S-1022)
	if (static_cast<const ThingTemplate *>(owner().getTemplate())->getFinalOverride()->findField("FiringArc"))
	{
		owner().logic().noteStop(kStopAim);
	}
	// lane AIMAIM-1: RW 0x753443 .. 0x753447: onEnter answers updateInternal(first call): the first turn is made at once
	return aim(true);
}

StateReturnType AIAttackAimState::update()
{
	// the melee machine only (S-787): the victim moved out of reach, walk again. RotWK's aim never does this itself (RW 0x75232F); the melee machine's
	// conditions are not ported and this test stands in for them. The generic machine has its own (AIAttackApproach.h)
	ObjectWeapons *w = weaponsOf(machine());
	Object *victim = victimOf(machine());
	if (m_approachId != INVALID_STATE_ID && w && w->hasAnyWeapon() && !(m_att->isAttackingObject() && victimGoneOrFleeing(victim)) && !AttackVictimInRange(machine()))
	{
		if (ai().isImmobile())
		{
			return STATE_FAILURE;
		}
		machine().setState(m_approachId);
		return STATE_CONTINUE;
	}
	return aim(false); // RW 0x753456
}

// RW 0x75232F AIAttackAimAtTargetState::updateInternal(firstCall) (lane AIMAIM-1; BFME2 1.06 the same rule, decomp AIAttackAimAtTargetStateUpdateInternal.cpp:196)
StateReturnType AIAttackAimState::aim(bool firstCall)
{
	AIUpdateInterface &a = ai();
	Object &self = owner();
	ObjectWeapons *w = weaponsOf(machine());
	// RW 0x752345 .. 0x75235D: no AI or no weapon (RW 0x68B4AF) -> FAILURE
	if (!w || !w->hasAnyWeapon())
	{
		return STATE_FAILURE;
	}
	Object *victim = victimOf(machine());
	const Weapon *weapon = w->currentWeapon(); // RW 0x68B58C(0)
	const WeaponTemplate *wt = weapon ? weapon->getTemplate() : nullptr;
	if (m_att->isAttackingObject())
	{
		// RW 0x752382 .. 0x7523B2: no victim, a dead one (+ 0x458 bit 0), a victim with status FLEE_OFF_MAP (0x32) or stealthed and undetected for the owner's
		// player (RW 0x694C0D) -> FAILURE
		static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP");
		static const int kIgnoringStealth = CombatNames::status("IGNORING_STEALTH");
		if (victimGone(victim) || victim->testStatus((unsigned)kFleeOffMap))
		{
			return STATE_FAILURE;
		}
		if (!self.testStatus((unsigned)kIgnoringStealth) && InvisibilityManager::isStealthedAndUndetected(*victim, self.getControllingPlayer()))
		{
			return STATE_FAILURE;
		}
	}
	// lane GARRISON-2: RW 0x7523F8 .. 0x752443: the turret that holds the current weapon aims (and fires: TurretAI's machine); a turret that turns keeps the
	// body in this state
	if (aimTurret(a, *m_att, victim, machine().goalPosition()) && a.turretTurnRate() != 0.0f)
	{
		return STATE_CONTINUE;
	}
	// RW 0x752448 .. 0x7524B0: the tolerance is the weapon's AcceptableAimDelta (+ 0x2C, 0 without a weapon), at least 0.035 (RW 0xC2A1BC), at least 0.3
	// (RW 0xBE29D4) for a DISABLED_HELD owner (Object + 0x1C8 bit 3); the turn rate is the current locomotor's (RW 0x5E372D), 0 without one
	float tolerance = wt ? wt->m_aimDelta : 0.0f;
	if (kRelativeAngleThreshold > tolerance)
	{
		tolerance = kRelativeAngleThreshold;
	}
	float turnRate = 0.0f;
	if (Locomotor *loco = a.curLocomotor())
	{
		turnRate = loco->getMaxTurnRate(a.locomotorHost());
	}
	if ((self.getDisabledMask() & 0x8u) != 0 && 0.3f > tolerance)
	{
		tolerance = 0.3f;
	}
	// lane MODCOMPAT-MOD1 (a pre-existing gap): RW 0x7524B5 .. 0x7524C1, before the turn (vslot 0x21C / 0x210): an owner with RUNNING_DOWN_FROM_BEHIND (status
	// 0x4B) succeeds without turning. The port turned it every frame: a horde member running a fleeing target down (the run-down RW 0x87631F orders it to
	// attack) took an angle goal each frame, which replaced the walk its horde's pass gave it (RW 0x877B69: a running-down member of a moving horde is driven
	// to its slot), so it stood with MOVING beside its marching horde until the leash took it (RW 0x877B4F)
	if (isRunningDown(self))
	{
		return STATE_SUCCESS;
	}
	// RW 0x7524C6 .. 0x752561: the point aimed at is the machine's goal position (machine + 0x24); on an object, a melee weapon (RW 0x441B59; RW 0x9188EB, the
	// other test, answers false) at a WALK_ON_TOP_OF_WALL (60) or BLOCKING_GATE (137) victim aims at the victim's "Ram" contact point (RW 0xC2A1C0; RW
	// 0x690BD2(caller position, mode 0, not preferred)); without one, a victim that is not a WALL_UPGRADE (150) is aimed at its position
	Coord3D target = machine().goalPosition();
	if (m_att->isAttackingObject())
	{
		static const int kWallTop = CombatNames::kindOf("WALK_ON_TOP_OF_WALL");
		static const int kBlockingGate = CombatNames::kindOf("BLOCKING_GATE");
		static const int kWallUpgrade = CombatNames::kindOf("WALL_UPGRADE");
		bool contact = false;
		if (wt && (victim->isKindOf((unsigned)kWallTop) || victim->isKindOf((unsigned)kBlockingGate)) && wt->m_meleeWeapon)
		{
			contact = ObjectGeometry::worldspaceBestContactPoint(*victim, *self.getPosition(), "Ram", 0, false, target);
		}
		if (!victim->isKindOf((unsigned)kWallUpgrade) && !contact)
		{
			target = *victim->getPosition();
		}
	}
	float relAngle = emotionRelAngle(self, target); // RW 0x4B3D8D
	// RW 0x7525D9 .. 0x752602: a weapon with an AimDirection (+ 0x30) above 0 aims that much off: normalizeAngle(rel - AimDirection) (RW 0x644FD0)
	if (wt && wt->m_aimDirection > 0.0f)
	{
		relAngle = normalizeAngle(SimMath::subf32(relAngle, wt->m_aimDirection));
	}
	// RW 0x752606 .. 0x752664: a unit that turns in place takes the goal angle (vslot 0x21C, its angle + rel, SSE) while the tolerance is below pi (RW 0xBDD388)
	// and the angle is above it or this is the first call; another walks at the point (vslot 0x210)
	const double absAngle = SimMath::absD((double)relAngle);
	if (m_canTurnInPlace)
	{
		if (3.14159274f > tolerance && ((double)tolerance < absAngle || firstCall))
		{
			a.setLocomotorGoalOrientation(SimMath::addf32(self.getOrientation(), relAngle));
			m_setLocomotor = true;
		}
	}
	else
	{
		a.setLocomotorGoalPositionExplicit(target);
	}
	// RW 0x75266A .. 0x752749: an owner INSIDE_GARRISON (0x3A) shoots with its horde's weapon when it is a horde member (RW 0x6939DF, the container id + 0x78),
	// else its own: no current weapon there, or the victim (the goal position) out of its range (RW 0x6CC653 / 0x6CC622, extra 0, min range checked) -> FAILURE
	static const int kInsideGarrison = CombatNames::status("INSIDE_GARRISON");
	if (self.testStatus((unsigned)kInsideGarrison))
	{
		Object *shooter = hordeOf(self);
		if (!shooter)
		{
			shooter = &self;
		}
		ObjectWeapons *sw = shooter->getWeapons();
		if (!sw || !sw->currentWeapon())
		{
			return STATE_FAILURE;
		}
		if (!(victim ? sw->isWithinAttackRange(*victim) : sw->isWithinAttackRange(machine().goalPosition())))
		{
			return STATE_FAILURE;
		}
	}
	// RW 0x7526CC .. 0x7526DD: RW 0x744B25(victim) fails the aim when the victim (its horde, for a member) has an AI container (+ 0x27C); a horde is in none,
	// and the port keeps no other container there: INFERENCE (S-7175), always passes
	if (firstCall)
	{
		return STATE_CONTINUE; // RW 0x7526E7
	}
	// RW 0x7526ED .. 0x752775: aimed when the angle is within the tolerance or within half the turn rate (RW 0xBD869C): then the victim's AI slot 0x204 (this
	// owner's id, 1) and slot 0x208 may hold the attacker (CONTINUE); INFERENCE (S-7175, as S-1106): every ported AI class answers no (RW 0x9188EB)
	if ((double)tolerance > absAngle || (double)SimMath::mulf32(turnRate, 0.5f) > absAngle)
	{
		return STATE_SUCCESS;
	}
	return STATE_CONTINUE;
}

void AIAttackAimState::onExit(StateExitType)
{
	if (ai().isDestroying())
	{
		return;
	}
	if (m_canTurnInPlace && m_setLocomotor)
	{
		ai().setLocomotorGoalNone();
	}
	setStatusBit(owner(), CombatNames::statuses().isAimingWeapon, false);
}

void AIAttackAimState::crc(StateHasher &h) const
{
	h.addBool(m_setLocomotor);
	h.addBool(m_canTurnInPlace);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// Fire (ZH AIAttackFireWeaponState; RW 0x74C258 / 0x74C4A7)
// ---------------------------------------------------------------------------------------------------------------------------------
AIAttackFireState::AIAttackFireState(AIStateMachine &m, AttackFireNotify *notify)
	: AIState(m, "AIAttackFireWeaponState")
	, m_att(notify)
{
}

// RW 0x74C258
StateReturnType AIAttackFireState::onEnter()
{
	static const int kEndFireState = CombatNames::status("END_FIRE_STATE"), kBloodthirsty = CombatNames::status("BLOODTHIRSTY");
	static const int kDissident = CombatNames::modelCondition("EMOTION_DISSIDENT");
	static const int kMine = CombatNames::kindOf("MINE"), kWebbed = CombatNames::kindOf("WEBBED"), kTree = CombatNames::kindOf("TREE"), kHorde = CombatNames::kindOf("HORDE");
	Object &obj = owner();
	AIUpdateInterface &a = ai();
	m_deferred = false;
	obj.setStatus((unsigned)kEndFireState, false);
	if ((a.moodAdjustment(2) & 1u) == 0) // RW 0x664E18(2)
	{
		return STATE_FAILURE;
	}
	Object *victim = victimOf(machine());
	if (victim)
	{
		// RW 0x74C2A7 .. 0x74C311: one's own object, unless bloodthirsty or dissident: the attack order is over
		if (!obj.testStatus((unsigned)kBloodthirsty) && !obj.testModelCondition(kDissident) && !victim->isKindOf((unsigned)kMine) && !victim->isKindOf((unsigned)kWebbed) &&
			!victim->isKindOf((unsigned)kTree) && victim->getControllingPlayer() == obj.getControllingPlayer())
		{
			a.stateMachine().setGoalObject((ObjectID)INVALID_ID); // RW 0x6627F0
			machine().setGoalObject((ObjectID)INVALID_ID);
			return STATE_FAILURE;
		}
		// RW 0x74C314 .. 0x74C340: a target flung through the air, or a battalion for an attacker that is none
		if (AttackTargetFlung(*victim) || (!obj.isKindOf((unsigned)kHorde) && victim->isKindOf((unsigned)kHorde)))
		{
			machine().setGoalObject((ObjectID)INVALID_ID);
			return STATE_FAILURE;
		}
	}
	ObjectWeapons *w = obj.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	const WeaponTemplate *t = weapon ? weapon->getTemplate() : nullptr;
	if (!t)
	{
		return STATE_FAILURE;
	}
	if (!obj.isKindOf((unsigned)CombatNames::kinds().immobile) && !t->m_canFireWhileMoving && !t->m_meleeWeapon && a.isMoving()) // RW 0x664485
	{
		return STATE_FAILURE;
	}
	if (victim)
	{
		Team *team = obj.getTeam(); // RW 0x74C392 .. 0x74C3B4: a team that attacks a common target and has none yet
		if (teamAttacksCommonTarget(team) && !AIHuntState::teamTarget(*team, obj.logic()))
		{
			AIHuntState::setTeamTarget(*team, victim, obj.logic()); // RW 0x79FDEA
		}
	}
	if (!AttackVictimInRange(machine()))
	{
		return STATE_FAILURE;
	}
	if (victim)
	{
		if (AttackTargetInsideContainer(*victim))
		{
			return STATE_FAILURE;
		}
		if (!a.world().adapterFor(*victim).isSignificantlyAboveTerrain() && a.isDoingGroundMovement() && !AttackSeesTarget(obj, *victim, t))
		{
			return STATE_FAILURE;
		}
	}
	if (w->weaponStatusWriteBack(*weapon) != WEAPON_READY_TO_FIRE) // RW 0x6CDCE7
	{
		return STATE_SUCCESS;
	}
	if (obj.testStatus((unsigned)CombatNames::statuses().hordeMember) && (a.frame() & 1u))
	{
		m_deferred = true; // a horde member on an odd frame starts one frame later
		return STATE_CONTINUE;
	}
	setStatusBit(obj, CombatNames::statuses().isFiringWeapon, true);
	w->preFireCurrentWeapon(victim, victim ? nullptr : &machine().goalPosition());
	if (t->m_noVictimNeeded && victim) // RW 0x74C484 .. 0x74C49B
	{
		machine().setGoalPosition(*victim->getPosition());
	}
	return STATE_CONTINUE;
}

// RW 0x74C56C .. 0x74C6A3: the body keeps turning onto the target through the wind-up at its locomotor's turn rate, unless a turret holds the weapon or any
// angle will do
void AIAttackFireState::turnTowardsVictim(const Object &victim, const WeaponTemplate &t)
{
	static const int kWallTop = CombatNames::kindOf("WALK_ON_TOP_OF_WALL"), kBlockingGate = CombatNames::kindOf("BLOCKING_GATE");
	Object &obj = owner();
	AIUpdateInterface &a = ai();
	Locomotor *loco = a.curLocomotor();
	if (!loco || a.turretForCurWeapon()) // RW 0x66243F
	{
		return;
	}
	Coord3D at = *victim.getPosition();
	if (t.m_meleeWeapon && (victim.isKindOf((unsigned)kWallTop) || victim.isKindOf((unsigned)kBlockingGate)))
	{
		ObjectGeometry::worldspaceBestContactPoint(victim, *obj.getPosition(), "Ram", 0, false, at);
	}
	if (t.m_aimDirection > 0.0f)
	{
		const float angle = SimMath::addf32(obj.getOrientation(), SimMath::pc24Sub(emotionRelAngle(obj, at), t.m_aimDirection));
		at = *obj.getPosition();
		at.x = SimMath::pc24Add(SimMath::pc24Mul(SimMath::cosDet(angle), 1000.0f), at.x); // RW 0xBD4388
		at.y = SimMath::pc24Add(SimMath::pc24Mul(SimMath::sinDet(angle), 1000.0f), at.y);
	}
	if (3.14159274f > t.m_aimDelta) // RW 0xBDD388
	{
		loco->turnTowardsPosition(a.locomotorHost(), at);
	}
}

// RW 0x74C78D .. 0x74C886: the shot of a ContinueAttackRange weapon left its victim dying: the closest other target of that player near the place of the first
void AIAttackFireState::continueWithNextVictim(const Object &victim, float range)
{
	static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP");
	if (!victim.isDestroyed() && !victim.isEffectivelyDead() && !victim.testStatus((unsigned)kFleeOffMap))
	{
		return;
	}
	const Coord3D *around = m_att->originalVictimPos();
	if (!around)
	{
		return;
	}
	const Object &self = owner();
	const Player *player = victim.getControllingPlayer();
	const CommandSourceType source = ai().lastCommandSource();
	PartitionFilterFn samePlayer([&](Object &o) { return o.getControllingPlayer() == player; });      // RW 0x660AFE
	PartitionFilterFn possible([&](Object &o) { return ObjectWeapons::possibleToAttack(self, ATTACK_NEW_TARGET, &o, source); }); // RW 0x660CA4 (the off-map filter: S-2480)
	if (Object *next = owner().logic().partition().getClosestObject(*around, range, FROM_CENTER_2D, { &samePlayer, &possible }))
	{
		machine().setGoalObject(next->getID());
		m_att->notifyNewVictimChosen(next);
	}
}

// RW 0x74C4A7
StateReturnType AIAttackFireState::update()
{
	static const int kFleeOffMap = CombatNames::status("FLEE_OFF_MAP"), kEndFireState = CombatNames::status("END_FIRE_STATE"),
		kIgnoringStealth = CombatNames::status("IGNORING_STEALTH");
	Object &obj = owner();
	Object *victim = victimOf(machine());
	ObjectWeapons *w = obj.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	const WeaponTemplate *t = weapon ? weapon->getTemplate() : nullptr;
	if (!t || obj.isEffectivelyDead() || obj.testStatus((unsigned)kEndFireState))
	{
		return STATE_FAILURE;
	}
	// RW 0x74C50F .. 0x74C52C: a NoVictimNeeded weapon without a victim, or with one that can move, fires at the place whatever became of the victim
	const bool positionShot = t->m_noVictimNeeded && (!victim || !victim->isKindOf((unsigned)CombatNames::kinds().immobile));
	if (!positionShot)
	{
		if (victim)
		{
			turnTowardsVictim(*victim, *t);
		}
		// RW 0x74C6A8 .. 0x74C6FB: the victim is gone: the state is over, unless the weapon finishes an attack once started
		if (m_att->isAttackingObject() && (!victim || victim->isEffectivelyDead() || victim->testStatus((unsigned)kFleeOffMap)) && !t->m_finishAttackOnceStarted)
		{
			machine().setGoalObject((ObjectID)INVALID_ID);
			return STATE_SUCCESS;
		}
	}
	if (m_deferred)
	{
		m_deferred = false;
		setStatusBit(obj, CombatNames::statuses().isFiringWeapon, true);
		w->preFireCurrentWeapon(victim, victim ? nullptr : &machine().goalPosition());
		return STATE_CONTINUE;
	}
	const int status = w->weaponStatusWriteBack(*weapon); // RW 0x6CDCE7
	if (status == WEAPON_PRE_ATTACK)
	{
		return STATE_CONTINUE;
	}
	if (status != WEAPON_READY_TO_FIRE || !m_att->isWeaponSlotOkToFire(w->curSlot()))
	{
		return STATE_FAILURE;
	}
	// the reach is not tested again once the wind-up started: whether the shot lands is decided by the weapon's delivery range gate (RW 0x6CC915)
	w->setFiringConditionForCurrentWeapon(); // RW 0x69036C: FIRING_x before the shot, so the launch bone is the attack pose
	if (m_att->isAttackingObject() && !positionShot)
	{
		// RW 0x0074C752..0x0074C768 -> Object::fireCurrentWeapon(Object*) (RW 0x0069200A..0x00692016 / BFME2 0x00691916..0x00691923):
		// when victim is NULL (even with FinishAttackOnceStarted), fireCurrentWeapon returns immediately without firing,
		// and AIAttackFireWeaponState::update still clears IGNORING_STEALTH, calls notifyFired(), and returns STATE_SUCCESS.
		if (victim)
		{
			w->fireCurrentWeapon(victim, nullptr);
		}
		obj.setStatus((unsigned)kIgnoringStealth, false);
		if (t->m_continueAttackRange > 0.0f && victim)
		{
			continueWithNextVictim(*victim, t->m_continueAttackRange);
		}
	}
	else
	{
		w->fireCurrentWeapon(nullptr, &machine().goalPosition()); // RW 0x6920AD
		obj.setStatus((unsigned)kIgnoringStealth, false);
	}
	m_att->notifyFired();
	return STATE_SUCCESS;
}

void AIAttackFireState::onExit(StateExitType)
{
	if (ai().isDestroying())
	{
		return; // the object is being deleted: its modules are going away
	}
	// lane ATKRESET-1: AIAttackFireWeaponState::onExit RW 0x74C8BE (vtable 0xC27858 slot 5; BFME2 0x74B08A identical, decomp
	// AIAttackFireWeaponStateOnExit.cpp): IS_FIRING_WEAPON (0x0D) and IGNORING_STEALTH (0x1B) are cleared, the current weapon's status is written back
	// (RW 0x6CDCE7); a swing cancelled before it landed (PRE_ATTACK) ends (+ 0x1C = 0) and the status is written back again; then END_FIRE_STATE (0x52)
	static const int kIgnoringStealth = CombatNames::status("IGNORING_STEALTH");
	static const int kEndFireState = CombatNames::status("END_FIRE_STATE");
	owner().setStatus((unsigned)CombatNames::statuses().isFiringWeapon, false);
	owner().setStatus((unsigned)kIgnoringStealth, false);
	ObjectWeapons *w = owner().getWeapons();
	if (Weapon *cur = w ? w->currentWeapon() : nullptr)
	{
		if (w->weaponStatusWriteBack(*cur) == WEAPON_PRE_ATTACK)
		{
			cur->setWhenPreAttackFinished(0);
			w->weaponStatusWriteBack(*cur);
		}
	}
	owner().setStatus((unsigned)kEndFireState, false);
}

void AIAttackFireState::crc(StateHasher &h) const
{
	h.addBool(m_deferred);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// WaitUntilFinishedFiring (RW 0x7479B7 / 0x742CEF / 0x742D42, decisions: WEAPON-1)
// ---------------------------------------------------------------------------------------------------------------------------------
StateReturnType AIWaitUntilFinishedFiringState::onEnter()
{
	Object &obj = owner();
	ObjectWeapons *w = obj.getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate())
	{
		return STATE_FAILURE;
	}
	const bool oddFrame = obj.testStatus((unsigned)CombatNames::statuses().hordeMember) && (ai().frame() & 1u);
	const WaitEnterResult r = WeaponWaitUntilFinishedFiringEnter(*weapon->getTemplate(), w->currentStatus(), oddFrame, ai().frame());
	if (r.lockWeapon)
	{
		w->setWeaponLock(w->curSlot(), LOCKED_TEMPORARILY);
	}
	if (r.setDisabled)
	{
		obj.setDisabled(8, r.disabledUntil);
	}
	return (StateReturnType)r.state;
}

StateReturnType AIWaitUntilFinishedFiringState::update()
{
	ObjectWeapons *w = owner().getWeapons();
	Weapon *weapon = w ? w->currentWeapon() : nullptr;
	if (!weapon || !weapon->getTemplate())
	{
		return STATE_FAILURE;
	}
	return (StateReturnType)WeaponWaitUntilFinishedFiringUpdate(*weapon->getTemplate(), w->currentStatus(), weapon->lastFireFrame(), ai().frame());
}

void AIWaitUntilFinishedFiringState::onExit(StateExitType)
{
	if (ai().isDestroying())
	{
		return;
	}
	if (ObjectWeapons *w = owner().getWeapons())
	{
		w->releaseWeaponLock(LOCKED_TEMPORARILY);
	}
}

// ---------------------------------------------------------------------------------------------------------------------------------
// AIDeadState (ZH AIStates.cpp:1476-1545): dying objects are never firing or moving; the DYING condition stays until the state exits
// ---------------------------------------------------------------------------------------------------------------------------------
StateReturnType AIDeadState::onEnter()
{
	Object &obj = owner();
	Object::ModelConditionBits clear{};
	const char *const names[] = { "USING_WEAPON_A", "USING_WEAPON_B", "USING_WEAPON_C", "USING_WEAPON_D", "USING_WEAPON_E", "FIRING_A", "FIRING_B", "FIRING_C", "FIRING_D",
		"FIRING_E", "BETWEEN_FIRING_SHOTS_A", "BETWEEN_FIRING_SHOTS_B", "BETWEEN_FIRING_SHOTS_C", "BETWEEN_FIRING_SHOTS_D", "BETWEEN_FIRING_SHOTS_E", "RELOADING_A",
		"RELOADING_B", "RELOADING_C", "RELOADING_D", "RELOADING_E", "PREATTACK_A", "PREATTACK_B", "PREATTACK_C", "PREATTACK_D", "PREATTACK_E", "FIRING_OR_PREATTACK_A",
		"FIRING_OR_PREATTACK_B", "FIRING_OR_PREATTACK_C", "FIRING_OR_PREATTACK_D", "FIRING_OR_PREATTACK_E", "FIRING_OR_RELOADING_A", "FIRING_OR_RELOADING_B",
		"FIRING_OR_RELOADING_C", "FIRING_OR_RELOADING_D", "FIRING_OR_RELOADING_E", "ATTACKING", "MOVING" };
	for (const char *n : names)
	{
		const int bit = CombatNames::modelCondition(n);
		clear[(size_t)bit >> 5] |= 1u << (bit & 31);
	}
	Object::ModelConditionBits set{};
	const int dying = CombatNames::modelCondition("DYING");
	set[(size_t)dying >> 5] |= 1u << (dying & 31);
	obj.clearAndSetModelConditionFlags(clear, set);
	obj.logic().scriptEngine().notifyOfObjectCreationOrDestruction(); // lane SKIRMISH-VALUE: RW 0x748A60 (the onEnter) .. 0x748AD1 -> RW 0x603300
	const CombatNames::Status &st = CombatNames::statuses();
	obj.setStatus((unsigned)st.isAttacking, false);
	obj.setStatus((unsigned)st.isFiringWeapon, false);
	obj.setStatus((unsigned)st.isAimingWeapon, false);
	obj.setStatus((unsigned)st.isMeleeAttacking, false);
	return STATE_CONTINUE;
}

StateReturnType AIDeadState::update()
{
	ai().setLocomotorGoalNone();
	return STATE_CONTINUE;
}

void AIDeadState::onExit(StateExitType)
{
	if (ai().isDestroying())
	{
		return;
	}
	owner().setModelConditionState(CombatNames::modelCondition("DYING"), false);
}

// lane AI-2: RW 0x740ECD (AIAttackState vtable RW 0xC2A1D8 slot 0x24) = !RW 0x742DD0 (slot 0x20)
bool AIAttackState::isActive() const
{
	if (!m_attackMachine)
	{
		return true; // RW 0x742DEA: slot 0x20 answers false
	}
	const AIState *cur = m_attackMachine->currentState();
	return cur ? !cur->isIdle() : false; // RW 0x742DE7: no current state -> slot 0x20 true
}
