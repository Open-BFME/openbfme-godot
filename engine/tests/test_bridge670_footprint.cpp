// OpenBFME unit tests. GPL-3.0.
// Issue #670: an object with the wall flag (WALK_ON_TOP_OF_WALL) whose drawable has none of the wall meshes gets no footprint (RW 0x936CB7 .. 0x936CDA /
// BFME2 0x93034C .. 0x93036F; retail's rule asks for the RaisedWallMesh only, S-4840). Blue Mountain's two bridges name meshes their model lacks: their cells stay clear ground.

#include "doctest.h"

#include "CampaignTestUtil.h"
#include "LogicTestUtil.h"
#include "PathfindTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <memory>
#include <string>

using namespace pathtest;

namespace
{
class DeckObject : public TestObject
{
public:
	bool drawable = true;
	bool statusCannotWalk = false;
	PathfindWallGeometry walls;
	bool hasWallDrawable() const override { return drawable; }
	bool cannotWalkOn() const override { return statusCannotWalk; }
	const PathfindWallGeometry *getWallGeometry() const override { return walls.empty() ? nullptr : &walls; }
};

struct DeckWorld
{
	SyntheticTerrain terrain{ 40, 40 };
	TestWorld world;
	std::unique_ptr<Pathfinder> pf;
	DeckObject deck;
	DeckWorld()
	{
		deck.id = 70;
		deck.pos = { 205.0f, 205.0f, 0.0f };
		deck.structure = true;
		deck.kinds.insert(PK_WALK_ON_TOP_OF_WALL);
		deck.geometry.type = PATHFIND_GEOMETRY_BOX;
		deck.geometry.majorRadius = 60.0f;
		deck.geometry.minorRadius = 30.0f;
		world.objects[deck.id] = &deck;
		pf = std::make_unique<Pathfinder>(testConfig(), &world);
		pf->newMap(terrain);
	}
	PathfindCell &centre() { return *pf->getCell(LAYER_GROUND, 20, 20); }
	void blocked()
	{
		pf->addObjectToPathfindMap(deck);
		CHECK(centre().getType() == PathfindCell::CELL_OBSTACLE);
		CHECK(centre().getObstacleID() == deck.id);
	}
};
} // namespace

namespace
{
// a wall top away from the deck's cells
PathfindWallSurface farTop()
{
	PathfindWallSurface s;
	PathfindWallTriangle t;
	t.v[0] = { 300.0f, 300.0f, 60.0f };
	t.v[1] = { 350.0f, 300.0f, 60.0f };
	t.v[2] = { 350.0f, 350.0f, 60.0f };
	s.triangles = { t };
	s.loX = s.loY = 300.0f;
	s.hiX = s.hiY = 350.0f;
	s.height = 60.0f;
	return s;
}
} // namespace

TEST_CASE("bridge670: a walk-on object whose drawable has none of the wall meshes leaves the ground under it clear, in and out of the map")
{
	DeckWorld w;
	REQUIRE(w.centre().getType() == PathfindCell::CELL_CLEAR);
	w.pf->addObjectToPathfindMap(w.deck);
	CHECK(w.centre().getType() == PathfindCell::CELL_CLEAR);
	CHECK(w.centre().getObstacleID() == PATHFIND_INVALID_ID);
	w.pf->removeObjectFromPathfindMap(w.deck);
	CHECK(w.centre().getType() == PathfindCell::CELL_CLEAR);
}

TEST_CASE("bridge670: the footprint stays without a drawable, with CAN_NOT_WALK_ON, for a WALL_UPGRADE, without the KindOf and with a wall mesh")
{
	SUBCASE("no drawable") { DeckWorld w; w.deck.drawable = false; w.blocked(); }
	SUBCASE("the status CAN_NOT_WALK_ON") { DeckWorld w; w.deck.statusCannotWalk = true; w.blocked(); }
	SUBCASE("WALL_UPGRADE") { DeckWorld w; w.deck.kinds.insert(PK_WALL_UPGRADE); w.blocked(); }
	SUBCASE("no WALK_ON_TOP_OF_WALL") { DeckWorld w; w.deck.kinds.clear(); w.blocked(); }
	SUBCASE("a wall mesh away from the cell")
	{
		// a RaisedWallMesh keeps the footprint in retail too; a WallBoundsMesh or RampMesh alone does here (S-4840)
		DeckWorld w;
		w.deck.walls.raised.push_back(farTop());
		w.blocked();
	}
}

