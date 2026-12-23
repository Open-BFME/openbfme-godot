// OpenBFME. GPL-3.0.
// See GameLogic/Module/MaxHealthUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/MaxHealthUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "GameLogic/SimMath.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0xC6F24C / BFME2 MaxHealthChangeTypeNames
const char *const kMaxHealthChangeTypeNames[] = {
	"SAME_CURRENTHEALTH",
	"PRESERVE_RATIO",
	"ADD_CURRENT_HEALTH_TOO",
	"NONE",
	"HOLD",
	"KILL",
	"SPAWN",
	nullptr
};

#define MHU_OFF(m) (int)offsetof(MaxHealthUpgradeModuleData, m)
const FieldParse kMaxHealthUpgrade[] = { // RW 0xC6F24C
	{ "AddMaxHealth", INI::parseReal, nullptr, MHU_OFF(m_addMaxHealth) },
	{ "ChangeType", INI::parseIndexList, kMaxHealthChangeTypeNames, MHU_OFF(m_changeType) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef MHU_OFF
} // namespace

void MaxHealthUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kMaxHealthUpgrade);
}

void MaxHealthUpgrade::upgradeImplementation()
{
	// BFME2 0x004B6357 (MaxHealthUpgrade.cpp)
	if (BodyModuleInterface *body = getObject()->getBodyModule())
	{
		body->setMaxHealth(SimMath::addf32(body->getMaxHealth(), m_data->m_addMaxHealth), m_data->m_changeType);
	}
}

void MaxHealthUpgrade::processUpgradeRemoval()
{
	// BFME2 0x004B638A (MaxHealthUpgrade.cpp)
	if (BodyModuleInterface *body = getObject()->getBodyModule())
	{
		body->setMaxHealth(SimMath::subf32(body->getMaxHealth(), m_data->m_addMaxHealth), m_data->m_changeType);
	}
}

void MaxHealthUpgrade::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	UpgradeModule::xfer(x);
}

void MaxHealthUpgrade::registerClass(ModuleFactory &factory)
{
	// RW 0x65A66A / create RW 0x65021C / createData RW 0x650254
	factory.bindTypedData<MaxHealthUpgradeModuleData>("MaxHealthUpgrade", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("MaxHealthUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const MaxHealthUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("MaxHealthUpgrade: the module data is not typed");
			}
			return std::make_unique<MaxHealthUpgrade>(thing, typed);
		});
}
