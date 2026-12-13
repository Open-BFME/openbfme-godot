// OpenBFME. GPL-3.0.
// CivilianSpawnUpdate + CivilianSpawnCollide tests (both editions; RW 0x882D5B / 0x8C1823, BFME2 0x47FAFE / 0x4BD6E0).
#include "doctest.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/SnapshotXfer.h"
#include "CombatTestUtil.h"
#include "Common/XferLoad.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIWorld.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/CivilianSpawnCollide.h"
#include "GameLogic/Module/CivilianSpawnUpdate.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char kCivilianIni[] =
	"Object TestCivilianHouse\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 25\n"
	"  GeometryMinorRadius = 25\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = CivilianSpawnUpdate ModuleTag_CivilianSpawn\n"
	"    SpawnDelayTime = 100\n"
	"    MaximumDistance = 400.0\n"
	"    RunToFilter = NONE +STRUCTURE ALLIES\n"
	"    Civilian = TestFleeingCivilian\n"
	"  End\n"
	"End\n"
	"Object TestFleeingCivilian\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryMinorRadius = 5\n"
	"  GeometryHeight = 15\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 50\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"    AutoAcquireEnemiesWhenIdle = No\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 40\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_PANIC\n"
	"    Speed = 70\n"
	"  End\n"
	"End\n"
	"Object TestVictimInfantry\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object TestCivilianDestination\n"
	"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 25\n"
	"  GeometryMinorRadius = 25\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = CivilianSpawnCollide ModuleTag_CivilianCollide\n"
	"    DeleteObjectFilter = NONE +INFANTRY ALLIES\n"
	"  End\n"
	"End\n";
} // namespace

TEST_CASE("LOCAL-36: CivilianSpawnUpdate spawns panicking civilian and CivilianSpawnCollide deletes matching (RW 0x882D5B / 0x8C1823)")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld world;
		world.logic->setEdition(edition);
		CAPTURE(gameEditionName(edition));
		const std::string err = world.w.load(kCivilianIni);
		REQUIRE_MESSAGE(err.empty(), err);

		Object *house = world.unit("TestCivilianHouse", 'A', 100.0f, 100.0f);
		Object *dest = world.unit("TestCivilianDestination", 'A', 200.0f, 100.0f);
		REQUIRE(house != nullptr);
		REQUIRE(dest != nullptr);

		auto *csu = dynamic_cast<CivilianSpawnUpdate *>(house->findModule("CivilianSpawnUpdate"));
		REQUIRE(csu != nullptr);
		CHECK(csu->spawnFrame() == 1);

		auto &pf = world.logic->aiWorld()->pathfinder();
		world.logic->aiWorld()->addObjectToPathfindMap(*dest);
		REQUIRE(pf.cellAt(21, 10)->getType() == PathfindCell::CELL_OBSTACLE);
		REQUIRE(pf.cellAt(21, 10)->getObstacleID() == dest->getID());
		const auto previous = pf.ignoreObstacleID();
		pf.setIgnoreObstacleID(house->getID());
		UpdateSleepTime sleep = csu->update();
		CHECK(pf.ignoreObstacleID() == house->getID());
		pf.setIgnoreObstacleID(previous);
		CHECK(sleep == (UpdateSleepTime)1);

		Object *spawned = nullptr;
		for (Object *o = world.logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == "TestFleeingCivilian")
			{
				spawned = o;
				break;
			}
		}
		REQUIRE(spawned != nullptr);
		CHECK_FALSE(spawned->isDestroyed());
		static const int kPanicking = CombatNames::modelCondition("PANICKING");
		CHECK(spawned->testModelCondition(kPanicking));
		REQUIRE(spawned->getAIUpdateInterface() != nullptr);

		XferSave save1;
		csu->xfer(save1);
		XferLoad load1(save1.data());
		csu->xfer(load1);

		auto *csc = dynamic_cast<CivilianSpawnCollide *>(dest->findModule("CivilianSpawnCollide"));
		REQUIRE(csc != nullptr);
		CHECK(csc->getCollide() != nullptr);
		CHECK(!csc->wouldLikeToCollideWith(*dest));

		csc->onCollide(spawned, nullptr, nullptr);
		CHECK(spawned->isDestroyed());

		Object *enemy = world.unit("TestVictimInfantry", 'B', 200.0f, 100.0f);
		REQUIRE(enemy != nullptr);
		csc->onCollide(enemy, nullptr, nullptr);
		CHECK(!enemy->isDestroyed());

		XferSave save2;
		csc->xfer(save2);
		XferLoad load2(save2.data());
		csc->xfer(load2);
	}
}

