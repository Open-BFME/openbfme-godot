// OpenBFME. GPL-3.0.
// See GameLogic/Module/AssaultTransportAIUpdate.h for the target facts.

#include "GameLogic/Module/AssaultTransportAIUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/RawModuleFields.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <memory>
#include <stdexcept>
#include <vector>

// RW 0x892C38 (BFME2 0x88F5A3)
AssaultTransportAIUpdate::AssaultTransportAIUpdate(Thing *thing, const ModuleData *data)
	: AIUpdateInterface(thing, data)
{
	const RawModuleFields fields(data, "AssaultTransportAIUpdate");
	m_membersGetHealedAtLifeRatio = fields.real("MembersGetHealedAtLifeRatio", m_membersGetHealedAtLifeRatio);
	m_clearRange = fields.real("ClearRangeRequiredToContinueAttackMove", m_clearRange);
}

void AssaultTransportAIUpdate::reset()
{
	for (int i = 0; i < m_memberCount; ++i)
	{
		m_members[(size_t)i] = Member();
	}
	m_memberCount = 0;
	m_attackMoveGoalPos = Coord3D{ 0.0f, 0.0f, 0.0f };
	m_designatedTarget = INVALID_ID;
	m_isAttackMove = false;
	m_isAttackObject = false;
	m_newOccupantsAreNewMembers = false;
}

void AssaultTransportAIUpdate::beginAssault(const Object *designatedTarget)
{
	if (designatedTarget)
	{
		m_designatedTarget = designatedTarget->getID();
	}
}

Object *AssaultTransportAIUpdate::memberObject(int i, AIUpdateInterface **ai) const
{
	Object *obj = getObject()->logic().findObjectByID(m_members[(size_t)i].id);
	*ai = obj ? obj->getAIUpdateInterface() : nullptr;
	return obj;
}

// RW 0x892E3C (BFME2 0x88F7A7): every order that is not the AI's own starts a new operation, also one the gate then refuses. The members of the old one keep
// their last orders and their permission to chase, as in retail
void AssaultTransportAIUpdate::commandArriving(CommandSourceType source, int command, Object *, const Coord3D *position)
{
	if (source == CMD_FROM_AI)
	{
		return;
	}
	enum { ATTACK_OBJECT = 0xB, ATTACK_MOVE = 0xF, SWOOP_ATTACK_OBJECT = 0x39 };
	switch (command)
	{
	case ATTACK_MOVE:
		if (!position)
		{
			throw std::logic_error("AssaultTransportAIUpdate: an attack-move order without its position");
		}
		reset();
		m_attackMoveGoalPos = *position;
		m_isAttackMove = true;
		break;
	case ATTACK_OBJECT:
	case SWOOP_ATTACK_OBJECT:
		reset();
		m_isAttackObject = true;
		break;
	case kCommandIdle:
		m_designatedTarget = INVALID_ID;
		retrieveMembers();
		reset();
		break;
	default:
		reset();
		break;
	}
}

// the transport attacks by itself, and everybody on the list got in after the others were sent out (an empty list too)
bool AssaultTransportAIUpdate::isAttackPointless() const
{
	static const int attacking = CombatNames::status("IS_ATTACKING"); // 0x16
	if (!getObject()->testStatus((unsigned)attacking))
	{
		return false;
	}
	for (int i = 0; i < m_memberCount; ++i)
	{
		if (!m_members[(size_t)i].isNew)
		{
			return false;
		}
	}
	return true;
}

// the quotient stays on the x87 (fdivr), compared with the ratio; no body: not wounded
bool AssaultTransportAIUpdate::isMemberWounded(const Object &member) const
{
	const BodyModuleInterface *body = member.getBodyModule();
	return body && (double)m_membersGetHealedAtLifeRatio > SimMath::pc24DivW((double)body->getHealth(), (double)body->getMaxHealth());
}

// at full health; no body: not healthy, so such a member never leaves the transport
bool AssaultTransportAIUpdate::isMemberHealthy(const Object &member)
{
	const BodyModuleInterface *body = member.getBodyModule();
	return body && body->getHealth() == body->getMaxHealth();
}

void AssaultTransportAIUpdate::retrieveMembers()
{
	for (int i = 0; i < m_memberCount; ++i)
	{
		AIUpdateInterface *ai = nullptr;
		const Object *obj = memberObject(i, &ai);
		if (ai && !obj->getContainedBy())
		{
			ai->aiEnterObject(getObject(), CMD_FROM_AI); // RW 0x66C5A4(transport, 2)
		}
	}
}

