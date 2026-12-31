// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <cmath>

using namespace movetest;

namespace
{
void checkAlternatingLanes(const std::vector<Object *> &left, const std::vector<Object *> &right)
{
	// All three rows should now share the same ten alternating lanes.
	// Within a row the fixture stores the centre first, then left and right.
	const int fileOrder[] = {4, 2, 0, 1, 3};
	for (int row = 0; row < 3; ++row)
	{
		for (int file = 0; file < 5; ++file)
		{
			const int y = 451 + file * 24;
			CHECK(std::lround(left[row * 5 + fileOrder[file]]->getPosition()->y) == y);
			CHECK(std::lround(right[row * 5 + fileOrder[4 - file]]->getPosition()->y) == y + 12);
		}
	}
}
} // namespace

TEST_CASE("friendly passage: adjacent ranks alternate single files while advancing in Enhanced")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("Horde", 205, 505);
	Object *b = w.spawn("Horde", 255, 505, 3.14159265f);
	w.frames(9);
	const auto left = w.membersOf(a), right = w.membersOf(b);
	REQUIRE(left.size() == 15);
	REQUIRE(right.size() == 15);
	w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.aiOf(b)->aiMoveToPosition({55, 505, 0}, CMD_FROM_PLAYER);
	// Ten units between the closest ranks. Both centre files keep advancing
	// while their neighbouring files open space, even on the first step.
	w.frames(1);
	const int leftX[] = {227, 235, 245};
	const int rightX[] = {232, 225, 215};
	for (int i = 0; i < 3; ++i)
	{
		w.frames(1);
		CHECK(std::lround(left[0]->getPosition()->x) == leftX[i]);
		CHECK(std::lround(right[0]->getPosition()->x) == rightX[i]);
	}
	checkAlternatingLanes(left, right);
	w.frames(92);
	CHECK(w.aiOf(a)->isIdle());
	CHECK(w.aiOf(b)->isIdle());
	for (const auto &group : {left, right})
	{
		for (auto *member : group)
		{
			const auto slot = w.hordeOf(member->getContainedBy())->getMemberFormationPosition(member);
			CHECK(std::lround(member->getPosition()->y) == std::lround(slot.y));
		}
	}
}

TEST_CASE("friendly passage: two rows of the same rank take the same five lanes")
{
	// A formation can describe the rear ten soldiers with one RankInfo.
	// Same layout as the ordinary horde, including the centre-out order.
	MoveWorld w(100, 100,
		"Object DenseRank\n"
		"  KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE\n"
		"  Geometry = BOX\n"
		"  GeometryMajorRadius = 30\n"
		"  GeometryMinorRadius = 45\n"
		"  GeometryHeight = 20\n"
		"  Behavior = HordeAIUpdate ModuleTag_AI\n"
		"  End\n"
		"  Behavior = HordeContain ModuleTag_Contain\n"
		"    RankInfo = RankNumber:1 UnitType:MemberOfHorde Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20 Position:X:50 Y:40 Position:X:50 Y:-40\n"
		"    RankInfo = RankNumber:2 UnitType:MemberOfHorde Position:X:30 Y:0 Position:X:30 Y:20 Position:X:30 Y:-20 Position:X:30 Y:40 Position:X:30 Y:-40"
		" Position:X:10 Y:0 Position:X:10 Y:20 Position:X:10 Y:-20 Position:X:10 Y:40 Position:X:10 Y:-40\n"
		"    InitialPayload = MemberOfHorde 15\n"
		"  End\n"
		"  LocomotorSet\n"
		"    Locomotor = HordeLoco\n"
		"    Condition = SET_NORMAL\n"
		"    Speed = 50\n"
		"  End\n"
		"End\n");
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("DenseRank", 205, 505);
	Object *b = w.spawn("Horde", 255, 505, 3.14159265f);
	w.frames(9);
	const auto left = w.membersOf(a), right = w.membersOf(b);
	REQUIRE(left.size() == 15);
	REQUIRE(right.size() == 15);
	w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.aiOf(b)->aiMoveToPosition({55, 505, 0}, CMD_FROM_PLAYER);
	w.frames(4);
	checkAlternatingLanes(left, right);
}

TEST_CASE("friendly passage: keep initial assembly and attacks separate from marching formation steps")
{
	for (int scene = 0; scene < 5; ++scene)
	{
		CAPTURE(scene);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		auto *h = w.spawn("Horde", 402, 502);
		w.frames(scene == 0 ? 1 : 9);
		auto *rank = w.hordeOf(h);
		REQUIRE((rank->formationRefreshFrame() == 0) == (scene == 0));
		const auto row = w.membersOf(h);
		REQUIRE(row.size() == 15);
		auto *ai = w.aiOf(row[0]);
		if (scene == 2) rank->setMeleeEngaged(true);
		if (scene == 3) REQUIRE(w.aiOf(h)->aiAttackMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER));
		if (scene == 4) w.aiOf(h)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		for (size_t i = 1; i < row.size(); ++i)
		{
			const Coord3D far{205, 105.0f + 20.0f * (float)i, 0};
			row[i]->setPosition(&far);
		}
		const Coord3D from{388, 500.5f, 0};
		row[0]->setPosition(&from);
		w.logic->partition().update();
		pf.getCell(LAYER_GROUND, 39, 50)->setType(PathfindCell::CELL_CLIFF);
		Coord3D slot{400.5f, 500.5f, 0};
		if (scene == 0)
		{
			// A horde placed on a cliff has no legal slide for the slot.
			pf.getCell(LAYER_GROUND, 40, 50)->setType(PathfindCell::CELL_CLIFF);
			REQUIRE_FALSE(pf.adjustHordeMemberDestination(ai->adapter(), ai->locomotorInfo(), w.aiOf(h)->adapter(), &slot));
			REQUIRE(slot.x == 400.5f);
			REQUIRE(slot.y == 500.5f);
		}
		ai->hordeMemberMoveTo(slot);
		REQUIRE(ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH);
		ai->hordeMemberUpdate();
		const auto *at = row[0]->getPosition();
		const bool formation = scene == 1 || scene == 3 || scene == 4;
		CHECK(pf.validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, at) == formation);
		if (!formation)
		{
			CHECK(at->x == 399.0f);
			CHECK(at->y == 500.5f);
		}
	}
}

TEST_CASE("friendly passage: only Enhanced members reject the wet part of a goal cell")
{
	for (auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		MoveWorld w;
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		auto *h = w.spawn("Horde", 405, 505);
		w.frames(9);
		const auto group = w.membersOf(h);
		REQUIRE(group.size() == 15);
		auto *ai = w.aiOf(group.front());
		REQUIRE(pf.footprintSize(&ai->adapter()) == 2);
		pf.getCell(LAYER_GROUND, 42, 49)->setType(PathfindCell::CELL_WATER);
		const Coord3D from{410.5f, 500.5f, 0}, goal{420.5f, 500.5f, 0}, aside{420.25f, 498.5f, 0};
		ai->hordeMemberMoveTo(goal);
		CHECK(ai->mover().stepValid(from, aside));
		CHECK(ai->mover().stepValid(from, goal, AIMover::StepUse::Formation));
		CHECK(ai->mover().stepValid(from, aside, AIMover::StepUse::Formation) == (profile == SimulationProfile::Faithful));
	}
}

TEST_CASE("friendly passage: a soldier following a slot keeps its feet on dry ground")
{
	// A long bank forces a fallback path around a corner. Beside the
	// short bank a sidestep can satisfy the even-footprint goal check
	// despite landing just across the boundary in a water cell.
	for (int length : {17, 1})
	{
		CAPTURE(length);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		for (int x = 42; x < 42 + length; ++x)
		{
			for (int i = 0; i < 3; ++i)
			{
				if (length == 1)
				{
					pf.getCell(LAYER_GROUND, x, 49 - i)->setType(PathfindCell::CELL_WATER);
					pf.getCell(LAYER_GROUND, x, 51 + i)->setType(PathfindCell::CELL_WATER);
				}
				else pf.getCell(LAYER_GROUND, x, 47 - i)->setType(PathfindCell::CELL_WATER);
			}
		}
		const float y = length == 1 ? 505.0f : 499.0f;
		Object *a = w.spawn("Horde", 205, y);
		w.frames(9);
		const auto soldiers = w.membersOf(a);
		REQUIRE(soldiers.size() == 15);
		w.aiOf(a)->aiMoveToPosition({805, y, 0}, CMD_FROM_PLAYER);
		int invalid = 0;
		for (int frame = 0; frame < 120; ++frame)
		{
			w.frames(1);
			for (auto *soldier : soldiers)
			{
				auto *ai = w.aiOf(soldier);
				if (!pf.validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, soldier->getPosition())) ++invalid;
			}
		}
		CHECK(invalid == 0);
		CHECK(w.aiOf(a)->isIdle());
		CHECK(std::lround(a->getPosition()->x) == 805);
		for (auto *soldier : soldiers) CHECK_FALSE(soldier->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
	}
}

