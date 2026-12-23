// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (MoneyCrateCollide.h).
//
// MoneyCrateCollide: crate pickup that deposits MoneyProvided (scaled by multiplayer money multiplier and player
// money handicap) into the colliding object's controlling player's treasury.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: site RW 0x65AFAD, create RW 0x650F21, createData RW 0x6560AF, vtable RW 0xC09CD0,
//     type MODULETYPE_BEHAVIOR (0), mask 0x10 (COLLIDE).
//   * Field tables: CrateCollideModuleData (RW 0xC71390) + own table RW 0xC05E14:
//       - MoneyProvided (offset 92, RW 0x42ECB2 parseUnsignedInt)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild MoneyCrateCollide.cpp):
//   * executeCrateBehavior (BFME2 0x004BC9E9):
//       - Reads m_moneyProvided.
//       - If multiplayer game, multiplies by MultiPlayMoneyMult[livePlayableCount(false) - 1].
//       - If other->getControllingPlayer() != nullptr, scales by player handicap and calls Money::deposit(amount, scoreKeeper, true).
//       - Plays MiscAudio::m_crateMoney on other->getID() and returns true.
//
// Unported:
//   * MiscAudio::m_crateMoney pickup sound is not yet wired to AudioApi (CrateCollide::onCollide still emits ExecuteFX).
#pragma once

#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Module/SalvageCrateCollide.h"

class ModuleFactory;

class MoneyCrateCollideModuleData : public CrateCollideModuleData
{
public:
	UnsignedInt m_moneyProvided = 0; ///< MoneyProvided (RW 0xC05E14 offset 92)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class MoneyCrateCollide : public CrateCollide
{
public:
	OBFME_MODULE_XFER(MoneyCrateCollide)
	MoneyCrateCollide(Thing *thing, const MoneyCrateCollideModuleData *data)
		: CrateCollide(thing, data), m_moneyData(data) {}

	bool executeCrateBehavior(Object &other) override; // BFME2 0x004BC9E9

	static void registerClass(ModuleFactory &factory);

private:
	const MoneyCrateCollideModuleData *m_moneyData;
};
