// OpenBFME unit tests: a wall top's rim in the pathfinder's zones. GPL-3.0.
//
// ClassifyWall makes a wall top's outer cells type 8 (RW 0x9367E6), which no locomotor may stand on. A zone's descriptor keeps three bits of its cell's type
// (RW 0x937B14, BFME2 0x9311AF: and 7), so the rim's zone joins the wall top's inside as CLEAR. The portal search (RW 0x6F5547) files a siege ladder's end
// waypoint under the zone of its cell: a ladder whose top lands on the rim leads onto the wall. The first test is synthetic; the second plays the ladder at
// Helm's Deep's "Deeping Wall Right" and SKIPs loudly without the installs.

#include "doctest.h"

#include "PathfindTestUtil.h"
#include "Siege1TestUtil.h"

#include "Common/SpecialPower.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/PortalModules.h"
#include "GameLogic/Module/SiegeModules.h"

#include <memory>
#include <string>
#include <vector>

using namespace pathtest;

namespace
{
class WallTopObject : public TestObject
{
public:
	PathfindWallGeometry walls;
	const PathfindWallGeometry *getWallGeometry() const override { return &walls; }
};

class WallUnit : public TestObject
{
public:
	bool canPathThroughGates() const override { return true; } // the template default (RW 0x74004B): bit 17 of a wall top does not block it
};

// 40 x 20 cells of flat ground; a wall top at z 60 over x 150 .. 250, y 90 .. 110, no ramp: cells 14 .. 25 x 8 .. 11, whose outer cells are the rim
struct RimWorld
{
	SyntheticTerrain terrain{ 40, 20 };
	TestWorld world;
	std::unique_ptr<WallTopObject> piece = std::make_unique<WallTopObject>();
	std::unique_ptr<WallUnit> unit = std::make_unique<WallUnit>();
	std::unique_ptr<Pathfinder> pf;
	RimWorld()
	{
		piece->id = 50;
		piece->pos = { 200.0f, 100.0f, 0.0f };
		piece->structure = true;
		piece->kinds.insert(PK_WALK_ON_TOP_OF_WALL);
		piece->geometry.type = PATHFIND_GEOMETRY_SPHERE;
		piece->geometry.majorRadius = 1.0f;
		PathfindWallTriangle a, b;
		a.v[0] = { 150.0f, 90.0f, 60.0f };
		a.v[1] = { 250.0f, 90.0f, 60.0f };
		a.v[2] = { 250.0f, 110.0f, 60.0f };
		b.v[0] = { 150.0f, 90.0f, 60.0f };
		b.v[1] = { 250.0f, 110.0f, 60.0f };
		b.v[2] = { 150.0f, 110.0f, 60.0f };
		PathfindWallSurface top;
		top.triangles = { a, b };
		top.loX = 150.0f;
		top.loY = 90.0f;
		top.hiX = 250.0f;
		top.hiY = 110.0f;
		top.height = 60.0f;
		piece->walls.walls.push_back(top);
		unit->id = 1;
		unit->pos = { 185.0f, 25.0f, 0.0f };
		unit->mobile = true;
		unit->geometry.type = PATHFIND_GEOMETRY_SPHERE;
		unit->geometry.majorRadius = 5.0f;
		world.objects[piece->id] = piece.get();
		world.objects[unit->id] = unit.get();
		pf = std::make_unique<Pathfinder>(testConfig(), &world);
		pf->newMap(terrain);
		pf->addObjectToPathfindMap(*piece);
		zones();
	}
	void zones() // the zone update every pathfinder tick starts with (RW 0x6F2364)
	{
		struct None : PathfindRequestHandler
		{
			void doPathfind(PathfindObjectID) override {}
		} none;
		pf->processPathfindQueue(none);
	}
	int waypoint(float x, float y, float z)
	{
		PathfindWaypoint w;
		w.pos = { x, y, z };
		w.type = PWAYPOINT_CLIMB;
		w.owner = piece->id;
		w.allowEnemies = true;
		return pf->createWaypoint(w);
	}
	const PathfindCell &cell(int x, int y) const { return *pf->cellAt(x, y); }
};

GameMessage moveOrder(const Player &p, const Coord3D &to)
{
	GameMessage m(MSG_DO_MOVETO, p.getPlayerIndex());
	m.appendLocationArgument(to);
	return m;
}

GameMessage deployOrder(const Player &p, const Object &wall)
{
	const SpecialPowerTemplate *t = TheSpecialPowerStore->findSpecialPowerTemplate("SpecialAbilitySiegeDeploy");
	REQUIRE(t);
	GameMessage m(MSG_DO_SPECIAL_POWER_AT_OBJECT, p.getPlayerIndex());
	m.appendIntegerArgument((int)t->getID());
	m.appendObjectIDArgument(wall.getID());
	m.appendIntegerArgument(0);
	m.appendObjectIDArgument(INVALID_ID);
	return m;
}
} // namespace

