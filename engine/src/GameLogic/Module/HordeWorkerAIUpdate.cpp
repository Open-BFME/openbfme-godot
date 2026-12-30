// OpenBFME. GPL-3.0.
// See GameLogic/Module/HordeWorkerAIUpdate.h for the sources and what is not ported.

#include "GameLogic/Module/HordeWorkerAIUpdate.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/PhysicsBehavior.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/ShroudManager.h"

#include <variant>
#include <vector>

namespace
{
HordeContainInterface *hordeContainOf(const Object &horde)
{
	ContainModuleInterface *contain = horde.getContain();
	return contain ? contain->getHordeContainInterface() : nullptr; // RW 0x68C866
}

bool keepsSelectableWhenDead(const Object &o) // template + 0x642
{
	const ThingTemplate *tt = static_cast<const ThingTemplate *>(o.getTemplate());
	const FieldValue *v = tt ? tt->getFinalOverride()->findField("KeepSelectableWhenDead") : nullptr;
	const bool *b = v ? std::get_if<bool>(v) : nullptr;
	return b && *b;
}

// the horde contain's slot 0x94, RW 0x86D3F3: a member has the status ENCLOSED
bool hasEnclosedMember(const Object &horde)
{
	static const int enclosed = ObjectTemplateInfoBuilder::objectStatusIndex("ENCLOSED");
	const ContainModuleInterface::ContainedItemsList *members = horde.getContain()->getContainedItemsList();
	if (!members || enclosed < 0)
	{
		return false;
	}
	for (const Object *member : *members)
	{
		if (member && member->testStatus((unsigned)enclosed))
		{
			return true;
		}
	}
	return false;
}

// the horde contain's slot 0xA4, RW 0x86F9CA: a member that was let go still exists
bool hasMemberOnTheWay(const HordeContainInterface &contain, const GameLogic &logic)
{
	for (ObjectID id : contain.membersEntering())
	{
		if (logic.findObjectByID(id))
		{
			return true;
		}
	}
	return false;
}
} // namespace

// RW 0x82D7F2 (its null tests aside), in its order
bool HordeWorkerAIUpdate::canRepairObject(const Object &horde, const Object &structure, CommandSourceType source)
{
	if (horde.getTemplate()->getName() == "MordorWorker" || horde.getRelationship(structure) != ALLIES)
	{
		return false;
	}
	if (horde.getControllingPlayer() != structure.getControllingPlayer())
	{
		return false; // S-1282: not retail's, see the header
	}
	if (structure.isDestroyed() || (structure.isEffectivelyDead() && !keepsSelectableWhenDead(structure)))
	{
		return false;
	}
	if (structure.isKindOfName("BRIDGE") || structure.isKindOfName("BRIDGE_TOWER") || horde.isUnderConstruction() || structure.isUnderConstruction() ||
	    structure.isKindOfName("REBUILD_HOLE") || !horde.isKindOfName("DOZER") || !structure.isKindOfName("STRUCTURE"))
	{
		return false;
	}
	const BodyModuleInterface *body = structure.getBodyModule();
	if (!body || body->getHealth() == body->getMaxHealth() || structure.isKindOfName("WALL_UPGRADE"))
	{
		return false;
	}
	// GettingBuiltBehavior slot 9, RW 0x8564F6: a structure without a WorkerName (a wall) builds itself
	const auto *built = dynamic_cast<const GettingBuiltBehavior *>(structure.findModule("GettingBuiltBehavior"));
	if (built && built->data()->m_workerName.empty())
	{
		return false;
	}
	if (source != CMD_FROM_SCRIPT && ShroudManager::isShroudedForAction(horde, structure)) // RW 0x82C167
	{
		return false;
	}
	if (horde.getContainedBy()) // + 0x27C
	{
		return false;
	}
	// RW 0x68B8D3
	const ObjectID healer = horde.logic().getFrame() > structure.soleHealingBenefactorExpiry() ? (ObjectID)INVALID_ID : structure.soleHealingBenefactor();
	return healer == INVALID_ID || healer == horde.getID();
}

