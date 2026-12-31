// OpenBFME unit tests. GPL-3.0. The exact arithmetic of the simulation's geometry: vector lengths, the arc cosine, the terrain height and its normal, the
// standing water, contact points and the partition manager's distance types. Synthetic data only.
//
// Target facts (both games ship the same MSVCR71.dll, md5 86f1895ae8c5e8b17d99ece768a70732; RotWK 2.01 game.dat md5 daed3668006cd90f01c34e5a7da1901f,
// BFME2 1.06 game.dat md5 34391b253b0ee12d6cec1178f46d3bf9). Every rule here is the same in both games:
//   * Coord3D::length RW 0x403111 / BFME2 0x403571 -> MSVCR71 sqrt 0x7C34437A; acos 0x7C34394E; both keep the caller's 24-bit precision control.
//   * Coord3D::GetLengthEstimate RW 0x4035AC / BFME2 0x403ACE.
//   * the height map's height and normal RW 0x46A575 / BFME2 0x46AD6A. The expected bits below come from these instructions run on a real x87 at 24-bit
//     precision, not from the port.
//   * TerrainLogic::isUnderwater RW 0x67DAE6 / BFME2 0x67D77D, the area search 0x681F0A / 0x68170E, the point test 0x70E911 / 0x70D111.
//   * GeometryInfo::getBestContactPoint RW 0xAD30E0 / BFME2 0xABEF80, the aim place 0xAD25B0 / 0xABE450, the constructor 0x450429 / 0x450B74, the world centre
//     0x68C9AC / 0x68C2DD.
//   * the partition manager's distance functions by type: RW 0xDBDAF8 = { 0xA3A7A0, 0xA3AE50, 0xA3A7D0, 0xA3AEB0, 0xA3C7D0 }, BFME2 0xDD7EC0 = { 0xA26A30,
//     0xA270D0, 0xA26A60, 0xA27130, 0xA28A60 }: 1 is the 2D distance to the bounding circle, 2 the 3D distance to the position.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "LogicTestUtil.h"

#include "Common/Thing/ThingTemplate.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameLogic/FindPositionAround.h"
#include "GameLogic/LengthEstimate.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Map/TerrainPathfindSource.h"
#include "GameLogic/Module/DelayedLuaEventUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/System/ShroudManager.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
std::uint32_t bits(float v)
{
	std::uint32_t u;
	std::memcpy(&u, &v, sizeof u);
	return u;
}

std::uint64_t bits64(double v)
{
	std::uint64_t u;
	std::memcpy(&u, &v, sizeof u);
	return u;
}

float real(std::uint32_t u)
{
	float v;
	std::memcpy(&v, &u, sizeof v);
	return v;
}

// a height map without a border; 25.6 raw units are one world unit (scale 0.0390625)
WorldHeightMap heightMap(int width, int height)
{
	WorldHeightMap m;
	m.m_width = width;
	m.m_height = height;
	m.m_borderSize = 0;
	m.m_dataSize = width * height;
	m.m_data.assign((size_t)m.m_dataSize, 0);
	return m;
}

StandingWaterArea waterArea(int height, std::vector<Point2F> points)
{
	StandingWaterArea a;
	a.waterHeight = height;
	a.points = std::move(points);
	return a;
}

// axis parallel, counter clockwise from the lower left corner
std::vector<Point2F> square(float lo, float hi)
{
	return { { lo, lo }, { hi, lo }, { hi, hi }, { lo, hi } };
}

const char kShapes[] =
	"Object AccPlainBox\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 30\n"
	"  GeometryOffset = X:5 Y:0 Z:0\n"
	"End\n"
	"Object AccSmallBox\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 10\n"
	"  GeometryHeight = 30\n"
	"  GeometryIsSmall = yEs\n"
	"  GeometryOffset = X:5 Y:0 Z:0\n"
	"End\n"
	"Object AccPointsBox\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 50\n"
	"  GeometryMinorRadius = 50\n"
	"  GeometryContactPoint = X:3 Y:4 Z:90 First\n"
	"  GeometryHeight = 100\n"
	"  GeometryContactPoint = X:1 Y:2 Z:20\n"
	"End\n"
	"Object AccLowPointsBox\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 50\n"
	"  GeometryMinorRadius = 50\n"
	"  GeometryContactPoint = X:3 Y:4 Z:10 Low\n"
	"  GeometryHeight = 100\n"
	"End\n"
	"Object AccBadSmall\n"
	"  Geometry = BOX\n"
	"  GeometryIsSmall = Perhaps\n"
	"End\n"
	"Object AccBadPoint\n"
	"  Geometry = BOX\n"
	"  GeometryContactPoint = X:3 Z:10\n"
	"End\n"
	"Object AccPeg\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 3\n"
	"  GeometryHeight = 10\n"
	"End\n";

