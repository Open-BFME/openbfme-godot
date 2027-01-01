// OpenBFME. GPL-3.0.
//
// GiveOrRestoreUpgradeSpecialPower: a special ability that alternates between giving UpgradeToGive (with the weapon set flags FlagsUsedForToggle) and giving back
// the upgrade it is to restore (without them).
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65AAE7, create RW 0x652D69 / BFME2 0x00252FC8, createData RW 0x652DA4 / BFME2 0x00253003; mask 1 (update).
//   * the data: SpecialAbilityUpdate's table (RW 0xC55F40), then RW 0xC764F0 / BFME2 0x0085F8C0: CommandButton (+ 0xD0 / + 0xC8, read by none of the class's
//     methods), UpgradeToGive (+ 0xD4 / + 0xCC), FlagsUsedForToggle (weapon set flags RW 0x6C9951, + 0xD8 / + 0xD0).
//   * the constructor RW 0x8D153A / BFME2 0x004CD0DC: the given byte (+ 0x88) false, the name of the upgrade to restore (+ 0x8C) empty.
//   * triggerAbilityEffect RW 0x8D1617 / BFME2 0x004CD1B9: the base's, then
//       given:     a name to restore that is neither empty nor "None" is given to the object (RW 0x69388B); given = false; with any flag in FlagsUsedForToggle
//                  the whole mask is cleared (RW 0x6911B7 / BFME2 0x00290AC1);
//       not given: the same test on the name to RESTORE, then UpgradeToGive is given; given = true; with any flag the mask is set (RW 0x68DECA / 0x0028D86F).
//   * nothing in either binary writes the name to restore: the behaviour interface's slot 0x9C (RW 0x8FF2DB / BFME2 0x004FA5F4) hands this module to a finder
//     (RW 0x8D14DA / BFME2 0x004CD07C) that has no caller. So in retail the power toggles its weapon set flags and never gives an upgrade.
//   * xfer RW 0x8C6E67 / BFME2 0x004CE0BE: version 1, then SpecialAbilityUpdate's: retail loses the given byte in a save.
// INFERENCE: the port saves and hashes the given byte and the name, so a loaded game goes on as the saved one would have.

#pragma once

#include "GameLogic/BitFlags.h"
#include "GameLogic/Module/SpecialAbilityModules.h"

#include <string>

class ModuleFactory;

class GiveOrRestoreUpgradeSpecialPowerModuleData : public SpecialAbilityUpdateModuleData
{
public:
	std::string m_commandButton;
	std::string m_upgradeToGive;
	WeaponConditionFlags m_flagsUsedForToggle{};

	static void buildFieldParse(MultiIniFieldParse &p);
};

class GiveOrRestoreUpgradeSpecialPower : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(GiveOrRestoreUpgradeSpecialPower)
	GiveOrRestoreUpgradeSpecialPower(Thing *thing, const GiveOrRestoreUpgradeSpecialPowerModuleData *data);

	bool isGiven() const { return m_given; }
	const std::string &upgradeToRestore() const { return m_upgradeToRestore; }
	// retail has the field and no code that writes it (see above)
	void setUpgradeToRestoreForTest(const std::string &name) { m_upgradeToRestore = name; }
	void crc(StateHasher &h) const override;

	static void registerClass(ModuleFactory &modules);

protected:
	void triggerAbilityEffect() override; // RW 0x8D1617

private:
	void give(const std::string &upgradeName);
	const GiveOrRestoreUpgradeSpecialPowerModuleData *m_giveData;
	bool m_given = false;           ///< RW + 0x88
	std::string m_upgradeToRestore; ///< RW + 0x8C
};
