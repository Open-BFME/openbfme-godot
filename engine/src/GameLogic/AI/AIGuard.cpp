// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
// See GameLogic/AI/AIGuard.h for the sources of every rule.

#include "GameLogic/AI/AIGuard.h"

#include "Common/GameCommon.h"
#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/WeaponState.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

namespace ModelCondition
{
int indexOf(const std::string &name);
}

namespace
{
const char *const kGuardFile = "AIGuard.cpp";

// lane AIDATA-1: the guard rows keep the AIData constructor's values when no aidata.ini names them (RW 0x6FFBEF), as retail's guard machine reads them
const GameLogicSettings &settingsOf(const Object &obj)
{
	return obj.logic().settings();
}

bool attackCommonTarget(const Team *t)
{
	return t && t->getPrototype() && t->getPrototype()->getDict().getBool("teamAttackCommonTarget");
}

float distSqr2D(const Coord3D &a, const Coord3D &b)
{
	const float dx = SimMath::subf32(a.x, b.x), dy = SimMath::subf32(a.y, b.y);
	return SimMath::addf32(SimMath::mulf32(dx, dx), SimMath::mulf32(dy, dy));
}

// lane TARGET-1: the guard's qualifiers of AI::findClosestEnemy (RW 0x949E2A .. 0x949E9C)
unsigned guardQualifiers(const Object &obj, const AIUpdateInterface &ai)
{
	static const int kNeedsLos = CombatNames::kindOf("ATTACK_NEEDS_LINE_OF_SIGHT");
	static const int kStandGround = CombatNames::status("STAND_GROUND");
	const GameLogicSettings &settings = obj.logic().settings();
	unsigned q = AI::CAN_ATTACK;
	if (settings.attackUsesLineOfSight && obj.isKindOf((unsigned)kNeedsLos))
	{
		q |= AI::CAN_SEE;
	}
	if (settings.attackIgnoreInsignificantBuildings)
	{
		q |= AI::IGNORE_INSIGNIFICANT_BUILDINGS;
	}
	if (ai.autoAcquireFlags() != 0)
	{
		q |= AI::ATTACK_BUILDINGS;
	}
	const Player *p = obj.getControllingPlayer();
	if (p && p->getPlayerType() == PLAYER_HUMAN)
	{
		q |= AI::UNFOGGED;
	}
	q |= AI::AUTO_ACQUIRE;
	if (obj.testStatus((unsigned)kStandGround))
	{
		q |= AI::WITHIN_ATTACK_RANGE;
	}
	if (p && p->getPlayerType() == PLAYER_COMPUTER) // RW 0x949E8C: + 0x5C == 1 (the player is not null-checked there)
	{
		q |= AI::COMPUTER_CREEPS;
	}
	return q;
}

// RW 0x691269 (Object::isAbleToAttack) in part, as AITacticalAI's canAttackAtAll (S-1301): weapons, not NO_ATTACK, UNDER_CONSTRUCTION or SOLD
bool ableToAttack(const Object &o)
{
	static const int sold = CombatNames::status("SOLD");
	return o.getWeapons() && !o.testStatus((unsigned)CombatNames::statuses().noAttack) && !o.isUnderConstruction() && !(sold >= 0 && o.testStatus((unsigned)sold));
}

AIGuardMachine &guardOf(AIState &s)
{
	return static_cast<AIGuardMachine &>(s.machine());
}

// RW 0x949994 (the condition of the return and idle states, -> AIGuardAttackAggressorState)
bool hasAttackedMeAndICanReturnFire(Object &obj)
{
	ActiveBody *body = dynamic_cast<ActiveBody *>(obj.getBodyModule());
	if (!body)
	{
		return false;
	}
	const ObjectID id = body->takeLastAttacker(); // body vslot 0x4C (RW 0x8C3A33)
	if (id == INVALID_ID)
	{
		return false;
	}
	Object *target = obj.logic().findObjectByID(id);
	if (!target || obj.getRelationship(*target) != ENEMIES || target->isEffectivelyDead())
	{
		return false;
	}
	ObjectWeapons *w = obj.getWeapons();
	return ableToAttack(obj) && w && w->canAttackObject(*target, CMD_FROM_AI, false); // RW 0x691269 / 0x68D6A6 (ObjectWeapons::canAttackObject stands in, as for the turret)
}

// ---- the guard machine's states ----------------------------------------------------------------------------------------------------------------

// RW vtable 0xC80830: AIGuardReturnState (an AIInternalMoveToState)
class GuardReturnState : public AIState
{
public:
	explicit GuardReturnState(AIStateMachine &m) : AIState(m, "AIGuardReturnState") {}
	// RW 0x94A571
	StateReturnType onEnter() override
	{
		Object &obj = owner();
		GameLogic &logic = obj.logic();
		m_nextReturnScanTime = logic.getFrame() + (unsigned)logic.random().getValue(0, (int)settingsOf(obj).guardEnemyReturnScanRate, kGuardFile, 0x371);
		AIGuardMachine &g = guardOf(*this);
		m_goal = g.guardPosition();
		// Coord3D::GetLengthEstimate (RW 0x4035AC) of the offset below 5.0 (RW 0xBDAE58): already there. INFERENCE (S-3802): the exact length stands for the
		// estimate (an estimate built from fabs maxima; only the 5.0 threshold reads it)
		const Coord3D &p = *obj.getPosition();
		const float dx = SimMath::subf32(p.x, m_goal.x), dy = SimMath::subf32(p.y, m_goal.y), dz = SimMath::subf32(p.z, m_goal.z);
		if (SimMath::length3d(dx, dy, dz) < 5.0)
		{
			return STATE_SUCCESS;
		}
		ai().mover().destroyPath();
		m_move = std::make_unique<AIMoveToState>(ai().mover(), m_goal, true); // setAdjustsDestination(true)
		m_move->setFinalAngle(g.guardAngle());                                // the machine's goal angle (+ 0x64)
		return m_move->onEnter();
	}
	// RW 0x94A69E
	StateReturnType update() override
	{
		Object &obj = owner();
		if (SimMath::subf32(ai().mover().locomotorDistanceToGoal(), AIGuardMachine::getStdGuardRange(obj)) < 0.0f)
		{
			const unsigned now = obj.logic().getFrame();
			if (now >= m_nextReturnScanTime)
			{
				m_nextReturnScanTime = now + settingsOf(obj).guardEnemyReturnScanRate;
				if (guardOf(*this).lookForInnerTarget())
				{
					return STATE_FAILURE; // -> the inner state
				}
			}
		}
		return m_move ? m_move->update() : STATE_FAILURE;
	}
	void onExit(StateExitType) override
	{
		if (m_move)
		{
			m_move->onExit();
			m_move.reset();
		}
	}
	void onTemporaryStateEnded() override
	{
		if (m_move)
		{
			m_move->clearWaitingForPath();
		}
	}
	unsigned conditionTransition() override { return hasAttackedMeAndICanReturnFire(owner()) ? (unsigned)AI_GUARD_ATTACK_AGGRESSOR : INVALID_STATE_ID; }
	void crc(StateHasher &h) const override
	{
		h.addU32(m_nextReturnScanTime);
		h.addFloat(m_goal.x);
		h.addFloat(m_goal.y);
		h.addBool(m_move != nullptr);
	}
	// lane SAVE-4c: AIGuardReturnState::xfer RW 0x6DCE1C is (1, 1) with its move; OpenBFME layout (S-4220): the scan frame, the goal, the move
	void xfer(Xfer &x) override
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		x.xferUnsignedInt(&m_nextReturnScanTime);
		AIXfer::coord(x, m_goal);
		xferMove(x, ai().mover(), m_move);
	}

private:
	std::unique_ptr<AIMoveToState> m_move;
	Coord3D m_goal{ 0.0f, 0.0f, 0.0f };
	unsigned m_nextReturnScanTime = 0; // + 0x4C
};

