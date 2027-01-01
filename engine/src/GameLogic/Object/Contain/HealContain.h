// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (HealContain.h).
//
// HealContain: a container that heals what is inside and lets each occupant out once it has been inside for TimeForFullHeal.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside):
//   * create RW 0x64B4B7 / BFME2 0x64B7D2, createData RW 0x64B4F2 / BFME2 0x64B80D, type MODULETYPE_BEHAVIOR, interface mask 95; constructor RW 0x869BCE /
//     BFME2 0x866AEB (OpenContain's, no field of its own);
//   * field table RW 0xC5A3A4 / BFME2 0xC43D24 after OpenContain's (RW 0xC59F30) and the DieMux (RW 0xC76BD8, extra 8): TimeForFullHeal + 0x98
//     (parseDurationUnsignedInt RW 0x73A429, frames, default 0);
//   * contain table RW 0xC5A3C8: only slot 0x18 (isHealContain, RW 0x8BD372: true) and the update differ from OpenContain's;
//   * update RW 0x869D77 / BFME2 0x866C94: OpenContain's update, then doHeal for a copy of the occupants; one that is done leaves through the exit interface
//     (slot 4 reserveDoorForExit, slot 8 exitObjectViaDoor, unless no door is free); every frame;
//   * doHeal RW 0x869CE7 / BFME2 0x866C04: a HEALING hit (death type NONE) from the container: the whole MaxHealth once the occupant has been inside for
//     TimeForFullHeal frames (done), else MaxHealth / TimeForFullHeal (x87, one rounding);
//   * xfer RW 0x869CCC / BFME2 0x866BE9: its version, then OpenContain's.

#pragma once

#include "GameLogic/Module/MoneyEventModules.h" // DieMuxData
#include "GameLogic/Module/OpenContain.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"

class ModuleFactory;

class HealContainModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	OpenContainModuleData m_open;
	unsigned m_framesForFullHeal = 0; ///< + 0x98 TimeForFullHeal
	static void buildFieldParse(MultiIniFieldParse &p);
};

class HealContain : public OpenContain
{
public:
	OBFME_MODULE_XFER(HealContain)
	HealContain(Thing *thing, const HealContainModuleData *data);

	bool isHealContain() const override { return true; } // contain slot 0x18
	UpdateSleepTime update() override;                    // RW 0x869D77

	static void registerClass(ModuleFactory &factory);

private:
	bool doHeal(Object &obj, unsigned framesForFullHeal); // RW 0x869CE7: true when the occupant is healed and may go

	const HealContainModuleData *m_data;
};
