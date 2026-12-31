// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/SimMath.h"

#include <utility>
#include <vector>

using namespace movetest;

namespace
{
void buildCrossroads(MoveWorld &w)
{
	// A cliff beyond the intersection leaves room for the northbound
	// formation in its own lane, but blocks a westward detour.
	for (int x = 32; x <= 44; ++x)
		for (int y = 57; y <= 68; ++y) w.terrain.cliff.insert({x, y});
	w.buildMap();
}

enum Scene { First, Reversed, Together, Enemy, Original, AttackMove, Turn, Stop };

std::pair<Object *, Object *> startCrossing(MoveWorld &w, Scene scene, bool open)
{
	w.logic->setSimulationProfile(scene == Original ? SimulationProfile::Faithful : SimulationProfile::Uber);
	if (open) w.buildMap();
	else buildCrossroads(w);
	const auto east = [&]() { return w.spawn("Horde", 205, 505); };
	const auto north = [&]() {
		return w.spawn("Horde", 505, scene == Together ? 205 : 165, 1.5707963f,
			w.teamOf(scene == Enemy ? "Bob" : "Alice"));
	};
	// Swap the spawn order to check that a later arrival cannot win
	// merely because the simulation updates its leader first.
	auto *a = scene == Reversed ? north() : east();
	auto *b = scene == Reversed ? east() : north();
	if (scene == Reversed) std::swap(a, b);
	w.frames(10);
	w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	if (scene == AttackMove)
	{
		REQUIRE(w.aiOf(b)->aiAttackMoveToPosition({505, 805, 0}, CMD_FROM_PLAYER));
	}
	else w.aiOf(b)->aiMoveToPosition({505, 805, 0}, CMD_FROM_PLAYER);
	return {a, b};
}
} // namespace

TEST_CASE("formation crossing: stagger the arrivals without stopping either allied column")
{
	for (const auto scene : {First, Reversed, Together, Enemy, Original, AttackMove, Turn, Stop})
	{
		CAPTURE(static_cast<int>(scene));
		MoveWorld w;
		const auto [a, b] = startCrossing(w, scene, false);

		int first = 0, second = 0, waits = 0, braking = 0;
		for (int tick = 1; tick <= 110; ++tick)
		{
			if (tick == 29 && scene == Turn) w.aiOf(a)->aiMoveToPosition({105, 505, 0}, CMD_FROM_PLAYER);
			if (tick == 29 && scene == Stop) w.aiOf(a)->aiIdle(CMD_FROM_PLAYER);
			const float x = a->getPosition()->x, y = b->getPosition()->y;
			w.frames(1);
			if (!first && a->getPosition()->x >= 505) first = tick;
			if (!second && b->getPosition()->y >= 505) second = tick;
			// Full speed in this fixture is ten units per tick.
			if (tick >= 16 && tick <= 28 && b->getPosition()->y < SimMath::addf32(y, 10.0f)) ++braking;
			if (tick >= 16 && tick <= 48)
			{
				if (scene != Turn && scene != Stop && a->getPosition()->x <= x) ++waits;
				if (b->getPosition()->y <= y) ++waits;
			}
		}
		CHECK(waits == 0);
		// The second leader eases off before contact. A changed order
		// at tick 29 releases it without an extra timeout.
		const bool independent = scene == Original || scene == Enemy;
		CHECK(braking == (independent ? 0 : (scene == Together ? 8 : 4)));
		CHECK(first == ((scene == Turn || scene == Stop) ? 0 : 31));
		if (independent) CHECK(second == (scene == Original ? 36 : 35));
		else if (scene == Turn || scene == Stop) CHECK(second == 37);
		else CHECK(second == (scene == Together ? 42 : 41));
		CHECK_FALSE(w.aiOf(b)->isMoving());
	}
}

