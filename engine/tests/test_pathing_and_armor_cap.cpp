// OpenBFME unit tests. GPL-3.0.
// Pathfinding goal-layer fidelity (RW 0x68B3AB / 0x68B3BD, BFME2 0x68ACDC / 0x68ACEE), transport ship bit-23 shortcut
// allowance (RW 0x6F6EDD .. 0x6F6F13 / BFME2 0x6F5AAB .. 0x6F5AE1), and GameData AttributeModifierArmorMaxBonus
// (RW 0xC00490 / BFME2 0xBE9430, GlobalData + 0xAE8).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "PathfindTestUtil.h"

#include "Common/StateHash.h"
#include "GameLogic/AI/AIGroup.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/AIUpdate.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
PathfindWallSurface makeQuad(float x0, float y0, float x1, float y1, float z0, float z1)
{
	PathfindWallSurface s;
	PathfindWallTriangle a, b;
	a.v[0] = { x0, y0, z0 };
	a.v[1] = { x1, y0, z1 };
	a.v[2] = { x1, y1, z1 };
	b.v[0] = { x0, y0, z0 };
	b.v[1] = { x1, y1, z1 };
	b.v[2] = { x0, y1, z0 };
	s.triangles = { a, b };
	s.loX = x0;
	s.loY = y0;
	s.hiX = x1;
	s.hiY = y1;
	s.height = z0 > z1 ? z0 : z1;
	return s;
}

class SingleWalkwayWallSource : public PathfindWallMeshSource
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

bool cellHasGoalOwner(const PathfindCell *cell, PathfindObjectID id)
{
	if (!cell)
	{
		return false;
	}
	for (const PathfindOccupant *oc = cell->occupants(OCC_GROUND_GOAL); oc; oc = oc->next)
	{
		if (oc->owner == id)
		{
			return true;
		}
	}
	return false;
}

const char kTeamWalkerIni[] =
	"Locomotor TeamWalkerLoco\n"
	"  Surfaces = GROUND\n"
	"  TurnTime = 500\n"
	"  TurnTimeDamaged = 500\n"
	"  Acceleration = 510\n"
	"  Braking = 510\n"
	"  MinSpeed = 0\n"
	"  ZAxisBehavior = NO_Z_MOTIVE_FORCE\n"
	"  Appearance = TWO_LEGS\n"
	"  StickToGround = Yes\n"
	"  CloseEnoughDist = 1\n"
	"  FormationPriority = MELEE1\n"
	"End\n"
	"Object TeamWalker\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = TeamWalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n"
	"End\n"
	"Object WalkwayPiece\n"
	"  KindOf = STRUCTURE IMMOBILE WALK_ON_TOP_OF_WALL\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryMinorRadius = 5\n"
	"  GeometryHeight = 20\n"
	"End\n";

struct Bit23ShipObject : public pathtest::TestObject
{
	bool contain = false;
	bool hasContain() const override { return contain; }
};

std::uint32_t hashSettings(const GameLogicSettings &s)
{
	StateHasher h;
	s.crc(h);
	return h.value();
}

const char kMinimalGameData[] =
	"GameData\n"
	"  ForceModelsToFollowTimeOfDay = Yes\n"
	"  ForceModelsToFollowWeather = No\n"
	"  UnitDamagedThreshold = 0.5\n"
	"  UnitReallyDamagedThreshold = 0.25\n"
	"  DefaultStartingCash = 700\n";
} // namespace

