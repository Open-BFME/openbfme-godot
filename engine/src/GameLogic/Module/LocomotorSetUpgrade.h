// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (LocomotorSetUpgrade.h).
//
// LocomotorSetUpgrade: switches an object's AIUpdateInterface between its normal and upgraded locomotor sets
// when the configured upgrade triggers or is removed.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: create RW 0x64FCCD, createData RW 0x65445A, vtable RW 0xC6EAC8, type MODULETYPE_BEHAVIOR (0), mask 0x84.
//   * Field tables: UpgradeModuleData (RW 0xC76AD8, extra 8) + own table RW 0xC08844 with a single field
//     KillLocomotorUpgrade (+0x138 / offset 312, RW 0x42E558 parseBool).
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild):
//   * LocomotorSetUpgradeModuleData.h: Bool m_killLocomotorUpgrade (+0x118).
//   * LocomotorSetUpgrade.h (size 0x1C == sizeof(UpgradeModule)): no extra runtime state beyond UpgradeModule.
//   * LocomotorSetUpgrade.cpp:
//       - upgradeImplementation (BFME2 0x004B3F58): if AIUpdateInterface is present, ai->setLocomotorUpgrade(!m_killLocomotorUpgrade).
//       - upgradeRemovalImplementation (BFME2 0x004B3F7B): if AIUpdateInterface is present, ai->setLocomotorUpgrade(false).
//       - xfer (BFME2 0x004B8710): UpgradeModule::xfer only (no extra fields).
#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class ModuleFactory;

class LocomotorSetUpgradeModuleData : public UpgradeModuleData
{
public:
	bool m_killLocomotorUpgrade = false; ///< KillLocomotorUpgrade (RW 0xC08844 +0x138; BFME2 +0x118)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class LocomotorSetUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(LocomotorSetUpgrade) // BFME2 0x004B8710: UpgradeModule::xfer only
	LocomotorSetUpgrade(Thing *thing, const LocomotorSetUpgradeModuleData *data)
		: UpgradeModule(thing, data), m_data(data) {}
	static void registerClass(ModuleFactory &factory);
	// OpenBFME's own (no retail counterpart): after a whole load, runs the upgrade an object holds when its module came from the unported shell's block
	void finishShellLoad();

protected:
	void upgradeImplementation() override; // BFME2 0x004B3F58
	void processUpgradeRemoval() override; // BFME2 0x004B3F7B

private:
	const LocomotorSetUpgradeModuleData *m_data;
	bool m_loadedFromShell = false; ///< set by a version 1 load until finishShellLoad
};
