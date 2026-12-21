// OpenBFME. GPL-3.0.
// Unit tests for player Guard commands (MSG_DO_GUARD_POSITION, MSG_DO_GUARD_OBJECT),
// TerrainLogic::findClosestEdgePoint (BFME2 0x0067D5E0 / RVA 0x0027D5E0, tier A), and
// AIUpdateInterface::aiGuardPosition CMD_FROM_PLAYER boundary clamp (RW 0x664A2C / BFME2 0x00664BC2).

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/Player.h"
#include "GameClient/MapChunks.h"
#include "GameEngineDevice/W3DDevice/GameClient/WorldHeightMap.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"

#include <limits>

namespace
{
struct FlatTerrainFixture
{
	WorldHeightMap heightMap;
	MapChunks chunks;
	TerrainLogic terrain;

	FlatTerrainFixture(int cellsX, int cellsY, std::uint16_t rawHeight, int border = 2)
	{
		heightMap.m_width = cellsX + 2 * border;
		heightMap.m_height = cellsY + 2 * border;
		heightMap.m_borderSize = border;
		heightMap.m_data.assign((size_t)(heightMap.m_width * heightMap.m_height), rawHeight);
		heightMap.m_boundaries.push_back(ICoord2D{ cellsX, cellsY });
		heightMap.m_boundaries.push_back(ICoord2D{ cellsX / 2, cellsY / 2 });
		terrain.init(heightMap, chunks);
	}
};
} // namespace

TEST_CASE("Player guard: TerrainLogic::findClosestEdgePoint snaps closest axis and height (BFME2 0x0067D5E0)")
{
	// Boundary 0: [0, 200] x [0, 100]; Boundary 1: [0, 100] x [0, 50]; raw height 256 -> 10.0f world z
	FlatTerrainFixture fx(20, 10, 256);

	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 1.0f, 1.0f, 0.0f }) == true);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 199.0f, 99.0f, 0.0f }) == true);
	// RW 0x00664A4C..0x00664A74 / BFME2 0x00664C48..0x00664C70: strict interior (edges return false so z snaps to terrain)
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 0.0f, 50.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 200.0f, 50.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 100.0f, 0.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 100.0f, 100.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ -1.0f, 50.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(0, Coord3D{ 201.0f, 50.0f, 0.0f }) == false);
	CHECK(fx.terrain.isInBoundaryNoZ(99, Coord3D{ 10.0f, 10.0f, 0.0f }) == false);

	Coord3D out{};
	// Closest to top edge (y = 0)
	REQUIRE(fx.terrain.findClosestEdgePoint(0, Coord3D{ 80.0f, -15.0f, 0.0f }, out));
	CHECK(out.x == 80.0f);
	CHECK(out.y == 0.0f);
	CHECK(out.z == 10.0f);

	// Closest to right edge (x = 200)
	REQUIRE(fx.terrain.findClosestEdgePoint(0, Coord3D{ 225.0f, 50.0f, 0.0f }, out));
	CHECK(out.x == 200.0f);
	CHECK(out.y == 50.0f);
	CHECK(out.z == 10.0f);

	// Closest to bottom edge (y = 100)
	REQUIRE(fx.terrain.findClosestEdgePoint(0, Coord3D{ 90.0f, 130.0f, 0.0f }, out));
	CHECK(out.x == 90.0f);
	CHECK(out.y == 100.0f);
	CHECK(out.z == 10.0f);

	// Closest to left edge (x = 0)
	REQUIRE(fx.terrain.findClosestEdgePoint(0, Coord3D{ -12.0f, 40.0f, 0.0f }, out));
	CHECK(out.x == 0.0f);
	CHECK(out.y == 40.0f);
	CHECK(out.z == 10.0f);

	// Exact tie top (|y-0|=10) vs left (|x-0|=10): top wins (index 0 before index 3)
	REQUIRE(fx.terrain.findClosestEdgePoint(0, Coord3D{ -10.0f, -10.0f, 0.0f }, out));
	CHECK(out.x == -10.0f);
	CHECK(out.y == 0.0f);
	CHECK(out.z == 10.0f);

	// Active boundary 1: [0, 100] x [0, 50]
	REQUIRE(fx.terrain.findClosestEdgePoint(1, Coord3D{ 115.0f, 25.0f, 0.0f }, out));
	CHECK(out.x == 100.0f);
	CHECK(out.y == 25.0f);
	CHECK(out.z == 10.0f);

	// Non-existent boundary or non-finite input fails cleanly without mutating out
	const Coord3D sentinel{ 1.0f, 2.0f, 3.0f };
	out = sentinel;
	CHECK(fx.terrain.findClosestEdgePoint(99, Coord3D{ 50.0f, 50.0f, 0.0f }, out) == false);
	CHECK(fx.terrain.findClosestEdgePoint(0, Coord3D{ std::numeric_limits<float>::quiet_NaN(), 50.0f, 0.0f }, out) == false);
	CHECK(fx.terrain.findClosestEdgePoint(0, Coord3D{ 50.0f, std::numeric_limits<float>::infinity(), 0.0f }, out) == false);
	CHECK(out.x == 1.0f);
	CHECK(out.y == 2.0f);
	CHECK(out.z == 3.0f);
}

