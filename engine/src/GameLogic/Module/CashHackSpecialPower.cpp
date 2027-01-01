// OpenBFME. GPL-3.0.
// See GameLogic/Module/CashHackSpecialPower.h.

#include "GameLogic/Module/CashHackSpecialPower.h"

#include "Common/Player.h"
#include "Common/Science.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
const char *const kStopCashHackTexts =
	"[S-7784] CashHackSpecialPower (RW 0x8C68D6): the stolen money moves, and its \"GUI:AddCash\" text is the income text over the caster (10 above it in the "
	"player's colour, not 20 above it in green); the red \"GUI:LoseCash\" text 30 above the victim is not shown";

// RW 0x8C6B1E / BFME2 0x004C2918: parseScience (RW 0x73AFE3), then parseInt
void parseUpgradeMoneyAmount(INI *ini, void *, void *store, const void *)
{
	const char *science = ini->getNextToken();
	if (!TheScienceStore)
	{
		throw INIPlainIntError("TheScienceStore==NULL"); // RW 0x73AFFA
	}
	CashHackSpecialPowerModuleData::UpgradeMoney entry;
	entry.science = TheScienceStore->friend_lookupScience(science);
	INI::parseInt(ini, nullptr, &entry.amount, nullptr);
	static_cast<std::vector<CashHackSpecialPowerModuleData::UpgradeMoney> *>(store)->push_back(entry);
}

// RW 0xC733A4 / BFME2 0x0085C724
const FieldParse kCashHackFieldParse[] = {
	{ "UpgradeMoneyAmount", parseUpgradeMoneyAmount, nullptr, (int)offsetof(CashHackSpecialPowerModuleData, m_upgradeMoneyAmounts) },
	{ "MoneyAmount", INI::parseInt, nullptr, (int)offsetof(CashHackSpecialPowerModuleData, m_moneyAmount) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void CashHackSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialPowerModuleData::buildFieldParse(p);
	p.add(kCashHackFieldParse);
}

CashHackSpecialPower::CashHackSpecialPower(Thing *thing, const CashHackSpecialPowerModuleData *data)
	: SpecialPowerModule(thing, data)
	, m_cashData(data)
{
}

int CashHackSpecialPower::findAmountToSteal() const
{
	if (const Player *player = getObject()->getControllingPlayer())
	{
		for (const CashHackSpecialPowerModuleData::UpgradeMoney &entry : m_cashData->m_upgradeMoneyAmounts)
		{
			if (player->hasScience(entry.science))
			{
				return entry.amount;
			}
		}
	}
	return m_cashData->m_moneyAmount;
}

void CashHackSpecialPower::doSpecialPowerAtObject(Object *target, unsigned options)
{
	Object *obj = getObject();
	if (obj->getDisabledMask() != DISABLEDMASK_NONE || !target)
	{
		return;
	}
	SpecialPowerModule::doSpecialPowerAtObject(target, options);
	Player *victimPlayer = target->getControllingPlayer();
	Player *ownPlayer = obj->getControllingPlayer();
	if (!victimPlayer || !ownPlayer)
	{
		return;
	}
	const std::uint32_t cash = std::min((std::uint32_t)findAmountToSteal(), victimPlayer->getMoney()->countMoney());
	if (cash == 0)
	{
		return;
	}
	victimPlayer->withdrawMoney(cash, true);
	ownPlayer->depositMoney(cash, true);
	obj->logic().economy().noteIncome(*obj, *ownPlayer, (int)cash);
	obj->logic().noteStop(kStopCashHackTexts);
}

void CashHackSpecialPower::doSpecialPowerAtLocation(const Coord3D &, unsigned)
{
}

// Saved: SpecialPowerModule's timer, pause and counters; the class has no field of its own. Version 1 is the block of the unported shell.
void CashHackSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		resetSpecialPowerModule();
		return;
	}
	SpecialPowerModule::xfer(x);
}

void CashHackSpecialPower::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<CashHackSpecialPowerModuleData>("CashHackSpecialPower", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("CashHackSpecialPower", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CashHackSpecialPowerModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("CashHackSpecialPower: the module data is not typed");
			}
			return std::make_unique<CashHackSpecialPower>(thing, typed);
		});
}
