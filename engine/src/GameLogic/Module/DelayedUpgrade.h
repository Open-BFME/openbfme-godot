// OpenBFME. GPL-3.0.
//
// DelayedUpgrade: when its upgrade runs, it starts a countdown in every module of the object that waits for such an upgrade.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65A322, create RW 0x64FC5D / BFME2 0x0024FEC3, createData RW 0x6543B0 / BFME2 0x0025464A; the mux vtable RW 0xC6DF90.
//   * the data: the upgrade table (RW 0xC76AD8), then RW 0xC0878C: DelayTime (parseDurationUnsignedInt, + 0x138 / + 0x118).
//   * upgradeImplementation RW 0x8B7E34 / BFME2 0x004B3CC2: the module's activation mask; every module of the object, in list order, is asked for its delayed
//     upgrade interface (slot 0x54 of the + 0xC interface); one that has it and is triggered by the mask (slot 0) gets setDelay(DelayTime) (slot 1).
//   * every behaviour interface table of both binaries answers null at slot 0x54 (RW 0x851E97 / BFME2 0x000D43D0), DelayedWeaponSetUpgradeUpdate's too
//     (RW 0x88B6E1 / BFME2 0x00488301 store the shared table), so in retail nothing is ever delayed.
//   * the removal is empty (RW 0x63F3BF / BFME2 0x000B3FD0). xfer RW 0x8BC857 / BFME2 0x004B8710: version 1, then UpgradeModule's.

#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class ModuleFactory;

// what DelayedUpgrade asks of a module (RW 0xC61AD0 is DelayedWeaponSetUpgradeUpdate's table)
class DelayedUpgradeUpdateInterface
{
public:
	virtual ~DelayedUpgradeUpdateInterface() = default;
	virtual bool isTriggeredBy(const UpgradeMaskType &mask) const = 0; // slot 0
	virtual void setDelay(unsigned frames) = 0;                        // slot 1
};

class DelayedUpgradeModuleData : public UpgradeModuleData
{
public:
	unsigned m_delayTime = 0; ///< frames

	static void buildFieldParse(MultiIniFieldParse &p);
};

class DelayedUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(DelayedUpgrade)
	DelayedUpgrade(Thing *thing, const DelayedUpgradeModuleData *data);

	static void registerClass(ModuleFactory &modules);

protected:
	void upgradeImplementation() override; // RW 0x8B7E34

private:
	const DelayedUpgradeModuleData *m_data;
};
