// OpenBFME unit tests. GPL-3.0.
// TooltipUpgrade (RW 0x6504C2 / RW 0xC6F898; BFME2 0x004B7A9D / 0x004B7ADB):
// granting/removing upgrades updates DisplayName and Description overrides, newest applied wins when
// multiple TooltipUpgrade modules exist, MouseoverTooltip reads the override, and xfer round-trips.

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

TooltipUpgrade *firstTooltipUpgrade(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<TooltipUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("TooltipUpgrade: grant, newest-wins override, removal, and xfer round-trip")
{
	TooltipUpgradeWorld world;

	Object *hub = world.spawn("TestWallHub", 0, 40.0f, 40.0f);
	REQUIRE(hub != nullptr);

	CHECK(TooltipUpgrade::displayNameOf(*hub) == "");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "");

	const UpgradeTemplate *treb = TheUpgradeCenter->findUpgrade("Upgrade_Trebuchet");
	const UpgradeTemplate *banner = TheUpgradeCenter->findUpgrade("Upgrade_Banner");
	REQUIRE(treb != nullptr);
	REQUIRE(banner != nullptr);

	// Granting Upgrade_Trebuchet activates its DisplayName & Description.
	hub->giveUpgrade(treb);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:TrebuchetWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:TrebuchetWallHubDesc");

	// Advancing a frame and granting Upgrade_Banner overrides with the newer TooltipUpgrade.
	world.logic->runLogicFrame();
	hub->giveUpgrade(banner);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:BannerWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:BannerWallHubDesc");

	// Removing Upgrade_Banner falls back to the still-active Upgrade_Trebuchet override.
	hub->removeUpgrade(banner);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:TrebuchetWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:TrebuchetWallHubDesc");

	// Save active TooltipUpgrade state via xfer, remove upgrade, then restore.
	TooltipUpgrade *trebMod = firstTooltipUpgrade(*hub);
	REQUIRE(trebMod != nullptr);
	XferSave saver;
	trebMod->xfer(saver);
	const std::vector<std::uint8_t> bytes = saver.data();

	hub->removeUpgrade(treb);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "");

	XferLoad loader(bytes);
	trebMod->xfer(loader);
	CHECK(loader.atEnd() == true);
	CHECK(TooltipUpgrade::displayNameOf(*hub) == "OBJECT:TrebuchetWallHub");
	CHECK(TooltipUpgrade::descriptionOf(*hub) == "CONTROLBAR:TrebuchetWallHubDesc");
}
