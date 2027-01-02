// OpenBFME. GPL-3.0. Object creation and body-state change: RW 0x008BD947 / 0x008BD9C3; BFME2 0x008B97E2 / 0x008B985E.

#include "GameLogic/Module/BoneFXDamage.h"

#include "Common/INIException.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/BoneFXUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <memory>

void BoneFXDamage::onObjectCreated()
{
	if (!getObject()->findModule("BoneFXUpdate"))
	{
		throw INIException(3, "BoneFXDamage requires BoneFXUpdate");
	}
}

void BoneFXDamage::onBodyDamageStateChange(const DamageInfo *, BodyDamageType oldState, BodyDamageType newState)
{
	if (auto *module = dynamic_cast<BoneFXUpdate *>(getObject()->findModule("BoneFXUpdate")))
	{
		module->changeBodyDamageState(oldState, newState);
	}
}

void BoneFXDamage::crc(StateHasher &hasher) const { BehaviorModule::crc(hasher); }

void BoneFXDamage::xfer(Xfer &x)
{
	// Saves only the inherited BehaviorModule state; BoneFXUpdate owns the transition timers and particle slots.
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void BoneFXDamage::registerClass(ModuleFactory &factory)
{
	factory.bindModuleProc("BoneFXDamage", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			return std::make_unique<BoneFXDamage>(thing, data);
		});
}
