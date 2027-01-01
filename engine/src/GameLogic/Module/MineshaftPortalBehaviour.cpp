// OpenBFME. GPL-3.0.
// See GameLogic/Module/MineshaftPortalBehaviour.h for the target facts.

#pragma GCC diagnostic ignored "-Winvalid-offsetof"

#include "GameLogic/Module/MineshaftPortalBehaviour.h"

#include "Common/INI.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/MineshaftPortalNetworkManager.h"
#include "GameLogic/Module/PortalModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>

void MineshaftPortalBehaviourModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	static const FieldParse fields[] = {
		{ "AllowEnemies", INI::parseBool, nullptr, (int)offsetof(MineshaftPortalBehaviourModuleData, m_allowEnemies) },
		{ "AllowNonSkirmishAIUnits", INI::parseBool, nullptr, (int)offsetof(MineshaftPortalBehaviourModuleData, m_allowNonSkirmishAIUnits) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(fields);
}

MineshaftPortalBehaviour *MineshaftPortalBehaviour::of(const Object *obj)
{
	if (obj)
	{
		for (const auto &m : obj->modules())
		{
			if (auto *portal = dynamic_cast<MineshaftPortalBehaviour *>(m.get()))
			{
				return portal;
			}
		}
	}
	return nullptr;
}

void MineshaftPortalBehaviour::addObjectToExit(const Object &obj)
{
	m_objectsToExit.push_back(obj.getID());
}

void MineshaftPortalBehaviour::createPortal()
{
	Object *obj = getObject();
	AIWorld *world = obj->logic().aiWorld();
	const Player *player = obj->getControllingPlayer();
	if (m_portalCreated || !world || !player)
	{
		return;
	}
	const Coord2D offset = PortalModules::portalOffset(*obj);
	PathfindWaypoint w;
	w.pos.x = SimMath::addf32(obj->getPosition()->x, offset.x);
	w.pos.y = SimMath::addf32(obj->getPosition()->y, offset.y);
	w.pos.z = obj->logic().getGroundHeight(w.pos.x, w.pos.y);
	w.type = PWAYPOINT_MINESHAFT;
	w.owner = (PathfindObjectID)obj->getID();
	w.allowEnemies = m_data->m_allowEnemies;
	w.allowNonSkirmishAI = m_data->m_allowNonSkirmishAIUnits;
	m_waypoint = world->pathfinder().createWaypoint(w, false); // RW 0x7751FC: not in the pathfinder yet
	if (m_waypoint == PathfindWaypoint::NO_ID)
	{
		return;
	}
	obj->logic().mineshafts().addPortal(m_waypoint, *player);
	m_portalCreated = true;
}

void MineshaftPortalBehaviour::destroyPortal()
{
	if (!m_portalCreated)
	{
		return;
	}
	Object *obj = getObject();
	obj->logic().mineshafts().removePortal(m_waypoint, obj->getControllingPlayer());
	if (AIWorld *world = obj->logic().aiWorld())
	{
		world->pathfinder().destroyWaypoint(m_waypoint);
	}
	m_waypoint = PathfindWaypoint::NO_ID;
	m_portalCreated = false;
}

void MineshaftPortalBehaviour::onDie(const DieModuleInterface::Event &event)
{
	(void)event;
	destroyPortal();
	m_needsBuildComplete = true;
}

UpdateSleepTime MineshaftPortalBehaviour::update()
{
	if (m_needsBuildComplete)
	{
		return UPDATE_SLEEP_NONE;
	}
	Object *us = getObject();
	ContainModuleInterface *contain = us->getContain();
	if (!contain)
	{
		us->logic().reportError("MineshaftPortalBehaviour: " + us->getTemplate()->getName() + " has no container for its portal to lead into");
		return UPDATE_SLEEP_FOREVER;
	}
	createPortal();
	if (m_objectsToExit.empty())
	{
		return UPDATE_SLEEP_NONE;
	}
	using Items = ContainModuleInterface::ContainedItemsList;
	const Items *list = contain->getContainedItemsList();
	const Items inside = list ? *list : Items();
	auto toldToLeave = [&](ObjectID id) {
		// Port note: retail RW 0x775F26 / BFME2 0x773BC6 leaves destroyed IDs in m_objectsToExit forever; drop missing
		// or destroyed objects here (like CaveSystem::forget) so dead units are not scanned and saved indefinitely.
		const Object *queued = us->logic().findObjectByID(id);
		if (!queued || queued->isDestroyed() || queued->isEffectivelyDead())
		{
			return true;
		}
		const auto item = std::find_if(inside.begin(), inside.end(), [&](const Object *o) { return o->getID() == id; });
		if (item == inside.end())
		{
			return false; // still on its way here
		}
		Object *obj = *item;
		const bool isHorde = obj->isKindOfName("HORDE");
		if (isHorde && obj->getContain())
		{
			const HordeContainInterface *horde = obj->getContain()->getHordeContainInterface();
			if (horde && !horde->allMembersEntered())
			{
				return false;
			}
		}
		if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
		{
			isHorde ? ai->aiHordeExit(us, CMD_FROM_AI) : ai->aiExit(us, CMD_FROM_AI);
		}
		return true;
	};
	for (size_t i = 0; i < m_objectsToExit.size();)
	{
		if (toldToLeave(m_objectsToExit[i]))
		{
			m_objectsToExit.erase(m_objectsToExit.begin() + (std::ptrdiff_t)i);
		}
		else
		{
			++i;
		}
	}
	return UPDATE_SLEEP_NONE;
}

void MineshaftPortalBehaviour::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addI32(m_waypoint);
	h.addBool(m_portalCreated);
	h.addBool(m_needsBuildComplete);
	h.addU32((std::uint32_t)m_objectsToExit.size());
	for (const ObjectID id : m_objectsToExit)
	{
		h.addU32((std::uint32_t)id);
	}
}

// RW 0x775D6F (BFME2 0x773A0F), OpenBFME native framing (S-4190): the UpdateModule's part, the waypoint's id, created, not built, the waiting objects
void MineshaftPortalBehaviour::xfer(Xfer &x)
{
	xferUpdateModule(x);
	SnapshotXfer::version(x, 1, 1);
	x.xferInt(&m_waypoint);
	x.xferBool(&m_portalCreated);
	x.xferBool(&m_needsBuildComplete);
	SnapshotXfer::ids(x, m_objectsToExit);
}

void MineshaftPortalBehaviour::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<MineshaftPortalBehaviourModuleData>("MineshaftPortalBehaviour", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("MineshaftPortalBehaviour", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const MineshaftPortalBehaviourModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("MineshaftPortalBehaviour: the module data is not typed");
			}
			return std::make_unique<MineshaftPortalBehaviour>(thing, typed);
		});
}
