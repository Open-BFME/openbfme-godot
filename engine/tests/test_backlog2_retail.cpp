// OpenBFME unit tests (lane BACKLOG2) on a retail skirmish (Evendim, Men against Mordor): what retail does to the ground before a structure appears there
// (GameLogic/ConstructionSite.h). SKIP loudly when ROTWK_INSTALL / BFME2_INSTALL are unset.

#include "HordeCompleteTestUtil.h"
#include "doctest.h"

#include "BuildTestUtil.h"
#include "AISceneTestUtil.h"

#include "Common/NumericState.h"
#include "Common/Player.h"
#include "Common/RandomValue.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIPathfindHost.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "Common/BuildAssistant.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/ObjectGeometry.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace
{
GameMessage selectMsg(int player, ObjectID id)
{
	GameMessage m(MSG_CREATE_SELECTED_GROUP, player);
	m.appendBooleanArgument(true);
	m.appendObjectIDArgument(id);
	return m;
}

Object *spawn(GameLogic &logic, const char *name, Player &owner, const Coord3D &at)
{
	const ThingTemplate *t = logic.things().findTemplate(name);
	REQUIRE_MESSAGE(t != nullptr, "retail template " << name);
	Object *o = logic.newObject(t, owner.getDefaultTeam(), ObjectStatusMaskType{});
	REQUIRE_MESSAGE(o != nullptr, name);
	Coord3D p = at;
	o->setPosition(&p);
	testutil::completeHorde(o); // a horde makes its members where it stands (onBuildComplete, RW 0x8718ED)
	return o;
}

// the draws one file made, in order
std::vector<GameLogicRandom::Call> drawsOf(GameLogic &logic, const char *file)
{
	std::vector<GameLogicRandom::Call> out;
	for (const GameLogicRandom::Call &c : logic.random().callLog())
	{
		if (c.file == file)
		{
			out.push_back(c);
		}
	}
	return out;
}

float boundingCircle(const ThingTemplate &tt)
{
	PathfindGeometry g;
	ObjectGeometry::fillPathfindGeometry(*tt.getFinalOverride(), g);
	return g.boundingCircleRadius();
}

// the goal RW 0x797465 gives a unit it moves (see GameLogic/ConstructionSite.h): the radius of the box around the site and the two draws
Coord3D buildAssistantGoal(const ThingTemplate &what, const Coord3D &site, float r1, float angle)
{
	const std::vector<ObjectGeometry::Shape> shapes = ObjectGeometry::shapesOf(*what.getFinalOverride());
	float circle;
	if (shapes.size() == 1 && shapes[0].type == ObjectGeometry::SHAPE_BOX)
	{
		circle = boundingCircle(what); // RW 0x7974BB: the template's own single box
	}
	else
	{
		PathfindGeometry box; // RW 0x7974AB: BOX(10, c, c) at no offset
		box.type = PATHFIND_GEOMETRY_BOX;
		box.majorRadius = box.minorRadius = boundingCircle(what);
		box.height = 10.0f;
		circle = box.boundingCircleRadius();
	}
	const float radius = SimMath::mulf32(circle, 1.4f);
	const float v = NumericState::fstpDword(NumericState::pc24MulW(r1, radius));
	const float s = SimMath::sinf32(angle), c = SimMath::cosf32(angle);
	return { SimMath::addf32(site.x, SimMath::subf32(SimMath::mulf32(c, v), SimMath::mulf32(s, 0.0f))),
		SimMath::addf32(site.y, SimMath::addf32(SimMath::mulf32(s, v), SimMath::mulf32(c, 0.0f))), site.z };
}

std::uint32_t bitsOf(float f)
{
	std::uint32_t u;
	std::memcpy(&u, &f, sizeof u);
	return u;
}

bool alive(GameLogic &logic, ObjectID id)
{
	const Object *o = logic.findObjectByID(id);
	return o && !o->isDestroyed();
}
} // namespace

TEST_CASE("BACKLOG2 S-653: a plot's build clears the shrubbery off the site and sends the allied units standing there away; an enemy stays (RW 0x797796 -> 0x796576 / 0x797465)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	buildtest::Game g;
	REQUIRE_MESSAGE(buildtest::startGame(*s, "FactionMen", "FactionMordor", 4242, g, &error), error);
	LiveGame &live = *g.live;
	GameLogic &logic = live.logic();
	Player *men = live.players().findPlayerWithName(live.report().startSlotPlayers[0]);
	Player *mordor = live.players().findPlayerWithName(live.report().startSlotPlayers[1]);
	REQUIRE(men);
	REQUIRE(mordor);
	std::vector<Object *> pads;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getControllingPlayer() == men && o->getTemplate()->getName() == "MenFortressExpansionPadSide")
		{
			pads.push_back(o);
		}
	}
	REQUIRE(pads.size() == 2); // the Men fortress's two side pads (Fortress_Men)
	const ThingTemplate *tower = logic.things().findTemplate("MenArrowTowerExpansion")->getFinalOverride(); // MenFortressExpansionPadSideCommandSet
	const int pi = men->getPlayerIndex();
	auto build = [&](Object *pad) {
		// the dispatcher's cases run here directly (as the frame's command list would run them), so the orders are read before the AI's frame acts on them
		live.dispatch().dispatch(selectMsg(pi, pad->getID()));
		GameMessage m(MSG_FOUNDATION_CONSTRUCT, pi);
		m.appendIntegerArgument((int)tower->getTemplateID());
		m.appendLocationArgument(*pad->getPosition());
		m.appendRealArgument(0.0f);
		live.dispatch().dispatch(m);
		Object *built = nullptr;
		for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
		{
			built = o->getTemplate() == tower && !o->isDestroyed() && o->getProducerID() == pad->getID() ? o : built;
		}
		return built;
	};
	logic.random().enableCallLog(true);
	// 1. an enemy on the site: no order, no draw (Player RW 0x6ADBEB: ENEMIES)
	const Coord3D siteB = *pads[1]->getPosition();
	Object *gothmog = spawn(logic, "MordorGothmog", *mordor, { siteB.x + 6.0f, siteB.y, siteB.z });
	logic.runLogicFrame();
	logic.random().clearCallLog();
	REQUIRE(build(pads[1]));
	CHECK(drawsOf(logic, "BuildAssistant.cpp").empty());
	CHECK(gothmog->getAIUpdateInterface()->evenIfSleepingOrders() == 0u);
	logic.destroyObject(gothmog);
	logic.runLogicFrame();
	// 2. a tree (KindOf SHRUBBERY) on the other site, Boromir (Men) beside it and a second Men hero far away (the control)
	const Coord3D site = *pads[0]->getPosition();
	const ObjectID tree = spawn(logic, "PTree_cine", *men, site)->getID();
	Object *boromir = spawn(logic, "GondorBoromir", *men, { site.x + 6.0f, site.y, site.z });
	Object *far = spawn(logic, "GondorAragorn", *men, { site.x + 600.0f, site.y, site.z });
	logic.runLogicFrame();
	REQUIRE(alive(logic, tree));
	REQUIRE_FALSE(boromir->getAIUpdateInterface()->isMoving()); // a moving unit draws but takes no order (RW 0x797732)
	logic.random().clearCallLog();
	REQUIRE(build(pads[0]));
	CHECK_FALSE(alive(logic, tree)); // RW 0x796602: destroyObject
	// exactly one unit was moved: Boromir drew the radius (0.5 .. 1.5, BuildAssistant line 0xE41), then the angle (-pi .. pi, line 0xE44)
	const std::vector<GameLogicRandom::Call> draws = drawsOf(logic, "BuildAssistant.cpp");
	REQUIRE(draws.size() == 2);
	CHECK(draws[0].real);
	CHECK(draws[0].rlo == 0.5f);
	CHECK(draws[0].rhi == 1.5f);
	CHECK(draws[0].line == 0xE41);
	CHECK(draws[1].rlo == -3.14159274f);
	CHECK(draws[1].rhi == 3.14159274f);
	CHECK(draws[1].line == 0xE44);
	const Coord3D want = buildAssistantGoal(*tower, site, draws[0].rresult, draws[1].rresult);
	CHECK(boromir->getAIUpdateInterface()->evenIfSleepingOrders() == 1u);
	const Coord3D got = boromir->getAIUpdateInterface()->lastEvenIfSleepingGoal();
	CHECK(got.x == want.x);
	CHECK(got.y == want.y);
	CHECK(far->getAIUpdateInterface()->evenIfSleepingOrders() == 0u);
	logic.runLogicFrame();
	CHECK(boromir->getAIUpdateInterface()->isMoving());
	logic.random().enableCallLog(false);
}

