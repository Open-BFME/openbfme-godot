// OpenBFME. GPL-3.0.
// See GameLogic/Module/WeaponSetSpecialAbilityUpdate.h.

#include "GameLogic/Module/WeaponSetSpecialAbilityUpdate.h"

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
// TheWeaponConditionNames (RW 0xDA1328)
const int kSpecialOne = 0x12;
const int kSpecialTwo = 0x13;

bool hasFlag(const Object &obj, int bit)
{
	return (obj.getWeaponSetFlags()[(size_t)bit >> 5] & (1u << (bit & 31))) != 0;
}

// RW 0xC05368 / BFME2 0x007EF008
const FieldParse kWeaponSetSpecialAbilityFieldParse[] = {
	{ "WeaponsetEffectDuration", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(WeaponSetSpecialAbilityUpdateModuleData, m_weaponsetEffectDuration) },
	{ "WhichWeaponSet", INI::parseInt, nullptr, (int)offsetof(WeaponSetSpecialAbilityUpdateModuleData, m_whichWeaponSet) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void WeaponSetSpecialAbilityUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kWeaponSetSpecialAbilityFieldParse);
}

WeaponSetSpecialAbilityUpdate::WeaponSetSpecialAbilityUpdate(Thing *thing, const WeaponSetSpecialAbilityUpdateModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_weaponSetData(data)
{
}

void WeaponSetSpecialAbilityUpdate::setChosenWeaponSet(bool on)
{
	if (m_weaponSetData->m_whichWeaponSet == 1)
	{
		getObject()->setWeaponSetFlag(kSpecialOne, on);
	}
	else if (m_weaponSetData->m_whichWeaponSet == 2)
	{
		getObject()->setWeaponSetFlag(kSpecialTwo, on);
	}
}

void WeaponSetSpecialAbilityUpdate::startUnpacking()
{
	SpecialAbilityUpdate::startUnpacking();
	setChosenWeaponSet(true);
	m_effectExpiry = now() + m_weaponSetData->m_weaponsetEffectDuration + m_weaponSetData->m_unpackFrames;
}

void WeaponSetSpecialAbilityUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	m_effectExpiry = m_weaponSetData->m_weaponsetEffectDuration + now();
}

void WeaponSetSpecialAbilityUpdate::onEffectExpired()
{
	m_effectExpiry = 0;
	setChosenWeaponSet(false);
}

bool WeaponSetSpecialAbilityUpdate::allowsSpecialPowerUse() const
{
	const Object &obj = *getObject();
	return !hasFlag(obj, kSpecialOne) && !hasFlag(obj, kSpecialTwo);
}

// Saved: SpecialAbilityUpdate's state (the effect expiry included); the class has no field of its own. Version 1 is the block of the unported shell.
void WeaponSetSpecialAbilityUpdate::xfer(Xfer &x)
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

void WeaponSetSpecialAbilityUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<WeaponSetSpecialAbilityUpdateModuleData>("WeaponSetSpecialAbilityUpdate", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("WeaponSetSpecialAbilityUpdate", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const WeaponSetSpecialAbilityUpdateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("WeaponSetSpecialAbilityUpdate: the module data is not typed");
			}
			return std::make_unique<WeaponSetSpecialAbilityUpdate>(thing, typed);
		});
}