// RW vtable 0xC806D0: AIGuardIdleState
class GuardIdleState : public AIState
{
public:
	explicit GuardIdleState(AIStateMachine &m) : AIState(m, "AIGuardIdleState") {}
	// RW 0x949630
	StateReturnType onEnter() override
	{
		Object &obj = owner();
		GameLogic &logic = obj.logic();
		m_nextEnemyScanTime = logic.getFrame() + (unsigned)logic.random().getValue(0, (int)settingsOf(obj).guardEnemyScanRate, kGuardFile, 0x3F5);
		return STATE_CONTINUE;
	}
	// RW 0x94A70A (the guarded object's / team's move test has nothing to test for a LOCATION guard; the crate: none in the port)
	StateReturnType update() override
	{
		Object &obj = owner();
		const unsigned now = obj.logic().getFrame();
		if (now < m_nextEnemyScanTime)
		{
			return STATE_SLEEP(m_nextEnemyScanTime - now);
		}
		m_nextEnemyScanTime = now + settingsOf(obj).guardEnemyScanRate;
		if (guardOf(*this).lookForInnerTarget())
		{
			return STATE_SUCCESS; // -> the inner state
		}
		return STATE_SLEEP(m_nextEnemyScanTime - now);
	}
	bool isIdle() const override { return true; } // RW 0x8BD372
	unsigned conditionTransition() override { return hasAttackedMeAndICanReturnFire(owner()) ? (unsigned)AI_GUARD_ATTACK_AGGRESSOR : INVALID_STATE_ID; }
	void crc(StateHasher &h) const override { h.addU32(m_nextEnemyScanTime); }
	void xfer(Xfer &x) override // lane SAVE-4c
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		x.xferUnsignedInt(&m_nextEnemyScanTime);
	}

private:
	unsigned m_nextEnemyScanTime = 0; // + 0x20
};

