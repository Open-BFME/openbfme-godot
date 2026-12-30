// OpenBFME unit tests: the map script engine, lane SCRIPT-2 (the conditions and actions ported by retail use, the object trigger tracking, the panel
// flags and the map's indestructible / enabled properties). GPL-3.0.
//
// Expected values follow the RotWK functions cited at each check (ScriptActionsUnits.cpp, ScriptConditions.cpp, Object::updateTriggerAreaFlags), never the
// engine's own output.

#include "doctest.h"
#include "LogicTestUtil.h"
#include "ScriptTestUtil.h"
#include "MoveTestUtil.h"
#include "RetailTestMount.h"

#include "Common/MiniJson.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/GameState.h"
#include "Common/Team.h"
#include "Common/Xfer.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

using namespace scripttest;

namespace
{

const char *const kUnitIni = "Object Unit\n"
							 "  KindOf = SELECTABLE INFANTRY\n"
							 "  Draw = W3DDefaultDraw ModuleTag_Draw\n  End\n"
							 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n    MaxHealthDamaged = 50\n    MaxHealthReallyDamaged = 10\n  End\n"
							 "End\n"
							 "Object Tower\n"
							 "  KindOf = SELECTABLE STRUCTURE\n"
							 "  Draw = W3DDefaultDraw ModuleTag_Draw\n  End\n"
							 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 500\n    MaxHealthDamaged = 250\n    MaxHealthReallyDamaged = 50\n  End\n"
							 "End\n";

TriggerArea box(const std::string &name, float lo, float hi)
{
	TriggerArea t;
	t.name = name;
	t.points = { { lo, lo }, { hi, lo }, { hi, hi }, { lo, hi } };
	return t;
}

void moveTo(Object &o, float x, float y)
{
	const Coord3D p{ x, y, 0.0f };
	o.setPosition(&p);
}

bool evalCond(ScriptGame &g, const ScriptCondition &c)
{
	return ScriptConditions::evaluate(g.engine(), c);
}

void run(ScriptGame &g, const ScriptActionRec &a)
{
	ScriptActions::execute(g.engine(), a);
}

float damage(Object &o, float amount)
{
	const float before = o.getBodyModule()->getHealth();
	DamageInfo info;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_deathType = DEATH_NORMAL;
	info.m_input.m_sourceID = o.getID();
	info.m_input.m_amount = amount;
	o.getBodyModule()->attemptDamage(info);
	return before - o.getBodyModule()->getHealth();
}

struct Fixture
{
	ScriptGame g;
	Object *u = nullptr;
	Fixture()
	{
		LogicModules::registerAll(g.lw.w.modules); // ActiveBody
		const std::string err = g.lw.w.load(kUnitIni, INI_LOAD_OVERWRITE, "units.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		g.triggers.push_back(box("Box", 0.0f, 100.0f));
		g.triggers.push_back(box("Far", 1000.0f, 1100.0f));
		g.start();
		u = g.lw.make("Unit", g.lw.teamOf("Alice"));
		REQUIRE(u != nullptr);
		REQUIRE(u->getBodyModule() != nullptr);
		u->setName("U");
		moveTo(*u, 300.0f, 300.0f);
	}
};

} // namespace

TEST_CASE("script2 trigger tracking (RW 0x69264D): enter at the move's frame, the condition holds this frame and the next, the exit test uses the previous cell")
{
	Fixture f;
	Object &u = *f.u;
	const ScriptCondition entered = cond("NAMED_ENTERED_AREA", { sp(14, "U"), sp(9, "Box") });
	const ScriptCondition exited = cond("NAMED_EXITED_AREA", { sp(14, "U"), sp(9, "Box") });
	const ScriptCondition inside = cond("NAMED_INSIDE_AREA", { sp(14, "U"), sp(9, "Box") });
	const ScriptCondition outside = cond("NAMED_OUTSIDE_AREA", { sp(14, "U"), sp(9, "Box") });
	CHECK(u.triggerCount() == 0);
	CHECK_FALSE(evalCond(f.g, entered));
	CHECK(evalCond(f.g, outside));
	f.g.frame();
	const UnsignedInt enterFrame = f.g.lw.logic->getFrame();
	moveTo(u, 50.0f, 50.0f);
	REQUIRE(u.triggerCount() == 1);
	CHECK(u.triggerEntry(0).trigger == 0);
	CHECK(u.triggerEntry(0).entered);
	CHECK(u.triggerEntry(0).inside);
	CHECK_FALSE(u.triggerEntry(0).exited);
	CHECK(u.enteredOrExitedFrame() == enterFrame);
	CHECK(evalCond(f.g, entered));
	CHECK(evalCond(f.g, inside));
	CHECK_FALSE(evalCond(f.g, outside));
	f.g.frame(); // frame - 1 still counts (RW 0x68DD46)
	CHECK(evalCond(f.g, entered));
	f.g.frame();
	CHECK_FALSE(evalCond(f.g, entered));
	// the same integer cell: nothing happens
	moveTo(u, 50.5f, 50.5f);
	CHECK(u.enteredOrExitedFrame() == enterFrame);
	// out of the box: the exit loop tests the PREVIOUS cell (50, 50), still inside: no exit yet; the first move from a new frame compacts (entered cleared)
	moveTo(u, 150.0f, 150.0f);
	REQUIRE(u.triggerCount() == 1);
	CHECK_FALSE(u.triggerEntry(0).entered);
	CHECK(u.triggerEntry(0).inside);
	CHECK_FALSE(evalCond(f.g, exited));
	CHECK(evalCond(f.g, outside)); // NAMED_OUTSIDE_AREA reads the position (RW 0x7E72B2 = !RW 0x7E6ADC)
	// the next cell outside: (150, 150) is outside, the exit is reported now
	moveTo(u, 160.0f, 160.0f);
	REQUIRE(u.triggerCount() == 1);
	CHECK(u.triggerEntry(0).exited);
	CHECK_FALSE(u.triggerEntry(0).inside);
	CHECK(u.enteredOrExitedFrame() == f.g.lw.logic->getFrame());
	CHECK(evalCond(f.g, exited));
	// a later move compacts the list (RW 0x68B98E keeps the entries still inside)
	f.g.frame();
	f.g.frame();
	moveTo(u, 170.0f, 170.0f);
	CHECK(u.triggerCount() == 0);
	CHECK_FALSE(evalCond(f.g, exited));
	// the tracking state is hashed
	const std::uint32_t h0 = f.g.lw.logic->computeStateHash();
	moveTo(u, 60.0f, 60.0f);
	CHECK(h0 != f.g.lw.logic->computeStateHash());
}

TEST_CASE("script2 UNIT_AFFECT_OBJECT_PANEL_FLAGS (RW 0x7C569E): Indestructible blocks damage (RW 0x8C3FDA), Enabled / Powered disable, Unsellable / Player_Targetable bits")
{
	Fixture f;
	Object &u = *f.u;
	CHECK(damage(u, 10.0f) == doctest::Approx(10.0f));
	const std::uint32_t h0 = f.g.lw.logic->computeStateHash();
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Indestructible"), ip(8, 1) }));
	CHECK(u.getBodyModule()->isIndestructible());
	CHECK(h0 != f.g.lw.logic->computeStateHash());
	CHECK(damage(u, 10.0f) == 0.0f);
	u.kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL); // kill is UNRESISTABLE damage: blocked too
	CHECK_FALSE(u.isEffectivelyDead());
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Enabled"), ip(8, 0) }));
	CHECK((u.scriptStatus() & 1u) != 0);
	CHECK((u.getDisabledMask() & (1u << 9)) != 0); // DISABLED_SCRIPT_DISABLED
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Enabled"), ip(8, 1) }));
	CHECK((u.scriptStatus() & 1u) == 0);
	CHECK((u.getDisabledMask() & (1u << 9)) == 0);
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Powered"), ip(8, 0) }));
	CHECK((u.getDisabledMask() & (1u << 10)) != 0);
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Unsellable"), ip(8, 1) }));
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Player_Targetable"), ip(8, 1) }));
	CHECK(u.scriptStatus() == (2u | 4u | 0x10u));
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "Selectable"), ip(8, 0) }));
	CHECK_FALSE(u.isScriptSelectable());
	run(f.g, act("UNIT_AFFECT_OBJECT_PANEL_FLAGS", { sp(14, "U"), sp(46, "NoSuchFlag"), ip(8, 1) })); // nothing
	CHECK(u.scriptStatus() == (2u | 4u | 0x10u));
	// the team form: every member
	Object *v = f.g.lw.make("Unit", f.g.lw.teamOf("Alice"));
	run(f.g, act("TEAM_AFFECT_OBJECT_PANEL_FLAGS", { sp(3, "Alice/teamAlice"), sp(46, "Indestructible"), ip(8, 0) }));
	CHECK_FALSE(u.getBodyModule()->isIndestructible());
	CHECK_FALSE(v->getBodyModule()->isIndestructible());
	CHECK(damage(u, 10.0f) == doctest::Approx(10.0f));
}

TEST_CASE("script2 team relationship overrides (RW 0x7C1416 / 0x7C4E89 / 0x7C14C1), COUNTER_MATH (RW 0x7C33E5 / 0x7C3465), TEAM_CHANGE_OBJECT_STATUS, ownership")
{
	Fixture f;
	Team *a = f.g.lw.teamOf("Alice");
	Team *b = f.g.lw.teamOf("Bob");
	const Relationship before = a->getRelationship(b);
	run(f.g, act("TEAM_SET_OVERRIDE_RELATION_TO_TEAM", { sp(3, "Alice/teamAlice"), sp(3, "Bob/teamBob"), ip(19, NEUTRAL) }));
	CHECK(a->getRelationship(b) == NEUTRAL);
	CHECK(a->hasRelationshipOverrides());
	run(f.g, act("TEAM_SET_OVERRIDE_RELATION_TO_PLAYER", { sp(3, "Alice/teamAlice"), sp(11, "Bob"), ip(19, ALLIES) }));
	run(f.g, act("TEAM_REMOVE_ALL_OVERRIDE_RELATIONS", { sp(3, "Alice/teamAlice") }));
	CHECK_FALSE(a->hasRelationshipOverrides());
	CHECK(a->getRelationship(b) == before);

	// COUNTER_MATH: 0 + 1 - 2 * 3 /; the counter is made, the other counter found (0 when absent)
	run(f.g, act("COUNTER_MATH_VALUE", { sp(4, "c"), ip(57, 0), ip(0, 7) }));
	run(f.g, act("COUNTER_MATH_VALUE", { sp(4, "c"), ip(57, 2), ip(0, 3) }));
	run(f.g, act("COUNTER_MATH_VALUE", { sp(4, "c"), ip(57, 1), ip(0, 1) }));
	run(f.g, act("COUNTER_MATH_VALUE", { sp(4, "c"), ip(57, 3), ip(0, 4) }));
	CHECK(f.g.engine().counter("c").value == 5); // ((7 * 3) - 1) / 4
	run(f.g, act("COUNTER_MATH_COUNTER", { sp(4, "c"), ip(57, 2), sp(4, "missing") }));
	CHECK(f.g.engine().counter("c").value == 0);
	CHECK(f.g.engine().findCounter("missing") == nullptr);

	// TEAM_CHANGE_OBJECT_STATUS: the status index (the parser turned the name into it, RW 0x7B66F5)
	run(f.g, act("TEAM_CHANGE_OBJECT_STATUS", { sp(3, "Alice/teamAlice"), ip(41, 104), ip(8, 1) }));
	CHECK(f.u->testStatus(104));
	run(f.g, act("TEAM_CHANGE_OBJECT_STATUS", { sp(3, "Alice/teamAlice"), ip(41, 104), ip(8, 0) }));
	CHECK_FALSE(f.u->testStatus(104));

	// NAMED_TRANSFER_OWNERSHIP_PLAYER: the first player's default team (RW 0x7BC11C)
	run(f.g, act("NAMED_TRANSFER_OWNERSHIP_PLAYER", { sp(14, "U"), sp(11, "Bob") }));
	CHECK(f.u->getTeam() == b);
	// TEAM_MERGE_INTO_TEAM (RW 0x7C0C75): every member joins the second team
	Object *w = f.g.lw.make("Unit", a);
	run(f.g, act("TEAM_MERGE_INTO_TEAM", { sp(3, "Alice/teamAlice"), sp(3, "Bob/teamBob") }));
	CHECK(w->getTeam() == b);
	CHECK(a->getFirstMember() == nullptr);
}

