// OpenBFME. GPL-3.0.
// UnleashSpecialPower: SpecialAbilityUpdate subclass that unleashes the slave tracked by the owner's
// SlaveWatcherBehavior so it stops being leashed by SlavedUpdate and begins hunting enemies.
//
// TARGET FACTS (RotWK 2.01 module-registry.json):
//   * registration site RW 0x65AA48, vtable RW 0xC763A8, mask 1 (Update), data tables RW 0xC55F40
//     (SpecialAbilityUpdateModuleData) and RW 0xC84858 (UpdateModuleData); no extra INI fields.
//
// DONOR FACTS (BFME2 1.06 decomp O004CE037.cpp / UnleashSpecialPower.h):
//   * ctor BFME2 0x004CE006 (size 0x88, identical to SpecialAbilityUpdate), xfer BFME2 0x004CE0BE
//     (version 1 + SpecialAbilityUpdate::xfer, no own fields).
//   * SP interface slot 8 (+0x20, allowsSpecialPowerUse) BFME2 0x004CE0D9: returns true iff the owner
//     has a SlaveWatcherBehavior whose watched slave exists, is not effectively dead, and has no
//     SlavedUpdateInterface module with +0x44 (m_selfTaskFlag) already set.
//   * triggerAbilityEffect (slot 17) BFME2 0x004CE18A: calls SpecialAbilityUpdate::triggerAbilityEffect(),
//     looks up the owner's SlaveWatcherBehavior and its watched slave, then for every SlavedUpdateInterface
//     module on the slave sets +0x44 (slot 6) and, if the slave has an AI, issues aiHunt(CMD_FROM_AI).
//
// INFERENCE:
//   * RotWK 2.01 runtime bodies are inferred from the BFME2 1.06 decomp above; the RotWK registry confirms
//     identical base class, update mask, and data tables with zero additional fields.
//   * Snapshot version 2 writes SpecialAbilityUpdate::xfer; version 1 reads the pre-port UnportedUpdateModule
//     payload (xferUpdateModule + u32 legacyCalls).

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"

class ModuleFactory;

class UnleashSpecialPowerModuleData : public SpecialAbilityUpdateModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class UnleashSpecialPower : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(UnleashSpecialPower)
	UnleashSpecialPower(Thing *thing, const UnleashSpecialPowerModuleData *data);

	bool allowsSpecialPowerUse() const override; // BFME2 0x004CE0D9 (SP interface slot 8 / +0x20)
	void crc(StateHasher &h) const override;

	static void registerClass(ModuleFactory &modules);

protected:
	void triggerAbilityEffect() override; // BFME2 0x004CE18A (slot 17)
};