TEST_CASE("friendly passage: head-on files shift away from a bank and queue on narrow ground")
{
	for (bool narrow : {false, true})
	{
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		for (int x = 42; x <= 58; ++x)
		{
			for (int offset = 4; offset <= 6; ++offset)
			{
				pf.getCell(LAYER_GROUND, x, 50 + offset)->setType(PathfindCell::CELL_WATER);
				if (narrow) pf.getCell(LAYER_GROUND, x, 50 - offset)->setType(PathfindCell::CELL_WATER);
			}
		}
		Object *a = w.spawn("Horde", 205, 505);
		Object *b = w.spawn("Horde", 805, 505, 3.14159265f);
		w.frames(9);
		const auto left = w.membersOf(a), right = w.membersOf(b);
		REQUIRE(left.size() == 15);
		REQUIRE(right.size() == 15);
		w.aiOf(a)->aiMoveToPosition({845, 505, 0}, CMD_FROM_PLAYER);
		w.aiOf(b)->aiMoveToPosition({165, 505, 0}, CMD_FROM_PLAYER);
		if (narrow)
		{
			// With both banks present, two soldiers share each central file.
			// Each pair follows ten units apart in the direction of travel.
			w.frames(30);
			for (int i : {0, 2})
			{
				CHECK(std::lround(left[i]->getPosition()->y) == 500);
				CHECK(std::lround(right[i]->getPosition()->y) == 510);
			}
			CHECK(std::lround(left[0]->getPosition()->x) == 510);
			CHECK(std::lround(left[2]->getPosition()->x) == 500);
			CHECK(std::lround(right[0]->getPosition()->x) == 500);
			CHECK(std::lround(right[2]->getPosition()->x) == 510);
		}
		else
		{
			// Ten files still fit when both groups shift toward open ground.
			w.frames(33);
			const int fileOrder[] = {4, 2, 0, 1, 3};
			for (int i = 0; i < 5; ++i)
			{
				CHECK(std::lround(left[fileOrder[i]]->getPosition()->y) == 422 + 24 * i);
				CHECK(std::lround(right[fileOrder[4 - i]]->getPosition()->y) == 434 + 24 * i);
			}
		}
		w.frames(70);
		CHECK(w.aiOf(a)->isIdle());
		CHECK(w.aiOf(b)->isIdle());
	}
}

TEST_CASE("friendly passage: a parked allied formation opens early and reforms, enemies and Original hold")
{
	for (int scenario = 0; scenario < 3; ++scenario)
	{
		MoveWorld w;
		w.logic->setSimulationProfile(scenario == 2 ? SimulationProfile::Faithful : SimulationProfile::Uber);
		w.buildMap();
		Object *a = w.spawn("Horde", 205, 505);
		Object *b = w.spawn("Horde", 505, 505, 0, w.teamOf(scenario == 1 ? "Bob" : "Alice"));
		w.frames(9);
		const auto parked = w.membersOf(b);
		std::vector<Coord3D> original;
		for (auto *m : parked) original.push_back(*m->getPosition());
		w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		bool early = false, moved = false;
		for (int step = 0; step < 96; ++step)
		{
			w.frames(1);
			for (size_t i = 0; i < parked.size(); ++i)
			{
				const auto &p = *parked[i]->getPosition();
				if (p.x != original[i].x || p.y != original[i].y)
				{
					moved = true;
					if (step == 22) early = true;
				}
			}
		}
		CHECK(early == (scenario == 0));
		CHECK(moved == (scenario == 0));
		CHECK(b->getPosition()->x == 505.0f);
		CHECK(b->getPosition()->y == 505.0f);
		for (size_t i = 0; i < parked.size(); ++i)
		{
			CHECK(parked[i]->getPosition()->x == original[i].x);
			CHECK(parked[i]->getPosition()->y == original[i].y);
		}
	}
}

TEST_CASE("friendly passage: guards of another player yield only to mutual allies on moves and attack-moves")
{
	for (int scenario = 0; scenario < 4; ++scenario)
	{
		CAPTURE(scenario);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto *alice = w.players.findPlayerWithName("Alice");
		auto *bob = w.players.findPlayerWithName("Bob");
		if (scenario != 1) alice->setPlayerRelationship(bob, ALLIES);
		if (scenario != 2) bob->setPlayerRelationship(alice, ALLIES);
		Object *marching = w.spawn("Horde", 205, 505);
		Object *parked = w.spawn("Horde", 505, 505, 0, w.teamOf("Bob"));
		w.frames(9);
		REQUIRE((marching->getRelationship(*parked) == ALLIES) == (scenario != 1));
		REQUIRE((parked->getRelationship(*marching) == ALLIES) == (scenario != 2));
		const auto guards = w.membersOf(parked);
		REQUIRE(guards.size() == 15);
		std::vector<Coord3D> home;
		for (const auto *g : guards) home.push_back(*g->getPosition());

		if (scenario == 3) REQUIRE(w.aiOf(marching)->aiAttackMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER));
		else w.aiOf(marching)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		w.frames(23);
		REQUIRE(w.aiOf(marching)->isMoving());
		REQUIRE(w.aiOf(marching)->attackMoveActive() == (scenario == 3));
		CHECK(w.aiOf(marching)->adapter().canPassIdleGuard(w.aiOf(parked)->adapter()) == (scenario == 0 || scenario == 3));
		bool opened = false;
		for (size_t i = 0; i < guards.size(); ++i)
		{
			const Coord3D &p = *guards[i]->getPosition();
			if (p.x != home[i].x || p.y != home[i].y) opened = true;
		}
		CHECK(opened == (scenario == 0 || scenario == 3));
	}
}

TEST_CASE("friendly passage: converging leaders keep a whole battalion moving on a turn")
{
	MoveWorld w(165, 155);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 5200, 5200);
	const int player = w.playerIndex("Alice");
	Object *moving = nullptr;
	SUBCASE("the flank turns back across the other two leaders")
	{
		std::vector<Object *> army{w.spawn("Horde", 435, 586), w.spawn("Horde", 305, 755), w.spawn("Horde", 435, 924)};
		Object *left = w.spawn("Horde", 705, 779.5f, -1.42f);
		Object *right = w.spawn("Horde", 760, 689.5f);
		w.frames(10);
		w.aiOf(left)->guardHere(GUARDMODE_NORMAL);
		w.aiOf(right)->guardHere(GUARDMODE_NORMAL);
		const auto order = [&](float x, float y) {
			w.select(player, army);
			w.moveTo(player, x, y);
		};
		order(1110, 767.25f);
		w.frames(29);
		order(875, 1025);
		w.frames(22);
		order(1110, 779.5f);
		moving = army.back();
	}
	SUBCASE("six battalions cross at an angle")
	{
		std::vector<Object *> east, south;
		for (int i = -1; i <= 1; ++i)
		{
			east.push_back(w.spawn("Horde", 455, 753.0f + i * 112.0f));
			south.push_back(w.spawn("Horde", 733.17236f + i * 111.9068f, 1031.75867f + i * 4.5679f, -1.53f));
		}
		w.frames(10);
		w.select(player, east);
		w.moveTo(player, 1130, 747.5f);
		w.select(player, south);
		w.moveTo(player, 759.27478f, 392.29123f);
		// On the first tick the leaders receive their initial move orders.
		w.frames(1);
		moving = south.back();
	}
	// Bending all the targets behind the soldiers made the whole rank wait.
	REQUIRE(moving != nullptr);
	const auto flank = w.membersOf(moving);
	REQUIRE(flank.size() == 15);
	std::vector<Coord3D> previous;
	for (const Object *m : flank) previous.push_back(*m->getPosition());
	for (int step = 0; step < 29; ++step)
	{
		CAPTURE(step);
		w.frames(1);
		REQUIRE(w.aiOf(moving)->isMoving());
		bool allStopped = true;
		for (size_t i = 0; i < flank.size(); ++i)
		{
			const Coord3D p = *flank[i]->getPosition();
			if (p.x != previous[i].x || p.y != previous[i].y) allStopped = false;
			previous[i] = p;
		}
		CHECK_FALSE(allStopped);
	}
}

