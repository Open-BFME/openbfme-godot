// OpenBFME. GPL-3.0.
// See GameLogic/Module/MoneyCrateCollide.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/MoneyCrateCollide.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace
{
#define MCC_OFF(m) (int)offsetof(MoneyCrateCollideModuleData, m)
const FieldParse kMoneyCrateCollideParse[] = { // RW 0xC05E14
	{ "MoneyProvided", INI::parseUnsignedInt, nullptr, MCC_OFF(m_moneyProvided) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef MCC_OFF
} // namespace

void MoneyCrateCollideModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	CrateCollideModuleData::buildFieldParse(p);
	p.add(kMoneyCrateCollideParse);
}

bool MoneyCrateCollide::executeCrateBehavior(Object &other)
{
	// BFME2 0x004BC9E9 (MoneyCrateCollide.cpp)
	Object *crate = getObject();
	GameLogic &logic = crate->logic();
	Economy &economy = logic.economy();

	UnsignedInt money = m_moneyData->m_moneyProvided;
	if (economy.isMultiplayerGame())
	{
		const float mult = economy.multiPlayMoneyMult(economy.livePlayableCount(false));
		money = static_cast<UnsignedInt>(NumericState::ftol2Low32(NumericState::pc24MulW(static_cast<double>(money), static_cast<double>(mult))));
	}
	if (Player *player = other.getControllingPlayer())
	{
		const int scaledMoney = economy.applyHandicapMoney(*player, static_cast<int>(money));
		player->getMoney()->deposit(static_cast<std::uint32_t>(scaledMoney), &player->getScoreKeeper(), true);
		economy.noteIncome(*crate, *player, scaledMoney);
	}
	return true;
}

void MoneyCrateCollide::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferCrateCollide(x);
}

void MoneyCrateCollide::registerClass(ModuleFactory &factory)
{
	// RW 0x65AFAD / create RW 0x650F21 / createData RW 0x6560AF
	factory.bindTypedData<MoneyCrateCollideModuleData>("MoneyCrateCollide", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("MoneyCrateCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const MoneyCrateCollideModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("MoneyCrateCollide: the module data is not typed");
			}
			return std::make_unique<MoneyCrateCollide>(thing, typed);
		});
}
