// OpenBFME. GPL-3.0.
// See GameLogic/AI/AIRunOffMapState.h for the target facts and the addresses.

#include "GameLogic/AI/AIRunOffMapState.h"

#include "Common/StateHash.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/RunOffMapBehavior.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

// RW 0x66B7A2 (command 0x38) / RW 0x66B817 (command 0x41)
void AIUpdateInterface::aiRunOffMap(const Coord3D &pos, bool dies, CommandSourceType source)
{
	if (!acceptCommand(source, dies ? 0x41 : 0x38))
	{
		return; // RW 0x667174: aiDoCommand's gate before the command
	}
	if (!GarrisonRules::isMobile(*getObject())) // RW 0x690E97
	{
		return;
	}
	if (m_curLocomotor)
	{
		m_curLocomotor->setPreferredPoint(*getObject()->getPosition()); // RW 0x5E39CE
	}
	onObjectCreated(); // makes the machine when a module listed before the AI flees at its creation; every retail object lists the AI first
	m_machine->clear();
	Coord3D goal;
	goalPositionClipped(pos, source, goal); // RW 0x6654AD
	m_machine->setGoalPosition(goal);
	m_machine->setGoalObject(INVALID_ID);
	m_mover->clearBlocked(); // AI + 0x16C, + 0x3B8
	setLastCommandSource(source);
	m_machine->setState(dies ? AI_MOVE_AND_DIE : AI_MOVE_AND_DELETE);
	wakeUpNow();
}

// RW 0x75066F / RW 0x751A28
StateReturnType AIRunOffMapState::onEnter()
{
	Object &obj = owner();
	machine().lock();
	const Object *target = machine().goalObject();
	m_goal = target ? *target->getPosition() : machine().goalPosition();
	m_appendGoal = true;
	if (!m_dies)
	{
		obj.setModelConditionState(61, true);  // Object + 0x110 bit 29
		obj.setModelConditionState(252, true); // Object + 0x128 bit 28 (RUNNING_OFF_MAP)
	}
	m_move = std::make_unique<AIMoveToState>(ai().mover(), m_goal, false);
	return m_move->onEnter();
}

// RW 0x74BA18 / RW 0x752E33
StateReturnType AIRunOffMapState::update()
{
	Object &obj = owner();
	if (obj.isEffectivelyDead() || !m_move)
	{
		return STATE_FAILURE;
	}
	if (Locomotor *loco = ai().curLocomotor())
	{
		loco->setFlags(loco->flags() | (unsigned)LOCOMOTOR_FLAG_ALLOW_INVALID_POSITION);
	}
	Path *path = ai().mover().path();
	if (m_appendGoal && path && !ai().mover().isWaitingForPath())
	{
		m_goal = m_move->goal();
		m_goal.z = obj.logic().getGroundHeight(m_goal.x, m_goal.y);
		m_move->setGoal(m_goal);
		path->appendNode(&m_goal, LAYER_GROUND);
		m_appendGoal = false;
	}
	if (leavesAtFullSpeed())
	{
		obj.logic().destroyObject(&obj);
		return STATE_SUCCESS;
	}
	const StateReturnType status = m_move->update();
	if (status != STATE_CONTINUE)
	{
		if (m_dies)
		{
			RunOffMapBehavior::creditLastDamager(obj);
			obj.kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL); // RW 0x698EC3(8, 0)
		}
		else
		{
			obj.logic().destroyObject(&obj); // RW 0x62BBAB
		}
	}
	return status;
}

// ENHANCED ONLY, NOT A PORT: see the header
bool AIRunOffMapState::leavesAtFullSpeed()
{
	Object &obj = owner();
	Locomotor *loco = ai().curLocomotor();
	if (m_dies || !obj.logic().uber() || !loco)
	{
		return false;
	}
	loco->setFlags(loco->flags() | (unsigned)LOCOMOTOR_FLAG_NO_BRAKE);
	if (m_appendGoal)
	{
		return false; // the path, whose end is the goal, is not there yet
	}
	const Coord3D &pos = *obj.getPosition();
	const float left = SimMath::sumSquares2(SimMath::subf32(m_goal.x, pos.x), SimMath::subf32(m_goal.y, pos.y));
	return left <= SimMath::mulf32(loco->speed(), loco->speed());
}

// RW 0x74DA04
void AIRunOffMapState::onExit(StateExitType)
{
	machine().unlock();
	if (ai().isDestroying())
	{
		return; // the object is being deleted: its modules are going away (as every state's exit in the port)
	}
	exitMove(ai().mover(), m_move, m_goal);
}

void AIRunOffMapState::onTemporaryStateEnded()
{
	if (m_move)
	{
		m_move->clearWaitingForPath();
	}
}

void AIRunOffMapState::crc(StateHasher &h) const
{
	h.addFloat(m_goal.x);
	h.addFloat(m_goal.y);
	h.addFloat(m_goal.z);
	h.addBool(m_appendGoal);
	h.addBool(m_move != nullptr);
	if (m_move)
	{
		m_move->crc(h);
	}
}

// RW 0x7428F3 / RW 0x743F05: a version, the move, + 0x4C; OpenBFME layout (S-4220): the goal, the flag, then the move
void AIRunOffMapState::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIXfer::coord(x, m_goal);
	x.xferBool(&m_appendGoal);
	xferMove(x, ai().mover(), m_move);
}