TEST_CASE("friendly passage: approaching battalions reserve and finish side by side")
{
	MoveWorld w(165, 155);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 5200, 5200);
	const int player = w.playerIndex("Alice");
	std::vector<Object *> line{w.spawn("Horde", 405, 395), w.spawn("Horde", 405, 655), w.spawn("Horde", 405, 915)};
	w.frames(10);
	w.select(player, line);
	w.moveTo(player, 775, 655);
	w.frames(1);
	auto &pf = w.ai->pathfinder();
	for (Object *h : line)
	{
		REQUIRE(w.aiOf(h)->isMoving());
		CHECK(pf.goalAngle(h->getID()) == 0.0f);
		CHECK(w.aiOf(h)->stateMachine().haveGoalAngle());
		CHECK(w.aiOf(h)->stateMachine().goalAngle() == 0.0f);
	}
	w.frames(100);
	for (Object *h : line)
	{
		CHECK_FALSE(w.aiOf(h)->isMoving());
		CHECK(h->getOrientation() == 0.0f);
		const auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		for (Object *soldier : members)
		{
			const Coord3D slot = w.hordeOf(h)->getMemberFormationPosition(soldier);
			CHECK(soldier->getPosition()->x == slot.x);
			CHECK(soldier->getPosition()->y == slot.y);
		}
	}
}

TEST_CASE("friendly passage: a battalion beside a guard checks its final footprint before relocating")
{
	MoveWorld w(120, 120);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *guard = w.spawn("Horde", 535, 615);
	Object *moving = w.spawn("Horde", 605, 285, 1.5707964f);
	w.frames(10);
	const Coord3D dest{605, 605, 0};
	auto &pf = w.ai->pathfinder();
	pf.updateGoalAngle(w.ai->adapterFor(*moving), &dest, 0, LAYER_GROUND);
	REQUIRE(w.aiOf(moving)->aiMoveToPositionAndOrientate(dest, 0, CMD_FROM_PLAYER));
	Coord3D goal;
	REQUIRE(pf.goalPosition(w.ai->adapterFor(*moving), &goal));
	REQUIRE(goal.x == dest.x);
	REQUIRE(goal.y == dest.y);
	// The ranks overlap during the approach. The quarter turn at the
	// reserved position clears the guard without a second move order.
	w.frames(90);
	CHECK_FALSE(w.aiOf(moving)->isMoving());
	CHECK(moving->getPosition()->x == dest.x);
	CHECK(moving->getPosition()->y == dest.y);
	CHECK(moving->getOrientation() == 0.0f);
	CHECK(guard->getPosition()->x == 535);
	CHECK(guard->getPosition()->y == 615);
	for (Object *h : {guard, moving})
	{
		const auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		for (Object *member : members)
		{
			const Coord3D slot = w.hordeOf(h)->getMemberFormationPosition(member);
			CHECK(member->getPosition()->x == slot.x);
			CHECK(member->getPosition()->y == slot.y);
		}
	}
}

TEST_CASE("friendly passage: an occupied finish can change before the last short stride")
{
	MoveWorld w(125, 125);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 5200, 5200);
	auto *h = w.spawn("Horde", 605, 282, 1.5707964f);
	w.frames(10);
	auto *ai = w.aiOf(h);
	auto &pf = w.ai->pathfinder();
	const Coord3D end{605, 605, 0};
	pf.updateGoalAngle(w.ai->adapterFor(*h), &end, 0, LAYER_GROUND);
	REQUIRE(ai->aiMoveToPositionAndOrientate(end, 0, CMD_FROM_PLAYER));
	w.frames(6);
	// A stationary ally arrives after the move request. The first
	// correction to x=635 still overlaps once the files settle.
	auto *guard = w.spawn("Horde", 585, 615);
	pf.updateGoalAngle(w.ai->adapterFor(*guard), guard->getPosition(), 0, LAYER_GROUND);
	auto tail = [&]() {
		auto *path = ai->mover().path();
		REQUIRE(path);
		REQUIRE(path->getLastNode());
		return *path->getLastNode()->getPosition();
	};
	w.frames(34);
	REQUIRE(tail().x == 635.0f);
	REQUIRE(tail().y == 605.0f);
	w.frames(1);
	CHECK(tail().x == 655.0f);
	CHECK(tail().y == 605.0f);
	CHECK(std::lround(h->getPosition()->x) == 628);
	w.frames(1);
	CHECK(std::lround(h->getPosition()->x) == 635);
	w.frames(1);
	CHECK(std::lround(h->getPosition()->x) == 642);
	w.frames(35);
	CHECK_FALSE(ai->isMoving());
	CHECK(h->getPosition()->x == 655.0f);
	CHECK(h->getPosition()->y == 605.0f);
	CHECK(guard->getPosition()->x == 585.0f);
	CHECK(guard->getPosition()->y == 615.0f);
}

TEST_CASE("friendly passage: individual, opposing and attack orders retain their own headings")
{
	for (int mode = 0; mode < 4; ++mode)
	{
		CAPTURE(mode);
		MoveWorld w(165, 155);
		w.logic->setSimulationProfile(mode == 3 ? SimulationProfile::Faithful : SimulationProfile::Uber);
		w.buildMap();
		w.logic->partition().setRegion(0, 0, 5200, 5200);
		const int player = w.playerIndex("Alice");
		std::vector<Object *> line{w.spawn("Horde", 405, 395)};
		if (mode != 0) line.push_back(w.spawn("Horde", mode == 1 ? 980.0f : 405.0f, 915));
		w.frames(10);
		w.select(player, line);
		w.moveTo(player, 775, 655, mode == 2 ? MSG_DO_ATTACKMOVETO : MSG_DO_MOVETO);
		w.frames(1);
		for (Object *h : line)
		{
			REQUIRE(w.aiOf(h)->isMoving());
			CHECK_FALSE(w.aiOf(h)->stateMachine().haveGoalAngle());
		}
	}
}

TEST_CASE("friendly passage: an idle guard yields only its near files to a glancing pass")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("Horde", 205, 505);
	Object *b = w.spawn("Horde", 505, 565);
	w.aiOf(b)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	REQUIRE(w.aiOf(b)->currentStateId() == AI_GUARD);
	REQUIRE(w.aiOf(b)->isIdle());
	const auto parked = w.membersOf(b);
	REQUIRE(parked.size() == 15);
	std::vector<Coord3D> original;
	for (auto *member : parked) original.push_back(*member->getPosition());
	w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	for (int frame = 0; frame < 96; ++frame)
	{
		w.frames(1);
		for (size_t i = 0; i < parked.size(); ++i)
		{
			const auto &p = *parked[i]->getPosition();
			if (original[i].y == 565 || original[i].y == 585 || original[i].y == 605 || frame == 95)
			{
				CHECK(p.x == original[i].x);
				CHECK(p.y == original[i].y);
			}
			if (frame == 26 && original[i].y == 525) CHECK(std::lround(p.y) == 546);
		}
	}
	CHECK(w.aiOf(b)->currentStateId() == AI_GUARD);
	CHECK(b->getPosition()->y == 565);
}

TEST_CASE("friendly passage: an open lane lets the leader march straight through a waiting guard")
{
	for (bool shortcuts : {false, true})
	{
		CAPTURE(shortcuts);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		pf.setSearchShortcuts(shortcuts);
		Object *guard = w.spawn("Horde", 505, 505);
		Object *column = w.spawn("Horde", 205, 505);
		w.aiOf(guard)->guardHere(GUARDMODE_NORMAL);
		w.frames(9);
		auto *ai = w.aiOf(column);
		ai->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
		w.frames(1);
		const Path *path = ai->mover().path();
		REQUIRE(path);
		REQUIRE(path->getFirstNode());
		REQUIRE(path->getLastNode());
		// A reservation at the guard's centre used to bend this route
		// sideways, turning the front files into the guards making room.
		CHECK(path->getFirstNode()->getNextOptimized() == path->getLastNode());
		w.frames(31);
		CHECK(column->getPosition()->x == 515);
		CHECK(column->getPosition()->y == 505);
		w.frames(48);
		CHECK(column->getPosition()->x == 805);
		CHECK(column->getPosition()->y == 505);
		CHECK(guard->getPosition()->x == 505);
		CHECK(guard->getPosition()->y == 505);
		CHECK(w.aiOf(guard)->currentStateId() == AI_GUARD);
	}
}

