// OpenBFME unit tests. GPL-3.0.
// Synthetic tests (no retail files required) for Dragon Strike / map-edge OCL powers (S-931):
// 1. TerrainLogic::findFarthestEdgePoint (RW 0x0067DA48 / BFME2 0x0067D6DF).
// 2. Pathfinder::adjustToNearestValidCell (RW 0x006EF173 / BFME2 0x006EDDA9, IterateCircular1 RW 0x006EC56B).
// 3. OCLSpecialPower CreateLocation map-edge cases 0, 1, 2, 6 (RW 0x008C75D8 / BFME2 0x008C3365).
// 4. ObjectCreationList MoveUsesStrafeUpdate (RW 0x005F282F / BFME2 0x005F2FE0) and StrafeAreaUpdate
//    (RW 0x007A80B1 / 0x007A82AF / 0x007A8368; BFME2 0x007A4F21 / 0x007A4FDA) lifecycle, weapon sweep, fade death, xfer, and crc.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/MapChunks.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/GiantBirdAIUpdate.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Module/StrafeAreaUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectCreationList.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
std::unique_ptr<WorldHeightMap> makeFlatHeightMap(int playableCellsX, int playableCellsY, int borderCells, std::uint16_t heightVal)
{
	auto map = std::make_unique<WorldHeightMap>();
	map->m_borderSize = borderCells;
	map->m_width = playableCellsX + 2 * borderCells;
	map->m_height = playableCellsY + 2 * borderCells;
	map->m_dataSize = map->m_width * map->m_height;
	map->m_data.assign((size_t)map->m_dataSize, heightVal);
	map->m_boundaries.push_back(ICoord2D{ playableCellsX, playableCellsY });
	return map;
}

