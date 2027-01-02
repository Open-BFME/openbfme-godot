// OpenBFME unit tests. GPL-3.0.
// Scripts that stop a team first: TEAM_STOP / TEAM_STOP_AND_DISBAND (RW 0x7C135F / BFME2 0x7C08CC), TEAM_EXECUTE_SEQUENTIAL_SCRIPT[_LOOPING] (RW 0x7C15D7 /
// BFME2 0x7C0B44) and a script whose actions run in sequence on a team (RW 0x609C3A / BFME2 0x60A073). Each makes the team's AI group (RW 0x7A3D3D / BFME2
// 0x7A0F62: no horde member, nothing under construction) and idles it (RW 0x771F49 / BFME2 0x76FC23: also the passengers of a building without an AI and a
// spawner's slaves). Synthetic data, no retail files.

#include "doctest.h"
#include "CombatTestUtil.h"
#include "PeImage.h"
#include "RetailTestMount.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/Team.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <string>

using namespace scripttest;

namespace
{
const char kHouse[] =
	"Object IdleHouse\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = CYLINDER\n  GeometryMajorRadius = 25\n  GeometryMinorRadius = 25\n  GeometryHeight = 30\n"
	"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 500\n  End\n"
	"  Behavior = GarrisonContain ModuleTag_Contain\n    ContainMax = 2\n  End\n"
	"End\n";

enum class Way { Stop, StopAndDisband, ExecuteSequential, SequentialScript };

struct TeamWorld : combattest::CombatWorld
{
	Team *squad = nullptr;
	ScriptList list;

	TeamWorld()
		: combattest::CombatWorld(kHouse)
	{
		combat().setAutoAcquireEnabled(false);
		logic->partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f);
		TeamFactory &teams = logic->players().teams();
		squad = teams.createTeam(teams.initTeam("squad", teamA()->getControllingPlayer(), true), true);
		REQUIRE(squad != nullptr);
	}

	static std::string name(Team *t) { return t->getControllingPlayer()->getPlayerName() + "/" + t->getName(); }

	// a unit of `t` on its way to (800, 800)
	Object *marching(Team *t, float x, float y)
	{
		Object *o = unit("Swordsman", 'A', x, y);
		o->setTeam(t);
		o->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_SCRIPT);
		REQUIRE_FALSE(idle(*o));
		return o;
	}

	static bool idle(const Object &o) { return o.getAIUpdateInterface()->currentStateId() == (unsigned)AI_IDLE; }

	void stopSquad(Way way)
	{
		auto sub = script("Sub", {}, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) });
		sub->isSubroutine = true;
		list.items.push_back(item(std::move(sub)));
		if (way == Way::SequentialScript)
		{
			auto seq = script("Seq", { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) });
			seq->actionsFireSequentially = true;
			seq->sequentialTargetType = 0;
			seq->sequentialTargetName = name(squad);
			list.items.push_back(item(std::move(seq)));
		}
		ScriptEngine::SideScripts side;
		side.sideName = "";
		side.lists.push_back(&list);
		ScriptEngine &e = logic->scriptEngine();
		e.newGame({ side }, nullptr, nullptr, false);
		switch (way)
		{
		case Way::Stop: ScriptActions::execute(e, act("TEAM_STOP", { sp(3, name(squad)) })); break;
		case Way::StopAndDisband: ScriptActions::execute(e, act("TEAM_STOP_AND_DISBAND", { sp(3, name(squad)) })); break;
		case Way::ExecuteSequential:
			ScriptActions::execute(e, act("TEAM_EXECUTE_SEQUENTIAL_SCRIPT", { sp(3, name(squad)), sp(2, "Sub") }));
			REQUIRE(e.sequentialScripts().size() == 1);
			break;
		case Way::SequentialScript:
			logic->runLogicFrame();
			break;
		}
		REQUIRE(e.stats().unportedActions.empty());
	}
};
} // namespace

TEST_CASE("script team idle: the three script functions make the team's AI group and idle it (RW 0x7A3D3D, RW 0x771F49)")
{
	const retailtest::PeImage *pe = retailtest::PeImage::fromEnvironment();
	if (!pe)
	{
		retailtest::printSkip("script team idle binary facts (RW_GAME_DAT unset)");
		return;
	}
	const auto call = [pe](unsigned va) { return va + 5u + pe->u32At(va + 1u); };
	const unsigned groups[] = { 0x7C13A3, 0x7C1643, 0x609CD3 };
	const unsigned idles[] = { 0x7C13AC, 0x7C164C, 0x609CDD };
	for (int i = 0; i < 3; ++i)
	{
		CAPTURE(i);
		CHECK(call(groups[i]) == 0x7A3D3Du);
		CHECK(call(idles[i]) == 0x771F49u);
	}
	CHECK(call(0x7A3D57) == 0x6939DFu);           // a horde's member is left out
	CHECK(pe->hex(0x7A3D60, 2) == "6a02");        // UNDER_CONSTRUCTION too
	CHECK(call(0x7A3D94) == 0x770917u);           // AIGroup::add
}

TEST_CASE("script team idle: a team's stop leaves horde members and what is under construction alone, and stops a building's passengers")
{
	for (Way way : { Way::Stop, Way::StopAndDisband, Way::ExecuteSequential, Way::SequentialScript })
	{
		CAPTURE((int)way);
		TeamWorld w;
		Object *member = w.marching(w.squad, 100.0f, 100.0f);
		Object *other = w.marching(w.teamA(), 160.0f, 100.0f); // the control: not in the team
		Object *unfinished = w.marching(w.squad, 220.0f, 100.0f);
		unfinished->setStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNDER_CONSTRUCTION"), true);

		Object *house = w.unit("IdleHouse", 'A', 400.0f, 400.0f); // of the team, its passenger is not
		REQUIRE(house->getAIUpdateInterface() == nullptr);
		Object *passenger = w.unit("Swordsman", 'A', 400.0f, 400.0f);
		house->getContain()->addToContain(passenger);
		house->setTeam(w.squad); // after the passenger: a garrison takes its first one's team
		Object *target = w.unit("Swordsman", 'B', 700.0f, 400.0f);
		REQUIRE(passenger->getTeam() == w.teamA());
		passenger->getAIUpdateInterface()->aiAttackObject(target, CMD_FROM_SCRIPT);
		REQUIRE_FALSE(TeamWorld::idle(*passenger));

		Object *barn = w.unit("IdleHouse", 'A', 400.0f, 600.0f); // not of the team, the one inside is, as a horde's member
		Object *inHorde = w.unit("Swordsman", 'A', 400.0f, 600.0f);
		barn->getContain()->addToContain(inHorde);
		inHorde->setTeam(w.squad);
		inHorde->getAIUpdateInterface()->aiAttackObject(target, CMD_FROM_SCRIPT);
		inHorde->setStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("HORDE_MEMBER"), true);
		REQUIRE_FALSE(TeamWorld::idle(*inHorde));

		REQUIRE(house->getTeam() == w.squad);
		w.stopSquad(way);
		CHECK(TeamWorld::idle(*member));
		CHECK(TeamWorld::idle(*passenger));
		CHECK_FALSE(TeamWorld::idle(*other));
		CHECK_FALSE(TeamWorld::idle(*unfinished));
		CHECK_FALSE(TeamWorld::idle(*inHorde));
		CHECK((member->getTeam() == w.teamA()) == (way == Way::StopAndDisband));
	}
}
