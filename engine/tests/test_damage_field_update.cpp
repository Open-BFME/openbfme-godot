// OpenBFME. GPL-3.0.
// DamageFieldUpdate tests (both editions; RW 0x8949A2 / BFME2 0x491316).
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/DamageFieldUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char kDamageFieldIni[] =
	"Upgrade UpgradeTestDamageField\n"
	"  Type = OBJECT\n"
	"End\n"
	"Weapon TestDamageFieldWeapon\n"
	"  AttackRange = 100.0\n"
	"  DamageNugget\n"
	"    Damage = 25\n"
	"    DamageType = MAGIC\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"Object TestDamageFieldStructure\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = DamageFieldUpdate ModuleTag_DamageField\n"
	"    Radius = 150.0\n"
	"    RequiredUpgrade = UpgradeTestDamageField\n"
	"    ObjectFilter = NONE +INFANTRY -STRUCTURE ENEMIES\n"
	"    FireWeaponNugget\n"
	"      WeaponName = TestDamageFieldWeapon\n"
	"      FireDelay = 0\n"
	"      OneShot = No\n"
	"    End\n"
	"  End\n"
	"End\n"
	"Object TestVictimInfantry\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n";
// ObjectFilter ALL with no upgrade gate and a fractional Radius: the relationship filter alone keeps allies out, and Radius 60.9 is read as 60
const char kDamageFieldAllIni[] =
	"Weapon TestDamageFieldAllWeapon\n"
	"  AttackRange = 100.0\n"
	"  DamageNugget\n"
	"    Damage = 25\n"
	"    DamageType = MAGIC\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"Object TestDamageFieldAllStructure\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = DamageFieldUpdate ModuleTag_DamageField\n"
	"    Radius = 60.9\n"
	"    ObjectFilter = ALL\n"
	"    FireWeaponNugget\n"
	"      WeaponName = TestDamageFieldAllWeapon\n"
	"      FireDelay = 0\n"
	"      OneShot = No\n"
	"    End\n"
	"  End\n"
	"End\n"
	"Object TestAllVictimInfantry\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n";
} // namespace

// BFME2 DamageFieldUpdateRva004911AE.cpp:208 .. 209: the range query takes (Real)m_radius (an int, parsed by INI::parseInt RW 0x42EC5E) and the
// relationship filter ALLOW_ENEMIES before the ObjectFilter
TEST_CASE("LOCAL-36: DamageFieldUpdate with ObjectFilter ALL hits only enemies; Radius is an integer (RW 0x42EC5E)")
{
	combattest::CombatWorld world;
	const std::string err = world.w.load(kDamageFieldAllIni, INI_LOAD_OVERWRITE, "damage_field_all.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	Object *fortress = world.unit("TestDamageFieldAllStructure", 'A', 200.0f, 200.0f);
	REQUIRE(fortress != nullptr);
	auto *df = dynamic_cast<DamageFieldUpdate *>(fortress->findModule("DamageFieldUpdate"));
	REQUIRE(df != nullptr);
	const DamageFieldUpdateModuleData *md = df->moduleData();
	REQUIRE(md != nullptr);
	CHECK(md->m_radius == 60);
	Object *ally = world.unit("TestAllVictimInfantry", 'A', 240.0f, 200.0f);
	Object *enemyNear = world.unit("TestAllVictimInfantry", 'B', 200.0f, 250.0f);
	Object *enemyEdge = world.unit("TestAllVictimInfantry", 'B', 200.0f, 140.5f); // 59.5 away: inside 60
	Object *enemyOut = world.unit("TestAllVictimInfantry", 'B', 260.5f, 200.0f);  // 60.5 away: inside 60.9, outside 60
	REQUIRE(ally != nullptr);
	REQUIRE(enemyNear != nullptr);
	REQUIRE(enemyEdge != nullptr);
	REQUIRE(enemyOut != nullptr);
	world.frames(1);
	CHECK(ally->getBodyModule()->getHealth() == 100.0f);
	CHECK(enemyNear->getBodyModule()->getHealth() == 75.0f);
	CHECK(enemyEdge->getBodyModule()->getHealth() == 75.0f);
	CHECK(enemyOut->getBodyModule()->getHealth() == 100.0f);
	CHECK(df->victims().size() == 2u);
}

TEST_CASE("LOCAL-36: DamageFieldUpdate requires upgrade, hits entering enemies, clears exited (RW 0x8949A2)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld world;
		world.logic->setEdition(edition);
		CAPTURE(gameEditionName(edition));

		const std::string err = world.w.load(kDamageFieldIni);
		REQUIRE_MESSAGE(err.empty(), err);

		Object *fortress = world.unit("TestDamageFieldStructure", 'A', 200.0f, 200.0f);
		REQUIRE(fortress != nullptr);
		auto *df = dynamic_cast<DamageFieldUpdate *>(fortress->findModule("DamageFieldUpdate"));
		REQUIRE(df != nullptr);

		Object *enemy = world.unit("TestVictimInfantry", 'B', 250.0f, 200.0f);
		REQUIRE(enemy != nullptr);
		auto *enemyBody = dynamic_cast<ActiveBody *>(enemy->getBodyModule());
		REQUIRE(enemyBody != nullptr);
		CHECK(enemyBody->getHealth() == 100.0f);

		UpdateSleepTime sleep = df->update();
		CHECK(sleep == UPDATE_SLEEP_NONE);
		CHECK(enemyBody->getHealth() == 100.0f);
		CHECK(df->victims().empty());

		const UpgradeTemplate *upg = TheUpgradeCenter->findUpgrade("UpgradeTestDamageField");
		REQUIRE(upg != nullptr);
		fortress->giveUpgradeSelf(upg);
		CHECK(fortress->hasUpgrade(upg));

		world.frames(1);
		CHECK(enemyBody->getHealth() == 75.0f);
		CHECK(df->victims().size() == 1);
		CHECK(df->victims()[0] == enemy->getID());

		world.frames(1);
		CHECK(enemyBody->getHealth() == 75.0f);

		Coord3D farPos{ 450.0f, 200.0f, 0.0f };
		enemy->setPosition(&farPos);
		world.frames(1);
		CHECK(df->victims().empty());

		Coord3D nearPos{ 250.0f, 200.0f, 0.0f };
		enemy->setPosition(&nearPos);
		world.frames(1);
		CHECK(enemyBody->getHealth() == 50.0f);
		CHECK(df->victims().size() == 1);

		Object *ally = world.unit("TestVictimInfantry", 'A', 240.0f, 200.0f);
		REQUIRE(ally != nullptr);
		auto *allyBody = dynamic_cast<ActiveBody *>(ally->getBodyModule());
		REQUIRE(allyBody != nullptr);
		world.frames(1);
		CHECK(allyBody->getHealth() == 100.0f);

		StateHasher h1;
		df->crc(h1);
		XferSave save;
		df->xfer(save);
		XferLoad load(save.data());
		df->xfer(load);
		StateHasher h2;
		df->crc(h2);
		CHECK(h1.value() == h2.value());

	}
}