TEST_CASE("script2 area and count conditions: TEAM_INSIDE_AREA_PARTIALLY (RW 0x7E6A5A), PLAYER_HAS_COMPARISON_UNIT_TYPE_IN_TRIGGER_AREA[_COMPLETELY_BUILT] (RW 0x7E6D81), "
		  "PLAYER_HAS_OBJECT_COMPARISON (RW 0x7EAA59), NAMED_DISCOVERED without shroud (RW 0x68D8F7 answers clear)")
{
	Fixture f;
	Object &u = *f.u;
	Object *t = f.g.lw.make("Tower", f.g.lw.teamOf("Alice"));
	moveTo(*t, 500.0f, 500.0f);
	const ScriptCondition partial = cond("TEAM_INSIDE_AREA_PARTIALLY", { sp(3, "Alice/teamAlice"), sp(9, "Box"), ip(37, 0) });
	CHECK_FALSE(evalCond(f.g, partial));
	moveTo(u, 10.0f, 10.0f);
	CHECK(evalCond(f.g, partial)); // one counted member inside, one outside
	moveTo(*t, 20.0f, 20.0f);
	CHECK(evalCond(f.g, partial)); // every counted member inside

	const ScriptCondition inArea = cond("PLAYER_HAS_COMPARISON_UNIT_TYPE_IN_TRIGGER_AREA", { sp(11, "Alice"), ip(6, 2), ip(0, 1), sp(61, "Tower"), sp(9, "Box") });
	CHECK(evalCond(f.g, inArea)); // == 1
	const ScriptCondition built = cond("PLAYER_HAS_COMPARISON_UNIT_TYPE_IN_TRIGGER_AREA_COMPLETELY_BUILT", { sp(11, "Alice"), ip(6, 2), ip(0, 1), sp(61, "Tower"), sp(9, "Box") });
	t->setConstructionPercent(50.0f);
	CHECK_FALSE(evalCond(f.g, built));
	t->setConstructionPercent(-1.0f); // CONSTRUCTION_COMPLETE
	CHECK(evalCond(f.g, built));
	const ScriptCondition wrongPlayer = cond("PLAYER_HAS_COMPARISON_UNIT_TYPE_IN_TRIGGER_AREA", { sp(11, "Bob"), ip(6, 2), ip(0, 1), sp(61, "Tower"), sp(9, "Box") });
	CHECK_FALSE(evalCond(f.g, wrongPlayer));

	// PLAYER_HAS_OBJECT_COMPARISON: alive, not under construction; an object list names several types
	const ScriptCondition count2 = cond("PLAYER_HAS_OBJECT_COMPARISON", { sp(11, "Alice"), ip(6, 2), ip(0, 2), sp(61, "Both") });
	run(f.g, act("OBJECTLIST_ADDOBJECTTYPE", { sp(60, "Both"), sp(15, "Unit") }));
	run(f.g, act("OBJECTLIST_ADDOBJECTTYPE", { sp(60, "Both"), sp(15, "Tower") }));
	CHECK(evalCond(f.g, count2));
	t->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(evalCond(f.g, count2));
	t->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	CHECK(evalCond(f.g, cond("PLAYER_HAS_OBJECT_COMPARISON", { sp(11, "Alice"), ip(6, 3), ip(0, 1), sp(61, "Unit") })));
	CHECK_FALSE(evalCond(f.g, cond("PLAYER_HAS_OBJECT_COMPARISON", { sp(11, "Alice"), ip(6, 0), ip(0, 1), sp(61, "NoSuchType") })));

	// NAMED_DISCOVERED: no shroud manager in the fixture: the object status is clear (RW 0x68D8F7 returns 1 without a record)
	CHECK(evalCond(f.g, cond("NAMED_DISCOVERED", { sp(14, "U"), sp(11, "Bob") })));
	CHECK_FALSE(evalCond(f.g, cond("NAMED_DISCOVERED", { sp(14, "Nobody"), sp(11, "Bob") })));
}

TEST_CASE("script2 Edain map gaps: PLAYER_SET / PLAYER_REMOVE_OVERRIDE_RELATION_TO_TEAM (RW 0x7C4DE6 / 0x7C4E39): the player by name, the team found, both "
		  "or nothing")
{
	Fixture f;
	Player *alice = f.g.lw.players.findPlayerWithName("Alice");
	Team *a = f.g.lw.teamOf("Alice");
	Team *b = f.g.lw.teamOf("Bob");
	REQUIRE(alice != nullptr);
	const Relationship before = a->getRelationship(b);
	const Relationship bobBefore = b->getRelationship(a);
	REQUIRE(before != ALLIES);
	const std::uint32_t h0 = f.g.lw.logic->computeStateHash();
	// no player of that name, a mask (RW 0x6A8466 looks names up: "<All Players>" is none), no team: nothing
	run(f.g, act("PLAYER_SET_OVERRIDE_RELATION_TO_TEAM", { sp(11, "Nobody"), sp(3, "Bob/teamBob"), ip(19, ALLIES) }));
	run(f.g, act("PLAYER_SET_OVERRIDE_RELATION_TO_TEAM", { sp(11, "<All Players>"), sp(3, "Bob/teamBob"), ip(19, ALLIES) }));
	run(f.g, act("PLAYER_SET_OVERRIDE_RELATION_TO_TEAM", { sp(11, "Alice"), sp(3, "Bob/noSuchTeam"), ip(19, ALLIES) }));
	CHECK_FALSE(alice->hasTeamRelationships());
	CHECK(h0 == f.g.lw.logic->computeStateHash());
	// set: the player's view of the team, and through it every team of the player without its own override (RW 0x6AEAC0)
	run(f.g, act("PLAYER_SET_OVERRIDE_RELATION_TO_TEAM", { sp(11, "Alice"), sp(3, "Bob/teamBob"), ip(19, ALLIES) }));
	CHECK(alice->hasTeamRelationships());
	CHECK(alice->getRelationship(b) == ALLIES);
	CHECK(a->getRelationship(b) == ALLIES);
	CHECK(b->getRelationship(a) == bobBefore); // one direction only
	CHECK(h0 != f.g.lw.logic->computeStateHash());
	// a team's own override comes first (Team::getRelationship)
	run(f.g, act("TEAM_SET_OVERRIDE_RELATION_TO_TEAM", { sp(3, "Alice/teamAlice"), sp(3, "Bob/teamBob"), ip(19, NEUTRAL) }));
	CHECK(a->getRelationship(b) == NEUTRAL);
	CHECK(alice->getRelationship(b) == ALLIES);
	run(f.g, act("TEAM_REMOVE_ALL_OVERRIDE_RELATIONS", { sp(3, "Alice/teamAlice") }));
	CHECK(a->getRelationship(b) == ALLIES);
	// remove: the same lookups; a wrong name removes nothing
	run(f.g, act("PLAYER_REMOVE_OVERRIDE_RELATION_TO_TEAM", { sp(11, "Nobody"), sp(3, "Bob/teamBob") }));
	CHECK(alice->getRelationship(b) == ALLIES);
	run(f.g, act("PLAYER_REMOVE_OVERRIDE_RELATION_TO_TEAM", { sp(11, "Alice"), sp(3, "Bob/teamBob") }));
	CHECK_FALSE(alice->hasTeamRelationships());
	CHECK(a->getRelationship(b) == before);
	CHECK(h0 == f.g.lw.logic->computeStateHash());
	CHECK(f.g.engine().stats().unportedActions.empty());
}

