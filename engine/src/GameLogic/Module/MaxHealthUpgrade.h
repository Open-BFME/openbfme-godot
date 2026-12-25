// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (MaxHealthUpgrade.h).
//
// MaxHealthUpgrade: adds AddMaxHealth to the object's BodyModuleInterface maximum health when triggered,
// and subtracts AddMaxHealth when the upgrade is removed, using ChangeType to adjust current health.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x65A66A, create RW 0x65021C, createData RW 0x650254, vtable RW 0xC6EAC8,
//     type MODULETYPE_BEHAVIOR (0), mask 0x84.
//   * Field tables: UpgradeModuleData (RW 0xC76AD8, extra 8) + own table RW 0xC6F24C:
//       - AddMaxHealth (+0x138 / offset 312, RW 0x42ED00 parseReal)
//       - ChangeType   (+0x13C / offset 316, RW 0x42E956 parseIndexList: SAME_CURRENTHEALTH, PRESERVE_RATIO,
//                       ADD_CURRENT_HEALTH_TOO, NONE, HOLD, KILL, SPAWN)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild MaxHealthUpgrade.cpp):
//   * MaxHealthUpgradeModuleData: m_addMaxHealth (default 0.0f), m_changeType (default 0).
//   * upgradeImplementation (BFME2 0x004B6357): body->setMaxHealth(body->getMaxHealth() + m_addMaxHealth, m_changeType).
//   * upgradeRemovalImplementation (BFME2 0x004B638A): body->setMaxHealth(body->getMaxHealth() - m_addMaxHealth, m_changeType).
#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class ModuleFactory;

class MaxHealthUpgradeModuleData : public UpgradeModuleData
{
public:
	float m_addMaxHealth = 0.0f; ///< AddMaxHealth (RW 0xC6F24C +0x138)
	int m_changeType = 0;        ///< ChangeType (RW 0xC6F24C +0x13C: 0=SAME_CURRENTHEALTH, 1=PRESERVE_RATIO, 2=ADD_CURRENT_HEALTH_TOO, ...)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class MaxHealthUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(MaxHealthUpgrade)
	MaxHealthUpgrade(Thing *thing, const MaxHealthUpgradeModuleData *data)
		: UpgradeModule(thing, data), m_data(data) {}
	static void registerClass(ModuleFactory &factory);

protected:
	void upgradeImplementation() override; // BFME2 0x004B6357
	void processUpgradeRemoval() override; // BFME2 0x004B638A

private:
	const MaxHealthUpgradeModuleData *m_data;
};
