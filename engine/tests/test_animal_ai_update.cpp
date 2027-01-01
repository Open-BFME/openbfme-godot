// OpenBFME unit tests. GPL-3.0.
// AnimalAIUpdate (#630): the flee order (aiFleeFromObject RW 0x881FF3 -> RW 0x66491A, state 20), its use by the enemy scan of update (RW 0x882058:
// FleeDistance in the safe path's radius, the same enemy not run from twice), the ground layer check with the way back to the origin (RW 0x881FCC), and the
// snapshot. The scan's gate and filters are PORT-7's (test_port_7.cpp). Synthetic data only.

#include "doctest.h"

#include "MoveTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Module/AmbientAIUpdate.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace movetest;

namespace
{
const char kObjects[] =
	"ChildObject Shy Walker\n"
	"  Behavior = AnimalAIUpdate ModuleTag_AI\n"
	"    WanderPercentage = 101\n"
	"    FleeRange = 60\n"
	"    FleeDistance = 90\n"
	"    UpdateTimer = 1\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_PANIC\n"
	"    Speed = 30\n"
	"  End\n"
	"End\n"
	"ChildObject Rover Walker\n"
	"  Behavior = AnimalAIUpdate ModuleTag_AI\n"
	"    WanderPercentage = 101\n"
	"    MaxWanderDistance = 50\n"
	"    MaxWanderRadius = 200\n"
	"    UpdateTimer = 0\n"
	"  End\n"
	"End\n"
	"Object Walkway\n"
	"  KindOf = STRUCTURE IMMOBILE WALK_ON_TOP_OF_WALL\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryMinorRadius = 5\n"
	"  GeometryHeight = 20\n"
	"End\n";

// a flat walkway above the ground over (200, 150) .. (360, 310)
class WalkwaySource : public PathfindWallMeshSource
{
public:
	float height = 60.0f;
	bool wallGeometry(const Object &obj, PathfindWallGeometry &out) override
	{
		if (!obj.getTemplate() || obj.getTemplate()->getName() != "Walkway")
		{
			return false;
		}
		PathfindWallSurface s;
		PathfindWallTriangle a, b;
		a.v[0] = { 200.0f, 150.0f, height };
		a.v[1] = { 360.0f, 150.0f, height };
		a.v[2] = { 360.0f, 310.0f, height };
		b.v[0] = { 200.0f, 150.0f, height };
		b.v[1] = { 360.0f, 310.0f, height };
		b.v[2] = { 200.0f, 310.0f, height };
		s.triangles = { a, b };
		s.loX = 200.0f;
		s.loY = 150.0f;
		s.hiX = 360.0f;
		s.hiY = 310.0f;
		s.height = height;
		out = PathfindWallGeometry();
		out.raised.push_back(s);
		return true;
	}
};

struct AnimalWorld : MoveWorld
{
	WalkwaySource walls;
	explicit AnimalWorld(float walkwayHeight = 60.0f) : MoveWorld(100, 100, kObjects)
	{
		walls.height = walkwayHeight;
		ai->setWallMeshes(&walls);
		buildMap();
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f); // the terrain's extent, which buildMap does not set
		logic->settings().repulsedDistance = 120.0f;                // the Walker has no VisionRange: the safe radius is 120
	}
	static float distance(const Object *a, const Object *b)
	{
		return SimMath::length2d(a->getPosition()->x - b->getPosition()->x, a->getPosition()->y - b->getPosition()->y);
	}
};
} // namespace