TEST_CASE("script2 Edain map gaps: NAMED_DYING (RW 0x7E4A31): the named unit exists and is effectively dead; NAMED_DESTROYED == DYING || TOTALLY_DEAD")
{
	Fixture f;
	Object &u = *f.u;
	const ScriptCondition dying = cond("NAMED_DYING", { sp(14, "U") });
	const ScriptCondition destroyed = cond("NAMED_DESTROYED", { sp(14, "U") });
	const ScriptCondition totallyDead = cond("NAMED_TOTALLY_DEAD", { sp(14, "U") });
	auto invariant = [&]() { CHECK(evalCond(f.g, destroyed) == (evalCond(f.g, dying) || evalCond(f.g, totallyDead))); };
	CHECK_FALSE(evalCond(f.g, dying)); // alive
	invariant();
	u.friend_setEffectivelyDead(true); // dead but not destroyed: a slow death, a hero waiting to respawn, an InactiveBody
	CHECK(evalCond(f.g, dying));
	CHECK(evalCond(f.g, destroyed));
	CHECK_FALSE(evalCond(f.g, totallyDead));
	invariant();
	u.friend_setEffectivelyDead(false); // a respawned hero is not dying any more
	CHECK_FALSE(evalCond(f.g, dying));
	// no unit of that name: false, whether the name had one or not
	CHECK_FALSE(evalCond(f.g, cond("NAMED_DYING", { sp(14, "Nobody") })));
	CHECK_FALSE(evalCond(f.g, cond("NAMED_DYING", { sp(14, "") })));
	f.g.lw.logic->destroyObject(&u);
	f.g.frame();
	CHECK_FALSE(evalCond(f.g, dying)); // destroyed: no unit any more
	CHECK(evalCond(f.g, totallyDead));
	invariant();
	CHECK(f.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("script2 Edain map gaps: PLAYER_HAS_COMPARISON_UNIT_KIND_IN_TRIGGER_AREA (RW 0x7E7083): the template's KindOf bit, inside by the tracked entry, "
		  "not dead; no construction test")
{
	Fixture f;
	Object &u = *f.u;
	Object *t = f.g.lw.make("Tower", f.g.lw.teamOf("Alice"));
	Object *bt = f.g.lw.make("Tower", f.g.lw.teamOf("Bob"));
	moveTo(*t, 20.0f, 20.0f);
	moveTo(*bt, 30.0f, 30.0f);
	const int structure = ObjectTemplateInfoBuilder::kindOfIndex("STRUCTURE");
	const int infantry = ObjectTemplateInfoBuilder::kindOfIndex("INFANTRY");
	auto kindIn = [&](const char *player, int op, int n, int kind, const char *area) {
		return evalCond(f.g, cond("PLAYER_HAS_COMPARISON_UNIT_KIND_IN_TRIGGER_AREA", { sp(11, player), ip(6, op), ip(0, n), ip(27, kind), sp(9, area) }));
	};
	CHECK(kindIn("Alice", 2, 1, structure, "Box")); // == 1: the tower
	CHECK(kindIn("Alice", 2, 0, infantry, "Box"));  // == 0: U is outside
	moveTo(u, 10.0f, 10.0f);
	CHECK(kindIn("Alice", 2, 1, infantry, "Box"));
	CHECK(kindIn("<All Players>", 2, 2, structure, "Box")); // every player of the mask summed
	CHECK(kindIn("Bob", 2, 1, structure, "Box"));
	// the comparisons: 0 <, 1 <=, 2 ==, 3 >=, 4 >, 5 !=, anything else false
	CHECK(kindIn("Alice", 0, 2, structure, "Box"));
	CHECK(kindIn("Alice", 1, 1, structure, "Box"));
	CHECK(kindIn("Alice", 3, 1, structure, "Box"));
	CHECK_FALSE(kindIn("Alice", 4, 1, structure, "Box"));
	CHECK(kindIn("Alice", 5, 0, structure, "Box"));
	CHECK_FALSE(kindIn("Alice", 6, 1, structure, "Box"));
	// under construction still counts (unlike the TYPE variant's _COMPLETELY_BUILT and PLAYER_HAS_OBJECT_COMPARISON)
	t->setConstructionPercent(50.0f);
	t->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK(kindIn("Alice", 2, 1, structure, "Box"));
	t->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	t->setConstructionPercent(-1.0f);
	// effectively dead: not counted
	t->friend_setEffectivelyDead(true);
	CHECK(kindIn("Alice", 2, 0, structure, "Box"));
	t->friend_setEffectivelyDead(false);
	// an unknown player counts 0 and still compares; an unknown trigger is false whatever the comparison
	CHECK(kindIn("Nobody", 0, 1, structure, "Box"));
	CHECK_FALSE(kindIn("Alice", 0, 5, structure, "NoSuchArea"));
	// a bit outside the mask matches nothing
	CHECK(kindIn("Alice", 2, 0, 100000, "Box"));
	CHECK(kindIn("Alice", 2, 0, -1, "Box"));
	CHECK(f.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("script2 Edain map gaps: PLAYER_IS_IN_PLANNING_MODE (RW 0x7E6091): order mode 2 of the mask's first player; the mode is hashed once it is not 0")
{
	Fixture f;
	Player *alice = f.g.lw.players.findPlayerWithName("Alice");
	Player *bob = f.g.lw.players.findPlayerWithName("Bob");
	REQUIRE(alice != nullptr);
	REQUIRE(bob != nullptr);
	REQUIRE(alice->getPlayerIndex() < bob->getPlayerIndex()); // tolerance: a precondition (the index order the mask walk follows), not a result
	const ScriptCondition planning = cond("PLAYER_IS_IN_PLANNING_MODE", { sp(11, "Alice") });
	const std::uint32_t h0 = f.g.lw.logic->computeStateHash();
	CHECK_FALSE(evalCond(f.g, planning));
	alice->setOrderMode(1); // queued orders (Alt): not planning
	CHECK_FALSE(evalCond(f.g, planning));
	const std::uint32_t h1 = f.g.lw.logic->computeStateHash();
	CHECK(h1 != h0);
	alice->setOrderMode(2);
	CHECK(evalCond(f.g, planning));
	CHECK(f.g.lw.logic->computeStateHash() != h1);
	alice->setOrderMode(0);
	CHECK(f.g.lw.logic->computeStateHash() == h0); // mode 0 adds nothing to the hash
	CHECK_FALSE(evalCond(f.g, cond("PLAYER_IS_IN_PLANNING_MODE", { sp(11, "Nobody") })));
	// a mask of several players answers for the first in index order only (RW 0x6A85EE once)
	bob->setOrderMode(2);
	CHECK(evalCond(f.g, cond("PLAYER_IS_IN_PLANNING_MODE", { sp(11, "Bob") })));
	CHECK_FALSE(evalCond(f.g, cond("PLAYER_IS_IN_PLANNING_MODE", { sp(11, "<All Players>") })));
	CHECK(f.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("script2 IDLE_ALL_UNITS, NAMED_STOP_FLUSH, the attack and path actions without an AI module do nothing; the follow-path actions report S-1186")
{
	Fixture f;
	run(f.g, act("NAMED_STOP_FLUSH", { sp(14, "U") }));
	run(f.g, act("IDLE_ALL_UNITS", {}));
	run(f.g, act("NAMED_ATTACK_NAMED", { sp(14, "U"), sp(14, "U") }));
	run(f.g, act("NAMED_FOLLOW_WAYPOINTS", { sp(14, "U"), sp(24, "Path") }));
	CHECK(f.g.engine().stats().unportedActions.empty());
}

TEST_CASE("script2 team states (RW 0x7BF72E / 0x7EA28F, RW 0x7A6BD3 / 0x7A6A01), UNIT_HEALTH (RW 0x7E6164), object status conditions, SKIRMISH_PLAYER_FACTION, "
		  "TEAM_INSIDE_AREA_ENTIRELY, SET_PLAYER_OWNERSHIP_OF_TYPE_COUNTER")
{
	Fixture f;
	Object &u = *f.u;
	Team *a = f.g.lw.teamOf("Alice");
	const std::uint32_t h0 = f.g.lw.logic->computeStateHash();
	run(f.g, act("TEAM_SET_STATE", { sp(3, "Alice/teamAlice"), sp(18, "Attacking") }));
	CHECK(a->getState() == "Attacking");
	CHECK(h0 != f.g.lw.logic->computeStateHash());
	CHECK(evalCond(f.g, cond("TEAM_STATE_IS", { sp(3, "Alice/teamAlice"), sp(18, "Attacking") })));
	CHECK_FALSE(evalCond(f.g, cond("TEAM_STATE_IS_NOT", { sp(3, "Alice/teamAlice"), sp(18, "Attacking") })));
	CHECK(evalCond(f.g, cond("TEAM_STATE_IS_NOT", { sp(3, "Alice/teamAlice"), sp(18, "Idle") })));
	run(f.g, act("TEAM_SET_CUSTOM_STATE", { sp(3, "Alice/teamAlice"), sp(18, "Ready"), ip(8, 1) }));
	CHECK(evalCond(f.g, cond("TEAM_HAS_CUSTOM_STATE", { sp(3, "Alice/teamAlice"), sp(18, "Ready") })));
	run(f.g, act("TEAM_SET_CUSTOM_STATE", { sp(3, "Alice/teamAlice"), sp(18, "Ready"), ip(8, 0) }));
	CHECK_FALSE(evalCond(f.g, cond("TEAM_HAS_CUSTOM_STATE", { sp(3, "Alice/teamAlice"), sp(18, "Ready") })));

	// UNIT_HEALTH: (int)(health * 100 / max), SSE single
	damage(u, 33.0f);
	CHECK(evalCond(f.g, cond("UNIT_HEALTH", { sp(14, "U"), ip(6, 2), ip(0, 67) })));
	CHECK(evalCond(f.g, cond("UNIT_HEALTH", { sp(14, "U"), ip(6, 0), ip(0, 68) })));

	u.setStatus(104, true);
	CHECK(evalCond(f.g, cond("UNIT_HAS_OBJECT_STATUS", { sp(14, "U"), ip(41, 104) })));
	Object *v = f.g.lw.make("Unit", a);
	CHECK(evalCond(f.g, cond("TEAM_SOME_HAVE_OBJECT_STATUS", { sp(3, "Alice/teamAlice"), ip(41, 104) })));
	CHECK_FALSE(evalCond(f.g, cond("TEAM_ALL_HAS_OBJECT_STATUS", { sp(3, "Alice/teamAlice"), ip(41, 104) })));
	v->setStatus(104, true);
	CHECK(evalCond(f.g, cond("TEAM_ALL_HAS_OBJECT_STATUS", { sp(3, "Alice/teamAlice"), ip(41, 104) })));

	const std::string side = f.g.lw.players.findPlayerWithName("Alice")->getSide();
	CHECK(evalCond(f.g, cond("SKIRMISH_PLAYER_FACTION", { sp(11, "Alice"), sp(47, side) })));
	CHECK_FALSE(evalCond(f.g, cond("SKIRMISH_PLAYER_FACTION", { sp(11, "Alice"), sp(47, side + "x") })));

	const ScriptCondition entirely = cond("TEAM_INSIDE_AREA_ENTIRELY", { sp(3, "Alice/teamAlice"), sp(9, "Box"), ip(37, 0) });
	moveTo(u, 10.0f, 10.0f);
	moveTo(*v, 400.0f, 400.0f);
	CHECK_FALSE(evalCond(f.g, entirely));
	moveTo(*v, 20.0f, 20.0f);
	CHECK(evalCond(f.g, entirely));

	run(f.g, act("SET_PLAYER_OWNERSHIP_OF_TYPE_COUNTER", { sp(61, "Unit"), sp(11, "Alice"), sp(4, "owned") }));
	CHECK(f.g.engine().counter("owned").value == 2);
}

TEST_CASE("script2 TEAM_OUTSIDE_AREA_ENTIRELY (RW 0x7EBA6C -> RW 0x7E7329): neither TEAM_INSIDE_AREA_ENTIRELY (RW 0x7E72C7) nor "
		  "TEAM_INSIDE_AREA_PARTIALLY (RW 0x7E6A5A); both answer false for an unknown team or area or a team without units, so this one answers true")
{
	Fixture f;
	Object &u = *f.u;
	Object *v = f.g.lw.make("Unit", f.g.lw.teamOf("Alice"));
	REQUIRE(v != nullptr);
	auto outside = [&](const char *team, const char *area, int surfaces = 0) {
		return evalCond(f.g, cond("TEAM_OUTSIDE_AREA_ENTIRELY", { sp(3, team), sp(9, area), ip(37, surfaces) }));
	};
	// the inside conditions read the trigger tracking (RW 0x69264D), whose exit test uses the previous cell: two moves, then a frame
	auto place = [&](Object &o, float x, float y) {
		moveTo(o, x + 1.0f, y + 1.0f);
		moveTo(o, x, y);
		f.g.frame();
	};
	place(u, 300.0f, 300.0f);
	place(*v, 400.0f, 400.0f);
	CHECK(outside("Alice/teamAlice", "Box"));       // both members outside the box
	place(u, 50.0f, 50.0f);
	CHECK_FALSE(outside("Alice/teamAlice", "Box")); // one inside, one outside: partially inside
	place(*v, 20.0f, 20.0f);
	CHECK_FALSE(outside("Alice/teamAlice", "Box")); // both inside: entirely
	CHECK(outside("Alice/teamAlice", "Far"));
	place(u, 1050.0f, 1050.0f);
	CHECK_FALSE(outside("Alice/teamAlice", "Far"));
	CHECK_FALSE(outside("Alice/teamAlice", "Box"));
	place(*v, 300.0f, 300.0f);
	place(u, 300.0f, 300.0f);
	CHECK(outside("Alice/teamAlice", "Box"));
	// the retail surprise: an unknown area or team, and a team with no unit, make both inner conditions false, so OUTSIDE answers true
	CHECK(outside("Alice/teamAlice", "NoSuchArea"));
	CHECK(outside("Alice/noSuchTeam", "Box"));
	CHECK(outside("Bob/teamBob", "Box"));
	// a surfaces bit (1 << surfaces) outside the counted mask (1, the ground, for an object without an AI): no member counts, so nothing is inside either
	place(u, 50.0f, 50.0f);
	place(*v, 20.0f, 20.0f);
	CHECK_FALSE(outside("Alice/teamAlice", "Box", 0));
	CHECK(outside("Alice/teamAlice", "Box", 1));
	CHECK(f.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("script2 DISTANCE_BETWEEN_TEAM (RW 0x7ECC56 -> RW 0x7E8727): the 3D distance of the two teams' live-member centres (RW 0x7A02E1) by the "
		  "comparison; both teams need a unit (RW 0x7A0956)")
{
	Fixture f;
	Object &u = *f.u;
	Object *v = f.g.lw.make("Unit", f.g.lw.teamOf("Alice"));
	Object *w = f.g.lw.make("Unit", f.g.lw.teamOf("Bob"));
	REQUIRE(v != nullptr);
	REQUIRE(w != nullptr);
	moveTo(u, 100.0f, 100.0f);
	moveTo(*v, 300.0f, 100.0f); // Alice's centre (200, 100)
	moveTo(*w, 200.0f, 400.0f); // Bob's (200, 400): 300 apart
	auto dist = [&](const char *a, const char *b, int op, float d) {
		return evalCond(f.g, cond("DISTANCE_BETWEEN_TEAM", { sp(3, a), sp(3, b), ip(6, op), rp(d) }));
	};
	const char *alice = "Alice/teamAlice", *bob = "Bob/teamBob";
	CHECK(dist(alice, bob, 0, 300.5f)); // 0 <
	CHECK_FALSE(dist(alice, bob, 0, 300.0f));
	CHECK(dist(alice, bob, 1, 300.0f)); // 1 <=
	CHECK_FALSE(dist(alice, bob, 1, 299.5f));
	CHECK(dist(alice, bob, 2, 300.0f)); // 2 ==
	CHECK_FALSE(dist(alice, bob, 2, 300.5f));
	CHECK(dist(alice, bob, 3, 300.0f)); // 3 >=
	CHECK_FALSE(dist(alice, bob, 3, 300.5f));
	CHECK(dist(alice, bob, 4, 299.5f)); // 4 >
	CHECK_FALSE(dist(alice, bob, 4, 300.0f));
	CHECK(dist(alice, bob, 5, 299.5f)); // 5 !=
	CHECK_FALSE(dist(alice, bob, 5, 300.0f));
	CHECK_FALSE(dist(alice, bob, 6, 1e9f)); // any other op: false
	CHECK_FALSE(dist(alice, bob, -1, 1e9f));
	CHECK(dist(bob, alice, 2, 300.0f));     // symmetric
	CHECK(dist(alice, alice, 2, 0.0f));     // a team with itself
	// the height counts (Coord3D::length RW 0x403111): Bob 400 up -> 500
	const Coord3D up{ 200.0f, 400.0f, 400.0f };
	w->setPosition(&up);
	CHECK(dist(alice, bob, 2, 500.0f));
	moveTo(*w, 200.0f, 400.0f);
	// a dead member leaves the centre (RW 0x7A030C: + 0x458 bit 0): Alice's is u's (100, 100), sqrt(100^2 + 300^2)
	damage(*v, 1000.0f);
	REQUIRE(v->isEffectivelyDead());
	CHECK(dist(alice, bob, 2, std::sqrt(100000.0f)));
	// no live unit on one side, an unknown team: false for every op
	damage(*w, 1000.0f);
	REQUIRE(w->isEffectivelyDead());
	for (int op = 0; op <= 5; ++op)
	{
		CHECK_FALSE(dist(alice, bob, op, 0.0f));
		CHECK_FALSE(dist(alice, bob, op, 1e9f));
		CHECK_FALSE(dist(alice, "Bob/noSuchTeam", op, 0.0f));
		CHECK_FALSE(dist(alice, "Bob/noSuchTeam", op, 1e9f));
	}
	CHECK(f.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("script2 sequential scripts (RW 0x609C3A / 0x60C441 / 0x606FDA): a team's actions one after another while it is idle, loops, the stop actions")
{
	Fixture f;
	// a sequential script on Alice's team: two increments; looping twice more (3 runs); the members have no AI (idle), so every action runs this frame
	auto seq = script("Seq", { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }), act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) },
		{}, true);
	seq->actionsFireSequentially = true;
	seq->sequentialTargetType = 0;
	seq->sequentialTargetName = "teamAlice";
	seq->loopCount = 2;
	f.g.lists[1].items.push_back(item(std::move(seq)));
	f.g.start();
	f.g.frame();
	CHECK(f.g.counter("Alice/c") == 6);
	CHECK(f.g.engine().sequentialScripts().empty());
	CHECK_FALSE(f.g.engine().scriptActive("Alice/Seq"));

	// a missing target: the script goes inactive and nothing is queued
	ScriptGame g2;
	auto miss = script("Miss", { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) });
	miss->actionsFireSequentially = true;
	miss->sequentialTargetType = 1;
	miss->sequentialTargetName = "Nobody";
	g2.lists[1].items.push_back(item(std::move(miss)));
	g2.start();
	g2.frame();
	CHECK_FALSE(g2.engine().scriptActive("Alice/Miss"));
	CHECK(g2.counter("Alice/c") == -999);

	// TEAM_EXECUTE_SEQUENTIAL_SCRIPT queues a (subroutine) script by name; TEAM_STOP_SEQUENTIAL_SCRIPT empties the chain before it runs
	ScriptGame g3;
	auto sub = script("Sub", {}, { act("INCREMENT_COUNTER", { ip(0, 5), sp(4, "d") }) });
	sub->isSubroutine = true;
	g3.lists[1].items.push_back(item(std::move(sub)));
	g3.lists[1].items.push_back(item(script("Go", { { cond("CONDITION_TRUE", {}) } }, { act("TEAM_EXECUTE_SEQUENTIAL_SCRIPT", { sp(3, "Alice/teamAlice"), sp(2, "Sub") }) }, {}, true)));
	g3.start();
	const std::uint32_t h0 = g3.lw.logic->computeStateHash();
	g3.frame();
	CHECK(g3.counter("Alice/d") == 5);
	CHECK(h0 != g3.lw.logic->computeStateHash());
	ScriptEngine::SequentialScript r;
	r.team = g3.lw.teamOf("Alice")->getID();
	r.script = g3.engine().findScript("Alice/Sub")->def;
	r.scriptName = "Sub";
	r.side = "Alice";
	g3.engine().appendSequentialScript(r);
	REQUIRE(g3.engine().sequentialScripts().size() == 1);
	ScriptActions::execute(g3.engine(), act("TEAM_STOP_SEQUENTIAL_SCRIPT", { sp(3, "Alice/teamAlice") }));
	CHECK(g3.engine().sequentialScripts()[0].empty());
	g3.frame();
	CHECK(g3.counter("Alice/d") == 5);
	CHECK(g3.engine().sequentialScripts().empty());
}

namespace
{

struct Coverage
{
	std::int64_t total = 0, uncovered = 0;
	std::vector<std::pair<std::int64_t, std::string>> missing; // (uses, name), most used first
};

// every template of `kind` with a retail case is run once in a game (empty parameters of the template's types; a War of the Ring only template in a
// War of the Ring game); the ones the engine counts as unported (S-1180) are weighed by the census' retail uses
Coverage measure(const JsonValue &census, bool conditions)
{
	Coverage out;
	std::set<std::string> unported;
	for (int warOfTheRing = 0; warOfTheRing < 2; ++warOfTheRing)
	{
		Fixture f;
		std::vector<ScriptEngine::SideScripts> sides(3);
		const char *names[] = { "", "Alice", "Bob" };
		for (size_t i = 0; i < 3; ++i)
		{
			sides[i].sideName = names[i];
			sides[i].lists.push_back(&f.g.lists[i]);
		}
		f.g.engine().newGame(sides, &f.g.triggers, nullptr, warOfTheRing != 0);
		const std::vector<ScriptTemplate> &all = conditions ? ScriptTemplates::conditions() : ScriptTemplates::actions();
		for (const ScriptTemplate &t : all)
		{
			if (!t.retailCase || t.name.empty() || ((t.modeMask & 1) != 0) == (warOfTheRing != 0))
			{
				continue;
			}
			std::vector<ScriptParameter> params;
			for (int type : t.parameterTypes)
			{
				ScriptParameter p;
				p.type = type;
				params.push_back(p);
			}
			if (conditions)
			{
				ScriptCondition c = cond(t.name.c_str(), params);
				f.g.engine().evaluateCondition(c);
			}
			else
			{
				f.g.engine().executeAction(act(t.name.c_str(), params));
			}
		}
		const auto &counted = conditions ? f.g.engine().stats().unportedConditions : f.g.engine().stats().unportedActions;
		for (const auto &kv : counted)
		{
			unported.insert(kv.first);
		}
	}
	for (const char *key : conditions ? std::vector<const char *>{ "condition" } : std::vector<const char *>{ "action", "falseAction" })
	{
		const JsonValue *uses = census.get(key);
		REQUIRE(uses != nullptr);
		for (const auto &kv : uses->object)
		{
			const std::int64_t n = (std::int64_t)kv.second.get("uses")->number;
			out.total += n;
			if (unported.count(kv.first))
			{
				out.uncovered += n;
				out.missing.emplace_back(n, kv.first);
			}
		}
	}
	std::sort(out.missing.begin(), out.missing.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
	return out;
}

} // namespace

TEST_CASE("script2 coverage: the share of the retail script uses (skirmish, campaign and War of the Ring maps, the census) that runs a port")
{
	std::vector<unsigned char> bytes;
	std::string err;
	REQUIRE_MESSAGE(retailtest::readLocalFile(retailtest::dataDir() + "/script-census.json", bytes, &err), err);
	JsonValue census;
	REQUIRE_MESSAGE(JsonValue::parse(std::string(bytes.begin(), bytes.end()), census, &err), err);
	const Coverage a = measure(census, false);
	const Coverage c = measure(census, true);
	auto top = [](const Coverage &v) {
		std::string s;
		for (size_t i = 0; i < v.missing.size() && i < 25; ++i)
		{
			s += v.missing[i].second + " " + std::to_string(v.missing[i].first) + ", ";
		}
		return s;
	};
	MESSAGE("actions: " << a.uncovered << " of " << a.total << " uses unported (" << (100.0 * (double)a.uncovered / (double)a.total) << " %): " << top(a));
	MESSAGE("conditions: " << c.uncovered << " of " << c.total << " uses unported (" << (100.0 * (double)c.uncovered / (double)c.total) << " %): " << top(c));
	CHECK(a.total == 28593 + 422); // the census' action and false-action uses (engine/tests/data/script-census.json)
	CHECK(c.total == 14493);
	// the pins only shrink: SCRIPT-1 left 9,985 action uses (34 %) and 3,113 condition uses (21 %) unported, SCRIPT-2 4,788 and 1,448; lane SCRIPT-3
	// (hunt, attitude, the building / science availability, the waypoint paths, HAS_FINISHED_AUDIO, CAN_BUILD_AT_BASE, the script volumes)
	// lane SCRIPT-4: the guard / idle / stand-ground orders, the team moves, recruiting, garrisons, the command-button abilities, the special powers at a
	// waypoint, the timed model condition and twelve conditions: 3008 -> 1528 action uses (5.3 %), 981 -> 463 condition uses (3.2 %)
	// lane THREATLEVEL-1 (measured on archive a910b91b6: 925 action uses, 288 condition uses): SET_COUNTER_TO_TEAM_THREAT (13 uses) and
	// UNIT_THREAT_LEVEL / TEAM_THREAT_LEVEL (84 + 108) -> 912 action uses (3.1 %), 96 condition uses (0.7 %)
	// NAMED_STOP (13 uses, RW 0x7C9C6D) -> 784 action uses (2.7 %)
	// SOUND_DISABLE_TYPE (17 uses) -> 767 action uses (2.6 %)
	// UNIT_SET_MODELCONDITION (12 uses, RW 0x7C17FD) brings the current census to 686 unported action uses.
	// UNIT_SET_EXPERIENCE_POINTS (9 uses) and UNIT_GIVE_EXPERIENCE_LEVEL (4) leave 673 unported action uses.
	// TEAM_GARRISON_TEAM_INSTANTLY (7 uses, RW 0x7C7998) leaves 666 unported action uses.
	// TEAM_GUARD_OBJECT (13 uses, RW 0x7C023F) leaves 653 unported action uses.
	// UPGRADE_NEAREST_WALL (13 uses, RW 0x7C7E39) leaves 640 unported action uses.
	// TEAM_LOAD_TRANSPORTS (7 uses, RW 0x7C8F1E) leaves 633 unported action uses.
	// SET_BASE_CONSTRUCTION_SPEED (12 uses, RW 0x7CBE22) leaves 621 unported action uses.
	// TEAM_FLASH_WHITE (2 uses, RW 0x7C09E3): measured, with everything ported in between, 181 unported action uses (0.6 %).
	CHECK(a.uncovered <= 181); // tolerance: the pins only shrink as cases are ported
	CHECK(c.uncovered <= 96);  // tolerance: as above
}

namespace
{

// a sequential script of `target` (a unit when `unit`) with `actions`
std::unique_ptr<Script> sequential(const std::string &name, const std::string &target, bool unit, std::vector<ScriptActionRec> actions)
{
	auto s = script(name, { { cond("CONDITION_TRUE", {}) } }, std::move(actions), {}, true);
	s->actionsFireSequentially = true;
	s->sequentialTargetType = unit ? 1 : 0;
	s->sequentialTargetName = target;
	return s;
}

struct UnitQueues
{
	movetest::MoveWorld w;
	ScriptList list;
	std::int32_t counter(const std::string &q) const
	{
		const ScriptEngine::Counter *c = w.logic->scriptEngine().findCounter(q);
		return c ? c->value : -999;
	}
	void start()
	{
		ScriptEngine::SideScripts side;
		side.sideName = ""; // side 0 is ThePlayerList's player 0, the neutral player: its counters are "/name"
		side.lists.push_back(&list);
		w.logic->scriptEngine().newGame({ side }, nullptr, nullptr, false);
	}
	Object *unit(const char *name, float x)
	{
		Object *o = w.spawn("Walker", x, 500.0f);
		REQUIRE(o != nullptr);
		REQUIRE(o->getAIUpdateInterface() != nullptr);
		o->setName(name);
		return o;
	}
	bool allEmpty() const
	{
		for (const auto &chain : w.logic->scriptEngine().sequentialScripts())
		{
			if (!chain.empty())
			{
				return false;
			}
		}
		return true;
	}
};

} // namespace

TEST_CASE("script2 sequential cancellation: a unit's script stops its own queue (RW 0x604C9F inside RW 0x60C441): no read of the freed record, nothing after it runs")
{
	UnitQueues q;
	q.w.buildMap();
	q.unit("Runner", 500.0f);
	q.list.items.push_back(item(sequential("SelfUnit", "Runner", true,
		{ act("UNIT_STOP_SEQUENTIAL_SCRIPT", { sp(14, "Runner") }), act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "after") }) })));
	q.start();
	q.w.logic->runLogicFrame();
	CHECK(q.counter("/after") == -999);
	CHECK(q.w.logic->scriptEngine().sequentialScripts().empty()); // the emptied slot was erased when the update came back to it
}

TEST_CASE("script2 sequential cancellation: a team's script stops its own queue (RW 0x604CD9): the emptied slot is not read, nothing after it runs")
{
	Fixture f;
	f.g.lists[1].items.push_back(item(sequential("SelfTeam", "teamAlice", false,
		{ act("TEAM_STOP_SEQUENTIAL_SCRIPT", { sp(3, "Alice/teamAlice") }), act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "after") }) })));
	f.g.start();
	f.g.frame();
	CHECK(f.g.counter("Alice/after") == -999);
	CHECK(f.g.engine().sequentialScripts().empty());
}

TEST_CASE("script2 sequential cancellation: a script stops an EARLIER and a LATER queue in the same update; the updater keeps its position")
{
	UnitQueues q;
	q.w.buildMap();
	Object *first = q.unit("First", 400.0f);
	q.unit("Second", 500.0f);
	q.unit("Third", 600.0f);
	// slot 0: First's queue waits (First is walking), slot 1: Second's stops slot 0 and slot 2, then goes on; slot 2: Third's never runs
	q.list.items.push_back(item(sequential("FirstScript", "First", true, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "first") }) })));
	q.list.items.push_back(item(sequential("SecondScript", "Second", true,
		{ act("UNIT_STOP_SEQUENTIAL_SCRIPT", { sp(14, "First") }), act("UNIT_STOP_SEQUENTIAL_SCRIPT", { sp(14, "Third") }),
			act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "after") }), act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "after") }) })));
	q.list.items.push_back(item(sequential("ThirdScript", "Third", true, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "third") }) })));
	q.start();
	first->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 1500.0f, 1500.0f, 0.0f }, CMD_FROM_SCRIPT);
	q.w.logic->runLogicFrame();
	CHECK(q.counter("/first") == -999);
	CHECK(q.counter("/third") == -999);
	CHECK(q.counter("/after") == 2); // Second's queue ran on from where it was: both increments once
	CHECK(q.allEmpty());                  // the earlier slot is emptied (erased at its next visit), the later one erased in this update
	q.w.logic->runLogicFrame();
	CHECK(q.w.logic->scriptEngine().sequentialScripts().empty());
	CHECK(q.counter("/after") == 2);
}

