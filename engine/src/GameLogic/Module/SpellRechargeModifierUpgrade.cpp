// OpenBFME. GPL-3.0.
// See GameLogic/Module/SpellRechargeModifierUpgrade.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/SpellRechargeModifierUpgrade.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0x8BA26F: parsePercentToReal, appended to the vector (same parser as CostModifierUpgrade)
void parsePercentageAppend(INI *ini, void *, void *store, const void *)
{
	float value = 0.0f;
	INI::parsePercentToReal(ini, nullptr, &value, nullptr);
	static_cast<std::vector<float> *>(store)->push_back(value);
}

#define SRM_OFF(m) (int)offsetof(SpellRechargeModifierUpgradeModuleData, m)
// RW 0xC6F0D0 (3 rows, terminated)
const FieldParse kSpellRechargeModifier[] = {
	{ "Percentage", parsePercentageAppend, nullptr, SRM_OFF(m_percentage) },
	{ "StartsActive", INI::parseBool, nullptr, SRM_OFF(m_startsActive) },
	{ "LabelForPalantirString", INI::parseAsciiString, nullptr, SRM_OFF(m_labelForPalantirString) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef SRM_OFF
} // namespace

void SpellRechargeModifierUpgradeModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	buildBaseFieldParse(p);
	p.add(kSpellRechargeModifier);
}

SpellRechargeModifierUpgrade::SpellRechargeModifierUpgrade(Thing *thing, const SpellRechargeModifierUpgradeModuleData *data)
	: UpgradeModule(thing, data)
	, m_data(data)
{
}

void SpellRechargeModifierUpgrade::applyForCount(Player &player) const
{
	const std::vector<float> &percentage = m_data->m_percentage;
	if (percentage.empty())
	{
		getObject()->logic().reportError("SpellRechargeModifierUpgrade of " + getObject()->getTemplate()->getName() + ": no Percentage is given; no discount");
		player.science().setRechargeDiscount(0.0f);
		return;
	}
	const int index = std::min(std::max(player.getSpellRechargeModifierCount() - 1, 0), (int)percentage.size() - 1); // RW 0x8BA15D .. 0x8BA18E
	player.science().setRechargeDiscount(percentage[(size_t)index]);
}

void SpellRechargeModifierUpgrade::onBuildComplete()
{
	// RW 0x8B9FB6
	if (m_data->m_startsActive)
	{
		upgradeImplementation();
		setUpgradeExecuted(true);
	}
	m_built = true;
}

void SpellRechargeModifierUpgrade::upgradeImplementation()
{
	// RW 0x8BA139
	if (Player *player = getObject()->getControllingPlayer())
	{
		player->incSpellRechargeModifierCount();
		applyForCount(*player);
	}
}

void SpellRechargeModifierUpgrade::processUpgradeRemoval()
{
	// RW 0x8B9FE0
	if (!isAlreadyUpgraded())
	{
		return;
	}
	if (Player *player = getObject()->getControllingPlayer())
	{
		player->decSpellRechargeModifierCount();
		applyForCount(*player);
	}
}

void SpellRechargeModifierUpgrade::onCapture(Player *oldOwner, Player *newOwner)
{
	// RW 0x8BA05E: also for an upgrade that is not executed
	if (oldOwner)
	{
		oldOwner->decSpellRechargeModifierCount();
		applyForCount(*oldOwner);
	}
	if (newOwner)
	{
		newOwner->incSpellRechargeModifierCount();
		applyForCount(*newOwner);
	}
	setUpgradeExecuted(true);
}

void SpellRechargeModifierUpgrade::crc(StateHasher &h) const
{
	UpgradeModule::crc(h);
	h.addBool(m_built);
}

// Version 2 is the ported layout (BFME2 0x004B5E06: m_built + UpgradeModule::xfer).
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule block only).
void SpellRechargeModifierUpgrade::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		m_built = true;
		setUpgradeExecuted(false);
		return;
	}
	x.xferBool(&m_built);
	UpgradeModule::xfer(x);
}

void SpellRechargeModifierUpgrade::registerClass(ModuleFactory &factory)
{
	// RW 0x65A242 / create RW 0x650104 / createData RW 0x65013C
	factory.bindTypedData<SpellRechargeModifierUpgradeModuleData>("SpellRechargeModifierUpgrade", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("SpellRechargeModifierUpgrade", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SpellRechargeModifierUpgradeModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("SpellRechargeModifierUpgrade: the module data is not typed");
			}
			return std::make_unique<SpellRechargeModifierUpgrade>(thing, typed);
		});
}
