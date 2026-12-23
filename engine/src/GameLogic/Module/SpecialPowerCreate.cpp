// OpenBFME. GPL-3.0.
// See GameLogic/Module/SpecialPowerCreate.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/SpecialPowerCreate.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <stdexcept>

void SpecialPowerCreateModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

void SpecialPowerCreate::onBuildComplete()
{
	// BFME2 0x004B93EF (SpecialPowerCreate.cpp)
	if (!m_needToRunOnBuildComplete)
	{
		return;
	}
	m_needToRunOnBuildComplete = false;
	Object *obj = getObject();
	if (!obj)
	{
		return;
	}
	for (const std::unique_ptr<BehaviorModule> &mod : obj->modules())
	{
		if (SpecialPowerModuleInterface *power = mod->getSpecialPower())
		{
			power->onScienceAcquired(); // slot 0x1C (RW 0x896B56 / BFME2 0x004933C2 onSpecialPowerCreation)
		}
	}
}

void SpecialPowerCreate::crc(StateHasher &hasher) const
{
	BehaviorModule::crc(hasher);
	hasher.addBool(m_needToRunOnBuildComplete);
}

void SpecialPowerCreate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
	x.xferBool(&m_needToRunOnBuildComplete);
}

void SpecialPowerCreate::registerClass(ModuleFactory &factory)
{
	// RW 0x65AC92 / create RW 0x6509ED / createData RW 0x708243
	factory.bindTypedData<SpecialPowerCreateModuleData>("SpecialPowerCreate", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("SpecialPowerCreate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SpecialPowerCreateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("SpecialPowerCreate: the module data is not typed");
			}
			return std::make_unique<SpecialPowerCreate>(thing, typed);
		});
}
