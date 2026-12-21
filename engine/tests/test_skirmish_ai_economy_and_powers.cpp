// OpenBFME unit tests. GPL-3.0.
// Synthetic tests (no retail files required) for:
// 1. AIBaseBuilder::saveMoney signed max(heroCost, min(difficulty, 2) * 5000) (RW 0x8F0502 / 0x8F056C cmp+jg).
// 2. ActionManager::canDoSpecialPowerAtLocation per-type tests for building powers (0x52, 0x61, 0x67, 0x6A:
//    RW 0x82E2DE / BFME2 0x81D94A), Rebuild (0x57: RW 0x82E93C / BFME2 0x81DCCE), Balrog Wings (0x41:
//    RW 0x82E252 / BFME2 0x81D8BE), and Call of the Deep (0x49: RW 0x82E21A / BFME2 0x81D886).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "ProdTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/SpecialPower.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SkirmishAI/AIBaseBuilder.h"
#include "GameLogic/SkirmishAI/AIStatCollector.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"
#include "GameLogic/System/ShroudManager.h"

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
class CustomActionTerrain : public pathtest::SyntheticTerrain
{
public:
	std::set<std::pair<int, int>> plane3;
	std::set<std::pair<int, int>> impassable;

	CustomActionTerrain(int w, int h) : pathtest::SyntheticTerrain(w, h) {}
	bool thirdPlane(float x, float y) const override { return plane3.count({ (int)(x / 10.0f), (int)(y / 10.0f) }) != 0; }
	bool impassableToPlayers(float x, float y) const override { return impassable.count({ (int)(x / 10.0f), (int)(y / 10.0f) }) != 0; }
};

class SingleWalkwaySource : public PathfindWallMeshSource
{
public:
	std::string templateName;
	PathfindWallGeometry geom;
	bool wallGeometry(const Object &obj, PathfindWallGeometry &out) override
	{
		if (obj.getTemplate() && obj.getTemplate()->getName() == templateName)
		{
			out = geom;
			return true;
		}
		return false;
	}
};

PathfindWallSurface makeWalkwayQuad(float x0, float y0, float x1, float y1, float z)
{
	PathfindWallSurface s;
	PathfindWallTriangle a, b;
	a.v[0] = { x0, y0, z };
	a.v[1] = { x1, y0, z };
	a.v[2] = { x1, y1, z };
	b.v[0] = { x0, y0, z };
	b.v[1] = { x1, y1, z };
	b.v[2] = { x0, y1, z };
	s.triangles = { a, b };
	s.loX = x0;
	s.loY = y0;
	s.hiX = x1;
	s.hiY = y1;
	s.height = z;
	return s;
}

const char kActionPowerIni[] =
	"SpecialPower TestLoneTower\n"
	"  Enum = SPECIAL_SPELL_BOOK_SPAWN_LONE_TOWER\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 30\n"
	"End\n"
	"SpecialPower TestUndermine\n"
	"  Enum = SPECIAL_SPELL_BOOK_UNDERMINE\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 30\n"
	"End\n"
	"SpecialPower TestCitadel\n"
	"  Enum = SPECIAL_SPELL_BOOK_CITADEL\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 30\n"
	"End\n"
	"SpecialPower TestBarricade\n"
	"  Enum = SPECIAL_SPELL_BOOK_BARRICADE\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 30\n"
	"End\n"
	"SpecialPower TestRebuild\n"
	"  Enum = SPECIAL_SPELL_BOOK_REBUILD\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 60\n"
	"End\n"
	"SpecialPower TestBalrogWings\n"
	"  Enum = SPECIAL_BALROG_WINGS\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 20\n"
	"End\n"
	"SpecialPower TestCallOfTheDeep\n"
	"  Enum = SPECIAL_CALL_OF_THE_DEEP\n"
	"  ReloadTime = 1000\n"
	"  RadiusCursorRadius = 25\n"
	"End\n"
	"Object ActionCaster\n"
	"  KindOf = INFANTRY SELECTABLE HERO\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 25\n"
	"  GeometryMinorRadius = 25\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Behavior = SpecialPowerModule Tag_Tower\n    SpecialPowerTemplate = TestLoneTower\n  End\n"
	"  Behavior = SpecialPowerModule Tag_Undermine\n    SpecialPowerTemplate = TestUndermine\n  End\n"
	"  Behavior = SpecialPowerModule Tag_Citadel\n    SpecialPowerTemplate = TestCitadel\n  End\n"
	"  Behavior = SpecialPowerModule Tag_Barricade\n    SpecialPowerTemplate = TestBarricade\n  End\n"
	"  Behavior = SpecialPowerModule Tag_Rebuild\n    SpecialPowerTemplate = TestRebuild\n  End\n"
	"  Behavior = SpecialPowerModule Tag_Wings\n    SpecialPowerTemplate = TestBalrogWings\n  End\n"
	"  Behavior = SpecialPowerModule Tag_CallOfTheDeep\n    SpecialPowerTemplate = TestCallOfTheDeep\n  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"End\n"
	"Object TestStructure\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"End\n"
	"Object TestCastle\n"
	"  KindOf = STRUCTURE IMMOBILE BASE_SITE SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = CastleBehavior ModuleTag_Castle\n"
	"    MaxCastleRadius = 120.0\n"
	"  End\n"
	"End\n"
	"Object ActionWalkway\n"
	"  KindOf = STRUCTURE IMMOBILE WALK_ON_TOP_OF_WALL\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryMinorRadius = 5\n"
	"  GeometryHeight = 20\n"
	"End\n";

