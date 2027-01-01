// OpenBFME. GPL-3.0.
// See GameLogic/Module/EvacuateGarrisonSpecialPower.h.

#include "GameLogic/Module/EvacuateGarrisonSpecialPower.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>
#include <stdexcept>

EvacuateGarrisonSpecialPower::EvacuateGarrisonSpecialPower(Thing *thing, const SpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
{
}

void EvacuateGarrisonSpecialPower::finishAfterPacking()
{
	SpecialAbilityUpdate::finishAfterPacking();
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAIUpdateInterface();
	Object *destination = ai ? target() : nullptr;
	if (!destination)
	{
		return;
	}
	static const int kCanEnterAnything = ObjectTemplateInfoBuilder::objectStatusIndex("CAN_ENTER_ANYTHING"); // 0x5D
	obj->setStatus((unsigned)kCanEnterAnything, true);
	ai->aiEnter(destination, ai->lastCommandSource());
}

// Saved: SpecialAbilityUpdate's state; the class has no field of its own. Version 1 is the block of the unported shell.
void EvacuateGarrisonSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferFromUpdateShell(x);
		return;
	}
	SpecialAbilityUpdate::xfer(x);
}

void EvacuateGarrisonSpecialPower::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<SpecialAbilityUpdateModuleData>("EvacuateGarrisonSpecialPower", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("EvacuateGarrisonSpecialPower", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SpecialAbilityUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("EvacuateGarrisonSpecialPower: the module data is not typed");
			}
			return std::make_unique<EvacuateGarrisonSpecialPower>(thing, typed);
		});
}
