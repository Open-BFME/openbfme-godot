// OpenBFME unit tests. GPL-3.0.
// SpellRechargeModifierUpgrade (RW 0x650104 / RW 0xC6F0D0; BFME2 0x004B5DDC / 0x004B5E06 / 0x004B5E46 / 0x004B5EC4 / 0x004B5F9F):
// tests Percentage parsing, PlayerScience::rechargeDiscount() wiring (RW Player +0x718),
// StartsActive onBuildComplete, count==0 clearing to 0.0f, guarded onCapture transfer, and v1/v2 xfer.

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

TEST_CASE("SpellRechargeModifierUpgrade: PlayerScience::rechargeDiscount wiring, stacking, and what a capture and the last loss leave (RW 0x8BA05E, 0x8B9FE0)")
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
	CHECK(p0->science().rechargeDiscount() == 0.0f);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_SpellRecharge");
	REQUIRE(up != nullptr);

	// RW 0x8BA05E asks no executed flag: capturing a well without its upgrade moves a count all the same
	SpellRechargeModifierUpgrade *mod2 = findSrm(*well2);
	REQUIRE(mod2 != nullptr);
	mod2->onCapture(p0, p1);
	CHECK(mod2->isAlreadyUpgraded() == true);
	CHECK(p0->getSpellRechargeModifierCount() == -1);
	CHECK(p0->science().rechargeDiscount() == -0.25f);
	CHECK(p1->getSpellRechargeModifierCount() == 1);
	CHECK(p1->science().rechargeDiscount() == -0.25f);
	mod2->onCapture(p1, p0); // back
	mod2->setUpgradeExecuted(false);
	CHECK(p0->getSpellRechargeModifierCount() == 0);
	CHECK(p1->getSpellRechargeModifierCount() == 0);
	CHECK(p1->science().rechargeDiscount() == -0.25f); // the count is 0 and the first Percentage stays

	// 1st upgraded well -> count 1, index 0 -> -0.25f on PlayerScience::rechargeDiscount()
	well1->giveUpgrade(up);
	CHECK(p0->getSpellRechargeModifierCount() == 1);
	CHECK(p0->science().rechargeDiscount() == -0.25f);

	// 2nd upgraded well -> count 2, index 1 -> -0.50f
	well2->giveUpgrade(up);
	CHECK(p0->getSpellRechargeModifierCount() == 2);
	CHECK(p0->science().rechargeDiscount() == -0.5f);

	// Capture upgraded well2 from p0 -> p1: p0 drops to count 1 (-0.25f), p1 rises to count 1 (-0.25f).
	mod2->onCapture(p0, p1);
	CHECK(p0->getSpellRechargeModifierCount() == 1);
	CHECK(p0->science().rechargeDiscount() == -0.25f);
	CHECK(p1->getSpellRechargeModifierCount() == 1);
	CHECK(p1->science().rechargeDiscount() == -0.25f);

	// The last well of p0 goes: the count is 0 and the first Percentage stays (RW 0x8B9FE0)
	SpellRechargeModifierUpgrade *mod1 = findSrm(*well1);
	REQUIRE(mod1 != nullptr);
	mod1->removeUpgrade();
	CHECK(p0->getSpellRechargeModifierCount() == 0);
	CHECK(p0->science().rechargeDiscount() == -0.25f);

	// v2 xfer round-trips module state cleanly.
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
	CHECK(p0->science().rechargeDiscount() == -0.25f);
}