struct ActionTestWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;
	CustomActionTerrain customTerrain;
	std::unique_ptr<ShroudManager> shroud;
	SingleWalkwaySource walkwaySource;

	ActionTestWorld()
		: combattest::CombatWorld("", 60)
		, customTerrain(60, 60)
	{
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		SpecialPowerModules::registerAll(w.modules);
		CastleModules::registerAll(w.modules);
		const std::string err = w.load(kActionPowerIni, INI_LOAD_OVERWRITE, "action_powers.ini");
		REQUIRE_MESSAGE(err.empty(), err);

		ai.reset();
		ai = std::make_unique<AIWorld>(*logic, config, w.fx.env.macros);
		walkwaySource.templateName = "ActionWalkway";
		walkwaySource.geom.raised.push_back(makeWalkwayQuad(400.0f, 400.0f, 500.0f, 500.0f, 15.0f));
		ai->setWallMeshes(&walkwaySource);
		ai->attach();
		ai->newMap(customTerrain);
		logic->partition().setRegion(0.0f, 0.0f, 600.0f, 600.0f);

		shroud = std::make_unique<ShroudManager>(*logic);
		shroud->init(10.0f, 0u);
		shroud->setExtent(0.0f, 0.0f, 600.0f, 600.0f, 10.0f);
		shroud->attach();
		logic->setShroud(shroud.get());
		shroud->revealMapForPlayerPermanently(playerOf('A')->getPlayerIndex());
	}
	~ActionTestWorld()
	{
		logic->setShroud(nullptr);
		shroud->detach();
		shroud.reset();
		TheSpecialPowerStore = savedPowers;
	}
	const SpecialPowerTemplate *power(const char *name) const
	{
		const SpecialPowerTemplate *t = powers.findSpecialPowerTemplate(name);
		REQUIRE(t != nullptr);
		return t;
	}
};
} // namespace