struct ShapeWorld : logictest::LogicWorld
{
	ShapeWorld()
	{
		REQUIRE_MESSAGE(loadError.empty(), loadError);
		const std::string err = w.load(kShapes);
		REQUIRE_MESSAGE(err.empty(), err);
		logic->partition().setRegion(0.0f, 0.0f, 1280.0f, 1280.0f);
	}
	Object *at(const char *name, float x, float y, float z)
	{
		Object *o = make(name, teamOf("Alice"));
		const Coord3D p{ x, y, z };
		o->setPosition(&p);
		return o;
	}
	const ObjectGeometry::Contacts &contacts(const char *name) { return ObjectGeometry::contactsOf(*w.get(name)); }
	std::vector<ObjectID> within(int type, const Coord3D &p, float radius)
	{
		std::vector<ObjectID> ids;
		for (const PartitionHit &h : logic->partition().iterateObjectsInRange(p, radius, (DistanceCalculationType)type, {}, ITER_FASTEST))
		{
			ids.push_back(h.object->getID());
		}
		return ids;
	}
};

ObjectGeometry::Shape boxShape(float height, float radius)
{
	ObjectGeometry::Shape s;
	s.type = ObjectGeometry::SHAPE_BOX;
	s.height = height;
	s.majorRadius = radius;
	s.minorRadius = radius;
	return s;
}
} // namespace

// ---- SimMath ----

TEST_CASE("accuracy geometry: SimMath::length3d is a 24-bit root (RW 0x403111, MSVCR71 sqrt under 24-bit precision control)")
{
	CHECK(bits64(SimMath::length3d(1.0f, 1.0f, 0.0f)) == bits64(0x1.6a09e6p+0)); // the binary64 root is 0x1.6a09e667f3bcdp+0
	CHECK(bits64(SimMath::length3d(1.0f, 1.0f, 1.0f)) == bits64(0x1.bb67aep+0));
	CHECK(bits64(SimMath::length3d(10.1f, -20.7f, 3.3f)) == bits64(0x1.7448dep+4)); // rounded up from 0x1.7448dd56479abp+4
	CHECK(bits64(SimMath::length3d(123.456f, -0.001f, 77.7f)) == bits64(0x1.23be86p+7));
	CHECK(bits64(SimMath::length3d(3.0f, 4.0f, 0.0f)) == bits64(5.0));
	CHECK(bits64(SimMath::length3d(0.0f, 0.0f, 0.0f)) == bits64(0.0));
}

TEST_CASE("accuracy geometry: SimMath::acosDet gives MSVCR71 acos (0x7C34394E): 24-bit terms and root, a wide arc tangent")
{
	const auto acosBits = [](std::uint32_t x) { return bits((float)SimMath::acosDet((double)real(x))); };
	// one step above the correctly rounded arc cosine, which is 0x3F490FDC
	CHECK(acosBits(0x3F3504F2u) == 0x3F490FDDu);
	CHECK(acosBits(0x3F3504F3u) == 0x3F490FDBu);
	CHECK(acosBits(0xBF3504F2u) == 0x4016CBE3u);
	CHECK(acosBits(0x3F000000u) == 0x3F860A92u);
	CHECK(acosBits(0xBF000000u) == 0x40060A92u);
	CHECK(acosBits(0x00000000u) == 0x3FC90FDBu);
	CHECK(acosBits(0x3DCCCCCDu) == 0x3FBC3D91u);
	CHECK(acosBits(0x3F666666u) == 0x3EE6ECFEu);
	CHECK(acosBits(0x3F7FFFFFu) == 0x39B504F3u);
	CHECK(acosBits(0xBF7FFFFFu) == 0x40490A32u);
	// 1 and -1 are the CRT's own branches: fldz and fldpi
	CHECK(bits64(SimMath::acosDet(1.0)) == 0x0000000000000000ull);
	CHECK(bits64(SimMath::acosDet(-1.0)) == 0x400921FB54442D18ull);
	// the domain error's x87 default NaN
	CHECK(bits64(SimMath::acosDet((double)real(0x3F800001u))) == 0xFFF8000000000000ull);
	CHECK(bits64(SimMath::acosDet((double)real(0xBF800001u))) == 0xFFF8000000000000ull);
	CHECK(bits64(SimMath::acosDet(std::numeric_limits<double>::infinity())) == 0xFFF8000000000000ull);
	CHECK(bits64(SimMath::acosDet(std::numeric_limits<double>::quiet_NaN())) == 0xFFF8000000000000ull);
}