void HordeWorkerAIUpdate::stopWorking()
{
	if (m_repairTarget != INVALID_ID)
	{
		HordeContainInterface *contain = hordeContainOf(*getObject());
		if (contain && hasMemberOnTheWay(*contain, getObject()->logic()))
		{
			contain->returnToFormation(true); // slot 0x10
		}
	}
	m_approachTarget = INVALID_ID;
	m_repairTarget = INVALID_ID;
	m_enterTarget = INVALID_ID;
	m_working = false;
}

void HordeWorkerAIUpdate::updateWorkingFlag()
{
	const GameLogic &logic = getObject()->logic();
	if (!logic.findObjectByID(m_approachTarget) && !logic.findObjectByID(m_repairTarget) && !logic.findObjectByID(m_enterTarget))
	{
		m_working = false;
	}
}

void HordeWorkerAIUpdate::moveToStructure(Object &structure, CommandSourceType source)
{
	m_working = true;
	m_approachTarget = structure.getID();
	m_repairTarget = structure.getID();
	const Object &horde = *getObject();
	const Coord3D &from = *horde.getPosition();
	const Coord3D &to = *structure.getPosition();
	Coord3D dir{ SimMath::subf32(from.x, to.x), SimMath::subf32(from.y, to.y), SimMath::subf32(from.z, to.z) };
	ObjectKnockback::normalize(dir); // RW 0x403175
	const float reach = SimMath::addf32(CombatQueries::boundingCircleRadius(horde), CombatQueries::boundingCircleRadius(structure));
	const Coord3D goal{ SimMath::addf32(to.x, SimMath::mulf32(reach, dir.x)), SimMath::addf32(to.y, SimMath::mulf32(reach, dir.y)), to.z };
	moveWithoutCommand(goal, source); // RW 0x661F85: the body of the move command, not a command (which would end the repair)
}

void HordeWorkerAIUpdate::sendMembersToRepair(Object &structure, CommandSourceType source)
{
	Object &horde = *getObject();
	HordeContainInterface *contain = hordeContainOf(horde);
	if (!contain || !canRepairObject(horde, structure, source))
	{
		return;
	}
	const ContainModuleInterface::ContainedItemsList *list = horde.getContain()->getContainedItemsList();
	if (!list)
	{
		return;
	}
	const std::vector<Object *> members(list->begin(), list->end()); // RW 0x76CB49: a copy, the loop takes members out
	for (Object *member : members)
	{
		if (!member->isKindOfName("DOZER"))
		{
			continue;
		}
		contain->releaseMemberForGarrison(member); // slot 0xA8
		// RW 0x7714C1 aiRepair(structure, CMD_FROM_AI)
		DozerAIUpdate *dozer = dynamic_cast<DozerAIUpdate *>(member->getAIUpdateInterface());
		if (dozer && dozer->acceptCommand(CMD_FROM_AI, 0x13))
		{
			dozer->repair(structure);
		}
		m_repairTarget = structure.getID();
	}
}

