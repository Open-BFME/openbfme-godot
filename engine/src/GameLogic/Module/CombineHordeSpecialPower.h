// OpenBFME. GPL-3.0. Lane COMBINE-1: a unit joins the nearest horde of its player that takes it (the banner carriers of Edain 4.8.5.4:
// HaradbannerMod, LothlorienBanner, LothlorienBanner2, MirkwoodBanner, SpecialAbilityCombineWithNearest; 2.01's data has none).
// TARGET FACTS (RotWK game.dat, caveat S-001; BFME2 0x4C888D, Open-BFME-2 CombineHordeSpecialPower_doSpecialPower.cpp names the shape):
//   * create RW 0x652556, createData RW 0x65258E (the data is 0x80 bytes), constructor RW 0x8CCBEB over SpecialPowerModule RW 0x8973EE, vtables RW 0xC75420 /
//     0xC06050 / 0xC753B8; no update and no xfer of its own (SpecialPowerModule::xfer);
//   * the data (buildFieldParse RW 0x8CCBD0): SpecialPowerModuleData's table, then `ScanRange` (INI::parseReal RW 0x42ED00, + 0x7C, default 100.0 RW 0xBD88D8);
//   * doSpecialPower RW 0x8CCCB4: a disabled object (RW 0x9325B4) does nothing; the recharge starts (special power interface slot 0x3C with 1.0); the partition
//     manager scans ScanRange around the object (RW 0xA39340, FROM_CENTER_2D, ITER_SORTED_NEAR_TO_FAR) through the filters RW 0xC10E38 (the same controlling
//     player), RW 0xC10E20 (alive), KindOf HORDE (RW 0x797E8D) and RW 0xC0F374 (Object + 0x458 bit 3 equal to the source's: no port code sets the bit, so it lets
//     everything through; it does NOT exclude the source); the first hit whose horde contain (RW 0x68C866) answers slot 0x70 (HordeContain::canCombineWith,
//     RW 0x871D41) for this object gets it: AI command 0x45 (aiCombine RW 0x770F43) with CMD_FROM_AI.
// Local: the AI command, AICombineState (60) and ActionManager::canCombine are GameLogic/AI/AICombineState.h; the horde's half is HordeCombine.cpp (stop S-6005).
#pragma once

#include "GameLogic/Module/SpecialPowerModules.h"

class ModuleFactory;

// RW 0x65258E (0x80 bytes)
class CombineHordeSpecialPowerModuleData : public SpecialPowerModuleData
{
public:
	float m_scanRange = 100.0f; // + 0x7C ScanRange (RW 0xBD88D8)

	static void buildFieldParse(MultiIniFieldParse &p); // RW 0x8CCBD0
};

class CombineHordeSpecialPower : public SpecialPowerModule
{
public:
	OBFME_MODULE_XFER(CombineHordeSpecialPower)
	CombineHordeSpecialPower(Thing *thing, const CombineHordeSpecialPowerModuleData *data) : SpecialPowerModule(thing, data), m_data(data) {} // RW 0x8CCBEB
	void doSpecialPower(unsigned options) override; // RW 0x8CCCB4
	const CombineHordeSpecialPowerModuleData &data() const { return *m_data; }
	static void registerClass(ModuleFactory &modules);

private:
	const CombineHordeSpecialPowerModuleData *m_data;
};
