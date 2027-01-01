// OpenBFME. GPL-3.0.
//
// GarrisonUpgrade: opens a building's garrison (a contain with Enabled = No) while the upgrade is held, and shows the building with UPGRADE_GARRISON.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65A7BA, create RW 0x650040 / BFME2 0x002502A6, createData RW 0x654B02; the mux vtable RW 0xC6ECB0. The upgrade table only
//     (RW 0xC76AD8).
//   * upgradeImplementation RW 0x8B9A13 / BFME2 0x004B5886: for every module with a contain that is garrisonable (contain slot 0x10): the model condition
//     UPGRADE_GARRISON (0x107) is set and the contain enabled (slot 0xFC, RW 0x867AB4). Then the object's first FoundationAIUpdate interface
//     (RW 0x68C3C3 / BFME2 0x0028BCF4) takes the object's own id as its occupant (slot 2), but only when the object has an AI (+ 0x260 / + 0x258):
//     FoundationAIUpdate is none (slot 0x4C of its table RW 0xC56D70 answers null), so a plain plot is left alone.
//   * the removal RW 0x8B9A8C / BFME2 0x004B58FF: the condition is cleared and each such contain goes back to its data's Enabled (slot 0x100, RW 0x86583C); the
//     foundation's occupant is 0; not executed. Neither runs the custom anim.
//   * xfer RW 0x8BC857 / BFME2 0x004B8710: version 1, then UpgradeModule's; no field of its own (the contain saves its enabled byte).

#pragma once

#include "GameLogic/Module/UpgradeModule.h"

class ModuleFactory;

class GarrisonUpgrade : public UpgradeModule
{
public:
	OBFME_MODULE_XFER(GarrisonUpgrade)
	GarrisonUpgrade(Thing *thing, const UpgradeModuleData *data);

	static void registerClass(ModuleFactory &modules);

protected:
	void upgradeImplementation() override; // RW 0x8B9A13
	void processUpgradeRemoval() override; // RW 0x8B9A8C

private:
	void setFoundationOccupied(bool occupied);
};