TEST_CASE("accuracy geometry: lengthEstimate3D is Coord3D::GetLengthEstimate (RW 0x4035AC / BFME2 0x403ACE), every step a float32")
{
	CHECK(bits(lengthEstimate3D(3.0f, 4.0f, 0.0f)) == bits(4.75f));
	CHECK(bits(lengthEstimate3D(-3.0f, -4.0f, -12.0f)) == bits(13.1875f)); // 12 + 4.75 / 4
	CHECK(bits(lengthEstimate3D(12.0f, 4.0f, 3.0f)) == bits(13.75f));      // 13 + 3 / 4
	CHECK(bits(lengthEstimate3D(5.0f, 5.0f, 5.0f)) == bits(7.5f));
	CHECK(bits(lengthEstimate3D(0.1f, 0.2f, 0.3f)) == 0x3EB66667u);
	CHECK(bits(lengthEstimate3D(1234.567f, -987.654f, 55.5f)) == 0x44BAEB60u);
	CHECK(bits(lengthEstimate3D(16777215.0f, 3.0f, 0.0f)) == bits(16777216.0f)); // 16777215.75 is no float32
	CHECK(bits(lengthEstimate3D(-0.0f, 0.0f, 0.0f)) == 0u);
	CHECK(bits(lengthEstimate2D(-3.0f, 4.0f)) == bits(4.75f)); // Coord2D's (RW 0x403720 / BFME2 0x4037D1)
}

// ---- TerrainLogic ----

TEST_CASE("accuracy geometry: the ground height and its normal have the bits of RW 0x46A575 / BFME2 0x46AD6A")
{
	WorldHeightMap m = heightMap(40, 40);
	for (int y = 0; y < 40; ++y)
	{
		for (int x = 0; x < 40; ++x)
		{
			m.m_data[(size_t)(x + y * 40)] = (std::uint16_t)(4000 + (x * 137 + y * y * 61) % 997);
		}
	}
	MapChunks chunks;
	TerrainLogic terrain;
	terrain.init(m, chunks);
	struct Row
	{
		float x, y;
		std::uint32_t height, nx, ny, nz;
	};
	const Row rows[] = {
		// the upper triangle (the fraction of y above the one of x)
		{ 198.21f, 339.05f, 0x432D7AB9u, 0xBEDA24E0u, 0xBEDBFE96u, 0x3F4BD03Cu },
		{ 293.78f, 198.97f, 0x432E9350u, 0xBEB4DF63u, 0x3EBB9B85u, 0x3F5C5BECu },
		{ 273.68f, 219.59f, 0x432B630Au, 0xBEEB06CFu, 0x3E6CEBABu, 0x3F5B963Fu },
		{ 135.02f, 46.44f, 0x4331789Fu, 0x3EBECDE7u, 0x3EBC2AC5u, 0x3F5A2276u },
		// the lower one
		{ 139.64f, 362.87f, 0x4329BF3Au, 0xBEDEC285u, 0xBDA5C6A9u, 0x3F659137u },
		{ 215.02f, 73.86f, 0x433B98B2u, 0x3F33A031u, 0xBF02BA58u, 0x3EFE685Eu },
		{ 316.27f, 90.38f, 0x43283E8Cu, 0xBECE1E9Cu, 0xBF058591u, 0x3F409430u },
	};
	for (const Row &r : rows)
	{
		CAPTURE(r.x);
		CAPTURE(r.y);
		Coord3D n{ 0.0f, 0.0f, 0.0f };
		CHECK(bits(terrain.getGroundHeight(r.x, r.y, &n)) == r.height);
		CHECK(bits(terrain.getGroundHeight(r.x, r.y)) == r.height);
		CHECK(bits(n.x) == r.nx);
		CHECK(bits(n.y) == r.ny);
		CHECK(bits(n.z) == r.nz);
	}
}