UpdateSleepTime HordeWorkerAIUpdate::update()
{
	Object &horde = *getObject();
	HordeContainInterface *contain = hordeContainOf(horde);
	if (!contain)
	{
		return UPDATE_SLEEP_FOREVER;
	}
	updateWorkingFlag();
	const GameLogic &logic = horde.logic();
	if (m_approachTarget != INVALID_ID)
	{
		Object *structure = logic.findObjectByID(m_repairTarget);
		if (!structure || structure->isEffectivelyDead())
		{
			aiIdle(CMD_FROM_AI); // RW 0x5E821A, a command: it ends the repair (commandAccepted)
		}
		else if (isIdle() && !hasEnclosedMember(horde))
		{
			sendMembersToRepair(*structure, CMD_FROM_AI); // it arrived
		}
		else
		{
			return HordeAIUpdate::update();
		}
		m_approachTarget = INVALID_ID;
		return UPDATE_SLEEP_NONE;
	}
	if (m_repairTarget != INVALID_ID)
	{
		const Object *structure = logic.findObjectByID(m_repairTarget);
		const BodyModuleInterface *body = structure ? structure->getBodyModule() : nullptr;
		if (!body || structure->isEffectivelyDead() || body->getHealth() == body->getMaxHealth()) // a mod may remove the InactiveBody of DefaultThingTemplate
		{
			contain->returnToFormation(true);
			m_repairTarget = INVALID_ID;
		}
		return UPDATE_SLEEP_NONE;
	}
	if (m_enterTarget != INVALID_ID)
	{
		if (Object *structure = logic.findObjectByID(m_enterTarget))
		{
			privateEnter(structure, CMD_FROM_AI); // RW 0x89E41F
		}
		m_enterTarget = INVALID_ID;
		return UPDATE_SLEEP_NONE;
	}
	return HordeAIUpdate::update();
}

bool HordeWorkerAIUpdate::aiRepair(Object &structure, CommandSourceType source)
{
	if (!allowedToRespondToCommand(source, 0x13) || m_repairTarget == structure.getID())
	{
		return false;
	}
	stopWorking();
	moveToStructure(structure, source);
	return true;
}

bool HordeWorkerAIUpdate::aiEnter(Object *container, CommandSourceType source)
{
	if (!allowedToRespondToCommand(source, 0x42) || !container)
	{
		return false;
	}
	stopWorking();
	const BodyModuleInterface *body = container->getBodyModule();
	if (body && body->getHealth() < body->getMaxHealth() && canRepairObject(*getObject(), *container, source))
	{
		m_enterTarget = container->getID();
		moveToStructure(*container, source);
		return true;
	}
	return hordeContainOf(*getObject()) && privateEnter(container, source);
}

void HordeWorkerAIUpdate::commandAccepted(CommandSourceType source, int command, Object *target)
{
	stopWorking();
	HordeAIUpdate::commandAccepted(source, command, target);
}

void HordeWorkerAIUpdate::crc(StateHasher &h) const
{
	HordeAIUpdate::crc(h);
	h.addU32(m_approachTarget);
	h.addU32(m_repairTarget);
	h.addU32(m_enterTarget);
	h.addBool(m_working);
}

// Version 1 is what the class wrote while it ran as the base AI: AIUpdateInterface's block. Its AI state (xferAIStateBody, loaded after the objects) is then
// AIUpdateInterface's too.
void HordeWorkerAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
	}
	else
	{
		HordeAIUpdate::xfer(x);
	}
	if (x.isLoading())
	{
		m_loadedBaseState = v.current < 2;
	}
}

void HordeWorkerAIUpdate::xferAIStateBody(Xfer &x)
{
	if (m_loadedBaseState && x.isLoading())
	{
		m_loadedBaseState = false; // first: a load that fails is undone from this class's own block (AIXfer::transaction)
		AIUpdateInterface::xferAIStateBody(x);
		m_approachTarget = m_repairTarget = m_enterTarget = INVALID_ID;
		m_working = false;
		return;
	}
	HordeAIUpdate::xferAIStateBody(x);
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	AIXfer::objectId(x, m_approachTarget, "horde worker ai: the object id approachTarget");
	AIXfer::objectId(x, m_repairTarget, "horde worker ai: the object id repairTarget");
	AIXfer::objectId(x, m_enterTarget, "horde worker ai: the object id enterTarget");
	x.xferBool(&m_working);
}

void HordeWorkerAIUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("HordeWorkerAIUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &info) -> std::unique_ptr<Module> {
		if (!thing->asObject() || !thing->asObject()->logic().aiWorld()) // as AIUpdateInterface::registerClasses
		{
			return makeUnportedModule(thing, data, info.name, info.type, info.interfaceMask);
		}
		return std::make_unique<HordeWorkerAIUpdate>(thing, data);
	});
}
