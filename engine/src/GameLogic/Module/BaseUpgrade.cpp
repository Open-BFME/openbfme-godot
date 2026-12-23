// OpenBFME. GPL-3.0.
// See GameLogic/Module/BaseUpgrade.h.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/BaseUpgrade.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define BU_OFF(m) (int)offsetof(BaseUpgradeModuleData, m)
const FieldParse kBaseUpgradeFields[] = { // RW 0xc6deb8 (BFME2 s_baseUpgradeModuleDataFieldParse)
	{ "BuildingTemplateName", INI::parseAsciiString, nullptr, BU_OFF(m_buildingTemplateName) },
	{ "PlacementPrefix", INI::parseAsciiString, nullptr, BU_OFF(m_placementPrefix) },
	{ "PlacementIndex", INI::parseInt, nullptr, BU_OFF(m_placementIndex) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef BU_OFF
} // namespace

void BaseUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kBaseUpgradeFields);
}

BaseUpgrade::BaseUpgrade(Thing *thing, const BaseUpgradeModuleData *data)
	: UpgradeModule(thing, data)
	, m_data(data)
{
	if (!m_data)
	{
		throw std::logic_error("BaseUpgrade: the module data is not typed (BaseUpgradeModuleData)");
	}
}

void BaseUpgrade::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<BaseUpgradeModuleData>("BaseUpgrade", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("BaseUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<BaseUpgrade>(thing, dynamic_cast<const BaseUpgradeModuleData *>(data));
		});
}

// Donor fact (BFME2 0x004B37CA): spawns BuildingTemplateName for the controlling player's default team,
// sets producer and builder to owner, places at placement bone (or owner position/orientation fallback),
// registers with pathfinder, and notifies player->onStructureCreated.
// Inference: headless simulation has no Drawable bone query, so placement uses owner position and orientation.
void BaseUpgrade::upgradeImplementation()
{
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	Player *player = obj->getControllingPlayer();
	if (!player)
	{
		return;
	}
	GameLogic &logic = obj->logic();
	const ThingTemplate *tmpl = logic.things().findTemplate(m_data->m_buildingTemplateName);
	if (!tmpl)
	{
		return;
	}

	const Coord3D pos = *obj->getPosition();
	const float angle = obj->getOrientation();

	ObjectStatusMaskType mask{};
	Object *building = logic.things().newObject(logic, tmpl, player->getDefaultTeam(), mask);
	if (!building)
	{
		return;
	}
	building->setProducer(obj);
	building->setBuilder(obj);
	building->setPosition(&pos);
	building->setOrientation(angle);
	if (AIWorld *ai = logic.aiWorld())
	{
		ai->addObjectToPathfindMap(*building);
	}
	Construction::onStructureCreated(*player, obj, *building);
}

// OpenBFME native snapshot (version 2).
// Version 1 is the pre-port UnportedBehaviorModule shell (interface mask 0x84 does not include UPDATE):
// xferBehaviorModule only.
// Version 2 follows donor BFME2 0x004B8710: delegates to UpgradeModule::xfer.
void BaseUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		if (x.isLoading())
		{
			setUpgradeExecuted(false);
		}
		return;
	}
	UpgradeModule::xfer(x);
}