TEST_CASE("script2 sequential scripts: at most 21 actions per queue and frame (RW 0x60C441's 0x15 limit), the random counters' draws unchanged")
{
	Fixture a, b;
	for (Fixture *f : { &a, &b })
	{
		std::vector<ScriptActionRec> actions;
		for (int i = 0; i < 42; ++i)
		{
			actions.push_back(act("SET_RANDOM_COUNTER", { sp(4, "r"), ip(0, 1), ip(0, 99) }));
			actions.push_back(act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }));
		}
		f->g.lists[1].items.push_back(item(sequential("Steps", "teamAlice", false, std::move(actions))));
		f->g.start();
		f->g.lw.logic->random().enableCallLog(true);
	}
	a.g.frame();
	b.g.frame();
	CHECK(a.g.counter("Alice/c") == 10); // 21 steps: 11 draws, 10 increments
	CHECK(a.g.lw.logic->random().callLog().size() == 11);
	CHECK(a.g.lw.logic->computeStateHash() == b.g.lw.logic->computeStateHash());
	a.g.frame();
	b.g.frame();
	CHECK(a.g.counter("Alice/c") == 21);
	CHECK(a.g.lw.logic->random().callLog().size() == 21);
	CHECK(a.g.lw.logic->computeStateHash() == b.g.lw.logic->computeStateHash());
}