TEST_CASE("formation crossing: a late column waits in place until the passing file clears or changes order")
{
	enum LateOrder { Cross, LateTurn, LateStop };
	for (const auto scene : {Cross, LateTurn, LateStop})
	{
		CAPTURE(static_cast<int>(scene));
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		buildCrossroads(w);
		Object *east = w.spawn("Horde", 325, 505);
		Object *north = w.spawn("Horde", 505, 425, 1.5707963f);
		w.frames(10);
		w.aiOf(east)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		w.frames(13);
		const auto members = w.membersOf(north);
		REQUIRE(members.size() == 15u);
		std::vector<Coord3D> initial;
		for (auto *member : members) initial.push_back(*member->getPosition());
		w.aiOf(north)->aiMoveToPosition({505, 805, 0}, CMD_FROM_PLAYER);
		int held = 0, still = 0;
		for (int tick = 14; tick <= 30; ++tick)
		{
			if (tick == 18 && scene == LateTurn) w.aiOf(east)->aiMoveToPosition({105, 505, 0}, CMD_FROM_PLAYER);
			if (tick == 18 && scene == LateStop) w.aiOf(east)->aiIdle(CMD_FROM_PLAYER);
			w.frames(1);
			if (north->getPosition()->y == 425.0f) ++held;
			bool waiting = true;
			for (size_t i = 0; i < members.size(); ++i)
			{
				const auto &p = *members[i]->getPosition();
				if (p.x != initial[i].x || p.y != initial[i].y) waiting = false;
			}
			if (waiting) ++still;
		}
		// Member positions follow the leader's stride on the next tick.
		CHECK(held == (scene == Cross ? 7 : 4));
		CHECK(still == (scene == Cross ? 8 : 5));
		w.frames(60);
		CHECK_FALSE(w.aiOf(north)->isMoving());
		CHECK(north->getPosition()->y == 805.0f);
	}
}

TEST_CASE("formation crossing: on open ground the later ally passes behind without stopping")
{
	for (const auto scene : {First, Reversed, Together, Enemy, Original, AttackMove})
	{
		CAPTURE(static_cast<int>(scene));
		MoveWorld w;
		const auto [a, b] = startCrossing(w, scene, true);

		int first = 0, second = 0, waits = 0;
		bool straight = true, behind = false, ahead = false;
		for (int tick = 1; tick <= 90; ++tick)
		{
			const float y = b->getPosition()->y;
			w.frames(1);
			const auto &p = *a->getPosition(), &q = *b->getPosition();
			if (p.y != 505.0f) straight = false;
			if (q.x < 505.0f) behind = true;
			if (q.x > 505.0f) ahead = true;
			if (tick >= 16 && tick <= 48 && q.y <= y) ++waits;
			// Original's retail rectangle search ends two cells short. Enhanced
			// still needs to reach the actual requested coordinates.
			if (!first && p.x == (scene == Original ? 785.0f : 805.0f)) first = tick;
			if (!second && q.y == (scene == Original ? 784.999939f : 805.0f)) second = tick;
		}
		const bool independent = scene == Original || scene == Enemy;
		CHECK(straight);
		CHECK(behind == !independent);
		CHECK_FALSE(ahead);
		CHECK(waits == 0);
		CHECK(first == (scene == Original ? 63 : 65));
		CHECK(second == (scene == Original ? 67 : (independent || scene == Together) ? 69 : 71));
		CHECK(b->getPosition()->x == 505.0f);
	}
}

TEST_CASE("formation crossing: the return leg changes whether to wait at the same crossing")
{
	for (const bool nearby : {false, true})
	{
		CAPTURE(nearby);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto *east = w.spawn("Horde", 325, 505);
		auto *north = w.spawn("Horde", 505, 430, 1.5707963f);
		w.frames(10);
		w.aiOf(east)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		w.frames(13);
		const float goal = nearby ? 525.0f : 805.0f;
		w.aiOf(north)->aiMoveToPosition({505, goal, 0}, CMD_FROM_PLAYER);
		// At the decision, the passing rear needs 10.8 ticks and our
		// front has 2.7 ticks of road. The same bend costs less than
		// the 8.1 tick delay only for the more distant destination.
		int still = 0, arrival = 0;
		for (int tick = 14; tick <= 84; ++tick)
		{
			w.frames(1);
			const auto &p = *north->getPosition();
			if (p.x == 505.0f && p.y == 430.0f) ++still;
			if (!arrival && p.y == goal) arrival = tick;
		}
		CHECK(still == (nearby ? 3 : 0));
		CHECK(arrival == (nearby ? 35 : 62));
		CHECK(north->getPosition()->x == 505.0f);
		CHECK_FALSE(w.aiOf(north)->isMoving());
	}
}