TEST_CASE("BACKLOG2 S-653: a dead structure that starts its rebuild sends the allied units on it away (RW 0x85679D -> 0x797465)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	buildtest::Game g;
	REQUIRE_MESSAGE(buildtest::startGame(*s, "FactionMen", "FactionMordor", 4242, g, &error), error);
	LiveGame &live = *g.live;
	GameLogic &logic = live.logic();
	// Keep the rebuild movement vector independent of Easy roaming's shared RNG draws from frame 35.
	testutil::deferRoamingDefense(logic, live.players().findPlayerWithName(live.report().startSlotPlayers[1])->getPlayerIndex());
	Player *men = live.players().findPlayerWithName(live.report().startSlotPlayers[0]);
	REQUIRE(men);
	// a free Men wall segment far from the bases (KeepObjectDie: it stays in the world dead), killed, then Boromir on its rubble
	// beside the Men fortress (walkable ground)
	Object *pad = nullptr;
	for (Object *o = logic.getFirstObject(); o && !pad; o = o->getNextObject())
	{
		pad = (o->getControllingPlayer() == men && o->getTemplate()->getName() == "MenFortressExpansionPadSide") ? o : nullptr;
	}
	REQUIRE(pad);
	const Coord3D site{ pad->getPosition()->x + 110.0f, pad->getPosition()->y + 110.0f, pad->getPosition()->z };
	Object *wall = spawn(logic, "GondorCastleWallSegment", *men, site);
	wall->friend_onBuildComplete();
	logic.runLogicFrame();
	wall->kill(DAMAGE_UNRESISTABLE, 0);
	for (int i = 0; i < 3; ++i)
	{
		logic.runLogicFrame();
	}
	REQUIRE(logic.findObjectByID(wall->getID()) == wall);
	REQUIRE(wall->isEffectivelyDead());
	Object *boromir = spawn(logic, "GondorBoromir", *men, { site.x + 4.0f, site.y, site.z });
	logic.runLogicFrame();
	GettingBuiltBehavior *gb = dynamic_cast<GettingBuiltBehavior *>(wall->findModule("GettingBuiltBehavior"));
	REQUIRE(gb);
	logic.random().enableCallLog(true);
	logic.random().clearCallLog();
	gb->startConstruction(true); // the rebuild's start (RW 0x8566DF slot 1, forced: no price)
	const std::vector<GameLogicRandom::Call> draws = drawsOf(logic, "BuildAssistant.cpp");
	REQUIRE(draws.size() == 2);
	const Coord3D want = buildAssistantGoal(*static_cast<const ThingTemplate *>(wall->getTemplate()), *wall->getPosition(), draws[0].rresult, draws[1].rresult);
	const Coord3D got = boromir->getAIUpdateInterface()->lastEvenIfSleepingGoal();
	CHECK(got.x == want.x);
	CHECK(got.y == want.y);
	logic.random().enableCallLog(false);
	// the movement: he walks to the spot the order named (open ground: the path ends on it) and stands there
	const Coord3D start = *boromir->getPosition();
	int walked = 0;
	for (int i = 0; i < 60; ++i)
	{
		logic.runLogicFrame();
		walked += boromir->getAIUpdateInterface()->isMoving() ? 1 : 0;
	}
	// pinned (measured, Linux / GCC): he walks 10 frames and stops on the cell the move state adjusted the ordered spot to. Lane TARGET-1: was 7 frames to
	// (1144594432, 1167152128): the mood scans' one-off random offsets (RW 0x6686F0) draw from the logic generator before the rebuild's two draws, so the
	// ordered spot moved
	// merge queue q33 (measured at each merge point): #133's straight production exits move the scene's draws before the rebuild's two: he walks 8 frames and
	// stops at x 1144266752 (10 / 1143611392), y unchanged
	// lane PATH-REBUILD (RW 0x767B0E: the found path's first segment bent from his facing and its corners rounded): he walks the same 8 frames and stops at
	// (1144758272, 1167090688) (was 1144266752, 1167193088)
	// merge queue q38 (LOCODIST-1: the locomotor distance to the goal follows RW 0x664127, the path length left instead of the 2D line; measured once on the
	// merged tree and at its merge point): he walks 15 frames (8) and stops at (1144266752, 1167152128)
	// pin: #207 (ClassifyWall's edge pass RW 0x936686 .. 0x936811: the wall tops' rims refuse every locomotor, the closest height layer RW 0x9362A3, every ramp stamped again newest first RW 0x935BFF; routes and the random stream move at Helm's Deep), measured once on the merged tree and at each merge point (#211, QPATH-1, SIEGEFALL-1 and TOPPLE-1 keep it): Boromir walks 17 frames (15) and stops on the same spot
	// pin: accuracy/game-start: retail game-start draws (RW 0x605E03 / 0x73173A / 0x631392) and WallHubTemplate map objects (RW 0x70EF74) shift the random spot
	// before rebuild: Boromir walks the same 17 frames and stops at x 1144430592u (was 1144266752u), y unchanged.
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only): cell reservation and exact retail path search change the rebuilt wall's step-off route to 8 moving frames.
	// pin: accuracy/construction-dozer-action: both fortresses draw more at the start (the push out after each castle part, RW 0x8591F4, finds the
	// citadel it just built, and construct's teleport RW 0x8589C5 sends that citadel idle), so the random spot changes: he walks 9 frames and stops at (1145413632u, 1167111168u) (was 8 and (1144758272u, 1167049728u))
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): every AI machine starts the four attack machines nested in its states when it is made (RW 0x753755),
	// and each start draws the idle state's sleep offset (RW 0x7489B6), so the random spot moves: 10 frames (9) to (1145085952, 1167172608) (was 1145413632, 1167111168)
	CHECK(walked == 10);
	CHECK(bitsOf(boromir->getPosition()->x) == 1145085952u);
	CHECK(bitsOf(boromir->getPosition()->y) == 1167172608u);
	CHECK(bitsOf(start.x) == 1144391642u);
}