// the transport is dead: each member gets the transport's last attack as a player's order and may no longer chase on the AI's account
void AssaultTransportAIUpdate::giveFinalOrders()
{
	for (int i = 0; i < m_memberCount; ++i)
	{
		AIUpdateInterface *ai = nullptr;
		if (!memberObject(i, &ai) || !ai)
		{
			continue;
		}
		Object *target = getObject()->logic().findObjectByID(m_designatedTarget);
		if (m_isAttackObject && target)
		{
			ai->aiAttackObject(target, CMD_FROM_PLAYER); // RW 0x66C536(target, no limit, 0)
		}
		else if (m_isAttackMove)
		{
			ai->aiAttackMoveToPosition(m_attackMoveGoalPos, CMD_FROM_PLAYER); // RW 0x696266(goal, no limit, 0)
		}
		ai->setAllowedToChase(false);
	}
}

// a member that is gone, dead, or took an order of somebody else leaves the list. The last member takes its place and is only looked at in the next update, as
// in retail (the index goes on)
void AssaultTransportAIUpdate::pruneMembers()
{
	for (int i = 0; i < m_memberCount; ++i)
	{
		AIUpdateInterface *ai = nullptr;
		const Object *obj = memberObject(i, &ai);
		if (obj && !obj->isEffectivelyDead() && ai && ai->lastCommandSource() == CMD_FROM_AI) // AI vslot 0x23C
		{
			continue;
		}
		const int last = m_memberCount - 1;
		m_members[(size_t)i] = last > i ? m_members[(size_t)last] : Member();
		if (ai)
		{
			ai->setAllowedToChase(false);
		}
		--m_memberCount;
	}
}

// everybody inside who is not on the list joins it while there is room
void AssaultTransportAIUpdate::addPassengers()
{
	const ContainModuleInterface *contain = getObject()->getContain();
	if (!contain)
	{
		return;
	}
	const ContainModuleInterface::ContainedItemsList *items = contain->getContainedItemsList(); // vslot 0x118
	for (Object *passenger : items ? std::vector<Object *>(items->begin(), items->end()) : std::vector<Object *>())
	{
		bool listed = false;
		for (int i = 0; i < m_memberCount && !listed; ++i)
		{
			listed = m_members[(size_t)i].id == passenger->getID();
		}
		if (listed || m_memberCount >= MAX_MEMBERS)
		{
			continue;
		}
		AIUpdateInterface *ai = passenger->getAIUpdateInterface();
		if (!ai)
		{
			// retail lists it and calls through its null AI in the next update (RW 0x892F37)
			getObject()->logic().reportError("AssaultTransportAIUpdate: the passenger '" + passenger->getTemplate()->getName() + "' has no AI to command");
			continue;
		}
		Member &m = m_members[(size_t)m_memberCount];
		m.id = passenger->getID();
		ai->setAllowedToChase(true);
		if (isMemberWounded(*passenger))
		{
			m.healing = true;
		}
		if (m_newOccupantsAreNewMembers)
		{
			m.isNew = true;
		}
		++m_memberCount;
	}
	m_newOccupantsAreNewMembers = true;
}

// Retail also adds up the positions of the members outside (RW 0x893196 .. 0x8931BE) and uses the sum for nothing
void AssaultTransportAIUpdate::commandMembers(Object &target)
{
	Object *transport = getObject();
	for (int i = 0; i < m_memberCount; ++i)
	{
		AIUpdateInterface *ai = nullptr;
		const Object *obj = memberObject(i, &ai);
		if (!obj || !ai)
		{
			continue;
		}
		if (obj->getContainedBy()) // Object + 0x27C
		{
			if (isMemberHealthy(*obj) && !m_members[(size_t)i].isNew)
			{
				ai->aiExit(transport, CMD_FROM_AI); // RW 0x7716C1
			}
		}
		else if (isMemberWounded(*obj))
		{
			if (ai->aiStateType() != (unsigned)AI_ENTER) // RW 0x662D70: 15
			{
				ai->aiEnterObject(transport, CMD_FROM_AI); // RW 0x66C5A4
			}
		}
		else if (!ai->isMoving() && ai->stateMachine().goalObject() != &target) // RW 0x664485, 0x8DBACE
		{
			ai->aiAttackObject(&target, CMD_FROM_AI); // RW 0x66C536(target, no limit, 2)
		}
	}
}

