// OpenBFME unit tests: the script action MAP_SWITCH_BORDER (action 205) and TheTerrainLogic's active boundary. GPL-3.0.
//
// Expected values follow the RotWK functions cited at each check (GameLogic/Map/ActiveBoundary.cpp: RW 0x7BCE69, 0x680E15, 0x68BCBD, 0x683F8C), never
// the engine's own output.

#include "doctest.h"
#include "EconTestUtil.h"
#include "LogicTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/GameState.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Xfer.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/CameraSettings.h"
#include "GameClient/MapChunks.h"
#include "GameClient/TacticalCamera.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/System/TerrainResourceManager.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace scripttest;

namespace
{

WorldHeightMap boundaryMap(const std::vector<ICoord2D> &boundaries, int w = 200, int h = 200)
{
	WorldHeightMap m;
	m.m_width = w;
	m.m_height = h;
	m.m_borderSize = 0;
	m.m_dataSize = w * h;
	m.m_data.assign((size_t)w * (size_t)h, 0);
	m.m_boundaries = boundaries;
	return m;
}

// boundary 0: 100 x 100 cells (1000 x 1000), boundary 1: 0 wide (never active), boundary 2: 150 x 80 cells (1500 x 800)
const std::vector<ICoord2D> kBoundaries = { { 100, 100 }, { 0, 50 }, { 150, 80 } };

// a game as LiveGame starts one (RW 0x62FC78 .. 0x62FDCF): the partition region, the shroud grid (PartitionCellSize 40) and the resource grid
// (TerrainResourceCellSize 20) over boundary 0; the ReplayObserver player revealed permanently (RW 0x62F91A)
struct BorderGame
{
	ScriptGame g;
	WorldHeightMap map;
	MapChunks chunks;
	TerrainLogic terrain;
	ShroudManager shroud;
	econtest::FlatTerrain resources{ 1000.0f, 1000.0f };
	int alice = -1, observer = -1;

	explicit BorderGame(const std::vector<ICoord2D> &boundaries = kBoundaries, bool withObserver = true)
		: map(boundaryMap(boundaries))
		, shroud(*g.lw.logic)
	{
		SkirmishSetup setup;
		setup.players.push_back({ "Alice", "FactionA", true, 0, 0, 0 });
		setup.players.push_back({ "Bob", "FactionB", false, 1, 0, 1 });
		if (withObserver)
		{
			setup.players.push_back({ "ReplayObserver", "FactionA", false, -1, 0, 2 });
		}
		setup.defaultStartingCash = 2000;
		REQUIRE(g.lw.players.setupSkirmish(setup).empty());
		const std::string err = g.lw.w.load("Object Dummy\nEnd\n");
		REQUIRE_MESSAGE(err.empty(), err);
		std::vector<std::string> problems;
		terrain.init(map, chunks, &problems);
		REQUIRE(problems.empty());
		GameLogic &logic = *g.lw.logic;
		logic.setTerrain(&terrain);
		float hiX = 0.0f, hiY = 0.0f;
		REQUIRE(logic.getActiveExtent(hiX, hiY));
		logic.partition().setRegion(0.0f, 0.0f, hiX, hiY);
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, hiX, hiY);
		shroud.attach();
		logic.economy().resources().init(resources, 20.0f);
		logic.setPartitionCellSize(40.0f);
		alice = g.lw.players.findPlayerWithName("Alice")->getPlayerIndex();
		if (withObserver)
		{
			observer = g.lw.players.findPlayerWithName("ReplayObserver")->getPlayerIndex();
			shroud.revealMapForPlayerPermanently(observer);
		}
		g.start();
	}
	~BorderGame()
	{
		shroud.detach();
		g.lw.logic->reset();
		g.lw.logic->setTerrain(nullptr);
	}
	GameLogic &logic() { return *g.lw.logic; }
	void switchTo(int boundary) { ScriptActions::execute(g.engine(), act("MAP_SWITCH_BORDER", { ip(35, boundary) })); }
	Object *dummyAt(float x, float y)
	{
		Object *o = g.lw.make("Dummy", g.lw.teamOf("Alice"));
		Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
		return o;
	}
	void partitionRegion(float out[4]) const { g.lw.logic->partition().region(out[0], out[1], out[2], out[3]); }
};

