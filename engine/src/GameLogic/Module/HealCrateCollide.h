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
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild HealCrateCollide.cpp, Player.cpp, Team.cpp, Object.cpp):
//   * executeCrateBehavior (BFME2 0x004BC8B9): gets other->getControllingPlayer(), calls cratePlayer->healAllObjects()
//     (BFME2 0x002AB06A -> Team::healAllObjects BFME2 0x0039DCE9 -> Object::healCompletely -> attemptHealing(HUGE_DAMAGE_AMOUNT, nullptr)),
//     plays MiscAudio::m_crateHeal at other->getPosition(), returns true.
//
// Inference / Unported:
//   * Player::healAllObjects iterates all objects in GameLogic's object list whose controlling player matches cratePlayer
//     (matching the port's object-list iteration convention in UpgradeModuleClasses / GameLogic).
//   * MiscAudio::m_crateHeal pickup sound is not yet wired to AudioApi (CrateCollide::onCollide still emits ExecuteFX).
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

	bool executeCrateBehavior(Object &other) override; // BFME2 0x004BC8B9

	static void registerClass(ModuleFactory &factory);
};
