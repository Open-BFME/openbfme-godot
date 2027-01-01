// OpenBFME. GPL-3.0.
// See GameLogic/Module/ScaleWallSpecialAbilityUpdate.h.

#include "GameLogic/Module/ScaleWallSpecialAbilityUpdate.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Module/SpecialPowerModules.h"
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
// RW 0xC05514 / BFME2 0x007EF1B4
const FieldParse kScaleWallFieldParse[] = {
	{ "DelayAtFootOfWall", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(ScaleWallSpecialAbilityUpdateModuleData, m_delayAtFootOfWall) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void ScaleWallSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kScaleWallFieldParse);
}

ScaleWallSpecialAbilityUpdate::ScaleWallSpecialAbilityUpdate(Thing *thing, const ScaleWallSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
{
}

void ScaleWallSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	if (SpecialPowerModule *power = mySpecialPowerModule())
	{
		power->startPowerRecharge(1.0f); // again after the base's own, which a ChainedButton skips
	}
}

void ScaleWallSpecialAbilityUpdate::startPacking(bool)
{
	SpecialAbilityUpdate::startPacking(true);
}

// Saved: SpecialAbilityUpdate's state; the class has no field of its own. Version 1 is the block of the unported shell.
void ScaleWallSpecialAbilityUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferFromUpdateShell(x);
		return;
	}
	SpecialAbilityUpdate::xfer(x);
}

void ScaleWallSpecialAbilityUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<ScaleWallSpecialAbilityUpdateModuleData>("ScaleWallSpecialAbilityUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("ScaleWallSpecialAbilityUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const ScaleWallSpecialAbilityUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("ScaleWallSpecialAbilityUpdate: the module data is not typed");
			}
			return std::make_unique<ScaleWallSpecialAbilityUpdate>(thing, typed);
		});
}
