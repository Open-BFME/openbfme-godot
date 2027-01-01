// OpenBFME. GPL-3.0.
//
// CashHackSpecialPower: a cast at an object takes money from its player and gives it to the caster's.
//
// TARGET FACTS (read in both binaries; RotWK 2.01 VA / BFME2 1.06 RVA; the logic is the same in both editions):
//   * registration site RW 0x65B3DA, create RW 0x6516BD / BFME2 0x0025191F, createData RW 0x6516F5 / BFME2 0x00251957, vtable RW 0xC732C0, the special power
//     interface RW 0xC73258.
//   * the data (RW 0x8C6B5B / BFME2 0x004C2955): SpecialPowerModule's table, then RW 0xC733A4 / BFME2 0x0085C724: UpgradeMoneyAmount (RW 0x8C6B1E / BFME2
//     0x004C2918: a science and an amount, appended to the list at + 0x7C) and MoneyAmount (parseInt, + 0x88), 0 by default.
//   * the amount wanted (RW 0x8C7393 / BFME2 0x004C31A8): the amount of the first UpgradeMoneyAmount whose science the caster's player has, else MoneyAmount.
//   * doSpecialPowerAtObject RW 0x8C68D6 / BFME2 0x004C26D0: nothing while the object is disabled or without a target; SpecialPowerModule's (RW 0x8980EF),
//     whose own gate does not stop what follows; the UNSIGNED smaller of the amount wanted and the victim player's money (so a negative amount takes
//     everything); above 0 it is withdrawn from the victim's player (RW 0x7B17EF) and deposited with the caster's (RW 0x7B18B8), both through their score
//     keepers and with the money sound. Then the texts: "GUI:AddCash" 20 above the caster in 0xFF00FF00 and "GUI:LoseCash" 30 above the victim in 0xFFFF0000.
//   * doSpecialPowerAtLocation RW 0x8851E4 / BFME2 0x0050B238: empty.
//   * xfer RW 0x8C6606 / BFME2 0x004C8A95: version 1, then SpecialPowerModule's; no field of its own.
// INFERENCE: a caster or victim without a player steals nothing (retail reads through the null player). The gain is shown by the income text (its height and
// colour, not retail's); the loss text is not shown: stop S-7784.

#pragma once

#include "GameLogic/Module/SpecialPowerModules.h"

#include <vector>

class CashHackSpecialPowerModuleData : public SpecialPowerModuleData
{
public:
	struct UpgradeMoney
	{
		int science = -1;
		int amount = 0;
	};
	std::vector<UpgradeMoney> m_upgradeMoneyAmounts;
	int m_moneyAmount = 0;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class CashHackSpecialPower : public SpecialPowerModule
{
public:
	OBFME_MODULE_XFER(CashHackSpecialPower)
	CashHackSpecialPower(Thing *thing, const CashHackSpecialPowerModuleData *data);

	void doSpecialPowerAtObject(Object *target, unsigned options) override;       // RW 0x8C68D6
	void doSpecialPowerAtLocation(const Coord3D &loc, unsigned options) override; // RW 0x8851E4
	int findAmountToSteal() const;                                                // RW 0x8C7393

	static void registerClass(ModuleFactory &modules);

private:
	const CashHackSpecialPowerModuleData *m_cashData;
};
