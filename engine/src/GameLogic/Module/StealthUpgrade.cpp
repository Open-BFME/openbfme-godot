// OpenBFME. GPL-3.0.
// See GameLogic/Module/StealthUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/StealthUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

#include <memory>
#include <stdexcept>

namespace
{
unsigned canStealthBit()
{
	static const int kCanStealth = ObjectTemplateInfoBuilder::objectStatusIndex("CAN_STEALTH"); // 0x12
	return static_cast<unsigned>(kCanStealth);
}
} // namespace

void StealthUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
}

void StealthUpgrade::upgradeImplementation()
{
	// BFME2 0x004B53C5 (StealthUpgrade.cpp)
	getObject()->setStatus(canStealthBit(), true);
}

void StealthUpgrade::processUpgradeRemoval()
{
	// BFME2 0x004B53D2 (StealthUpgrade.cpp)
	getObject()->setStatus(canStealthBit(), false);
}

void StealthUpgrade::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	UpgradeModule::xfer(x);
}

void StealthUpgrade::registerClass(ModuleFactory &factory)
{
	// RW 0x65A472 / create RW 0x64FEB8 / createData RW 0x654B02
	factory.bindTypedData<StealthUpgradeModuleData>("StealthUpgrade", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("StealthUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const StealthUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("StealthUpgrade: the module data is not typed");
			}
			return std::make_unique<StealthUpgrade>(thing, typed);
		});
}