TEST_CASE("pathing goal layers: Pathfinder::adjustDestination, AIMoveToState::onEnter, and AIFollowPathAsTeamState::update resolve goal layers via getLayerAt(obj, goal) (RW 0x6FE536 / 0x68B3AB, BFME2 0x6FD0AF / 0x68ACDC)")
{
	movetest::MoveWorld w(50, 50, kTeamWalkerIni);
	w.config.pathfind.planningModeEnabled = false;
	w.ai.reset();
	w.ai = std::make_unique<AIWorld>(*w.logic, w.config, w.w.fx.env.macros);
	w.ai->attach();

	SingleWalkwayWallSource wallSource;
	wallSource.templateName = "WalkwayPiece";
	wallSource.geom.raised.push_back(makeQuad(200.0f, 150.0f, 360.0f, 310.0f, 60.0f, 60.0f));
	w.ai->setWallMeshes(&wallSource);
	w.ai->newMap(w.terrain);

	// Place the wall piece footprint well away from the walkway cells so every walkway cell is clear on LAYER_TOP.
	Object *piece = w.spawn("WalkwayPiece", 55.0f, 55.0f);
	REQUIRE(piece != nullptr);
	w.ai->addObjectToPathfindMap(*piece);
	w.frames(1);

	Pathfinder &pf = w.ai->pathfinder();
	REQUIRE(pf.getLayerAt(240.0f, 240.0f, 60.0f) == LAYER_TOP);
	REQUIRE(pf.getLayerAt(240.0f, 240.0f) == LAYER_GROUND);

	// 1) AIFollowPathAsTeamState::update (RW 0x7504DB -> 0x68B3AB): goal on the raised walkway (z = 60) must reserve
	//    on LAYER_TOP, not LAYER_GROUND (which getLayerAt(x, y) returned by dropping m_goal.z).
	Object *teamUnit = w.spawn("TeamWalker", 240.0f, 240.0f);
	const Coord3D teamStart{ 240.0f, 240.0f, 60.0f };
	teamUnit->setPosition(&teamStart);
	AIUpdateInterface *teamAi = w.aiOf(teamUnit);
	teamAi->setLayer(LAYER_TOP);
	REQUIRE(teamAi->canFollowTeamPath());
	const Coord3D teamGoal{ 300.0f, 240.0f, 60.0f };
	teamAi->aiFollowPathAsTeam({ teamGoal }, nullptr, 0.0f, CMD_FROM_PLAYER);
	w.frames(1);
	const ICoord2D teamGoalCell = pf.pathfindGoalCell(teamUnit->getID());
	REQUIRE(teamGoalCell.x == 30);
	REQUIRE(teamGoalCell.y == 24);
	CHECK(cellHasGoalOwner(pf.getCell(LAYER_TOP, teamGoalCell.x, teamGoalCell.y), teamUnit->getID()));
	CHECK_FALSE(cellHasGoalOwner(pf.getCell(LAYER_GROUND, teamGoalCell.x, teamGoalCell.y), teamUnit->getID()));

	// 2) Pathfinder::adjustDestination (RW 0x6FE536 -> 0x680A75 / BFME2 0x6FD0AF -> 0x6802FE) and AIMoveToState::onEnter
	//    (RW 0x74DD15 -> 0x68B3AB / BFME2 0x74C381 -> 0x68ACDC): an even-footprint unit (radius 8 -> footprintSize 2) on
	//    LAYER_GROUND moving to (367, 240, 0) just east of a low walkway (z = 15, clear walkway cells 19..36, border cell
	//    37 = CELL_BRIDGE_IMPASSABLE) shifts by (+5, +5) into cell (37, 24) on LAYER_GROUND; getLayerAt(x, y, z) without
	//    obj read cell (36, 24) and returned LAYER_TOP, causing adjustDestination to search the disconnected walkway and
	//    fail (returning false).
	movetest::MoveWorld w2(50, 50, kTeamWalkerIni);
	w2.config.pathfind.planningModeEnabled = false;
	w2.ai.reset();
	w2.ai = std::make_unique<AIWorld>(*w2.logic, w2.config, w2.w.fx.env.macros);
	w2.ai->attach();

	SingleWalkwayWallSource lowWallSource;
	lowWallSource.templateName = "WalkwayPiece";
	lowWallSource.geom.raised.push_back(makeQuad(200.0f, 150.0f, 360.0f, 310.0f, 15.0f, 15.0f));
	w2.ai->setWallMeshes(&lowWallSource);
	w2.ai->newMap(w2.terrain);

	Object *lowPiece = w2.spawn("WalkwayPiece", 55.0f, 55.0f);
	REQUIRE(lowPiece != nullptr);
	w2.ai->addObjectToPathfindMap(*lowPiece);
	w2.frames(1);

	Pathfinder &pf2 = w2.ai->pathfinder();
	Object *evenUnit = w2.spawn("Walker", 420.0f, 240.0f);
	AIUpdateInterface *evenAi = w2.aiOf(evenUnit);
	ObjectPathfindAdapter &evenAdapter = w2.ai->adapterFor(*evenUnit);
	REQUIRE(pf2.footprintSize(&evenAdapter) == 2);
	const Coord3D edgeGoal{ 367.0f, 240.0f, 0.0f };
	REQUIRE(pf2.getLayerAt(edgeGoal.x, edgeGoal.y, edgeGoal.z) == LAYER_TOP);
	REQUIRE(pf2.getLayerAt(evenAdapter, edgeGoal) == LAYER_GROUND);
	// Direct proof for adjustDestination (AIPathfindUnits.cpp): fails and returns false if getLayerAt drops `obj`.
	Coord3D adjusted = edgeGoal;
	REQUIRE(pf2.adjustDestination(evenAdapter, evenAi->locomotorInfo(), &adjusted, nullptr));
	CHECK(adjusted.x == 370.5f);
	CHECK(adjusted.y == 240.5f);
	CHECK(adjusted.z == 0.0f);
	evenAi->aiMoveToPosition(edgeGoal, CMD_FROM_PLAYER);
	w2.frames(1);
	const ICoord2D evenGoalCell = pf2.pathfindGoalCell(evenUnit->getID());
	REQUIRE(evenGoalCell.x == 37);
	REQUIRE(evenGoalCell.y == 24);
	// Footprint spans x in [36, 37], y in [23, 24]; cell (36, 24) exists on both LAYER_GROUND and LAYER_TOP.
	REQUIRE(pf2.getCell(LAYER_GROUND, 36, 24) != pf2.getCell(LAYER_TOP, 36, 24));
	CHECK(cellHasGoalOwner(pf2.getCell(LAYER_GROUND, 36, 24), evenUnit->getID()));
	CHECK_FALSE(cellHasGoalOwner(pf2.getCell(LAYER_TOP, 36, 24), evenUnit->getID()));
	CHECK(cellHasGoalOwner(pf2.getCell(LAYER_GROUND, evenGoalCell.x, evenGoalCell.y), evenUnit->getID()));
}

