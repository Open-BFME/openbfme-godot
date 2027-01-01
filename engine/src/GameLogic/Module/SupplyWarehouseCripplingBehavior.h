// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (SupplyWarehouseCripplingBehavior.cpp).
//
// SupplyWarehouseCripplingBehavior: a supply warehouse that is REALLYDAMAGED closes its dock until it is better again, and every warehouse repairs
// itself once it was left alone for a while.
//
// Target facts (read in the disassembly of both games; the code is the same in RotWK 2.01 and BFME2 1.06, so there is no edition gate):
//   * registration: RW site 0x6586CD, create RW 0x64C16D, createData RW 0x64C1A5, MODULETYPE_BEHAVIOR, mask 5 (UPDATE | DAMAGE).
//   * data (ctor RW 0x886CDE / BFME2 0x883A61, all three 0; table RW 0xC60420): SelfHealSupression and SelfHealDelay (parseDurationUnsignedInt
//     RW 0x73A429: milliseconds to frames), SelfHealAmount (parseReal RW 0x42ED00). "Supression" is the field's retail spelling.
//   * ctor RW 0x886D08 / BFME2 0x883A8B: both frames 0, asleep forever.
//   * onDamage RW 0x886D8D / BFME2 0x883B10; onHealing does nothing; onBodyDamageStateChange RW 0x886C76 / BFME2 0x8839F9;
//     update RW 0x886DBA / BFME2 0x883B3D; resetSelfHealSupression RW 0x886E20 / BFME2 0x883BA3; startCrippledEffects RW 0x886E38 / BFME2 0x883BBB;
//     stopCrippledEffects RW 0x886E4A / BFME2 0x883BCD; xfer RW 0x886E5C / BFME2 0x883BDF.
// No retail template of either game uses the module.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/DamageModule.h"
#include "GameLogic/Module/UpdateModule.h"

class ModuleFactory;

class SupplyWarehouseCripplingBehaviorModuleData : public ModuleData
{
public:
	UnsignedInt m_selfHealSupression = 0; ///< + 0x08, frames without healing after a hit
	UnsignedInt m_selfHealDelay = 0;      ///< + 0x0C, frames between two heals
	float m_selfHealAmount = 0.0f;        ///< + 0x10, health per heal

	static void buildFieldParse(MultiIniFieldParse &p);
};

class SupplyWarehouseCripplingBehavior : public UpdateModule, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(SupplyWarehouseCripplingBehavior) // RW 0x886E5C
	SupplyWarehouseCripplingBehavior(Thing *thing, const SupplyWarehouseCripplingBehaviorModuleData *data); // RW 0x886D08

	DamageModuleInterface *getDamage() override { return this; }

	void onDamage(const DamageInfo &info) override; // RW 0x886D8D
	void onBodyDamageStateChange(const DamageInfo *info, BodyDamageType oldState, BodyDamageType newState) override; // RW 0x886C76

	UpdateSleepTime update() override; // RW 0x886DBA
	void crc(StateHasher &hasher) const override;

	UnsignedInt healingSupressedUntilFrame() const { return m_healingSupressedUntilFrame; }
	UnsignedInt nextHealingFrame() const { return m_nextHealingFrame; }

	static void registerClass(ModuleFactory &modules);

private:
	void resetSelfHealSupression();     // RW 0x886E20
	void setDockCrippled(bool setting); // RW 0x886E38 (true) / 0x886E4A (false)

	const SupplyWarehouseCripplingBehaviorModuleData *m_data;
	UnsignedInt m_healingSupressedUntilFrame = 0; ///< + 0x24
	UnsignedInt m_nextHealingFrame = 0;           ///< + 0x28
};