TEST_CASE("wall rim zone: the rim (type 8) joins the wall top's inside, not the ground; a portal that ends on the rim leads onto the wall")
{
	RimWorld w;
	const PathfindCell &rim = w.cell(18, 8), &inside = w.cell(18, 9), &ground = w.cell(18, 6);
	REQUIRE(rim.getType() == PathfindCell::CELL_WALL_EDGE);
	REQUIRE(inside.getType() == PathfindCell::CELL_CLEAR);
	REQUIRE(rim.getLayer() == LAYER_WALL_FIRST);
	REQUIRE(inside.getLayer() == LAYER_WALL_FIRST);
	CHECK(rim.getZone() != inside.getZone()); // two cells share a zone on all four type bits (RW 0x937FE5: test 0xf)
	const PathfindMovement mv = Pathfinder::makeMovement(w.unit.get(), groundLoco());
	const PathfindZoneManager &z = w.pf->zoneManager();
	for (bool terrainVariant : { false, true })
	{
		INFO("terrain variant " << terrainVariant);
		const zoneStorageType top = z.getEffectiveZone(mv, terrainVariant, inside.getZone());
		CHECK(z.getEffectiveZone(mv, terrainVariant, rim.getZone()) == top);
		CHECK(z.getEffectiveZone(mv, terrainVariant, ground.getZone()) != top);
	}
	CHECK(z.getTerrainZone(rim.getZone()) == z.getTerrainZone(inside.getZone()));

	// a ladder: from the ground cell (18, 5) to the rim cell (18, 8)
	const int foot = w.waypoint(185.0f, 55.0f, 0.0f), end = w.waypoint(185.0f, 85.0f, 60.0f);
	w.pf->addWaypointLink(foot, end);
	w.pf->addPortal(foot);
	w.pf->addWaypointLink(end, foot);
	w.pf->addPortal(end);
	const zoneStorageType zGround = z.getEffectiveZone(mv, true, ground.getZone()), zTop = z.getEffectiveZone(mv, true, inside.getZone());
	CHECK(w.pf->portalPathExists(w.unit.get(), groundLoco(), zGround, zTop));
	CHECK(w.pf->portalPathExists(w.unit.get(), groundLoco(), zTop, zGround));
	Coord3D from = w.unit->pos, to{ 225.0f, 105.0f, 60.0f };
	bool partial = true;
	std::unique_ptr<Path> p(w.pf->findPath(w.unit.get(), groundLoco(), &from, &to, &partial));
	REQUIRE(p);
	CHECK_FALSE(partial);
	CHECK(p->getLastNode()->getPosition()->x == 225.0f);
	CHECK(p->getLastNode()->getPosition()->y == 105.0f);
	CHECK(p->getLastNode()->getLayer() == LAYER_WALL_FIRST);
	// the rim itself still refuses every locomotor (RW 0xDA2464)
	const Coord3D onRim{ 185.0f, 85.0f, 60.0f };
	CHECK_FALSE(w.pf->validMovementPosition(w.unit.get(), groundLoco(), LAYER_WALL_FIRST, &onRim));
}