TEST_CASE("BACKLOG2 S-950: the foundation's creation interface clears the pad and pushes the units on it out to the nearer of two random spots (RW 0x859198 -> 0x858C41 / 0x858CFC)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	buildtest::Game g;
	REQUIRE_MESSAGE(buildtest::startGame(*s, "FactionMen", "FactionMordor", 4242, g, &error), error);
	LiveGame &live = *g.live;
	GameLogic &logic = live.logic();
	Player *men = live.players().findPlayerWithName(live.report().startSlotPlayers[0]);
	REQUIRE(men);
	Object *pad = nullptr;
	for (Object *o = logic.getFirstObject(); o && !pad; o = o->getNextObject())
	{
		pad = (o->getControllingPlayer() == men && o->getTemplate()->getName() == "MenFortressExpansionPadSide") ? o : nullptr;
	}
	REQUIRE(pad);
	const Coord3D site = *pad->getPosition();
	const ObjectID tree = spawn(logic, "PTree_cine", *men, site)->getID();
	Object *boromir = spawn(logic, "GondorBoromir", *men, { site.x + 6.0f, site.y + 2.0f, site.z });
	logic.runLogicFrame();
	FoundationAIUpdate *foundation = nullptr;
	for (const std::unique_ptr<BehaviorModule> &mod : pad->modules())
	{
		foundation = foundation ? foundation : mod->getFoundationAIUpdate();
	}
	REQUIRE(foundation);
	const ThingTemplate *tower = logic.things().findTemplate("MenArrowTowerExpansion")->getFinalOverride();
	logic.random().enableCallLog(true);
	logic.random().clearCallLog();
	Object *made = foundation->createOnSite(*tower, site, 0.0f, *men, true);
	REQUIRE(made);
	CHECK(made->getTemplate()->getFinalOverride() == tower);
	CHECK_FALSE(alive(logic, tree));
	// Boromir: the radius draw (line 0x2AB), then two angles (lines 0x2AF, 0x2B7): the tower is no WALK_ON_TOP_OF_WALL template
	const std::vector<GameLogicRandom::Call> draws = drawsOf(logic, "FoundationAIUpdate.cpp");
	// three units were in the way: the tower just built, Boromir and the fortress citadel next to the pad (both buildings have an AI; RW 0x858CFC has no IMMOBILE
	// test). Each drew the radius (line 0x2AB), then two angles (lines 0x2AF, 0x2B7): the tower is no WALK_ON_TOP_OF_WALL template. The tower's worker is INERT
	// pin: accuracy/construction-dozer-action: 6 -> 9 draws: construct puts the tower back into the world at its place (RW 0x8589F8 -> 0x68E31F), so the push out
	// after it (RW 0x8591F4) finds the tower too; before, only the citadel and Boromir were on the partition's cells there
	REQUIRE(draws.size() == 9);
	for (size_t k = 0; k < 9; ++k)
	{
		CHECK(draws[k].line == (k % 3 == 0 ? 0x2AB : (k % 3 == 1 ? 0x2AF : 0x2B7)));
	}
	// the model: gi = BOX(50, the tower's x / y half extents * 1.5); radius = gi's circle * 1.5; dest1 = site + (v, 0) turned by a1, dest2 = that turned again by
	// a2; the goal is the nearer of the two (dest1 when the unit is farther from dest2)
	const std::vector<ObjectGeometry::Shape> shapes = ObjectGeometry::shapesOf(*tower);
	float hx = 0.0f, hy = 0.0f;
	for (const ObjectGeometry::Shape &sh : shapes)
	{
		if (sh.active)
		{
			const float rx = sh.majorRadius, ry = sh.type == ObjectGeometry::SHAPE_BOX ? sh.minorRadius : sh.majorRadius;
			hx = std::max(hx, std::max(SimMath::addf32(sh.offsetX, rx), SimMath::subf32(rx, sh.offsetX)));
			hy = std::max(hy, std::max(SimMath::addf32(sh.offsetY, ry), SimMath::subf32(ry, sh.offsetY)));
		}
	}
	PathfindGeometry box;
	box.type = PATHFIND_GEOMETRY_BOX;
	box.majorRadius = SimMath::mulf32(hx, 1.5f);
	box.minorRadius = SimMath::mulf32(hy, 1.5f);
	box.height = 50.0f;
	const float radius = SimMath::mulf32(box.boundingCircleRadius(), 1.5f);
	auto model = [&](size_t k, const Coord3D &at) {
		const float v = NumericState::fstpDword(NumericState::pc24MulW(draws[k].rresult, radius));
		const float s1 = SimMath::sinf32(draws[k + 1].rresult), c1 = SimMath::cosf32(draws[k + 1].rresult);
		const float vx = SimMath::subf32(SimMath::mulf32(c1, v), SimMath::mulf32(s1, 0.0f)), vy = SimMath::addf32(SimMath::mulf32(s1, v), SimMath::mulf32(c1, 0.0f));
		const float s2 = SimMath::sinf32(draws[k + 2].rresult), c2 = SimMath::cosf32(draws[k + 2].rresult);
		const float wx = SimMath::subf32(SimMath::mulf32(c2, vx), SimMath::mulf32(s2, vy)), wy = SimMath::addf32(SimMath::mulf32(vx, s2), SimMath::mulf32(c2, vy));
		const Coord3D d1{ SimMath::addf32(site.x, vx), SimMath::addf32(site.y, vy), site.z }, d2{ SimMath::addf32(site.x, wx), SimMath::addf32(site.y, wy), site.z };
		const float e1 = SimMath::addf32(SimMath::mulf32(SimMath::subf32(at.y, d1.y), SimMath::subf32(at.y, d1.y)), SimMath::mulf32(SimMath::subf32(at.x, d1.x), SimMath::subf32(at.x, d1.x)));
		const float e2 = SimMath::addf32(SimMath::mulf32(SimMath::subf32(at.y, d2.y), SimMath::subf32(at.y, d2.y)), SimMath::mulf32(SimMath::subf32(at.x, d2.x), SimMath::subf32(at.x, d2.x)));
		return e2 > e1 ? d1 : d2;
	};
	AIUpdateInterface *bai = boromir->getAIUpdateInterface();
	AIUpdateInterface *tai = made->getAIUpdateInterface();
	REQUIRE(tai);
	CHECK(bai->evenIfSleepingOrders() == 1u);
	CHECK(tai->evenIfSleepingOrders() == 1u); // RW 0x664485: an IMMOBILE object is never moving, so the order is given to it as well; it stays where it is (below)
	// the partition's order decides who drew first (pinned here): which triple gives a unit its goal
	auto tripleOf = [&](const Object &unit) {
		const Coord3D goal = unit.getAIUpdateInterface()->lastEvenIfSleepingGoal();
		for (size_t k = 0; k < 9; k += 3)
		{
			const Coord3D want = model(k, *unit.getPosition());
			if (goal.x == want.x && goal.y == want.y)
			{
				return (int)(k / 3);
			}
		}
		return -1;
	};
	Object *citadel = nullptr;
	for (Object *o = logic.getFirstObject(); o && !citadel; o = o->getNextObject())
	{
		citadel = (o->getControllingPlayer() == men && o->getTemplate()->getName() == "MenFortressCitadel") ? o : nullptr;
	}
	REQUIRE(citadel);
	CHECK(tripleOf(*made) == 0);
	CHECK(tripleOf(*boromir) == 1);
	CHECK(tripleOf(*citadel) == 2);
	CHECK(citadel->getAIUpdateInterface()->evenIfSleepingOrders() == 2u); // the first when the castle itself was built at the start (RW 0x8591F4)
	const Coord3D citadelAt = *citadel->getPosition();
	CHECK(made->getPosition()->x == site.x);
	CHECK(made->getPosition()->y == site.y);
	logic.random().enableCallLog(false);
	logic.runLogicFrame();
	REQUIRE(bai->isMoving());
	int walked = 0;
	while (bai->isMoving() && walked < 300)
	{
		logic.runLogicFrame();
		++walked;
	}
	// neither building moved
	CHECK(made->getPosition()->x == site.x);
	CHECK(made->getPosition()->y == site.y);
	CHECK(citadel->getPosition()->x == citadelAt.x);
	CHECK(citadel->getPosition()->y == citadelAt.y);
	// pinned (measured, Linux / GCC): he walks 15 frames to the cell the move state adjusted the ordered spot to
	// Lane TARGET-1: was 15 frames to (1143119872, 1166701568): the mood scans' random offset draws (RW 0x6686F0) come before the pad's draws
	// lane PATH-REBUILD (RW 0x767B0E, with the arc's segment count at x87 precision control 24 (RW 0x765E00; measured twice on the lane's tree)): the same 22 frames to the same cell
	// pin: accuracy/game-start: retail game-start draws (RW 0x605E03 / 0x73173A / 0x631392) and WallHubTemplate map objects (RW 0x70EF74) shift the random exit
	// spot before pad creation: Boromir walks 14 frames (was 22) and stops at (1143119872u, 1166701568u).
	// pin: accuracy/construction-dozer-action: both fortresses draw more at the start (the push out after each castle part, RW 0x8591F4, finds the
	// citadel it just built, and construct's teleport RW 0x8589C5 sends that citadel idle), so the spots here change: he walks 16 frames (14) and stops at (1142628352u, 1166967808u) (1143119872u, 1166701568u)
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the same draws (RW 0x753755, RW 0x7489B6) move the random exit spot: he walks 31 frames (16) and stops at
	// (1140995483, 1166639437) (was 1142628352, 1166967808)
	CHECK(walked == 31);
	CHECK(bitsOf(boromir->getPosition()->x) == 1140995483u);
	CHECK(bitsOf(boromir->getPosition()->y) == 1166639437u);
	logic.random().enableCallLog(false);
}

// ---- S-951: a player's unpack and pack of a camp (MSG_CASTLE_UNPACK 1085, MSG_CASTLE_PACK 1086, MSG_CASTLE_UNPACK_EXPLICIT_OBJECT 1087) ----------------------------
namespace
{
struct CampGame
{
	buildtest::Game g;
	LiveGame *live = nullptr;
	GameLogic *logic = nullptr;
	Player *men = nullptr;
	int pi = -1;
	CampGame(starttest::Shared &s)
	{
		std::string error;
		REQUIRE_MESSAGE(buildtest::startGame(s, "FactionMen", "FactionMordor", 4242, g, &error), error);
		live = g.live.get();
		logic = &live->logic();
		men = live->players().findPlayerWithName(live->report().startSlotPlayers[0]);
		REQUIRE(men);
		pi = men->getPlayerIndex();
	}
	// a flag placed in the open with a Men hero beside it: the capture scan (RW 0x79B3C4, every 5 frames) gives it to Men
	Object *capturedFlag(const char *name, const Coord3D &at)
	{
		Object *flag = spawn(*logic, name, *men, at);
		flag->friend_onBuildComplete();
		spawn(*logic, "GondorBoromir", *men, { at.x + 40.0f, at.y, at.z });
		for (int i = 0; i < 12; ++i)
		{
			logic->runLogicFrame();
		}
		REQUIRE(flag->getControllingPlayer() == men);
		live->dispatch().dispatch(selectMsg(pi, flag->getID()));
		return flag;
	}
	void setMoney(std::uint32_t amount)
	{
		men->getMoney()->withdraw(men->getMoney()->countMoney(), nullptr, false);
		men->getMoney()->deposit(amount, nullptr, false);
	}
	std::uint32_t money() const { return men->getMoney()->countMoney(); }
};
} // namespace

