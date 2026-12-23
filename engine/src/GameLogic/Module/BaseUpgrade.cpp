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
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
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
// sets producer and builder to owner, places at placement bone PlacementPrefix[PlacementIndex] (falling back
// to owner position/orientation when bone index is out of range), registers with pathfinder, and notifies
// player->onStructureCreated.
void BaseUpgrade::upgradeImplementation()
{
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	GameLogic &logic = obj->logic();
	const std::string ownerName = obj->getTemplate() ? obj->getTemplate()->getName() : std::string("<unknown>");
	Player *player = obj->getControllingPlayer();
	if (!player)
	{
		logic.reportError("BaseUpgrade of " + ownerName + ": owner has no controlling player; cannot spawn '" + m_data->m_buildingTemplateName + "'");
		return;
	}
	const ThingTemplate *tmpl = logic.things().findTemplate(m_data->m_buildingTemplateName);
	if (!tmpl)
	{
		logic.reportError("BaseUpgrade of " + ownerName + ": BuildingTemplateName '" + m_data->m_buildingTemplateName + "' is not a known template");
		return;
	}

	Coord3D pos = *obj->getPosition();
	float angle = obj->getOrientation();

	ProjectileLaunchOffsets *provider = logic.combat().launchOffsets();
	if (!provider)
	{
		if (!m_data->m_placementPrefix.empty())
		{
			logic.reportError("BaseUpgrade of " + ownerName + ": no bone provider is installed (no W3D assets), so placement bones '" +
				m_data->m_placementPrefix + "' cannot be resolved; falling back to owner transform");
		}
	}
	else if (!m_data->m_placementPrefix.empty())
	{
		bool resolved = false;
		float selectedBone[12]{};
		const int index = m_data->m_placementIndex;
		if (index == 0)
		{
			resolved = provider->singleLogicalBone(*obj, m_data->m_placementPrefix, selectedBone);
		}
		else if (index > 0)
		{
			constexpr int kMaxPlacementBones = 32;
			float bones[kMaxPlacementBones][12];
			const int count = provider->multiLogicalBones(*obj, m_data->m_placementPrefix, obj->getModelConditionBits(), kMaxPlacementBones, bones);
			if (index <= count)
			{
				for (int i = 0; i < 12; ++i)
				{
					selectedBone[i] = bones[index - 1][i];
				}
				resolved = true;
			}
		}

		if (resolved)
		{
			const float *t = obj->getBasis();
			const Coord3D &p = *obj->getPosition();
			const float tt[3] = { p.x, p.y, p.z };
			const float *b = selectedBone;
			float w[3];
			for (int r = 0; r < 3; ++r)
			{
				const float v = SimMath::addf32(SimMath::mulf32(t[r * 3 + 2], b[11]), SimMath::mulf32(t[r * 3 + 1], b[7]));
				w[r] = SimMath::addf32(SimMath::addf32(v, SimMath::mulf32(t[r * 3 + 0], b[3])), tt[r]);
			}
			const float m00 = SimMath::addf32(SimMath::addf32(SimMath::mulf32(t[2], b[8]), SimMath::mulf32(t[1], b[4])), SimMath::mulf32(t[0], b[0]));
			const float m10 = SimMath::addf32(SimMath::addf32(SimMath::mulf32(t[5], b[8]), SimMath::mulf32(t[4], b[4])), SimMath::mulf32(t[3], b[0]));
			pos = Coord3D{ w[0], w[1], w[2] };
			angle = (float)SimMath::atan2d(m10, m00);
		}
		else
		{
			logic.reportError("BaseUpgrade of " + ownerName + ": placement bone '" + m_data->m_placementPrefix +
				"' index " + std::to_string(index) + " was not found; falling back to owner transform");
		}
	}

	ObjectStatusMaskType mask{};
	Object *building = logic.things().newObject(logic, tmpl, player->getDefaultTeam(), mask);
	if (!building)
	{
		logic.reportError("BaseUpgrade of " + ownerName + ": failed to create '" + m_data->m_buildingTemplateName + "'");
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