const char kDragonStrikeIni[] =
	"Weapon DragonFireWeapon\n"
	"  AttackRange = 300\n"
	"  DelayBetweenShots = 200\n"
	"  ClipSize = 1\n"
	"  AutoReloadWhenIdle = 200\n"
	"  WeaponSpeed = 999999\n"
	"  RadiusDamageAffects = ENEMIES\n"
	"  DamageNugget\n"
	"    Damage = 40\n"
	"    Radius = 120\n"
	"    DamageType = FLAME\n"
	"    DeathType = BURNED\n"
	"  End\n"
	"End\n"
	"Locomotor DragonNormalLoco\n"
	"  Surfaces = AIR\n"
	"  Appearance = GIANT_BIRD\n"
	"  Speed = 55\n"
	"  MinSpeed = 0%\n"
	"  SlowTurnRadius = 32.0\n"
	"  FastTurnRadius = 48.0\n"
	"  TurnTime = 500\n"
	"  Acceleration = 400\n"
	"  Braking = 1000\n"
	"  Lift = 100%\n"
	"  PreferredHeight = 90\n"
	"  PreferredHeightDamping = 1.0\n"
	"  AllowAirborneMotiveForce = Yes\n"
	"  ZAxisBehavior = SURFACE_RELATIVE_HEIGHT\n"
	"  CloseEnoughDist = 2\n"
	"  MinTurnSpeed = 30%\n"
	"End\n"
	"Locomotor DragonFastLoco\n"
	"  Surfaces = AIR\n"
	"  Appearance = GIANT_BIRD\n"
	"  Speed = 100\n"
	"  MinSpeed = 0%\n"
	"  SlowTurnRadius = 32.0\n"
	"  FastTurnRadius = 48.0\n"
	"  TurnTime = 500\n"
	"  Acceleration = 400\n"
	"  Braking = 1000\n"
	"  Lift = 100%\n"
	"  PreferredHeight = 90\n"
	"  PreferredHeightDamping = 1.0\n"
	"  AllowAirborneMotiveForce = Yes\n"
	"  ZAxisBehavior = SURFACE_RELATIVE_HEIGHT\n"
	"  CloseEnoughDist = 2\n"
	"  MinTurnSpeed = 30%\n"
	"End\n"
	"Object TestDragon\n"
	"  KindOf = GIANT_BIRD AIRCRAFT NO_COLLIDE\n"
	"  CrusherLevel = 3\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 15\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  Behavior = GiantBirdAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = StrafeAreaUpdate ModuleTag_Strafe\n"
	"    WeaponName = DragonFireWeapon\n"
	"    StrafeAreaRadius = 150\n"
	"    Sweepfrequency = 0.4\n"
	"    SweepAmplitude = 20\n"
	"    Slope = 50\n"
	"    InitialSweepPhase = 0.25\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = DragonNormalLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = DragonFastLoco\n"
	"    Condition = SET_SUPERSONIC\n"
	"    Speed = 100\n"
	"  End\n"
	"End\n"
	"Object TestMarker\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 10\n"
	"  GeometryHeight = 15\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 50\n"
	"  End\n"
	"End\n"
	"ObjectCreationList OCL_DragonStrike\n"
	"  CreateObject\n"
	"    ObjectNames = TestDragon\n"
	"    IssueMoveAfterCreation = Yes\n"
	"    MoveUsesStrafeUpdate = Yes\n"
	"    OrientInSecondaryDirection = Yes\n"
	"  End\n"
	"End\n"
	"ObjectCreationList OCL_EdgeMarker\n"
	"  CreateObject\n"
	"    ObjectNames = TestMarker\n"
	"    IssueMoveAfterCreation = Yes\n"
	"    MoveUsesStrafeUpdate = Yes\n"
	"  End\n"
	"End\n"
	"SpecialPower SP_EdgeNearSource\n"
	"  Enum = SPECIAL_SPELL_BOOK_DRAGON_STRIKE\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"SpecialPower SP_EdgeNearTarget\n"
	"  Enum = SPECIAL_SPELL_BOOK_ROHAN_ALLIES\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"SpecialPower SP_EdgeDragonStrike\n"
	"  Enum = SPECIAL_SPELL_BOOK_BALROG_ALLY\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"SpecialPower SP_EdgeFarthest\n"
	"  Enum = SPECIAL_SPELL_BOOK_ARROW_VOLLEY_EVIL\n"
	"  ReloadTime = 1000\n"
	"End\n"
	"Object EdgeCaster\n"
	"  KindOf = STRUCTURE IMMOBILE COMMANDCENTER SPELL_BOOK\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 10\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 10\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = OCLSpecialPower Tag_NearSource\n"
	"    SpecialPowerTemplate = SP_EdgeNearSource\n"
	"    OCL = OCL_EdgeMarker\n"
	"    CreateLocation = CREATE_AT_EDGE_NEAR_SOURCE\n"
	"  End\n"
	"  Behavior = OCLSpecialPower Tag_NearTarget\n"
	"    SpecialPowerTemplate = SP_EdgeNearTarget\n"
	"    OCL = OCL_EdgeMarker\n"
	"    CreateLocation = CREATE_AT_EDGE_NEAR_TARGET\n"
	"  End\n"
	"  Behavior = OCLSpecialPower Tag_Dragon\n"
	"    SpecialPowerTemplate = SP_EdgeDragonStrike\n"
	"    OCL = OCL_DragonStrike\n"
	"    CreateLocation = CREATE_AT_EDGE_NEAR_TARGET_AND_MOVE_TO_LOCATION\n"
	"  End\n"
	"  Behavior = OCLSpecialPower Tag_Farthest\n"
	"    SpecialPowerTemplate = SP_EdgeFarthest\n"
	"    OCL = OCL_EdgeMarker\n"
	"    CreateLocation = CREATE_AT_EDGE_FARTHEST_FROM_TARGET\n"
	"  End\n"
	"End\n";