TEST_CASE("BACKLOG2 S-951: a captured camp flag's unpack (MSG_CASTLE_UNPACK) costs its side's 2000, unpacks Camp_Men over FadeTime + BuildTime, and refuses when too poor or busy; pack takes it down (RW 0x77C2C1 / 0x77C265)")
{
	OPENBFME_REQUIRE_START(s);
	CampGame c(*s);
	GameLogic &logic = *c.logic;
	Object *flag = c.capturedFlag("CampFlag", { 1500.0f, 1500.0f, 0.0f });
	CastleBehavior *cb = dynamic_cast<CastleBehavior *>(flag->findModule("CastleBehavior"));
	REQUIRE(cb);
	REQUIRE(cb->state() == CastleBehavior::STATE_IDLE);
	REQUIRE(cb->data()->entryFor("Men"));
	CHECK(cb->data()->entryFor("Men")->cost == 2000u); // civilianbuildings.ini: CastleToUnpackForFaction = Men Camp_Men 2000
	CHECK(cb->unpackCost(c.men) == 2000u);
	// too poor: refused, nothing paid, nothing changes (the whole state hash)
	c.setMoney(1999);
	const std::uint32_t before = logic.computeStateHash();
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_UNPACK, c.pi));
	CHECK(logic.computeStateHash() == before);
	CHECK(c.money() == 1999u);
	CHECK(cb->state() == CastleBehavior::STATE_IDLE);
	// malformed (the client sends no argument): with the money to pay, an unpack carrying an argument is refused by name and nothing changes
	c.setMoney(2500);
	{
		const size_t errors0 = logic.report().errors.size();
		const std::uint32_t h0 = logic.computeStateHash();
		GameMessage bad(MSG_CASTLE_UNPACK, c.pi);
		bad.appendIntegerArgument(1);
		c.live->dispatch().dispatch(bad);
		CHECK(logic.computeStateHash() == h0);
		CHECK(c.money() == 2500u);
		CHECK(cb->state() == CastleBehavior::STATE_IDLE);
		const std::vector<std::string> errors = logic.report().errors;
		REQUIRE(errors.size() == errors0 + 1);
		CHECK(errors.back().find("MSG_CASTLE_UNPACK from player") == 0);
		CHECK(errors.back().find("malformed") != std::string::npos);
	}
	// enough: paid at once, the price kept (+ 0x4C), state 1
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_UNPACK, c.pi));
	CHECK(c.money() == 500u);
	CHECK(cb->storedPrice() == 2000.0f);
	CHECK(cb->state() == CastleBehavior::STATE_PACKED);
	// busy: a second order is refused and costs nothing
	c.setMoney(5000);
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_UNPACK, c.pi));
	CHECK(c.money() == 5000u);
	// the timed unpack: state 2 on the module's next update (state 0 sleeps 5 frames, RW 0x79D0D5; the layout is made then), FadeTime 2 s, BuildTime 5 s
	// (default), then state 4 with the keep
	int wait = 0;
	while (cb->state() == CastleBehavior::STATE_PACKED && wait < 5)
	{
		logic.runLogicFrame();
		++wait;
	}
	CHECK(cb->state() == CastleBehavior::STATE_UNPACKING);
	// Camp_Men: the camp's floor, keep, eleven walls, five defence nodes and six building foundations (the rock goes to the neutral player). Lane BUILDCLEAR-1:
	// the layout's 11 GBCampWall entries are a ring of touching segments; RotWK's member test (RW 0x796E9A: bit 0x100, the CampFlag is BASE_SITE) ignores the
	// castle's own members, so all 11 stand (ZH's overlap rule let neighbouring segments refuse each other and kept 5)
	std::map<std::string, int> made;
	Object *keep = nullptr;
	for (ObjectID id : cb->ownedObjects())
	{
		Object *o = logic.findObjectByID(id);
		REQUIRE(o);
		++made[o->getTemplate()->getName()];
		keep = o->getTemplate()->getName() == "GondorCampKeep" ? o : keep;
	}
	CHECK(made["GondorCampKeep"] == 1);
	CHECK(made["GBCampWall"] == 11);
	CHECK(made["GondorBuildingFoundation"] == 6);
	REQUIRE(keep);
	CHECK(keep->getControllingPlayer() == c.men);
	const ObjectID keepID = keep->getID(); // the pack below destroys and frees the keep
	int frames = 0;
	while (cb->state() != CastleBehavior::STATE_UNPACKED && frames < 100)
	{
		logic.runLogicFrame();
		++frames;
	}
	CHECK(cb->state() == CastleBehavior::STATE_UNPACKED);
	CHECK(frames == 36); // FadeTime 2 s and BuildTime 5 s at 5 frames a second, plus the frame on which the binary32 timer of RW 0x79CF2A first falls below 0
	// pack (MSG_CASTLE_PACK): abandon at once (state 5), then after FadeTime the members are destroyed
	const std::vector<ObjectID> owned = cb->ownedObjects();
	{
		// a pack carrying an argument is malformed: refused by name, the camp stays unpacked, the hash unchanged
		const size_t errors0 = logic.report().errors.size();
		const std::uint32_t h0 = logic.computeStateHash();
		GameMessage bad(MSG_CASTLE_PACK, c.pi);
		bad.appendBooleanArgument(true);
		c.live->dispatch().dispatch(bad);
		CHECK(logic.computeStateHash() == h0);
		CHECK(cb->state() == CastleBehavior::STATE_UNPACKED);
		const std::vector<std::string> errors = logic.report().errors;
		REQUIRE(errors.size() == errors0 + 1);
		CHECK(errors.back().find("MSG_CASTLE_PACK from player") == 0);
		CHECK(errors.back().find("malformed") != std::string::npos);
	}
	// the unpacked flag is UNSELECTABLE (RW 0x79C07E): it stays selected, but the group of an order leaves it out (RW 0x8DB103), so a player's pack does nothing
	const unsigned unselectable = (unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
	REQUIRE(flag->testStatus(unselectable));
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_PACK, c.pi));
	CHECK(cb->state() == CastleBehavior::STATE_UNPACKED);
	// the handler itself, for a flag that is selectable
	flag->setStatus(unselectable, false);
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_PACK, c.pi));
	CHECK(cb->state() == CastleBehavior::STATE_ABANDONED);
	for (int i = 0; i < 12; ++i)
	{
		logic.runLogicFrame();
	}
	CHECK(cb->state() == CastleBehavior::STATE_IDLE);
	CHECK_FALSE(alive(logic, keepID));
	size_t standing = 0;
	for (ObjectID id : owned)
	{
		const Object *o = logic.findObjectByID(id);
		standing += o && !o->isDestroyed() && o->getControllingPlayer() == c.men ? 1 : 0;
	}
	CHECK(standing == 0u);
}

