// OpenBFME. GPL-3.0.
// See GameLogic/Module/RunOffMapBehavior.h for the target facts and the addresses.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/RunOffMapBehavior.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
const float kRunDistance = 500.0f; // RW 0xBDD97C / BFME2 0xBC7A54

const FieldParse kFields[] = {
	{ "RunToLocation", INI::parseCoord2D, nullptr, (int)offsetof(RunOffMapBehaviorModuleData, m_runToLocation) },
	{ "RequiresSpecificTrigger", INI::parseBool, nullptr, (int)offsetof(RunOffMapBehaviorModuleData, m_requiresSpecificTrigger) },
	{ "RunOffMapWaypointName", INI::parseAsciiString, nullptr, (int)offsetof(RunOffMapBehaviorModuleData, m_runOffMapWaypointName) },
	{ "DieOnMap", INI::parseBool, nullptr, (int)offsetof(RunOffMapBehaviorModuleData, m_dieOnMap) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void RunOffMapBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFields);
}

void RunOffMapBehavior::onObjectCreated()
{
	if (!m_data->m_requiresSpecificTrigger)
	{
		triggerFlee();
	}
}

void RunOffMapBehavior::triggerFlee()
{
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	if (!ai) // RW 0x86541B
	{
		return;
	}
	GameLogic &logic = obj->logic();
	Coord3D target;
	const Waypoint *waypoint = logic.terrain() ? logic.terrain()->findWaypointByName(m_data->m_runOffMapWaypointName) : nullptr;
	if (waypoint)
	{
		target = waypoint->location;
	}
	else
	{
		const float angle = obj->getOrientation(); // RW 0x70B9E0: the unit direction
		target.x = SimMath::addf32(obj->getPosition()->x, SimMath::mulf32(SimMath::cosDet(angle), kRunDistance));
		target.y = SimMath::addf32(obj->getPosition()->y, SimMath::mulf32(SimMath::sinDet(angle), kRunDistance));
		target.z = logic.getGroundHeight(target.x, target.y);
	}
	if (!logic.aiWorld()->pathfinder().quickDoesPathExist(ai->adapter(), obj->getPosition(), &target, nullptr)) // RW 0x8654CA
	{
		creditLastDamager(*obj);
		obj->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL); // RW 0x865512
		return;
	}
	ai->aiRunOffMap(target, m_data->m_dieOnMap, CMD_FROM_AI); // RW 0x865519 .. 0x86552F
	obj->setStatus((unsigned)CombatNames::status("FLEE_OFF_MAP"), true);                  // RW 0x86553A: 0x32
	obj->setModelConditionState(CombatNames::modelCondition("RUNNING_OFF_MAP"), true); // RW 0x86554C: 0xFC
}

void RunOffMapBehavior::creditLastDamager(Object &victim)
{
	if (const ActiveBody *body = dynamic_cast<const ActiveBody *>(victim.getBodyModule()))
	{
		if (Object *killer = victim.logic().findObjectByID(body->lastDamager()))
		{
			killer->scoreTheKill(victim, 1);
		}
	}
}

// RW 0x699282
bool RunOffMapBehavior::runOffMapOrDie(Object &obj)
{
	RunOffMapBehavior *run = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if ((run = dynamic_cast<RunOffMapBehavior *>(m.get()))) // the behaviour interface's slot 0x8C
		{
			break;
		}
	}
	creditLastDamager(obj);
	if (!run)
	{
		obj.kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL); // RW 0x699325
		return false;
	}
	if (Object *holder = obj.getContainedBy())
	{
		ContainModuleInterface *contain = holder->getContain();
		if (contain && contain->getHordeContainInterface())
		{
			contain->removeFromContain(&obj); // RW 0x699312 -> RW 0x87393E
		}
	}
	run->triggerFlee(); // RW 0x699319
	return true;
}

// RW 0x9933FE: a version and BehaviorModule's block, which is also what the unported shell wrote (UnportedBehaviorModule::xfer), so older saves load unchanged
void RunOffMapBehavior::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	xferBehaviorModule(x);
}

void RunOffMapBehavior::registerClass(ModuleFactory &factory)
{
	static const char kName[] = "RunOffMapBehavior";
	factory.bindTypedData<RunOffMapBehaviorModuleData>(kName, MODULETYPE_BEHAVIOR);
	factory.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const RunOffMapBehaviorModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("RunOffMapBehavior: the module data is not typed (RunOffMapBehaviorModuleData)");
		}
		return std::make_unique<RunOffMapBehavior>(thing, typed);
	});
}
