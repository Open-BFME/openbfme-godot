// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (HealCrateCollide.h).
//
// HealCrateCollide: crate pickup that heals all living objects belonging to the colliding object's controlling player.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65AF78, create RW 0x650ECE, createData RW 0x650E7D (CrateCollideModuleData),
//     vtable RW 0xC71248, type MODULETYPE_BEHAVIOR (0), mask 0x10 (COLLIDE).
//   * Field tables: CrateCollideModuleData (RW 0xC71390) only.
//
//   * executeCrateBehavior RW 0x8C0A02 (vslot 0x30 of the table RW 0xC71450): the picker's controlling player heals every object of its teams
//     (RW 0x6ABA9C -> 0x7A18A7 -> 0x7A05FD -> 0x69067B: attemptHealing(999999, no healer)), then MiscAudio's CrateHeal (+ 0x54) plays at the
//     picker's position; true.
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild HealCrateCollide.cpp, Player.cpp, Team.cpp, Object.cpp):
//   * executeCrateBehavior (BFME2 0x8BC8B9): gets other->getControllingPlayer(), calls cratePlayer->healAllObjects()
//     (BFME2 0x6AB06A -> Team::healAllObjects BFME2 0x79DCE9 -> Object::healCompletely -> attemptHealing(HUGE_DAMAGE_AMOUNT, nullptr)),
//     plays MiscAudio::m_crateHeal at other->getPosition(), returns true.
//
// Inference: a picker without a controlling player heals nothing (retail does not test for one).
#pragma once

#include "GameLogic/Module/SalvageCrateCollide.h"

class ModuleFactory;
class CrateCollideModuleData;

class HealCrateCollide : public CrateCollide
{
public:
	OBFME_MODULE_XFER(HealCrateCollide)
	HealCrateCollide(Thing *thing, const CrateCollideModuleData *data)
		: CrateCollide(thing, data) {}

	bool executeCrateBehavior(Object &other) override; // RW 0x8C0A02 (BFME2 0x8BC8B9)

	static void registerClass(ModuleFactory &factory);
};
