// OpenBFME. GPL-3.0.
// See GameLogic/Module/GarrisonUpgrade.h.

#include "GameLogic/Module/GarrisonUpgrade.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Construction.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>
#include <stdexcept>

namespace
{
const char *const kStopFoundation =
	"[S-4855] GarrisonUpgrade (RW 0x8B9A13 / 0x8B9A8C): the object's FoundationAIUpdate interface slot 2 (RW 0x8582DE) runs (Construction::setFoundationOccupant), but "
	"the object keeps no occupant: it has no CastleMemberBehavior (the port's home of the occupant, S-952) or it is a castle";

int garrisonCondition()
{
	static const int bit = Construction::modelConditionIndex("UPGRADE_GARRISON"); // 0x107
	return bit;
}
} // namespace

GarrisonUpgrade::GarrisonUpgrade(Thing *thing, const UpgradeModuleData *data)
	: UpgradeModule(thing, data)
{
}

void GarrisonUpgrade::setFoundationOccupied(bool occupied)
{
	Object *obj = getObject();
	if (!obj->getAIUpdateInterface())
	{
		return;
	}
	for (const std::unique_ptr<BehaviorModule> &module : obj->modules())
	{
		if (module->getFoundationAIUpdate())
		{
			if (!Construction::setFoundationOccupant(*obj, occupied ? obj->getID() : (ObjectID)INVALID_ID))
			{
				obj->logic().noteStop(kStopFoundation);
			}
			return;
		}
	}
}

void GarrisonUpgrade::upgradeImplementation()
{
	Object *obj = getObject();
	for (const std::unique_ptr<BehaviorModule> &module : obj->modules())
	{
		ContainModuleInterface *contain = module->getContain();
		if (contain && contain->isGarrisonable())
		{
			if (!obj->testModelCondition(garrisonCondition()))
			{
				obj->setModelConditionState(garrisonCondition(), true);
			}
			contain->setContainEnabled(true);
		}
	}
	setFoundationOccupied(true);
}

void GarrisonUpgrade::processUpgradeRemoval()
{
	Object *obj = getObject();
	for (const std::unique_ptr<BehaviorModule> &module : obj->modules())
	{
		ContainModuleInterface *contain = module->getContain();
		if (contain && contain->isGarrisonable())
		{
			if (obj->testModelCondition(garrisonCondition()))
			{
				obj->setModelConditionState(garrisonCondition(), false);
			}
			contain->resetContainEnabled();
		}
	}
	setFoundationOccupied(false);
	setUpgradeExecuted(false);
}

// Saved: UpgradeModule's executed flag; the class has no field of its own. Version 1 is the block of the unported shell: not executed, then a held upgrade runs.
void GarrisonUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		loadedFromShell();
		return;
	}
	UpgradeModule::xfer(x);
}

void GarrisonUpgrade::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<UpgradeModuleData>("GarrisonUpgrade", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("GarrisonUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const UpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("GarrisonUpgrade: the module data is not typed");
			}
			return std::make_unique<GarrisonUpgrade>(thing, typed);
		});
}