TEST_CASE("accuracy geometry: standing water counts above the ground only, the highest area of a place wins (RW 0x67DAE6 / 0x681F0A)")
{
	WorldHeightMap m = heightMap(60, 60);
	m.m_data.assign(m.m_data.size(), 2560); // the ground lies at 100
	MapChunks chunks;
	chunks.standingWaterAreas.push_back(waterArea(50, square(100.0f, 400.0f)));  // under the ground everywhere
	chunks.standingWaterAreas.push_back(waterArea(100, square(100.0f, 400.0f))); // level with it: not above
	chunks.standingWaterAreas.push_back(waterArea(120, square(200.0f, 400.0f)));
	chunks.standingWaterAreas.push_back(waterArea(150, square(300.0f, 400.0f)));
	chunks.standingWaterAreas.push_back(waterArea(130, square(300.0f, 400.0f)));
	TerrainLogic terrain;
	terrain.init(m, chunks);
	REQUIRE(terrain.getGroundHeight(150.0f, 150.0f) == 100.0f);

	float z = -7.0f;
	CHECK_FALSE(terrain.getStandingWaterHeight(150.0f, 150.0f, z)); // only water under the ground
	CHECK(z == -7.0f);
	CHECK_FALSE(terrain.isUnderwater(150.0f, 150.0f, 10.0f));
	REQUIRE(terrain.getStandingWaterHeight(250.0f, 250.0f, z));
	CHECK(z == 120.0f);
	REQUIRE(terrain.getStandingWaterHeight(350.0f, 350.0f, z));
	CHECK(z == 150.0f);

	// the pathfinder's view of the same map answers alike
	const TerrainPathfindSource source(terrain, m, chunks);
	for (float at : { 50.0f, 150.0f, 200.0f, 250.0f, 300.0f, 350.0f, 400.0f, 450.0f })
	{
		CAPTURE(at);
		float a = -1.0f, b = -1.0f, ground = 0.0f;
		const bool wet = terrain.getStandingWaterHeight(at, at, a);
		CHECK(source.isUnderwater(at, at, &b, &ground) == wet);
		if (wet)
		{
			CHECK(a == b);
		}
		CHECK(ground == 100.0f);
	}
}

TEST_CASE("accuracy geometry: the edges of a water area (RW 0x70E911: an edge counts for ay < y <= by, a point on it is inside)")
{
	WorldHeightMap m = heightMap(60, 60);
	MapChunks chunks;
	chunks.standingWaterAreas.push_back(waterArea(40, square(200.0f, 400.0f)));
	TerrainLogic terrain;
	terrain.init(m, chunks);
	const auto wet = [&](float x, float y) {
		float z = 0.0f;
		return terrain.getStandingWaterHeight(x, y, z);
	};
	CHECK(wet(300.0f, 300.0f));
	CHECK(wet(300.0f, 400.0f));       // the top edge
	CHECK_FALSE(wet(300.0f, 200.0f)); // not the bottom one
	CHECK(wet(400.0f, 300.0f));       // the right edge
	CHECK_FALSE(wet(199.0f, 300.0f));
	CHECK_FALSE(wet(401.0f, 300.0f));
	CHECK_FALSE(TerrainLogic::pointInWaterArea({}, 0.0f, 0.0f));
}

// ---- ObjectGeometry ----

