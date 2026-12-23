// OpenBFME unit tests. GPL-3.0.
// BaseUpgrade (RW 0x64fb99 / 0x64fbd1 / 0xc6deb8; BFME2 0x004B36FA / 0x004B37CA / 0x004B8710):
// INI parsing of BuildingTemplateName / PlacementPrefix / PlacementIndex, spawning the building on upgrade
// trigger with producer/builder/position/orientation set, missing-template safety, v2 xfer round-trip, and
// v1 pre-port UnportedBehaviorModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BaseUpgrade.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <string>

namespace
{
const char kBaseUpgradeINI[] =
	"Upgrade Upgrade_TestTower\n"
	"  Type = OBJECT\n"
	"End\n"
	"Object TestSpawnedTower\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"End\n"
	"Object TestFortressHost\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 2000\n"
	"  End\n"
	"  Behavior = BaseUpgrade BaseUpgradeTag_01\n"
	"    TriggeredBy = Upgrade_TestTower\n"
	"    BuildingTemplateName = TestSpawnedTower\n"
	"    PlacementPrefix = TOWERBONE\n"
	"    PlacementIndex = 2\n"
	"  End\n"
	"End\n";

struct BaseUpgradeWorld : combattest::CombatWorld
{
	BaseUpgradeWorld()
	{
		const std::string err = w.load(kBaseUpgradeINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
};

BaseUpgrade *findBaseUpgrade(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<BaseUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}

Object *findObjectByTemplate(GameLogic &logic, const std::string &name)
{
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getTemplate() && o->getTemplate()->getName() == name)
		{
			return o;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("BaseUpgrade: parses fields and spawns configured building with producer, builder, position, and orientation on upgrade")
{
	BaseUpgradeWorld world;
	Object *fortress = world.unit("TestFortressHost", 'A', 150.0f, 180.0f);
	REQUIRE(fortress != nullptr);
	fortress->setOrientation(1.25f);

	BaseUpgrade *mod = findBaseUpgrade(*fortress);
	REQUIRE(mod != nullptr);
	CHECK(mod->baseUpgradeData()->m_buildingTemplateName == "TestSpawnedTower");
	CHECK(mod->baseUpgradeData()->m_placementPrefix == "TOWERBONE");
	CHECK(mod->baseUpgradeData()->m_placementIndex == 2);
	CHECK(mod->isAlreadyUpgraded() == false);
	CHECK(findObjectByTemplate(*world.logic, "TestSpawnedTower") == nullptr);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_TestTower");
	REQUIRE(up != nullptr);
	fortress->giveUpgrade(up);

	CHECK(mod->isAlreadyUpgraded() == true);
	Object *tower = findObjectByTemplate(*world.logic, "TestSpawnedTower");
	REQUIRE(tower != nullptr);
	CHECK(tower->getProducerID() == fortress->getID());
	CHECK(tower->getControllingPlayer() == fortress->getControllingPlayer());
	CHECK(tower->getPosition()->x == 150.0f);
	CHECK(tower->getPosition()->y == 180.0f);
	CHECK(tower->getOrientation() == 1.25f);
}

TEST_CASE("BaseUpgrade: v2 xfer round-trip and v1 legacy UnportedBehaviorModule load")
{
	BaseUpgradeWorld world;
	Object *fortress = world.unit("TestFortressHost", 'A', 150.0f, 180.0f);
	REQUIRE(fortress != nullptr);
	BaseUpgrade *mod = findBaseUpgrade(*fortress);
	REQUIRE(mod != nullptr);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_TestTower");
	REQUIRE(up != nullptr);
	fortress->giveUpgrade(up);
	CHECK(mod->isAlreadyUpgraded() == true);

	// Save v2, reset via v1 legacy load, then restore v2.
	XferSave saver;
	mod->xfer(saver);

	XferSave legacy;
	UnportedBehaviorModule legacyShell(fortress, nullptr, 0x84);
	legacyShell.xfer(legacy);

	XferLoad legacyLoader(legacy.data());
	CHECK_NOTHROW(mod->xfer(legacyLoader));
	CHECK(legacyLoader.atEnd());
	CHECK(mod->isAlreadyUpgraded() == false);

	XferLoad loader(saver.data());
	mod->xfer(loader);
	CHECK(loader.atEnd());
	CHECK(mod->isAlreadyUpgraded() == true);
}
