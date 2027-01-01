// OpenBFME. GPL-3.0.
//
// ScaleWallSpecialAbilityUpdate: the wall climb's special ability. In both binaries the class is a plain SpecialAbilityUpdate that restarts its power's recharge at
// the trigger, always packs as a success and can always be used; the climb itself is not in it.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65980E, create RW 0x64DA66 / BFME2 0x0024DD8D, createData RW 0x64DAA1 / BFME2 0x0024DDC8, vtable RW 0xC65278, the special
//     power update interface RW 0xC65244; mask 1 (update).
//   * the data: SpecialAbilityUpdate's table (RW 0xC55F40), then RW 0xC05514 / BFME2 0x007EF1B4: DelayAtFootOfWall (parseDurationUnsignedInt, + 0xD0 / + 0xC8),
//     0 by default (RW 0x89854E / BFME2 0x00494DB1). None of the class's methods reads it.
//   * triggerAbilityEffect RW 0x8985BE / BFME2 0x00494E26: the base's, then the power's startPowerRecharge(1.0).
//   * startPacking RW 0x895C6B / BFME2 0x004925DB: the base's with success = true, whatever it was asked.
//   * allowsSpecialPowerUse RW 0x9B501B / BFME2 0x005CB9FA: true.
//   * finishAbility, continuePreparation, startUnpacking and update (RW 0x896435 / 0x8B0BAC / 0x8985E0 / 0x89643A) jump to the base's.
//   * xfer RW 0x8985E5 / BFME2 0x00494E57: version 1, then SpecialAbilityUpdate's; no field of its own.

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"

class ModuleFactory;

class ScaleWallSpecialAbilityUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	unsigned m_delayAtFootOfWall = 0; ///< frames; read by nothing in retail

	static void buildFieldParse(MultiIniFieldParse &p);
};

class ScaleWallSpecialAbilityUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(ScaleWallSpecialAbilityUpdate)
	ScaleWallSpecialAbilityUpdate(Thing *thing, const ScaleWallSpecialAbilityUpdateModuleData *data);

	bool allowsSpecialPowerUse() const override { return true; } // RW 0x9B501B

	static void registerClass(ModuleFactory &modules);

protected:
	void triggerAbilityEffect() override;    // RW 0x8985BE
	void startPacking(bool success) override; // RW 0x895C6B
};
