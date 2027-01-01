// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (AIStates.cpp AIAttackMoveToState).
//
// AIAttackMoveToState (AIAttackMove.h) and the attack-move commands 0xF / 0x51.

#include "GameLogic/AI/AIAttackMove.h"

#include "Common/StateHash.h"
#include "GameLogic/AI/AIHunt.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/LengthEstimate.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/Weapon.h"

AIAttackMoveToState::AIAttackMoveToState(AIStateMachine &m)
	: AIMoveToMachineState(m, "AIAttackMoveToState")
{
}

AIAttackMoveToState::~AIAttackMoveToState()
{
	if (m_attackMachine)
	{
		m_attackMachine->halt();
	}
}

std::unique_ptr<AIStateMachine> AIAttackMoveToState::makeAttackMachine()
{
	return makeAttackThenIdleMachine(ai(), "AIAttackMoveStateMachine");
}

bool AIAttackMoveToState::attackMachineIdle() const
{
	const AIState *cur = m_attackMachine ? m_attackMachine->currentState() : nullptr;
	return !cur || cur->isIdle(); // no state counts as idle; else the state's slot 0x20
}

bool AIAttackMoveToState::isActive() const
{
	return !attackMachineIdle(); // RW 0x7428D6
}

StateReturnType AIAttackMoveToState::onEnter()
{
	if (!m_attackMachine)
	{
		m_attackMachine = makeAttackMachine();
	}
	m_attackMachine->clear();
	m_attackMachine->setState(AI_IDLE);
	m_commandSource = ai().lastCommandSource();
	m_sleepUntil = 0;
	m_retries = kRetries;
	const StateReturnType r = AIMoveToMachineState::onEnter();
	m_keptObject = machine().goalObjectID();
	if (m_keptObject == INVALID_ID)
	{
		m_keptPosition = machine().goalPosition();
	}
	return r;
}

StateReturnType AIAttackMoveToState::update()
{
	if (!m_attackMachine)
	{
		return STATE_FAILURE;
	}
	AIUpdateInterface &self = ai();
	bool attackEnded = false;
	bool repath = false;
	if (!attackMachineIdle())
	{
		// RW 0x7557DF .. 0x75583E
		if (Object *goal = machine().goalObject(); goal && goal != m_attackMachine->goalObject())
		{
			m_attackMachine->setGoalObject(goal->getID());
		}
		m_attackMachine->updateStateMachine();
		if (!attackMachineIdle())
		{
			return STATE_CONTINUE;
		}
		attackEnded = true;
		repath = true;
		self.setLastCommandSource(m_commandSource);
	}
	// the AI's crate (RW 0x66810B): none in the port (S-1189)
	if (Object *victim = self.getNextMoodTarget(!attackEnded, false))
	{
		self.mover().endingMove(); // RW 0x6627CB
		m_attackMachine->setGoalObject(victim->getID());
		m_attackMachine->setState(AI_ATTACK_OBJECT);
		self.setLastCommandSource(CMD_FROM_AI);
		self.setVictimAutoAcquired(); // AI + 0x3C7
		return STATE_CONTINUE;
	}
	// RW 0x7558C3 .. 0x755969: the goal the march was given
	Object *kept = m_keptObject != INVALID_ID ? owner().logic().findObjectByID(m_keptObject) : nullptr;
	if (!kept && m_keptObject != INVALID_ID)
	{
		return STATE_FAILURE;
	}
	const Coord3D to = kept ? *kept->getPosition() : m_keptPosition;
	const Coord3D now = machine().goalPosition();
	if (lengthEstimate3D(SimMath::subf32(to.x, now.x), SimMath::subf32(to.y, now.y), SimMath::subf32(to.z, now.z)) > 5.0f) // RW 0xBDAE58
	{
		if (kept)
		{
			machine().setGoalObject(m_keptObject);
		}
		else
		{
			machine().setGoalPosition(m_keptPosition);
		}
		repath = true;
	}
	const UnsignedInt frame = self.frame();
	if (frame < m_sleepUntil)
	{
		return STATE_CONTINUE; // RW 0x755975 .. 0x755987
	}
	if (frame == m_sleepUntil)
	{
		repath = true;
	}
	if (repath)
	{
		AIMoveToMachineState::onEnter(); // RW 0x755991: RW 0x74E151
		m_move->forceRepath();           // RW 0x755996 .. 0x7559B4
	}
	const StateReturnType r = AIMoveToMachineState::update();
	if (r == STATE_CONTINUE || m_retries < 1)
	{
		return r;
	}
	const Coord3D &p = *owner().getPosition();
	const Coord3D &goal = m_move->pathGoal();
	const float dy = SimMath::subf32(p.y, goal.y);
	const float dx = SimMath::subf32(p.x, goal.x);
	if (6400.0f > SimMath::addf32(SimMath::mulf32(dy, dy), SimMath::mulf32(dx, dx))) // RW 0x7559CD .. 0x7559FB (RW 0xC2B3B0; a NaN retries)
	{
		return r;
	}
	--m_retries;
	m_sleepUntil = frame + 3u * (UnsignedInt)LOGICFRAMES_PER_SECOND; // RW 0x755A06 .. 0x755A18
	return STATE_CONTINUE;
}

