// OpenBFME unit tests: AIUpdateInterface on live objects (lane MOVE-1). Synthetic terrain and templates; the expected kinematics are computed by an independent
// float32 transcription of RotWK's moveForward (RW 0x5E586F, spec horde-and-movement.md 2.13) with the LocomotorSet speed of the object, the expected
// path facts by hand.

#include "doctest.h"
#include "IniTestUtil.h"
#include "MoveTestUtil.h"
#include "Common/ModEngineFeatures.h"
#include "GameLogic/Module/AmbientAIUpdate.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/CollisionManager.h"

#include <algorithm>
#include <cstdio>
#include <set>

using namespace movetest;

namespace
{
// independent transcription of moveForward for a unit on a straight two node path (spec 2.13): returns the position and speed per frame
struct RefStep
{
	float pos;
	float speed;
};

std::vector<RefStep> referenceRun(float start, float end, float maxSpeed, int accelFrames, int brakeFrames, int frames)
{
	std::vector<RefStep> out;
	float pos = start, c = 0.0f;
	const float a = maxSpeed / (float)accelFrames, b = maxSpeed / (float)brakeFrames, m = 0.0f;
	bool braking = false;
	for (int f = 0; f < frames; ++f)
	{
		// doLocomotor hands the locomotor the path length left from the point ONE STEP AHEAD (RW 0x669932: remainingDistanceFrom(computePointAhead(speed)))
		const float onPath = end - std::min(pos + c, end);
		const float desired = maxSpeed;
		float slow = 0.0f;
		if (c > m)
		{
			slow = ((c - m) / b + 1.0f) * ((c - m) * 0.5f + m) * 1.05f;
		}
		if (slow * 3.0f < onPath)
		{
			braking = false;
		}
		float target = desired;
		if (desired < c - b)
		{
			target = std::max(c - b, b);
		}
		if (onPath < slow)
		{
			braking = true;
			target = std::max(c - b, b);
		}
		if (target > c && !braking)
		{
			c += a;
		}
		if (target < c)
		{
			c = std::max(c - b, target);
		}
		pos = std::min(pos + c, end);
		out.push_back(RefStep{ pos, c });
	}
	return out;
}
} // namespace