struct DragonTestWorld : combattest::CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;
	ObjectCreationListStore ocls;
	ObjectCreationListStore *savedOcls = TheObjectCreationListStore;
	std::unique_ptr<WorldHeightMap> heightMap;
	MapChunks mapChunks;
	TerrainLogic terrainLogic;

	DragonTestWorld(int playableCells = 60, int borderCells = 10)
		: combattest::CombatWorld("", playableCells)
		, ocls(w.keys)
	{
		TheSpecialPowerStore = &powers;
		TheObjectCreationListStore = &ocls;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
		SpecialPowerModules::registerAll(w.modules);
		GiantBirdAIUpdate::registerClass(w.modules);
		StrafeAreaUpdate::registerClass(w.modules);
		const std::string err = w.load(kDragonStrikeIni, INI_LOAD_OVERWRITE, "dragon_strike.ini");
		REQUIRE_MESSAGE(err.empty(), err);

		heightMap = makeFlatHeightMap(playableCells, playableCells, borderCells, 0);
		terrainLogic.init(*heightMap, mapChunks);
		logic->setTerrain(&terrainLogic);
		logic->partition().setRegion(0.0f, 0.0f, (float)(playableCells * 10), (float)(playableCells * 10));
	}
	~DragonTestWorld()
	{
		logic->setTerrain(nullptr);
		TheObjectCreationListStore = savedOcls;
		TheSpecialPowerStore = savedPowers;
	}
};
} // namespace

TEST_CASE("TerrainLogic::findFarthestEdgePoint picks the farthest boundary corner (RW 0x0067DA48 / BFME2 0x0067D6DF)")
{
	auto map = makeFlatHeightMap(60, 40, 0, 0); // extent [0, 600] x [0, 400], mid = (300, 200)
	MapChunks chunks;
	TerrainLogic tl;
	tl.init(*map, chunks);

	Coord3D out{ -1.0f, -1.0f, -1.0f };
	CHECK(tl.findFarthestEdgePoint(0, Coord3D{ 100.0f, 50.0f, 0.0f }, out));
	CHECK(out.x == 600.0f);
	CHECK(out.y == 400.0f);
	CHECK(out.z == 0.0f);

	CHECK(tl.findFarthestEdgePoint(0, Coord3D{ 450.0f, 50.0f, 0.0f }, out));
	CHECK(out.x == 0.0f);
	CHECK(out.y == 400.0f);

	CHECK(tl.findFarthestEdgePoint(0, Coord3D{ 100.0f, 350.0f, 0.0f }, out));
	CHECK(out.x == 600.0f);
	CHECK(out.y == 0.0f);

	CHECK(tl.findFarthestEdgePoint(0, Coord3D{ 450.0f, 350.0f, 0.0f }, out));
	CHECK(out.x == 0.0f);
	CHECK(out.y == 0.0f);

	// Exact midpoint (comiss mid, pos; ja -> false when equal -> picks lo = 0.0f).
	CHECK(tl.findFarthestEdgePoint(0, Coord3D{ 300.0f, 200.0f, 0.0f }, out));
	CHECK(out.x == 0.0f);
	CHECK(out.y == 0.0f);

	// Invalid boundary leaves `out` unchanged and returns false.
	out = { 7.0f, 8.0f, 9.0f };
	CHECK_FALSE(tl.findFarthestEdgePoint(99, Coord3D{ 100.0f, 100.0f, 0.0f }, out));
	CHECK(out.x == 7.0f);
	CHECK(out.y == 8.0f);
	CHECK(out.z == 9.0f);
}

