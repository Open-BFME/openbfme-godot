// OpenBFME. GPL-3.0.
// See GameLogic/Module/LocomotorSetUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/LocomotorSetUpgrade.h"

#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define LSU_OFF(m) (int)offsetof(LocomotorSetUpgradeModuleData, m)
const FieldParse kLocomotorSetUpgrade[] = { // RW 0xC08844 (KillLocomotorUpgrade, RW 0x42E558)
	{ "KillLocomotorUpgrade", INI::parseBool, nullptr, LSU_OFF(m_killLocomotorUpgrade) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef LSU_OFF
} // namespace

void LocomotorSetUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kLocomotorSetUpgrade);
}

void LocomotorSetUpgrade::upgradeImplementation()
{
	// BFME2 0x004B3F58 (LocomotorSetUpgrade.cpp): enable upgraded locomotors unless KillLocomotorUpgrade is true
	if (AIUpdateInterface *ai = getObject()->getAIUpdateInterface())
	{
		ai->setLocomotorUpgrade(!m_data->m_killLocomotorUpgrade);
	}
}

void LocomotorSetUpgrade::processUpgradeRemoval()
{
	// BFME2 0x004B3F7B (LocomotorSetUpgrade.cpp): always clear upgraded locomotors on removal
	if (AIUpdateInterface *ai = getObject()->getAIUpdateInterface())
	{
		ai->setLocomotorUpgrade(false);
	}
}

// RW 0x8BC857 / BFME2 0x8B8710: a version, then UpgradeModule::xfer (no extra state beyond UpgradeModule). OpenBFME version 2 is that layout. Version 1 is
// the block of the unported shell (UnportedBehaviorModule::xfer: the BehaviorModule block alone) in saves made before the port: it loads not executed, so
// the object's next upgrade walk (Object::updateUpgradeModules, RW 0x6936FE) runs the upgrade the object holds.
void LocomotorSetUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		setUpgradeExecuted(false);
		return;
	}
	UpgradeModule::xfer(x);
}

void LocomotorSetUpgrade::registerClass(ModuleFactory &factory)
{
	// RW 0x65A4E2 / create RW 0x64FCCD / createData RW 0x65445A
	factory.bindTypedData<LocomotorSetUpgradeModuleData>("LocomotorSetUpgrade", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("LocomotorSetUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const LocomotorSetUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("LocomotorSetUpgrade: the module data is not typed");
			}
			return std::make_unique<LocomotorSetUpgrade>(thing, typed);
		});
}