TEST_CASE("pathing goal layers: AIGroup::moveFormationToPos reserves literal LAYER_GROUND (RW 0x773D2E -> 0x68B3BD / BFME2 0x771A08 -> 0x68ACEE)")
{
	movetest::MoveWorld w(80, 80, kTeamWalkerIni);
	w.config.pathfind.planningModeEnabled = false;
	w.ai.reset();
	w.ai = std::make_unique<AIWorld>(*w.logic, w.config, w.w.fx.env.macros);
	w.ai->attach();

	// Low raised walkway (z = 15 < 25 above ground z = 0): getLayerAt(x, y) returns LAYER_TOP over this rectangle.
	// Place it across the rotated formation slot south of endPoint = (500, 300, 0) (unit 2 lands at (50, 20)), leaving endPoint itself on LAYER_GROUND.
	SingleWalkwayWallSource wallSource;
	wallSource.templateName = "WalkwayPiece";
	wallSource.geom.raised.push_back(makeQuad(420.0f, 160.0f, 580.0f, 260.0f, 15.0f, 15.0f));
	w.ai->setWallMeshes(&wallSource);
	w.ai->newMap(w.terrain);

	Object *piece = w.spawn("WalkwayPiece", 55.0f, 55.0f);
	REQUIRE(piece != nullptr);
	w.ai->addObjectToPathfindMap(*piece);
	w.frames(1);

	GameLogicSettings &gs = w.logic->settings();
	gs.useFormations = true;
	gs.minDistanceForGroup = 100.0f;
	gs.formationColumnWidth = 100.0f;
	gs.formationRowDepth = 100.0f;
	gs.formationSquadSpacing = 30.0f;
	gs.formationColumns = 2;
	gs.groupMoveClickToGatherAreaFactor = 0.0f;

	Object *u1 = w.spawn("TeamWalker", 120.0f, 260.0f);
	Object *u2 = w.spawn("TeamWalker", 120.0f, 340.0f);
	w.frames(1);

	Pathfinder &pf = w.ai->pathfinder();
	const Coord3D endPoint{ 500.0f, 300.0f, 0.0f };
	REQUIRE(pf.getLayerAt(endPoint.x, endPoint.y, endPoint.z) == LAYER_GROUND);
	REQUIRE(pf.getLayerAt(500.0f, 200.0f) == LAYER_TOP);

	AIGroup group(*w.logic, { u1->getID(), u2->getID() });
	group.groupMoveToPosition(endPoint, false, CMD_FROM_PLAYER);

	// Check the goal reservations set by moveFormationToPos directly (before AIFollowPathAsTeamState::onEnter runs).
	int slotsUnderWalkway = 0;
	for (Object *u : { u1, u2 })
	{
		const ICoord2D gc = pf.pathfindGoalCell(u->getID());
		REQUIRE(gc.x != -1);
		REQUIRE(gc.y != -1);
		const float gx = (float)gc.x * 10.0f + 5.0f;
		const float gy = (float)gc.y * 10.0f + 5.0f;
		if (pf.getLayerAt(gx, gy) == LAYER_TOP)
		{
			++slotsUnderWalkway;
			CHECK(cellHasGoalOwner(pf.getCell(LAYER_GROUND, gc.x, gc.y), u->getID()));
			CHECK_FALSE(cellHasGoalOwner(pf.getCell(LAYER_TOP, gc.x, gc.y), u->getID()));
		}
	}
	CHECK(slotsUnderWalkway == 1);
}