TEST_CASE("accuracy geometry: the highest contact point and the aim place follow the rows (RW 0x450429, 0xAD25B0, 0xAD3DC9)")
{
	ShapeWorld f;
	// the height rows set the aim place to 0.67 of the height and lift the highest point to it
	const ObjectGeometry::Contacts &plain = f.contacts("AccPlainBox");
	CHECK(plain.points.empty());
	CHECK(bits(plain.aim.z) == bits(SimMath::pc24Mul(30.0f, 0.67f)));
	CHECK(bits(plain.highest.z) == bits(plain.aim.z));
	// a point above that stays the highest; the aim place follows the last height
	const ObjectGeometry::Contacts &points = f.contacts("AccPointsBox");
	REQUIRE(points.points.size() == 2);
	CHECK(points.points[0].label == "First");
	CHECK(points.points[1].label.empty());
	CHECK(points.highest.x == 3.0f);
	CHECK(points.highest.y == 4.0f);
	CHECK(points.highest.z == 90.0f);
	CHECK(points.aim.x == 0.0f);
	CHECK(points.aim.z == 67.0f);
	// a low one is replaced by the aim place, which has no x and y of its own
	const ObjectGeometry::Contacts &low = f.contacts("AccLowPointsBox");
	REQUIRE(low.points.size() == 1);
	CHECK(low.highest.x == 0.0f);
	CHECK(low.highest.y == 0.0f);
	CHECK(low.highest.z == 67.0f);
	// no row at all: half the height 1 of the shape a template starts with
	const ObjectGeometry::Contacts none;
	CHECK(none.highest.z == 0.5f);
	CHECK(none.aim.z == 0.0f);
}

TEST_CASE("accuracy geometry: getBestContactPoint picks a place between two neighbouring points by its seed (mode 3, RW 0xAD31A4 / BFME2 0xABF044)")
{
	using namespace ObjectGeometry;
	const std::vector<Shape> shapes{ boxShape(100.0f, 60.0f) };
	Contacts c;
	c.points = { { -30.0f, 0.0f, 60.0f, "" }, { 10.0f, 20.0f, 30.0f, "" }, { 40.0f, 0.0f, 50.0f, "" } };
	c.aim = Coord3D{ 0.0f, 0.0f, 67.0f };
	const Coord3D caller{ 0.0f, 0.0f, 0.0f };
	Coord3D out{ 0.0f, 0.0f, 0.0f };
	// bits 8 .. 15 are the share of the first point: 255 of 255
	REQUIRE(getBestContactPoint(shapes, c, caller, "", CONTACT_SEEDED, false, out, 0xFF00)); // 65280 % 2 = 0
	CHECK(out.x == -30.0f);
	CHECK(out.z == 60.0f);
	REQUIRE(getBestContactPoint(shapes, c, caller, "", CONTACT_SEEDED, false, out, 0x0001)); // share 0 of point 1: point 2
	CHECK(out.x == 40.0f);
	CHECK(out.y == 0.0f);
	CHECK(out.z == 50.0f);
	REQUIRE(getBestContactPoint(shapes, c, caller, "", CONTACT_SEEDED, false, out, 0x8001)); // 128 / 255 of point 1, the rest of point 2
	CHECK(bits(out.x) == 0x41C78787u);
	CHECK(bits(out.y) == 0x4120A0A1u);
	CHECK(bits(out.z) == 0x421FD7D8u);
	// fewer than two points: the aim place
	Contacts one = c;
	one.points.resize(1);
	REQUIRE(getBestContactPoint(shapes, one, caller, "", CONTACT_SEEDED, false, out, 0x8001));
	CHECK(out.x == 0.0f);
	CHECK(out.z == 67.0f);
	// a place off the geometry: the middle of its first active shape (RW 0xAD32A0); `preferred` keeps it
	Contacts off = c;
	off.points = { { 500.0f, 0.0f, 50.0f, "" }, { 500.0f, 0.0f, 50.0f, "" } };
	REQUIRE(getBestContactPoint(shapes, off, caller, "", CONTACT_SEEDED, false, out, 0));
	CHECK(out.x == 0.0f);
	CHECK(out.z == 50.0f);
	REQUIRE(getBestContactPoint(shapes, off, caller, "", CONTACT_SEEDED, true, out, 0));
	CHECK(out.x == 500.0f);
	// the height is the upper limit, a tenth of it the lower one
	Contacts limits = c;
	limits.points = { { 0.0f, 0.0f, 400.0f, "" }, { 0.0f, 0.0f, 0.0f, "" } };
	REQUIRE(getBestContactPoint(shapes, limits, caller, "", CONTACT_SEEDED, true, out, 0xFF00));
	CHECK(out.z == 100.0f);
	REQUIRE(getBestContactPoint(shapes, limits, caller, "", CONTACT_SEEDED, true, out, 0));
	CHECK(out.z == 10.0f);
	// the game draws its seeds from 0 up; a negative one would read in front of the points
	CHECK_THROWS_AS(getBestContactPoint(shapes, c, caller, "", CONTACT_SEEDED, true, out, -1), std::logic_error);
	// a mode the switch does not know, and a label no point has: false, with the aim place written (RW 0xAD316E, 0xAD350E)
	for (int mode : { 2, 4, 0 })
	{
		CAPTURE(mode);
		out = Coord3D{ 9.0f, 9.0f, 9.0f };
		CHECK_FALSE(getBestContactPoint(shapes, c, caller, "Nobody", mode, true, out));
		CHECK(out.x == 0.0f);
		CHECK(out.z == 67.0f);
	}
}