// the attack the inner, outer and aggressor states run (ZH: new AIAttackState(machine, follow, true, false, &exitConditions))
class GuardAttackHolder
{
protected:
	void startAttack(AIStateMachine &m, bool follow, Object &nemesis)
	{
		m_attack = std::make_unique<AIAttackState>(m, follow, true, false, &m_exit);
		m.setGoalObject(nemesis.getID());
	}
	void stopAttack(StateExitType status)
	{
		if (m_attack)
		{
			m_attack->onExit(status);
			m_attack.reset();
		}
	}
	void crcAttack(StateHasher &h) const
	{
		h.addU32((std::uint32_t)m_exit.conditions);
		h.addFloat(m_exit.center.x);
		h.addFloat(m_exit.center.y);
		h.addFloat(m_exit.radiusSqr);
		h.addU32(m_exit.attackGiveUpFrame);
		h.addBool(m_attack != nullptr);
		if (m_attack)
		{
			m_attack->crc(h);
		}
	}
	// lane SAVE-4c: the exit conditions, then the attack (made again with its `follow` and these conditions, then loaded)
	void xferAttack(Xfer &x, AIStateMachine &m)
	{
		x.xferInt(&m_exit.conditions);
		if (x.isLoading() && (m_exit.conditions & ~7))
		{
			throw XferException("ai guard: the exit conditions 0x" + std::to_string(m_exit.conditions) + " hold bits beyond ExitIfOutsideRadius | ExpiredDuration | NoUnitFound");
		}
		AIXfer::coord(x, m_exit.center);
		x.xferReal(&m_exit.radiusSqr);
		x.xferUnsignedInt(&m_exit.attackGiveUpFrame);
		bool has = m_attack != nullptr;
		bool follow = m_attack ? m_attack->follows() : false;
		x.xferBool(&has);
		x.xferBool(&follow);
		if (!x.isLoading())
		{
			if (m_attack)
			{
				m_attack->xfer(x);
			}
			return;
		}
		std::unique_ptr<AIAttackState> loaded; // made and loaded complete, then attached
		if (has)
		{
			loaded = std::make_unique<AIAttackState>(m, follow, true, false, &m_exit);
			loaded->xfer(x);
		}
		m_attack = std::move(loaded);
	}
	GuardExitConditions m_exit;             // + 0x20
	std::unique_ptr<AIAttackState> m_attack; // + 0x3C
};

// RW vtable 0xC80780: AIGuardInnerState
class GuardInnerState : public AIState, private GuardAttackHolder
{
public:
	explicit GuardInnerState(AIStateMachine &m) : AIState(m, "AIGuardInnerState") {}
	// RW 0x94A048
	StateReturnType onEnter() override
	{
		AIGuardMachine &g = guardOf(*this);
		Object &obj = owner();
		Object *nemesis = obj.logic().findObjectByID(g.nemesis());
		if (!nemesis)
		{
			return STATE_SUCCESS;
		}
		// RW 0x94A05E .. 0x94A09E: the guarded object's position (S-3802: not ported), else the guarded team's centre (RW 0x7A1EEE -> RW 0x7A0ECD), else
		// the position to guard (+ 0x48); lane BFME2CAMP1 (review): guardedSpot
		m_exit.center = g.guardedSpot();
		const float range = AIGuardMachine::getStdGuardRange(obj);
		m_exit.radiusSqr = SimMath::mulf32(range, range);
		if (const TriggerArea *area = g.areaToGuard())
		{
			// lane BFME2CAMP1, RW 0x94A0F5 .. 0x94A120: an area guard's radius is the polygon's (squared, x87 rounded to a float) around its centre (RW 0x6E4CA7)
			const float r = ScriptConditions::triggerRadius(*area);
			m_exit.radiusSqr = SimMath::mulf32(r, r);
			m_exit.center = ScriptConditions::triggerCenter(obj.logic(), *area);
		}
		m_exit.conditions = GuardExitConditions::ATTACK_ExitIfOutsideRadius | GuardExitConditions::ATTACK_ExitIfNoUnitFound;
		startAttack(machine(), false, *nemesis);
		m_deadline = obj.logic().getFrame() + 3u * (unsigned)LOGICFRAMES_PER_SECOND;
		const StateReturnType r = m_attack->onEnter();
		return r == STATE_CONTINUE ? STATE_CONTINUE : STATE_SUCCESS;
	}
	// RW 0x94A183
	StateReturnType update() override
	{
		if (!m_attack)
		{
			return STATE_SUCCESS;
		}
		const StateReturnType ret = m_attack->update();
		Object &obj = owner();
		Object *goal = machine().goalObject();
		if (!goal || goal->isEffectivelyDead()) // RW: the goal gone or its + 0x438 bit 0 (the dead flag) set
		{
			if (guardOf(*this).lookForInnerTarget())
			{
				onExit(EXIT_NORMAL);
				return onEnter();
			}
		}
		if (goal && goal->isKindOf((unsigned)CombatNames::kinds().structure) && obj.logic().getFrame() >= m_deadline)
		{
			// RW: once a second against a STRUCTURE (template + 0x108 & 0x80) while the current weapon's status is not 4 (computeStatus RW 0x6CAxxx)
			const ObjectWeapons *w = obj.getWeapons();
			if (w && w->currentStatus() != WEAPON_PRE_ATTACK)
			{
				m_deadline = obj.logic().getFrame() + (unsigned)LOGICFRAMES_PER_SECOND;
				if (guardOf(*this).lookForInnerTarget())
				{
					onExit(EXIT_NORMAL);
					return onEnter();
				}
			}
		}
		return ret;
	}
	// RW 0x949575 (= the aggressor's RW 0x942C87 body in BFME2): the attack ends, the team target is cleared
	void onExit(StateExitType status) override
	{
		stopAttack(status);
		if (Team *t = owner().getTeam())
		{
			t->setTeamTargetId(0);
		}
	}
	void crc(StateHasher &h) const override
	{
		crcAttack(h);
		h.addU32(m_deadline);
	}
	void xfer(Xfer &x) override // lane SAVE-4c: AIGuardInnerState::xfer RW 0x949575 is (1, 2) (its attack and a u32); OpenBFME layout (S-4220)
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		xferAttack(x, machine());
		x.xferUnsignedInt(&m_deadline);
	}

