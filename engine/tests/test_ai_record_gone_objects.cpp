// OpenBFME unit tests. GPL-3.0.
// The skirmish AI's player info record (AIStatCollector) and an object that leaves the game: no entry of it may stay in the record's position sampler,
// because the sampler asks the game for the position of every member it holds. A leftover entry stopped the game when the next building fell, and when the
// game ended (GameLogic::reset). Synthetic: no game files.
//
// Two ways lead to an object that is registered twice:
//   * a dozer's planned building (Construction::constructByDozer: out of the world until the dozer arrives) whose owner changes, as when a player leaves and
//     an ally inherits (SelfDestruct::transferAssetsFromThat). RW 0x6A9D9C / 0x6A99CB skip it (Object + 0x4D0, set by RW 0x88D0D8); it is registered once,
//     when it is placed.
//   * a captured building: the capture's own pair of events runs around the team change's pair (RW 0x854712 / 0x85474D around RW 0x697C09), and the add is a
//     plain push_back (RW 0x8E4591), so the building is listed twice. That is the original's and stays.

#include "doctest.h"
#include "ProdTestUtil.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/Team.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIStatCollector.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using namespace prodtest;

namespace
{
using Ids = std::vector<ObjectID>;

struct RecordWorld : ProdWorld
{
	SkirmishAIStore store{ w.keys };
	INIEnvironment env;

	RecordWorld()
	{
		// NO_COLLIDE: the placement clears no site, so the world needs no terrain
		load("Object House\n  BuildCost = 100\n  BuildTime = 10.0\n  KindOf = STRUCTURE IMMOBILE SELECTABLE NO_COLLIDE\n"
		     "  Behavior = GettingBuiltBehavior ModuleTag_Built\n  End\nEnd\n"
		     "Object Porter\n  KindOf = SELECTABLE INFANTRY DOZER\n  Behavior = AIUpdateInterface ModuleTag_AI\n  End\nEnd\n");
		store.registerBlocks(env.blocks);
		INI ini(env);
		const std::string text = "SkirmishAIData TheSkirmishAIData\n DefenseTreeNodeRadius = 200\nEnd\n";
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		logic->skirmishAI().setStore(&store);
		REQUIRE(logic->skirmishAI().newGame(true) == 1); // Bob is the computer player; Alice has a record too (every playable player)
		REQUIRE(logic->skirmishAI().record(alice()->getPlayerIndex()));
		REQUIRE(logic->skirmishAI().record(bob()->getPlayerIndex()));
	}
	Player *bob() { return players.findPlayerWithName("Bob"); }
	AIStatCollector &record(Player *p) { return *logic->skirmishAI().record(p->getPlayerIndex()); }
	Object *house(Player *p, float x)
	{
		Object *o = make("House", p->getDefaultTeam());
		REQUIRE(o);
		const Coord3D at{ x, 100.0f, 0.0f };
		o->setPosition(&at);
		return o;
	}
	// the records' part of the manager's update (RW 0x6A96A0 -> RW 0x8E3CF3): the waiting positions enter the samplers, the lists drop what is gone
	void updateRecords()
	{
		record(alice()).update(*logic);
		record(bob()).update(*logic);
	}
	// the event order of the capture (SpecialAbilityUpdate, RW 0x854712 .. 0x85474D)
	void capture(Object &building, Player *by)
	{
		logic->skirmishAI().objectRemoved(building);
		building.setCapturedTeam(by->getDefaultTeam());
		logic->skirmishAI().objectAdded(building);
	}
	// destroyed as in a running game: GameLogic::processDestroyList at the end of the frame
	void destroy(const std::vector<Object *> &gone)
	{
		for (Object *o : gone)
		{
			logic->destroyObject(o);
		}
		frames(1);
	}
	// the sampler holds exactly these ids, in registration order, and its groups hold the same ones
	void checkSampler(Player *p, const Ids &expected)
	{
		const AIPositionSampler &s = record(p).positions();
		CHECK(s.members() == expected);
		Ids grouped;
		for (const AIPositionSampler::Group &g : s.groups())
		{
			grouped.insert(grouped.end(), g.members.begin(), g.members.end());
		}
		Ids sorted = expected;
		std::sort(sorted.begin(), sorted.end());
		std::sort(grouped.begin(), grouped.end());
		CHECK(grouped == sorted);
	}
};
} // namespace

