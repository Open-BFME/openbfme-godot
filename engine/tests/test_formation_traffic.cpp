// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "MoveTestUtil.h"
#include "GameLogic/Module/HordeAIUpdate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Object/PartitionManager.h"

#include <vector>

using namespace combattest;

namespace
{
constexpr char kCliffHall[] = R"(Object CliffHall
 KindOf = STRUCTURE SELECTABLE SCORE IMMOBILE
 Geometry = BOX
 GeometryMajorRadius = 40
 GeometryMinorRadius = 40
 GeometryHeight = 25
 ArmorSet
  Conditions = None
  Armor = PlainArmor
 End
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 100000
 End
End
)";
}


TEST_CASE("formation traffic: Stop releases a direct melee target outside acquisition range")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *hall = w.unit("CliffHall", 'B', 795, 505);
	auto *rank = w.unit("SwordHorde", 'A', 205, 505);
	w.buildMap();
	w.frames(5);
	const int player = w.playerIndex("Alice");
	w.select(player, {rank});
	w.attackMessage(player, hall);
	w.frames(6);
	auto *ai = w.aiOf(rank);
	REQUIRE(ai->currentVictim() == hall);
	REQUIRE(ai->orderedMeleeTarget() == hall->getID());
	w.send(GameMessage(MSG_DO_STOP, player));
	w.frames(1);
	CHECK(ai->orderedMeleeTarget() == INVALID_ID);
	CHECK(ai->currentVictim() == nullptr);
	const Coord3D stopped = *rank->getPosition();
	w.frames(119);
	CHECK(rank->getPosition()->x == stopped.x);
	CHECK(rank->getPosition()->y == stopped.y);
	CHECK(w.health(hall) == 100000.0f);
}

TEST_CASE("formation traffic: a straggler rounds a line of archers without pushing them")
{
	for (bool attackMove : {false, true})
	{
		CombatWorld w(kCliffHall);
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		auto *rank = w.unit("SwordHorde", 'A', 205, 505);
		auto *line = w.unit("ArcherHorde", 'B', 705, 505);
		w.buildMap();
		w.frames(5);
		const auto archers = w.membersOf(line);
		REQUIRE(archers.size() == 6u);
		for (int i = 0; i < 6; ++i)
		{
			const Coord3D p{505, 465.0f + 15.0f * i, 0};
			archers[i]->setPosition(&p);
		}
		auto *orc = w.membersOf(rank).front();
		const Coord3D start{485, 495, 0}, goal{655, 495, 0};
		orc->setPosition(&start);
		w.logic->partition().update();
		if (attackMove)
			REQUIRE(w.aiOf(rank)->aiAttackMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER));
		else
			w.aiOf(rank)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		auto *ai = w.aiOf(orc);
		int contact = 0;
		for (int tick = 0; tick < 22; ++tick)
		{
			ai->hordeMemberMoveTo(goal);
			ai->hordeMemberUpdate();
			w.logic->partition().update();
			for (auto *a : archers)
			{
				const auto dx = a->getPosition()->x - orc->getPosition()->x;
				const auto dy = a->getPosition()->y - orc->getPosition()->y;
				if (dx * dx + dy * dy < 8 * 8) ++contact;
			}
		}
		CHECK(contact == 0);
		CHECK(orc->getPosition()->x == goal.x);
		CHECK(orc->getPosition()->y == goal.y);
	}
}

TEST_CASE("formation traffic: converging columns give their inner files room")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *left = w.unit("SwordHorde", 'A', 205, 465);
	auto *right = w.unit("SwordHorde", 'A', 205, 545);
	w.buildMap();
	w.frames(5);
	const auto a = w.membersOf(left), b = w.membersOf(right);
	REQUIRE(a.size() == 6u);
	REQUIRE(b.size() == 6u);
	w.aiOf(left)->aiMoveToPosition({805, 535, 0}, CMD_FROM_PLAYER);
	w.aiOf(right)->aiMoveToPosition({805, 475, 0}, CMD_FROM_PLAYER);
	int contacts = 0;
	for (int tick = 1; tick <= 35; ++tick)
	{
		w.frames(1);
		for (const Object *m : a)
			for (const Object *n : b)
			{
				const float dx = m->getPosition()->x - n->getPosition()->x;
				const float dy = m->getPosition()->y - n->getPosition()->y;
				if (dx * dx + dy * dy < 121.0f) ++contacts;
			}
		// The columns have room to stay apart before the two leaders cross.
		if (tick == 30) CHECK(contacts == 0);
	}
	// Predictive steering cuts the number of samples within eleven units from eight to three.
	CHECK(contacts == 3);
}

