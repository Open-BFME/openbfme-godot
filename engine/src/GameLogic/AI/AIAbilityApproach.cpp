// OpenBFME. GPL-3.0.
//
// See GameLogic/AI/AIAbilityApproach.h.

#include "GameLogic/AI/AIAbilityApproach.h"

#include "Common/GameCommon.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIAttackApproach.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/SnapshotXfer.h"

AIAbilityApproachState::AIAbilityApproachState(AIStateMachine &m)
	: AIMoveToMachineState(m, "AIAbilityApproachState")
{
}

void AIAbilityApproachState::onMoveMade(AIMoveToState &move)
{
	move.setPathGate(this);
}

StateReturnType AIAbilityApproachState::onEnter()
{
	const StateReturnType ret = AIMoveToMachineState::onEnter();
	stopIfUnreachable(); // RW 0x74E300
	return ret;
}

void AIAbilityApproachState::stopIfUnreachable()
{
	if (m_unreachable && ai().mover().isMoving()) // RW 0x664485
	{
		ai().setLocomotorGoalNone(); // AI vslot 0x220
	}
}

// RW 0x749351 .. 0x749431 (the state's waiting test is AIMoveToState's)
bool AIAbilityApproachState::beforePathRequest(Coord3D &goal)
{
	AIUpdateInterface &a = ai();
	const Object *target = machine().goalObject();
	goal = target ? ObjectGeometry::worldspaceCentre(*target) : machine().goalPosition();
	Pathfinder &pf = a.world().pathfinder();
	if (!pf.canApproachToTarget(a.adapter(), a.locomotorInfo(), goal, 0.0f, false, false)) // RW 0x6FB754(obj, goal, no weapon, 0)
	{
		if (!AttackStepBackToReachable(pf, a.adapter(), a.locomotorInfo(), &goal)) // RW 0x745C6C
		{
			m_unreachable = true;
			m_giveUpFrame = a.frame() + (UnsignedInt)LOGICFRAMES_PER_SECOND * 10u;
			stopIfUnreachable();
			return false;
		}
	}
	else if (target)
	{
		pf.adjustToPossibleDestination(a.adapter(), a.locomotorInfo(), &goal);
		pf.adjustDestination(a.adapter(), a.locomotorInfo(), &goal, nullptr);
	}
	return true;
}

StateReturnType AIAbilityApproachState::update()
{
	if (m_unreachable)
	{
		if (ai().frame() > m_giveUpFrame)
		{
			return STATE_FAILURE;
		}
		static const int kMoving = CombatNames::modelCondition("MOVING");
		if (owner().testModelCondition(kMoving))
		{
			owner().setModelConditionState(kMoving, false);
		}
		return STATE_CONTINUE;
	}
	return AIMoveToMachineState::update();
}

void AIAbilityApproachState::crcPersistent(StateHasher &h) const
{
	h.addU32(m_giveUpFrame);
	h.addBool(m_unreachable);
}

void AIAbilityApproachState::crc(StateHasher &h) const
{
	AIMoveToMachineState::crc(h);
	crcPersistent(h);
}

// saved: the move state's fields, the give-up frame and the unreachable flag
void AIAbilityApproachState::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIMoveToMachineState::xfer(x);
	x.xferUnsignedInt(&m_giveUpFrame);
	x.xferBool(&m_unreachable);
	if (x.isLoading() && m_move)
	{
		onMoveMade(*m_move);
	}
}