std::map<std::string, std::uint32_t> sections(const GameLogic &logic)
{
	std::vector<GameLogic::StateHashSection> list;
	logic.computeStateHashBreakdown(list, nullptr);
	std::map<std::string, std::uint32_t> out;
	for (const GameLogic::StateHashSection &s : list)
	{
		out[s.name] = s.value;
	}
	return out;
}

std::string loadError(GameLogic &logic, const std::vector<std::string> &tokens, const std::vector<std::uint8_t> &stream)
{
	try
	{
		logic.gameState().loadBlocks(tokens, stream);
		return "(loaded)";
	}
	catch (const XferException &e)
	{
		return e.what();
	}
}

const std::vector<std::string> kCore = { "obfme:GameLogic" };

} // namespace

TEST_CASE("MAP_SWITCH_BORDER (case 205 RW 0x7CDB38 -> RW 0x7BCE69 -> TerrainLogic::setActiveBoundary RW 0x680E15): the active extent, the partition region, "
		  "the shroud grid, the resource grid at PartitionCellSize and every object's OFF_MAP follow the new boundary")
{
	BorderGame b;
	GameLogic &logic = b.logic();
	Object *east = b.dummyAt(1200.0f, 500.0f);  // beyond boundary 0, inside boundary 2
	Object *north = b.dummyAt(500.0f, 900.0f);  // inside boundary 0, beyond boundary 2
	Object *edge = b.dummyAt(1500.0f, 400.0f);  // on boundary 2's high x edge
	CHECK(logic.activeBoundary() == 0);
	CHECK(east->isOffMap());
	CHECK_FALSE(north->isOffMap());
	CHECK(edge->isOffMap());
	CHECK(logic.economy().resources().width() == 50); // ceil(1000 / 20)
	CHECK(sections(logic).count("active boundary") == 0u); // a game without a switch keeps its hash

	b.switchTo(2);
	CHECK(logic.activeBoundary() == 2); // RW 0x680E5D
	float hiX = 0.0f, hiY = 0.0f;
	REQUIRE(logic.getActiveExtent(hiX, hiY)); // RW 0x462637: boundary 2 * 10.0f
	CHECK(hiX == 1500.0f);
	CHECK(hiY == 800.0f);
	float region[4] = {};
	b.partitionRegion(region); // RW 0x680E81 -> 0xA3B450
	CHECK(region[0] == 0.0f);
	CHECK(region[1] == 0.0f);
	CHECK(region[2] == 1500.0f);
	CHECK(region[3] == 800.0f);
	// RW 0x680E96 -> 0xB520F0 with size 0.0f: the cell size 40 kept, ceil(1500 * (1 / 40)) x ceil(800 * (1 / 40))
	CHECK(b.shroud.cellSize() == 40.0f);
	CHECK(b.shroud.cellCountX() == 38);
	CHECK(b.shroud.cellCountY() == 20);
	// RW 0x680EB9 -> 0x75BE66: the cell size is GlobalData + 0xD4 (PartitionCellSize 40), not the new game's TerrainResourceCellSize (20)
	CHECK(logic.economy().resources().cellSize() == 40.0f);
	CHECK(logic.economy().resources().width() == 38);
	CHECK(logic.economy().resources().height() == 20);
	// RW 0x68BCBD for every object: OFF_MAP set unless 0 < x < 1500 and 0 < y < 800 (strict)
	CHECK_FALSE(east->isOffMap());
	CHECK(north->isOffMap());
	CHECK(edge->isOffMap());
	CHECK(sections(logic).count("active boundary") == 1u);

	// back to boundary 0: the grids follow; the resource grid keeps PartitionCellSize (ceil(1000 / 40) = 25)
	b.switchTo(0);
	CHECK(logic.activeBoundary() == 0);
	CHECK(b.shroud.cellCountX() == 25);
	CHECK(b.shroud.cellCountY() == 25);
	CHECK(logic.economy().resources().cellSize() == 40.0f);
	CHECK(logic.economy().resources().width() == 25);
	CHECK(east->isOffMap());
	CHECK_FALSE(north->isOffMap());
	CHECK(sections(logic).count("active boundary") == 0u);
	CHECK(b.g.engine().stats().unportedActions.empty());
}