TEST_CASE("AIBaseBuilder::saveMoney uses signed max(heroCost, min(difficulty, 2) * 5000) (RW 0x8F0502 / 0x8F056C cmp+jg)")
{
	prodtest::ProdWorld w;
	w.load(
		"Object EconFarm\n"
		"  KindOf = STRUCTURE ECONOMY_STRUCTURE IMMOBILE\n"
		"  Geometry = BOX\n"
		"  GeometryMajorRadius = 10\n"
		"  GeometryMinorRadius = 10\n"
		"  GeometryHeight = 10\n"
		"End\n");

	SkirmishAIStore store{ w.w.keys };
	{
		INIEnvironment aiEnv;
		store.registerBlocks(aiEnv.blocks);
		INI aiIni(aiEnv);
		const std::string aiText = "SkirmishAIData\nEnd\n";
		std::vector<std::uint8_t> aiBytes(aiText.begin(), aiText.end());
		aiIni.loadMemory("skirmishaidata.ini", aiBytes, INI_LOAD_OVERWRITE);
	}
	w.logic->skirmishAI().setStore(&store);
	Player *bob = w.players.findPlayerWithName("Bob");
	REQUIRE(bob != nullptr);
	bob->setPlayerType(PLAYER_COMPUTER, true);
	bob->setSkirmishDifficulty(0); // Easy
	REQUIRE(w.logic->skirmishAI().newGame(true) == 1);

	AISkirmishPlayer *ai = w.logic->skirmishAI().findAI(bob->getPlayerIndex());
	REQUIRE(ai != nullptr);
	AIStatCollector *rec = w.logic->skirmishAI().record(bob->getPlayerIndex());
	REQUIRE(rec != nullptr);

	ArmyDefinition army;
	army.percentToSave[0] = 0.6f; // phase 0: Easy (d=0) -> 0.6/3 = 0.2, Medium (d=1) -> 0.6/2 = 0.3, Hard (d=2) -> 0.6/1 = 0.6
	ai->army = &army;
	ai->build.phase = 0;

	// Need > 2 economy structures for saveMoney to move funds into reserve: verify economy == 2 does not save.
	for (int i = 0; i < 2; ++i)
	{
		Object *farm = w.make("EconFarm", w.teamOf("Bob"));
		REQUIRE(farm != nullptr);
	}
	REQUIRE(rec->economy().size() == 2u);

	auto resetMoneyAndRun = [&](int difficulty, int heroCost, std::uint32_t startMoney, std::uint32_t startReserve) {
		bob->setSkirmishDifficulty(difficulty);
		ai->build.units.heroCost = heroCost;
		ai->retryTimer = w.logic->getFrame();
		rec->setReserve(startReserve);
		bob->getMoney()->withdraw(bob->getMoney()->countMoney(), false);
		bob->getMoney()->deposit(startMoney, false);
		AIBaseBuilder::saveMoney(*w.logic, *ai, *bob);
	};

	resetMoneyAndRun(1, -1, 1000u, 0u);
	CHECK(rec->reserveTarget() == 5000u);
	CHECK(rec->reserve() == 0u);
	CHECK(bob->getMoney()->countMoney() == 1000u);

	Object *farm3 = w.make("EconFarm", w.teamOf("Bob"));
	REQUIRE(farm3 != nullptr);
	REQUIRE(rec->economy().size() == 3u);

	// 1) Easy (d=0), no hero queued (heroCost == -1): signed max(-1, 0) == 0 -> must NOT hoard money (was 0xFFFFFFFFu before fix).
	resetMoneyAndRun(0, -1, 1000u, 0u);
	CHECK(rec->reserveTarget() == 0u);
	CHECK(rec->reserve() == 0u);
	CHECK(bob->getMoney()->countMoney() == 1000u);

	// 2) Easy (d=0), hero queued (heroCost == 1100): signed max(1100, 0) == 1100 -> saves 1000 * (0.6 / 3) = 200.
	resetMoneyAndRun(0, 1100, 1000u, 0u);
	CHECK(rec->reserveTarget() == 1100u);
	CHECK(rec->reserve() == 200u);
	CHECK(bob->getMoney()->countMoney() == 800u);

	// 3) Medium (d=1), no hero queued (heroCost == -1): signed max(-1, 5000) == 5000; saves below 5000, stops once reserve reaches 5000.
	resetMoneyAndRun(1, -1, 1000u, 0u);
	CHECK(rec->reserveTarget() == 5000u);
	CHECK(rec->reserve() == 300u);
	CHECK(bob->getMoney()->countMoney() == 700u);

	resetMoneyAndRun(1, -1, 1000u, 5000u);
	CHECK(rec->reserveTarget() == 5000u);
	CHECK(rec->reserve() == 5000u);
	CHECK(bob->getMoney()->countMoney() == 1000u);

	// 4) Medium (d=1), hero more expensive than 5000 (heroCost == 6000): target becomes 6000 and continues saving at reserve 5000.
	resetMoneyAndRun(1, 6000, 1000u, 5000u);
	CHECK(rec->reserveTarget() == 6000u);
	CHECK(rec->reserve() == 5300u);
	CHECK(bob->getMoney()->countMoney() == 700u);

	// 5) Hard (d=2) and Brutal (d=3 clamped to 2), no hero queued: signed max(-1, 10000) == 10000; stops at 10000.
	resetMoneyAndRun(2, -1, 1000u, 10000u);
	CHECK(rec->reserveTarget() == 10000u);
	CHECK(rec->reserve() == 10000u);
	CHECK(bob->getMoney()->countMoney() == 1000u);

	resetMoneyAndRun(3, -1, 1000u, 0u);
	CHECK(rec->reserveTarget() == 10000u);
	CHECK(rec->reserve() == 600u);
	CHECK(bob->getMoney()->countMoney() == 400u);

	// 6) Non-skirmish difficulty (-1) with no hero queued (-1): signed max(-1, -5000) == -1 (0xFFFFFFFFu), matching RW 0x8F057B cmp eax, -1.
	resetMoneyAndRun(-1, -1, 1000u, 10000u);
	CHECK(rec->reserveTarget() == 0xFFFFFFFFu);
	CHECK(rec->reserve() == 10150u); // 1000 * (0.6 / (3 - (-1))) = 150
	CHECK(bob->getMoney()->countMoney() == 850u);
}

