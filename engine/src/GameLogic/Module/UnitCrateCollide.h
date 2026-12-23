// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (UnitCrateCollide.h).
//
// UnitCrateCollide: crate pickup that spawns UnitCount instances of UnitName for the colliding object's controlling player.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x65B017, create RW 0x650FAC, createData RW 0x655866, vtable RW 0xC09C50,
//     type MODULETYPE_BEHAVIOR (0), mask 0x10 (COLLIDE).
//   * Field tables: CrateCollideModuleData (RW 0xC71390) + own table RW 0xC05E4C:
//       - UnitCount (offset 92, RW 0x42ECB2 parseUnsignedInt)
//       - UnitName  (offset 96, RW 0x42EE5E parseAsciiString)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild UnitCrateCollide.cpp):
//   * executeCrateBehavior (BFME2 0x004BCCBD):
//       - Finds template UnitName via TheThingFactory->findTemplate; returns false if null.
//       - Loops UnitCount times: creates object on other->getControllingPlayer()->getDefaultTeam(),
//         finds position around other->getPosition() (minRadius 0, maxRadius 20), sets orientation and position.
//       - Plays MiscAudio::m_crateFreeUnit on other->getID() and returns true.
//
// Inference / Unported:
//   * PartitionManager::findPositionAround is not ported yet; spawned units are placed directly at other->getPosition().
//   * MiscAudio::m_crateFreeUnit pickup sound is not yet wired to AudioApi (CrateCollide::onCollide still emits ExecuteFX).
#pragma once

#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Module/SalvageCrateCollide.h"

#include <string>

class ModuleFactory;

class UnitCrateCollideModuleData : public CrateCollideModuleData
{
public:
	UnsignedInt m_unitCount = 0; ///< UnitCount (RW 0xC05E4C offset 92)
	std::string m_unitName;      ///< UnitName (RW 0xC05E4C offset 96)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class UnitCrateCollide : public CrateCollide
{
public:
	OBFME_MODULE_XFER(UnitCrateCollide)
	UnitCrateCollide(Thing *thing, const UnitCrateCollideModuleData *data)
		: CrateCollide(thing, data), m_unitData(data) {}

	bool executeCrateBehavior(Object &other) override; // BFME2 0x004BCCBD

	static void registerClass(ModuleFactory &factory);

private:
	const UnitCrateCollideModuleData *m_unitData;
};