TEST_CASE("friendly passage: the returning file waits for the next shoulder to clear")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *guard = w.spawn("Horde", 505, 535, 0.3926990817f);
	Object *column = w.spawn("Horde", 205, 505);
	w.aiOf(guard)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto rank = w.membersOf(guard);
	REQUIRE(rank.size() == 15);
	const auto *soldier = rank[2];
	const Coord3D home = *soldier->getPosition();
	w.aiOf(column)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	// The tail has passed, but the outside soldier still needs room to
	// return. Avoid a sideways detour in the first tick after release.
	w.frames(40);
	CHECK(std::lround(soldier->getPosition()->y) == 558);
	for (int i = 0; i < 10; ++i)
	{
		w.frames(1);
		CHECK(soldier->getPosition()->x == home.x);
	}
	CHECK(soldier->getPosition()->y == home.y);
}

TEST_CASE("friendly passage: only path smoothing tests the guard's reserved slots")
{
	for (auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		MoveWorld w;
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		auto &pf = w.ai->pathfinder();
		Object *guard = w.spawn("Horde", 505, 505);
		Object *column = w.spawn("Horde", 205, 505);
		w.aiOf(guard)->guardHere(GUARDMODE_NORMAL);
		w.frames(9);
		auto *ai = w.aiOf(column);
		const Coord3D start = *column->getPosition(), end{805, 505, 0};
		ai->aiMoveToPosition(end, CMD_FROM_PLAYER);
		w.frames(1);
		const bool enhanced = profile == SimulationProfile::Uber;
		enum class Use { Movement, OptimizePath };
		const auto clear = [&](Use use, bool blocked = false) {
			if (use == Use::OptimizePath)
				return pf.isLinePassableForOptimize(&ai->adapter(), ai->locomotorInfo().validSurfaces, LAYER_GROUND, start, end, blocked);
			return pf.isLinePassable(&ai->adapter(), ai->locomotorInfo().validSurfaces, LAYER_GROUND, start, end, blocked);
		};
		// The memo may see either query first. RW 0x6EE234 only checks goal slots for
		// optimization. A normal march still has to pass the terrain test.
		for (bool optimizedFirst : {true, false})
		{
			Pathfinder::LineMemoScope scope(pf);
			if (optimizedFirst) CHECK(clear(Use::OptimizePath) == enhanced);
			CHECK(clear(Use::Movement));
			CHECK(clear(Use::OptimizePath) == enhanced);
			CHECK_FALSE(clear(Use::OptimizePath, true));
		}
		auto *cell = pf.getCell(LAYER_GROUND, 35, 50);
		REQUIRE(cell);
		cell->setPinched(true);
		CHECK_FALSE(clear(Use::OptimizePath));
		cell->setPinched(false);
		cell->setType(PathfindCell::CELL_WATER);
		CHECK_FALSE(clear(Use::Movement));
		CHECK_FALSE(clear(Use::OptimizePath));
	}
}

TEST_CASE("friendly passage: an angled guard opens from the outside without doubling up on the way back")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *guard = w.spawn("Horde", 505, 505, 0.7853981634f);
	Object *column = w.spawn("Horde", 205, 505);
	w.aiOf(guard)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto rank = w.membersOf(guard);
	REQUIRE(rank.size() == 15);
	std::vector<Coord3D> home;
	for (auto *m : rank) home.push_back(*m->getPosition());
	w.aiOf(column)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	// Track the closest pair during both opening and return. The guards
	// previously closed to 3.9 units while clearing the column.
	float closest = 1000.0f;
	for (int tick = 1; tick <= 80; ++tick)
	{
		w.frames(1);
		for (size_t i = 0; i < rank.size(); ++i)
		{
			for (size_t j = 0; j < i; ++j)
			{
				const auto &a = *rank[i]->getPosition();
				const auto &b = *rank[j]->getPosition();
				const float distance = SimMath::length2d(SimMath::subf32(a.x, b.x), SimMath::subf32(a.y, b.y));
				closest = std::min(closest, distance);
			}
		}
		if (tick == 32)
		{
			CHECK(std::lround(rank[3]->getPosition()->y) == 573);
			CHECK(std::lround(rank[6]->getPosition()->y) == 559);
		}
	}
	CHECK(std::lround(SimMath::mulf32(closest, 10.0f)) == 95);
	CHECK(w.aiOf(guard)->currentStateId() == AI_GUARD);
	for (size_t i = 0; i < rank.size(); ++i)
	{
		CHECK(rank[i]->getPosition()->x == home[i].x);
		CHECK(rank[i]->getPosition()->y == home[i].y);
	}
}

TEST_CASE("friendly passage: a guard beside the centre line opens a lane without swinging back and forth")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *guard = w.spawn("Horde", 505, 520);
	Object *column = w.spawn("Horde", 205, 505);
	w.aiOf(guard)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto rank = w.membersOf(guard);
	REQUIRE(rank.size() == 15);
	w.aiOf(column)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.frames(8);
	std::vector<Coord3D> previous, step(rank.size());
	for (auto *m : rank) previous.push_back(*m->getPosition());
	int reversals = 0;
	for (int t = 8; t < 53; ++t)
	{
		w.frames(1);
		for (size_t i = 0; i < rank.size(); ++i)
		{
			const Coord3D &now = *rank[i]->getPosition();
			const Coord3D d{SimMath::subf32(now.x, previous[i].x), SimMath::subf32(now.y, previous[i].y), 0};
			const auto &last = step[i];
			if (SimMath::sumSquares2(d.x, d.y) > 1.0f && SimMath::sumSquares2(last.x, last.y) > 1.0f &&
				SimMath::addf32(SimMath::mulf32(d.x, last.x), SimMath::mulf32(d.y, last.y)) < 0.0f) ++reversals;
			previous[i] = now;
			step[i] = d;
		}
	}
	CHECK(reversals == 0);
	CHECK(w.aiOf(guard)->currentStateId() == AI_GUARD);
}

TEST_CASE("friendly passage: a departing ally does not open a new lane through idle guards")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *b = w.spawn("Horde", 505, 505);
	Object *a = w.spawn("Horde", 585, 505);
	w.aiOf(b)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	REQUIRE(w.aiOf(b)->currentStateId() == AI_GUARD);
	const auto guards = w.membersOf(b);
	REQUIRE(guards.size() == 15);
	std::vector<Coord3D> home;
	for (auto *m : guards) home.push_back(*m->getPosition());
	w.aiOf(a)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	int displaced = 0;
	for (int tick = 0; tick < 48; ++tick)
	{
		w.frames(1);
		for (size_t i = 0; i < guards.size(); ++i)
		{
			const auto &p = *guards[i]->getPosition();
			if (p.x != home[i].x || p.y != home[i].y) ++displaced;
		}
	}
	CHECK(displaced == 0);
	CHECK(w.aiOf(a)->isIdle());
	// Check arrival in the requested world unit. The mover stops within its goal radius.
	CHECK(std::lround(a->getPosition()->x) == 805);
}

TEST_CASE("friendly passage: a following soldier can shorten its stride instead of swerving")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *lead = w.spawn("Horde", 405, 505);
	Object *follow = w.spawn("Horde", 205, 505);
	w.frames(9);
	w.aiOf(lead)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.aiOf(follow)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.frames(3);
	REQUIRE(w.aiOf(lead)->isMoving());
	REQUIRE(w.aiOf(follow)->isMoving());
	const auto leaders = w.membersOf(lead), followers = w.membersOf(follow);
	REQUIRE(leaders.size() == 15);
	REQUIRE(followers.size() == 15);
	// Probe a stride behind the rear file. A full step leaves five units of
	// clearance. A half step leaves ten, enough for both infantry bodies.
	const auto rear = *leaders[10]->getPosition();
	const Coord3D from{rear.x - 15, rear.y, rear.z};
	const Coord3D goal{from.x + 10, from.y, from.z};
	Coord3D step = goal;
	REQUIRE(w.aiOf(followers[0])->stepBesideModels(from, goal, step));
	CHECK(step.x == from.x + 5);
	CHECK(step.y == from.y);

	// Three units closer, a half stride would crowd the soldier in front.
	const Coord3D nearFile{rear.x - 12, rear.y, rear.z};
	const Coord3D next{nearFile.x + 10, nearFile.y, nearFile.z};
	step = next;
	REQUIRE(w.aiOf(followers[0])->stepBesideModels(nearFile, next, step));
	CHECK(step.x == nearFile.x + 2.5f);
	CHECK(step.y == nearFile.y);

	// When even that short step cannot fit, the first clear turn
	// is one radian. Project onto that direction to avoid swinging
	// a full stride across the neighbouring file.
	const Coord3D tight{rear.x - 11, rear.y, rear.z};
	const Coord3D ahead{tight.x + 10, tight.y, tight.z};
	step = ahead;
	REQUIRE(w.aiOf(followers[0])->stepBesideModels(tight, ahead, step));
	const float c = SimMath::cosf32(-1.0f), s = SimMath::sinf32(-1.0f);
	CHECK(step.x == SimMath::addf32(tight.x, SimMath::mulf32(10.0f, SimMath::mulf32(c, c))));
	CHECK(step.y == SimMath::addf32(tight.y, SimMath::mulf32(10.0f, SimMath::mulf32(s, c))));
}