TEST_CASE("ActionManager building powers (0x52, 0x61, 0x67, 0x6A): checks structures, castles, 0.2*r grid, and shroud (RW 0x82E2DE / BFME2 0x81D94A)")
{
	ActionTestWorld w;
	Object *caster = w.unit("ActionCaster", 'A', 100.0f, 100.0f);
	Object *blocker = w.unit("TestStructure", 'B', 200.0f, 200.0f);
	Object *castle = w.unit("TestCastle", 'B', 400.0f, 200.0f);
	REQUIRE(caster != nullptr);
	REQUIRE(blocker != nullptr);
	REQUIRE(castle != nullptr);
	w.frames(1);

	const Coord3D clearSpot{ 150.0f, 350.0f, 0.0f };
	const Coord3D onBlocker{ 230.0f, 200.0f, 0.0f };       // overlaps 20x20 box + r=30 cylinder
	const Coord3D inCastleRadius{ 520.0f, 200.0f, 0.0f };  // dist 120 < MaxCastleRadius(120) + r(30) = 150
	const Coord3D outCastleRadius{ 555.0f, 200.0f, 0.0f }; // dist 155 > 150 (inside [30, 570] extent)

	for (const char *name : { "TestLoneTower", "TestUndermine", "TestCitadel", "TestBarricade" })
	{
		INFO(name);
		const SpecialPowerTemplate *p = w.power(name);
		bool unported = true;
		CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, p, 0, &unported));
		CHECK_FALSE(unported);
		CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, onBlocker, p, 0, &unported));
		CHECK_FALSE(unported);
		CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, inCastleRadius, p, 0, &unported));
		CHECK_FALSE(unported);
		CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, outCastleRadius, p, 0, &unported));
		CHECK_FALSE(unported);
	}

	const SpecialPowerTemplate *tower = w.power("TestLoneTower");
	// Cliff cell inside the [-r, +r] grid around clearSpot refuses placement.
	w.customTerrain.cliff.insert({ 15, 35 });
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, tower, 0));
	w.customTerrain.cliff.clear();
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, tower, 0));

	// Third plane cell inside the grid refuses placement.
	w.customTerrain.plane3.insert({ 15, 35 });
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, tower, 0));
	w.customTerrain.plane3.clear();
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, tower, 0));

	// Shrouded spot refuses placement (requires CELLSHROUD_CLEAR).
	w.shroud->undoRevealMapForPlayerPermanently(w.playerOf('A')->getPlayerIndex());
	w.shroud->shroudMapForPlayer(w.playerOf('A')->getPlayerIndex());
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearSpot, tower, 0));
}

TEST_CASE("ActionManager Rebuild (0x57): requires alive completed allied damaged STRUCTURE within trunc(RadiusCursorRadius) (RW 0x82E93C / BFME2 0x81DCCE)")
{
	ActionTestWorld w;
	Object *caster = w.unit("ActionCaster", 'A', 100.0f, 100.0f);
	const SpecialPowerTemplate *rebuild = w.power("TestRebuild"); // RadiusCursorRadius = 60
	w.frames(1);

	const Coord3D spot{ 250.0f, 250.0f, 0.0f };
	bool unported = true;
	// Empty ground -> false (not unported).
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0, &unported));
	CHECK_FALSE(unported);

	auto dealDamage = [](Object *o, float amount) {
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		info.m_input.m_deathType = DEATH_NORMAL;
		info.m_input.m_amount = amount;
		o->attemptDamage(info);
	};

	// Enemy damaged structure -> false.
	Object *enemyStruct = w.unit("TestStructure", 'B', 250.0f, 250.0f);
	w.frames(1);
	dealDamage(enemyStruct, 100.0f);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));

	// Undamaged allied structure -> false.
	Object *allyStruct = w.unit("TestStructure", 'A', 280.0f, 250.0f); // dist 30 <= 60
	w.frames(1);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));

	// Allied damaged structure still under construction (0.0 <= pct < 99.0) -> false.
	dealDamage(allyStruct, 100.0f);
	allyStruct->setConstructionPercent(0.0f);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
	allyStruct->setConstructionPercent(50.0f);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
	allyStruct->setConstructionPercent(98.9f);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));

	// At 99.0% construction or completed (-1.0f) -> true (and Rebuild does not check shroud in retail, RW 0x82E93C..0x82EA56).
	allyStruct->setConstructionPercent(99.0f);
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
	allyStruct->setConstructionPercent(-1.0f);
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
	w.shroud->undoRevealMapForPlayerPermanently(w.playerOf('A')->getPlayerIndex());
	w.shroud->shroudMapForPlayer(w.playerOf('A')->getPlayerIndex());
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
	w.shroud->revealMapForPlayerPermanently(w.playerOf('A')->getPlayerIndex());

	// Out of range (dist 70 > 60) -> false.
	const Coord3D farSpot{ 350.0f, 250.0f, 0.0f };
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, farSpot, rebuild, 0));

	// Dead allied structure -> false.
	allyStruct->kill(DAMAGE_UNRESISTABLE, 0);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, spot, rebuild, 0));
}

