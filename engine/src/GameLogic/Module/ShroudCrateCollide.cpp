// OpenBFME. GPL-3.0.
// See GameLogic/Module/ShroudCrateCollide.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/ShroudCrateCollide.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/System/ShroudManager.h"

#include <memory>
#include <stdexcept>

bool ShroudCrateCollide::executeCrateBehavior(Object &other)
{
	// BFME2 0x004BCB26 (ShroudCrateCollide.cpp): reveal the entire map for other's controlling player (RW 0xB4F570).
	if (Player *cratePlayer = other.getControllingPlayer())
	{
		if (ShroudManager *shroud = other.logic().shroud())
		{
			shroud->revealMapForPlayer(cratePlayer->getPlayerIndex());
		}
	}
	return true;
}

void ShroudCrateCollide::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferCrateCollide(x);
}

void ShroudCrateCollide::registerClass(ModuleFactory &factory)
{
	// RW 0x65AFE2 / create RW 0x650F59 / createData RW 0x650E7D
	factory.bindTypedData<CrateCollideModuleData>("ShroudCrateCollide", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("ShroudCrateCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CrateCollideModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("ShroudCrateCollide: the module data is not typed");
			}
			return std::make_unique<ShroudCrateCollide>(thing, typed);
		});
}