// ---- lane BACKLOG3 (S-2452, review r1): the logic's radar event notices (GameLogic::noteRadarEvent) -------------------------------------------------------------
namespace
{
ScriptParameter radarCoord(float x, float y, float z)
{
	ScriptParameter p;
	p.type = 16;
	p.x = x;
	p.y = y;
	p.z = z;
	return p;
}

// the three script actions and a finished building's notice, once
void radarNotices(Fixture &f)
{
	run(f.g, act("RADAR_CREATE_EVENT", { radarCoord(120.0f, 80.0f, 0.0f), ip(30, 6) }));
	run(f.g, act("OBJECT_CREATE_RADAR_EVENT", { sp(14, "U"), ip(30, 0) }));
	run(f.g, act("TEAM_CREATE_RADAR_EVENT", { sp(3, "Alice/teamAlice"), ip(30, 2) }));
	f.g.engine().logic().noteRadarEvent(1, Coord3D{ 50.0f, 60.0f, 0.0f }, GameLogic::RadarEventNotice::CONSTRUCTION, 0);
}
} // namespace

TEST_CASE("backlog3 radar notices: the scripts' radar events and a finished building's notice are outside the state hash, in the frame and over a run")
{
	Fixture a;
	GameLogic &la = a.g.engine().logic();
	const std::uint32_t h0 = la.computeStateHash();
	const size_t n0 = la.radarEventNotices().size();
	radarNotices(a);
	REQUIRE(la.radarEventNotices().size() == n0 + 4); // the position, the unit U, U's team and the building: all four were recorded
	CHECK(la.radarEventNotices()[n0 + 1].position.x == a.u->getPosition()->x);
	CHECK(la.radarEventNotices()[n0 + 2].position.x == a.u->getPosition()->x); // the team's one member
	CHECK(la.computeStateHash() == h0);
	// the same game without a notice: every frame's hash agrees with the game that records four notices a frame
	Fixture b;
	GameLogic &lb = b.g.engine().logic();
	REQUIRE(lb.computeStateHash() == h0);
	for (int frame = 0; frame < 20; ++frame)
	{
		radarNotices(a);
		la.runLogicFrame();
		lb.runLogicFrame();
		INFO("frame " << frame);
		REQUIRE(la.computeStateHash() == lb.computeStateHash());
	}
	CHECK(la.radarEventNotices().size() == GameLogic::kRadarEventNotices);
	CHECK(lb.radarEventNotices().empty());
}

TEST_CASE("backlog3 radar notices: the list keeps 63, then 64, then the newest 64 of 65; a reset empties it and the sequence goes on")
{
	Fixture f;
	GameLogic &logic = f.g.engine().logic();
	REQUIRE(logic.radarEventNotices().empty());
	REQUIRE(GameLogic::kRadarEventNotices == 64);
	auto note = [&](int i) { logic.noteRadarEvent(6, Coord3D{ (float)i, 0.0f, 0.0f }, GameLogic::RadarEventNotice::SCRIPT, -1); };
	for (int i = 1; i <= 63; ++i)
	{
		note(i);
	}
	CHECK(logic.radarEventNotices().size() == 63);
	CHECK(logic.radarEventNotices().front().seq == 1);
	CHECK(logic.radarEventNotices().back().seq == 63);
	note(64);
	CHECK(logic.radarEventNotices().size() == 64); // at the cap: nothing dropped yet
	CHECK(logic.radarEventNotices().front().seq == 1);
	CHECK(logic.radarEventNotices().back().seq == 64);
	note(65);
	CHECK(logic.radarEventNotices().size() == 64); // one over: the oldest left
	CHECK(logic.radarEventNotices().front().seq == 2);
	CHECK(logic.radarEventNotices().front().position.x == 2.0f);
	CHECK(logic.radarEventNotices().back().seq == 65);
	CHECK(logic.radarEventNotices().back().position.x == 65.0f);
	for (size_t i = 1; i < logic.radarEventNotices().size(); ++i)
	{
		REQUIRE(logic.radarEventNotices()[i].seq == logic.radarEventNotices()[i - 1].seq + 1); // oldest first, no gap
	}
	// a reset (a new game on the same logic) empties the list; the sequence goes on, so a reader's cursor (the last sequence it applied) neither replays
	// an old notice nor skips the new game's first
	f.u = nullptr; // the reset deletes the fixture's unit
	logic.reset();
	CHECK(logic.radarEventNotices().empty());
	note(66);
	REQUIRE(logic.radarEventNotices().size() == 1);
	CHECK(logic.radarEventNotices().front().seq == 66);
	CHECK(logic.radarEventNotices().front().position.x == 66.0f);
}

// ---- SET_TEAM_REFERENCE (RW 0x7CAFA5 case 0x179 -> RW 0x7C2B5F -> ScriptEngine RW 0x608627) and the team lookup's references (RW 0x759FDA) --------