TEST_CASE("BACKLOG2 S-951: an economy plot's explicit unpack (MSG_CASTLE_UNPACK_EXPLICIT_OBJECT) pays the template's price once and raises it on the plot; malformed messages are refused unchanged (RW 0x77C338 / 0x797B06)")
{
	OPENBFME_REQUIRE_START(s);
	CampGame c(*s);
	GameLogic &logic = *c.logic;
	Object *flag = c.capturedFlag("EconomyPlotFlag", { 1500.0f, 1500.0f, 0.0f });
	CastleBehavior *cb = dynamic_cast<CastleBehavior *>(flag->findModule("CastleBehavior"));
	REQUIRE(cb);
	const ThingTemplate *farm = logic.things().findTemplate("RohanFarmMultiplayer");
	REQUIRE(farm);
	c.setMoney(5000);
	const int price = BuildAssistant::calcCostToBuild(*farm, c.men, nullptr, -1);
	REQUIRE(price == 200); // gamedata.ini: ROHAN_FLAG_ECONOMY_UNPACK_FARM_COST
	// malformed: no argument, a real instead of the template id, two arguments: refused, reported, the world unchanged
	const size_t errorsBefore = logic.report().errors.size();
	const std::uint32_t before = logic.computeStateHash();
	c.live->dispatch().dispatch(GameMessage(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi));
	GameMessage real(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi);
	real.appendRealArgument(1.0f);
	c.live->dispatch().dispatch(real);
	GameMessage two(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi);
	two.appendIntegerArgument((int)farm->getTemplateID());
	two.appendIntegerArgument(0);
	c.live->dispatch().dispatch(two);
	// an id no template has: nothing (RW 0x77C376)
	GameMessage unknown(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi);
	unknown.appendIntegerArgument(0xFFFF);
	c.live->dispatch().dispatch(unknown);
	const std::vector<std::string> errors = logic.report().errors;
	REQUIRE(errors.size() == errorsBefore + 4);
	for (size_t k = 0; k < 3; ++k)
	{
		CHECK(errors[errorsBefore + k].find("MSG_CASTLE_UNPACK_EXPLICIT_OBJECT from player") == 0);
		CHECK(errors[errorsBefore + k].find("malformed") != std::string::npos);
	}
	CHECK(errors.back().find("template id 65535 names no template: refused") != std::string::npos);
	CHECK(logic.computeStateHash() == before);
	CHECK(c.money() == 5000u);
	// the farm: its price paid once (RW 0x797B06; construct RW 0x858701 charges nothing: the flag has no CastleMemberBehavior), then it rises on the flag
	GameMessage m(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi);
	m.appendIntegerArgument((int)farm->getTemplateID());
	c.live->dispatch().dispatch(m);
	CHECK(c.money() == 5000u - (std::uint32_t)price);
	CHECK(cb->storedPrice() == (float)price);
	CHECK(cb->explicitTemplateName() == "RohanFarmMultiplayer");
	for (int i = 0; i < 5 && cb->state() == CastleBehavior::STATE_PACKED; ++i)
	{
		logic.runLogicFrame();
	}
	CHECK(cb->explicitTemplateName().empty());
	Object *built = nullptr;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		built = o->getTemplate()->getFinalOverride() == farm->getFinalOverride() && !o->isDestroyed() ? o : built;
	}
	REQUIRE(built);
	CHECK(built->getControllingPlayer() == c.men);
	CHECK(built->getProducerID() == flag->getID());
	CHECK(built->getPosition()->x == flag->getPosition()->x);
	CHECK(built->getPosition()->y == flag->getPosition()->y);
	CHECK(c.money() == 5000u - (std::uint32_t)price);
}

// ---- review r1: a construction determinism vector with several units, movement effects, the wall segment's 20 % call site -----------------------------------------
namespace
{

struct VectorRun
{
	std::vector<std::string> drawOrder;    // the unit that took each (radius, angle) pair, in draw order
	std::vector<std::uint32_t> goals;      // x, y bits of each unit's order (Boromir, Aragorn, Faramir)
	std::vector<std::uint32_t> positions;  // x, y bits of each unit after the run
	std::vector<std::uint32_t> hashes;     // the state hash after every frame
};

// three Men heroes stand on a fortress pad; the player builds a tower there through the frame's command list (the path a replay or a peer feeds)
VectorRun runPadVector(starttest::Shared &s, int frames)
{
	VectorRun out;
	std::string error;
	buildtest::Game g;
	REQUIRE_MESSAGE(buildtest::startGame(s, "FactionMen", "FactionMordor", 4242, g, &error), error);
	LiveGame &live = *g.live;
	GameLogic &logic = live.logic();
	Player *men = live.players().findPlayerWithName(live.report().startSlotPlayers[0]);
	REQUIRE(men);
	Object *pad = nullptr;
	for (Object *o = logic.getFirstObject(); o && !pad; o = o->getNextObject())
	{
		pad = (o->getControllingPlayer() == men && o->getTemplate()->getName() == "MenFortressExpansionPadSide") ? o : nullptr;
	}
	REQUIRE(pad);
	const Coord3D site = *pad->getPosition();
	const char *names[3] = { "GondorBoromir", "GondorAragorn", "GondorFaramir" };
	Object *units[3] = { spawn(logic, names[0], *men, { site.x + 6.0f, site.y, site.z }), spawn(logic, names[1], *men, { site.x - 6.0f, site.y + 3.0f, site.z }),
		spawn(logic, names[2], *men, { site.x, site.y - 7.0f, site.z }) };
	logic.runLogicFrame();
	for (Object *u : units)
	{
		REQUIRE_FALSE(u->getAIUpdateInterface()->isMoving());
	}
	const ThingTemplate *tower = logic.things().findTemplate("MenArrowTowerExpansion")->getFinalOverride();
	logic.random().enableCallLog(true);
	logic.random().clearCallLog();
	live.commands().append(selectMsg(men->getPlayerIndex(), pad->getID()));
	GameMessage m(MSG_FOUNDATION_CONSTRUCT, men->getPlayerIndex());
	m.appendIntegerArgument((int)tower->getTemplateID());
	m.appendLocationArgument(site);
	m.appendRealArgument(0.0f);
	live.commands().append(m);
	logic.runLogicFrame();
	out.hashes.push_back(logic.computeStateHash());
	const std::vector<GameLogicRandom::Call> draws = drawsOf(logic, "BuildAssistant.cpp");
	logic.random().enableCallLog(false);
	REQUIRE(draws.size() == 6);
	for (size_t k = 0; k < 6; k += 2)
	{
		const Coord3D want = buildAssistantGoal(*tower, site, draws[k].rresult, draws[k + 1].rresult);
		std::string who = "?";
		for (int u = 0; u < 3; ++u)
		{
			const Coord3D got = units[u]->getAIUpdateInterface()->lastEvenIfSleepingGoal();
			if (got.x == want.x && got.y == want.y)
			{
				who = names[u];
			}
		}
		out.drawOrder.push_back(who);
	}
	for (Object *u : units)
	{
		CHECK(u->getAIUpdateInterface()->evenIfSleepingOrders() == 1u);
		out.goals.push_back(bitsOf(u->getAIUpdateInterface()->lastEvenIfSleepingGoal().x));
		out.goals.push_back(bitsOf(u->getAIUpdateInterface()->lastEvenIfSleepingGoal().y));
	}
	for (int i = 1; i < frames; ++i)
	{
		logic.runLogicFrame();
		out.hashes.push_back(logic.computeStateHash());
	}
	for (Object *u : units)
	{
		out.positions.push_back(bitsOf(u->getPosition()->x));
		out.positions.push_back(bitsOf(u->getPosition()->y));
	}
	return out;
}
} // namespace

