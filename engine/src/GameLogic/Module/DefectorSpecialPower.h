// OpenBFME. GPL-3.0.
//
// DefectorSpecialPower: Generals' defector power, left in the game without its effect: a cast at an object runs the ordinary special power and nothing else. No
// object defects.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65B412, create RW 0x651749 / BFME2 0x002519AB, createData RW 0x651781 / BFME2 0x002519E3, vtable RW 0xC73470, the special power
//     interface RW 0xC73408.
//   * the data (RW 0x8C6B76 / BFME2 0x004C2970): SpecialPowerModule's table, then RW 0xC733E4 / BFME2 0x0085C764: FatCursorRadius (parseReal, + 0x7C), 0.0
//     by default; read by none of the class's methods.
//   * doSpecialPowerAtObject RW 0x8C6C3B / BFME2 0x004C2A35: nothing while the object is disabled or without a target, else SpecialPowerModule's (RW 0x8980EF).
//   * doSpecialPowerAtLocation RW 0x8851E4 / BFME2 0x0050B238: empty, so a cast at a point does nothing at all, not even the recharge.
//   * xfer RW 0x8C6606 / BFME2 0x004C8A95: version 1, then SpecialPowerModule's; no field of its own.

#pragma once

#include "GameLogic/Module/SpecialPowerModules.h"

class DefectorSpecialPowerModuleData : public SpecialPowerModuleData
{
public:
	float m_fatCursorRadius = 0.0f; ///< read by nothing in retail

	static void buildFieldParse(MultiIniFieldParse &p);
};

class DefectorSpecialPower : public SpecialPowerModule
{
public:
	OBFME_MODULE_XFER(DefectorSpecialPower)
	DefectorSpecialPower(Thing *thing, const DefectorSpecialPowerModuleData *data);

	void doSpecialPowerAtObject(Object *target, unsigned options) override;       // RW 0x8C6C3B
	void doSpecialPowerAtLocation(const Coord3D &loc, unsigned options) override; // RW 0x8851E4

	static void registerClass(ModuleFactory &modules);
};
