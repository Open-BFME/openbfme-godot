// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) Electronic Arts Inc., GPL-3.0 (ShroudCrateCollide.h).
//
// ShroudCrateCollide: crate pickup that reveals the entire shroud map for the colliding object's controlling player.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json):
//   * Module registration: site RW 0x65AFE2, create RW 0x650F59, createData RW 0x650E7D (CrateCollideModuleData),
//     vtable RW 0xC71248, type MODULETYPE_BEHAVIOR (0), mask 0x10 (COLLIDE).
//   * Field tables: CrateCollideModuleData (RW 0xC71390) only.
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild ShroudCrateCollide.cpp & ScriptActions.cpp):
//   * executeCrateBehavior (BFME2 0x004BCB26): gets other->getControllingPlayer(), calls
//     TheShroudManager->rva00739780(cratePlayer->m_playerIndex) (revealMapForPlayer, RW 0xB4F570),
//     plays MiscAudio::m_crateShroud on other->getID(), returns true.
//
// Unported:
//   * MiscAudio::m_crateShroud pickup sound is not yet wired to AudioApi (CrateCollide::onCollide still emits ExecuteFX).
#pragma once

#include "GameLogic/Module/SalvageCrateCollide.h"

class ModuleFactory;
class CrateCollideModuleData;

class ShroudCrateCollide : public CrateCollide
{
public:
	OBFME_MODULE_XFER(ShroudCrateCollide)
	ShroudCrateCollide(Thing *thing, const CrateCollideModuleData *data)
		: CrateCollide(thing, data) {}

	bool executeCrateBehavior(Object &other) override; // BFME2 0x004BCB26

	static void registerClass(ModuleFactory &factory);
};