TEST_CASE("friendly passage: a step sees a soldier who just moved and covers the full stride")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 1000, 1000);
	Object *group = w.spawn("Horde", 205, 505);
	Object *other = w.spawn("Walker", 560, 505);
	w.frames(9);
	const auto members = w.membersOf(group);
	REQUIRE(members.size() == 15);
	auto *ai = w.aiOf(members.front());
	const Coord3D from{505, 505, 0}, goal{509, 505, 0};
	Coord3D step = goal;
	CHECK_FALSE(ai->stepBesideModels(from, goal, step));

	// The tree still has the old cell, 55 units away. Shrinking the tree
	// walk to this small stride would miss the soldier blocking it now.
	const Coord3D close{514, 505, 0};
	other->setPosition(&close);
	REQUIRE(ai->stepBesideModels(from, goal, step));
	CHECK(step.x == from.x);
	CHECK(step.y == from.y);

	const Coord3D farther{541, 505, 0}, longGoal{540, 505, 0};
	other->setPosition(&farther);
	step = longGoal;
	REQUIRE(ai->stepBesideModels(from, longGoal, step));
	// A longer stride needs the second turn to the right.
	CHECK(step.x == SimMath::addf32(from.x, SimMath::mulf32(35.0f, SimMath::cosf32(-0.4f))));
	CHECK(step.y == SimMath::addf32(from.y, SimMath::mulf32(35.0f, SimMath::sinf32(-0.4f))));
}

TEST_CASE("friendly passage: a trailing soldier gives a displaced guard room to return")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	w.logic->partition().setRegion(0, 0, 1000, 1000);
	auto *h = w.spawn("Horde", 205, 505);
	auto *guard = w.spawn("Horde", 494, 445.5f);
	w.frames(9);
	w.aiOf(h)->aiMoveToPosition({875, 505, 0}, CMD_FROM_PLAYER);
	w.frames(3);
	REQUIRE(w.aiOf(h)->isMoving());
	REQUIRE(w.aiOf(guard)->isIdle());
	const auto members = w.membersOf(h);
	const auto guards = w.membersOf(guard);
	REQUIRE(members.size() == 15);
	REQUIRE(guards.size() == 15);
	auto *ai = w.aiOf(members.front());
	ai->mover().clearBlocked();
	const Coord3D start{505, 505, 0}, goal{605, 505, 0}, straight{515, 505, 0}, aside{514, 511.5f, 0};
	REQUIRE(guards[3]->getPosition()->x == aside.x);
	REQUIRE(guards[3]->getPosition()->y == 485.5f);
	guards[3]->setPosition(&aside);
	w.logic->partition().update();
	Coord3D step = straight;
	REQUIRE(ai->stepBesideModels(start, goal, step));
	CHECK(step.x == SimMath::addf32(start.x, SimMath::mulf32(10.0f, SimMath::cosf32(-0.2f))));
	CHECK(step.y == SimMath::addf32(start.y, SimMath::mulf32(10.0f, SimMath::sinf32(-0.2f))));
	// The passing rank can still close a persistent gap. A soldier
	// stuck behind its slot must not wait indefinitely for a guard.
	ai->mover().clearBlocked();
	for (int i = 0; i < 25; ++i) ai->mover().countBlockedFrame();
	step = straight;
	CHECK_FALSE(ai->stepBesideModels(start, goal, step));
	CHECK(step.x == straight.x);
	CHECK(step.y == straight.y);
}

TEST_CASE("friendly passage: a delayed marcher keeps file clearance and an idle rank regains its tighter escape")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 205, 505);
	w.spawn("Walker", 520, 505);
	w.frames(9);
	const auto members = w.membersOf(h);
	REQUIRE(members.size() == 15);
	auto *ai = w.aiOf(members.front());
	ai->mover().clearBlocked();
	for (int tick = 0; tick < 26; ++tick) ai->mover().countBlockedFrame();
	// The previous order has ended. An idle or disengaging rank may use
	// the usual tight escape, which can pass with five units to spare.
	const Coord3D start{505, 505, 0}, goal{565, 505, 0};
	Coord3D step{515, 505, 0};
	REQUIRE(w.aiOf(h)->isIdle());
	CHECK_FALSE(ai->stepBesideModels(start, goal, step));
	CHECK(step.x == 515);
	CHECK(step.y == 505);

	// On the march, a shallow turn keeps the normal catch-up spacing.
	w.aiOf(h)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.frames(3);
	REQUIRE(w.aiOf(h)->isMoving());
	ai->mover().clearBlocked();
	for (int tick = 0; tick < 26; ++tick) ai->mover().countBlockedFrame();
	step = {515, 505, 0};
	REQUIRE(ai->stepBesideModels(start, goal, step));
	CHECK(step.x == SimMath::addf32(start.x, SimMath::mulf32(10.0f, SimMath::cosf32(-0.2f))));
	CHECK(step.y == SimMath::addf32(start.y, SimMath::mulf32(10.0f, SimMath::sinf32(-0.2f))));
}

TEST_CASE("friendly passage: a returning soldier takes a small clear step around adjacent files")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *horde = w.spawn("Horde", 205, 505);
	w.spawn("Walker", 514.5f, 500.5f);
	w.spawn("Walker", 514.5f, 509.5f);
	w.frames(9);
	REQUIRE_FALSE(w.aiOf(horde)->isMoving());
	REQUIRE(w.aiOf(horde)->isIdle());
	const auto soldiers = w.membersOf(horde);
	REQUIRE(soldiers.size() == 15);
	// Neither the full nor the half stride can clear both bodies. The
	// smaller step has room on the right, with a clear slot beyond them.
	const Coord3D start{505, 505, 0}, goal{529, 505, 0};
	Coord3D step{515, 505, 0};
	REQUIRE(w.aiOf(soldiers[0])->stepBesideModels(start, goal, step));
	const float angle = SimMath::mulf32(0.2f, -7.0f);
	CHECK(step.x == SimMath::addf32(start.x, SimMath::mulf32(2.5f, SimMath::cosf32(angle))));
	CHECK(step.y == SimMath::addf32(start.y, SimMath::mulf32(2.5f, SimMath::sinf32(angle))));

	// The same opening must not set off a detour to a taken slot.
	w.spawn("Walker", goal.x, goal.y);
	w.logic->partition().update();
	step = {515, 505, 0};
	REQUIRE(w.aiOf(soldiers[0])->stepBesideModels(start, goal, step));
	CHECK(step.x == start.x);
	CHECK(step.y == start.y);
}

TEST_CASE("friendly passage: a shortening stride keeps pace with the leader in Enhanced")
{
	for (int scene = 0; scene < 3; ++scene)
	{
		CAPTURE(scene);
		const bool follow = scene == 1;
		MoveWorld w;
		w.logic->setSimulationProfile(scene == 0 ? SimulationProfile::Faithful : SimulationProfile::Uber);
		w.buildMap();
		Object *h = w.spawn("Horde", 205, 505);
		w.frames(10);
		w.aiOf(h)->aiMoveToPosition({705, 505, 0}, CMD_FROM_PLAYER);
		w.frames(6);
		const auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		const int walking = AIUpdateInterface::modelConditionBit("MOVING");
		auto *rank = w.hordeOf(h);
		for (auto *m : members)
		{
			REQUIRE(m->testModelCondition(walking));
			// Each slot is one unit ahead. In the third case the leader
			// is still at marching speed, so this is a normal correction.
			Coord3D p = rank->getMemberFormationPosition(m);
			p.x = SimMath::subf32(p.x, 1.0f);
			m->setPosition(&p);
		}
		if (scene != 2) w.aiOf(h)->curLocomotor()->setSpeed(1.0f);
		const float target = rank->getMemberFormationPosition(members.front()).x;
		const auto before = rank->passStats();
		rank->runMemberPass();
		CHECK(rank->passStats().walks - before.walks == (follow ? 15 : 0));
		CHECK(rank->passStats().snaps - before.snaps == (follow ? 0 : 15));
		for (auto *m : members) CHECK(m->testModelCondition(walking) == follow);
		w.frames(1);
		CHECK(members.front()->getPosition()->x == (follow ? target : SimMath::subf32(target, 1.0f)));
	}
}