TEST_CASE("BACKLOG2 r1 determinism: three units on a build site: the draw assignment, the orders, the movement and the hashes are the same in two runs and are the pinned ones (RW 0x797465)")
{
	OPENBFME_REQUIRE_START(s);
	const VectorRun a = runPadVector(*s, 40);
	const VectorRun b = runPadVector(*s, 40);
	CHECK(a.drawOrder == b.drawOrder);
	CHECK(a.goals == b.goals);
	CHECK(a.positions == b.positions);
	CHECK(a.hashes == b.hashes);
	std::string measured = "order";
	for (const std::string &n : a.drawOrder) measured += " " + n;
	measured += " goals";
	for (std::uint32_t v : a.goals) measured += " 0x" + [](std::uint32_t x) { char buf[16]; std::snprintf(buf, sizeof buf, "%08X", x); return std::string(buf); }(v);
	measured += " positions";
	for (std::uint32_t v : a.positions) measured += " 0x" + [](std::uint32_t x) { char buf[16]; std::snprintf(buf, sizeof buf, "%08X", x); return std::string(buf); }(v);
	char last[16];
	std::snprintf(last, sizeof last, "%08X", a.hashes.back());
	measured += std::string(" lastHash 0x") + last;
	INFO(measured);
	// the pins (measured on the Deck, Linux / GCC; the gate hosts must agree): the partition's order gives Boromir the first pair of draws, Faramir the second,
	// Aragorn the third
	CHECK(a.drawOrder == std::vector<std::string>{ "GondorBoromir", "GondorFaramir", "GondorAragorn" });
	// Lane TARGET-1: the goals, positions and hash moved (were 0x4412CD2B .. / 0x4413A000 .. / 0x0EFDBFD5): the mood scans' one-off random offsets
	// (RW 0x6686F0) draw from the logic generator before the pad's draws, the new AI state (AI + 0x3BC / + 0x1A4) and AIData rows are hashed; the hash moved
	// again (0x9D9B68D1 -> 0xA0300E3C, goals and positions unchanged) when the attack-move order pushed its mood check back (RW 0x662DD9) instead of zeroing it
	// lane ATTACKPATH-1 (RotWK's attack path, the doPathfind failure branch, the towards-goal line's corridor term RW 0x6F6D57): Aragorn ends elsewhere, the others
	// do not; positions and the last hash re-measured on the lane's tree (the Deck and a CI host agree). Was 0x43FDF2A9 0x458D2F2B / 0x0EFDBFD5
	// pin: accuracy/game-start: retail game-start draws (RW 0x605E03 / 0x73173A / 0x631392), four tree stand-ins (RW 0x62F397), starting-unit settle (RW 0x629ECE),
	// and WallHubTemplate map objects (RW 0x70EF74) shift the random pad draws, settled positions, and final state hash (two runs still match bit-for-bit).
	// pin: accuracy/construction-dozer-action: both fortresses draw more at the start (the push out RW 0x8591F4 finds the citadel just built, the teleport
	// RW 0x8589C5 sends it idle), so the pad's six draws, the goals and the end positions change; the last hash also holds the plots' first-update flag and the modules that are awake from their
	// constructor (RW 0x85826C, RW 0x8592BE)
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the draws of the machines' starts (RW 0x753755, RW 0x7489B6) move the random pad draws, with them the goals,
	// the positions and the last hash (two runs still match bit for bit)
	CHECK(a.goals == std::vector<std::uint32_t>{ 0x44205D88u, 0x458B7DADu, 0x442A8630u, 0x458DFF4Du, 0x44200DC4u, 0x458E93D0u });
	// merge queue q23 (TARGET-1's mood-scan draws with ATTACKPATH-1's attack path and corridor term, measured once on the merged tree, the Mac and the laptop
	// agreeing): the goals are TARGET-1's, Aragorn ends elsewhere (was 0x4425E21A 0x458D2BBD) and the last hash is 0x165E2BAF (TARGET-1: 0xA0300E3C)
	// merge queue q26: community #74's spiral (RW 0x6FA2A4) moves Faramir and Aragorn as #74's own port measured (were 0x4422A000 0x458CA400 / 0x44224BB5
	// 0x458CE977), the goals unchanged
	// merge queue q27: LOS-1 (the terrain line of sight in the target search and the attack view) moves Aragorn as LOS-1's own port measured (was
	// 0x44246B33 0x458D5A9A), the goals unchanged; the last hash 0x4BFCBFF6 -> 0x5572D938 (measured at each merge point: LOS-1 alone)
	// lane PATH-REBUILD (RW 0x767B0E, the found paths bent from the units' facing with their corners rounded): Boromir ends at y 0x458ECE8B (was 0x458ED400),
	// the goals and the others unchanged
	CHECK(a.positions == std::vector<std::uint32_t>{ 0x442528BBu, 0x458AC517u, 0x442A2000u, 0x458DE400u, 0x441DA000u, 0x458D9400u }); // pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f), as the goals above
	// merge queue q24: the last hash 0x165E2BAF -> 0x0E2AE1AF, goals and positions unchanged: OFFMAP-1 (RotWK's idle state RW 0x745A64: no ZH frame <= 1 snap, no
	// pathfinder position update) moves it (bisected: the q24 tree with CAMPUI-1 alone keeps q23's hash); measured once on the merged tree
	// merge queue q26 (community #73 / #74 with BANNER-1, SIEGE-1 and the rest, measured once on the merged tree): 0x0E2AE1AF -> 0x4BFCBFF6
	// merge queue q28 (measured once on the merged tree and at each merge point): 0x5572D938 -> 0x30F97357
	// lane AIEXPAND-1 (on q27's tree): 0x5572D938 -> 0xAE2CC3E1, goals and positions unchanged: the skirmish AI's state hash holds the EXPANSION heuristic's frame
	// counter (RW 0x97D035); measured on a CI host
	// merge queue q29 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x30F97357 -> 0xCE63EAC9: community #113
	// (0xCC8A6937: the capture registry in the AI's hash, its FlagCaptureSquad's draws), FBSIM-1 (0x4629C1DE: phantom sites), AIEXPAND-1 (the EXPANSION
	// heuristic's frame counter in the AI's hash)
	// merge queue q30 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0xCE63EAC9 -> 0x3B3C3468: PORTERFOG-1 (an
	// object out of the world keeps its shroud record, RW 0x68C18F / 0x68E31F: the porters at their sites keep their hashed shroud state); #130 keeps it
	// lane MODCOMPAT-MOD1 (measured at GeometryUpgrade's commit; goals and positions unchanged): 0x3B3C3468 -> 0x493B97BD: GeometryUpgrade (each structure's own
	// GeometryInfo, RW 0x68B244: the build site's footprint and the object hash)
	// lane MODCOMPAT-MOD1 (measured at RebuildHoleExposeDie's commit; goals and positions unchanged): 0x493B97BD -> 0x7ECC7609: RebuildHoleExposeDie /
	// RebuildHoleBehavior (the mask bit Object + 0x459 and the dozer's rebuild byte AI + 0x4D0 in the hash)
	// lane MODCOMPAT-MOD1 (measured at GrabPassengerSpecialPower's commit; goals and positions unchanged): 0x7ECC7609 -> 0x1A7C7AB5: GrabPassengerSpecialPower
	// (the special power module's state, RW 0x8C942D, in the object hash)
	// lane MODCOMPAT-MOD1 (measured at AudioLoopUpgrade's commit; goals and positions unchanged): 0x1A7C7AB5 -> 0x4DAD6087: AudioLoopUpgrade (the walls' and
	// castles' update module and upgrade mux in the object hash)
	// lane MODCOMPAT-AI (measured on a CI host; goals and positions unchanged): 0x3B3C3468 -> 0xB19675C2: the retail skirmish AI's SET_UNIT_REFERENCE writes
	// the side's reference map (RW 0x7C2AF6 -> RW 0x608397), which is hashed, and completed upgrades enter the script engine's lists (RW 0x759A1C)
	// merge queue q33 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0xB19675C2 (the archive's) -> 0x767A9CCB at
	// MODCOMPAT-MOD1's merge point (its modules' state in the object hash, its lane's 0x4DAD6087 was measured on its older base) -> 0x445ADD14 at #133's (the
	// straight production exits move the scene's units); #164 and #166 keep it
	// lane SPELLFIX-1 (measured on the lane's tree, a CI host; goals and positions unchanged): 0x3B3C3468 -> 0x08C39084: an omitted ShroudClearingRange
	// clears the template's VisionRange in RotWK too (RW 0x73FB7A / 0x69990F), so objects on the map without the row now look and their hashed shroud state
	// differs (switching that one change off restores 0x3B3C3468)
	// merge queue q34 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x445ADD14 -> 0x1D2B9A1D at SPELLFIX-1's merge
	// point (an omitted ShroudClearingRange clears the VisionRange, RW 0x73FB7A / 0x69990F: the hashed shroud state), #160 keeps it, -> 0x24ADB575 at #161's
	// (the block search's block flags, RW 0x6F49BC, and the corridors)
	// lane PATH-REBUILD (measured on the lane's tree, Windows MSVC; goals unchanged, Boromir's position above): 0x24ADB575 -> 0xE4523180 (every path's node chain is
	// in the mover hash)
	// merge queue q38 (measured once on the merged tree and at LOCODIST-1's merge point; goals unchanged): 0xE4523180 -> 0x45726314 (the retail locomotor
	// distance to the goal, RW 0x664127, moves when the units arrive)
	// merge queue q43 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x45726314 -> 0xCA4B529D at #230's merge point
	// (the AI's position sampler and base structure groups, hashed in the AI state) -> 0x57D4FF8F at #231's (the DEFENSIVE tactic's state); the later items keep it
	// merge queue q46 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x57D4FF8F (#262 and #270 keep it) -> 0x8ECFDB13 at
	// #267's merge point -> 0x658900C4 at #269's -> 0x5B377D5A at #271's (each ports a targetless tactic: the hashed unported-tactic counter) -> 0x162264F8 with the
	// review fix (the team threat walk and the horde soldier's threat, RW 0x66362D / 0x693A1A)
	// pin: PORT-12 hashes MinDistFromEdgeOfMapForBuild in GameLogicSettings::crc (RotWK GlobalData +0xA68; clean BFME2 1.06 has the same row at
	// 0x00BE924C): 0x162264F8 -> 0x97DB949B, the draws, goals and positions unchanged. Measured once on this tree (upstream/main + PORT-12, Windows
	// MSVC, ROTWK_INSTALL and BFME2_INSTALL set) with the other open ports merged; perf1 and uber1 moved from frame 0 for the same reason
	// pin: merge queue q52 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x162264F8 -> 0x02B42AF9 at
	// #294 / #295's merge point (#294: SlaughterHordeContain now runs under the citadels) -> 0xB240D889 with #298 (PORT-12's
	// MinDistFromEdgeOfMapForBuild in GameLogicSettings::crc; the 0x97DB949B above was measured without #294); #297 is client only
	// pin: merge queue q55 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0xB240D889 -> 0x75092A38 at #313's merge
	// point (ThreatFinderUpdate replaces the unported shell on the map objects that carry it: their module state and update schedule change); #311, #312, #314, #315, #319 and #324 keep it
	// pin: lane VISIONDEF-1 (goals and positions unchanged; measured on the lane's tree): 0x75092A38 -> 0x5DD478DD: the state hash's own layout (the shroud records
	// no longer carry the vision ground reference; the object's own + 0x1C4 is hashed once set)
	// pin: merge queue q62 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x5DD478DD -> 0xDB28DAAF at #346's
	// merge point (ObjectCreationUpgrade's own postUpgradeCheck runs the removal on modules that never ran: their hashed wait frame changes); #348 and #349 keep it
	// pin: lane FIRINGTRACKER-1 (goals and positions unchanged; measured on the lane's tree): 0xDB28DAAF -> 0xB556326A: the state hash's own layout (the
	// FiringTracker's horde id and loop-sound stop frame, and the FiringTrackerHelper's update schedule)
	// pin: merge queue q64 (measured once on the merged tree and at each merge point: #334's builders turn to face the site before they build or repair, RW 0x88DD3E / 0x88DA7A, so every AI build starts a few frames later and the AI game moves; #341 keeps it, FIRINGTRACKER-1 alone keeps its own lane values); goals and positions unchanged: 0xB556326A -> 0x1F56DD09 (0xDB28DAAF -> 0xC61ADFC9 at #334's merge point)
	// pin: merge queue q66 (measured once on the merged tree and at each merge point; #338's idle stance countdown, RW 0x7553AB / 0x743864: a Battle / HoldGround / Porcupine unit idle after a fight or a move guards where it stands again, moves the AI game, #363 keeps it): 0x1F56DD09 -> 0xAEE3B4FA
	// pin: merge queue q67 (measured once on the merged tree and at each merge point; #322's WeaponFireSpecialAbilityUpdate makes and loads its weapon in the constructor, RW 0x895D98, and hashes it from frame 0; #333 and #351 keep it): 0xAEE3B4FA -> 0x9002C0C4
	// pin: merge queue q74 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0x9002C0C4 -> 0xE92F4F72 at #392's merge point
	// (GameLogicSettings::crc adds GameData's global WeaponBonus set, which retail 2.01's gamedata.ini sets; #391, #393, #394 and #395 keep it)
	// pin: merge queue q75 (measured once on the merged tree and at each merge point; goals and positions unchanged): 0xE92F4F72 -> 0xF93A5927 at #396's
	// merge point (GameLogicSettings::crc adds each side's AIData SideInfo gatherer counts, which retail 2.01's aidata.ini sets; #397, #398, #402, #401 and
	// #409 keep it)
	// pin: #569 (CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION, RW 0x7C8657: the skirmish libraries' start teams now exist and are hashed; measured on main after #583; each cause found by running this test at every merge since 716bff11; goals and
	// positions unchanged): 0xF93A5927 -> 0x26BDC379
	// pin: Player::setPlayerType (RW 0x6AA450; goals and positions unchanged, measured on main d707a70c + the lane): 0x26BDC379 -> 0xA93DFA0F: a computer
	// side without a skirmish AI gets a plain AIPlayer, whose ctor clears Player + 0x358 (RW 0x8F7FB5); the hashed flag is all that moves (with the flag hashed as true the old value holds)
	// pin: accuracy/game-start: re-measured on updated main with the shifted game-start stream, fixed tree stand-ins, GenericAIObjectType objects, and starting-unit settle (goals and positions unchanged: 0xA93DFA0F -> 0x1EC07283).
	// pin: AttributeModifierPoolUpdate's update (RW 0x80585F / BFME2 0x803CA8): every pool is an update module, so the scheduler's vectors and the pool hash its wake frame (goals and positions
	// unchanged, and with the pools taken out of both the old value holds): 0x1EC07283 -> 0xBF186E3B
	// pin: the ground height and normal in the original's order and precision (RW 0x46A575 / BFME2 0x46AD6A) and standing water only above the ground (RW 0x67DAE6
	// / BFME2 0x67D77D): 0xBF186E3B -> 0x6DF46E2D, goals and positions unchanged (with both taken out the old value holds; each alone moves it)
	// pin: PATHFIND-RECT-SEARCH-UNITS (RotWK only): the exact retail rebuilt path (RW 0x441C56 fast inverse sqrt) and footprint reservations change the mover's hashed node chain: 0x6DF46E2D -> 0x9B78135A (goals and 40-frame endpoint positions stay pinned).
	// pin: accuracy/collision-manager: Original mode hashes the collision manager's lists (RW 0xDE4360: its records, dirty list and sorted ends; goals and positions
	// unchanged, and with the manager's hash left out the old value holds): 0xBF186E3B -> 0x40947E5B (pre-merge); on merged main c118a8217: 0x9B78135A -> 0xD2428727.
	// pin: accuracy/construction-dozer-action: 0xD2428727 -> 0xC3FC17D1 (the reasons are above, at the goals)
	// pin: accuracy/attack-approach-move-ability (re-measured on merged main ef065815f): the moved goals above and the new hashed attack, approach and attack-move state fields: 0xC3FC17D1 -> 0x85F0A967
	CHECK(a.hashes.back() == 0x85F0A967u);
	// every unit left the spot it stood on
	CHECK(a.positions[0] != a.goals[0]);
}