void AIAttackMoveToState::onExit(StateExitType status)
{
	if (m_attackMachine)
	{
		m_attackMachine->setState(AI_IDLE);
	}
	AIMoveToMachineState::onExit(status);
}

void AIAttackMoveToState::crc(StateHasher &h) const
{
	AIMoveToMachineState::crc(h);
	h.addI32((int)m_commandSource);
	h.addU32(m_sleepUntil);
	h.addI32(m_retries);
	h.addFloat(m_keptPosition.x);
	h.addFloat(m_keptPosition.y);
	h.addFloat(m_keptPosition.z);
	h.addU32(m_keptObject);
	h.addBool(m_attackMachine != nullptr);
	if (m_attackMachine)
	{
		m_attackMachine->crc(h);
	}
}

// OpenBFME layout (ZH AIAttackMoveToState::xfer: the move state, then the attack machine): the kept command source, sleep, retries and goal are saved too
void AIAttackMoveToState::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIMoveToMachineState::xfer(x);
	AIXfer::enumIn(x, m_commandSource, (int)CMD_FROM_PLAYER, (int)CMD_FROM_AI, "ai attack move: the command source");
	x.xferUnsignedInt(&m_sleepUntil);
	x.xferInt(&m_retries);
	AIXfer::coord(x, m_keptPosition);
	AIXfer::objectId(x, m_keptObject, "ai attack move: the goal object");
	bool has = m_attackMachine != nullptr;
	x.xferBool(&has);
	if (!x.isLoading())
	{
		if (m_attackMachine)
		{
			m_attackMachine->xfer(x);
		}
		return;
	}
	AIXfer::inRange(m_retries, 0, kRetries, "ai attack move: the retries");
	std::unique_ptr<AIStateMachine> loaded;
	if (has)
	{
		loaded = makeAttackMachine();
		loaded->xfer(x);
	}
	m_attackMachine = std::move(loaded);
}

// ---- the commands ----

bool AIUpdateInterface::aiAttackMoveToPosition(const Coord3D &pos, CommandSourceType source, int maxShots)
{
	RoutedCommand c;
	c.type = 0xF; // RW 0x696266
	c.position = pos;
	c.source = source;
	c.maxShots = maxShots;
	return attackMoveCommand(c, nullptr);
}

bool AIUpdateInterface::aiAttackMoveToObject(Object *target, CommandSourceType source)
{
	if (!target)
	{
		return false;
	}
	RoutedCommand c;
	c.type = 0x49; // RW 0x007C80EF / BFME2 0x007C7653 (AICommandInterface::aiAttackMoveToObject)
	c.position = *target->getPosition();
	c.target = target;
	c.source = source;
	c.maxShots = 0x7FFFFFFF;
	return attackMoveCommand(c, nullptr);
}

bool AIUpdateInterface::aiAttackMoveToPositionAndFaceDirection(const Coord3D &pos, float angle, CommandSourceType source, int maxShots)
{
	RoutedCommand c;
	c.type = 0x51; // RW 0x770CA5
	c.position = pos;
	c.source = source;
	c.angle = angle;
	c.maxShots = maxShots;
	return attackMoveCommand(c, &c.angle);
}

// RW 0x66C0B9 (AI vslot 0x38). The client's "enter state attack move" voice (RW 0x66B2F5) is not here
bool AIUpdateInterface::attackMoveCommand(const RoutedCommand &c, const float *angle)
{
	if (!acceptCommand(c.source, c.type, c.target, &c.position))
	{
		return false; // RW 0x667174
	}
	if (routeCommand(c))
	{
		return true;
	}
	Object &obj = *getObject();
	static const int kRampage = CombatNames::weaponSetBit("RAMPAGE"); // weapon set flag 8
	if (isAiInDeadState() || !GarrisonRules::isMobile(obj) || BitFlagsTest(obj.getWeaponSetFlags(), (size_t)kRampage))
	{
		return false;
	}
	Coord3D goal;
	goalPositionClipped(c.position, c.source, goal);
	m_machine->clear();
	m_machine->setGoalPosition(goal);
	m_machine->setGoalObject(c.target ? c.target->getID() : INVALID_ID);
	if (angle)
	{
		m_machine->setGoalAngle(*angle);
	}
	setLastCommandSource(c.source);
	m_machine->setState(AI_ATTACK_MOVE_TO);
	if (ObjectWeapons *w = obj.getWeapons())
	{
		if (Weapon *cur = w->currentWeapon()) // RW 0x68B58C(0)
		{
			cur->clearWhenFiringEnds();     // + 0x20 = 0
			cur->setMaxShotCount(c.maxShots); // + 0x34
		}
	}
	wakeUpNow();
	return true;
}

const AIAttackMoveToState *AIUpdateInterface::attackMoveState() const
{
	return currentStateId() == AI_ATTACK_MOVE_TO ? dynamic_cast<const AIAttackMoveToState *>(m_machine->currentState()) : nullptr;
}