TEST_CASE("friendly passage: return between offset shoulders without circling or reversing")
{
	for (int scene = 0; scene < 5; ++scene)
	{
		CAPTURE(scene);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		Object *h = w.spawn("Horde", 505, 505);
		w.frames(10);
		const auto row = w.membersOf(h);
		REQUIRE(row.size() == 15);
		auto *rank = w.hordeOf(h);
		Coord3D goal = rank->getMemberFormationPosition(row[0]);
		if (scene == 1) goal.y += 60.0f; // a temporary lane
		if (scene == 3) rank->setMeleeEngaged(true);
		const bool half = scene == 4;
		const Coord3D start{goal.x - (half ? 26.0f : 10.0f), goal.y - (half ? 12.0f : 21.0f), 0};
		const Coord3D a{start.x + (half ? 7.0f : 10.0f), start.y - (half ? 7.0f : 1.0f), 0};
		const Coord3D b{start.x + (half ? 7.0f : -1.0f), start.y + (half ? 12.0f : 9.0f), 0};
		row[0]->setPosition(&start);
		row[1]->setPosition(&a);
		row[2]->setPosition(&b);
		for (size_t i = 3; i < row.size(); ++i)
		{
			const Coord3D far{205, 105.0f + 20.0f * (float)i, 0};
			row[i]->setPosition(i == 3 && scene == 2 ? &goal : &far);
		}
		w.logic->partition().update();
		Coord3D step{start.x + (half ? 9.0f : 5.0f), start.y + (half ? 4.0f : 10.0f), 0};
		REQUIRE(w.aiOf(row[0])->stepBesideModels(start, goal, step));
		if (half)
		{
			// A full turn would send this soldier backwards across the
			// next file. Half the requested step fits straight ahead.
			CHECK(step.x == start.x + 4.5f);
			CHECK(step.y == start.y + 2.0f);
		}
		else
		{
			// Aim down the channel between the two centres. Require the
			// actual slot, an empty destination and a peaceful rank.
			const float s = scene == 0 ? SimMath::divf32(SimMath::length2d(5, 10), SimMath::length2d(9, 8)) : 0.0f;
			CHECK(step.x == SimMath::addf32(start.x, SimMath::mulf32(9, s)));
			CHECK(step.y == SimMath::addf32(start.y, SimMath::mulf32(8, s)));
		}
	}
}
TEST_CASE("friendly passage: the ranks follow a short backward move without turning in Enhanced")
{
	for (const auto profile : {SimulationProfile::Faithful, SimulationProfile::Uber})
	{
		const bool enhanced = profile == SimulationProfile::Uber;
		CAPTURE(enhanced);
		MoveWorld w;
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		Object *h = w.spawn("Horde", 505, 505);
		w.frames(10);
		const auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		std::vector<Coord3D> start;
		for (Object *m : members) start.push_back(*m->getPosition());
		const auto waits = w.hordeOf(h)->passStats().waits;
		w.aiOf(h)->aiMoveToPosition({495, 515, 0}, CMD_FROM_PLAYER);
		// First pass issues the member goals. On the next tick, each
		// Enhanced soldier follows the leader without waiting for a wheel.
		// Original now turns toward the first free cell (main c118a821).
		w.frames(1);
		CHECK(w.hordeOf(h)->passStats().waits - waits == (enhanced ? 0 : 6));
		w.frames(1);
		CHECK(h->getOrientation() == (enhanced ? 0.0f : 0x1.68f3c0p+1f));
		int following = 0;
		for (size_t i = 0; i < members.size(); ++i)
		{
			const Coord3D &p = *members[i]->getPosition();
			if (p.x < start[i].x && p.y > start[i].y) ++following;
		}
		CHECK(following == (enhanced ? 15 : 6));
	}
}

TEST_CASE("friendly passage: a trapped member can return through a gap in a settled friendly rank")
{
	for (int scene = 0; scene < 6; ++scene)
	{
		CAPTURE(scene);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		Object *h = w.spawn("Horde", 205, 505);
		auto *alice = w.players.findPlayerWithName("Alice");
		auto *bob = w.players.findPlayerWithName("Bob");
		alice->setPlayerRelationship(bob, ALLIES);
		bob->setPlayerRelationship(alice, ALLIES);
		Object *source = (scene == 1 || scene == 4) ? w.spawn("Horde", 205, 755, 0, w.teamOf("Bob")) : h;
		w.frames(9);
		REQUIRE(w.aiOf(h)->isIdle());
		const auto own = w.membersOf(h), row = w.membersOf(source);
		REQUIRE(own.size() == 15);
		REQUIRE(row.size() == 15);
		const Coord3D start{505, 505, 0}, goal{532.7f, 505, 0};
		const float gap = scene == 2 ? 6.0f : 7.5f;
		const Coord3D low{512.7f, 505 - gap, 0}, high{512.7f, 505 + gap, 0};
		row[1]->setPosition(&low);
		row[2]->setPosition(&high);
		if (scene == 1) w.hordeOf(source)->setMeleeEngaged(true);
		if (scene == 5) w.hordeOf(h)->setMeleeEngaged(true);
		if (scene == 3) row[3]->setPosition(&goal);
		w.logic->partition().update();
		// The wider gap admits one soldier on the midline only during
		// idle regrouping. Do not squeeze into melee or onto a taken slot.
		Coord3D step{517, 505, 0};
		REQUIRE(w.aiOf(own[0])->stepBesideModels(start, goal, step));
		CHECK(step.x == ((scene == 0 || scene == 4) ? 517.0f : start.x));
		CHECK(step.y == start.y);
	}
}

TEST_CASE("friendly passage: recover a tight home slot without chasing a temporary lane")
{
	for (int scene = 0; scene < 4; ++scene)
	{
		CAPTURE(scene);
		MoveWorld w;
		w.logic->setSimulationProfile(SimulationProfile::Uber);
		w.buildMap();
		Object *h = w.spawn("Horde", 505, 505);
		w.frames(9);
		const auto members = w.membersOf(h);
		REQUIRE(members.size() == 15);
		Object *soldier = members[0];
		Coord3D goal = w.hordeOf(h)->getMemberFormationPosition(soldier);
		if (scene == 1) goal.y += 16.0f; // a temporary lane, not the slot
		const Coord3D start{goal.x - (scene == 3 ? 12.0f : 27.7f), goal.y, 0};
		const Coord3D low{start.x + 7.7f, start.y - 7.5f, 0}, high{start.x + 7.7f, start.y + 7.5f, 0};
		const Coord3D edge{goal.x, goal.y + (scene == 2 ? 7.0f : 8.5f), 0};
		soldier->setPosition(&start);
		members[1]->setPosition(&low);
		members[2]->setPosition(&high);
		members[3]->setPosition(&edge);
		for (size_t i = 4; i < members.size(); ++i)
		{
			const Coord3D far{805, 105.0f + 20.0f * (float)i, 0};
			members[i]->setPosition(&far);
		}
		w.logic->partition().update();
		// Pass between two shoulders on the approach. Do not finish a
		// stride inside the adjacent file, or enter a genuinely taken slot.
		Coord3D step{start.x + 12.0f, start.y, 0};
		REQUIRE(w.aiOf(soldier)->stepBesideModels(start, goal, step));
		CHECK(step.x == (scene == 0 ? start.x + 12.0f : start.x));
		CHECK(step.y == start.y);
	}
}

TEST_CASE("friendly passage: a parked soldier waits without walking in place and resumes when clear")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("Horde", 405, 505);
	Object *b = w.spawn("Horde", 450, 505);
	w.frames(9);
	const auto members = w.membersOf(a);
	REQUIRE(members.size() == 15);
	Object *soldier = members[0];
	const auto home = w.hordeOf(a)->getMemberFormationPosition(soldier);
	// The nearest guard stands five units beyond this slot. Put this soldier
	// just short of it, with enough clearance to stand but not to walk home.
	const Coord3D start{home.x - 4.0f, home.y, home.z};
	soldier->setPosition(&start);
	w.hordeOf(a)->markDirty();
	w.frames(4);
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	for (int tick = 0; tick < 8; ++tick)
	{
		w.frames(1);
		CHECK(soldier->getPosition()->x == start.x);
		CHECK(soldier->getPosition()->y == start.y);
		CHECK_FALSE(soldier->testModelCondition(moving));
	}
	w.aiOf(b)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	w.frames(64);
	CHECK(soldier->getPosition()->x == home.x);
	CHECK(soldier->getPosition()->y == home.y);
	CHECK_FALSE(soldier->testModelCondition(moving));
}

