// OpenBFME unit tests. GPL-3.0.
// Locomotor flag 0x20 (OVER_WATER, RW 0x5E742E): a HOVER unit over water holds it, so a game saved then must load.

#include "doctest.h"

#include "MoveTestUtil.h"

#include <cstdint>
#include <string>
#include <vector>

TEST_CASE("hover save: a game saved while a HOVER unit is over water loads to the same state, and the unit leaves the water as before")
{
	movetest::MoveWorld w;
	const std::string error = w.w.load("Locomotor TestHoverLoco\n Surfaces = AIR\n TurnTime = 500\n Acceleration = 2000\n Braking = 2000\n"
		" ZAxisBehavior = NO_Z_MOTIVE_FORCE\n Appearance = HOVER\nEnd\n"
		"Object TestHoverUnit\n KindOf = SELECTABLE\n Behavior = AIUpdateInterface AITag\n End\n"
		" LocomotorSet\n  Locomotor = TestHoverLoco\n  Condition = SET_NORMAL\n  Speed = 55\n End\nEnd\n");
	REQUIRE_MESSAGE(error.empty(), error);
	w.terrain.water.push_back({ 350.0f, 0.0f, 600.0f, 1000.0f, 10.0f });
	w.buildMap();
	Object *unit = w.spawn("TestHoverUnit", 300, 300);
	const ObjectID id = unit->getID();
	w.frames(2);
	w.aiOf(unit)->aiMoveToPosition(Coord3D{ 800, 300, 0 }, CMD_FROM_PLAYER);
	const auto overWater = [&] { return (w.aiOf(w.logic->findObjectByID(id))->curLocomotor()->flags() & LOCOMOTOR_FLAG_OVER_WATER) != 0; };
	CHECK_FALSE(overWater());
	int frames = 0;
	while (!overWater() && frames < 200)
	{
		w.frames(1);
		++frames;
	}
	REQUIRE(overWater());

	const std::uint32_t hash = w.logic->computeStateHash();
	std::string failure;
	std::vector<std::uint8_t> saved;
	REQUIRE_MESSAGE(w.logic->saveSnapshot(saved, &failure), failure);
	REQUIRE_MESSAGE(w.logic->loadSnapshot(saved, &failure), failure);
	CHECK(w.logic->computeStateHash() == hash);
	CHECK(overWater());
	w.frames(200);
	CHECK_FALSE(overWater());
}
