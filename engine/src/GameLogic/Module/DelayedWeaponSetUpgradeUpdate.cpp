// OpenBFME. GPL-3.0.
// See GameLogic/Module/DelayedWeaponSetUpgradeUpdate.h.

#include "GameLogic/Module/DelayedWeaponSetUpgradeUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <memory>
#include <stdexcept>

DelayedWeaponSetUpgradeUpdate::DelayedWeaponSetUpgradeUpdate(Thing *thing, const DelayedWeaponSetUpgradeUpdateModuleData *data)
	: UpdateModule(thing, data)
{
}

// Saved: UpdateModule's next call frame; the class has no field of its own. Version 1 is the block of the unported shell, with the shell's call count
// (it slept for good; the loaded module sleeps on, which changes nothing: its update does nothing).
void DelayedWeaponSetUpgradeUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t shellCalls = 0;
		x.xferUnsignedInt(&shellCalls);
	}
}

void DelayedWeaponSetUpgradeUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<DelayedWeaponSetUpgradeUpdateModuleData>("DelayedWeaponSetUpgradeUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("DelayedWeaponSetUpgradeUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DelayedWeaponSetUpgradeUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DelayedWeaponSetUpgradeUpdate: the module data is not typed");
			}
			return std::make_unique<DelayedWeaponSetUpgradeUpdate>(thing, typed);
		});
}
