// OpenBFME. GPL-3.0.
//
// EvacuateGarrisonSpecialPower: a special ability after whose packing the object enters its target, whatever that is.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65AA7D, create RW 0x652F16 / BFME2 0x00253175, createData RW 0x652F51 / BFME2 0x002531B0, vtable RW 0xC76858; mask 1 (update).
//   * the data (RW 0x8D2051 / BFME2 0x004CDBE1): SpecialAbilityUpdate's table (RW 0xC55F40) and an empty one (RW 0xC84858).
//   * finishAfterPacking RW 0x8D2124 / BFME2 0x004CDCB4: the base's (RW 0x8549E7, which idles the AI); then, with an AI and a target that still exists
//     (+ 0x40): the object gets the status CAN_ENTER_ANYTHING (0x5D, RW 0x62684D) and enters the target (AI command 0x42, RW 0x770EDE / BFME2 0x0036EBB8) from
//     the AI's last command source (AI slot 0x23C). Nothing here takes the status away again.
//   * xfer RW 0x8C6E67 / BFME2 0x004CE0BE: version 1, then SpecialAbilityUpdate's; no field of its own.

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"

class ModuleFactory;

class EvacuateGarrisonSpecialPower : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(EvacuateGarrisonSpecialPower)
	EvacuateGarrisonSpecialPower(Thing *thing, const SpecialAbilityUpdateModuleData *data);

	static void registerClass(ModuleFactory &modules);

protected:
	void finishAfterPacking() override; // RW 0x8D2124
};
