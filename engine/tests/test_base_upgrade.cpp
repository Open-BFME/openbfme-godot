// OpenBFME unit tests. GPL-3.0.
// BaseUpgrade (RW 0x64fb99 / 0x64fbd1 / 0xc6deb8; BFME2 0x004B36FA / 0x004B37CA / 0x004B8710):
// INI parsing of BuildingTemplateName / PlacementPrefix / PlacementIndex, spawning the building at
// the configured placement bone (via ProjectileLaunchOffsets::multiLogicalBones) or falling back to
// owner transform with error reporting when no provider is installed, missing-template error reporting,
// v2 xfer round-trip, and v1 pre-port UnportedBehaviorModule save-migration load.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BaseUpgrade.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <array>
#include <cstring>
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
	"End\n"
	"Object TestFortressMissingTemplate\n"
	"  KindOf = STRUCTURE SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 2000\n"
	"  End\n"
	"  Behavior = BaseUpgrade BaseUpgradeTag_01\n"
	"    TriggeredBy = Upgrade_TestTower\n"
	"    BuildingTemplateName = NonExistentBuildingTemplate\n"
	"    PlacementPrefix = TOWERBONE\n"
	"    PlacementIndex = 1\n"
	"  End\n"
	"End\n";

struct StubPlacementBones : ProjectileLaunchOffsets
{
	std::string expectedPrefix;
	int boneCount = 0;
	float bones[4][12]{};

	bool launchOffset(const Object &, int, int, float[12]) override { return false; }

	int multiLogicalBones(const Object &, const std::string &prefix, const std::array<std::uint32_t, 19> &, int maxBones, float (*out)[12]) override
	{
		if (prefix != expectedPrefix)
		{
			return 0;
		}
		const int n = boneCount < maxBones ? boneCount : maxBones;
		for (int i = 0; i < n; ++i)
		{
			std::memcpy(out[i], bones[i], sizeof(bones[i]));
		}
		return n;
	}
};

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

TEST_CASE("BaseUpgrade: spawns building at configured placement bone when bone provider is installed")
{
	BaseUpgradeWorld world;
	StubPlacementBones provider;
	provider.expectedPrefix = "TOWERBONE";
	provider.boneCount = 2;
	// multiLogicalBones returns suffix 01 at bones[0] and suffix 02 at bones[1].
	// PlacementIndex = 2 selects bones[1] (the last valid bone): translated by (20, -10, 4) and rotated +90 deg around Z.
	for (int i = 0; i < 2; ++i)
	{
		provider.bones[i][0] = 1.0f;
		provider.bones[i][5] = 1.0f;
		provider.bones[i][10] = 1.0f;
	}
	// Bone 1 (suffix 02): cos(pi/2)=0, sin(pi/2)=1 -> row0=(0,-1,0,20), row1=(1,0,0,-10), row2=(0,0,1,4)
	provider.bones[1][0] = 0.0f;
	provider.bones[1][1] = -1.0f;
	provider.bones[1][3] = 20.0f;
	provider.bones[1][4] = 1.0f;
	provider.bones[1][5] = 0.0f;
	provider.bones[1][7] = -10.0f;
	provider.bones[1][11] = 4.0f;
	world.logic->combat().setLaunchOffsets(&provider);

	Object *fortress = world.unit("TestFortressHost", 'A', 150.0f, 180.0f);
	REQUIRE(fortress != nullptr);
	fortress->setOrientation(0.0f);

	BaseUpgrade *mod = findBaseUpgrade(*fortress);
	REQUIRE(mod != nullptr);
	CHECK(mod->baseUpgradeData()->m_buildingTemplateName == "TestSpawnedTower");
	CHECK(mod->baseUpgradeData()->m_placementPrefix == "TOWERBONE");
	CHECK(mod->baseUpgradeData()->m_placementIndex == 2);
	CHECK(mod->isAlreadyUpgraded() == false);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_TestTower");
	REQUIRE(up != nullptr);
	fortress->giveUpgrade(up);

	CHECK(mod->isAlreadyUpgraded() == true);
	CHECK(world.logic->report().errors.empty());
	Object *tower = findObjectByTemplate(*world.logic, "TestSpawnedTower");
	REQUIRE(tower != nullptr);
	CHECK(tower->getProducerID() == fortress->getID());
	CHECK(tower->getControllingPlayer() == fortress->getControllingPlayer());
	CHECK(tower->getPosition()->x == 170.0f);
	CHECK(tower->getPosition()->y == 170.0f);
	CHECK(tower->getPosition()->z == 4.0f);
	CHECK(tower->getOrientation() == (float)SimMath::atan2d(1.0f, 0.0f));

	// Out-of-range placement index reports an error and falls back to owner transform.
	provider.boneCount = 1;
	Object *fortressMiss = world.unit("TestFortressHost", 'A', 220.0f, 240.0f);
	REQUIRE(fortressMiss != nullptr);
	fortressMiss->setOrientation(0.5f);
	fortressMiss->giveUpgrade(up);
	REQUIRE(world.logic->report().errors.size() == 1u);
	CHECK(world.logic->report().errors[0].find("was not found") != std::string::npos);
}

TEST_CASE("BaseUpgrade: reports error and falls back to owner transform without bone provider, and reports missing template")
{
	BaseUpgradeWorld world;
	Object *fortress = world.unit("TestFortressHost", 'A', 150.0f, 180.0f);
	REQUIRE(fortress != nullptr);
	fortress->setOrientation(1.25f);

	const UpgradeTemplate *up = TheUpgradeCenter->findUpgrade("Upgrade_TestTower");
	REQUIRE(up != nullptr);
	fortress->giveUpgrade(up);

	REQUIRE(world.logic->report().errors.size() == 1u);
	CHECK(world.logic->report().errors[0].find("no bone provider") != std::string::npos);

	Object *tower = findObjectByTemplate(*world.logic, "TestSpawnedTower");
	REQUIRE(tower != nullptr);
	CHECK(tower->getPosition()->x == 150.0f);
	CHECK(tower->getPosition()->y == 180.0f);
	CHECK(tower->getOrientation() == 1.25f);

	Object *badHost = world.unit("TestFortressMissingTemplate", 'A', 200.0f, 200.0f);
	REQUIRE(badHost != nullptr);
	badHost->giveUpgrade(up);
	REQUIRE(world.logic->report().errors.size() == 2u);
	CHECK(world.logic->report().errors[1].find("NonExistentBuildingTemplate") != std::string::npos);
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