TEST_CASE("wall rim zone retail: a horde climbs the ladder at Helm's Deep's Deeping Wall Right, whose top lands on the rim, stands on the wall and comes down inside")
{
	OPENBFME_REQUIRE_START(s);
	siege1test::FortressGame g(*s, "maps/map wor helms deep/map wor helms deep.map", false);
	g.frames(5); // the docks read their wall's bones on their first update (RW 0x85D216)
	Player *me = g.ofFaction("FactionMordor");
	REQUIRE(me);
	g.game->shroud().revealMapForPlayerPermanently(me->getPlayerIndex());
	Object *wall = g.named("Deeping Wall Right");
	REQUIRE(wall);
	SiegeDockingBehavior *dock = SiegeDockingBehavior::of(*wall);
	REQUIRE(dock);
	// the wall's first SIEGELADDER bone (dock type 1)
	const SiegeDockingBehavior::Entry *found = nullptr;
	for (const SiegeDockingBehavior::Entry &e : dock->entries())
	{
		if (!found && e.type == 1)
		{
			found = &e;
		}
	}
	REQUIRE(found);
	const Coord3D at = found->position, dir = found->direction; // dir points into the fortress
	auto along = [&](float d, float side) { return Coord3D{ at.x + dir.x * d - dir.y * side, at.y + dir.y * d + dir.x * side, 0.0f }; };
	std::string error;
	Object *ladder = g.game->createObject("IsengardSiegeLadder", me->getPlayerIndex(), along(-250.0f, 0.0f), 0.0f, &error);
	REQUIRE_MESSAGE(ladder, error);
	Object *horde = g.game->createObject("IsengardFighterHorde", me->getPlayerIndex(), along(-350.0f, 60.0f), 0.0f, &error);
	REQUIRE_MESSAGE(horde, error);
	g.frames(5);
	const ObjectID hordeId = horde->getID();
	auto order = [&](ObjectID who, const GameMessage &m) {
		me->selection() = { who };
		g.game->dispatch().dispatch(m);
	};
	// the members on a wall top's layer and on the ground inside the wall
	auto count = [&](int &members, int &onWall, int &inside) {
		members = onWall = inside = 0;
		Object *h = g.game->logic().findObjectByID(hordeId);
		REQUIRE(h);
		for (Object *o = g.game->logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getContainedBy() != h || !o->getAIUpdateInterface())
			{
				continue;
			}
			++members;
			const int layer = (int)o->getAIUpdateInterface()->adapter().getLayer();
			const Coord3D &p = *o->getPosition();
			const float depth = (p.x - at.x) * dir.x + (p.y - at.y) * dir.y;
			onWall += layer >= (int)LAYER_WALL_FIRST && layer <= (int)LAYER_WALL_LAST ? 1 : 0;
			inside += layer == (int)LAYER_GROUND && depth > 100.0f ? 1 : 0;
		}
	};

	order(ladder->getID(), deployOrder(*me, *wall));
	SiegeDeploySpecialPower *deploy = SiegeDeploySpecialPower::of(*ladder);
	REQUIRE(deploy);
	for (int f = 0; f < 300 && !deploy->isDeployed(); ++f)
	{
		g.frames(1);
	}
	REQUIRE(deploy->isDeployed());
	// this ladder is the case: the waypoint at its top is on a rim cell
	Pathfinder &pf = g.game->ai().pathfinder();
	const DynamicPortalBehaviour *portal = DynamicPortalBehaviour::of(*ladder);
	REQUIRE(portal);
	const auto &ids = portal->waypointIds();
	REQUIRE(ids.size() == 6);
	const PathfindWaypoint *top = pf.findWaypoint(ids[3]); // the ladder's Link From:0 To:3
	REQUIRE(top);
	REQUIRE(top->hasCell);
	// pin: PATHFIND-RECT-SEARCH-UNITS (RW 0x6F1A31): buildActualPath no longer steps back out of a pinched cell, so the ladder docks on its pinched wall-front
	// cell (193, 286) instead of one cell south, moving its top waypoint one cell deeper onto the wall top ((192, 290) CLEAR; the adjacent south rim cell
	// (192, 289) remains CELL_WALL_EDGE). The synthetic test above still exercises a portal landing directly on CELL_WALL_EDGE.
	CHECK(pf.cellAt(top->cell.x, top->cell.y)->getType() == PathfindCell::CELL_CLEAR);
	CHECK(pf.cellAt(top->cell.x, top->cell.y - 1)->getType() == PathfindCell::CELL_WALL_EDGE);

	int members = 0, onWall = 0, inside = 0;
	const Coord3D wallTop{ at.x + dir.x * 70.0f, at.y + dir.y * 70.0f, at.z };
	order(hordeId, moveOrder(*me, wallTop));
	g.frames(150);
	count(members, onWall, inside);
	CHECK(members == 15);
	// pin: PATHFIND-RECT-SEARCH-UNITS (RW 0x6F74D0 / 0x6F17BA): with the horde's ground-locomotor rectangle shifted to (2045, 2945) on the wall top, 14 members
	// climb before arrival and the 15th straggler's explicit-goal detour hits findSimplePath's retail 200-cell cap (RW 0x6F76BD); all 15 cross over on the next order below.
	// pin: accuracy/construction-dozer-action: a castle makes its parts with the plots' own function, RW 0x858701 / BFME2 0x85569D, whose draws at the game start shift the random stream, so the 15th man takes another line
	// and is on the wall in time too; with only that switched back he is late again: 14 -> 15
	// pin: accuracy/attack-approach-move-ability: a member keeps its detour path (RW 0x66CC8C..0x66CCD0) instead of asking for a new one every frame: the 15th gets up in time too (14 before)
	CHECK(onWall == 15);
	order(hordeId, moveOrder(*me, along(250.0f, 0.0f)));
	g.frames(150);
	count(members, onWall, inside);
	CHECK(members == 15);
	CHECK(inside == 15);
}