private:
	unsigned m_deadline = 0; // + 0x44
};

// RW vtable 0xC807D8: AIGuardOuterState
class GuardOuterState : public AIState, private GuardAttackHolder
{
public:
	explicit GuardOuterState(AIStateMachine &m) : AIState(m, "AIGuardOuterState") {}
	// RW 0x94A29F
	StateReturnType onEnter() override
	{
		AIGuardMachine &g = guardOf(*this);
		if (g.guardMode() == GUARDMODE_GUARD_WITHOUT_PURSUIT)
		{
			return STATE_SUCCESS; // no pursuit outside the guard area
		}
		Object &obj = owner();
		GameLogic &logic = obj.logic();
		Object *nemesis = logic.findObjectByID(g.nemesis());
		if (!nemesis)
		{
			return STATE_SUCCESS;
		}
		// lane WALLMELEE-1, RW 0x94A29F: off the ground layer (RW 0x68BBE0) the owner pursues only a nemesis it can hit from where it stands (RW 0x6FF7FA)
		if (AIWorld::objectLayer(obj) != LAYER_GROUND && !AI::canAttackFromHere(obj, *nemesis))
		{
			return STATE_SUCCESS; // -1
		}
		const float range = AIGuardMachine::getAdjustedVisionRange(obj); // OWNERTYPE | MOOD
		m_exit.center = g.guardedSpot(); // RW 0x94A2B5 ..: the guarded object, else the team's centre, else + 0x48 (as the inner state; lane BFME2CAMP1 review)
		if (const TriggerArea *area = g.areaToGuard())
		{
			m_exit.center = g.areaGuardCenter(*area); // lane BFME2CAMP1, RW 0x94A35A: + 0x60 ? + 0x54 : the polygon's centre (the range stays the vision range)
		}
		m_exit.radiusSqr = SimMath::mulf32(range, range);
		m_exit.attackGiveUpFrame = logic.getFrame() + settingsOf(obj).guardChaseUnitsFrames;
		m_exit.conditions = GuardExitConditions::ATTACK_ExitIfExpiredDuration | GuardExitConditions::ATTACK_ExitIfOutsideRadius |
			GuardExitConditions::ATTACK_ExitIfNoUnitFound;
		startAttack(machine(), false, *nemesis);
		const StateReturnType r = m_attack->onEnter();
		return r == STATE_CONTINUE ? STATE_CONTINUE : STATE_SUCCESS;
	}
	// RW 0x94A407
	StateReturnType update() override
	{
		if (!m_attack)
		{
			return STATE_SUCCESS;
		}
		const StateReturnType r = m_attack->update();
		// lane WALLMELEE-1, RW 0x94A407 after the inner update: off the ground layer the attack ends once the victim (the machine's goal, RW 0x8DBACE) is out of
		// reach from where the owner stands (RW 0x6FF7FA)
		Object &obj = owner();
		Object *victim = machine().goalObject();
		if (victim && AIWorld::objectLayer(obj) != LAYER_GROUND && !AI::canAttackFromHere(obj, *victim))
		{
			return STATE_SUCCESS; // -1
		}
		return r;
	}
	// RW 0x9495C4
	void onExit(StateExitType status) override { stopAttack(status); }
	void crc(StateHasher &h) const override { crcAttack(h); }
	void xfer(Xfer &x) override // lane SAVE-4c (OpenBFME layout, S-4220)
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		xferAttack(x, machine());
	}
};

// RW vtable 0xC2DE48 (AIPickUpCrateState): the port's AI makes no crates (AI + 0x238), so the state has nothing to pick up
class GuardPickUpCrateState : public AIState
{
public:
	explicit GuardPickUpCrateState(AIStateMachine &m) : AIState(m, "AIPickUpCrateState") {}
	StateReturnType onEnter() override { return STATE_SUCCESS; }
	StateReturnType update() override { return STATE_SUCCESS; }
	void xfer(Xfer &x) override { xferNoFields(x); }
};

// AIGuardAttackAggressorState (RW 0x94A805 onEnter, 0x94A8E8 update)
class GuardAttackAggressorState : public AIState, private GuardAttackHolder
{
public:
	explicit GuardAttackAggressorState(AIStateMachine &m) : AIState(m, "AIGuardAttackAggressorState") {}
	StateReturnType onEnter() override
	{
		Object &obj = owner();
		GameLogic &logic = obj.logic();
		AIGuardMachine &g = guardOf(*this);
		if (const ActiveBody *body = dynamic_cast<const ActiveBody *>(obj.getBodyModule()))
		{
			if (body->lastDamager() != INVALID_ID) // the body's last damage record's source (vslot 15 + 8)
			{
				g.setNemesis(body->lastDamager());
			}
		}
		Object *nemesis = logic.findObjectByID(g.nemesis());
		if (!nemesis)
		{
			return STATE_SUCCESS;
		}
		m_exit.attackGiveUpFrame = logic.getFrame() + settingsOf(obj).guardChaseUnitsFrames;
		m_exit.conditions = GuardExitConditions::ATTACK_ExitIfExpiredDuration | GuardExitConditions::ATTACK_ExitIfNoUnitFound;
		startAttack(machine(), true, *nemesis);
		const StateReturnType r = m_attack->onEnter();
		return r == STATE_CONTINUE ? STATE_CONTINUE : STATE_SUCCESS;
	}
	StateReturnType update() override { return m_attack ? m_attack->update() : STATE_SUCCESS; }
	void onExit(StateExitType status) override
	{
		stopAttack(status);
		if (Team *t = owner().getTeam())
		{
			t->setTeamTargetId(0);
		}
	}
	void crc(StateHasher &h) const override { crcAttack(h); }
	void xfer(Xfer &x) override // lane SAVE-4c (OpenBFME layout, S-4220)
	{
		XferVersion v{ 1, 1 };
		x.xferVersion(v);
		xferAttack(x, machine());
	}
};
} // namespace