TEST_CASE("accuracy geometry: an object's world centre is its box's middle, a small object's its position (RW 0x68C9AC, GeometryIsSmall RW 0xAD2B30)")
{
	ShapeWorld f;
	CHECK_FALSE(ObjectGeometry::isSmall(*f.w.get("AccPlainBox")));
	const ThingTemplate &small = *f.w.get("AccSmallBox");
	CHECK(ObjectGeometry::isSmall(small)); // scanBool (RW 0x42CE52, called by parseBool RW 0x42E558) compares without case
	// the shroud reads both on the logic job pool: neither may fill the template's cache, which has no lock
	CHECK(ShroudManager::templateVision(small).small);
	const bool cached = small.friend_geometryCache() != nullptr;
	CHECK_FALSE(cached);
	Object *plain = f.at("AccPlainBox", 100.0f, 200.0f, 10.0f);
	Coord3D c = ObjectGeometry::worldspaceCentre(*plain); // x: -15 .. 25, z: 0 .. 30
	CHECK(c.x == 105.0f);
	CHECK(c.y == 200.0f);
	CHECK(c.z == 25.0f);
	plain->setOrientation(1.5707964f); // a quarter turn: the offset points along y
	c = ObjectGeometry::worldspaceCentre(*plain);
	CHECK(c.x == doctest::Approx(100.0f)); // tolerance: the float32 cosine of a quarter turn is not 0
	CHECK(c.y == doctest::Approx(205.0f)); // tolerance: as above
	CHECK(c.z == 25.0f);
	const Coord3D s = ObjectGeometry::worldspaceCentre(*f.at("AccSmallBox", 300.0f, 200.0f, 10.0f));
	CHECK(s.x == 300.0f);
	CHECK(s.y == 200.0f);
	CHECK(s.z == 10.0f);
}

TEST_CASE("accuracy geometry: a geometry row that does not parse is an error that names the row")
{
	ShapeWorld f;
	CHECK_THROWS_WITH_AS(ObjectGeometry::isSmall(*f.w.get("AccBadSmall")), "AccBadSmall: GeometryIsSmall 'Perhaps' is not Yes or No", std::logic_error);
	CHECK_THROWS_WITH_AS(ObjectGeometry::contactsOf(*f.w.get("AccBadPoint")), "AccBadPoint: GeometryContactPoint has no Y: component", std::logic_error);
}

// ---- PartitionManager distance types and their callers ----

TEST_CASE("accuracy geometry: partition distance type 1 is the 2D bounding circle, type 2 the 3D position (RW 0xDBDAF8 / BFME2 0xDD7EC0)")
{
	CHECK((int)FROM_CENTER_2D == 0);
	CHECK((int)FROM_BOUNDINGSPHERE_2D == 1);
	CHECK((int)FROM_CENTER_3D == 2);
	CHECK((int)FROM_BOUNDINGSPHERE_3D == 3);
	CHECK((int)FROM_GEOMETRY_OVERLAP == 4);
	ShapeWorld f;
	const ObjectID above = f.at("AccPeg", 500.0f, 500.0f, 60.0f)->getID(); // 60 over the query's centre
	const ObjectID beside = f.at("AccPeg", 552.0f, 500.0f, 0.0f)->getID(); // 52 away, 49 to its circle
	f.logic->runLogicFrame();
	const Coord3D centre{ 500.0f, 500.0f, 0.0f };
	CHECK(f.within(0, centre, 50.0f) == std::vector<ObjectID>{ above });
	const std::vector<ObjectID> circle = f.within(1, centre, 50.0f);
	CHECK(circle.size() == 2);
	CHECK(f.within(2, centre, 50.0f).empty());
	CHECK(f.within(2, centre, 55.0f) == std::vector<ObjectID>{ beside });
}

