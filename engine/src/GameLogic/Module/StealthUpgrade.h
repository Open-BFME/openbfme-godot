// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (StealthUpgrade.h).
//
// StealthUpgrade: grants or clears OBJECT_STATUS_CAN_STEALTH (status bit 0x12) on the object when the
// configured upgrade triggers or is removed.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65A472, create RW 0x64FEB8, createData RW 0x654B02, vtable RW 0xC6EAC8,
//     type MODULETYPE_BEHAVIOR (0), mask 0x84.
//   * Field tables: UpgradeModuleData (RW 0xC76AD8, extra 8) only; no additional INI fields.
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild StealthUpgrade.cpp):
//   * upgradeImplementation (BFME2 0x004B53C5): getObject()->setStatus((ObjectStatusTypes)0x12, true) (CAN_STEALTH).
//   * upgradeRemovalImplementation (BFME2 0x004B53D2): getObject()->setStatus((ObjectStatusTypes)0x12, false).
#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class ModuleFactory;

class StealthUpgradeModuleData : public UpgradeModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class StealthUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(StealthUpgrade)
	StealthUpgrade(Thing *thing, const StealthUpgradeModuleData *data)
		: UpgradeModule(thing, data) {}
	static void registerClass(ModuleFactory &factory);

protected:
	void upgradeImplementation() override; // BFME2 0x004B53C5
	void processUpgradeRemoval() override; // BFME2 0x004B53D2
};
