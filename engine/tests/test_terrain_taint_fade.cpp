// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "GameClient/TerrainTaintFade.h"

TEST_CASE("Preloaded taint texture preserves its neutral interior, custom border and first-cast fade")
{
	TerrainTaintFade fade;
	std::uint8_t rgba[4 * 3 * 4]{};
	fade.prepare(2, 1, 17, rgba);
	CHECK_FALSE(fade.active());
	for (int cell = 0; cell < 12; ++cell)
	{
		const bool inside = cell == 5 || cell == 6;
		for (int c = 0; c < 4; ++c)
		{
			CHECK(rgba[cell * 4 + c] == (inside ? (c == 3 ? 128 : 255) : 17));
		}
	}
	const std::uint8_t paint[]{ 0, 128 };
	fade.target(2, paint, false, false);
	CHECK(fade.level(0) == 128);
	int writes = 0;
	CHECK(fade.advance(250, [&](std::size_t i, std::uint8_t value) {
		CHECK(i == 0u);
		CHECK(value == 112);
		++writes;
	}));
	CHECK(writes == 1);
	CHECK(fade.level(1) == 128);
}

TEST_CASE("Taint and wood fade from neutral at 64 levels per second, even above 64 Hz")
{
	TerrainTaintFade fade;
	const std::uint8_t paint[]{ 0, 255, 128 };
	fade.target(3, paint, true, false);
	auto write = [](std::size_t, std::uint8_t) {};
	CHECK(fade.level(0) == 128);
	CHECK_FALSE(fade.advance(5, write));
	for (int i = 1; i < 200; ++i)
	{
		fade.advance(5, write);
	}
	CHECK(fade.level(0) == 64);
	CHECK(fade.level(1) == 192);
	CHECK(fade.level(2) == 128);
	int writes = 0;
	CHECK(fade.advance(1000, [&](std::size_t, std::uint8_t) { ++writes; }));
	CHECK(writes == 2);
	CHECK(fade.level(0) == 0);
	CHECK(fade.level(1) == 255);
	CHECK_FALSE(fade.active());
	CHECK_FALSE(fade.advance(10, write));
}

TEST_CASE("Overpaint goes through neutral, clear fades out and recast continues from displayed levels")
{
	TerrainTaintFade fade;
	const std::uint8_t land[]{ 0 };
	const std::uint8_t wood[]{ 255 };
	auto write = [](std::size_t, std::uint8_t) {};
	fade.target(1, land, true, true);
	CHECK(fade.level(0) == 0);
	fade.target(1, wood, false, false);
	fade.advance(4000, write); // cap 128 per render
	CHECK(fade.level(0) == 128);
	fade.advance(2000, write);
	CHECK(fade.level(0) == 255);
	fade.target(1, nullptr, false, false);
	fade.advance(1000, write);
	CHECK(fade.level(0) == 191);
	fade.target(1, land, false, false);
	fade.advance(500, write);
	CHECK(fade.level(0) == 159);
	fade.target(1, nullptr, false, false);
	fade.advance(500, write);
	CHECK(fade.level(0) == 128);
	CHECK_FALSE(fade.active());
}