TEST_CASE("BACKLOG2 r1 S-653: a wall segment that repairs itself sends the allied unit on it away on the one frame its health stands within a heal above 20 %, and on no other (RW 0x857FD6 .. 0x85805E)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	buildtest::Game g;
	REQUIRE_MESSAGE(buildtest::startGame(*s, "FactionMen", "FactionMordor", 4242, g, &error), error);
	LiveGame &live = *g.live;
	GameLogic &logic = live.logic();
	Player *men = live.players().findPlayerWithName(live.report().startSlotPlayers[0]);
	REQUIRE(men);
	const Coord3D site{ 1500.0f, 1500.0f, 0.0f };
	Object *wall = spawn(logic, "IsengardCastleWallSegment", *men, site); // a WALL_SEGMENT whose GettingBuiltBehavior has no WorkerName: it heals itself
	wall->friend_onBuildComplete();
	for (int i = 0; i < 8; ++i)
	{
		logic.runLogicFrame();
	}
	REQUIRE_FALSE(wall->isUnderConstruction());
	BodyModuleInterface *body = wall->getBodyModule();
	REQUIRE(body);
	const float max = body->getMaxHealth();
	const float threshold = NumericState::fstpDword(NumericState::pc24MulW((double)max, (double)0.2f));
	// down to a tenth of its health, then Boromir beside it
	DamageInfo info;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_deathType = DEATH_NORMAL;
	info.m_input.m_amount = SimMath::mulf32(max, 0.9f);
	body->attemptDamage(info);
	REQUIRE_FALSE(wall->isEffectivelyDead());
	Object *boromir = spawn(logic, "GondorBoromir", *men, { site.x, site.y + 3.0f, site.z });
	AIUpdateInterface *ai = boromir->getAIUpdateInterface();
	for (int i = 0; i < 25; ++i) // past the 4 seconds a damaged structure waits before it builds on (RW 0x68C933)
	{
		logic.runLogicFrame();
	}
	// the repair is started here (GettingBuiltBehavior slot 1, forced: no price), as the structure's own restart would; its update then heals MaxHealth /
	// buildFrames a frame
	GettingBuiltBehavior *gb = dynamic_cast<GettingBuiltBehavior *>(wall->findModule("GettingBuiltBehavior"));
	REQUIRE(gb);
	gb->startConstruction(true);
	REQUIRE(gb->isConstructing());
	const float amount = NumericState::fstpDword(NumericState::pc24DivW((double)max, NumericState::fildU32(gb->buildFrames()))); // RW 0x857FBD
	logic.random().enableCallLog(true);
	int crossings = 0, orderFrames = 0;
	float before = body->getHealth();
	for (int frame = 0; frame < 400 && body->getHealth() != max; ++frame)
	{
		logic.random().clearCallLog();
		const unsigned orders0 = ai->evenIfSleepingOrders();
		const bool still = !ai->isMoving();
		logic.runLogicFrame();
		const float now = body->getHealth();
		// RW 0x857FD6: the health before this frame's heal is at or above 20 % and within one heal of it (threshold <= h < threshold + amount)
		const bool crossed = !(before < threshold) && (double)before < NumericState::pc24AddW((double)threshold, (double)amount);
		const size_t draws = drawsOf(logic, "BuildAssistant.cpp").size();
		if (crossed)
		{
			++crossings;
			CHECK(draws == 2);
			CHECK(ai->evenIfSleepingOrders() == orders0 + (still ? 1u : 0u));
			CHECK(still);
			orderFrames += ai->evenIfSleepingOrders() != orders0 ? 1 : 0;
		}
		else
		{
			CHECK(draws == 0);
			CHECK(ai->evenIfSleepingOrders() == orders0);
		}
		before = now;
	}
	logic.random().enableCallLog(false);
	CHECK(body->getHealth() == max);
	CHECK(crossings == 1);
	CHECK(orderFrames == 1);
}

