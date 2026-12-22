// OpenBFME unit tests. GPL-3.0.
// TooltipUpgrade (RW 0x6504C2 / RW 0xC6F898; BFME2 0x004B7A9D / 0x004B7ADB):
// granting upgrades sets the single DisplayName/Description override on the object, removal respects
// BFME2's isAlreadyUpgraded() guard and clears without resurrecting prior overrides, and xfer supports
// both v2 round-trips and pre-port v1 UnportedBehaviorModule shells.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/TooltipUpgrade.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char kTooltipUpgradeINI[] =
	"Upgrade Upgrade_Trebuchet\n"
	"  Type = OBJECT\n"
	"End\n"
	"Upgrade Upgrade_Banner\n"
	"  Type = OBJECT\n"
	"End\n"
	"Object TestWallHub\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  DisplayName = OBJECT:BaseWallHub\n"
	"  Description = CONTROLBAR:BaseWallHubDesc\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = TooltipUpgrade ModuleTag_TrebTooltip\n"
	"    TriggeredBy = Upgrade_Trebuchet\n"
	"    DisplayName = OBJECT:TrebuchetWallHub\n"
	"    Description = CONTROLBAR:TrebuchetWallHubDesc\n"
	"  End\n"
	"  Behavior = TooltipUpgrade ModuleTag_BannerTooltip\n"
	"    TriggeredBy = Upgrade_Banner\n"
	"    DisplayName = OBJECT:BannerWallHub\n"
	"    Description = CONTROLBAR:BannerWallHubDesc\n"
	"  End\n"
	"End\n";

struct TooltipUpgradeWorld : combattest::CombatWorld
{
	TooltipUpgradeWorld()
	{
		const std::string err = w.load(kTooltipUpgradeINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

std::vector<TooltipUpgrade *> tooltipUpgradesOf(Object &o)
{
	std::vector<TooltipUpgrade *> out;
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<TooltipUpgrade *>(m.get()))
		{
			out.push_back(u);
		}
	}
	return out;
}
} // namespace

TEST_CASE("TooltipUpgrade: single override, donor removal semantics, and v1/v2 xfer")
{
	TooltipUpgradeWorld world;
	Object *hub = world.spawn("TestWallHub", 40.0f, 40.0f);
	REQUIRE(hub != nullptr);

	const std::vector<TooltipUpgrade *> mods = tooltipUpgradesOf(*hub);
	REQUIRE(mods.size() == 2);

	CHECK(TooltipUpgrade::displayNameOf(*hub) == "");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "");

	const UpgradeTemplate *treb = TheUpgradeCenter->findUpgrade("Upgrade_Trebuchet");
	const UpgradeTemplate *banner = TheUpgradeCenter->findUpgrade("Upgrade_Banner");
	REQUIRE(treb != nullptr);
	REQUIRE(banner != nullptr);

	// Granting Upgrade_Trebuchet sets the object's single tooltip override.
	hub->giveUpgrade(treb);
	CHECK(mods[0]->isAlreadyUpgraded() == true);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:TrebuchetWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:TrebuchetWallHubDesc");

	// Granting Upgrade_Banner replaces the single override.
	hub->giveUpgrade(banner);
	CHECK(mods[1]->isAlreadyUpgraded() == true);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:BannerWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:BannerWallHubDesc");

	// Direct UpgradeMux::removeUpgrade (BFME2 0x004B7ADB while isAlreadyUpgraded() is true)
	// clears the single override without resurrecting Upgrade_Trebuchet's label.
	mods[1]->removeUpgrade();
	CHECK(mods[1]->isAlreadyUpgraded() == false);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "");

	// Save executed Upgrade_Trebuchet via v2 xfer, clear, then restore.
	XferSave saver;
	mods[0]->xfer(saver);
	const std::vector<std::uint8_t> v2Bytes = saver.data();

	mods[0]->setUpgradeExecuted(false);
	hub->clearTooltipOverrides();
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "");

	XferLoad v2Loader(v2Bytes);
	mods[0]->xfer(v2Loader);
	CHECK(v2Loader.atEnd() == true);
	CHECK(mods[0]->isAlreadyUpgraded() == true);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:TrebuchetWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:TrebuchetWallHubDesc");

	// Pre-port v1 UnportedBehaviorModule shell (outer v1 + BehaviorModule/ObjectModule/Module v1) loads cleanly un-executed.
	XferSave v1Saver;
	for (int i = 0; i < 4; ++i)
	{
		XferVersion v1{ 1, 1 };
		v1Saver.xferVersion(v1);
	}
	XferLoad v1Loader(v1Saver.data());
	mods[0]->xfer(v1Loader);
	CHECK(v1Loader.atEnd() == true);
	CHECK(mods[0]->isAlreadyUpgraded() == false);
}