TEST_CASE("accuracy geometry: a free place is not found inside a wide object whose middle is far away (FindPosition, distance type 1, RW 0x6853C4 / BFME2 0x684C99)")
{
	combattest::CombatWorld w("Object AccWide\n"
							  "  KindOf = IMMOBILE\n"
							  "  Geometry = CYLINDER\n"
							  "  GeometryMajorRadius = 50\n"
							  "  GeometryHeight = 20\n"
							  "End\n");
	Object *wide = w.unit("AccWide", 'A', 500.0f, 500.0f);
	REQUIRE(wide);
	w.frames(1);
	FindPositionOptions options;
	Coord3D out{ 0.0f, 0.0f, 0.0f };
	CHECK_FALSE(FindPosition::tryPosition(*w.logic, Coord3D{ 530.0f, 500.0f, 0.0f }, 0.0f, 0.0f, options, out)); // 30 from its middle, inside its circle
	CHECK(FindPosition::tryPosition(*w.logic, Coord3D{ 570.0f, 500.0f, 0.0f }, 0.0f, 0.0f, options, out));       // 20 outside it
	CHECK(out.x == 570.0f);
}

TEST_CASE("accuracy geometry: DelayedLuaEventUpdate reaches units by their 2D distance (type 0, RW 0x8AC69D / BFME2 0x8A8FC7)")
{
	combattest::CombatWorld w("");
	DelayedLuaEventUpdate::registerClass(w.w.modules);
	const std::string err = w.w.load("Object AccEmitter\n"
									 "  KindOf = IMMOBILE NO_COLLIDE\n"
									 "  Body = ActiveBody ModuleTag_Body\n"
									 "    MaxHealth = 100\n"
									 "  End\n"
									 "  Behavior = DelayedLuaEventUpdate ModuleTag_DelayedLua\n"
									 "  End\n"
									 "End\n"
									 "Object AccListener\n"
									 "  KindOf = IMMOBILE\n"
									 "  Geometry = CYLINDER\n"
									 "  GeometryMajorRadius = 10\n"
									 "  GeometryHeight = 10\n"
									 "  Body = ActiveBody ModuleTag_Body\n"
									 "    MaxHealth = 100\n"
									 "  End\n"
									 "End\n",
		INI_LOAD_OVERWRITE, "accuracy_geometry.ini");
	REQUIRE_MESSAGE(err.empty(), err);
	std::vector<ObjectID> reached;
	w.logic->setNamedScriptEventProcs([](const std::string &) { return true; },
		[&](const std::string &, Object &self, const LuaEventArgs &) { reached.push_back(self.getID()); });
	Object *emitter = w.unit("AccEmitter", 'A', 100.0f, 100.0f);
	Object *high = w.unit("AccListener", 'B', 140.0f, 100.0f);
	Object *edge = w.unit("AccListener", 'B', 155.0f, 100.0f); // its circle reaches in, its middle does not
	REQUIRE(emitter);
	REQUIRE(high);
	REQUIRE(edge);
	const Coord3D up{ 140.0f, 100.0f, 60.0f }; // 40 away on the ground, 72 in space
	high->setPosition(&up);
	const ObjectID highID = high->getID();
	DelayedLuaEventUpdate *module = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : emitter->modules())
	{
		module = module ? module : dynamic_cast<DelayedLuaEventUpdate *>(m.get());
	}
	REQUIRE(module);
	module->setEvents("OnAccuracy", LuaEventArgs{}, 1u, 50.0f, false, true);
	w.frames(3);
	CHECK(reached == std::vector<ObjectID>{ highID });
}