TEST_CASE("pathing shortcut: examineShortcutCell allows bit-23 shore cells only for SHIP with ContainModule heading to CELL_CLEAR (RW 0x6F6EDD / BFME2 0x6F5AAB)")
{
	auto runShortcutCase = [](bool isShip, bool hasContain, bool waterGoal) -> bool {
		pathtest::SyntheticTerrain terrain(24, 12);
		// Deep water from x = 0..150 (or x = 0..240 when waterGoal is true), shore land from x = 150..240.
		terrain.water.push_back({ 0.0f, 0.0f, waterGoal ? 240.0f : 150.0f, 120.0f, 20.0f });
		pathtest::TestWorld world;
		PathfindConfig cfg = pathtest::testConfig();
		// Tight cell pool: large enough for the 13-cell straight-line shortcut from (4, 4) to (16, 4), too small for
		// 8-neighbor A* expansion if examineShortcutCell aborts on bit 23.
		cfg.cellInfoPoolSize = 20;
		Pathfinder pf(cfg, &world);
		pf.newMap(terrain);

		for (int x = 5; x <= 15; ++x)
		{
			PathfindCell *c = pf.getCell(LAYER_GROUND, x, 4);
			REQUIRE(c != nullptr);
			c->setBit23(true);
		}
		const PathfindCell *goalCell = pf.getCell(LAYER_GROUND, 16, 4);
		REQUIRE(goalCell != nullptr);
		REQUIRE(goalCell->getType() == (waterGoal ? PathfindCell::CELL_DEEP_WATER : PathfindCell::CELL_CLEAR));

		Bit23ShipObject unit;
		unit.id = 1;
		unit.pos = { 45.0f, 45.0f, 0.0f };
		unit.mobile = true;
		unit.contain = hasContain;
		unit.geometry.type = PATHFIND_GEOMETRY_SPHERE;
		unit.geometry.majorRadius = 5.0f;
		if (isShip)
		{
			unit.kinds.insert(PK_SHIP);
		}
		world.objects[unit.id] = &unit;

		PathfindLocomotorInfo loco;
		loco.validSurfaces = LOCOMOTORSURFACE_GROUND | LOCOMOTORSURFACE_WATER | LOCOMOTORSURFACE_DEEP_WATER;
		Coord3D from{ 45.0f, 45.0f, 0.0f };
		Coord3D to{ 165.0f, 45.0f, 0.0f };
		bool partial = false;
		Path *p = pf.findPath(&unit, loco, &from, &to, &partial);
		const bool ok = (p != nullptr && !partial);
		delete p;
		return ok;
	};

	CHECK(runShortcutCase(true, true, false));        // transport ship -> CELL_CLEAR shore: allowed through bit 23
	CHECK_FALSE(runShortcutCase(true, false, false)); // warship without ContainModule -> CELL_CLEAR: aborted
	CHECK_FALSE(runShortcutCase(false, true, false)); // non-ship with ContainModule -> CELL_CLEAR: aborted
	CHECK_FALSE(runShortcutCase(true, true, true));   // transport ship -> CELL_WATER goal: aborted

	// Verify live ObjectPathfindAdapter::hasContain() wiring against Object::getContain().
	movetest::MoveWorld w(30, 30);
	w.buildMap();
	Object *plain = w.spawn("Walker", 105.0f, 105.0f);
	Object *horde = w.spawn("Horde", 185.0f, 105.0f);
	w.frames(1);
	CHECK_FALSE(w.ai->adapterFor(*plain).hasContain());
	CHECK(w.ai->adapterFor(*horde).hasContain());
}