namespace
{

// Alice's subroutine scripts, run as a team's script runs them (ScriptEngine::runScript, RW 0x60BD42: Alice's side current, + 0x1A210 the team), as
// the four retail uses run (lib_defense_behaviors "b_Defense - Team Raise Alert", ai_defend_execution "g_Defense - Raise Main Base Alert",
// ai_attack_execution and the old ai_mordorskirmish "be_AIAttack - Patrol Combat Areas"). "Raiders" is a prototype of Alice's that is not a singleton,
// with two teams; Alice's default team has the unit U, Bob's none
struct TeamRefGame
{
	ScriptGame g;
	Team *alice = nullptr, *bob = nullptr, *raiders1 = nullptr, *raiders2 = nullptr;
	TeamPrototype *raiders = nullptr;
	TeamRefGame()
	{
		LogicModules::registerAll(g.lw.w.modules);
		const std::string err = g.lw.w.load(kUnitIni, INI_LOAD_OVERWRITE, "units.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		auto sub = [&](const char *name, std::vector<std::vector<ScriptCondition>> ors, std::vector<ScriptActionRec> actions) {
			std::unique_ptr<Script> s = script(name, std::move(ors), std::move(actions));
			s->isSubroutine = true;
			g.lists[1].items.push_back(item(std::move(s)));
		};
		const auto always = [] { return std::vector<std::vector<ScriptCondition>>{ { cond("CONDITION_TRUE", {}) } }; };
		auto set = [](const char *ref, const char *team) { return act("SET_TEAM_REFERENCE", { sp(55, ref), sp(3, team) }); };
		sub("raise", always(), { set("TEAM_UNDER_ALERT", "<This Team>") });
		sub("raiseBob", always(), { set("TEAM_UNDER_ALERT", "Bob/teamBob") });
		sub("raiseMissing", always(), { set("TEAM_UNDER_ALERT", "noSuchTeam") });
		sub("raiseQualified", always(), { set("Alice/QUALIFIED", "<This Team>") });
		sub("shadow", always(), { set("teamAlice", "Bob/teamBob") });
		// the readers: a condition (TEAM_HAS_UNITS, RW 0x7E9F44) and an action (TEAM_SET_STATE, RW 0x7BF72E), both through RW 0x759FDA
		sub("respond", { { cond("TEAM_HAS_UNITS", { sp(3, "TEAM_UNDER_ALERT") }) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "responded") }) });
		sub("mark", always(), { act("TEAM_SET_STATE", { sp(3, "TEAM_UNDER_ALERT"), sp(18, "Alerted") }) });
		sub("markOwn", always(), { act("TEAM_SET_STATE", { sp(3, "teamAlice"), sp(18, "Own") }) });
		g.start();
		Object *u = g.lw.make("Unit", g.lw.teamOf("Alice"));
		REQUIRE(u != nullptr);
		alice = g.lw.teamOf("Alice");
		bob = g.lw.teamOf("Bob");
		TeamFactory &teams = g.lw.players.teams();
		raiders = teams.initTeam("Raiders", g.lw.players.findPlayerWithName("Alice"), false);
		raiders1 = teams.createTeam(raiders, true);
		REQUIRE(alice != nullptr);
		REQUIRE(bob != nullptr);
		REQUIRE(raiders1 != nullptr);
	}
	void run(const char *name, Team *t) { g.engine().runScript("Alice", name, t); }
	Team *lookup(const std::string &name, bool create = false) { return ScriptConditions::team(g.engine(), name, create); }
	int responded()
	{
		const ScriptEngine::Counter *c = g.engine().findCounter("Alice/responded");
		return c ? c->value : 0;
	}
	bool stopNoted(const std::string &prefix)
	{
		for (const std::string &s : g.lw.logic->report().stops)
		{
			if (s.rfind(prefix, 0) == 0)
			{
				return true;
			}
		}
		return false;
	}
};

} // namespace

TEST_CASE("TEAM-REF SET_TEAM_REFERENCE (RW 0x7C2B5F -> RW 0x608627) keys the team's id by (the current side, the name); the team lookup RW 0x759FDA "
		  "answers it for a condition and an action")
{
	TeamRefGame t;
	CHECK(t.g.engine().teamReferences().empty());
	// before: the name is nobody's (no prototype "TEAM_UNDER_ALERT"): the readers find no team
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == nullptr);
	t.run("respond", t.raiders1);
	CHECK(t.responded() == 0);

	// Alice's default team raises the alert (<This Team> is + 0x1A210, the running team)
	t.run("raise", t.alice);
	const std::map<std::pair<std::string, std::string>, std::uint32_t> expected{ { { "Alice", "TEAM_UNDER_ALERT" }, t.alice->getID() } };
	CHECK(t.g.engine().teamReferences() == expected);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.alice);
	// another team of the side reads it: its plain name is qualified with the side (RW 0x604043), so "TEAM_UNDER_ALERT" is ("Alice", ...)
	t.run("respond", t.raiders1);
	CHECK(t.responded() == 1); // TEAM_HAS_UNITS: Alice's default team has U
	t.run("mark", t.raiders1);
	CHECK(t.alice->getState() == "Alerted");
	CHECK(t.raiders1->getState() != "Alerted");
	// the reference is the side's: Bob's side does not see Alice's
	CHECK(t.lookup("Bob/TEAM_UNDER_ALERT") == nullptr);
	// the action is ported: nothing counted as unported
	CHECK(t.g.engine().stats().unportedActions.count("SET_TEAM_REFERENCE") == 0u);
	CHECK(t.g.engine().stats().unportedConditions.empty());
}

TEST_CASE("TEAM-REF a second SET_TEAM_REFERENCE re-points the entry (RW 0x60741E insert-or-find); the key is the name as given, not qualified; the "
		  "running team answers before the references, the references before the prototypes (RW 0x759FDA)")
{
	TeamRefGame t;
	t.run("raise", t.alice);
	t.run("respond", t.raiders1);
	CHECK(t.responded() == 1);
	// overwrite: Alice's script names Bob's default team (no unit), the condition reads the new team
	t.run("raiseBob", t.raiders1);
	CHECK(t.g.engine().teamReferences().size() == 1u);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.bob);
	t.run("respond", t.raiders1);
	CHECK(t.responded() == 1); // Bob's team has no unit: TEAM_HAS_UNITS false
	t.run("raise", t.raiders1);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.raiders1);

	// RW 0x608627 keys the name as given with the current side (+ 0x1A20C): "Alice/QUALIFIED" is stored as ("Alice", "Alice/QUALIFIED"), which the
	// lookup's qualified key ("Alice", "QUALIFIED") never meets
	t.run("raiseQualified", t.alice);
	CHECK(t.g.engine().teamReferences().count({ "Alice", "Alice/QUALIFIED" }) == 1u);
	CHECK(t.lookup("Alice/QUALIFIED") == nullptr);

	// a reference named like a team: it answers before that team's prototype (RW 0x75A0D0 before RW 0x75A126) ...
	t.run("shadow", t.raiders1);
	CHECK(t.lookup("Alice/teamAlice") == t.bob);
	t.run("markOwn", t.raiders1);
	CHECK(t.bob->getState() == "Own");
	CHECK(t.alice->getState() != "Own");
	// ... but after the running team when its owner and prototype name match (RW 0x75A02D .. 0x75A07E): Alice's default team running its script
	t.run("markOwn", t.alice);
	CHECK(t.alice->getState() == "Own");
	// a name that no reference has still finds its prototype
	CHECK(t.lookup("Alice/Raiders") == t.raiders1);
}

TEST_CASE("TEAM-REF a reference holds its team by id (RW 0x7A1EEE): a newer team of the prototype does not replace it, and the lookup's create flag "
		  "makes nothing")
{
	TeamRefGame t;
	t.run("raise", t.raiders1);
	TeamFactory &teams = t.g.lw.players.teams();
	t.raiders2 = teams.createTeam(t.raiders, true);
	REQUIRE(t.raiders2 != nullptr);
	CHECK(t.lookup("Alice/Raiders") == t.raiders2);           // the prototype's head (+ 0x334): the newest
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.raiders1);  // the reference: the team it was given
	const size_t before = teams.teamCount();
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT", true) == t.raiders1); // RW 0x75A0F9: answered before `create` is read
	CHECK(teams.teamCount() == before);
	// the reference's id was the first team's: a run of the second team does not move it
	t.run("respond", t.raiders2);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.raiders1);
}

TEST_CASE("TEAM-REF SET_TEAM_REFERENCE with no team (RW 0x759FDA answers none) leaves the references as they were and notes S-7770 (retail reads the "
		  "id of null)")
{
	TeamRefGame t;
	t.run("raiseMissing", t.alice);
	CHECK(t.g.engine().teamReferences().empty());
	CHECK(t.stopNoted("[S-7770] SET_TEAM_REFERENCE names no team"));
	t.run("raise", t.alice);
	t.run("raiseMissing", t.alice);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.alice);
	// <This Team> with no running team and no condition team: none either (S-1183 is noted for it)
	t.run("raise", nullptr);
	CHECK(t.lookup("Alice/TEAM_UNDER_ALERT") == t.alice);
	CHECK(t.g.engine().teamReferences().size() == 1u);
	// an unknown reference name is nobody's: the prototypes are asked and none matches
	CHECK(t.lookup("Alice/NO_SUCH_REFERENCE") == nullptr);
	CHECK(t.lookup("Alice/NO_SUCH_REFERENCE", true) == nullptr);
}

TEST_CASE("TEAM-REF the team references are hashed once one exists and saved (obfme:ScriptEngine version 11, S-7771): a load gives the other game the "
		  "same references, hash and bytes; a team id the game never issued is refused")
{
	TeamRefGame a, b;
	auto section = [](const GameLogic &logic) {
		std::vector<GameLogic::StateHashSection> sections;
		logic.computeStateHashBreakdown(sections, nullptr);
		for (const GameLogic::StateHashSection &s : sections)
		{
			if (s.name == "script engine")
			{
				return s.value;
			}
		}
		FAIL("no state hash section 'script engine'");
		return 0u;
	};
	auto bytes = [](GameLogic &logic) {
		std::vector<std::uint8_t> stream;
		logic.gameState().saveBlocks({ "obfme:ScriptEngine" }, stream);
		return stream;
	};
	CHECK(section(*a.g.lw.logic) == section(*b.g.lw.logic));
	a.run("raise", a.raiders1);
	a.run("raiseBob", a.alice); // re-points the entry to Bob's team
	a.run("raiseQualified", a.alice);
	REQUIRE(a.g.engine().teamReferences().size() == 2u);
	CHECK(section(*a.g.lw.logic) != section(*b.g.lw.logic));
	const std::vector<std::uint8_t> good = bytes(*a.g.lw.logic);

	b.g.lw.logic->gameState().loadBlocks({ "obfme:ScriptEngine" }, good);
	CHECK(b.g.engine().teamReferences() == a.g.engine().teamReferences());
	CHECK(section(*b.g.lw.logic) == section(*a.g.lw.logic));
	CHECK(b.lookup("Alice/TEAM_UNDER_ALERT") == b.bob);
	CHECK(bytes(*b.g.lw.logic) == good);

	// the id after the key "Alice" / "TEAM_UNDER_ALERT": 0 and an id past the factory's counter are refused, naming the reference
	const std::vector<std::uint8_t> key{ 5, 'A', 'l', 'i', 'c', 'e', 16, 'T', 'E', 'A', 'M', '_', 'U', 'N', 'D', 'E', 'R', '_', 'A', 'L', 'E', 'R', 'T' };
	const auto at = std::search(good.begin(), good.end(), key.begin(), key.end());
	REQUIRE(at != good.end());
	const size_t id = (size_t)(at - good.begin()) + key.size();
	CHECK(good[id] == (std::uint8_t)a.bob->getID());
	auto refused = [&](std::uint32_t value) {
		TeamRefGame c;
		std::vector<std::uint8_t> bad = good;
		for (int i = 0; i < 4; ++i)
		{
			bad[id + (size_t)i] = (std::uint8_t)(value >> (8 * i));
		}
		try
		{
			c.g.lw.logic->gameState().loadBlocks({ "obfme:ScriptEngine" }, bad);
		}
		catch (const XferException &e)
		{
			CHECK(c.g.engine().teamReferences().empty());
			return std::string(e.what());
		}
		return std::string("(loaded)");
	};
	CHECK(refused(0) == "block 'obfme:ScriptEngine': script engine: the team reference 'Alice/TEAM_UNDER_ALERT' names the team 0, which this game never made");
	const std::uint32_t past = a.g.lw.players.teams().nextTeamID();
	CHECK(refused(past) == "block 'obfme:ScriptEngine': script engine: the team reference 'Alice/TEAM_UNDER_ALERT' names the team " + std::to_string(past) +
		", which this game never made");
	CHECK(refused(a.bob->getID()) == "(loaded)");
}