TEST_CASE("friendly passage: a horde engaged in melee never opens lanes for a passing ally")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *marching = w.spawn("Horde", 205, 505);
	Object *fighting = w.spawn("Horde", 505, 565);
	w.frames(9);
	const auto members = w.membersOf(fighting);
	REQUIRE(members.size() == 15);
	std::vector<Coord3D> home;
	for (auto *member : members) home.push_back(*member->getPosition());
	w.hordeOf(fighting)->setMeleeEngaged(true);
	w.aiOf(marching)->aiMoveToPosition({805, 505, 0}, CMD_FROM_PLAYER);
	int displaced = 0;
	for (int tick = 0; tick < 48; ++tick)
	{
		w.frames(1);
		REQUIRE(w.hordeOf(fighting)->meleeEngaged());
		CHECK_FALSE(w.aiOf(marching)->adapter().canPassIdleGuard(w.aiOf(fighting)->adapter()));
		for (size_t i = 0; i < members.size(); ++i)
		{
			const auto &p = *members[i]->getPosition();
			if (p.x != home[i].x || p.y != home[i].y) ++displaced;
		}
	}
	CHECK(displaced == 0);
}

TEST_CASE("friendly passage: guards start opening before a wide allied column arrives")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *b = w.spawn("Horde", 505, 505);
	Object *a = w.spawn("Horde", 205, 505);
	w.aiOf(b)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto guards = w.membersOf(b);
	REQUIRE(guards.size() == 15);
	w.aiOf(a)->aiMoveToPosition({905, 505, 0}, CMD_FROM_PLAYER);
	w.frames(16);
	// The column is still 150 units out. In each rank the centre file
	// has already moved half a spacing, and both sides are opening.
	CHECK(std::lround(a->getPosition()->x) == 355);
	for (int rank = 0; rank < 3; ++rank)
	{
		CHECK(std::lround(guards[rank * 5]->getPosition()->y) == 495);
		CHECK(std::lround(guards[rank * 5 + 1]->getPosition()->y) == 533);
		CHECK(std::lround(guards[rank * 5 + 2]->getPosition()->y) == 477);
	}
	CHECK(w.aiOf(b)->currentStateId() == AI_GUARD);
	CHECK(b->getPosition()->x == 505);
	CHECK(b->getPosition()->y == 505);
}

TEST_CASE("friendly passage: guards make one file of room for a real straggler behind the formation")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *b = w.spawn("Horde", 505, 505);
	Object *a = w.spawn("Horde", 625, 505);
	w.aiOf(b)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto guards = w.membersOf(b), column = w.membersOf(a);
	REQUIRE(guards.size() == 15);
	REQUIRE(column.size() == 15);
	std::vector<Coord3D> home;
	for (auto *guard : guards) home.push_back(*guard->getPosition());
	// The nominal rear is already clear. One soldier is still approaching
	// from the other side, as after a tight turn around an obstacle.
	Object *last = column[10];
	Coord3D from = *last->getPosition();
	from.x = 435;
	from.y = 505;
	last->setPosition(&from);
	w.hordeOf(a)->markDirty();
	w.aiOf(a)->aiMoveToPosition({905, 505, 0}, CMD_FROM_PLAYER);
	for (int tick = 1; tick <= 20; ++tick)
	{
		w.frames(1);
		CHECK(last->getPosition()->y == 505);
		for (size_t i = 0; i < guards.size(); ++i)
		{
			const auto &p = *guards[i]->getPosition();
			if (home[i].y != 505 || tick == 20)
			{
				CHECK(p.x == home[i].x);
				CHECK(p.y == home[i].y);
			}
			else if (tick == 7)
			{
				CHECK(p.y == 515);
			}
		}
	}
	CHECK(w.aiOf(b)->currentStateId() == AI_GUARD);
}

TEST_CASE("friendly passage: an offset crossing opens both sides and blocked guards wait for their neighbours")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *b = w.spawn("Horde", 505, 505);
	Object *a = w.spawn("Horde", 205, 525);
	w.aiOf(b)->guardHere(GUARDMODE_NORMAL);
	w.frames(9);
	const auto guards = w.membersOf(b);
	REQUIRE(guards.size() == 15);
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	w.aiOf(a)->aiMoveToPosition({905, 525, 0}, CMD_FROM_PLAYER);
	// One file of guards starts on the far side of the path. Keep it
	// there instead of dragging it through the incoming column.
	w.frames(27);
	CHECK(std::lround(guards[3]->getPosition()->y) == 582);
	CHECK(std::lround(guards[4]->getPosition()->y) == 457);
	for (int i : {0, 2})
	{
		const auto before = *guards[i]->getPosition();
		CHECK_FALSE(guards[i]->testModelCondition(moving));
		w.frames(1);
		CHECK(guards[i]->getPosition()->x == before.x);
		CHECK(guards[i]->getPosition()->y == before.y);
		CHECK_FALSE(guards[i]->testModelCondition(moving));
	}
	w.frames(35);
	for (auto *guard : guards)
	{
		const auto home = w.hordeOf(b)->getMemberFormationPosition(guard);
		CHECK(guard->getPosition()->x == home.x);
		CHECK(guard->getPosition()->y == home.y);
		CHECK_FALSE(guard->testModelCondition(moving));
	}
}

TEST_CASE("friendly passage: a new horde keeps its first placement until the formation refresh")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 205, 505);
	auto &pf = w.aiOf(h)->world().pathfinder();
	for (int x = 13; x <= 27; ++x)
		pf.getCell(LAYER_GROUND, x, 53)->setPinched(true);

	const auto members = w.membersOf(h);
	REQUIRE(members.size() == 15);
	auto *ai = w.aiOf(members[8]);
	w.frames(1);
	// First, the original adjustment brings two soldiers onto the same file.
	REQUIRE(w.hordeOf(h)->formationRefreshFrame() == 0);
	REQUIRE(ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH);
	CHECK(ai->mover().goalPosition().x == 205);
	CHECK(ai->mover().goalPosition().y == 522.5f);

	// After the first refresh the outer soldier can use the gap next door.
	w.frames(29);
	CHECK(members[8]->getPosition()->x == 195);
	CHECK(members[8]->getPosition()->y == 515);
	CHECK_FALSE(members[8]->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
}

TEST_CASE("friendly passage: an impassable formation centre keeps the original fallback")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 205, 505);
	w.frames(9);
	const auto members = w.membersOf(h);
	REQUIRE(members.size() == 15);
	auto &pf = w.aiOf(h)->world().pathfinder();
	// The centre itself is now in water. Vacancies on either bank
	// are not valid alternatives for a soldier trying to reach it.
	for (int x = 13; x <= 27; ++x)
		pf.getCell(LAYER_GROUND, x, 50)->setType(PathfindCell::CELL_WATER);
	auto *group = w.hordeOf(h);
	Object *soldier = members.front();
	Coord3D fallback = group->getMemberFormationPosition(soldier);
	REQUIRE_FALSE(group->adjustMemberDestination(*soldier, fallback));
	CHECK(fallback.x == 200.5f);
	CHECK(fallback.y == 500.5f);
	group->runMemberPass();
	const auto &mover = w.aiOf(soldier)->mover();
	REQUIRE(mover.goalType() == AIGOAL_EXPLICIT_WITH_PATH);
	CHECK(mover.goalPosition().x == fallback.x);
	CHECK(mover.goalPosition().y == fallback.y);
}