TEST_CASE("bridge670: an object stamped with its wall meshes gives its cells back when it leaves without them")
{
	DeckWorld w;
	w.deck.walls.raised.push_back(farTop());
	w.blocked();
	w.deck.walls = PathfindWallGeometry(); // another model state, without the meshes
	w.pf->removeObjectFromPathfindMap(w.deck);
	CHECK(w.centre().getType() == PathfindCell::CELL_CLEAR);
	CHECK(w.centre().getObstacleID() == PATHFIND_INVALID_ID);
	w.pf->addObjectToPathfindMap(w.deck); // and back in that state: no footprint
	CHECK(w.centre().getType() == PathfindCell::CELL_CLEAR);
}

TEST_CASE("bridge670: an object without wall meshes leaves a wall piece on the same ground as it is")
{
	DeckWorld w;
	DeckObject wall;
	wall.id = 71;
	wall.pos = w.deck.pos;
	wall.structure = true;
	wall.kinds.insert(PK_WALK_ON_TOP_OF_WALL);
	wall.geometry = w.deck.geometry;
	wall.walls.raised.push_back(farTop());
	w.world.objects[wall.id] = &wall;
	w.pf->addObjectToPathfindMap(wall);
	REQUIRE(w.centre().getObstacleID() == wall.id);
	const bool wallBit = w.centre().getBit17();
	w.pf->addObjectToPathfindMap(w.deck);
	w.pf->removeObjectFromPathfindMap(w.deck);
	CHECK(w.centre().getType() == PathfindCell::CELL_OBSTACLE);
	CHECK(w.centre().getObstacleID() == wall.id);
	CHECK(w.centre().getBit17() == wallBit);
}

TEST_CASE("bridge670 retail: on MAP GOOD Blue Mountain both bridges are clear ground and a hero walks over the second one")
{
	OPENBFME_REQUIRE_START(s);
	campaigntest::Mission m;
	m.load(*s, "map good blue mountain");
	m.step(2);
	Pathfinder &pf = m.game->ai().pathfinder();
	int bridges = 0;
	for (Object *o = m.logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getTemplate()->getName() != "BlueMoutainBridge")
		{
			continue;
		}
		++bridges;
		const PathfindCell *c = pf.getCell(LAYER_GROUND, o->getPosition());
		REQUIRE(c != nullptr);
		CHECK(c->getType() == PathfindCell::CELL_CLEAR);
		CHECK(c->getObstacleID() == PATHFIND_INVALID_ID);
	}
	CHECK(bridges == 2);
	Player *me = nullptr;
	for (int i = 0; i < m.logic().players().getPlayerCount() && !me; ++i)
	{
		Player *p = m.logic().players().getNthPlayer(i);
		me = p && p->getPlayerType() == PLAYER_HUMAN ? p : nullptr;
	}
	REQUIRE(me != nullptr);
	// 180 to either side of the bridge at (1955.9, 3328.4) along its axis
	const Coord3D from{ 1828.6f, 3455.7f, 0.0f }, to{ 2083.2f, 3201.1f, 0.0f };
	std::string error;
	Object *hero = m.game->createObject("ElvenGlorfindel", me->getPlayerIndex(), from, 0.0f, &error);
	REQUIRE_MESSAGE(hero, error);
	hero->getBodyModule()->setIndestructible(true);
	m.step(2);
	AIUpdateInterface *ai = hero->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	ai->aiMoveToPosition(to, CMD_FROM_PLAYER);
	float closest = 1.0e9f;
	const bool arrived = m.until(
		[&] {
			const float dx = hero->getPosition()->x - 1955.9f, dy = hero->getPosition()->y - 3328.4f;
			closest = std::min(closest, dx * dx + dy * dy);
			const float ex = hero->getPosition()->x - to.x, ey = hero->getPosition()->y - to.y;
			return ex * ex + ey * ey < 20.0f * 20.0f; // tolerance: a mover stops within its close-enough distance of the goal
		},
		600);
	CHECK(arrived);
	CHECK(closest < 60.0f * 60.0f); // tolerance: it went over the bridge (minor half width 60), not around it
}