const char *guardStopLine()
{
	return "[S-3802] AI guard (RW 0x662A21 -> state 16, the guard machine RW 0x949A10): ported for the LOCATION guard of the stances and (lane BFME2CAMP1) the AREA "
		   "and TEAM and OBJECT guards of the scripts; not ported: the object guard's GuardingHelper bookkeeping (S-141), the turret's target in lookForInnerTarget, the AI + 0x3CD layer flag, AI crates (lane WALLMELEE-1: the outer state's layer test, "
		   "RW 0x68BBE0 / 0x6FF7FA, is ported), the inner state's restart flag (lane TARGET-1: TheAI's closest enemy is RotWK's search, AIClosestEnemy.h)";
}

// RW 0x9497F0
bool GuardExitConditions::shouldExit(const AIStateMachine &machine) const
{
	const Object *goal = machine.goalObject();
	if (!goal)
	{
		return (conditions & ATTACK_ExitIfNoUnitFound) != 0;
	}
	if ((conditions & ATTACK_ExitIfExpiredDuration) && goal->logic().getFrame() >= attackGiveUpFrame)
	{
		return true;
	}
	if (conditions & ATTACK_ExitIfOutsideRadius)
	{
		// RW: a HORDE_MEMBER (status 0x26) goal whose container (+ 0x274) is a HORDE (+ 0x115 & 0x20) is measured by its horde
		if (goal->testStatus((unsigned)CombatNames::statuses().hordeMember))
		{
			if (const Object *horde = goal->getHordeObject(false))
			{
				goal = horde;
			}
		}
		if (distSqr2D(*goal->getPosition(), center) > radiusSqr) // the planar distance RW 0x6C97E8 (as RW 0x2C97E8 in BFME2)
		{
			return true;
		}
	}
	return false;
}

AIGuardMachine::AIGuardMachine(AIUpdateInterface &ai)
	: AIStateMachine(ai, "AIGuardMachine")
{
	// RW 0x949A10: the first state defined is the default
	defineState(AI_GUARD_RETURN, std::make_unique<GuardReturnState>(*this), AI_GUARD_IDLE, AI_GUARD_INNER);
	defineState(AI_GUARD_IDLE, std::make_unique<GuardIdleState>(*this), AI_GUARD_INNER, AI_GUARD_RETURN);
	defineState(AI_GUARD_INNER, std::make_unique<GuardInnerState>(*this), AI_GUARD_OUTER, AI_GUARD_OUTER);
	defineState(AI_GUARD_OUTER, std::make_unique<GuardOuterState>(*this), AI_GUARD_GET_CRATE, AI_GUARD_GET_CRATE);
	defineState(AI_GUARD_GET_CRATE, std::make_unique<GuardPickUpCrateState>(*this), AI_GUARD_RETURN, AI_GUARD_RETURN);
	defineState(AI_GUARD_ATTACK_AGGRESSOR, std::make_unique<GuardAttackAggressorState>(*this), AI_GUARD_RETURN, AI_GUARD_RETURN);
}

float AIGuardMachine::getAdjustedVisionRange(const Object &obj)
{
	// RW 0x6FF412 with OWNERTYPE | MOOD (RotWK, like BFME2, has no inner / outer factors): lane TARGET-1 ports it whole (AI::adjustedVisionRange), the
	// bounding circle (+ 0xB8) included
	return AI::adjustedVisionRange(obj, 3u);
}

float AIGuardMachine::getStdGuardRange(const Object &obj)
{
	return getAdjustedVisionRange(obj); // RW 0x949567: OWNERTYPE | MOOD | GUARDINNER (the inner factor is not read by RW 0x6FF412)
}

const TriggerArea *AIGuardMachine::areaToGuard() const
{
	if (m_area < 0)
	{
		return nullptr;
	}
	const ScriptEngine &e = const_cast<AIGuardMachine *>(this)->owner().getObject()->logic().scriptEngine();
	return (size_t)m_area < e.triggerAreaCount() ? &e.triggerAreaAt((size_t)m_area) : nullptr;
}

Coord3D AIGuardMachine::areaGuardCenter(const TriggerArea &area) const
{
	if (m_areaCenterValid)
	{
		return m_areaCenter; // + 0x54 (+ 0x60 set)
	}
	return ScriptConditions::triggerCenter(const_cast<AIGuardMachine *>(this)->owner().getObject()->logic(), area); // RW 0x6E4CA7
}