TEST_CASE("MAP_SWITCH_BORDER: RW 0x680E1B .. 0x680E53 change nothing for an index below 0, past the last boundary, the active one, or a boundary of zero "
		  "width or height")
{
	BorderGame b;
	GameLogic &logic = b.logic();
	Object *east = b.dummyAt(1200.0f, 500.0f);
	for (int bad : { -1, 1, 3, 0x7FFFFFFF })
	{
		b.switchTo(bad);
		CHECK(logic.activeBoundary() == 0);
		CHECK(b.shroud.cellCountX() == 25);
		CHECK(logic.economy().resources().cellSize() == 20.0f); // the new game's grid: no rebuild ran
		CHECK(east->isOffMap());
	}
	b.switchTo(2);
	REQUIRE(logic.activeBoundary() == 2);
	// the active one again: nothing (a rebuild would take the changed cell size)
	logic.setPartitionCellSize(25.0f);
	b.switchTo(2);
	CHECK(logic.economy().resources().cellSize() == 40.0f);
	CHECK(logic.economy().resources().width() == 38);
	// a logic without a map has no boundaries (the script coverage fixture runs the action so)
	logic.setTerrain(nullptr);
	CHECK_FALSE(logic.setActiveBoundary(0));
	CHECK(logic.activeBoundary() == 2);
	logic.setTerrain(&b.terrain);
}

TEST_CASE("MAP_SWITCH_BORDER: the ReplayObserver's permanent reveal is undone before the switch and made again after it (RW 0x7BCE96 / 0x7BCEBE), so "
		  "every cell of the new grid holds exactly one observer looker")
{
	BorderGame b;
	REQUIRE(b.observer >= 0); // tolerance: any player index; the fixture made the player
	CHECK(b.shroud.lookerCount(b.observer, 0, 0) == 1);
	b.switchTo(2);
	// a cell of both grids (copied by RW 0xB51D90): undone to 0, copied, revealed to 1 (without the undo it would hold 2)
	CHECK(b.shroud.lookerCount(b.observer, 0, 0) == 1);
	CHECK(b.shroud.lookerCount(b.observer, 24, 19) == 1);
	// a cell only the new grid has: -1 (never seen), revealed: 1
	CHECK(b.shroud.lookerCount(b.observer, 37, 5) == 1);
	CHECK(b.shroud.getCellStatus(b.observer, 37, 5) == CELLSHROUD_CLEAR);
	// another player keeps what it had: never seen beyond boundary 0
	CHECK(b.shroud.lookerCount(b.alice, 37, 5) == -1);

	BorderGame plain(kBoundaries, false); // no ReplayObserver: only the switch
	plain.switchTo(2);
	CHECK(plain.logic().activeBoundary() == 2);
	CHECK(plain.shroud.cellCountX() == 38);
}

TEST_CASE("MAP_SWITCH_BORDER with map evil withered heath's boundaries (tests/data/map-survey.json) in the order its scripts switch them "
		  "(Objective3_Free_Drakes: 2, Objective4 Map Expansion: 1)")
{
	BorderGame b({ { 239, 259 }, { 400, 550 }, { 400, 426 }, { 238, 259 } });
	GameLogic &logic = b.logic();
	CHECK(b.shroud.cellCountX() == 60); // ceil(2390 / 40)
	CHECK(b.shroud.cellCountY() == 65); // ceil(2590 / 40)
	b.switchTo(2);
	float hiX = 0.0f, hiY = 0.0f;
	REQUIRE(logic.getActiveExtent(hiX, hiY));
	CHECK(hiX == 4000.0f);
	CHECK(hiY == 4260.0f);
	CHECK(b.shroud.cellCountX() == 100);
	CHECK(b.shroud.cellCountY() == 107); // ceil(106.5)
	b.switchTo(1);
	REQUIRE(logic.getActiveExtent(hiX, hiY));
	CHECK(hiX == 4000.0f);
	CHECK(hiY == 5500.0f);
	CHECK(b.shroud.cellCountY() == 138); // ceil(137.5)
	CHECK(logic.economy().resources().height() == 138);
	// the largest extent (the radar's and the pathfinder's, RW 0x4626A3) does not move
	REQUIRE(b.terrain.getLargestExtent(hiX, hiY));
	CHECK(hiX == 4000.0f);
	CHECK(hiY == 5500.0f);
}