TEST_CASE("AnimalAIUpdate: aiFleeFromObject clears the machine and runs state 20 from the object, then 21, then idle (RW 0x66491A)")
{
	AnimalWorld w;
	Object *u = w.spawn("Walker", 500.0f, 500.0f);
	Object *s = w.spawn("Walker", 540.0f, 500.0f, 0.0f, w.teamOf("Bob"));
	AIUpdateInterface *ai = w.aiOf(u);
	ai->aiMoveToPosition(Coord3D{ 800.0f, 500.0f, 0.0f }, CMD_FROM_PLAYER);
	ai->aiFleeFromObject(s, CMD_FROM_SCRIPT);
	CHECK(ai->currentStateId() == (unsigned)AI_PANIC);
	CHECK(ai->stateMachine().goalObject() == s);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	CHECK(ai->unportedCommands().empty());
	bool cowered = false;
	int frames = 0;
	while (!ai->isIdle() && frames < 300)
	{
		w.frames(1);
		cowered = cowered || ai->currentStateId() == (unsigned)AI_PANIC_COWER;
		++frames;
	}
	CHECK(frames < 300); // tolerance: a bound, the run ends by itself
	CHECK(cowered);
	CHECK(AnimalWorld::distance(u, s) > 110.0f); // tolerance: the safe cell lies beyond the radius 120, a cell's half diagonal of slack
}

TEST_CASE("AnimalAIUpdate: the scan's flee widens one safe path by FleeDistance (RW 0x8824A0 / 0x668F87 / 0x668FD1) and is not ordered again while it runs (RW 0x8823B7)")
{
	AnimalWorld w;
	Object *animal = w.spawn("Shy", 500.0f, 500.0f);
	Object *enemy = w.spawn("Walker", 530.0f, 500.0f, 0.0f, w.teamOf("Bob"));
	AIUpdateInterface *ai = w.aiOf(animal);
	CHECK(ai->safePathRadius() == 120.0f);
	while (ai->currentStateId() != (unsigned)AI_PANIC && w.logic->getFrame() < 5u)
	{
		w.frames(1);
	}
	REQUIRE(ai->currentStateId() == (unsigned)AI_PANIC);
	CHECK(ai->stateMachine().goalObject() == enemy);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	CHECK(ai->curLocomotorSet() == (int)LOCOMOTORSET_PANIC);
	// the scan of every frame finds the same enemy in range, but orders nothing: the extra radius stays spent
	for (int i = 0; i < 3; ++i)
	{
		w.frames(1);
	}
	REQUIRE(ai->currentStateId() == (unsigned)AI_PANIC);
	REQUIRE(AnimalWorld::distance(animal, enemy) < 60.0f); // tolerance: still inside FleeRange, where the scan sees the enemy
	CHECK(ai->safePathRadius() == 120.0f);
	// the path leads out of 120 + 90
	Path *path = ai->mover().path();
	REQUIRE(path);
	const Coord3D end = *path->getLastNode()->getPosition();
	CHECK(SimMath::length2d(end.x - 530.0f, end.y - 500.0f) > 200.0f); // tolerance: 210 less a cell's half diagonal
}

TEST_CASE("AnimalAIUpdate: off the ground layer it goes back to its origin and neither scans nor wanders until it is nearer than 5 (RW 0x882102 .. 0x88227E)")
{
	AnimalWorld w;
	Object *piece = w.spawn("Walkway", 55.0f, 55.0f);
	w.ai->addObjectToPathfindMap(*piece);
	Object *animal = w.spawn("Shy", 700.0f, 700.0f);
	AIUpdateInterface *ai = w.aiOf(animal);
	w.frames(1); // the origin is (700, 700)
	REQUIRE(w.ai->pathfinder().getLayerAt(ai->adapter(), Coord3D{ 280.0f, 230.0f, 60.0f }) == LAYER_TOP);
	const Coord3D top{ 280.0f, 230.0f, 60.0f }, away{ 600.0f, 700.0f, 0.0f }, home{ 704.0f, 700.0f, 0.0f };
	animal->setPosition(&top);
	ai->setLayer(LAYER_TOP);
	// its first wander order has a path already (nothing waits for a path in frames 0 and 1, RW 0x667F94); the march ends, or its last step would put it back there
	ai->aiIdle(CMD_FROM_AI);
	w.frames(1);
	CHECK(ai->currentStateId() == (unsigned)AI_MOVE_TO);
	CHECK(ai->lastCommandSource() == CMD_FROM_AI);
	CHECK(ai->stateMachine().goalPosition().x == 700.0f);
	CHECK(ai->stateMachine().goalPosition().y == 700.0f);
	// on the ground, 100 from the origin, an enemy beside it: no flee yet
	animal->setPosition(&away);
	ai->setLayer(LAYER_GROUND);
	ai->aiIdle(CMD_FROM_AI);
	w.spawn("Walker", 625.0f, 700.0f, 0.0f, w.teamOf("Bob"));
	w.frames(2);
	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	// 4 from the origin: the scan is back
	animal->setPosition(&home);
	w.spawn("Walker", 729.0f, 700.0f, 0.0f, w.teamOf("Bob"));
	w.frames(1);
	CHECK(ai->currentStateId() == (unsigned)AI_PANIC);
}