Coord3D AIGuardMachine::guardedSpot() const
{
	GameLogic &logic = const_cast<AIGuardMachine *>(this)->owner().getObject()->logic();
	if (m_objectToGuard != INVALID_ID)
	{
		if (const Object *o = logic.findObjectByID(m_objectToGuard)) // RW 0x949BE7 -> RW 0x449681
		{
			return *o->getPosition(); // RW 0x949C12: Object + 0x38
		}
	}
	if (m_teamToGuard != 0)
	{
		Coord3D c;
		if (const Team *t = logic.players().teams().findTeamByID(m_teamToGuard)) // RW 0x7A1EEE
		{
			if (ScriptConditions::teamCentreAllMembers(*t, c)) // RW 0x7A0ECD
			{
				return c;
			}
		}
	}
	return m_positionToGuard; // + 0x48
}

Coord3D AIGuardMachine::guardPosition() const
{
	// RW 0x949BD3: the position to guard (a LOCATION guard; lane BFME2CAMP1: the guarded team's mean position, guardedSpot); lane BFME2CAMP1: an area guard's
	// centre (RW 0x949C34: + 0x60 ? + 0x54 : the polygon's centre); the owner's when it is still 0, 0
	Coord3D p = guardedSpot();
	if (const TriggerArea *area = areaToGuard())
	{
		p = areaGuardCenter(*area);
	}
	if (p.x == 0.0f && p.y == 0.0f)
	{
		p = *const_cast<AIGuardMachine *>(this)->owner().getObject()->getPosition();
	}
	return p;
}

bool AIGuardMachine::lookForInnerTarget()
{
	Object &obj = *owner().getObject();
	GameLogic &logic = obj.logic();
	if (!ableToAttack(obj))
	{
		return false; // RW 0x691269
	}
	if (!logic.combat().autoAcquireEnabled())
	{
		return false; // the port's switch for scenes that are not battles (COMBAT-1's sweeps; default on, no retail counterpart): the guard looks for nothing either
	}
	Team *team = obj.getTeam();
	if (attackCommonTarget(team))
	{
		if (Object *victim = AIHuntState::teamTarget(*team, logic)) // RW 0x7A3E36
		{
			m_nemesis = victim->getID();
			return true;
		}
	}
	Coord3D pos = guardedSpot(); // RW 0x949BD3 (lane BFME2CAMP1: a team guard's team position)
	float range = getStdGuardRange(obj);
	// lane BFME2CAMP1, RW 0x949D6C .. 0x949DAA: an area guard scans once AIData GuardEnemyScanRate (+ 0x40) frames passed since its last scan (+ 0x70, set to
	// the frame when it does), within the polygon's radius (RW 0x70CE80) around its centre (RW 0x6E4CA7)
	const TriggerArea *area = areaToGuard();
	bool scan = true;
	if (area)
	{
		const unsigned now = logic.getFrame();
		scan = settingsOf(obj).guardEnemyScanRate + m_lastAreaScan <= now;
		if (scan)
		{
			m_lastAreaScan = now;
		}
		range = ScriptConditions::triggerRadius(*area);
		pos = ScriptConditions::triggerCenter(logic, *area);
	}
	if (pos.x == 0.0f && pos.y == 0.0f)
	{
		pos = *obj.getPosition();
	}
	// RW 0x68FC06: INVISIBLE_STEALTH finds nothing; INVISIBLE_CAMOUFLAGE nothing in a stance of class 3 (HoldGround, Porcupine, HoldGroundMoving)
	static const int stealth = ModelCondition::indexOf("INVISIBLE_STEALTH"), camouflage = ModelCondition::indexOf("INVISIBLE_CAMOUFLAGE");
	if (stealth >= 0 && obj.testModelCondition(stealth))
	{
		return false;
	}
	if (camouflage >= 0 && obj.testModelCondition(camouflage))
	{
		if (const StancesBehavior *sb = dynamic_cast<const StancesBehavior *>(obj.findModule("StancesBehavior")))
		{
			if (StancesBehavior::stanceClass(sb->getStance()) == 3)
			{
				return false;
			}
		}
	}
	AIUpdateInterface &ai = owner();
	// lane TARGET-1, RW 0x949E2A .. 0x949E9C: the qualifiers: CAN_ATTACK, CAN_SEE for an ATTACK_NEEDS_LINE_OF_SIGHT unit when AIData AttackUsesLineOfSight,
	// IGNORE_INSIGNIFICANT_BUILDINGS with AttackIgnoreInsignificantBuildings, ATTACK_BUILDINGS for any AutoAcquireEnemiesWhenIdle flag (module data + 0x1C
	// not 0), UNFOGGED for a human player, AUTO_ACQUIRE, WITHIN_ATTACK_RANGE when STAND_GROUND (status 0x44), COMPUTER_CREEPS for a computer player
	const unsigned flags = guardQualifiers(obj, ai);
	const AttackPriorityInfo *info = ai.attackInfo(); // AI + 0x70
	Object *victim = nullptr;
	if (scan)
	{
		victim = AI::findClosestEnemy(obj, pos, range, flags, info, nullptr, 0); // RW 0x70146A
		if (!victim && !area)
		{
			const Coord3D guard = guardPosition();
			const float half = SimMath::mulf32(range, 0.5f); // RW 0xBD869C
			if (distSqr2D(guard, *obj.getPosition()) > SimMath::mulf32(half, half))
			{
				victim = AI::findClosestEnemy(obj, half, flags, info, nullptr, 0); // RW 0x701443
			}
		}
	}
	if (!victim && area && m_areaCenterValid)
	{
		// lane BFME2CAMP1, RW 0x949F6C .. 0x94A015: the stored centre floored to integers (floor, fistp) outside the polygon (RW 0x6E4DC7): the search around
		// the area's centre again, whatever the scan rate said
		const float cx = (float)SimMath::floorToInt(m_areaCenter.x);
		const float cy = (float)SimMath::floorToInt(m_areaCenter.y);
		if (!ScriptConditions::pointInTrigger(*area, cx, cy))
		{
			victim = AI::findClosestEnemy(obj, pos, range, flags, info, nullptr, 0); // RW 0x94A015
		}
	}
	// RW 0x949F4A .. 0x949F5D: a HORDE victim (+ 0x115 bit 5) is adjusted (RW 0x68D30E(owner, 1, 0))
	if (victim && victim->isKindOf((unsigned)CombatNames::kinds().horde))
	{
		victim = AI::adjustVictim(*victim, &obj, true, 0);
	}
	if (victim)
	{
		m_nemesis = victim->getID();
		return true;
	}
	return false;
}