TEST_CASE("Pathfinder::adjustToNearestValidCell snaps to cell*10 + 1 and spirals around blocked cells (RW 0x006EF173 / BFME2 0x006EDDA9)")
{
	pathtest::SyntheticTerrain terrain(30, 30);
	PathfindConfig cfg;
	cfg.cellInfoPoolSize = 4096;
	cfg.zoneBlockSize = 16;
	cfg.adjustToNearestValidCellLimit = 400;
	Pathfinder pf(cfg, nullptr);
	pf.newMap(terrain);

	// Clear cell (10, 10) -> snaps to (101.0f, 101.0f, 0.0f).
	Coord3D p{ 105.0f, 107.0f, 42.0f };
	CHECK(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 101.0f);
	CHECK(p.y == 101.0f);
	CHECK(p.z == 0.0f);

	// Block (10, 10) as CLIFF, (11, 10) as WATER, (10, 11) as OBSTACLE; ring 1 walks (1,0), (1,1), (0,1), (-1,1), (-1,0), (-1,-1).
	// First valid cell visited is (11, 11) at dist^2 = 2, then (-1, 0) = (9, 10) at dist^2 = 1 upgrades it -> picks (9, 10).
	pf.getCell(LAYER_GROUND, 10, 10)->setType(PathfindCell::CELL_CLIFF);
	pf.getCell(LAYER_GROUND, 11, 10)->setType(PathfindCell::CELL_WATER);
	pf.getCell(LAYER_GROUND, 10, 11)->setType(PathfindCell::CELL_OBSTACLE);
	p = { 105.0f, 105.0f, 0.0f };
	CHECK(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 91.0f);
	CHECK(p.y == 101.0f);

	// Also blocking (9, 10) with impassableToPlayers (bit 18) leaves (11, 11) (first ring-1 cell at dist^2 = 2).
	pf.getCell(LAYER_GROUND, 9, 10)->setImpassableToPlayers(true);
	p = { 105.0f, 105.0f, 0.0f };
	CHECK(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 111.0f);
	CHECK(p.y == 111.0f);

	// Retail RW 0x006E88B1 only rejects types 1 (WATER), 2 (CLIFF), 4 (OBSTACLE), 5 (BRIDGE_IMPASSABLE);
	// CELL_IMPASSABLE (6) and CELL_DEEP_WATER (7) are accepted directly.
	pf.getCell(LAYER_GROUND, 15, 15)->setType(PathfindCell::CELL_IMPASSABLE);
	p = { 155.0f, 155.0f, 0.0f };
	CHECK(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 151.0f);
	CHECK(p.y == 151.0f);
	pf.getCell(LAYER_GROUND, 16, 16)->setType(PathfindCell::CELL_DEEP_WATER);
	p = { 165.0f, 165.0f, 0.0f };
	CHECK(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 161.0f);
	CHECK(p.y == 161.0f);

	// Out-of-bounds position returns false and leaves `p` unchanged.
	p = { 500.0f, 500.0f, 12.0f };
	CHECK_FALSE(pf.adjustToNearestValidCell(&p));
	CHECK(p.x == 500.0f);
	CHECK(p.y == 500.0f);
	CHECK(p.z == 12.0f);
}

