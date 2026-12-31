// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/PassengerFlight.h"

TEST_CASE("A released passenger follows the last bone velocity until ground contact")
{
	PassengerFlight flight;
	flight.gravity = 64;
	flight.sample({ 0, 0, 100 }, 0);
	flight.velocity = { 32, 0, 16 };
	REQUIRE(flight.release(92));
	auto slope = [](float x, float) { return 92.0f + 0.25f * x; };
	CHECK(flight.velocity.x == 16.0f);
	CHECK(flight.velocity.z == 12.0f);
	flight.step(0.25, slope);
	// tolerance: client integration subdivides at 60 Hz using float positions.
	CHECK(std::abs(flight.position.z - 101.0f) < 0.001f);
	CHECK_FALSE(flight.landed);
	flight.step(1.0, slope);
	REQUIRE(flight.landed);
	CHECK(flight.position.z == slope(flight.position.x, 0));
	const float x = flight.position.x;
	flight.step(2.0, slope);
	CHECK(flight.position.x == x);
}

TEST_CASE("Passenger motion ignores ground-level releases and clears stale launch velocity")
{
	PassengerFlight flight;
	flight.gravity = 64;
	flight.sample({ 0, 0, 0 }, 0);
	CHECK_FALSE(flight.release(0));
	flight.sample({ 2, 2, 2 }, 0.05);
	flight.sample({ 200, 200, 200 }, 0.5);
	CHECK(flight.velocity.x == 0.0f);
	CHECK(flight.velocity.y == 0.0f);
	CHECK(flight.velocity.z == 0.0f);
}