void AIGuardMachine::crcGuard(StateHasher &h) const
{
	h.addFloat(m_positionToGuard.x);
	h.addFloat(m_positionToGuard.y);
	h.addFloat(m_positionToGuard.z);
	h.addFloat(m_guardAngle);
	h.addU32(m_nemesis);
	h.addI32(m_guardMode);
	if (m_teamToGuard != 0) // lane BFME2CAMP1 (M4): a team guard's team, hashed only for one
	{
		h.addU32(0x40u);
		h.addU32(m_teamToGuard);
	}
	if (m_objectToGuard != INVALID_ID) // an object guard's object, hashed only for one
	{
		h.addU32(0x3Cu);
		h.addU32(m_objectToGuard);
	}
	if (m_area != -1 || m_areaCenterValid || m_lastAreaScan != 0) // lane BFME2CAMP1: an area guard's fields, hashed only for one
	{
		h.addI32(m_area);
		h.addFloat(m_areaCenter.x);
		h.addFloat(m_areaCenter.y);
		h.addFloat(m_areaCenter.z);
		h.addBool(m_areaCenterValid);
		h.addU32(m_lastAreaScan);
	}
	crc(h);
}

void AIGuardMachine::xferGuard(Xfer &x)
{
	// version 2 (lane BFME2CAMP1): the area guard's fields, written only by an area guard (every other snapshot keeps version 1's bytes)
	// version 3 (lane BFME2CAMP1, M4): the team to guard, written only by a team guard
	// version 4: the object to guard, written only by an object guard
	const bool areaGuard = m_area != -1 || m_areaCenterValid || m_lastAreaScan != 0;
	XferVersion v{ 1, (std::uint8_t)(x.isLoading() || m_objectToGuard != INVALID_ID ? 4 : m_teamToGuard != 0 ? 3 : (areaGuard ? 2 : 1)) };
	x.xferVersion(v);
	AIXfer::coord(x, m_positionToGuard);
	x.xferReal(&m_guardAngle);
	AIXfer::objectId(x, m_nemesis, "ai guard: the object id nemesis");
	x.xferInt(&m_guardMode);
	if (x.isLoading())
	{
		AIXfer::inRange(m_guardMode, GUARDMODE_NORMAL, GUARDMODE_GUARD_FLYING_UNITS_ONLY, "ai guard: the guard mode");
	}
	if (v.current >= 2)
	{
		x.xferInt(&m_area);
		AIXfer::coord(x, m_areaCenter);
		x.xferBool(&m_areaCenterValid);
		x.xferUnsignedInt(&m_lastAreaScan);
		if (x.isLoading())
		{
			const std::int32_t count = (std::int32_t)owner().getObject()->logic().scriptEngine().triggerAreaCount();
			AIXfer::inRange(m_area, -1, count - 1, "ai guard: the area");
		}
	}
	else if (x.isLoading())
	{
		m_area = -1;
		m_areaCenter = Coord3D{ 0.0f, 0.0f, 0.0f };
		m_areaCenterValid = false;
		m_lastAreaScan = 0;
	}
	if (v.current >= 3)
	{
		x.xferUnsignedInt(&m_teamToGuard);
		// a team id the game issued (the teams load before the objects); the team itself may be gone (the spot is then the position to guard)
		if (x.isLoading() && m_teamToGuard >= owner().getObject()->logic().players().teams().nextTeamID())
		{
			throw XferException("ai guard: the team " + std::to_string(m_teamToGuard) + " is not a team id the game has issued");
		}
	}
	else if (x.isLoading())
	{
		m_teamToGuard = 0;
	}
	if (v.current >= 4)
	{
		AIXfer::objectId(x, m_objectToGuard, "ai guard: the object to guard"); // an id the game issued; the object may be gone (the spot is then the team's or + 0x48)
	}
	else if (x.isLoading())
	{
		m_objectToGuard = INVALID_ID;
	}
	xfer(x);
}

// ---- AIGuardState --------------------------------------------------------------------------------------------------------------------------------

AIGuardState::~AIGuardState()
{
	if (m_guardMachine)
	{
		m_guardMachine->halt();
	}
}

