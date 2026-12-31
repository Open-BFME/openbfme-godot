// OpenBFME unit tests. GPL-3.0.
// AICatalog (Commander v2): what a faction can have is read from whatever the loaded data holds, a mod's included.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "ProdTestUtil.h"

#include "Common/PlayerTemplate.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/SkirmishAI/AICatalog.h"

#include <string>
#include <vector>

TEST_CASE("ai catalog: a command set upgrade that names no set adds none, with and without a set of the object's own")
{
	combattest::CombatWorld w;
	UpgradeModuleClasses::registerAll(w.w.modules);
	const std::string error = w.w.load("Upgrade Upgrade_Any\n  Type = OBJECT\nEnd\nUpgrade Upgrade_Other\n  Type = OBJECT\nEnd\n"
									   "ChildObject BareSwordsman Swordsman\n"
									   "  Behavior = CommandSetUpgrade ModuleTag_NoSet\n"
									   "    TriggeredBy = Upgrade_Any\n"
									   "  End\n"
									   "End\n"
									   "ChildObject SetSwordsman Swordsman\n"
									   "  CommandSet = OwnSet\n"
									   "  Behavior = CommandSetUpgrade ModuleTag_NoSet\n"
									   "    TriggeredBy = Upgrade_Any\n"
									   "  End\n"
									   "  Behavior = CommandSetUpgrade ModuleTag_OtherSet\n"
									   "    TriggeredBy = Upgrade_Other\n"
									   "    CommandSet = OtherSet\n"
									   "  End\n"
									   "End\n"
									   "ChildObject LateSwordsman Swordsman\n"
									   "  Behavior = CommandSetUpgrade ModuleTag_OtherSet\n"
									   "    TriggeredBy = Upgrade_Other\n"
									   "    CommandSet = OtherSet\n"
									   "  End\n"
									   "End\n",
		INI_LOAD_OVERWRITE, "mod.ini");
	REQUIRE_MESSAGE(error.empty(), error);
	AICatalog catalog;
	catalog.build(*w.logic, PlayerTemplate(), { "BareSwordsman", "SetSwordsman", "LateSwordsman" });
	REQUIRE(catalog.items().size() == 3);
	CHECK(catalog.items()[0].sets.empty());
	CHECK(catalog.items()[0].setUpgrades.empty());
	CHECK(catalog.items()[1].sets == std::vector<std::string>{ "OwnSet", "OtherSet" });
	REQUIRE(catalog.items()[1].setUpgrades.size() == 1);
	CHECK(catalog.items()[1].setUpgrades.begin()->first == "OtherSet");
	CHECK(catalog.items()[1].setUpgrades.begin()->second == std::vector<std::string>{ "Upgrade_Other" });
	CHECK(catalog.items()[1].ownSet == "OwnSet");
	// without a set of its own the first one still needs its upgrade
	CHECK(catalog.items()[2].ownSet.empty());
	CHECK(catalog.items()[2].sets == std::vector<std::string>{ "OtherSet" });
	REQUIRE(catalog.items()[2].setUpgrades.size() == 1);
	CHECK(catalog.items()[2].setUpgrades.begin()->first == "OtherSet");
	CHECK(catalog.items()[2].setUpgrades.begin()->second == std::vector<std::string>{ "Upgrade_Other" });
}

TEST_CASE("ai catalog: a worker's offer is the one of the command set it has now")
{
	prodtest::ProdWorld w;
	UpgradeModuleClasses::registerAll(w.w.modules);
	w.load("Upgrade Upgrade_Plans\n  Type = OBJECT\nEnd\n"
		   "Object Hall\n  KindOf = STRUCTURE\nEnd\n"
		   "Object Tower\n  KindOf = STRUCTURE\nEnd\n"
		   "CommandButton Command_BuildHall\n  Command = DOZER_CONSTRUCT\n  Object = Hall\nEnd\n"
		   "CommandButton Command_BuildTower\n  Command = DOZER_CONSTRUCT\n  Object = Tower\nEnd\n"
		   "CommandSet FirstPlans\n  1 = Command_BuildHall\nEnd\n"
		   "CommandSet MorePlans\n  1 = Command_BuildTower\n  2 = Command_BuildHall\nEnd\n"
		   "Object Mason\n"
		   "  KindOf = INFANTRY DOZER\n"
		   "  CommandSet = FirstPlans\n"
		   "  Behavior = CommandSetUpgrade ModuleTag_Plans\n"
		   "    TriggeredBy = Upgrade_Plans\n"
		   "    CommandSet = MorePlans\n"
		   "  End\n"
		   "End\n");
	AICatalog catalog;
	catalog.build(*w.logic, PlayerTemplate(), { "Mason" });
	const int hall = catalog.find(*w.logic->things().findTemplate("Hall")), tower = catalog.find(*w.logic->things().findTemplate("Tower"));
	REQUIRE(hall == 1);
	REQUIRE(tower == 2);
	Object *mason = w.make("Mason");
	REQUIRE(mason != nullptr);
	REQUIRE(catalog.offerToBuild(hall, *mason) != nullptr);
	CHECK(catalog.offerToBuild(hall, *mason)->slot == 0);
	CHECK(catalog.offerToBuild(tower, *mason) == nullptr); // the hall's button is in the slot the tower would have
	mason->giveUpgrade("Upgrade_Plans");
	REQUIRE(mason->getCommandSetName() == "MorePlans");
	REQUIRE(catalog.offerToBuild(hall, *mason) != nullptr);
	CHECK(catalog.offerToBuild(hall, *mason)->slot == 1);
	REQUIRE(catalog.offerToBuild(tower, *mason) != nullptr);
	CHECK(catalog.offerToBuild(tower, *mason)->slot == 0);
}