TEST_CASE("LOCAL-36 DamageFieldUpdate xfer: v2 round-trip, v1 UnportedUpdateModule compatibility, and v3 rejection")
{
	combattest::CombatWorld world;
	const std::string err = world.w.load(kDamageFieldIni, INI_LOAD_OVERWRITE, "damage_field.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *fortress = world.unit("TestDamageFieldStructure", 'A', 200.0f, 200.0f);
	Object *enemy = world.unit("TestVictimInfantry", 'B', 250.0f, 200.0f);
	REQUIRE(fortress != nullptr);
	REQUIRE(enemy != nullptr);
	auto *df = dynamic_cast<DamageFieldUpdate *>(fortress->findModule("DamageFieldUpdate"));
	REQUIRE(df != nullptr);

	const UpgradeTemplate *upg = TheUpgradeCenter->findUpgrade("UpgradeTestDamageField");
	REQUIRE(upg != nullptr);
	fortress->giveUpgradeSelf(upg);
	world.frames(1);
	REQUIRE(df->victims().size() == 1u);
	REQUIRE(df->shots() == 1u);

	// v2 round-trip and v3 rejection
	XferSave v2Save;
	df->xfer(v2Save);
	REQUIRE(!v2Save.data().empty());
	CHECK(v2Save.data().front() == 2);
	{
		XferLoad v2Load(v2Save.data());
		df->xfer(v2Load);
		CHECK(v2Load.atEnd());
	}
	{
		std::vector<std::uint8_t> badVer = v2Save.data();
		badVer.front() = 3;
		XferLoad badLoad(badVer);
		CHECK_THROWS_AS(df->xfer(badLoad), XferException);
	}

	// Real v1 legacy payload produced by UnportedUpdateModule (version 1 + UpdateModule + m_calls)
	UnportedUpdateModule legacy(fortress, df->moduleData(), 1);
	legacy.update();
	XferSave v1Save;
	legacy.xfer(v1Save);
	REQUIRE(!v1Save.data().empty());
	CHECK(v1Save.data().front() == 1);

	XferLoad v1Load(v1Save.data());
	df->xfer(v1Load);
	CHECK(v1Load.atEnd());
	CHECK(df->victims().empty());
	CHECK(df->shots() == 0u);
	CHECK(df->unfiredUpdates() == 0u);
	CHECK(df->singleWeapon() == nullptr);
}