TEST_CASE("MAP_SWITCH_BORDER save: obfme:GameLogic version 8 carries the active boundary (TerrainLogic::xfer RW 0x683FDF); a load switches to it "
		  "(RW 0x684000) before the grids load, an older snapshot means boundary 0, and a boundary this map lacks is refused")
{
	BorderGame a, b;
	a.switchTo(2);
	std::vector<std::uint8_t> saved, again;
	a.logic().gameState().saveBlocks(kCore, saved);
	// xferCore's last 8 bytes: version 7's slot (PR #549's control bar overrides, their count 0), then the boundary (the stream's block frame follows)
	const std::vector<std::uint8_t> last = { 0, 0, 0, 0, 2, 0, 0, 0 };
	const auto at = std::find_end(saved.begin(), saved.end(), last.begin(), last.end());
	REQUIRE(at != saved.end());
	std::vector<std::uint8_t> withOverrides = saved;
	withOverrides[(size_t)(at - saved.begin())] = 1;
	CHECK(loadError(b.logic(), kCore, withOverrides).find("control bar overrides in a stream this build does not keep them in") != std::string::npos);
	b.logic().gameState().loadBlocks(kCore, saved);
	CHECK(b.logic().activeBoundary() == 2);
	CHECK(b.shroud.cellCountX() == 38);
	CHECK(b.shroud.cellCountY() == 20);
	CHECK(b.logic().economy().resources().cellSize() == 40.0f);
	float region[4] = {};
	b.partitionRegion(region);
	CHECK(region[2] == 1500.0f);
	CHECK(region[3] == 800.0f);
	b.logic().gameState().saveBlocks(kCore, again);
	CHECK(saved == again);
	CHECK(sections(a.logic()).at("active boundary") == sections(b.logic()).at("active boundary"));

	// a snapshot of a game that never switched (no boundary field) loaded into the switched game: boundary 0 again
	BorderGame c;
	std::vector<std::uint8_t> plain;
	c.logic().gameState().saveBlocks(kCore, plain);
	CHECK(loadError(b.logic(), kCore, plain) == "(loaded)");
	CHECK(b.logic().activeBoundary() == 0);
	CHECK(b.shroud.cellCountX() == 25);
	CHECK(sections(b.logic()).count("active boundary") == 0u);

	// a map with one boundary cannot hold boundary 2
	BorderGame one({ { 100, 100 } });
	const std::string why = loadError(one.logic(), kCore, saved);
	CHECK(why.find("the snapshot's active boundary 2 is not a boundary of this map") != std::string::npos);
	CHECK(one.logic().activeBoundary() == 0);
}

TEST_CASE("MAP_SWITCH_BORDER save: boundary zero distinguishes startup from a switch back")
{
	const std::vector<std::string> blocks = { "obfme:GameLogic", "obfme:Economy" };
	BorderGame src, dst;
	std::vector<std::uint8_t> start, back, again;
	src.logic().gameState().saveBlocks(blocks, start);
	src.switchTo(2);
	src.switchTo(0);
	src.logic().gameState().saveBlocks(blocks, back);
	REQUIRE(loadError(dst.logic(), blocks, back) == "(loaded)");
	const auto &grid = dst.logic().economy().resources();
	CHECK(grid.cellSize() == 40.0f);
	CHECK(grid.width() == 25);
	dst.logic().gameState().saveBlocks(blocks, again);
	CHECK(again == back);
	dst.switchTo(2);
	REQUIRE(loadError(dst.logic(), blocks, start) == "(loaded)");
	CHECK(grid.cellSize() == 20.0f);
	CHECK(grid.width() == 50);
	again.clear();
	dst.logic().gameState().saveBlocks(blocks, again);
	CHECK(again == start);
}