// RW 0x752C4D
StateReturnType AIGuardState::onEnter()
{
	Object &obj = owner();
	AIUpdateInterface &a = ai();
	static const std::string kStop = guardStopLine();
	obj.logic().noteStop(kStop);
	m_guardMachine = std::make_unique<AIGuardMachine>(a);
	if (a.guardTargetType() == GUARDTARGET_AREA)
	{
		// lane BFME2CAMP1 (BFME2 decomp AIGuardStateOnEnter.cpp, case GUARDTARGET_AREA): the machine gets the AI's area (AI vslot 0x1E4) and, when the AI's
		// guard location is not 0 (Coord3D::GetLengthEstimate != 0: only all three components 0 give 0), that location as the area's centre (+ 0x54 / + 0x60)
		m_guardMachine->setAreaToGuard(a.areaToGuardIndex());
		const Coord3D &loc = a.guardLocation();
		if (loc.x != 0.0f || loc.y != 0.0f || loc.z != 0.0f)
		{
			m_guardMachine->setAreaCenter(loc);
		}
	}
	else if (a.guardTargetType() == GUARDTARGET_TEAM)
	{
		// lane BFME2CAMP1 (BFME2 decomp AIGuardStateOnEnter.cpp, case GUARDTARGET_BFME_TEAM): setTeamToGuard(TheTeamFactory->findTeamByID(the AI's guard
		// team, vslot 120)); the machine keeps the id and looks the team up when it needs the position (the same team while it exists)
		m_guardMachine->setTeamToGuard(a.guardTeam());
	}
	else if (a.guardTargetType() == GUARDTARGET_OBJECT)
	{
		// RW 0x752D15: the AI's guard object (vslot 0x1DC, + 0x64) looked up (RW 0x449681), then setTargetToGuard (RW 0x7411FE: its id, 0 when gone); not
		// ported: the owner's GuardingHelper (RW 0x68C2B0 -> RW 0x8E3741: the guarder's status 0x1D and the guarded object's list of guarders, S-141)
		const Object *target = obj.logic().findObjectByID(a.guardObject());
		m_guardMachine->setObjectToGuard(target ? target->getID() : INVALID_ID);
	}
	else if (a.guardTargetType() != GUARDTARGET_LOCATION)
	{
		return STATE_FAILURE; // no other target type is written (the port has no NONE, S-3802)
	}
	else
	{
		m_guardMachine->setPositionToGuard(a.guardLocation(), obj.getOrientation()); // the radius slot of BFME2's setter is the owner's angle (Object + 0x44)
	}
	m_guardMachine->setGuardMode(a.guardMode());
	if (m_guardMachine->initDefaultState() == STATE_FAILURE)
	{
		return STATE_FAILURE;
	}
	return m_guardMachine->setState(AI_GUARD_RETURN); // the default state again (RW: setState(machine + 0x1C))
}

// RW 0x743818
StateReturnType AIGuardState::update()
{
	if (!m_guardMachine)
	{
		return STATE_FAILURE;
	}
	machine().lock();
	StateReturnType r;
	{
		KeptSubMachines<AIGuardMachine>::Run run(m_keptMachines); // an attack inside can end this state (onExit below)
		r = m_guardMachine->updateStateMachine();
	}
	machine().unlock();
	return r;
}

// RW 0x752DC7
void AIGuardState::onExit(StateExitType)
{
	m_keptMachines.drop(m_guardMachine); // halted, and kept while its update runs (review of #64)
}

bool AIGuardState::isIdle() const
{
	// RW 0x74379D
	if (!m_guardMachine || !m_guardMachine->currentState())
	{
		return true;
	}
	return m_guardMachine->currentState()->isIdle();
}

void AIGuardState::crc(StateHasher &h) const
{
	h.addBool(m_guardMachine != nullptr);
	if (m_guardMachine)
	{
		m_guardMachine->crcGuard(h);
	}
}

// lane SAVE-4c (obfme:AIWorld, OpenBFME layout: S-4220)
void AIGuardState::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	bool has = m_guardMachine != nullptr;
	x.xferBool(&has);
	if (!x.isLoading())
	{
		if (m_guardMachine)
		{
			m_guardMachine->xferGuard(x);
		}
		return;
	}
	std::unique_ptr<AIGuardMachine> loaded; // made and loaded complete, then attached
	if (has)
	{
		loaded = std::make_unique<AIGuardMachine>(ai());
		loaded->xferGuard(x);
	}
	m_guardMachine = std::move(loaded);
}

// RW 0x743864
StateReturnType AIGoingIdleState::onEnter()
{
	if (StancesBehavior *sb = StancesBehavior::of(owner()))
	{
		sb->onMoveEnd();
	}
	return STATE_FAILURE;
}

// ---- AIUpdateInterface: RW 0x662A21 ------------------------------------------------------------------------------------------------------------------

void AIUpdateInterface::guardHere(int mode)
{
	m_guardMode = mode;
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	if (m_guardTargetType != GUARDTARGET_AREA)
	{
		m_guardTargetType = GUARDTARGET_LOCATION;
	}
	m_guardLocation = *obj->getPosition();
	m_guardAngle = obj->getOrientation();
	m_machine->setState(AI_GUARD);
	wakeUpNow();
}

void AIUpdateInterface::stancesOnCommand(CommandSourceType source)
{
	if (source == CMD_FROM_AI)
	{
		return;
	}
	if (StancesBehavior *sb = StancesBehavior::of(*getObject()))
	{
		sb->onMoveStart(source == CMD_FROM_PLAYER ? "player-command:onMoveStart" : "script-command:onMoveStart");
	}
}