TEST_CASE("AnimalAIUpdate: a wander goal off the ground layer is not ordered (RW 0x882A72)")
{
	AnimalWorld w(15.0f); // low enough (below 25) for a goal at z 0 to be on the walkway
	Object *piece = w.spawn("Walkway", 55.0f, 55.0f);
	w.ai->addObjectToPathfindMap(*piece);
	const Coord3D beside{ 180.0f, 230.0f, 0.0f };
	Object *animal = w.spawn("Rover", beside.x, beside.y);
	AIUpdateInterface *ai = w.aiOf(animal);
	Pathfinder &pf = w.ai->pathfinder();
	REQUIRE(pf.getLayerAt(ai->adapter(), beside) == LAYER_GROUND);
	REQUIRE(pf.getLayerAt(ai->adapter(), Coord3D{ 240.0f, 230.0f, 0.0f }) == LAYER_TOP);
	int ordered = 0, refused = 0, offGround = 0;
	for (int i = 0; i < 60; ++i)
	{
		ai->aiIdle(CMD_FROM_AI);
		animal->setPosition(&beside);
		w.frames(1); // every idle frame rolls a goal (WanderPercentage 101)
		if (ai->currentStateId() == (unsigned)AI_IDLE)
		{
			++refused;
			continue;
		}
		++ordered;
		const Coord3D goal = ai->stateMachine().goalPosition();
		offGround += pf.getLayerAt(ai->adapter(), Coord3D{ goal.x, goal.y, 0.0f }) != LAYER_GROUND;
	}
	MESSAGE("ordered " << ordered << ", refused " << refused);
	CHECK(refused == 43); // measured with this seed
	CHECK(ordered == 17);
	CHECK(offGround == 0);
}

TEST_CASE("AnimalAIUpdate: the enemy it runs from survives the snapshot; a version 1 block (before the flee) loads without one")
{
	AnimalWorld w;
	Object *animal = w.spawn("Shy", 500.0f, 500.0f);
	w.spawn("Walker", 530.0f, 500.0f, 0.0f, w.teamOf("Bob"));
	AIUpdateInterface *ai = w.aiOf(animal);
	w.frames(5);
	REQUIRE(ai->currentStateId() == (unsigned)AI_PANIC);
	const auto hashOf = [](const AIUpdateInterface &a) {
		StateHasher h;
		a.crc(h);
		return h.value();
	};
	const std::uint32_t hash = hashOf(*ai);
	XferSave now;
	ai->xferAIStateBody(now);

	// the base's fields, then the version 1 fields: the origin
	XferSave old;
	ai->AIUpdateInterface::xferAIStateBody(old);
	XferVersion one{ 1, 1 };
	old.xferVersion(one);
	bool processed = true;
	old.xferBool(&processed);
	Coord3D origin{ 500.0f, 500.0f, 0.0f };
	AIXfer::coord(old, origin);
	XferLoad loadOld(old.data());
	ai->xferAIStateBody(loadOld);
	CHECK(loadOld.atEnd());
	CHECK(hashOf(*ai) != hash); // the enemy is gone

	XferLoad loadNow(now.data());
	ai->xferAIStateBody(loadNow);
	CHECK(loadNow.atEnd());
	CHECK(hashOf(*ai) == hash);
}