TEST_CASE("ai record: a planned building that changes its owner before it is placed is registered once, when it is placed (RW 0x6A9D9C / 0x6A99CB skip it)")
{
	RecordWorld f;
	Object *porter = f.make("Porter", f.teamOf("Bob"));
	REQUIRE(porter);
	Object *neighbour = f.house(f.alice(), 100.0f);
	const ObjectID neighbourId = neighbour->getID();
	const Coord3D at{ 200.0f, 100.0f, 0.0f };
	Object *plan = Construction::constructByDozer(*porter, *f.w.get("House"), at, 0.0f, *f.bob(), false);
	REQUIRE(plan);
	const ObjectID planId = plan->getID();
	REQUIRE_FALSE(plan->isInWorld());
	f.updateRecords();
	CHECK(f.record(f.bob()).structures().empty());
	f.checkSampler(f.bob(), {});

	// Bob leaves the game: an ally inherits what he has
	porter->setTeam(f.alice()->getDefaultTeam());
	plan->setTeam(f.alice()->getDefaultTeam());
	f.updateRecords();
	CHECK(f.record(f.alice()).structures() == Ids{ neighbourId });
	f.checkSampler(f.alice(), { neighbourId });

	// the dozer arrives (a rebuild: no legality test, which would need a map)
	REQUIRE(Construction::placePhantomStructure(*porter, *plan, true));
	REQUIRE(plan->isInWorld());
	f.updateRecords();
	CHECK(f.record(f.alice()).structures() == Ids{ neighbourId, planId });
	CHECK(f.record(f.alice()).countOf("House") == 2);
	f.checkSampler(f.alice(), { neighbourId, planId });

	f.destroy({ plan });
	f.updateRecords();
	CHECK(f.record(f.alice()).structures() == Ids{ neighbourId });
	CHECK(f.record(f.alice()).countOf("House") == 1);
	f.checkSampler(f.alice(), { neighbourId });
}

TEST_CASE("ai record: a planned building given up before it is placed leaves nothing behind, whoever owns it then")
{
	RecordWorld f;
	Object *porter = f.make("Porter", f.teamOf("Bob"));
	REQUIRE(porter);
	const Coord3D at{ 200.0f, 100.0f, 0.0f };
	Object *kept = Construction::constructByDozer(*porter, *f.w.get("House"), at, 0.0f, *f.bob(), false);
	Object *inherited = Construction::constructByDozer(*porter, *f.w.get("House"), at, 0.0f, *f.bob(), false);
	REQUIRE(kept);
	REQUIRE(inherited);
	inherited->setTeam(f.alice()->getDefaultTeam());
	f.updateRecords();
	f.destroy({ kept, inherited });
	for (Player *p : { f.alice(), f.bob() })
	{
		CHECK(f.record(p).structures().empty());
		CHECK(f.record(p).countOf("House") == 0);
		f.checkSampler(p, {});
	}
}

TEST_CASE("ai record: a captured building is listed twice (RW 0x85474D, a plain push_back) and leaves the position sampler whole when it is destroyed")
{
	RecordWorld f;
	Object *neighbour = f.house(f.alice(), 100.0f);
	Object *prize = f.house(f.bob(), 200.0f);
	const ObjectID neighbourId = neighbour->getID(), prizeId = prize->getID();
	f.updateRecords();
	f.capture(*prize, f.alice());
	f.updateRecords();
	CHECK(f.record(f.bob()).structures().empty());
	f.checkSampler(f.bob(), {});
	CHECK(f.record(f.alice()).structures() == Ids{ neighbourId, prizeId, prizeId });
	f.checkSampler(f.alice(), { neighbourId, prizeId, prizeId });

	SUBCASE("destroyed in a running game")
	{
		f.destroy({ prize });
		f.checkSampler(f.alice(), { neighbourId });
		CHECK(f.record(f.alice()).structures() == Ids{ neighbourId, prizeId }); // RW 0x65BC83 erases one entry; the update drops the other (RW 0x65BD07)
		f.updateRecords();
		CHECK(f.record(f.alice()).structures() == Ids{ neighbourId });
		f.checkSampler(f.alice(), { neighbourId });
	}
	SUBCASE("a new registration of it still waits for its position")
	{
		f.logic->skirmishAI().objectRemoved(*prize); // the pair of a CommandSetUpgrade (RW 0x8B7C8E / 0x8B7C9A)
		f.logic->skirmishAI().objectAdded(*prize);
		f.checkSampler(f.alice(), { neighbourId, prizeId });
		f.destroy({ prize });
		f.checkSampler(f.alice(), { neighbourId });
		f.updateRecords();
		f.checkSampler(f.alice(), { neighbourId });
		f.destroy({ neighbour }); // the next building that falls
		f.checkSampler(f.alice(), {});
	}
	SUBCASE("handed on to another player, whose loss it is; its former owner loses a building in the same frame")
	{
		prize->setTeam(f.bob()->getDefaultTeam());
		f.updateRecords();
		f.checkSampler(f.alice(), { neighbourId, prizeId });
		f.checkSampler(f.bob(), { prizeId });
		f.destroy({ prize, neighbour });
		f.checkSampler(f.alice(), {});
		f.checkSampler(f.bob(), {});
	}
	SUBCASE("still standing when the game ends")
	{
		f.logic->reset();
		CHECK(f.logic->getFirstObject() == nullptr);
	}
}
