// OpenBFME. GPL-3.0.
// Ported from the RotWK 2.01 binary (caveat S-001). ZH has no such class.
//
// HordeTransportContainDamage: a transport that carries hordes loses riders as it loses health (retail data: the Haradrim archers on MordorMumakil).
//
// TARGET FACTS (RotWK game.dat; registration site RW 0x65AE16):
//   * data: createData RW 0x650C72 (8 bytes), no fields of its own (table RW 0xC84858 is empty).
//   * module: create RW 0x650C3A (0x14 bytes), constructor RW 0x8BF279 (DamageModule RW 0x8BD869; vtables RW 0xC70B28 / 0xC704B0 / 0xC70B1C): no state.
//   * onDamage RW 0x8BF2BF (damage slot 0; slots 1 and 2 do nothing, RW 0x9F3A3C / 0x918BA0). Without a body (Object + 0x25C) or a contain (+ 0x258) nothing.
//       health = body vslot 0x10, maxHealth = vslot 0x1C, before = health + DamageInfo + 0x74 (SSE), maxHealth unless that is above it (comiss, ja).
//       For each rider (contain vslot 0x118) that is a KINDOF_HORDE (template + 0x115 bit 5) with a horde interface (its contain's vslot 0x7C):
//         count = horde slot 0x180(0) (RW 0x8706DF: contained and entering), more than 1; slots = horde slot 0x17C (RW 0x86C8DE: Slots), not 0;
//         share = 1 / (maxHealth / slots) (x87); had = min(int(before * share) + 1, slots); keeps = min(int(health * share) + 1, slots) (_ftol2, unsigned);
//         count <= keeps: nobody. Else had - keeps members, or count - keeps when that would leave fewer than keeps (unsigned compares);
//         the first ones of the horde's contained list (vslot 0x118), as many as there are.
//       After all riders: each of those members that still exists (RW 0x449681) is killed, Object::kill(UNRESISTABLE, NORMAL) (RW 0x698EC3(8, 0)).
//     So one member always stays while the transport lives.
//   * xfer RW 0x8C651D: a version, then the base class (RW 0x9933FE), which is also the block of the unported shell: older saves load unchanged.
// Editions: read in RotWK 2.01 only; no BFME2 1.06 template uses the module.

#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/DamageModule.h"

class ModuleFactory;

class HordeTransportContainDamageModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class HordeTransportContainDamage : public BehaviorModule, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(HordeTransportContainDamage)
	HordeTransportContainDamage(Thing *thing, const HordeTransportContainDamageModuleData *data); ///< RW 0x8BF279
	DamageModuleInterface *getDamage() override { return this; }
	void onDamage(const DamageInfo &info) override;                                             ///< RW 0x8BF2BF
	void onBodyDamageStateChange(const DamageInfo *, BodyDamageType, BodyDamageType) override {} ///< RW 0x918BA0

	// RW 0x8BF3C5 .. 0x8BF42B: how many members a horde of `count` (of `slots`) loses when its transport's health goes from `before` to `health`
	static unsigned membersLost(unsigned count, unsigned slots, float before, float health, float maxHealth);

	static void registerClass(ModuleFactory &modules);
};
