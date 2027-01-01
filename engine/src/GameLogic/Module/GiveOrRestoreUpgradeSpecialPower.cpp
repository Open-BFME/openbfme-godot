// OpenBFME. GPL-3.0.
// See GameLogic/Module/GiveOrRestoreUpgradeSpecialPower.h.

#include "GameLogic/Module/GiveOrRestoreUpgradeSpecialPower.h"

#include "Common/AsciiString.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Upgrade.h"
#include "GameLogic/GameLogic.h"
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
// RW 0x6C9951
void parseWeaponSetFlags(INI *ini, void *, void *store, const void *)
{
	ParseBitFlags(ini, static_cast<WeaponConditionFlags *>(store)->data(), 4, TheWeaponConditionNames);
}

// RW 0xC764F0 / BFME2 0x0085F8C0
const FieldParse kGiveOrRestoreFieldParse[] = {
	{ "CommandButton", INI::parseAsciiString, nullptr, (int)offsetof(GiveOrRestoreUpgradeSpecialPowerModuleData, m_commandButton) },
	{ "UpgradeToGive", INI::parseAsciiString, nullptr, (int)offsetof(GiveOrRestoreUpgradeSpecialPowerModuleData, m_upgradeToGive) },
	{ "FlagsUsedForToggle", parseWeaponSetFlags, nullptr, (int)offsetof(GiveOrRestoreUpgradeSpecialPowerModuleData, m_flagsUsedForToggle) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void GiveOrRestoreUpgradeSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kGiveOrRestoreFieldParse);
}

GiveOrRestoreUpgradeSpecialPower::GiveOrRestoreUpgradeSpecialPower(Thing *thing, const GiveOrRestoreUpgradeSpecialPowerModuleData *data)
	: SpecialAbilityUpdate(thing, data)
	, m_giveData(data)
{
}

void GiveOrRestoreUpgradeSpecialPower::give(const std::string &upgradeName)
{
	Object *obj = getObject();
	const UpgradeTemplate *upgrade = TheUpgradeCenter ? TheUpgradeCenter->findUpgrade(upgradeName) : nullptr;
	if (!upgrade)
	{
		obj->logic().reportError("GiveOrRestoreUpgradeSpecialPower of " + obj->getTemplate()->getName() + ": '" + upgradeName + "' is not an upgrade: nothing is given");
		return;
	}
	obj->giveUpgrade(upgrade);
}

void GiveOrRestoreUpgradeSpecialPower::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect();
	// both directions test the name to restore, the giving one too
	const bool hasUpgradeToRestore = !m_upgradeToRestore.empty() && AsciiStringUtil::compareNoCase(m_upgradeToRestore, "None") != 0;
	if (hasUpgradeToRestore)
	{
		give(m_given ? m_upgradeToRestore : m_giveData->m_upgradeToGive);
	}
	m_given = !m_given;
	if (m_giveData->m_flagsUsedForToggle != WeaponConditionFlags{})
	{
		getObject()->setWeaponSetFlags(m_giveData->m_flagsUsedForToggle, m_given);
	}
}

void GiveOrRestoreUpgradeSpecialPower::crc(StateHasher &h) const
{
	SpecialAbilityUpdate::crc(h);
	h.addBool(m_given);
	h.addString(m_upgradeToRestore);
}

// Saved: SpecialAbilityUpdate's state, then whether the upgrade is given and the name to restore. Version 1 is the block of the unported shell.
void GiveOrRestoreUpgradeSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferFromUpdateShell(x);
		m_given = false;
		m_upgradeToRestore.clear();
		return;
	}
	SpecialAbilityUpdate::xfer(x);
	x.xferBool(&m_given);
	x.xferAsciiString(&m_upgradeToRestore);
}

void GiveOrRestoreUpgradeSpecialPower::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<GiveOrRestoreUpgradeSpecialPowerModuleData>("GiveOrRestoreUpgradeSpecialPower", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("GiveOrRestoreUpgradeSpecialPower", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const GiveOrRestoreUpgradeSpecialPowerModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("GiveOrRestoreUpgradeSpecialPower: the module data is not typed");
			}
			return std::make_unique<GiveOrRestoreUpgradeSpecialPower>(thing, typed);
		});
}