TEST_CASE("move: a walker follows a straight path with the locomotor's own kinematics (11 units a frame, 3 frames to speed, braking at the end)")
{
	MoveWorld mw;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	REQUIRE(ai != nullptr);
	REQUIRE(ai->curLocomotor() != nullptr);
	CHECK(ai->locomotorSetSpeed() == 55.0f);                 // LocomotorSet Speed is a raw distance per second (RW ai+0x1F8)
	CHECK(ai->curLocomotor()->getMaxSpeedForCondition(ai->locomotorHost()) == doctest::Approx(11.0f)); // x0.2: 11 a frame
	// lane OFFMAP-1: RotWK's idle state (RW 0x745A64) does not snap a fresh unit onto its cell as ZH's did (frame <= 1), so the test puts the walker on
	// its cell position itself (the pathfinder's snap, the position its path nodes use): the run below is the locomotor's straight-line kinematics
	Coord3D onCell{ 105.0f, 105.0f, 0.0f };
	ai->world().pathfinder().snapPosition(ai->adapter(), &onCell);
	onCell.z = u->getPosition()->z;
	u->setPosition(&onCell);
	mw.frames(2);
	CHECK(ai->isIdle());
	const Coord3D start = *u->getPosition();
	CHECK(start.x == onCell.x);
	CHECK(start.y == onCell.y);
	const Coord3D dest{ 505.0f, start.y, 0.0f };
	ai->aiMoveToPosition(dest, CMD_FROM_PLAYER);
	CHECK(ai->currentStateId() == (unsigned)AI_MOVE_TO);
	CHECK_FALSE(ai->isIdle());
	CHECK(ai->isMoving());
	// frame 1 only queues and builds the path; run until the path exists and read its end
	const Path *path = nullptr;
	int frame = 0;
	std::vector<Coord3D> trace;
	std::vector<float> speeds;
	for (; frame < 80; ++frame)
	{
		mw.frames(1);
		trace.push_back(*u->getPosition());
		speeds.push_back(ai->curLocomotor()->speed());
		if (!path && ai->mover().path())
		{
			path = ai->mover().path();
			CHECK(path->nodeCount() >= 2);
		}
		if (ai->isIdle())
		{
			break;
		}
	}
	REQUIRE(frame < 80);
	// the first frames: accelerate in three frames (510 ms -> 3 frames; 11 / 3 a frame)
	CHECK(speeds[0] == doctest::Approx(11.0f / 3.0f).epsilon(1e-5));
	CHECK(speeds[1] == doctest::Approx(22.0f / 3.0f).epsilon(1e-5));
	CHECK(speeds[2] == doctest::Approx(11.0f).epsilon(1e-5));
	CHECK(speeds[3] == doctest::Approx(11.0f).epsilon(1e-5));
	// the whole run matches the independent transcription frame by frame
	const float end = trace.back().x;
	const std::vector<RefStep> ref = referenceRun(start.x, end, 11.0f, 3, 3, (int)trace.size());
	for (size_t i = 0; i < trace.size(); ++i)
	{
		INFO("frame " << i);
		CHECK(trace[i].x == doctest::Approx(ref[i].pos).epsilon(1e-4));
		CHECK(trace[i].y == doctest::Approx(start.y).epsilon(1e-4)); // a straight path
	}
	// arrival: within the locomotor's CloseEnoughDist of the end of the path, MOVING cleared, the machine back in idle
	CHECK(std::fabs(trace.back().x - end) < 1.0f);
	CHECK(end > dest.x - 10.0f);
	CHECK(end < dest.x + 10.0f); // the goal was adjusted to the footprint's cell grid (PATH-1)
	CHECK(ai->currentStateId() == (unsigned)AI_IDLE);
	CHECK_FALSE(u->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
	CHECK_FALSE(ai->isMoving());
	// and it stays where it is
	mw.frames(5);
	CHECK(u->getPosition()->x == trace.back().x);
}

TEST_CASE("move: the MOVING model condition is on while the walker walks and off when it arrives")
{
	MoveWorld mw;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	mw.frames(2);
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	CHECK_FALSE(u->testModelCondition(moving));
	ai->aiMoveToPosition(Coord3D{ 305.0f, 105.0f, 0.0f }, CMD_FROM_PLAYER);
	mw.frames(4);
	CHECK(u->testModelCondition(moving));
	mw.frames(40);
	CHECK(ai->isIdle());
	CHECK_FALSE(u->testModelCondition(moving));
}

TEST_CASE("move: a walker goes round a structure and never enters its footprint")
{
	MoveWorld mw;
	Object *block = mw.spawn("Block", 305.0f, 105.0f); // BOX 40 x 40: the footprint covers x 265..345, y 65..145
	(void)block;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	mw.frames(2);
	ai->aiMoveToPosition(Coord3D{ 505.0f, 105.0f, 0.0f }, CMD_FROM_PLAYER);
	float maxDeviation = 0.0f;
	bool inside = false;
	int arrivedAt = -1;
	for (int f = 0; f < 200; ++f)
	{
		mw.frames(1);
		const Coord3D &p = *u->getPosition();
		if (p.x > 265.0f && p.x < 345.0f && p.y > 65.0f && p.y < 145.0f)
		{
			inside = true;
		}
		maxDeviation = std::max(maxDeviation, std::fabs(p.y - 105.0f));
		if (ai->isIdle() && arrivedAt < 0)
		{
			arrivedAt = f;
			break;
		}
	}
	CHECK_FALSE(inside);
	CHECK(arrivedAt > 0);
	CHECK(maxDeviation > 20.0f); // the path really bends round the block
	CHECK(dist2d(*u->getPosition(), Coord3D{ 505.0f, 105.0f, 0.0f }) < 12.0f);
}

TEST_CASE("move: an idle order stops a walking unit within a frame (ZH AIIdleState sets the locomotor goal none)")
{
	MoveWorld mw;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	mw.frames(2);
	ai->aiMoveToPosition(Coord3D{ 505.0f, 105.0f, 0.0f }, CMD_FROM_PLAYER);
	mw.frames(8);
	const float x0 = u->getPosition()->x;
	CHECK(x0 > 140.0f);
	ai->aiIdle(CMD_FROM_PLAYER);
	CHECK(ai->isIdle());
	mw.frames(2);
	const float x1 = u->getPosition()->x;
	mw.frames(5);
	CHECK(u->getPosition()->x == x1);
	CHECK_FALSE(ai->isMoving());
	CHECK(x1 < 505.0f);
}

TEST_CASE("MODS-3: patch-202.hold-ground-keeps-move: Hold Ground keeps a walking unit's move (Patch 2.02 9.8.6); retail idles it (RW 0x86216B)")
{
	struct Restore
	{
		StanceTemplateStore *saved = TheStanceTemplateStore;
		~Restore()
		{
			TheStanceTemplateStore = saved;
			ModEngineFeatures::reset();
		}
	};
	for (const bool patch202 : { false, true })
	{
		CAPTURE(patch202);
		Restore restore;
		initest::Fixture ini;
		StanceTemplateStore store;
		store.registerBlock(ini.env.blocks);
		TheStanceTemplateStore = &store; // the block's parser fills TheStanceTemplateStore (as test_integ1_stances.cpp's StanceFixture)
		const std::string loadError = initest::loadError(ini.env, "stances.ini", "StanceTemplate SyntheticStances\nEnd\n");
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		std::string error;
		if (patch202)
		{
			REQUIRE_MESSAGE(ModEngineFeatures::activate({ "fc32e4c4142b5c607b90972eaf448400" }, &error), error);
		}
		CHECK(ModEngineFeatures::has(ModEngineFeature::Patch202HoldGroundKeepsMove) == patch202);

		MoveWorld mw;
		mw.buildMap();
		Object *u = mw.spawn("Walker", 105.0f, 105.0f);
		AIUpdateInterface *ai = mw.aiOf(u);
		REQUIRE(ai != nullptr);
		StancesBehaviorModuleData data;
		data.m_stanceTemplate = "SyntheticStances";
		StancesBehavior stance(u, &data);
		mw.frames(2);
		ai->aiMoveToPosition(Coord3D{ 505.0f, 105.0f, 0.0f }, CMD_FROM_PLAYER);
		mw.frames(8);
		REQUIRE(ai->isMoving());
		REQUIRE_FALSE(ai->mover().isWaitingForPath());
		CHECK(stance.setStance(STANCE_HOLD_GROUND, "test:walking"));
		CHECK(ai->isIdle() == !patch202); // retail: the idle order (RW 0x86216B); 2.02: the AI is not idle, so .stancem skips it
		mw.frames(5);
		CHECK(ai->isMoving() == patch202);

		// an idle unit: both idle it (2.02's test passes: idle and not waiting for a path)
		ai->aiIdle(CMD_FROM_PLAYER);
		mw.frames(2);
		CHECK(stance.setStance(STANCE_BATTLE, "test:idle"));
		CHECK(stance.setStance(STANCE_HOLD_GROUND, "test:idle"));
		CHECK(ai->isIdle());
		CHECK_FALSE(ai->isMoving());

		// an idle unit whose path request is still queued (AI + 0x3B1, the .stancem's first test): 2.02 leaves it alone, retail idles it. The idle
		// order is the player's (aiIdle sets AI + 0x48), so the command source tells whether it was given
		CHECK(stance.setStance(STANCE_BATTLE, "test:waiting"));
		ai->aiIdle(CMD_FROM_AI);
		ai->mover().requestPath(Coord3D{ 505.0f, 505.0f, 0.0f }, true);
		REQUIRE(ai->isIdle());
		REQUIRE(ai->mover().isWaitingForPath());
		REQUIRE(ai->lastCommandSource() == CMD_FROM_AI);
		CHECK(stance.setStance(STANCE_HOLD_GROUND, "test:waiting"));
		CHECK(ai->lastCommandSource() == (patch202 ? CMD_FROM_AI : CMD_FROM_PLAYER));
	}
}

TEST_CASE("move: a new move order replaces the running one")
{
	MoveWorld mw;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 505.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	mw.frames(2);
	ai->aiMoveToPosition(Coord3D{ 505.0f, 505.0f, 0.0f }, CMD_FROM_PLAYER);
	mw.frames(10);
	ai->aiMoveToPosition(Coord3D{ 105.0f, 905.0f, 0.0f }, CMD_FROM_PLAYER);
	mw.frames(120);
	CHECK(ai->isIdle());
	CHECK(dist2d(*u->getPosition(), Coord3D{ 105.0f, 905.0f, 0.0f }) < 12.0f);
}

TEST_CASE("move: the object's template without a LocomotorSet entry for the set asked for says no, never a silent default")
{
	MoveWorld mw;
	mw.buildMap();
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	AIUpdateInterface *ai = mw.aiOf(u);
	CHECK(ai->chooseLocomotorSet(LOCOMOTORSET_NORMAL));
	CHECK_FALSE(ai->chooseLocomotorSet(LOCOMOTORSET_PANIC));
	CHECK(ai->curLocomotorSet() == LOCOMOTORSET_NORMAL);
}

TEST_CASE("move: a unit's movement data is read once per template, parse errors are kept")
{
	MoveWorld mw;
	Object *u = mw.spawn("Walker", 105.0f, 105.0f);
	const ObjectMovementInfo &info = mw.aiOf(u)->movementInfo();
	CHECK(info.hasAIModule);
	CHECK(info.geometry.type == PATHFIND_GEOMETRY_CYLINDER);
	CHECK(info.geometry.majorRadius == 8.0f);
	CHECK(info.locomotorSets.slots().size() == 1);
	CHECK(info.errors.empty());
	CHECK(&mw.ai->movementInfo(*u->getTemplate()) == &info);
	CHECK(mw.ai->movementErrors().empty());
}

TEST_CASE("move: fifty units ordered at once are pathed within the per-tick cell budget and all arrive")
{
	MoveWorld mw(120, 120);
	mw.buildMap();
	const int alice = mw.playerIndex("Alice");
	std::vector<Object *> us;
	for (int i = 0; i < 50; ++i)
	{
		us.push_back(mw.spawn("Walker", 105.0f + 25.0f * (float)(i % 10), 105.0f + 25.0f * (float)(i / 10)));
	}
	mw.frames(30); // the first 25 frames of a game have a hundred times the budget (RW 0x6F2364)
	mw.select(alice, us);
	mw.moveTo(alice, 905.0f, 905.0f);
	const int budget = mw.config.pathfind.cellsPerFrame;
	size_t arrived = 0;
	int f = 0;
	for (; f < 400 && arrived < us.size(); ++f)
	{
		mw.frames(1);
		arrived = 0;
		for (Object *u : us)
		{
			arrived += mw.aiOf(u)->isIdle() && f > 3 ? 1 : 0;
		}
	}
	INFO("worst tick: " << mw.ai->peakTickCells() << " cells, budget " << budget << ", peak queue " << mw.ai->peakQueued() << ", frames " << f);
	CHECK(mw.ai->peakQueued() >= 25); // the order really queued the paths (one request per unit that did not just path)
	CHECK(mw.ai->peakTickCells() > 0);
	// the counter is reset at the start of each engine tick (RW 0x6F2364); a path that starts below the budget may run to its own limit
	CHECK(mw.ai->peakTickCells() < budget + mw.config.pathfind.findPathLimit);
	CHECK(mw.ai->pathfinder().queuedRequests() == 0);
	CHECK(arrived == us.size());
	for (size_t i = 0; i < us.size(); ++i)
	{
		CHECK(dist2d(*us[i]->getPosition(), Coord3D{ 905.0f, 905.0f, 0.0f }) < 200.0f);
	}
}

TEST_CASE("move: a game with a walker, a horde and a group order reports every stop of the lane (S-220 .. S-224), and nothing else of the S-22x range")
{
	MoveWorld mw;
	mw.buildMap();
	Object *w = mw.spawn("Walker", 105.0f, 105.0f);
	Object *h = mw.spawn("Horde", 305.0f, 305.0f);
	mw.frames(2);
	const int alice = mw.playerIndex("Alice");
	mw.select(alice, { w, h });
	mw.moveTo(alice, 605.0f, 605.0f);
	mw.frames(10);
	mw.moveTo(alice, 505.0f, 605.0f, MSG_DO_FORCEMOVETO); // lane MOVE-3: MSG_DO_MOVETO is the group manager's move order (S-1831), the force move the ZH group move (S-223)
	mw.frames(2);
	const std::vector<std::string> raised = mw.ai->stops();
	const std::vector<std::string> all = AIWorld::allStops();
	REQUIRE(all.size() == 10); // lane EXIT-1 added the horde member update's S-1751 (its members run RW 0x66C748 here), lane MOVE-3 the move order's S-1831
	std::set<std::string> ids;
	for (const std::string &line : all)
	{
		INFO("stop: " << line.substr(0, 60));
		CHECK(std::find(raised.begin(), raised.end(), line) != raised.end());
		ids.insert(line.substr(0, 5));
	}
	CHECK(ids == std::set<std::string>{ "S-175", "S-183", "S-220", "S-221", "S-222", "S-223", "S-224" });
	for (const std::string &line : raised)
	{
		if (line.rfind("S-22", 0) == 0)
		{
			INFO("an S-22x line the lane does not list: " << line.substr(0, 80));
			CHECK(std::find(all.begin(), all.end(), line) != all.end());
		}
	}
}

TEST_CASE("move: the collision pass finds overlapping units whatever their size (radius 60 at x = 105 and x = 205 are 100 apart: they overlap)")
{
	MoveWorld mw(100, 100,
		"Object Giant\n"
		"  KindOf = INFANTRY SELECTABLE\n"
		"  Geometry = CYLINDER\n"
		"  GeometryMajorRadius = 60\n"
		"  GeometryMinorRadius = 60\n"
		"  GeometryHeight = 40\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n"
		"  End\n"
		"  LocomotorSet\n"
		"    Locomotor = WalkerLoco\n"
		"    Condition = SET_NORMAL\n"
		"    Speed = 55\n"
		"  End\n"
		"End\n");
	mw.buildMap();
	mw.spawn("Giant", 105.0f, 505.0f);
	mw.spawn("Giant", 205.0f, 505.0f);
	mw.spawn("Giant", 505.0f, 505.0f); // 300 away from the nearest: no overlap
	mw.frames(2);
	CHECK(mw.ai->collisionPairsLastFrame() == 1);
	mw.ai->processCollisions(); // Enhanced mode's own pass finds the same pairs
	CHECK(mw.ai->collisionPairsLastFrame() == 1);
	// a small unit between two big ones that do not touch the small one's bucket neighbours
	mw.spawn("Walker", 355.0f, 505.0f); // 150 from the giant at 205 (radii 60 + 8): clear
	mw.spawn("Walker", 255.0f, 505.0f); // 50 from the giant at 205 (radii 60 + 8): overlaps it
	mw.logic->collision().update();
	CHECK(mw.logic->collision().touchingLastUpdate() == 2);
	mw.ai->processCollisions();
	CHECK(mw.ai->collisionPairsLastFrame() == 2);
}

TEST_CASE("move: allied clearing animates the displaced unit and clears the animation on arrival or interruption")
{
	for (bool interrupt : {false, true})
	{
		CAPTURE(interrupt);
		MoveWorld mw;
		mw.buildMap();
		Object *requester = mw.spawn("Walker", 405, 505);
		Object *unit = mw.spawn("Walker", 425, 505);
		mw.frames(2);
		auto *ai = mw.aiOf(unit);
		const int moving = AIUpdateInterface::modelConditionBit("MOVING");
		CHECK_FALSE(unit->testModelCondition(moving));
		const Coord3D start = *unit->getPosition();
		ai->aiMoveAwayFromUnit(requester, *requester->getPosition(), CMD_FROM_AI);
		bool animatedDisplacement = false;
		for (int frame = 0; frame < 60; ++frame)
		{
			mw.frames(1);
			if (unit->testModelCondition(moving) && dist2d(start, *unit->getPosition()) > 0)
			{
				animatedDisplacement = true;
				if (interrupt) ai->aiIdle(CMD_FROM_PLAYER);
			}
		}
		CHECK(animatedDisplacement);
		CHECK(ai->isIdle());
		CHECK_FALSE(unit->testModelCondition(moving));
	}
}

TEST_CASE("ambient AI: animals and civilians choose wander goals, respect zero percentage and preserve explicit orders")
{
	const char *objects =
		"ChildObject Animal Walker\n  Behavior = AnimalAIUpdate ModuleTag_AI\n    WanderPercentage = 101\n    MaxWanderDistance = 50\n    MaxWanderRadius = 100\n  End\nEnd\n"
		"ChildObject StillAnimal Walker\n  Behavior = AnimalAIUpdate ModuleTag_AI\n    WanderPercentage = 0\n  End\nEnd\n"
		"ChildObject Civilian Walker\n  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 30\n  End\nEnd\n";
	MoveWorld mw(100, 100, objects);
	mw.buildMap();
	Object *animal = mw.spawn("Animal", 205, 205);
	Object *still = mw.spawn("StillAnimal", 505, 505);
	Object *civilian = mw.spawn("Civilian", 705, 705);
	mw.frames(3);
	CHECK(std::string(AmbientAIUpdate::stopLine()) == "[S-5910] ambient wandering is ported from RotWK AnimalAIUpdate::update (RW 0x882058) and WanderAIUpdate::update (RW 0x8ACAFA): the idle gate, the RNG draws and their order, the SALT_LICK scan, the return-to-origin test (Coord3D::GetLengthEstimate, RW 0x4035AC), ConditionForEntry, and the enemy scan of every UpdateTimer frame with its not-an-ally, alive and KindOf filters. An animal flees with aiFleeFromObject (RW 0x881FF3, state 20), not again from the same enemy while it runs, its FleeDistance widening the safe path once; off the ground layer (RW 0x881FCC) it goes back to its origin first and takes no wander goal there. Not ported: state 19 and WanderAIUpdate WildBeast acquisition, which reports this stop and issues no wander order.");
	const auto report = mw.logic->report();
	CHECK(std::find(report.stops.begin(), report.stops.end(), AmbientAIUpdate::stopLine()) != report.stops.end());
	CHECK(mw.aiOf(still)->isIdle());
	CHECK_FALSE(mw.aiOf(civilian)->isIdle());
	const Coord3D old = *still->getPosition();
	const Coord3D animalOld = *animal->getPosition();
	mw.frames(40);
	CHECK((animal->getPosition()->x != animalOld.x || animal->getPosition()->y != animalOld.y));
	CHECK(still->getPosition()->x == old.x);
	CHECK(still->getPosition()->y == old.y);
	mw.aiOf(animal)->aiMoveToPosition(Coord3D{ 805, 205, 0 }, CMD_FROM_PLAYER);
	mw.frames(3);
	CHECK(mw.aiOf(animal)->currentStateId() == (unsigned)AI_MOVE_TO);
}

TEST_CASE("ambient AI: the return-to-origin test of an animal uses Coord3D::GetLengthEstimate (RW 0x4035AC), not the exact length")
{
	const char *objects =
		"ChildObject Animal Walker\n  Behavior = AnimalAIUpdate ModuleTag_AI\n    WanderPercentage = 101\n    MaxWanderDistance = 50\n    MaxWanderRadius = 100\n  End\nEnd\n";
	MoveWorld mw(100, 100, objects);
	mw.buildMap();
	Object *animal = mw.spawn("Animal", 205, 205);
	mw.frames(1); // the first update captures the origin (205, 205)
	const auto wanderDraws = [&](float x, float y) {
		mw.aiOf(animal)->aiIdle(CMD_FROM_PLAYER);
		const Coord3D at{ x, y, 0.0f };
		animal->setPosition(&at);
		mw.logic->random().clearCallLog();
		mw.logic->random().enableCallLog(true);
		mw.frames(1);
		mw.logic->random().enableCallLog(false);
		int angleDraws = 0, distanceDraws = 0, rolls = 0;
		for (const auto &c : mw.logic->random().callLog())
		{
			angleDraws += c.file == "AnimalAIUpdate.cpp" && c.line == 0xf2;
			distanceDraws += c.file == "AnimalAIUpdate.cpp" && c.line == 0xf5;
			rolls += c.file == "AnimalAIUpdate.cpp" && c.line == 0x9a;
		}
		CHECK(rolls == 1);
		CHECK(angleDraws == distanceDraws);
		return angleDraws;
	};
	// offset (75, 75) from the origin: the exact length is 106.07 (> 100, the animal would walk home), the estimate 75 + 0.25 * 75 = 93.75 (<= 100: it wanders)
	CHECK(wanderDraws(280.0f, 280.0f) == 1);
	// offset (96, 26): the exact length is 99.46 (<= 100), the estimate 96 + 6.5 = 102.5 (> 100: it walks home and draws nothing more)
	CHECK(wanderDraws(301.0f, 231.0f) == 0);
}

TEST_CASE("ambient AI: ConditionForEntry is a ModelConditionState (RW 0x869F22 / 0x46E918), not a KindOf")
{
	const char *objects =
		"ChildObject GatedColon Walker\n  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 30\n    ConditionForEntry = ModelConditionState:MOVING\n  End\nEnd\n"
		"ChildObject GatedSpace Walker\n  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 30\n    ConditionForEntry = ModelConditionState MOVING\n  End\nEnd\n"
		"ChildObject Open Walker\n  Behavior = WanderAIUpdate ModuleTag_AI\n    WanderDistance = 30\n  End\nEnd\n"
		"ChildObject KindOfGate Walker\n  Behavior = WanderAIUpdate ModuleTag_AI\n    ConditionForEntry = INFANTRY\n  End\nEnd\n";
	MoveWorld mw(100, 100, objects);
	mw.buildMap();
	Object *colon = mw.spawn("GatedColon", 205, 205);
	Object *space = mw.spawn("GatedSpace", 405, 405);
	Object *open = mw.spawn("Open", 605, 605);
	mw.frames(3);
	CHECK(mw.aiOf(colon)->isIdle()); // the object is not MOVING, so the gate keeps it still
	CHECK(mw.aiOf(space)->isIdle());
	CHECK_FALSE(mw.aiOf(open)->isIdle());
	CHECK_THROWS_AS(mw.spawn("KindOfGate", 805, 805), std::logic_error); // the tag must be ModelConditionState (RW 0xC5A644)
}
