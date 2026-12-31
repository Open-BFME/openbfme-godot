// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Object/PartitionManager.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace movetest;

TEST_CASE("friendly passage: after a group about-face the old rear leads the march")
{
	MoveWorld w(180, 170);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 5200, 5200);
	const int player = w.playerIndex("Alice");
	std::vector<Object *> line;
	for (float y : {665.0f, 805.0f, 945.0f}) line.push_back(w.spawn("Horde", 1005, y));
	for (float y : {735.0f, 875.0f}) line.push_back(w.spawn("Horde", 1205, y));
	w.frames(12);
	w.select(player, line);
	w.moveTo(player, 505, 805);
	int overtakes = 0;
	for (int frame = 0; frame < 105; ++frame)
	{
		w.frames(1);
		for (int i = 0; i < 3; ++i)
			for (int j = 3; j < 5; ++j)
				if (line[i]->getPosition()->x >= line[j]->getPosition()->x) ++overtakes;
	}
	CHECK(overtakes == 0);
	for (int i = 0; i < 5; ++i)
	{
		CHECK_FALSE(w.aiOf(line[i])->isMoving());
		const long expectedX = i < 3 ? 425 : 625;
		CHECK(std::lround(line[i]->getPosition()->x) == expectedX);
	}
}

TEST_CASE("friendly passage: five allied battalions abreast exchange files across the entire line")
{
	enum Scene { Aligned, Offset, Converging, Staggered, Banks };
	for (const auto scene : {Aligned, Offset, Converging, Staggered, Banks})
	{
		CAPTURE(static_cast<int>(scene));
		MoveWorld w(300, 175);
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		w.logic->partition().setRegion(0, 0, 5200, 5200);
		const int player = w.playerIndex("Alice");
		std::vector<Object *> line[2], soldiers;
		const float spacing = scene == Converging ? 120.0f : 100.0f;
		const float offset = scene == Offset || scene == Staggered ? 50.0f : 0.0f;
		for (int side : {0, 1})
		{
			for (int i = -2; i <= 2; ++i)
			{
				auto *h = w.spawn("Horde", side ? 1905 : 1105, 805.0f + i * spacing + side * offset, side ? 3.14159265f : 0.0f);
				line[side].push_back(h);
				const auto members = w.membersOf(h);
				REQUIRE(members.size() == 15u);
				soldiers.insert(soldiers.end(), members.begin(), members.end());
			}
		}
		w.frames(12);
		if (scene == Banks)
		{
			auto &pf = w.ai->pathfinder();
			for (int x = 135; x <= 165; ++x)
				for (int dy = 23; dy <= 40; ++dy)
					for (int sign : {-1, 1}) pf.getCell(LAYER_GROUND, x, 80 + sign * dy)->setType(PathfindCell::CELL_WATER);
		}
		for (int side : {0, 1})
		{
			const float goal = side ? 905.0f : 2105.0f;
			if (scene == Converging || scene == Staggered)
			{
				w.select(player, line[side]);
				w.moveTo(player, goal, 805.0f + side * offset);
			}
			else
			{
				for (auto *h : line[side]) w.aiOf(h)->aiMoveToPosition({goal, h->getPosition()->y, 0}, CMD_FROM_PLAYER);
			}
		}
		w.frames(26);
		int waits = 0, clear = 0;
		std::vector<Coord3D> previous(soldiers.size());
		for (int step = 27; step <= 60; ++step)
		{
			for (size_t i = 0; i < soldiers.size(); ++i) previous[i] = *soldiers[i]->getPosition();
			w.frames(1);
			for (size_t i = 0; i < soldiers.size(); ++i)
			{
				const auto &p = *soldiers[i]->getPosition();
				if (p.x == previous[i].x && p.y == previous[i].y) ++waits;
				if (i < 75 ? p.x <= 1505.0f : p.x >= 1505.0f) clear = step + 1;
			}
			if (step == 41 && scene == Banks)
			{
				// A central rank queues two files in one aisle at the banks.
				std::vector<long> lanes;
				for (size_t i = 30; i < 35; ++i) lanes.push_back(std::lround(soldiers[i]->getPosition()->y));
				std::sort(lanes.begin(), lanes.end());
				CHECK(lanes[4] - lanes[3] == 1);
			}
		}
		CHECK(waits == (scene == Banks ? 9 : 0));
		CHECK(clear == (scene == Staggered || scene == Banks ? 48 : scene == Converging ? 46 : 45));
		w.frames(105);
		for (const auto &side : line)
			for (auto *h : side) CHECK_FALSE(w.aiOf(h)->isMoving());
	}
}