TEST_CASE("friendly passage: guards beside a barrier find separate ground and return to their own slots")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *h = w.spawn("Horde", 205, 505);
	w.frames(9);
	const auto members = w.membersOf(h);
	REQUIRE(members.size() == 15);
	REQUIRE(w.aiOf(h)->isIdle());
	auto &pf = w.aiOf(h)->world().pathfinder();
	const auto wall = [&](bool on) {
		for (int x = 13; x <= 27; ++x)
			pf.getCell(LAYER_GROUND, x, 53)->setPinched(on);
	};
	// The obstacle cuts off the two files on one side. Sliding to the
	// centre leaves soldier 8 walking into the next file indefinitely.
	wall(true);
	w.frames(30);
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	const Coord3D shifted[] = {
		{223.75f, 523.75f, 0}, {215, 515, 0}, {205, 523.75f, 0},
		{195, 515, 0}, {186.25f, 523.75f, 0}, {175, 515, 0}
	};
	for (int refresh = 0; refresh < 2; ++refresh)
	{
		for (size_t i = 0; i < members.size(); ++i)
		{
			CAPTURE(i);
			Object *soldier = members[i];
			const auto home = w.hordeOf(h)->getMemberFormationPosition(soldier);
			const int file = static_cast<int>(i % 5);
			const bool blocked = file == 1 || file == 3;
			const auto &expected = blocked ? shifted[2 * (i / 5) + (file == 3 ? 1 : 0)] : home;
			CHECK(soldier->getPosition()->x == expected.x);
			CHECK(soldier->getPosition()->y == expected.y);
			CHECK_FALSE(soldier->testModelCondition(moving));
		}
		w.frames(6);
	}
	wall(false);
	w.frames(30);
	for (auto *soldier : members)
	{
		const auto home = w.hordeOf(h)->getMemberFormationPosition(soldier);
		CHECK(soldier->getPosition()->x == home.x);
		CHECK(soldier->getPosition()->y == home.y);
		CHECK_FALSE(soldier->testModelCondition(moving));
	}
}

TEST_CASE("friendly passage: a clear slot behind a blocked approach stays live without restarting the walk")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	Object *a = w.spawn("Horde", 205, 505);
	Object *b = w.spawn("Horde", 605, 505);
	w.frames(9);
	const auto own = w.membersOf(a), other = w.membersOf(b);
	REQUIRE(own.size() == 15);
	REQUIRE(other.size() == 15);
	Object *soldier = own[0];
	const auto home = w.hordeOf(a)->getMemberFormationPosition(soldier);
	const Coord3D start{home.x + 25, home.y, home.z};
	soldier->setPosition(&start);
	// Hold a stationary ring around the soldier for two attempts.
	// Its destination is open and the nearest guard is 15 units from it.
	const Coord3D around[] = {
		{start.x - 10, start.y, 0}, {start.x + 10, start.y, 0},
		{start.x, start.y - 10, 0}, {start.x, start.y + 10, 0}
	};
	for (int i = 0; i < 4; ++i) other[i]->setPosition(&around[i]);
	w.logic->partition().update();
	const int moving = AIUpdateInterface::modelConditionBit("MOVING");
	auto *ai = w.aiOf(soldier);
	w.hordeOf(a)->runMemberPass();
	for (int step = 0; step < 2; ++step)
	{
		ai->hordeMemberUpdate();
		w.hordeOf(a)->runMemberPass();
		CHECK(soldier->getPosition()->x == start.x);
		CHECK(soldier->getPosition()->y == start.y);
		CHECK_FALSE(soldier->testModelCondition(moving));
		CHECK(ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH);
		CHECK(ai->mover().goalPosition().x == home.x);
		CHECK(ai->mover().goalPosition().y == home.y);
	}
	for (int i = 0; i < 4; ++i)
	{
		auto slot = w.hordeOf(b)->getMemberFormationPosition(other[i]);
		other[i]->setPosition(&slot);
	}
	w.logic->partition().update();
	ai->hordeMemberUpdate();
	CHECK(soldier->testModelCondition(moving));
	CHECK(soldier->getPosition()->x == start.x - 11); // The fixture moves at 55 units per second, with five ticks per second.
	CHECK(soldier->getPosition()->y == start.y);
	w.frames(8);
	CHECK(soldier->getPosition()->x == home.x);
	CHECK(soldier->getPosition()->y == home.y);
	CHECK_FALSE(soldier->testModelCondition(moving));
}

TEST_CASE("friendly passage: keep a blocked ground route through the bend and return to the slot")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.spawn("Block", 485, 505);
	w.buildMap();
	Object *rank = w.spawn("Horde", 685, 505);
	w.frames(9);
	const auto row = w.membersOf(rank);
	REQUIRE(row.size() == 15);
	Object *soldier = row[0];
	auto *formation = w.hordeOf(rank);
	auto *ai = w.aiOf(soldier);
	auto &pathfinder = w.ai->pathfinder();
	const auto home = formation->getMemberFormationPosition(soldier);
	const Coord3D start{437, 506, 0};
	soldier->setPosition(&start);
	w.logic->partition().update();
	formation->runMemberPass();
	REQUIRE(pathfinder.validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &start));
	REQUIRE(pathfinder.isLineBlocked(&ai->adapter(), ai->locomotorInfo().validSurfaces, LAYER_GROUND, start, home));

	w.frames(1);
	REQUIRE(ai->mover().path() != nullptr);
	CHECK(ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH);
	CHECK(ai->mover().goalPosition().x == home.x);
	CHECK(ai->mover().goalPosition().y == home.y);
	const Coord3D turn = *soldier->getPosition();
	w.frames(1);
	CHECK(ai->mover().goalType() == AIGOAL_EXPLICIT_WITH_PATH);
	CHECK(ai->mover().path() != nullptr);
	CHECK_FALSE((soldier->getPosition()->x == turn.x && soldier->getPosition()->y == turn.y));

	w.frames(40);
	CHECK(ai->mover().path() == nullptr);
	CHECK(soldier->getPosition()->x == home.x);
	CHECK(soldier->getPosition()->y == home.y);
	CHECK_FALSE(soldier->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
}

TEST_CASE("friendly passage: displaced files round a structure without jumping ahead")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.spawn("Block", 485, 505);
	w.spawn("Block", 575, 545);
	w.buildMap();
	Object *rank = w.spawn("Horde", 685, 505);
	w.frames(9);
	const auto row = w.membersOf(rank);
	REQUIRE(row.size() == 15);
	auto *formation = w.hordeOf(rank);
	Coord3D previous[] = {{437, 546, 0}, {432, 557, 0}, {427, 568, 0}};
	for (int i = 0; i < 3; ++i) row[i]->setPosition(&previous[i]);
	w.logic->partition().update();
	formation->runMemberPass();
	int blocked = 0;
	int jumped = 0;
	for (int tick = 0; tick < 60; ++tick)
	{
		w.frames(1);
		for (int i = 0; i < 3; ++i)
		{
			auto *ai = w.aiOf(row[i]);
			const Coord3D here = *row[i]->getPosition();
			if (!w.ai->pathfinder().validMovementPosition(&ai->adapter(), ai->locomotorInfo(), LAYER_GROUND, &here)) ++blocked;
			const float stride = SimMath::length2d(SimMath::subf32(here.x, previous[i].x), SimMath::subf32(here.y, previous[i].y));
			// tolerance: the fixture walks 55 units/s at 5 Hz plus rounding of the two world coordinates.
			if (stride > 11.001f) ++jumped;
			previous[i] = here;
		}
	}
	CHECK(blocked == 0);
	CHECK(jumped == 0);
	for (int i = 0; i < 3; ++i)
	{
		const auto home = formation->getMemberFormationPosition(row[i]);
		CHECK(row[i]->getPosition()->x == home.x);
		CHECK(row[i]->getPosition()->y == home.y);
		CHECK_FALSE(row[i]->testModelCondition(AIUpdateInterface::modelConditionBit("MOVING")));
	}
}

TEST_CASE("friendly passage: a detour gives way to a clear slot on the other side")
{
	MoveWorld w;
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.spawn("Block", 485, 505);
	w.buildMap();
	Object *rank = w.spawn("Horde", 685, 505);
	w.frames(9);
	const auto row = w.membersOf(rank);
	REQUIRE(row.size() == 15);
	Object *soldier = row[0];
	auto *formation = w.hordeOf(rank);
	auto *ai = w.aiOf(soldier);
	const Coord3D start{437, 506, 0};
	soldier->setPosition(&start);
	w.logic->partition().update();
	formation->runMemberPass();
	w.frames(2);
	REQUIRE(ai->mover().path() != nullptr);
	const Coord3D west{285, 505, 0};
	rank->setPosition(&west);
	w.logic->partition().update();
	const auto home = formation->getMemberFormationPosition(soldier);
	formation->runMemberPass();
	w.frames(1);
	CHECK(ai->mover().path() == nullptr);
	formation->runMemberPass();
	CHECK(ai->mover().goalPosition().x == home.x);
	CHECK(ai->mover().goalPosition().y == home.y);
}
