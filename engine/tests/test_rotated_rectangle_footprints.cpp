// OpenBFME unit tests. GPL-3.0.
// The cells a turned LARGE_RECTANGLE_PATHFIND unit covers (RW 0x8E216E / 0x8E1E64, RW 0x6F0195 / 0x6ECC06; BFME2 0x8DDDA4 / 0x8DDA9A), and its reservations
// and destination check with them. The expected rows are RotWK's own: its code run on these inputs (a CPU emulator over game.dat); BFME2's gives the same.

#include "doctest.h"
#include "PathfindTestUtil.h"

#include "GameLogic/AI/AIPathfindRectangle.h"
#include "GameLogic/SimMath.h"

using namespace pathtest;

namespace
{
class AiTestObject : public TestObject
{
public:
	bool getAILocomotorInfo(PathfindLocomotorInfo &out) const override
	{
		out.validSurfaces = LOCOMOTORSURFACE_GROUND;
		return true;
	}
};

struct Row
{
	int y, first, last;
	bool operator==(const Row &o) const { return y == o.y && first == o.first && last == o.last; }
};

const float kStep = 0.5235988f; // RW 0xBDE914: one of the twelve headings

std::vector<Row> rowsOf(int width, int height, float angle, int &answer, int &cells)
{
	std::vector<Row> rows;
	cells = 0;
	const ICoord2D at{ 50, 50 };
	answer = PathfindRectangle::fill(at, width, height, angle, [&](int x, int y) {
		++cells;
		if (rows.empty() || rows.back().y != y)
		{
			rows.push_back(Row{ y, x, x });
		}
		rows.back().last = x;
		return 0;
	});
	return rows;
}

// an Elven warship's box: 200 x 60 units, 20 x 6 cells
AiTestObject ship(PathfindObjectID id, float x, float y, float angle)
{
	AiTestObject o;
	o.id = id;
	o.pos = Coord3D{ x, y, 0.0f };
	o.angle = angle;
	o.mobile = true;
	o.kinds = { PK_LARGE_RECTANGLE_PATHFIND, PK_SHIP };
	o.geometry.type = PATHFIND_GEOMETRY_BOX;
	o.geometry.majorRadius = 100.0f;
	o.geometry.minorRadius = 30.0f;
	return o;
}
} // namespace

TEST_CASE("rotated rectangle: the covered cells are RotWK's, row by row (RW 0x8E216E, 0x8E1E64)")
{
	int answer = 7, cells = 0;
	CHECK(rowsOf(20, 6, 0.0f, answer, cells) == std::vector<Row>{ { 47, 40, 59 }, { 48, 40, 59 }, { 49, 40, 59 }, { 50, 40, 59 }, { 51, 40, 59 }, { 52, 40, 59 } });
	CHECK(answer == 0);
	CHECK(cells == 120);
	const std::vector<Row> thirty{ { 42, 42, 43 }, { 43, 41, 45 }, { 44, 41, 46 }, { 45, 40, 48 }, { 46, 39, 50 }, { 47, 40, 52 }, { 48, 42, 54 }, { 49, 43, 55 },
		{ 50, 45, 57 }, { 51, 47, 59 }, { 52, 49, 60 }, { 53, 51, 59 }, { 54, 52, 59 }, { 55, 54, 58 }, { 56, 56, 57 } };
	CHECK(rowsOf(20, 6, kStep, answer, cells) == thirty);
	CHECK(cells == 135);
	std::vector<Row> north;
	for (int y = 40; y <= 60; ++y)
	{
		north.push_back(Row{ y, 47, 53 });
	}
	CHECK(rowsOf(20, 6, SimMath::mulf32(3.0f, kStep), answer, cells) == north);
	CHECK(cells == 147);
	// 210 degrees is the rectangle of 30 degrees, but the highest row skips the first corner: RotWK leaves out the last four rows
	CHECK(rowsOf(20, 6, SimMath::mulf32(7.0f, kStep), answer, cells) == std::vector<Row>(thirty.begin(), thirty.begin() + 11));
	CHECK(cells == 111);
}

TEST_CASE("rotated rectangle: one row of cells covers nothing unturned, and a visitor's answer ends the walk (RW 0x8E1EF1, 0x8E2065)")
{
	int answer = 7, cells = 0;
	CHECK(rowsOf(5, 1, 0.0f, answer, cells).empty());
	CHECK(answer == -1);
	CHECK(rowsOf(5, 1, kStep, answer, cells) == std::vector<Row>{ { 48, 48, 49 }, { 49, 48, 51 }, { 50, 50, 52 } });
	CHECK(answer == 0);
	CHECK(rowsOf(1, 1, kStep, answer, cells) == std::vector<Row>{ { 50, 50, 50 } });
	int visited = 0;
	CHECK(PathfindRectangle::fill(ICoord2D{ 50, 50 }, 20, 6, 0.0f, [&](int, int) { return ++visited == 3 ? 9 : 0; }) == 9);
	CHECK(visited == 3);
}

TEST_CASE("rotated rectangle: a ship that faces north reserves the cells under it, not the box of one that faces east (RW 0x8E231B)")
{
	SyntheticTerrain terrain(100, 100);
	TestWorld world;
	Pathfinder pf(testConfig(), &world);
	pf.newMap(terrain);
	AiTestObject o = ship(3, 505.0f, 505.0f, SimMath::mulf32(3.0f, kStep));
	world.objects[3] = &o;
	REQUIRE(pf.updatePos(o));
	const auto held = [&](int x, int y) { return pf.cellAt(x, y)->hasOccupants(OCC_POSITION); };
	int count = 0;
	for (int x = 0; x < 100; ++x)
	{
		for (int y = 0; y < 100; ++y)
		{
			count += held(x, y) ? 1 : 0;
		}
	}
	CHECK(count == 147);
	CHECK(held(50, 60)); // its bow
	CHECK_FALSE(held(41, 50)); // abeam: the unturned box held it
	pf.removePos(o);
	CHECK_FALSE(held(50, 60));
}

TEST_CASE("rotated rectangle: the destination check turns the rectangle by the unit's goal heading (RW 0x6F1913 .. 0x6F1922)")
{
	SyntheticTerrain terrain(100, 100);
	TestWorld world;
	Pathfinder pf(testConfig(), &world);
	pf.newMap(terrain);
	AiTestObject first = ship(3, 505.0f, 505.0f, 0.0f), second = ship(4, 205.0f, 205.0f, 0.0f);
	world.objects[3] = &first;
	world.objects[4] = &second;
	const float north = SimMath::mulf32(3.0f, kStep);
	const Coord3D goal{ 505.0f, 505.0f, 0.0f }, away{ 205.0f, 805.0f, 0.0f };
	pf.updateGoalAngle(first, &goal, north, LAYER_GROUND);
	pf.updateGoalAngle(second, &away, north, LAYER_GROUND);
	const auto free = [&](int x) { return pf.checkDestination(&second, x, 50, LAYER_GROUND, 4, true); };
	// both seven cells wide when they face north: 47 .. 53 and x - 3 .. x + 3
	CHECK_FALSE(free(56));
	CHECK(free(57));
	CHECK(free(43));
	CHECK_FALSE(free(44));
}
