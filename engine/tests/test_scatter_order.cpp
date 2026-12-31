// OpenBFME. GPL-3.0. Exercise the player order through the lockstep command list.
#include "doctest.h"
#include "MoveTestUtil.h"
#include "SyntheticHudTestUtil.h"
#include "GameLogic/AI/AIGroup.h"

TEST_CASE("scatter: X sends one untargeted order for the current selection")
{
	synthetichud::Rig r;
	r.bind(CMSG_META_SCATTER, KEY_X, MOD_NONE);
	auto *fighter = r.place("TestFighter", 100, 100);
	r.click(100, 100);
	r.selected({ fighter->getID() });
	r.drain();
	r.press(KEY_X);
	REQUIRE(r.commands.messages().size() == 1u);
	const auto &order = r.commands.messages().front();
	CHECK(order.getType() == MSG_DO_SCATTER);
	CHECK(order.getArgumentCount() == 0);
}

TEST_CASE("scatter: a selected pair moves four bounding radii away from the common center")
{
	for (auto profile : { SimulationProfile::Faithful, SimulationProfile::Uber })
	{
		movetest::MoveWorld w(160, 160);
		w.logic->setSimulationProfile(profile);
		w.buildMap();
		auto *west = w.spawn("Walker", 505, 505);
		auto *east = w.spawn("Walker", 705, 505);
		auto *other = w.spawn("Walker", 905, 505);
		w.frames(2);
		const int player = w.playerIndex("Alice");
		w.select(player, { west, east });
		w.send(GameMessage(MSG_DO_SCATTER, player));
		w.frames(1);
		CHECK(w.dispatcher.errors().empty());
		CHECK(w.aiOf(west)->machineGoalPosition().x == 473.0f);
		CHECK(w.aiOf(east)->machineGoalPosition().x == 737.0f);
		w.frames(20);
		CHECK(other->getPosition()->x == 905.0f);
		CHECK(other->getPosition()->y == 505.0f);
	}
}

TEST_CASE("scatter: a held unit does not pull the center away from a lone mover")
{
	movetest::MoveWorld w(160, 160);
	w.buildMap();
	auto *mover = w.spawn("Walker", 505, 505);
	auto *held = w.spawn("Walker", 705, 505);
	w.frames(2);
	held->setDisabled(DISABLED_HELD, 100);
	const int player = w.playerIndex("Alice");
	w.select(player, { mover, held });
	w.send(GameMessage(MSG_DO_SCATTER, player));
	w.frames(1);
	CHECK(w.aiOf(mover)->machineGoalPosition().x == 537.0f);
	CHECK(w.aiOf(mover)->machineGoalPosition().y == 505.0f);
	CHECK(w.aiOf(held)->isIdle());
}

TEST_CASE("scatter: a unit refusing the move keeps its pathfinder reservation")
{
	movetest::MoveWorld w(160, 160);
	w.buildMap();
	auto *mover = w.spawn("Walker", 505, 505);
	auto *refused = w.spawn("Walker", 705, 505);
	w.frames(2);
	SUBCASE("player orders disabled") { w.aiOf(refused)->setPreventPlayerCommands(true); }
	SUBCASE("paralyzed") { refused->setDisabled(DISABLED_PARALYZED, 100); }
	auto &pf = w.ai->pathfinder();
	Coord3D old{ 805.0f, 805.0f, 0.0f };
	pf.updateGoal(w.ai->adapterFor(*refused), &old, LAYER_GROUND);
	REQUIRE(pf.cellAt(80, 80)->isOccupiedBy(OCC_GROUND_GOAL, refused->getID()));
	// Check immediately, before a later AI update can refresh the goal.
	AIGroup group(*w.logic, { mover->getID(), refused->getID() });
	group.groupScatter(CMD_FROM_PLAYER);
	CHECK(pf.cellAt(80, 80)->isOccupiedBy(OCC_GROUND_GOAL, refused->getID()));
	CHECK(w.aiOf(mover)->machineGoalPosition().x == 473.0f);
}

TEST_CASE("scatter: two selected battalions move apart as groups")
{
	movetest::MoveWorld w(200, 200);
	w.logic->setSimulationProfile(SimulationProfile::Uber);
	w.buildMap();
	auto *west = w.spawn("Horde", 805, 1005);
	auto *east = w.spawn("Horde", 1205, 1005);
	w.frames(12);
	const int player = w.playerIndex("Alice");
	w.select(player, { west, east });
	w.send(GameMessage(MSG_DO_SCATTER, player));
	w.frames(1);
	CHECK(w.dispatcher.errors().empty());
	CHECK(w.aiOf(west)->lastCommandSource() == CMD_FROM_PLAYER);
	CHECK(w.aiOf(east)->lastCommandSource() == CMD_FROM_PLAYER);
	w.frames(65);
	// tolerance: formation reorientation and pathfinding can change arrival coordinates. Both groups must pass their starting edges.
	CHECK(west->getPosition()->x < 755.0f);
	// tolerance: the same physical separation in the opposite direction.
	CHECK(east->getPosition()->x > 1255.0f);
	CHECK(w.membersOf(west).size() == 15u);
	CHECK(w.membersOf(east).size() == 15u);
}