TEST_CASE("Player guard: MSG_DO_GUARD_POSITION and MSG_DO_GUARD_OBJECT dispatch, clamp out-of-bounds clicks, and reject malformed messages")
{
	combattest::CombatWorld w;
	FlatTerrainFixture fx(40, 40, 512); // [0, 400] x [0, 400], ground height 20.0f
	w.logic->setTerrain(&fx.terrain);

	GameLogicDispatch dispatch(*w.logic);
	AICommands aiCmds;
	aiCmds.registerHandlers(dispatch);
	CHECK(dispatch.handlerLane(MSG_DO_GUARD_POSITION) == "PLAY-4");
	CHECK(dispatch.handlerLane(MSG_DO_GUARD_OBJECT) == "PLAY-4");

	Object *u1 = w.unit("Swordsman", 'A', 100.0f, 100.0f);
	Object *u2 = w.unit("Swordsman", 'A', 120.0f, 100.0f);
	Object *ally = w.unit("Swordsman", 'A', 220.0f, 180.0f);
	Object *enemy = w.unit("Swordsman", 'B', 300.0f, 300.0f);
	w.frames(2);

	const int playerIdx = u1->getControllingPlayer()->getPlayerIndex();
	u1->getControllingPlayer()->selection() = { u1->getID(), enemy->getID() }; // enemy must be filtered out by AICommands::selection

	// 1. In-bounds MSG_DO_GUARD_POSITION
	GameMessage guardIn(MSG_DO_GUARD_POSITION, playerIdx);
	guardIn.appendLocationArgument(Coord3D{ 150.0f, 250.0f, 20.0f });
	guardIn.appendIntegerArgument(GUARDMODE_GUARD_WITHOUT_PURSUIT);
	dispatch.dispatch(guardIn);

	CHECK(dispatch.unhandled().empty());
	CHECK(dispatch.errors().empty());
	CHECK(aiCmds.stats().guardPositions == 1);
	AIUpdateInterface *ai1 = u1->getAIUpdateInterface();
	REQUIRE(ai1 != nullptr);
	CHECK(ai1->currentStateId() == (unsigned)AI_GUARD);
	CHECK(ai1->lastCommandSource() == CMD_FROM_PLAYER);
	CHECK(ai1->guardMode() == GUARDMODE_GUARD_WITHOUT_PURSUIT);
	CHECK(ai1->guardLocation().x == 150.0f);
	CHECK(ai1->guardLocation().y == 250.0f);
	CHECK(ai1->guardLocation().z == 20.0f);
	CHECK(enemy->getAIUpdateInterface()->currentStateId() != (unsigned)AI_GUARD);

	// 2. Out-of-bounds MSG_DO_GUARD_POSITION clamps to active boundary edge (x = 400, z = 20)
	GameMessage guardOut(MSG_DO_GUARD_POSITION, playerIdx);
	guardOut.appendLocationArgument(Coord3D{ 450.0f, 210.0f, 0.0f });
	guardOut.appendIntegerArgument(GUARDMODE_NORMAL);
	dispatch.dispatch(guardOut);

	CHECK(aiCmds.stats().guardPositions == 2);
	CHECK(ai1->currentStateId() == (unsigned)AI_GUARD);
	CHECK(ai1->guardMode() == GUARDMODE_NORMAL);
	CHECK(ai1->guardLocation().x == 400.0f);
	CHECK(ai1->guardLocation().y == 210.0f);
	CHECK(ai1->guardLocation().z == 20.0f);

	// 2b. Click directly ON the boundary edge (x = 400) is outside strict interior, so z snaps to terrain height 20.0f
	GameMessage guardEdge(MSG_DO_GUARD_POSITION, playerIdx);
	guardEdge.appendLocationArgument(Coord3D{ 400.0f, 210.0f, 0.0f });
	guardEdge.appendIntegerArgument(GUARDMODE_NORMAL);
	dispatch.dispatch(guardEdge);

	CHECK(aiCmds.stats().guardPositions == 3);
	CHECK(ai1->guardLocation().x == 400.0f);
	CHECK(ai1->guardLocation().y == 210.0f);
	CHECK(ai1->guardLocation().z == 20.0f);

	// 3. MSG_DO_GUARD_OBJECT on fresh unit u2 enters AI_GUARD with GUARDTARGET_OBJECT
	u2->getControllingPlayer()->selection() = { u2->getID() };
	GameMessage guardObj(MSG_DO_GUARD_OBJECT, playerIdx);
	guardObj.appendObjectIDArgument(ally->getID());
	guardObj.appendIntegerArgument(GUARDMODE_GUARD_FLYING_UNITS_ONLY);
	dispatch.dispatch(guardObj);

	CHECK(aiCmds.stats().guardObjects == 1);
	AIUpdateInterface *ai2 = u2->getAIUpdateInterface();
	REQUIRE(ai2 != nullptr);
	CHECK(ai2->currentStateId() == (unsigned)AI_GUARD);
	CHECK(ai2->lastCommandSource() == CMD_FROM_PLAYER);
	CHECK(ai2->guardTargetType() == GUARDTARGET_OBJECT);
	CHECK(ai2->guardObject() == ally->getID());
	CHECK(ai2->guardMode() == GUARDMODE_GUARD_FLYING_UNITS_ONLY);

	// 3b. MSG_DO_GUARD_OBJECT after guardHere() keeps GUARDTARGET_LOCATION while storing m_guardObject and m_guardMode
	// (retail quirk verified at RW 0x00664B19 / RW 0x00752DC7 and BFME2 0x00664D0E / BFME2 0x0075135D: AIGuardState::onExit
	// never calls clearGuardTargetType(), matching test_bfme2camp1_m3.cpp).
	Object *u3 = w.unit("Swordsman", 'A', 140.0f, 100.0f);
	w.frames(1);
	AIUpdateInterface *ai3 = u3->getAIUpdateInterface();
	REQUIRE(ai3 != nullptr);
	ai3->guardHere(GUARDMODE_NORMAL);
	REQUIRE(ai3->guardTargetType() == GUARDTARGET_LOCATION);
	u3->getControllingPlayer()->selection() = { u3->getID() };
	GameMessage guardObjAfterMove(MSG_DO_GUARD_OBJECT, playerIdx);
	guardObjAfterMove.appendObjectIDArgument(ally->getID());
	guardObjAfterMove.appendIntegerArgument(GUARDMODE_GUARD_WITHOUT_PURSUIT);
	dispatch.dispatch(guardObjAfterMove);
	CHECK(aiCmds.stats().guardObjects == 2);
	CHECK(ai3->currentStateId() == (unsigned)AI_GUARD);
	CHECK(ai3->guardTargetType() == GUARDTARGET_LOCATION);
	CHECK(ai3->guardObject() == ally->getID());
	CHECK(ai3->guardMode() == GUARDMODE_GUARD_WITHOUT_PURSUIT);

	// 3c. HORDE_MEMBER refuses CMD_FROM_PLAYER guard commands (RW 0x006649D7 / RW 0x00664B1D)
	Object *member = w.unit("Swordsman", 'A', 160.0f, 100.0f);
	member->setStatus((unsigned)CombatNames::statuses().hordeMember, true);
	member->getControllingPlayer()->selection() = { member->getID() };
	GameMessage guardMemberPos(MSG_DO_GUARD_POSITION, playerIdx);
	guardMemberPos.appendLocationArgument(Coord3D{ 180.0f, 180.0f, 20.0f });
	guardMemberPos.appendIntegerArgument(GUARDMODE_NORMAL);
	dispatch.dispatch(guardMemberPos);
	CHECK(member->getAIUpdateInterface()->currentStateId() != (unsigned)AI_GUARD);

	// 4. MSG_DO_GUARD_OBJECT with non-existent target is a safe no-op (not an error)
	GameMessage guardMissing(MSG_DO_GUARD_OBJECT, playerIdx);
	guardMissing.appendObjectIDArgument((ObjectID)999999u);
	guardMissing.appendIntegerArgument(GUARDMODE_NORMAL);
	dispatch.dispatch(guardMissing);
	CHECK(dispatch.errors().empty());
	CHECK(aiCmds.stats().guardObjects == 2);

	// 5. Malformed guard messages (NaN location, out-of-range GuardMode, missing mode arg) are rejected
	GameMessage badNan(MSG_DO_GUARD_POSITION, playerIdx);
	badNan.appendLocationArgument(Coord3D{ std::numeric_limits<float>::quiet_NaN(), 10.0f, 0.0f });
	badNan.appendIntegerArgument(GUARDMODE_NORMAL);
	dispatch.dispatch(badNan);

	GameMessage badMode(MSG_DO_GUARD_POSITION, playerIdx);
	badMode.appendLocationArgument(Coord3D{ 50.0f, 50.0f, 0.0f });
	badMode.appendIntegerArgument(99);
	dispatch.dispatch(badMode);

	GameMessage badObjMode(MSG_DO_GUARD_OBJECT, playerIdx);
	badObjMode.appendObjectIDArgument(ally->getID());
	badObjMode.appendIntegerArgument(-1);
	dispatch.dispatch(badObjMode);

	GameMessage badMissingMode(MSG_DO_GUARD_POSITION, playerIdx);
	badMissingMode.appendLocationArgument(Coord3D{ 50.0f, 50.0f, 0.0f });
	dispatch.dispatch(badMissingMode);

	CHECK(aiCmds.stats().rejected == 4);
	CHECK(dispatch.unhandled().size() == 2);
	CHECK(dispatch.unhandled().at(MSG_DO_GUARD_POSITION) == 3);
	CHECK(dispatch.unhandled().at(MSG_DO_GUARD_OBJECT) == 1);
	CHECK(dispatch.errors().empty());
}
