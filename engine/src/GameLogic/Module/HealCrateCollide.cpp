// OpenBFME. GPL-3.0.
// See GameLogic/Module/HealCrateCollide.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/HealCrateCollide.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <stdexcept>

namespace
{
constexpr float kHugeDamageAmount = 999999.0f; // ZH / BFME2 HUGE_DAMAGE_AMOUNT
} // namespace

bool HealCrateCollide::executeCrateBehavior(Object &other)
{
	// BFME2 0x004BC8B9 (HealCrateCollide.cpp): heal all objects belonging to other's controlling player.
	if (Player *cratePlayer = other.getControllingPlayer())
	{
		for (Object *obj = other.logic().getFirstObject(); obj; obj = obj->getNextObject())
		{
			if (!obj->isDestroyed() && obj->getControllingPlayer() == cratePlayer)
			{
				obj->attemptHealing(kHugeDamageAmount, nullptr);
			}
		}
	}
	return true;
}

void HealCrateCollide::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferCrateCollide(x);
}

void HealCrateCollide::registerClass(ModuleFactory &factory)
{
	// RW 0x65AF78 / create RW 0x650ECE / createData RW 0x650E7D
	factory.bindTypedData<CrateCollideModuleData>("HealCrateCollide", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("HealCrateCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CrateCollideModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("HealCrateCollide: the module data is not typed");
			}
			return std::make_unique<HealCrateCollide>(thing, typed);
		});
}
