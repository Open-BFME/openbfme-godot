// OpenBFME. GPL-3.0.
//
// DelayedWeaponSetUpgradeUpdate: the update that was to change a weapon set some time after a DelayedUpgrade. Retail ships it as an empty class: it wakes every
// frame, refuses every trigger and does nothing.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x658C4A, create RW 0x64C995 / BFME2 0x0024CCBC, createData RW 0x64C9CD / BFME2 0x0024CCF4; mask 1 (update). No INI field
//     (RW 0x88B6B3 / BFME2 0x004882D3).
//   * update RW 0x490AC4 / BFME2 0x000910FB: returns 1 (awake again next frame).
//   * its delayed upgrade interface (+ 0x20, RW 0xC61AD0): isTriggeredBy RW 0x7FEAC1 / BFME2 0x005CB9FF false; setDelay RW 0x9F3A3C / BFME2 0x0047A69C empty.
//     Its behaviour interface does not hand it out: see DelayedUpgrade.h.
//   * xfer RW 0x8E3BB1 / BFME2 0x004DF81B: version 1, then UpdateModule's.

#pragma once

#include "GameLogic/Module/DelayedUpgrade.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;

class DelayedWeaponSetUpgradeUpdateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p) { (void)p; }
};

class DelayedWeaponSetUpgradeUpdate : public UpdateModule, public DelayedUpgradeUpdateInterface
{
public:
	OBFME_MODULE_XFER(DelayedWeaponSetUpgradeUpdate)
	DelayedWeaponSetUpgradeUpdate(Thing *thing, const DelayedWeaponSetUpgradeUpdateModuleData *data);

	UpdateSleepTime update() override { return UPDATE_SLEEP_NONE; }
	bool isTriggeredBy(const UpgradeMaskType &) const override { return false; }
	void setDelay(unsigned) override {}
	void crc(StateHasher &) const override {} // no state of its own

	static void registerClass(ModuleFactory &modules);
};