// RW 0x892EBD (BFME2 0x88F828)
UpdateSleepTime AssaultTransportAIUpdate::update()
{
	if (getObject()->isEffectivelyDead())
	{
		giveFinalOrders();
		return UPDATE_SLEEP_FOREVER;
	}
	pruneMembers();
	addPassengers();
	if (isAttackPointless())
	{
		aiIdle(CMD_FROM_AI);
		return UPDATE_SLEEP_NONE; // without the AI's own update
	}
	Object *target = getObject()->logic().findObjectByID(m_designatedTarget);
	if (target && !target->isEffectivelyDead())
	{
		commandMembers(*target);
	}
	else if (m_isAttackMove && !attackMoveActive()) // retail asks for the AI state 0x21; the port's attack-move is not a state (S-328)
	{
		aiAttackMoveToPosition(m_attackMoveGoalPos, CMD_FROM_AI); // RW 0x696266(goal, no limit, 2)
	}
	else if (m_isAttackObject)
	{
		retrieveMembers();
	}
	AIUpdateInterface::update(); // RW 0x66E58F, its sleep ignored
	return UPDATE_SLEEP_NONE;
}

void AssaultTransportAIUpdate::crc(StateHasher &h) const
{
	AIUpdateInterface::crc(h);
	h.addI32(m_memberCount);
	for (int i = 0; i < MAX_MEMBERS; ++i)
	{
		const Member &m = m_members[(size_t)i];
		h.addU32(i < m_memberCount ? m.id : INVALID_ID);
		h.addBool(m.healing);
		h.addBool(m.isNew);
	}
	h.addFloat(m_attackMoveGoalPos.x);
	h.addFloat(m_attackMoveGoalPos.y);
	h.addFloat(m_attackMoveGoalPos.z);
	h.addU32(m_designatedTarget);
	h.addBool(m_isAttackMove);
	h.addBool(m_isAttackObject);
	h.addBool(m_newOccupantsAreNewMembers);
}

// Version 1 is what the class wrote while it ran as the base AI: AIUpdateInterface's block. Its AI state (xferAIStateBody, loaded after the objects) is then
// AIUpdateInterface's too
void AssaultTransportAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
	}
	else
	{
		AIUpdateInterface::xfer(x);
	}
	if (x.isLoading())
	{
		m_loadedBaseState = v.current < 2;
	}
}

// RW 0x892B3C (BFME2 0x88F4AC) in its order. Retail does not save the members' isNew flags (+ 0x4DE), nor the flags of the slots past the count; the port does,
// so a loaded game goes on as the saved one
void AssaultTransportAIUpdate::xferAIStateBody(Xfer &x)
{
	const bool loading = x.isLoading();
	if (m_loadedBaseState && loading)
	{
		m_loadedBaseState = false; // first: a load that fails is undone from this class's own block (AIXfer::transaction)
		AIUpdateInterface::xferAIStateBody(x);
		reset();
		m_members.fill(Member());
		setWakeFrame(getObject(), UPDATE_SLEEP_NONE); // an idle base AI sleeps, this class never does
		return;
	}
	AIUpdateInterface::xferAIStateBody(x);
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	int count = m_memberCount;
	x.xferInt(&count);
	if (loading)
	{
		AIXfer::inRange(count, 0, MAX_MEMBERS, "assault transport ai: the member count");
		m_members.fill(Member());
	}
	m_memberCount = count;
	for (int i = 0; i < MAX_MEMBERS; ++i)
	{
		Member &m = m_members[(size_t)i];
		if (i < m_memberCount)
		{
			AIXfer::objectId(x, m.id, "assault transport ai: a member");
		}
		x.xferBool(&m.healing);
		x.xferBool(&m.isNew);
	}
	AIXfer::coord(x, m_attackMoveGoalPos);
	AIXfer::objectId(x, m_designatedTarget, "assault transport ai: the designated target");
	x.xferBool(&m_isAttackMove);
	x.xferBool(&m_isAttackObject);
	x.xferBool(&m_newOccupantsAreNewMembers);
}

void AssaultTransportAIUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("AssaultTransportAIUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &info) -> std::unique_ptr<Module> {
			if (!thing->asObject() || !thing->asObject()->logic().aiWorld()) // as AIUpdateInterface::registerClasses
			{
				return makeUnportedModule(thing, data, info.name, info.type, info.interfaceMask);
			}
			return std::make_unique<AssaultTransportAIUpdate>(thing, data);
		});
}