TEST_CASE("CivilianSpawn xfer legacy v1: loads real UnportedBehaviorModule / UnportedUpdateModule payloads")
{
	combattest::CombatWorld world;
	const std::string err = world.w.load(kCivilianIni, INI_LOAD_OVERWRITE, "civ_v1.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	Object *house = world.unit("TestCivilianHouse", 'A', 100.0f, 100.0f);
	Object *dest = world.unit("TestCivilianDestination", 'A', 200.0f, 100.0f);
	REQUIRE(house != nullptr);
	REQUIRE(dest != nullptr);
	auto *csu = dynamic_cast<CivilianSpawnUpdate *>(house->findModule("CivilianSpawnUpdate"));
	auto *csc = dynamic_cast<CivilianSpawnCollide *>(dest->findModule("CivilianSpawnCollide"));
	REQUIRE(csu != nullptr);
	REQUIRE(csc != nullptr);

	UnportedUpdateModule legU(dest, nullptr, MODULEINTERFACE_UPDATE);
	legU.update();
	XferSave v1u;
	legU.xfer(v1u);
	XferLoad loadU(v1u.data());
	csu->xfer(loadU);
	CHECK(loadU.atEnd());
	CHECK(csu->friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);

	UnportedBehaviorModule legB(dest, nullptr, MODULEINTERFACE_COLLIDE);
	XferSave v1b;
	legB.xfer(v1b);
	XferLoad loadB(v1b.data());
	csc->xfer(loadB);
	CHECK(loadB.atEnd());
}

TEST_CASE("CivilianSpawnUpdate diagnoses invalid civilian templates without leaving a live unit")
{
	for (const std::string name : { "UnknownCivilian", "TestVictimInfantry" })
	{
		std::string ini = kCivilianIni;
		ini.replace(ini.find("TestFleeingCivilian"), std::string("TestFleeingCivilian").size(), name);
		combattest::CombatWorld world(ini.c_str());
		Object *house = world.unit("TestCivilianHouse", 'A', 100, 100);
		REQUIRE(house);
		REQUIRE(world.unit("TestCivilianDestination", 'A', 200, 100));
		auto *mod = dynamic_cast<CivilianSpawnUpdate *>(house->findModule("CivilianSpawnUpdate"));
		REQUIRE(mod);
		const std::string error = (name == "UnknownCivilian" ? "CivilianSpawnUpdate: missing Civilian template " :
			"CivilianSpawnUpdate: no AI on ") + name;
		CHECK_THROWS_WITH(mod->update(), error.c_str());
		for (Object *o = world.logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == name)
			{
				CHECK(o->isDestroyed());
			}
		}
	}
}

TEST_CASE("CivilianSpawnUpdate restores the saved interval on a fresh module and hashes it")
{
	combattest::CombatWorld world(kCivilianIni);
	Object *house = world.unit("TestCivilianHouse", 'A', 100, 100);
	REQUIRE(house);
	CivilianSpawnUpdateModuleData shortDelay, longDelay;
	shortDelay.m_spawnDelay = 10;
	longDelay.m_spawnDelay = 100;
	CivilianSpawnUpdate source(house, &shortDelay), restored(house, &longDelay);
	REQUIRE(source.spawnFrame() != restored.spawnFrame());
	StateHasher before, other, after;
	source.crc(before);
	restored.crc(other);
	CHECK(before.value() != other.value());
	XferSave saved;
	source.xfer(saved);
	XferLoad load(saved.data());
	restored.xfer(load);
	REQUIRE(load.atEnd());
	REQUIRE(saved.data().front() == 3);
	CHECK(restored.spawnFrame() == source.spawnFrame());
	restored.crc(after);
	CHECK(after.value() == before.value());

	// v2 ended after the update block, before the v3 interval word.
	std::vector<std::uint8_t> v2 = saved.data();
	REQUIRE(v2.size() > sizeof(std::uint32_t)); // tolerance: version and update block precede the interval
	v2.resize(v2.size() - sizeof(std::uint32_t));
	v2.front() = 2;
	CivilianSpawnUpdate older(house, &longDelay);
	const unsigned int initial = older.spawnFrame();
	XferLoad legacy(v2);
	older.xfer(legacy);
	CHECK(legacy.atEnd());
	CHECK(older.spawnFrame() == initial);
}