TEST_CASE("GameData AttributeModifierArmorMaxBonus: parses percent, defaults to 1.0f ctor value, hashes non-75% mods, and caps ActiveBody ARMOR modifiers (RW 0xC00490 / BFME2 0xBE9430)")
{
	GameLogicSettings absent;
	std::string err;
	REQUIRE_MESSAGE(GameLogicSettingsLoader::scanGameData(std::string(kMinimalGameData) + "End\n", absent, &err), err);
	CHECK(absent.attributeModifierArmorMaxBonus == 1.0f); // GlobalData ctor (RW 0x643054 / BFME2 0x6369C3)

	GameLogicSettings retail75;
	REQUIRE_MESSAGE(GameLogicSettingsLoader::scanGameData(
		std::string(kMinimalGameData) + "  AttributeModifierArmorMaxBonus = 75%\nEnd\n", retail75, &err), err);
	CHECK(retail75.attributeModifierArmorMaxBonus == 0.75f);
	CHECK(retail75.unappliedFields.count("GameData.AttributeModifierArmorMaxBonus") == 0);

	GameLogicSettings mod50;
	REQUIRE_MESSAGE(GameLogicSettingsLoader::scanGameData(
		std::string(kMinimalGameData) + "  AttributeModifierArmorMaxBonus = 50%\nEnd\n", mod50, &err), err);
	CHECK(mod50.attributeModifierArmorMaxBonus == 0.5f);

	GameLogicSettings mod90;
	REQUIRE_MESSAGE(GameLogicSettingsLoader::scanGameData(
		std::string(kMinimalGameData) + "  AttributeModifierArmorMaxBonus = 90%\nEnd\n", mod90, &err), err);
	CHECK(mod90.attributeModifierArmorMaxBonus == 0.9f);

	GameLogicSettings malformed;
	CHECK_FALSE(GameLogicSettingsLoader::scanGameData(
		std::string(kMinimalGameData) + "  AttributeModifierArmorMaxBonus = nope\nEnd\n", malformed, &err));
	CHECK(err.find("AttributeModifierArmorMaxBonus") != std::string::npos);

	// Lockstep CRC sensitivity: 75% is the retail baseline; 50%, 90%, and omitted 100% each hash distinctly.
	const std::uint32_t h75 = hashSettings(retail75);
	const std::uint32_t h50 = hashSettings(mod50);
	const std::uint32_t h90 = hashSettings(mod90);
	const std::uint32_t h100 = hashSettings(absent);
	CHECK(h50 != h75);
	CHECK(h90 != h75);
	CHECK(h100 != h75);
	CHECK(h50 != h90);
	CHECK(h50 != h100);
	CHECK(h90 != h100);

	// Live ActiveBody damage cap: 100 SLASH damage against NoArmor (100% coeff) + ARMOR 90% modifier.
	const char *kArmorCapIni =
		"ModifierList ArmorBuff90\n"
		"  Category = SPELL\n"
		"  Duration = 0\n"
		"  Modifier = ARMOR 90%\n"
		"End\n"
		"Object ArmorCapVictim\n"
		"  KindOf = INFANTRY SELECTABLE\n"
		"  Geometry = CYLINDER\n"
		"  GeometryMajorRadius = 8\n"
		"  GeometryMinorRadius = 8\n"
		"  GeometryHeight = 20\n"
		"  ArmorSet\n"
		"    Conditions = None\n"
		"    Armor = NoArmor\n"
		"  End\n"
		"  Body = ActiveBody ModuleTag_Body\n"
		"    MaxHealth = 1000\n"
		"  End\n"
		"  Behavior = AttributeModifierPoolUpdate ModuleTag_Pool\n"
		"  End\n"
		"End\n";

	AttributeModifierStore modifiers;
	AttributeModifierStore *savedModifiers = TheAttributeModifierStore;
	TheAttributeModifierStore = &modifiers;
	struct RestoreStore
	{
		AttributeModifierStore *saved;
		~RestoreStore() { TheAttributeModifierStore = saved; }
	} restore{ savedModifiers };

	combattest::CombatWorld cw("", 40);
	modifiers.registerBlock(cw.w.fx.env.blocks);
	err = cw.w.load(kArmorCapIni, INI_LOAD_OVERWRITE, "armor_cap.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	cw.frames(1); // frame 0 suppresses all attribute modifiers (RW 0x804D27: frame <= m_categoryDisabled[cat] == 0)

	auto hitWithCap = [&](float cap) -> float {
		cw.logic->settings().attributeModifierArmorMaxBonus = cap;
		Object *victim = cw.unit("ArmorCapVictim", 'B', 150.0f, 150.0f);
		REQUIRE(victim != nullptr);
		REQUIRE(victim->addAttributeModifier("ArmorBuff90", -1));
		DamageInfo info;
		info.m_input.m_damageType = DAMAGE_SLASH;
		info.m_input.m_deathType = DEATH_NORMAL;
		info.m_input.m_amount = 100.0f;
		victim->attemptDamage(info);
		const float dealt = 1000.0f - cw.health(victim);
		cw.logic->destroyObject(victim);
		cw.frames(1);
		return dealt;
	};

	CHECK(hitWithCap(0.75f) == 25.0f); // retail 75% cap: 100 * (1 - 0.75) = 25
	CHECK(hitWithCap(0.50f) == 50.0f); // mod 50% cap: 100 * (1 - 0.50) = 50
	CHECK(hitWithCap(1.00f) == 10.0f); // ctor 100% cap: 100 * (1 - 0.90) = 10
}
