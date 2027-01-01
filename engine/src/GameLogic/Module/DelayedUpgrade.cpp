// OpenBFME. GPL-3.0.
// See GameLogic/Module/DelayedUpgrade.h.

#include "GameLogic/Module/DelayedUpgrade.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
// RW 0xC0878C
const FieldParse kDelayedUpgradeFieldParse[] = {
	{ "DelayTime", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(DelayedUpgradeModuleData, m_delayTime) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void DelayedUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kDelayedUpgradeFieldParse);
}

DelayedUpgrade::DelayedUpgrade(Thing *thing, const DelayedUpgradeModuleData *data)
	: UpgradeModule(thing, data)
	, m_data(data)
{
}

void DelayedUpgrade::upgradeImplementation()
{
	for (const std::unique_ptr<BehaviorModule> &module : getObject()->modules())
	{
		DelayedUpgradeUpdateInterface *delayed = module->getDelayedUpgradeUpdateInterface();
		if (delayed && delayed->isTriggeredBy(m_data->m_activationMask))
		{
			delayed->setDelay(m_data->m_delayTime);
		}
	}
}

// Saved: UpgradeModule's executed flag; the class has no field of its own. Version 1 is the block of the unported shell: not executed, then a held upgrade runs.
void DelayedUpgrade::xfer(Xfer &x)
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

void DelayedUpgrade::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<DelayedUpgradeModuleData>("DelayedUpgrade", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("DelayedUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DelayedUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DelayedUpgrade: the module data is not typed");
			}
			return std::make_unique<DelayedUpgrade>(thing, typed);
		});
}
