// OpenBFME. GPL-3.0.
// See GameLogic/Module/DefectorSpecialPower.h.

#include "GameLogic/Module/DefectorSpecialPower.h"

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
// RW 0xC733E4 / BFME2 0x0085C764
const FieldParse kDefectorFieldParse[] = {
	{ "FatCursorRadius", INI::parseReal, nullptr, (int)offsetof(DefectorSpecialPowerModuleData, m_fatCursorRadius) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void DefectorSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialPowerModuleData::buildFieldParse(p);
	p.add(kDefectorFieldParse);
}

DefectorSpecialPower::DefectorSpecialPower(Thing *thing, const DefectorSpecialPowerModuleData *data)
	: SpecialPowerModule(thing, data)
{
}

void DefectorSpecialPower::doSpecialPowerAtObject(Object *target, unsigned options)
{
	if (getObject()->getDisabledMask() != DISABLEDMASK_NONE || !target)
	{
		return;
	}
	SpecialPowerModule::doSpecialPowerAtObject(target, options);
}

void DefectorSpecialPower::doSpecialPowerAtLocation(const Coord3D &, unsigned)
{
}

// Saved: SpecialPowerModule's timer, pause and counters; the class has no field of its own. Version 1 is the block of the unported shell.
void DefectorSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		resetSpecialPowerModule();
		return;
	}
	SpecialPowerModule::xfer(x);
}

void DefectorSpecialPower::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<DefectorSpecialPowerModuleData>("DefectorSpecialPower", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("DefectorSpecialPower", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const DefectorSpecialPowerModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("DefectorSpecialPower: the module data is not typed");
			}
			return std::make_unique<DefectorSpecialPower>(thing, typed);
		});
}
