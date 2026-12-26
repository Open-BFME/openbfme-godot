// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (UpgradeModule.h).
//
// SpellRechargeModifierUpgrade: tracks the controlling player's spell recharge modifier count and
// updates Player::m_spellRechargeModifier from its Percentage table on upgrade, build complete
// (when StartsActive), capture, and removal.
//
// Target facts (RotWK 2.01, engine/data/rotwk-201/module-registry.json & field-tables.json):
//   * Module registration: create RW 0x650104, createData RW 0x65013C, vtable RW 0xC6F050, site RW 0x65A242,
//     type MODULETYPE_BEHAVIOR (0), mask 0x8C (140).
//   * Field tables: UpgradeModuleData (RW 0xC76AD8, extra 8) + own table RW 0xC6F0D0:
//       - Percentage (+0x138 / offset 312, RW 0x8BA26F parsePercentToReal appended to vector)
//       - StartsActive (+0x144 / offset 324, RW 0x42E558 parseBool)
//       - LabelForPalantirString (+0x148 / offset 328, RW 0x42EE5E parseAsciiString)
//
// Donor facts (BFME2 1.06, Open-BFME/BFME2-Rebuild):
//   * SpellRechargeModifierUpgradeModuleData.h (size 0x12C): m_percentage (+0x118), m_startsActive (+0x124),
//     m_labelForPalantirString (+0x128).
//   * src/unk/O004B5D0B.cpp:
//       - ctor (BFME2 0x004B5D7D): m_built = true (+0x20).
//       - onBuildComplete (BFME2 0x004B5DDC): if m_startsActive, runs upgradeImplementation() and setUpgradeExecuted(true); m_built = true.
//       - xfer (BFME2 0x004B5E06): version (1, 2), bool m_built (v >= 2), UpgradeModule::xfer.
//       - upgradeImplementation (BFME2 0x004B5F9F): incSpellRechargeModifierCount(), index = clamp(count - 1, 0, size - 1), setSpellRechargeModifier(percentage[index]).
//       - upgradeRemovalImplementation (BFME2 0x004B5E46): when isAlreadyUpgraded(), decSpellRechargeModifierCount(), updates modifier from percentage[clamp(count - 1, 0, size - 1)].
//       - onCapture (BFME2 0x004B5EC4): donor transfers count/modifier unconditionally and sets upgradeExecuted(true).
//
// Read in RotWK game.dat (constructor RW 0x8B9F57; the same as the donor's):
//   * upgradeImplementation RW 0x8BA139, onBuildComplete RW 0x8B9FB6, processUpgradeRemoval RW 0x8B9FE0 (an executed upgrade only; onDelete RW 0x8B9B3C
//     jumps to it), onCapture RW 0x8BA05E.
//   * Each sets the discount (Player + 0x718, RW 0x6AAAEE) to Percentage[min(max(count - 1, 0), size - 1)], count = Player + 0x71C (++ RW 0x6AAAE0,
//     -- RW 0x6AAAE7, no lower bound). So a player who loses the last such building keeps the first Percentage.
//   * onCapture does not ask whether the upgrade is executed (CostModifierUpgrade's RW 0x8B9C4D does): the old owner's count always goes down, the new
//     owner's up, and the upgrade is executed afterwards.
//   * An empty Percentage list: RotWK reads before the list. OpenBFME reports it and gives no discount (no retail object: SignalFire lists two).
#pragma once

#include "GameLogic/Module/UpgradeModule.h"

#include <string>
#include <vector>

class ModuleFactory;
class Player;
class StateHasher;

class SpellRechargeModifierUpgradeModuleData : public UpgradeModuleData
{
public:
	std::vector<float> m_percentage;      ///< Percentage (RW 0xC6F0D0 +0x138; BFME2 +0x118)
	bool m_startsActive = false;          ///< StartsActive (RW 0xC6F0D0 +0x144; BFME2 +0x124)
	std::string m_labelForPalantirString; ///< LabelForPalantirString (RW 0xC6F0D0 +0x148; BFME2 +0x128)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class SpellRechargeModifierUpgrade : public UpgradeModule, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(SpellRechargeModifierUpgrade) // BFME2 0x004B5E06
	SpellRechargeModifierUpgrade(Thing *thing, const SpellRechargeModifierUpgradeModuleData *data);

	CreateModuleInterface *getCreate() override { return this; }
	void onCreate() override {}
	void onDelete() override { processUpgradeRemoval(); }
	void onBuildComplete() override;                         // RW 0x8B9FB6
	void onCapture(Player *oldOwner, Player *newOwner) override; // RW 0x8BA05E
	void crc(StateHasher &h) const override;

	const SpellRechargeModifierUpgradeModuleData *moduleData() const { return m_data; }
	static void registerClass(ModuleFactory &factory);

protected:
	void upgradeImplementation() override; // RW 0x8BA139
	void processUpgradeRemoval() override; // RW 0x8B9FE0

private:
	void applyForCount(Player &player) const; ///< RW 0x8BA156 .. 0x8BA1A2
	const SpellRechargeModifierUpgradeModuleData *m_data;
	bool m_built = true; ///< BFME2 +0x20 (m_unk0x20)
};