TEST_CASE("formation traffic: a change of course lets running files brake into a turn")
{
	movetest::MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 205, 505);
	w.frames(9);
	const auto files = w.membersOf(h);
	REQUIRE(files.size() == 15u);
	auto *ai = w.aiOf(h);
	ai->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.frames(20);
	ai->aiMoveToPosition({205, 305, 0}, CMD_FROM_PLAYER);
	int paused = 0;
	for (int tick = 0; tick < 3; ++tick)
	{
		w.frames(1);
		for (auto *m : files)
		{
			const auto &now = *m->getPosition(), &old = m->getRecordedPosition();
			if (old.x == now.x && old.y == now.y) ++paused;
		}
	}
	CHECK(paused == 0);
	w.frames(96);
	for (auto *m : files)
	{
		const auto slot = w.hordeOf(h)->getMemberFormationPosition(m);
		CHECK(m->getPosition()->x == slot.x);
		CHECK(m->getPosition()->y == slot.y);
	}
	CHECK(h->getPosition()->x == 205.0f);
	CHECK(h->getPosition()->y == 305.0f);
}

TEST_CASE("formation traffic: steering checks the segment through a thin obstacle")
{
	for (auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		movetest::MoveWorld w;
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		auto *h = w.spawn("Horde", 405, 505);
		w.frames(9);
		const auto files = w.membersOf(h);
		REQUIRE(files.size() == 15u);
		auto &movement = w.aiOf(files.front())->mover();
		const auto use = AIMover::StepUse::Formation;
		const Coord3D start{419.5f, 506, 0}, across{430.5f, 506, 0}, bend{426, 512, 0};
		CHECK(movement.stepValid(start, across, use));
		auto *water = w.ai->pathfinder().getCell(LAYER_GROUND, 42, 50);
		REQUIRE(water);
		water->setType(PathfindCell::CELL_WATER);
		CHECK(movement.stepValid(start, across, use) == (profile == SimulationProfile::Faithful));
		CHECK(movement.stepValid(start, bend, use) == (profile == SimulationProfile::Faithful));
		CHECK(movement.stepValid(bend, start, use) == (profile == SimulationProfile::Faithful));
		CHECK(movement.stepValid({425, 506, 0}, bend, use));
		CHECK(movement.stepValid(start, {420.5f, 517, 0}, use));
		// World-to-cell conversion floors negative coordinates while the
		// destination check truncates them. Always allow a return to land.
		CHECK(movement.stepValid({-1, 506, 0}, {5, 506, 0}, use));
		CHECK(movement.stepValid({506, -1, 0}, {506, 5, 0}, use));
		CHECK(movement.stepValid({5, 506, 0}, {-1, 506, 0}, use) == (profile == SimulationProfile::Faithful));
	}
}

TEST_CASE("formation traffic: braking beside an allied file cannot carry a soldier away from a close slot")
{
	CombatWorld w(kCliffHall);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	auto *h = w.unit("SwordHorde", 'A', 205, 465);
	auto *ally = w.unit("SwordHorde", 'A', 205, 545);
	w.buildMap();
	w.frames(5);
	w.aiOf(h)->aiMoveToPosition({805, 465, 0}, CMD_FROM_PLAYER);
	w.aiOf(ally)->aiMoveToPosition({805, 545, 0}, CMD_FROM_PLAYER);
	w.frames(2);
	auto *m = w.membersOf(h).front(), *n = w.membersOf(ally).front();
	const Coord3D old{510, 495.202f, 0}, start{505, 505, 0}, side{497, 497, 0}, goal{517, 505, 0};
	m->setPosition(&old);
	m->recordTransform(w.logic->getFrame());
	m->setPosition(&start);
	m->recordTransform(w.logic->getFrame() + 1);
	n->setPosition(&side);
	w.logic->partition().update();
	Coord3D step{516, 505, 0};
	CHECK_FALSE(w.aiOf(m)->stepBesideModels(start, goal, step));
	CHECK(step.x == 516.0f);
	CHECK(step.y == 505.0f);
}
