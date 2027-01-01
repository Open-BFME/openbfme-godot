// OpenBFME. GPL-3.0.
//
// WeaponSetSpecialAbilityUpdate: a special ability that switches its object to the SPECIAL_ONE or SPECIAL_TWO weapon set for a while.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions, only the struct offsets differ):
//   * registration site RW 0x6597D9, create RW 0x64D74A / BFME2 0x0024DA71, createData RW 0x64D785 / BFME2 0x0024DAAC, vtable RW 0xC64780, the special
//     power update interface RW 0xC6475C; mask 1 (update).
//   * the data: SpecialAbilityUpdate's table (RW 0xC55F40), then RW 0xC05368 / BFME2 0x007EF008: WeaponsetEffectDuration (parseDurationUnsignedInt, + 0xD0 /
//     + 0xC8) and WhichWeaponSet (parseInt, + 0xD4 / + 0xCC), both 0 by default (RW 0x895A6E / BFME2 0x004923E2).
//   * startUnpacking RW 0x895B65 / BFME2 0x004924D9: the base's; WhichWeaponSet 1 sets weapon set flag 0x12 (SPECIAL_ONE), 2 sets 0x13 (SPECIAL_TWO),
//     whether or not the template has such a set (unlike HeroMode); the effect expiry (+ 0x2C) = now + WeaponsetEffectDuration + UnpackTime.
//   * triggerAbilityEffect RW 0x895B46 / BFME2 0x004924BA: the base's, then the effect expiry = now + WeaponsetEffectDuration.
//   * onEffectExpired RW 0x895BA9 / BFME2 0x0049251D: the expiry is cleared, then the same flag.
//   * allowsSpecialPowerUse RW 0x895BCF / BFME2 0x00492543: only while neither flag is set. It does not ask the base's RequiredConditions /
//     RejectedConditions.
//   * xfer RW 0x8C6E67 / BFME2 0x004CE0BE: version 1, then SpecialAbilityUpdate's; no field of its own.

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"

class ModuleFactory;

class WeaponSetSpecialAbilityUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	unsigned m_weaponsetEffectDuration = 0; ///< frames
	int m_whichWeaponSet = 0;               ///< 1: SPECIAL_ONE, 2: SPECIAL_TWO, anything else: none

	static void buildFieldParse(MultiIniFieldParse &p);
};

class WeaponSetSpecialAbilityUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(WeaponSetSpecialAbilityUpdate)
	WeaponSetSpecialAbilityUpdate(Thing *thing, const WeaponSetSpecialAbilityUpdateModuleData *data);

	bool allowsSpecialPowerUse() const override; // RW 0x895BCF
	unsigned effectExpiry() const { return m_effectExpiry; }

	static void registerClass(ModuleFactory &modules);

protected:
	void startUnpacking() override;       // RW 0x895B65
	void triggerAbilityEffect() override; // RW 0x895B46
	void onEffectExpired() override;      // RW 0x895BA9

private:
	void setChosenWeaponSet(bool on);
	const WeaponSetSpecialAbilityUpdateModuleData *m_weaponSetData;
};