TEST_CASE("ActionManager Balrog Wings (0x41) and Call of the Deep (0x49): checks structures, ground layer, cell type 5, and final tests (RW 0x82E252 / 0x82E21A)")
{
	ActionTestWorld w;
	Object *caster = w.unit("ActionCaster", 'A', 100.0f, 100.0f);
	Object *piece = w.unit("ActionWalkway", 'A', 55.0f, 55.0f);
	w.ai->addObjectToPathfindMap(*piece);
	Object *building = w.unit("TestStructure", 'B', 250.0f, 250.0f);
	REQUIRE(caster != nullptr);
	REQUIRE(building != nullptr);
	w.frames(1);

	const SpecialPowerTemplate *wings = w.power("TestBalrogWings");      // type 0x41
	const SpecialPowerTemplate *deep = w.power("TestCallOfTheDeep");     // type 0x49
	const Coord3D clearGround{ 180.0f, 300.0f, 0.0f };
	const Coord3D nearBuilding{ 265.0f, 250.0f, 0.0f };    // dist 15 < caster boundingCircleRadius (25)
	const Coord3D outsideBuilding{ 280.0f, 250.0f, 0.0f }; // dist 30 > caster boundingCircleRadius (25)
	const Coord3D onWalkway{ 450.0f, 450.0f, 15.0f };      // LAYER_TOP (!= LAYER_GROUND)

	REQUIRE(w.ai->pathfinder().getLayerAt(onWalkway.x, onWalkway.y, onWalkway.z) == LAYER_TOP);

	// 0x41 (Balrog Wings): clear ground -> true; near structure -> false; just outside radius -> true; raised walkway (!= LAYER_GROUND) -> false; cliff / impassable -> false.
	bool unported = true;
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, wings, 0, &unported));
	CHECK_FALSE(unported);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, nearBuilding, wings, 0, &unported));
	CHECK_FALSE(unported);
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, outsideBuilding, wings, 0, &unported));
	CHECK_FALSE(unported);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, onWalkway, wings, 0, &unported));
	CHECK_FALSE(unported);

	// 0x49 (Call of the Deep): clear ground -> true; cell type 5 (CELL_BRIDGE_IMPASSABLE / impassable type 5) -> false; cliff / thirdPlane in grid -> false.
	unported = true;
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0, &unported));
	CHECK_FALSE(unported);
	PathfindCell *c = w.ai->pathfinder().getCell(LAYER_GROUND, &clearGround);
	REQUIRE(c != nullptr);
	const PathfindCell::CellType savedType = c->getType();
	c->setType((PathfindCell::CellType)5);
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0, &unported));
	CHECK_FALSE(unported);
	c->setType(savedType);
	CHECK(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0));

	w.customTerrain.cliff.insert({ 18, 30 });
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, wings, 0));
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0));
	w.customTerrain.cliff.clear();

	w.customTerrain.impassable.insert({ 18, 30 });
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, wings, 0));
	w.customTerrain.impassable.clear();

	w.customTerrain.plane3.insert({ 18, 30 });
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0));
	w.customTerrain.plane3.clear();

	// Both 0x41 (FINAL_CLEAR) and 0x49 (FINAL_GRID_CLIFF) require CELLSHROUD_CLEAR.
	w.shroud->undoRevealMapForPlayerPermanently(w.playerOf('A')->getPlayerIndex());
	w.shroud->shroudMapForPlayer(w.playerOf('A')->getPlayerIndex());
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, wings, 0));
	CHECK_FALSE(ActionManager::canDoSpecialPowerAtLocation(*caster, clearGround, deep, 0));
}
