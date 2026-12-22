// OpenBFME. GPL-3.0.
// See GameLogic/Module/LocomotorSetUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/LocomotorSetUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Thing/ModuleFactory.h"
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

// BFME2 0x004B8710: version (1, 1), then UpgradeModule::xfer (no extra state beyond UpgradeModule)
void LocomotorSetUpgrade::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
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