// ---- review r1: the camp flag's button, from its availability through the press to the world ------------------------------------------------------------------------
#include "GameClient/ControlBar.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/InGameHud.h"
#include "GameClient/MessageStream/MetaEvent.h"
#include "GameClient/TacticalView.h"

namespace
{
struct BarHud
{
	MouseSettings mouse;
	std::unique_ptr<INIEnvironment> metaEnv;
	MetaMap meta;
	RecordingShellServices services;
	PinholeView view{ { 0, -400, 500 }, { 0, 0, 0 }, 1024, 768, 0.7f };
	std::unique_ptr<InGameHud> hud;
	BarHud(starttest::Shared &s, LiveGame &live)
	{
		std::string error;
		REQUIRE_MESSAGE(MouseSettings::load(*s.mount->fs, mouse, &error), error);
		metaEnv = std::make_unique<INIEnvironment>();
		metaEnv->fileSystem = s.mount->fs.get();
		meta.registerBlocks(*metaEnv);
		REQUIRE_MESSAGE(meta.load(*metaEnv, "Data\\INI\\CommandMap.ini", &error), error);
		REQUIRE_MESSAGE(meta.load(*metaEnv, "CommandMap.ini", &error), error);
		InGameHud::Config cfg{ live, *s.world, *s.mount->fs, services, view, mouse, meta, nullptr };
		hud = std::make_unique<InGameHud>(cfg);
		REQUIRE_MESSAGE(hud->boot(&error), error);
	}
	// the state of the named button of the selected object's bar (Hidden when the bar does not show it)
	const ControlBarButton *button(ObjectID id, const char *name)
	{
		hud->input().ui().selectObject(id);
		ControlBar &bar = hud->controlBar();
		bar.update();
		for (const std::vector<ControlBarButton> *list : { &bar.palantirButtons(), &bar.sideButtons() })
		{
			for (const ControlBarButton &b : *list)
			{
				if (b.button && b.button->m_name == name)
				{
					return &b;
				}
			}
		}
		return nullptr;
	}
};
} // namespace

TEST_CASE("BACKLOG2 r1 S-951: the camp flag's Construct Camp button is cannot-afford when poor, active when the price is there, and its press pays and unpacks the camp; then the bar no longer offers it (RW 0x942CA9 / 0x940AB6 / 0x77C2C1)")
{
	OPENBFME_REQUIRE_START(s);
	CampGame c(*s);
	GameLogic &logic = *c.logic;
	Object *flag = c.capturedFlag("CampFlag", { 1500.0f, 1500.0f, 0.0f });
	CastleBehavior *cb = dynamic_cast<CastleBehavior *>(flag->findModule("CastleBehavior"));
	REQUIRE(cb);
	BarHud h(*s, *c.live);
	const auto ctx = h.hud->enterContext();
	// poor: shown, cannot afford (availability 6); a press does nothing
	c.setMoney(1999);
	const ControlBarButton *b = h.button(flag->getID(), "Command_UnpackCamp");
	REQUIRE(b);
	CHECK(b->state == ButtonState::CantAfford);
	CHECK_FALSE(h.hud->controlBar().pressButton(b->slot, b->inPalantir));
	// the price is there and the unpack delay is over: active (availability 2)
	c.setMoney(2500);
	b = h.button(flag->getID(), "Command_UnpackCamp");
	REQUIRE(b);
	CHECK(b->state == ButtonState::Active);
	// the press sends MSG_CASTLE_UNPACK; the next logic frame pays the 2000 and starts the timed unpack
	REQUIRE(h.hud->controlBar().pressButton(b->slot, b->inPalantir));
	h.hud->update(0.2);
	c.live->advance(0.2);
	CHECK(c.money() == 500u);
	CHECK(cb->state() != CastleBehavior::STATE_IDLE);
	CHECK(cb->storedPrice() == 2000.0f);
	// while it unpacks and once it stands, the bar does not offer the button (availability 3: canUnpack is false)
	b = h.button(flag->getID(), "Command_UnpackCamp");
	CHECK(b == nullptr); // a hidden button is not listed (ControlBar::update)
	int frames = 0;
	while (cb->state() != CastleBehavior::STATE_UNPACKED && frames < 100)
	{
		logic.runLogicFrame();
		++frames;
	}
	REQUIRE(cb->state() == CastleBehavior::STATE_UNPACKED);
	int keeps = 0;
	for (ObjectID id : cb->ownedObjects())
	{
		const Object *o = logic.findObjectByID(id);
		keeps += o && o->getTemplate()->getName() == "GondorCampKeep" && o->getControllingPlayer() == c.men ? 1 : 0;
	}
	CHECK(keeps == 1);
	b = h.button(flag->getID(), "Command_UnpackCamp");
	CHECK(b == nullptr); // a hidden button is not listed (ControlBar::update)
}

TEST_CASE("BACKLOG2 S-951 / MOD-COMPAT row 9: an explicit unpack's stored price and template are in the snapshot: loaded back after the farm rose, the plot "
		  "holds them again and the game hashes as at the save (CastleBehavior xfer version 3)")
{
	OPENBFME_REQUIRE_START(s);
	CampGame c(*s);
	GameLogic &logic = *c.logic;
	Object *flag = c.capturedFlag("EconomyPlotFlag", { 1500.0f, 1500.0f, 0.0f });
	const ObjectID flagId = flag->getID();
	const ThingTemplate *farm = logic.things().findTemplate("RohanFarmMultiplayer");
	REQUIRE(farm);
	c.setMoney(5000);
	const int price = BuildAssistant::calcCostToBuild(*farm, c.men, nullptr, -1);
	GameMessage m(MSG_CASTLE_UNPACK_EXPLICIT_OBJECT, c.pi);
	m.appendIntegerArgument((int)farm->getTemplateID());
	c.live->dispatch().dispatch(m);
	CastleBehavior *cb = dynamic_cast<CastleBehavior *>(flag->findModule("CastleBehavior"));
	REQUIRE(cb);
	REQUIRE(cb->storedPrice() == (float)price);
	REQUIRE(cb->explicitTemplateName() == "RohanFarmMultiplayer");
	std::string error;
	std::vector<std::uint8_t> snapshot;
	REQUIRE_MESSAGE(logic.saveSnapshot(snapshot, &error), error);
	const std::uint32_t saved = logic.computeStateHash();
	for (int i = 0; i < 5 && cb->state() == CastleBehavior::STATE_PACKED; ++i)
	{
		logic.runLogicFrame();
	}
	REQUIRE(cb->explicitTemplateName().empty()); // the farm rose: the plot's template emptied (RW 0x79BEAC .. 0x79BED9)
	REQUIRE_MESSAGE(c.live->loadSnapshot(snapshot, &error), error);
	Object *loaded = logic.findObjectByID(flagId);
	REQUIRE(loaded);
	cb = dynamic_cast<CastleBehavior *>(loaded->findModule("CastleBehavior"));
	REQUIRE(cb);
	CHECK(cb->storedPrice() == (float)price);
	CHECK(cb->explicitTemplateName() == "RohanFarmMultiplayer");
	CHECK(logic.computeStateHash() == saved);
	// SAVES.md rule 7: the loaded game saves the same bytes again
	std::vector<std::uint8_t> again;
	REQUIRE_MESSAGE(logic.saveSnapshot(again, &error), error);
	CHECK(again == snapshot);
	// a template the game does not know is refused by its name (the name's last letter changed, same length). The castle's field is found by what xfer
	// writes in front of it: the stored price (real) and the string's length byte; the name alone is in the stream more than once
	const std::string name = "RohanFarmMultiplayer";
	const float storedPrice = (float)price;
	std::vector<std::uint8_t> needle(sizeof storedPrice);
	std::memcpy(needle.data(), &storedPrice, sizeof storedPrice);
	needle.push_back((std::uint8_t)name.size());
	needle.insert(needle.end(), name.begin(), name.end());
	std::vector<std::uint8_t> unknown = snapshot;
	auto at = std::search(unknown.begin(), unknown.end(), needle.begin(), needle.end());
	REQUIRE(at != unknown.end());
	REQUIRE(std::search(at + 1, unknown.end(), needle.begin(), needle.end()) == unknown.end()); // one paid plot
	*(at + (std::ptrdiff_t)needle.size() - 1) = (std::uint8_t)'Q';
	error.clear();
	CHECK_FALSE(c.live->loadSnapshot(unknown, &error));
	CHECK_MESSAGE(error.find("unpacks the unknown template 'RohanFarmMultiplayeQ'") != std::string::npos, error);
}