TEST_CASE("MAP_SWITCH_BORDER save: the saved grid retains ramp cells absent from the destination pathfinder")
{
	const std::vector<std::string> blocks = { "obfme:GameLogic", "obfme:Economy" };
	BorderGame src, dst;
	src.switchTo(2);
	econtest::FlatTerrain stamped(1500.0f, 800.0f);
	stamped.block(0, 0, 40, 40, 5);
	src.logic().economy().resources().init(stamped, 40.0f, true);
	std::vector<std::uint8_t> saved, again;
	src.logic().gameState().saveBlocks(blocks, saved);
	REQUIRE(loadError(dst.logic(), blocks, saved) == "(loaded)");
	const auto &grid = dst.logic().economy().resources();
	CHECK(grid.blockedCells() == 1);
	REQUIRE(grid.cellAt(0, 0));
	CHECK(grid.cellAt(0, 0)->state == TerrainResourceManager::CELL_BLOCKED);
	dst.logic().gameState().saveBlocks(blocks, again);
	CHECK(again == saved);
}

TEST_CASE("MAP_SWITCH_BORDER save: switched grid validates its mask and loads pre-marker snapshots")
{
	BorderGame src, dst;
	src.switchTo(2);
	src.switchTo(0);
	XferSave out;
	src.logic().economy().resources().xfer(out);
	auto bytes = out.data();
	// No claimants. The first state follows version, claimant count, region,
	// dimensions, cell size, max radius and cell count. The trailer is one byte.
	const size_t first = 1 + 4 + 24 + 8 + 4 + 4 + 4;
	REQUIRE(bytes.size() == first + 25 * 25 * 8 + 8 + 1);
	REQUIRE(bytes[0] == 4);
	REQUIRE(bytes[first] == TerrainResourceManager::CELL_FREE);
	auto &grid = dst.logic().economy().resources();
	bytes[first] = TerrainResourceManager::CELL_BLOCKED;
	XferLoad bad(bytes);
	CHECK_THROWS_AS(grid.xfer(bad), XferException);
	CHECK(grid.cellSize() == 20.0f);
	CHECK(grid.width() == 50);
	// v3 stored the same grid but had no blocked count or index hash.
	bytes[first] = TerrainResourceManager::CELL_FREE;
	bytes[0] = 3;
	bytes.erase(bytes.end() - 9, bytes.end() - 1);
	XferLoad legacy(bytes);
	grid.xfer(legacy);
	REQUIRE(legacy.atEnd());
	grid.finishLoad();
	CHECK(grid.cellSize() == 40.0f);
	CHECK(grid.width() == 25);
}

TEST_CASE("MAP_SWITCH_BORDER client: the camera recomputes its constraints over the new active extent (RW 0x680EE6 -> TheTacticalView vslot 0x1B8 = "
		  "calcCameraConstraints RW 0x489364, which reads vslot 0x20 at RW 0x489381)")
{
	BorderGame b;
	CameraSettings s;
	s.loaded = true;
	s.defaultMinHeight = 120;
	s.defaultMaxHeight = 300;
	s.defaultPitchAngle = 37.5f;
	s.defaultScrollSpeedScalar = 1;
	TacticalCamera camera(s);
	camera.setViewport(1024, 768);
	camera.startMap(b.logic(), b.map, nullptr, { 500.0f, 400.0f, 0.0f });
	REQUIRE(camera.constraintValid());
	float before[4] = {};
	camera.constraint(before);
	CHECK(before[2] == 1000.0f - before[0]); // hi = extent - offset, lo = 0 + offset
	CHECK(before[3] == 1000.0f - before[1]);
	b.switchTo(2);
	CHECK(b.g.engine().stats().notes.count("[S-7665] MAP_SWITCH_BORDER: the radar's two client calls of a boundary switch (RW 0x680E74, 0x68BCC6) are not made; the camera "
											 "recomputes its constraints at its next frame, not inside the logic frame (RW 0x680EE6)") == 1); // the stop is reported, not silent
	camera.update(false, false);
	float after[4] = {};
	camera.constraint(after);
	CHECK(after[1] == after[0]); // lo = (0 + offset, 0 + offset): one offset (the camera's own frame may move it a hair from before's)
	CHECK(after[2] == 1500.0f - after[0]);
	CHECK(after[3] == 800.0f - after[1]);
}