TEST_CASE("OCLSpecialPower map-edge cases 0, 1, 2, 6 spawn at expected edges and forward secondary position (RW 0x008C75D8 / BFME2 0x008C3365)")
{
	DragonTestWorld w(60, 0); // playable [0, 600] x [0, 600], no border (high edges stay at 600, low edges at 0 -> adjustToNearestValidCell snaps 0 to 1)
	Object *caster = w.unit("EdgeCaster", 'A', 50.0f, 300.0f); // nearest edge to source is x = 0
	REQUIRE(caster != nullptr);
	w.frames(1);

	auto castAndCheck = [&](const char *spName, const Coord3D &target) -> Object * {
		const SpecialPowerTemplate *sp = w.powers.findSpecialPowerTemplate(spName);
		REQUIRE(sp != nullptr);
		SpecialPowerModuleInterface *mod = SpecialPowerModules::findModule(*caster, sp);
		auto *ocl = dynamic_cast<OCLSpecialPower *>(mod);
		REQUIRE(ocl != nullptr);
		const unsigned long long unportedBefore = ocl->unportedEffects();
		ocl->doSpecialPowerAtLocation(target, 0);
		CHECK(ocl->unportedEffects() == unportedBefore);
		REQUIRE(ocl->created().size() == 1u);
		Object *made = w.logic->findObjectByID(ocl->created().front());
		REQUIRE(made != nullptr);
		return made;
	};

	const Coord3D target{ 500.0f, 100.0f, 0.0f }; // nearest edge to target is y = 0 (dist 100, equal to x=600 -> top y=0 wins tie-break)

	// Case 0: CREATE_AT_EDGE_NEAR_SOURCE -> edge near caster (50, 300) is x = 0 -> adjusted cell (0, 30) -> (1, 301); receives secondary = target -> moves.
	Object *o0 = castAndCheck("SP_EdgeNearSource", target);
	CHECK(o0->getPosition()->x == 1.0f);
	CHECK(o0->getPosition()->y == 301.0f);
	CHECK_FALSE(o0->getAIUpdateInterface()->isIdle()); // MoveUsesStrafeUpdate fell back to aiMoveToPosition(target) on non-bird

	// Case 1: CREATE_AT_EDGE_NEAR_TARGET -> edge near target (500, 100) is y = 0 -> adjusted cell (50, 0) -> (501, 1); secondary == nullptr -> stays idle.
	Object *o1 = castAndCheck("SP_EdgeNearTarget", target);
	CHECK(o1->getPosition()->x == 501.0f);
	CHECK(o1->getPosition()->y == 1.0f);
	CHECK(o1->getAIUpdateInterface()->isIdle());

	// Case 2: CREATE_AT_EDGE_NEAR_TARGET_AND_MOVE_TO_LOCATION -> edge (501, 1); dragon enters StrafeAreaUpdate targeting (500, 100).
	Object *o2 = castAndCheck("SP_EdgeDragonStrike", target);
	CHECK(o2->getPosition()->x == 501.0f);
	CHECK(o2->getPosition()->y == 1.0f);
	StrafeAreaUpdate *strafe = StrafeAreaUpdate::findOn(*o2);
	REQUIRE(strafe != nullptr);
	CHECK(strafe->state() == 0);
	CHECK(strafe->startPos().x == 501.0f);
	CHECK(strafe->startPos().y == 1.0f);
	CHECK(strafe->targetPos().x == 500.0f);
	CHECK(strafe->targetPos().y == 100.0f);
	CHECK(strafe->sweepPhase() == 0.25f);

	// Case 6: CREATE_AT_EDGE_FARTHEST_FROM_TARGET -> farthest corner from (500, 100) is (0, 600); on borderless 60x60 map (y=600 -> cell 60 out of bounds),
	// adjustToNearestValidCell returns false and TestMarker (ground INFANTRY) is placed on ground at (0, 600, 0).
	Object *o6 = castAndCheck("SP_EdgeFarthest", target);
	CHECK(o6->getPosition()->x == 0.0f);
	CHECK(o6->getPosition()->y == 600.0f);
	CHECK(o6->getPosition()->z == 0.0f);
	CHECK_FALSE(o6->getAIUpdateInterface()->isIdle());

	// Case 6 on a bordered map where (0, 500) is inside the pathfinder grid (playableCells=50, grid=60):
	// retail adds z += 300.0f BEFORE adjustToNearestValidCell, which snaps (0, 500) -> (1, 501) and resets z to ground height.
	{
		auto borderedMap = makeFlatHeightMap(50, 50, 5, 0); // playable [0, 500] inside 60-cell pathfinder grid
		MapChunks chunks;
		TerrainLogic borderedTerrain;
		borderedTerrain.init(*borderedMap, chunks);
		w.logic->setTerrain(&borderedTerrain);
		Object *o6b = castAndCheck("SP_EdgeFarthest", Coord3D{ 400.0f, 100.0f, 0.0f });
		CHECK(o6b->getPosition()->x == 1.0f);
		CHECK(o6b->getPosition()->y == 501.0f);
		CHECK(o6b->getPosition()->z == 0.0f);
		w.logic->setTerrain(&w.terrainLogic);
	}
}

