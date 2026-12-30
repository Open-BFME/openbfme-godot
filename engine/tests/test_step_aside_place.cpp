// OpenBFME unit tests: a unit that steps aside keeps its new place. GPL-3.0.
//
// A unit asked out of the way (state 26) reserves the end of its way, as every ordered move does: RotWK's state (vtable RW 0xC28AF0) is an internal move whose onEnter
// (RW 0x74E328) turns the destination adjustment on and takes the path's end as its goal. Without the reservation the next unit asked chose the same spot: the
// trebuchets a workshop finished stood inside one another. The first test is synthetic; the second builds four trebuchets and SKIPs loudly without the installs.

#include "doctest.h"

#include "MoveTestUtil.h"
#include "Siege1TestUtil.h"

#include "Common/SimulationProfile.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/GameMessage.h"

#include <set>
#include <string>
#include <vector>

TEST_CASE("step aside: a unit asked out of the way reserves where it goes, and the next one asked goes elsewhere (RW 0x74E328)")
{
	for (const SimulationProfile profile : { SimulationProfile::Faithful, SimulationProfile::Uber })
	{
		CAPTURE((int)profile);
		movetest::MoveWorld mw;
		mw.logic->setSimulationProfile(profile);
		mw.buildMap();
		Object *requester = mw.spawn("Walker", 405, 505);
		Object *first = mw.spawn("Walker", 425, 505), *second = mw.spawn("Walker", 425, 505);
		mw.frames(2);
		Pathfinder &pf = mw.ai->pathfinder();
		Coord3D ends[2];
		int i = 0;
		for (Object *unit : { first, second })
		{
			AIUpdateInterface *ai = mw.aiOf(unit);
			ai->aiMoveAwayFromUnit(requester, *requester->getPosition(), CMD_FROM_AI);
			REQUIRE(ai->mover().path());
			ends[i] = *ai->mover().path()->getLastNode()->getPosition();
			Coord3D goal;
			REQUIRE(pf.goalPosition(ai->adapter(), &goal));
			CHECK(goal.x == ends[i].x);
			CHECK(goal.y == ends[i].y);
			++i;
		}
		CHECK((ends[0].x != ends[1].x || ends[0].y != ends[1].y));
		mw.frames(60);
		CHECK(mw.aiOf(first)->isIdle());
		CHECK(mw.aiOf(second)->isIdle());
		CHECK(first->getPosition()->x == ends[0].x);
		CHECK(first->getPosition()->y == ends[0].y);
		CHECK(second->getPosition()->x == ends[1].x);
		CHECK(second->getPosition()->y == ends[1].y);
	}
}

TEST_CASE("step aside retail: four trebuchets built one after the other in a workshop stand apart, each on a place of its own")
{
	OPENBFME_REQUIRE_START(s);
	siege1test::FortressGame g(*s, "maps/map mp fall back 4p/map mp fall back 4p.map", false);
	g.frames(20);
	Player *p = g.ofFaction("FactionMen");
	REQUIRE(p);
	std::string error;
	Object *workshop = g.game->createObject("GondorWorkshop", p->getPlayerIndex(), Coord3D{ 610.0f, 1226.0f, 0.0f }, 3.1415927f, &error);
	REQUIRE_MESSAGE(workshop, error);
	g.frames(5);
	p->getMoney()->deposit(100000);
	const auto trebuchets = [&]() {
		std::vector<Object *> found;
		for (Object *o = g.game->logic().getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getControllingPlayer() == p && o->getTemplate()->getName() == "GondorTrebuchet")
			{
				found.push_back(o);
			}
		}
		return found;
	};
	REQUIRE(trebuchets().empty());
	for (int i = 0; i < 4; ++i)
	{
		GameMessage select(MSG_CREATE_SELECTED_GROUP, p->getPlayerIndex());
		select.appendBooleanArgument(true);
		select.appendObjectIDArgument(workshop->getID());
		g.game->dispatch().dispatch(select);
		GameMessage queue(MSG_QUEUE_UNIT_CREATE, p->getPlayerIndex());
		queue.appendBooleanArgument(false);
		queue.appendIntegerArgument((int)g.game->logic().things().findTemplate("GondorTrebuchet")->getFinalOverride()->getTemplateID());
		queue.appendIntegerArgument(-1);
		queue.appendBooleanArgument(false);
		queue.appendBooleanArgument(false);
		g.game->dispatch().dispatch(queue);
	}
	g.frames(700); // one every 150 frames
	const std::vector<Object *> all = trebuchets();
	REQUIRE(all.size() == 4);
	for (size_t i = 0; i < all.size(); ++i)
	{
		CHECK_FALSE(all[i]->getAIUpdateInterface()->isMoving());
		for (size_t j = i + 1; j < all.size(); ++j)
		{
			INFO(i << " and " << j);
			CHECK(movetest::dist2d(*all[i]->getPosition(), *all[j]->getPosition()) >= 20.0f); // tolerance: they stood on one point (0); two cells keeps them apart
		}
	}
}