// ---- CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION (RW 0x7CB391 -> RW 0x7C8657(team, unit, 1)) -------------------------------------------------------------------

namespace
{

// a flat height map (100 x 100 cells) whose TerrainLogic holds the waypoints a test names (TerrainLogic::addWaypoint snaps z to the ground: 0)
WorldHeightMap flatReinforcementMap()
{
	const int n = 101;
	WorldHeightMap m;
	m.m_width = n;
	m.m_height = n;
	m.m_borderSize = 0;
	m.m_dataSize = n * n;
	m.m_data.assign((size_t)n * n, 0);
	m.m_hasBlendTileData = true;
	m.m_tileNdxes.assign((size_t)n * n, 0);
	m.m_blendTileNdxes.assign((size_t)n * n, 0);
	m.m_extraBlendTileNdxes.assign((size_t)n * n, 0);
	m.m_cliffInfoNdxes.assign((size_t)n * n, 0);
	m.m_planeStride = (n + 7) / 8;
	m.m_blendedTiles.assign(1, TBlendTileInfo());
	m.m_cliffInfo.assign(1, TCliffInfo());
	m.m_boundaries = { { n, n } };
	return m;
}

MapObject reinforcementWaypoint(int id, const char *name, float x, float y)
{
	MapObject a;
	a.m_objectName = "*Waypoints/Waypoint";
	a.m_location = { x, y, 0.0f };
	a.m_properties.setInt("waypointID", id);
	a.m_properties.setAsciiString("waypointName", name);
	a.m_isWaypoint = true;
	return a;
}

// LiveGame's creation host (LiveGame.cpp): newObject on the team, z = the ground height, the angle, the position, the pathfinder's map
struct ReinforcementHost : ScriptEngineHost
{
	GameLogic &logic;
	AIWorld *ai;
	ReinforcementHost(GameLogic &l, AIWorld *a) : logic(l), ai(a) {}
	Object *createObject(const ThingTemplate &tt, Team &team, const Coord3D &pos, float angle) override
	{
		Object *o = logic.newObject(&tt, &team, ObjectStatusMaskType{});
		if (o)
		{
			Coord3D p = pos;
			p.z = logic.getGroundHeight(p.x, p.y);
			o->setOrientation(angle);
			o->setPosition(&p);
			if (ai)
			{
				ai->addObjectToPathfindMap(*o);
			}
		}
		return o;
	}
};

// Walker (an AI, a bounding circle of 8) and Block (a STRUCTURE, an 80 x 80 box) are MoveTestUtil's; Crate has no AI
const char kReinforcementObjects[] = "Object Crate\n"
									 "  KindOf = SELECTABLE\n"
									 "  Geometry = CYLINDER\n"
									 "  GeometryMajorRadius = 8\n"
									 "  GeometryMinorRadius = 8\n"
									 "  GeometryHeight = 10\n"
									 "End\n";

struct Reinforcements
{
	movetest::MoveWorld w{ 100, 100, kReinforcementObjects };
	WorldHeightMap heights = flatReinforcementMap();
	TerrainLogic terrain;
	ReinforcementHost host{ *w.logic, w.ai.get() };
	ScriptList list;
	Object *block = nullptr;
	Object *walker = nullptr;
	Reinforcements()
	{
		MapChunks chunks;
		chunks.objects = { reinforcementWaypoint(1, "AtBlock", 500.0f, 500.0f), reinforcementWaypoint(2, "Elsewhere", 200.0f, 200.0f) };
		std::vector<std::string> problems;
		terrain.init(heights, chunks, &problems);
		REQUIRE(problems.empty());
		w.logic->setTerrain(&terrain);
		block = w.spawn("Block", 500.0f, 500.0f);
		walker = w.spawn("Walker", 300.0f, 700.0f);
		REQUIRE(block->isKindOfName("STRUCTURE"));
		REQUIRE_FALSE(walker->isKindOfName("STRUCTURE"));
		w.buildMap(); // the Block's footprint enters the grid
		ScriptEngine::SideScripts side;
		side.sideName = "";
		side.lists.push_back(&list);
		engine().newGame({ side }, nullptr, nullptr, false);
		block->setName("Base"); // after newGame, which clears the named cache
		walker->setName("Spot");
		engine().setHost(&host);
	}
	~Reinforcements()
	{
		engine().setHost(nullptr);
		w.logic->setTerrain(nullptr);
	}
	ScriptEngine &engine() { return w.logic->scriptEngine(); }
	// a team template like a map's Teams entry (the dict keys of RW 0x7A2D1C) owned by Alice: (unit type, MaxCount) per entry
	TeamPrototype *proto(const char *name, std::vector<std::pair<const char *, int>> entries, const char *origin = nullptr)
	{
		Dict d;
		d.setAsciiString("teamName", name);
		d.setAsciiString("teamOwner", "Alice");
		d.setBool("teamIsSingleton", false);
		for (size_t i = 0; i < entries.size(); ++i)
		{
			d.setAsciiString("teamUnitType" + std::to_string(i + 1), entries[i].first);
			d.setInt("teamUnitMaxCount" + std::to_string(i + 1), entries[i].second);
		}
		if (origin)
		{
			d.setAsciiString("teamReinforcementOrigin", origin);
		}
		TeamPrototype *p = w.players.teams().initTeam(name, w.players.findPlayerWithName("Alice"), false, &d);
		REQUIRE(p != nullptr);
		return p;
	}
	void atUnit(const char *team, const char *unit) { ScriptActions::execute(engine(), act("CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION", { sp(3, team), sp(14, unit) })); }
	void atWaypoint(const char *team, const char *wp) { ScriptActions::execute(engine(), act("CREATE_REINFORCEMENT_TEAM", { sp(3, team), sp(7, wp) })); }
	std::vector<Object *> members(TeamPrototype *p)
	{
		REQUIRE(p->teams().size() == 1u);
		return ScriptConditions::members(*p->teams().back());
	}
	unsigned long long notes(const std::string &text) const
	{
		const auto &n = w.logic->scriptEngine().stats().notes;
		const auto it = n.find(text);
		return it == n.end() ? 0 : it->second;
	}
	int objectCount(const char *tmpl) const
	{
		int n = 0;
		for (Object *o = w.logic->getFirstObject(); o; o = o->getNextObject())
		{
			n += o->getTemplate()->getName() == tmpl;
		}
		return n;
	}
};

void checkAt(const Object *o, float x, float y)
{
	CHECK(o->getPosition()->x == x);
	CHECK(o->getPosition()->y == y);
	CHECK(o->getPosition()->z == 0.0f);
}

// the pathfinder's cell under (x, y) is the Block's footprint
bool inFootprint(movetest::MoveWorld &w, float x, float y)
{
	PathfindCell *c = w.ai->pathfinder().getCell(LAYER_GROUND, (int)(x / 10.0f), (int)(y / 10.0f));
	return c && c->getType() == PathfindCell::CELL_OBSTACLE;
}

} // namespace

TEST_CASE("script2 CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION (RW 0x7CB391 -> RW 0x7C8657 atUnit 1): the team's units in rows from the named unit's position, "
		  "a unit that is no STRUCTURE adjusts nothing")
{
	Reinforcements f;
	// rows (RW 0x7C8896 .. 0x7C8961): x = 300 + 8 * k * 2.25, y = 700; the next entry 2 * 8 further; an unknown template (RW 0x7C884B) makes nothing
	// and keeps the y; MaxCount 0 is no entry (RW 0x7A2DD1)
	TeamPrototype *p = f.proto("Reinf", { { "Walker", 3 }, { "Walker", 1 }, { "NoSuchThing", 2 }, { "Crate", 0 }, { "Walker", 1 } });
	f.atUnit("Alice/Reinf", "Spot");
	CHECK(f.engine().stats().unportedActions.count("CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION") == 0);
	const std::vector<Object *> m = f.members(p);
	REQUIRE(m.size() == 5u);
	checkAt(m[0], 300.0f, 700.0f);
	checkAt(m[1], 318.0f, 700.0f);
	checkAt(m[2], 336.0f, 700.0f);
	checkAt(m[3], 300.0f, 716.0f);
	checkAt(m[4], 300.0f, 732.0f);
	for (const Object *o : m)
	{
		CHECK(o->getTemplate()->getName() == "Walker");
		CHECK(o->getControllingPlayer() == f.w.players.findPlayerWithName("Alice"));
		CHECK(o->getOrientation() == 0.0f); // RW 0x70C31E(0)
	}
	CHECK(p->teams().back()->isActive()); // RW 0x7C8D0A
	CHECK(f.objectCount("Crate") == 0);
}

TEST_CASE("script2 CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION at a STRUCTURE (RW 0x7C86C0, template + 0x108 bit 7): each AI unit's point is adjusted "
		  "(RW 0x6FE456) and its goal reserved (RW 0x68B3AB) before the placement; the adjusted y runs on")
{
	Reinforcements f;
	TeamPrototype *p = f.proto("Reinf", { { "Walker", 3 }, { "Walker", 2 } });
	// the named unit through a script reference, as the AI libraries name the castle (NAMED_BASE_UNPACK_FREE ... AI_BASE, RW 0x608397)
	f.engine().setReference("AI_BASE", *f.block);
	f.atUnit("Alice/Reinf", "AI_BASE");
	const std::vector<Object *> m = f.members(p);
	REQUIRE(m.size() == 5u);

	// the same sequence replayed in a twin world from RW 0x7C8851 .. 0x7C8961: per object made at (500 + 18 k, y, z), adjustDestination(object, its
	// locomotor info, &point, null) (RW 0x7C88CD), updateGoal at the point (RW 0x7C88D8), z = the ground height (RW 0x7C88F5), the placement
	// (RW 0x7C8901); y and z carry over to the next object; z restarts at the spawn's at each entry (RW 0x7C883E), y advances 2 * 8 after a row
	Reinforcements t;
	Pathfinder &pf = t.w.ai->pathfinder();
	Coord3D cur = *t.block->getPosition();
	std::vector<Coord3D> want;
	for (int count : { 3, 2 })
	{
		cur.z = t.block->getPosition()->z;
		for (int k = 0; k < count; ++k)
		{
			cur.x = 500.0f + 18.0f * (float)k;
			Object *o = t.host.createObject(*t.w.logic->things().findTemplate("Walker"), *t.w.teamOf("Alice"), cur, 0.0f);
			REQUIRE(o != nullptr);
			AIUpdateInterface *ai = o->getAIUpdateInterface();
			pf.adjustDestination(ai->adapter(), ai->locomotorInfo(), &cur, nullptr);
			pf.updateGoal(ai->pathfindObject(), &cur, pf.getLayerAt(ai->pathfindObject(), cur));
			cur.z = t.w.logic->getGroundHeight(cur.x, cur.y);
			o->setPosition(&cur);
			want.push_back(cur);
		}
		cur.y = cur.y + 16.0f;
	}
	for (size_t i = 0; i < m.size(); ++i)
	{
		INFO("member " << i << " at " << m[i]->getPosition()->x << ", " << m[i]->getPosition()->y);
		CHECK(m[i]->getPosition()->x == want[i].x);
		CHECK(m[i]->getPosition()->y == want[i].y);
		CHECK(m[i]->getPosition()->z == want[i].z);
		CHECK_FALSE(inFootprint(f.w, m[i]->getPosition()->x, m[i]->getPosition()->y)); // the points were inside the Block's footprint
	}
	CHECK(inFootprint(f.w, 500.0f, 500.0f));
	CHECK(inFootprint(f.w, 536.0f, 500.0f));
	// the first unit is not left at the Block's centre, and the second row starts 16 beyond the y the first row's last adjustment left
	CHECK_FALSE((m[0]->getPosition()->x == 500.0f && m[0]->getPosition()->y == 500.0f));
	CHECK(want[3].y != 516.0f);
}

