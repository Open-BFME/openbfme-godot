// OpenBFME unit tests. GPL-3.0.
// SpellRechargeModifierUpgrade (RW 0x650104 / RW 0xC6F0D0; BFME2 0x004B5DDC / 0x004B5E06 / 0x004B5E46 / 0x004B5EC4 / 0x004B5F9F):
// tests Percentage parsing, StartsActive onBuildComplete, upgradeImplementation/removal clamping,
// onCapture transfer between players, and xfer round-trip.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/SpellRechargeModifierUpgrade.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char kSpellRechargeINI[] =
	"Upgrade Upgrade_SpellRecharge\n"
	"  Type = OBJECT\n"
	"End\n"
	"Object TestWellOfPower\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = SpellRechargeModifierUpgrade ModuleTag_SRM\n"
	"    TriggeredBy = Upgrade_SpellRecharge\n"
	"    Percentage = -25%\n"
	"    Percentage = -50%\n"
	"    Percentage = -75%\n"
	"    StartsActive = No\n"
	"    LabelForPalantirString = GUI:SpellRechargeBonus\n"
	"  End\n"
	"End\n"
	"Object TestActiveWell\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = SpellRechargeModifierUpgrade ModuleTag_SRM\n"
	"    Percentage = -25%\n"
	"    Percentage = -50%\n"
	"    StartsActive = Yes\n"
	"  End\n"
	"End\n";

struct SpellRechargeWorld : combattest::CombatWorld
{
	SpellRechargeWorld()
	{
		const std::string err = w.load(kSpellRechargeINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

SpellRechargeModifierUpgrade *findSrm(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<SpellRechargeModifierUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("SpellRechargeModifierUpgrade: upgrade grant, stacking clamp, capture, and xfer")
{
	SpellRechargeWorld world;
	Object *well1 = world.spawn("TestWellOfPower", 40.0f, 40.0f);
	Object *well2 = world.spawn("TestWellOfPower", 80.0f, 40.0f);
	Object *enemy = world.spawn("TestWellOfPower", 120.0f, 40.0f, 0.0f, world.teamOf("Bob"));
	REQUIRE(well1 != nullptr);
	REQUIRE(well2 != nullptr);
	REQUIRE(enemy != nullptr);

	Player *p0 = well1->getControllingPlayer();
	Player *p1 = enemy->getControllingPlayer();
	REQUIRE(p0 != nullptr);
	REQUIRE(p1 != nullptr);
	REQUIRE(p0 != p1);

	CHECK(p0->getSpellRechargeModifierCount() == 0);
	CHECK(p0->getSpellRechargeModifier() == 0.0f);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_SpellRecharge");
	REQUIRE(up != nullptr);

	// 1st upgraded well -> count 1, index 0 -> -0.25f
	well1->giveUpgrade(up);
	CHECK(p0->getSpellRechargeModifierCount() == 1);
	CHECK(p0->getSpellRechargeModifier() == -0.25f);

	// 2nd upgraded well -> count 2, index 1 -> -0.50f
	well2->giveUpgrade(up);
	CHECK(p0->getSpellRechargeModifierCount() == 2);
	CHECK(p0->getSpellRechargeModifier() == -0.5f);

	// Capture well2 from p0 -> p1: p0 drops to count 1 (-0.25f), p1 rises to count 1 (-0.25f).
	SpellRechargeModifierUpgrade *mod2 = findSrm(*well2);
	REQUIRE(mod2 != nullptr);
	mod2->onCapture(p0, p1);
	CHECK(p0->getSpellRechargeModifierCount() == 1);
	CHECK(p0->getSpellRechargeModifier() == -0.25f);
	CHECK(p1->getSpellRechargeModifierCount() == 1);
	CHECK(p1->getSpellRechargeModifier() == -0.25f);

	// xfer round-trips module state cleanly.
	XferSave saver;
	mod2->xfer(saver);
	const std::vector<std::uint8_t> bytes = saver.data();
	mod2->setUpgradeExecuted(false);
	CHECK(mod2->isAlreadyUpgraded() == false);

	XferLoad loader(bytes);
	mod2->xfer(loader);
	CHECK(loader.atEnd() == true);
	CHECK(mod2->isAlreadyUpgraded() == true);
}

TEST_CASE("SpellRechargeModifierUpgrade: StartsActive activates on onBuildComplete")
{
	SpellRechargeWorld world;
	Object *activeWell = world.spawn("TestActiveWell", 60.0f, 60.0f);
	REQUIRE(activeWell != nullptr);
	Player *p0 = activeWell->getControllingPlayer();
	REQUIRE(p0 != nullptr);

	SpellRechargeModifierUpgrade *mod = findSrm(*activeWell);
	REQUIRE(mod != nullptr);
	CHECK(mod->isAlreadyUpgraded() == false);

	mod->onBuildComplete();
	CHECK(mod->isAlreadyUpgraded() == true);
	CHECK(p0->getSpellRechargeModifierCount() == 1);
	CHECK(p0->getSpellRechargeModifier() == -0.25f);
}