TEST_CASE("StrafeAreaUpdate executes approach -> strafe fire sweep -> exit -> fade death and round-trips xfer/crc (RW 0x007A80B1 / 0x007A8368)")
{
	DragonTestWorld w(60, 0);
	Object *caster = w.unit("EdgeCaster", 'A', 100.0f, 100.0f);
	const Coord3D target{ 300.0f, 300.0f, 0.0f };
	Object *enemy = w.unit("TestMarker", 'B', 300.0f, 325.0f);
	REQUIRE(caster != nullptr);
	REQUIRE(enemy != nullptr);
	w.frames(1);
	const float enemyMaxHp = enemy->getBodyModule()->getMaxHealth();
	REQUIRE(enemyMaxHp == 500.0f);

	const SpecialPowerTemplate *sp = w.powers.findSpecialPowerTemplate("SP_EdgeDragonStrike");
	auto *ocl = dynamic_cast<OCLSpecialPower *>(SpecialPowerModules::findModule(*caster, sp));
	REQUIRE(ocl != nullptr);
	ocl->doSpecialPowerAtLocation(target, 0);
	REQUIRE(ocl->created().size() == 1u);
	const ObjectID dragonId = ocl->created().front();

	static const int kAttacking = CombatNames::modelCondition("ATTACKING");
	bool sawApproachSupersonic = false;
	bool sawStrafingNormalAndAttacking = false;
	bool sawSweepAdvance = false;
	bool sawExitTransition = false;
	bool sawFadeDeath = false;

	// Step simulation through the full Dragon Strike flight.
	for (int f = 0; f < 400; ++f)
	{
		w.frames(1);
		Object *dragon = w.logic->findObjectByID(dragonId);
		if (!dragon || dragon->isEffectivelyDead())
		{
			sawFadeDeath = true;
			break;
		}
		StrafeAreaUpdate *strafe = StrafeAreaUpdate::findOn(*dragon);
		REQUIRE(strafe != nullptr);
		if (strafe->state() == 0)
		{
			sawApproachSupersonic = true;
		}
		else if (strafe->state() == 1)
		{
			if (dragon->testModelCondition(kAttacking))
			{
				sawStrafingNormalAndAttacking = true;
			}
			if (strafe->sweepPhase() > 0.25f)
			{
				sawSweepAdvance = true;
			}
		}
		else if (strafe->state() == 2)
		{
			sawExitTransition = true;
			CHECK_FALSE(dragon->testModelCondition(kAttacking));
		}
	}

	CHECK(sawApproachSupersonic);
	CHECK(sawStrafingNormalAndAttacking);
	CHECK(sawSweepAdvance);
	CHECK(sawExitTransition);
	CHECK(sawFadeDeath);
	// Enemy at target was killed by DragonFireWeapon during the strafe pass.
	Object *enemyAfter = w.logic->findObjectByID(enemy->getID());
	REQUIRE(enemyAfter != nullptr);
	CHECK(enemyAfter->isEffectivelyDead());
	CHECK(enemyAfter->getBodyModule()->getHealth() == 0.0f);

	// Verify xfer (v2 round-trip + v1 legacy shell) and crc sensitivity on a separate dummy dragon.
	{
		Object *dummy = w.unit("TestDragon", 'A', 20.0f, 20.0f);
		REQUIRE(dummy != nullptr);
		StrafeAreaUpdate *dummyStrafe = StrafeAreaUpdate::findOn(*dummy);
		REQUIRE(dummyStrafe != nullptr);
		CHECK(dummyStrafe->startStrafe(Coord3D{ 1.0f, 2.0f, 0.0f }, Coord3D{ 120.0f, 120.0f, 0.0f }));

		StateHasher h1, h2;
		dummyStrafe->crc(h1);
		XferSave save;
		dummyStrafe->xfer(save);

		// Mutate via a second startStrafe to verify crc changes and xfer load restores exact state.
		CHECK(dummyStrafe->startStrafe(Coord3D{ 10.0f, 20.0f, 0.0f }, Coord3D{ 400.0f, 500.0f, 0.0f }));
		dummyStrafe->crc(h2);
		CHECK(h1.value() != h2.value());

		XferLoad load(save.data());
		dummyStrafe->xfer(load);
		StateHasher h3;
		dummyStrafe->crc(h3);
		CHECK(h3.value() == h1.value());
		CHECK(dummyStrafe->targetPos().x == 120.0f);
		CHECK(dummyStrafe->targetPos().y == 120.0f);

		// Real v1 legacy payload produced by UnportedUpdateModule (version 1 + UpdateModule + m_calls) resets state cleanly.
		UnportedUpdateModule legacy(dummy, dummyStrafe->moduleData(), 1);
		legacy.update();
		XferSave v1Save;
		legacy.xfer(v1Save);
		REQUIRE(!v1Save.data().empty());
		CHECK(v1Save.data().front() == 1);
		XferLoad v1Load(v1Save.data());
		dummyStrafe->xfer(v1Load);
		CHECK(dummyStrafe->state() == 0);
		CHECK(dummyStrafe->sweepPhase() == 0.0f);
		CHECK(dummyStrafe->targetPos().x == 0.0f);
	}
}