TEST_CASE("script2 CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION early-outs (RW 0x7C86AE / 0x7C86F4) and the adjustment's gates (RW 0x7C888B / 0x7C88A9 / 0x7C88B4)")
{
	SUBCASE("no unit of that name: nothing, no team (RW 0x7C86AE)")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 2 } });
		f.atUnit("Alice/Reinf", "Nobody");
		CHECK(p->teams().empty());
		CHECK(f.objectCount("Walker") == 1); // Spot
	}
	SUBCASE("a unit that is gone (the reference's object destroyed): nothing")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 2 } });
		f.engine().setReference("Gone", *f.walker);
		f.w.logic->destroyObject(f.walker);
		f.w.frames(1);
		f.atUnit("Alice/Reinf", "Gone");
		CHECK(p->teams().empty());
		CHECK(f.objectCount("Walker") == 0);
	}
	SUBCASE("no team of that name: nothing (RW 0x7C86F4)")
	{
		Reinforcements f;
		f.atUnit("Alice/NoSuchTeam", "Spot");
		CHECK(f.objectCount("Walker") == 1);
	}
	SUBCASE("without a creation host: the port's note, no team")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 2 } });
		f.engine().setHost(nullptr);
		f.atUnit("Alice/Reinf", "Spot");
		CHECK(p->teams().empty());
		CHECK(f.notes("[S-1186] CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION: no object creation host / AI world") == 1u);
	}
	SUBCASE("a member without an AI (+ 0x260 null, RW 0x7C88B4) is placed unadjusted at a STRUCTURE")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Crate", 3 } });
		f.atUnit("Alice/Reinf", "Base");
		const std::vector<Object *> m = f.members(p);
		REQUIRE(m.size() == 3u);
		checkAt(m[0], 500.0f, 500.0f);
		checkAt(m[1], 518.0f, 500.0f);
		checkAt(m[2], 536.0f, 500.0f);
	}
	SUBCASE("a reinforcement origin elsewhere (RW 0x7C873D .. 0x7C875B: x or y unequal) turns the adjustment off; the origin itself is S-1186")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 3 } }, "Elsewhere");
		f.atUnit("Alice/Reinf", "Base");
		const std::vector<Object *> m = f.members(p);
		REQUIRE(m.size() == 3u);
		checkAt(m[0], 500.0f, 500.0f);
		checkAt(m[1], 518.0f, 500.0f);
		checkAt(m[2], 536.0f, 500.0f);
		CHECK(f.notes("[S-1186] CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION: a team with a reinforcement origin (the units start at the destination)") == 1u);
	}
	SUBCASE("an origin at the unit's x and y is no origin elsewhere: the points are adjusted")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 3 } }, "AtBlock");
		f.atUnit("Alice/Reinf", "Base");
		const std::vector<Object *> m = f.members(p);
		REQUIRE(m.size() == 3u);
		for (const Object *o : m)
		{
			CHECK_FALSE(inFootprint(f.w, o->getPosition()->x, o->getPosition()->y));
		}
		CHECK(f.notes("[S-1186] CREATE_REINFORCEMENT_TEAM_AT_UNIT_POSITION: a team with a reinforcement origin (the units start at the destination)") == 0u);
	}
	SUBCASE("CREATE_REINFORCEMENT_TEAM (RW 0x7CB374, atUnit 0) at a waypoint on the STRUCTURE never adjusts")
	{
		Reinforcements f;
		TeamPrototype *p = f.proto("Reinf", { { "Walker", 3 } });
		f.atWaypoint("Alice/Reinf", "AtBlock");
		const std::vector<Object *> m = f.members(p);
		REQUIRE(m.size() == 3u);
		checkAt(m[0], 500.0f, 500.0f);
		checkAt(m[1], 518.0f, 500.0f);
		checkAt(m[2], 536.0f, 500.0f);
	}
}

namespace
{
struct FlashHooks : ObjectClientHooks
{
	std::vector<std::tuple<ObjectID, int, std::uint32_t>> calls;
	void objectCreated(Object &) override {}
	void objectDestroyed(Object &) override {}
	void flashDrawable(Object &obj, int count, std::uint32_t color) override { calls.emplace_back(obj.getID(), count, color); }
};
} // namespace

TEST_CASE("script2 NAMED_FLASH_WHITE (case 246, RW 0x7CC5E3 -> RW 0x7BC013): a client request with retail's flash count and white, no logic state")
{
	Fixture f;
	ScriptEngine &engine = f.g.engine();
	FlashHooks hooks;
	ObjectClientHooks *const hooksBefore = f.g.lw.logic->clientHooks();
	f.g.lw.logic->setClientHooks(&hooks);
	const std::uint32_t before = f.g.lw.logic->computeStateHash();
	auto flash = [&](const char *unit, int seconds) {
		engine.executeAction(act("NAMED_FLASH_WHITE", { sp(14, unit), ip(0, seconds) }));
		std::vector<ScriptClientRequest> r = engine.takeClientRequests();
		REQUIRE(r.size() == 1);
		CHECK(r[0].action == "NAMED_FLASH_WHITE");
		return r[0];
	};
	// the census' values (10, 8 and 5 seconds in three campaign maps): (5 * seconds) / 15 flashes (RW 0x7BC03E .. 0x7BC049), RGBColor (1, 1, 1)'s
	// getAsInt 0x00FFFFFF (RW 0x4049C3, no alpha), on the named unit
	const int seconds[] = { 10, 8, 5, 3, 1, 2 };
	const int counts[] = { 3, 2, 1, 1, 0, 0 }; // a 0 is stored too (RW 0x7BC068: it ends a running flash)
	for (size_t i = 0; i < 6; ++i)
	{
		const ScriptClientRequest r = flash("U", seconds[i]);
		CHECK(r.objectId == f.u->getID());
		CHECK(r.hasFlash);
		CHECK(r.flashCount == counts[i]);
		REQUIRE(hooks.calls.size() == i + 1);
		CHECK(hooks.calls.back() == std::make_tuple(f.u->getID(), counts[i], 0x00FFFFFFu)); // the drawable is told in the same frame
	}
	// seconds <= 0 (RW 0x7BC03C, signed) and an unknown unit (RW 0x7BC027): retail writes nothing
	CHECK_FALSE(flash("U", 0).hasFlash);
	CHECK_FALSE(flash("U", -3).hasFlash);
	const ScriptClientRequest none = flash("Nobody", 10);
	CHECK_FALSE(none.hasFlash);
	CHECK(none.objectId == 0);
	CHECK(hooks.calls.size() == 6);
	// the 32-bit imul wraps before the idiv, which truncates toward zero: 5 * 0x1999999A = 0x80000002 (negative), stored as is
	CHECK(flash("U", 0x1999999A).flashCount == -143165576);
	CHECK(flash("U", 0x33333334).flashCount == 0);         // 5 * s = 0x100000004 -> 4
	CHECK(flash("U", 0x7FFFFFFF).flashCount == 143165576); // 0x7FFFFFFB / 15
	// a client request (S-1182), not an unported action; nothing in the logic's hash changed
	CHECK(engine.stats().unportedActions.count("NAMED_FLASH_WHITE") == 0);
	CHECK(engine.stats().clientRequests.at("NAMED_FLASH_WHITE") == 12);
	CHECK(f.g.lw.logic->computeStateHash() == before);
	f.g.lw.logic->setClientHooks(hooksBefore);
}

TEST_CASE("script2 NAMED_FLASH, TEAM_FLASH and TEAM_FLASH_WHITE (cases 80 / 81 / 247, RW 0x7BC013, 0x7C09E3): the indicator colour, every member of the team")
{
	Fixture f;
	ScriptEngine &engine = f.g.engine();
	Player *alice = f.g.lw.players.findPlayerWithName("Alice");
	Player *bob = f.g.lw.players.findPlayerWithName("Bob");
	REQUIRE(alice);
	REQUIRE(bob);
	alice->setPlayerColor(0xFF204060u);
	bob->setPlayerColor(0xFF0000A0u);
	Object *second = f.g.lw.make("Unit", f.g.lw.teamOf("Alice"));
	REQUIRE(second);
	FlashHooks hooks;
	ObjectClientHooks *const hooksBefore = f.g.lw.logic->clientHooks();
	f.g.lw.logic->setClientHooks(&hooks);
	const std::uint32_t before = f.g.lw.logic->computeStateHash();
	auto flash = [&](const char *action, int type, const char *whom, int seconds) {
		hooks.calls.clear();
		engine.executeAction(act(action, { sp(type, whom), ip(0, seconds) }));
		std::vector<ScriptClientRequest> r = engine.takeClientRequests();
		REQUIRE(r.size() == 1);
		return r[0];
	};
	ScriptClientRequest r = flash("NAMED_FLASH", 14, "U", 10);
	CHECK(r.hasFlash);
	CHECK(r.flashCount == 3);
	REQUIRE(hooks.calls.size() == 1);
	CHECK(hooks.calls[0] == std::make_tuple(f.u->getID(), 3, 0xFF204060u));
	CHECK_FALSE(flash("NAMED_FLASH", 14, "U", 0).hasFlash);
	CHECK_FALSE(flash("NAMED_FLASH", 14, "Nobody", 10).hasFlash);

	const auto told = [&](int count, std::uint32_t color) {
		std::set<ObjectID> ids;
		for (const auto &[id, n, shown] : hooks.calls)
		{
			ids.insert(id);
			CHECK(n == count);
			CHECK(shown == color);
		}
		CHECK(hooks.calls.size() == 2);
		CHECK(ids == std::set<ObjectID>{ f.u->getID(), second->getID() });
	};
	r = flash("TEAM_FLASH", 3, "Alice/teamAlice", 5);
	CHECK(r.flashCount == 1);
	told(1, 0xFF204060u);
	r = flash("TEAM_FLASH_WHITE", 3, "Alice/teamAlice", 10);
	CHECK(r.flashCount == 3);
	told(3, 0x00FFFFFFu);
	// unlike the named form there is no test for seconds > 0 (RW 0x7C0A40): the 0 is stored and ends a running flash
	r = flash("TEAM_FLASH", 3, "Alice/teamAlice", 0);
	CHECK(r.hasFlash);
	CHECK(r.flashCount == 0);
	told(0, 0xFF204060u);
	// a team without a unit (RW 0x7C0A16) and an unknown one (RW 0x7C0A0B): nothing
	CHECK_FALSE(flash("TEAM_FLASH", 3, "Bob/teamBob", 5).hasFlash);
	CHECK_FALSE(flash("TEAM_FLASH", 3, "Alice/teamNobody", 5).hasFlash);
	CHECK(hooks.calls.empty());
	CHECK(engine.stats().unportedActions.count("TEAM_FLASH_WHITE") == 0);
	CHECK(f.g.lw.logic->computeStateHash() == before);
	f.g.lw.logic->setClientHooks(hooksBefore);
}
