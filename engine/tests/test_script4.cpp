// OpenBFME unit tests: the map script engine, lane SCRIPT-4: the guard / idle / stand-ground orders, the sequential timer, the team moves to the nearest
// object, recruiting, the timed model condition and the conditions ported with them. GPL-3.0.
//
// Expected values follow the RotWK functions cited at each check (ScriptActionsOrders.cpp, AIGuardCommands.cpp, ScriptConditions.cpp), never the
// engine's own output.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "LogicTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/RandomValue.h"
#include "Common/Team.h"
#include "GameClient/ControlBarCommands.h"
#include "GameClient/MapChunks.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/AI/AIGuard.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Module/UpgradeModuleClasses.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptActions.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"
#include "GameLogic/SpellStores.h"

#include <cmath>
#include <string>
#include <vector>

using namespace scripttest;

namespace
{

void startEngine(GameLogic &logic)
{
	logic.partition().setRegion(0.0f, 0.0f, 1000.0f, 1000.0f); // the map's extent (RW 0x62FCCD), as LiveGame sets it: the closest-object searches walk it
	ScriptEngine::SideScripts side;
	side.sideName = "";
	static ScriptList empty;
	side.lists.push_back(&empty);
	logic.scriptEngine().newGame({ side }, nullptr, nullptr, false);
}

void run(ScriptEngine &e, const ScriptActionRec &a)
{
	ScriptActions::execute(e, a);
}

bool eval(ScriptEngine &e, const ScriptCondition &c)
{
	return ScriptConditions::evaluate(e, c);
}

std::string qual(Team *t)
{
	return t->getControllingPlayer()->getPlayerName() + "/" + t->getName();
}

int statusBit(const char *name)
{
	return ObjectTemplateInfoBuilder::objectStatusIndex(name);
}

int modelBit(const char *name)
{
	for (int i = 0; TheModelConditionNames[i]; ++i)
	{
		if (std::string(TheModelConditionNames[i]) == name)
		{
			return i;
		}
	}
	return -1;
}

MapObject waypoint(int id, const char *name, float x, float y)
{
	MapObject a;
	a.m_objectName = "*Waypoints/Waypoint";
	a.m_location = { x, y, 0.0f };
	a.m_properties.setInt("waypointID", id);
	a.m_properties.setAsciiString("waypointName", name);
	a.m_isWaypoint = true;
	return a;
}

WorldHeightMap flatMap(int w, int h)
{
	WorldHeightMap m;
	m.m_width = w;
	m.m_height = h;
	m.m_borderSize = 0;
	m.m_dataSize = w * h;
	m.m_data.assign((size_t)w * h, 0);
	m.m_hasBlendTileData = true;
	m.m_tileNdxes.assign((size_t)w * h, 0);
	m.m_blendTileNdxes.assign((size_t)w * h, 0);
	m.m_extraBlendTileNdxes.assign((size_t)w * h, 0);
	m.m_cliffInfoNdxes.assign((size_t)w * h, 0);
	m.m_planeStride = (w + 7) / 8;
	m.m_blendedTiles.assign(1, TBlendTileInfo());
	m.m_cliffInfo.assign(1, TCliffInfo());
	m.m_boundaries = { { w, h } };
	return m;
}

// a combat world with one waypoint "Post" at (600, 300)
struct WaypointWorld
{
	combattest::CombatWorld w;
	WorldHeightMap map = flatMap(101, 101);
	MapChunks chunks;
	TerrainLogic terrain;
	WaypointWorld()
	{
		chunks.objects = { waypoint(1, "Post", 600.0f, 300.0f) };
		std::vector<std::string> problems;
		terrain.init(map, chunks, &problems);
		REQUIRE(problems.empty());
		w.logic->setTerrain(&terrain);
		startEngine(*w.logic);
	}
	~WaypointWorld() { w.logic->setTerrain(nullptr); }
};

// a sequential record of the team (or unit) on the engine's list, as UNIT_ / TEAM_EXECUTE_SEQUENTIAL_SCRIPT appends one (RW 0x606FDA)
void appendRecord(ScriptEngine &e, const Script &s, std::uint32_t team, ObjectID object)
{
	ScriptEngine::SequentialScript r;
	r.team = team;
	r.object = object;
	r.scriptName = s.name;
	r.script = &s;
	e.appendSequentialScript(r);
}

} // namespace

TEST_CASE("script4 TEAM_IDLE_FOR_SECONDS / TEAM_GUARD_FOR_SECONDS (jump table RW 0x7CF857: both -> RW 0x7C1704): the team's group idles, and the first "
		  "chain head of the team waits n * 5 frames (RW 0x60396C, imul by RW 0xD9F608); the GUARD form idles too")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *a = w.unit("Swordsman", 'A', 100.0f, 100.0f);
	Object *b = w.unit("Swordsman", 'A', 160.0f, 100.0f);
	Team *t = w.teamA();
	auto seq = script("Seq", { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) });
	appendRecord(e, *seq, t->getID(), INVALID_ID);
	appendRecord(e, *seq, t->getID(), INVALID_ID); // the same team: appended to the first chain (only its head is timed)
	REQUIRE(e.sequentialScripts().size() == 1);
	REQUIRE(e.sequentialScripts()[0].size() == 2);
	for (Object *o : { a, b })
	{
		o->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_SCRIPT);
	}
	run(e, act("TEAM_GUARD_FOR_SECONDS", { sp(3, qual(t)), ip(0, 3) }));
	CHECK(e.sequentialScripts()[0][0].framesToWait == 15); // 3 s * 5
	CHECK(e.sequentialScripts()[0][1].framesToWait == -1);
	for (Object *o : { a, b })
	{
		CHECK(o->getAIUpdateInterface()->currentStateId() == (unsigned)AI_IDLE); // groupIdle (RW 0x771F49), not the guard state
	}
	run(e, act("TEAM_IDLE_FOR_FRAMECOUNT", { sp(3, qual(t)), ip(0, 7) }));
	CHECK(e.sequentialScripts()[0][0].framesToWait == 7);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 UNIT_GUARD_FOR_FRAMECOUNT / NAMED_GUARD / TEAM_GUARD (RW 0x7C9D7D / 0x7C9306 / 0x7C9367 -> aiGuardPosition RW 0x771790 -> RW 0x6649C6): "
		  "state 16 at the unit's own spot in mode 0; the unit's chain head waits the frames")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *g = w.unit("Swordsman", 'A', 200.0f, 220.0f);
	g->setName("Guard");
	auto seq = script("Seq", { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, "c") }) });
	appendRecord(e, *seq, 0, g->getID());
	run(e, act("UNIT_GUARD_FOR_FRAMECOUNT", { sp(14, "Guard"), ip(0, 12) }));
	AIUpdateInterface *ai = g->getAIUpdateInterface();
	CHECK(ai->currentStateId() == (unsigned)AI_GUARD);
	CHECK(ai->guardLocation().x == 200.0f);
	CHECK(ai->guardLocation().y == 220.0f);
	CHECK(ai->guardMode() == 0);
	CHECK(ai->lastCommandSource() == CMD_FROM_SCRIPT);
	CHECK(e.sequentialScripts()[0][0].framesToWait == 12);

	Object *m1 = w.unit("Swordsman", 'A', 300.0f, 400.0f);
	Object *m2 = w.unit("Swordsman", 'A', 340.0f, 400.0f);
	m2->setStatus((unsigned)statusBit("UNDER_CONSTRUCTION"), true); // RW 0x7C9367 skips status 2
	m1->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 900.0f, 900.0f, 0.0f }, CMD_FROM_SCRIPT);
	m2->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 900.0f, 900.0f, 0.0f }, CMD_FROM_SCRIPT);
	run(e, act("TEAM_GUARD", { sp(3, qual(w.teamA())) }));
	CHECK(m1->getAIUpdateInterface()->currentStateId() == (unsigned)AI_GUARD);
	CHECK(m1->getAIUpdateInterface()->guardLocation().x == 300.0f);
	CHECK(m2->getAIUpdateInterface()->currentStateId() != (unsigned)AI_GUARD);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 UNIT_GUARD_POSITION / TEAM_GUARD_POSITION (RW 0x7C9400 / 0x7C01B1 -> group RW 0x7726F5): the guard location is the waypoint; a horde "
		  "member is refused (RW 0x6649D7: status 0x26)")
{
	WaypointWorld p;
	ScriptEngine &e = p.w.logic->scriptEngine();
	Object *u = p.w.unit("Swordsman", 'A', 100.0f, 100.0f);
	u->setName("U");
	run(e, act("UNIT_GUARD_POSITION", { sp(14, "U"), sp(7, "Post") }));
	CHECK(u->getAIUpdateInterface()->currentStateId() == (unsigned)AI_GUARD);
	CHECK(u->getAIUpdateInterface()->guardLocation().x == 600.0f);
	CHECK(u->getAIUpdateInterface()->guardLocation().y == 300.0f);
	Object *h = p.w.unit("SwordHorde", 'B', 500.0f, 700.0f);
	p.w.frames(2);
	run(e, act("TEAM_GUARD_POSITION", { sp(3, qual(p.w.teamB())), sp(7, "Post") }));
	CHECK(h->getAIUpdateInterface()->currentStateId() == (unsigned)AI_GUARD); // the horde object itself (no HORDE_MEMBER status)
	CHECK(h->getAIUpdateInterface()->guardLocation().x == 600.0f);
	const ContainModuleInterface::ContainedItemsList *items = h->getContain()->getContainedItemsList();
	REQUIRE(items);
	REQUIRE(!items->empty());
	AIUpdateInterface *memberAi = items->front()->getAIUpdateInterface();
	REQUIRE(memberAi);
	CHECK(memberAi->aiGuardPosition(Coord3D{ 1.0f, 2.0f, 0.0f }, 0, CMD_FROM_SCRIPT) == false); // RW 0x6649D7: a HORDE_MEMBER is refused
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 TEAM_STAND_GROUND (RW 0x7C6C2B): STAND_GROUND (status 0x44) on every member and, for a horde, on each member of its list; false clears it")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *h = w.unit("SwordHorde", 'B', 500.0f, 500.0f);
	Object *s = w.unit("Swordsman", 'B', 300.0f, 300.0f);
	w.frames(2);
	const int sg = statusBit("STAND_GROUND");
	const ContainModuleInterface::ContainedItemsList *items = h->getContain()->getContainedItemsList();
	REQUIRE(items);
	REQUIRE(items->size() == 6u); // InitialPayload = Swordsman 6
	run(e, act("TEAM_STAND_GROUND", { sp(3, qual(w.teamB())), ip(8, 1) }));
	CHECK(h->testStatus((unsigned)sg));
	CHECK(s->testStatus((unsigned)sg));
	int members = 0;
	for (Object *m : *items)
	{
		members += m->testStatus((unsigned)sg) ? 1 : 0;
	}
	CHECK(members == 6);
	run(e, act("TEAM_STAND_GROUND", { sp(3, qual(w.teamB())), ip(8, 0) }));
	CHECK(!h->testStatus((unsigned)sg));
	CHECK(!items->front()->testStatus((unsigned)sg));
}

TEST_CASE("script4 TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE (RW 0x7C30F7) has no owner filter; _OWNED_BY_PLAYER (RW 0x7C31FF) only the player's objects: the "
		  "team's group moves to the one nearest its centre")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *mover = w.unit("Swordsman", 'A', 500.0f, 500.0f);
	Object *own = w.unit("Dummy", 'A', 560.0f, 500.0f);   // Alice's, 60 away
	Object *enemy = w.unit("Dummy", 'B', 500.0f, 700.0f); // Bob's, 200 away
	(void)own;
	(void)enemy;
	TeamFactory &teams = w.logic->players().teams();
	Team *t = teams.createTeam(teams.initTeam("Movers", w.playerOf('A'), true), true);
	REQUIRE(t);
	mover->setTeam(t);
	w.frames(2); // the partition registers the new objects on a frame
	// the team's centre is the mover's spot (500, 500): Alice's own dummy (60 away) is the nearest Dummy of any owner
	run(e, act("TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE", { sp(3, qual(t)), sp(61, "Dummy") }));
	w.frames(60);
	const float toOwn = std::fabs(mover->getPosition()->x - 560.0f) + std::fabs(mover->getPosition()->y - 500.0f);
	CHECK(toOwn < 30.0f); // tolerance: the move ends at the dummy's spot within the arrival distance and the units' radii
	run(e, act("TEAM_MOVE_TO_NEAREST_OBJECT_OF_TYPE_OWNED_BY_PLAYER", { sp(3, qual(t)), sp(61, "Dummy"), sp(11, "Bob") }));
	w.frames(150);
	const float toEnemy = std::fabs(mover->getPosition()->x - 500.0f) + std::fabs(mover->getPosition()->y - 700.0f);
	CHECK(toEnemy < 40.0f); // tolerance: as above
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 TEAM_RECRUIT_UNITS_FROM_TEAM (RW 0x7C2C7A -> Team RW 0x7A449F): up to the count, the source prototype's members nearest the "
		  "destination's live centre by the squared 2D distance join it; a tie goes to the later candidate; the destination is made when missing")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Player *alice = w.playerOf('A');
	TeamFactory &teams = w.logic->players().teams();
	TeamPrototype *srcProto = teams.initTeam("Src", alice, false);
	TeamPrototype *dstProto = teams.initTeam("Dst", alice, true);
	REQUIRE(srcProto);
	REQUIRE(dstProto);
	Team *src = teams.createTeam(srcProto, true);
	REQUIRE(src);
	Object *anchor = w.unit("Swordsman", 'A', 500.0f, 500.0f);
	Team *dst = teams.createTeam(dstProto, true);
	REQUIRE(dst);
	anchor->setTeam(dst); // the destination's live centre: (500, 500)
	Object *tieFirst = w.unit("Dummy", 'A', 600.0f, 500.0f);  // 100 away
	Object *tieSecond = w.unit("Dummy", 'A', 500.0f, 600.0f); // 100 away, after it in the list
	Object *far = w.unit("Dummy", 'A', 800.0f, 500.0f);
	Object *wrongType = w.unit("Swordsman", 'A', 510.0f, 500.0f);
	for (Object *o : { tieFirst, tieSecond, far, wrongType })
	{
		o->setTeam(src);
	}
	run(e, act("TEAM_RECRUIT_UNITS_FROM_TEAM", { sp(3, qual(dst)), ip(0, 1), sp(61, "Dummy"), sp(3, qual(src)) }));
	CHECK(tieSecond->getTeam() == dst); // RW 0x7A4561: d <= best keeps the later of two equal candidates
	CHECK(tieFirst->getTeam() == src);
	run(e, act("TEAM_RECRUIT_UNITS_FROM_TEAM", { sp(3, qual(dst)), ip(0, 5), sp(61, "Dummy"), sp(3, qual(src)) }));
	CHECK(tieFirst->getTeam() == dst);
	CHECK(far->getTeam() == dst);
	CHECK(wrongType->getTeam() == src); // not of the type
	CHECK(e.stats().unportedActions.empty());
}

namespace
{
// RECRUIT_COMBO_UNITS_FROM_TEAM: parts (plain units; PartA names two BuildVariations), combo templates (COMBO_HORDE + HordeContain SplitHorde, never
// spawned) and PikeHorde, a SwordHorde whose ComboHorde names ArcherHorde
std::string comboPart(const char *name, const char *extra = "")
{
	return std::string("Object ") + name + "\n  KindOf = INFANTRY SELECTABLE\n" + extra +
		   "  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
		   "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\nEnd\n";
}

std::string comboTemplate(const char *name, const char *kindOf, const std::vector<const char *> &splitResults)
{
	std::string s = std::string("Object ") + name + "\n  KindOf = " + kindOf + "\n  Behavior = HordeContain ModuleTag_Contain\n";
	int rank = 1;
	for (const char *r : splitResults)
	{
		s += std::string("    SplitHorde = SplitResult:") + r + " UnitType:Swordsman RankNumber:" + std::to_string(rank++) + "\n";
	}
	return s + "  End\nEnd\n";
}

std::string comboObjects()
{
	std::string s = comboPart("PartA", "  BuildVariations = PartA1 PartA2\n") + comboPart("PartA1") + comboPart("PartA2") + comboPart("PartB") +
					comboPart("PartC") + comboPart("PartD");
	s += comboTemplate("ComboAB", "HORDE COMBO_HORDE", { "PartA", "PartB", "PartC" }); // a third SplitResult is never read
	s += comboTemplate("ComboCD", "HORDE COMBO_HORDE", { "PartC", "PartD" });
	s += comboTemplate("ComboOne", "HORDE COMBO_HORDE", { "PartA" });     // one SplitHorde: nothing
	s += comboTemplate("NotCombo", "HORDE", { "PartA", "PartB" });        // no COMBO_HORDE: nothing
	s += comboTemplate("ComboMissing", "HORDE COMBO_HORDE", { "PartA", "NoSuchPart" });
	s += comboTemplate("SwordArcherCombo", "HORDE COMBO_HORDE", { "SwordHorde", "ArcherHorde" });
	s += comboTemplate("PikeArcherCombo", "HORDE COMBO_HORDE", { "PikeHorde", "ArcherHorde" });
	s += comboTemplate("DummySwordCombo", "HORDE COMBO_HORDE", { "Dummy", "SwordHorde" });
	s += "Object PikeHorde\n"
		 "  KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK\n"
		 "  Geometry = BOX\n  GeometryMajorRadius = 30\n  GeometryMinorRadius = 45\n  GeometryHeight = 20\n"
		 "  Body = ImmortalBody ModuleTag_Body\n    MaxHealth = 1\n  End\n"
		 "  Behavior = HordeAIUpdate ModuleTag_AI\n  End\n"
		 "  Behavior = HordeContain ModuleTag_Contain\n"
		 "    RankInfo = RankNumber:1 UnitType:Swordsman Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
		 "    InitialPayload = Swordsman 3\n"
		 "    ComboHorde = Target:ArcherHorde Result:PikeArcherCombo\n"
		 "  End\n"
		 "  LocomotorSet\n    Locomotor = HordeLoco\n    Condition = SET_NORMAL\n    Speed = 50\n  End\n"
		 "End\n";
	return s;
}

bool hasNotePrefix(ScriptEngine &e, const std::string &prefix)
{
	for (const auto &kv : e.stats().notes)
	{
		if (kv.first.compare(0, prefix.size(), prefix) == 0)
		{
			return true;
		}
	}
	return false;
}

struct ComboWorld
{
	combattest::CombatWorld w;
	ScriptEngine &e;
	Team *src = nullptr;
	Team *dst = nullptr;
	Team *def = nullptr;

	ComboWorld() : w(comboObjects().c_str()), e(w.logic->scriptEngine())
	{
		startEngine(*w.logic);
		Player *alice = w.playerOf('A');
		TeamFactory &teams = w.logic->players().teams();
		src = teams.createTeam(teams.initTeam("ComboSrc", alice, false), true);
		dst = teams.createTeam(teams.initTeam("ComboDst", alice, false), true);
		def = alice->getDefaultTeam();
		REQUIRE(src);
		REQUIRE(dst);
		REQUIRE(def);
		REQUIRE(def != src);
		REQUIRE(def != dst);
	}
	// a unit in the source team, in this order
	Object *add(const char *name, float x)
	{
		Object *o = w.unit(name, 'A', x, 500.0f);
		o->setTeam(src);
		return o;
	}
	void recruit(const std::string &type, int count)
	{
		run(e, act("RECRUIT_COMBO_UNITS_FROM_TEAM", { sp(3, qual(dst)), ip(0, count), sp(61, type), sp(3, qual(src)) }));
	}
};
} // namespace

TEST_CASE("script4 RECRUIT_COMBO_UNITS_FROM_TEAM (case 535, RW 0x7CEB9B -> RW 0x7CAE09 -> Team RW 0x7A4606): the nine retail uses name combo templates "
		  "RotWK 2.01 lacks; a type that is no COMBO_HORDE with two SplitHorde entries naming templates does nothing")
{
	ComboWorld c;
	Object *a1 = c.add("PartA1", 100.0f);
	Object *b = c.add("PartB", 200.0f);
	// the census: <This Team> recruits from itself, count 5, an Isengard / Mordor / Gondor / Rohan combo name; none is a RotWK 2.01 template
	for (const char *type : { "IsengardCrossbowPikemanComboHorde", "IsengardFighterCrossbowComboHorde", "MordorFighterArcherComboHorde",
							  "GondorFighterArcherComboHorde", "GondorTowerArcherComboHorde", "RohanPeasantArcherComboHorde" })
	{
		c.recruit(type, 5);
	}
	c.recruit("PartA", 5);        // a template, but no COMBO_HORDE (RW 0x7A4680)
	c.recruit("NotCombo", 5);     // HORDE with two SplitHorde entries, no COMBO_HORDE
	c.recruit("ComboOne", 5);     // one SplitHorde entry (RW 0x7A46E2: more than one needed)
	c.recruit("ComboMissing", 5); // the second SplitResult names no template (RW 0x7A4721)
	c.recruit("", 5);
	CHECK(a1->getTeam() == c.src);
	CHECK(b->getTeam() == c.src);
	CHECK(c.dst->getFirstMember() == nullptr);
	CHECK(c.e.stats().unportedActions.empty());
	CHECK(c.e.stats().notes.empty());
}

TEST_CASE("script4 RECRUIT_COMBO_UNITS_FROM_TEAM (Team RW 0x7A4606): one of each SplitResult from the source's members, a later BuildVariation "
		  "replacing the first part found (RW 0x7A407A); the pair joins the player's default team; no HORDE: no combination; the count is tested after a pass")
{
	ComboWorld c;
	// RW 0x68AD89 inserts at the head. Add in reverse scan order so the
	// newest two variations are both seen before the newest PartB.
	Object *pd = c.add("PartD", 700.0f);
	Object *pc = c.add("PartC", 600.0f);
	Object *b2 = c.add("PartB", 500.0f);
	Object *a3 = c.add("PartA1", 400.0f);
	Object *b1 = c.add("PartB", 300.0f);
	Object *a2 = c.add("PartA2", 200.0f);
	Object *a1 = c.add("PartA1", 100.0f);
	REQUIRE(c.src->getLastMember() == a1);
	c.recruit("ComboAB", 5);
	// PartA1 is taken first (among PartA's BuildVariations), PartA2 replaces it (RW 0x7A477B .. 0x7A478A); the first PartB is the second part and
	// the scan stops there (RW 0x7A47B3), before the later PartA1
	CHECK(a2->getTeam() == c.def);
	CHECK(b1->getTeam() == c.def);
	CHECK(a1->getTeam() == c.src);
	CHECK(a3->getTeam() == c.src);
	CHECK(b2->getTeam() == c.src);
	CHECK(pc->getTeam() == c.src); // ComboAB's third SplitResult is never read
	CHECK(c.dst->getFirstMember() == nullptr); // no combination, nothing recruited
	// an object list: count 0 ends the worker after the first name's pass (RW 0x7A48C1: 0 >= 0), so ComboCD's parts stay; a3 replaces a1 again
	c.e.objectListAdd("Combos", "ComboAB", true);
	c.e.objectListAdd("Combos", "ComboCD", true);
	c.recruit("Combos", 0);
	CHECK(a3->getTeam() == c.def);
	CHECK(b2->getTeam() == c.def);
	CHECK(a1->getTeam() == c.src);
	CHECK(pc->getTeam() == c.src);
	CHECK(pd->getTeam() == c.src);
	// count 1: ComboAB finds no pair any more, the next name does
	c.recruit("Combos", 1);
	CHECK(pc->getTeam() == c.def);
	CHECK(pd->getTeam() == c.def);
	CHECK(a1->getTeam() == c.src); // no PartB left for it
	CHECK(c.dst->getFirstMember() == nullptr);
	CHECK(c.e.stats().unportedActions.empty());
	CHECK(c.e.stats().notes.empty());
}

TEST_CASE("script4 RECRUIT_COMBO_UNITS_FROM_TEAM: the HORDE part asks its HordeContainInterface slot 0x70 (RW 0x871D41): no ComboHorde entry naming the "
		  "other horde: no; a named one, or a part that is no horde, would combine (slot 0x74, RW 0x876481, not ported: S-7680 noted, nothing recruited)")
{
	ComboWorld c;
	Object *sword = c.add("SwordHorde", 100.0f);
	Object *archer = c.add("ArcherHorde", 300.0f);
	c.recruit("SwordArcherCombo", 5);
	CHECK(sword->getTeam() == c.def);
	CHECK(archer->getTeam() == c.def);
	CHECK_FALSE(hasNotePrefix(c.e, "[S-7680]")); // SwordHorde has no ComboHorde entry: RW 0x87043B finds none
	Object *pike = c.add("PikeHorde", 500.0f);
	Object *archer2 = c.add("ArcherHorde", 700.0f);
	c.recruit("PikeArcherCombo", 5);
	CHECK(pike->getTeam() == c.def);
	CHECK(archer2->getTeam() == c.def);
	CHECK(hasNotePrefix(c.e, "[S-7680] RECRUIT_COMBO_UNITS_FROM_TEAM: the horde combination (HordeContainInterface slot 0x74"));
	CHECK(c.dst->getFirstMember() == nullptr);
	// the first part is no HORDE: the second asks; a Dummy is in no horde: the leader / banner carrier path (RW 0x871DFE)
	Object *dummy = c.add("Dummy", 100.0f);
	Object *sword2 = c.add("SwordHorde", 300.0f);
	c.recruit("DummySwordCombo", 5);
	CHECK(dummy->getTeam() == c.def);
	CHECK(sword2->getTeam() == c.def);
	CHECK(hasNotePrefix(c.e, "[S-7680] RECRUIT_COMBO_UNITS_FROM_TEAM: the leader / banner carrier test"));
	CHECK(c.dst->getFirstMember() == nullptr);
	CHECK(c.e.stats().unportedActions.empty());
}

TEST_CASE("script4 UNIT_SET_MODELCONDITION_FOR_DURATION (RW 0x7C6404 -> Object RW 0x695209): a lone unit's timed bit for _ftol2(5 * seconds) frames, a "
		  "zero duration for good; a horde's share: cvttss2si(n * fraction + 0.5) members chosen with one logic random draw per member")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *u = w.unit("Swordsman", 'A', 200.0f, 200.0f);
	u->setName("U");
	const int bit = modelBit("USER_1");
	REQUIRE(bit >= 0); // tolerance: a precondition (the name is one of the 591), its index is not what is tested
	run(e, act("UNIT_SET_MODELCONDITION_FOR_DURATION", { sp(14, "U"), sp(58, "USER_1"), rp(1.5f), rp(1.0f) }));
	CHECK(u->testModelCondition(bit));
	w.frames(7); // 1.5 s * 5 = 7.5 -> _ftol2 truncates to 7 frames
	CHECK(!u->testModelCondition(bit));
	run(e, act("UNIT_SET_MODELCONDITION_FOR_DURATION", { sp(14, "U"), sp(58, "user_1"), rp(1.5f), rp(1.0f) })); // the name's case is kept (RW 0x4065AA)
	CHECK(!u->testModelCondition(bit));
	run(e, act("UNIT_SET_MODELCONDITION_FOR_DURATION", { sp(14, "U"), sp(58, "USER_1"), rp(0.0f), rp(1.0f) }));
	w.frames(30);
	CHECK(u->testModelCondition(bit)); // frames 0: the bit for good

	Object *h = w.unit("SwordHorde", 'B', 600.0f, 600.0f);
	w.frames(2);
	h->setName("H");
	const std::vector<Object *> members(h->getContain()->getContainedItemsList()->begin(), h->getContain()->getContainedItemsList()->end());
	REQUIRE(members.size() == 6u);
	w.logic->random().seedRandom(77);
	GameLogicRandom expect(w.logic->random().algorithm());
	expect.seedRandom(77);
	// RW 0x695209: wanted = cvttss2si(6 * 0.4 + 0.5) = 2; member i draws random(1, 6 - i) and takes the bit while the draw <= wanted
	int wanted = 2;
	std::vector<bool> takes;
	for (int remaining = 6; remaining >= 1; --remaining)
	{
		const int r = expect.getValue(1, remaining, "Object.cpp", 0xC48);
		takes.push_back(r <= wanted);
		if (r <= wanted)
		{
			--wanted;
		}
	}
	run(e, act("UNIT_SET_MODELCONDITION_FOR_DURATION", { sp(14, "H"), sp(58, "USER_1"), rp(10.0f), rp(0.4f) }));
	int taken = 0;
	for (size_t i = 0; i < members.size(); ++i)
	{
		CHECK(members[i]->testModelCondition(bit) == takes[i]);
		taken += members[i]->testModelCondition(bit) ? 1 : 0;
	}
	CHECK(taken == 2);
	CHECK(!h->testModelCondition(bit)); // the horde object itself is not one of its members
	CHECK(w.logic->random().getValue(0, 1000000, "t", 1) == expect.getValue(0, 1000000, "t", 1)); // exactly six draws
	CHECK(e.stats().unportedActions.empty());
}

namespace
{
// SwordHorde with Slots = 8 (HordeContain's TransportContain field, the horde interface's slot 0x17C)
const char *const kSlotHorde = "Object SlotHorde\n"
							   "  KindOf = HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK\n"
							   "  VisionRange = 200\n"
							   "  Geometry = BOX\n"
							   "  GeometryMajorRadius = 30\n"
							   "  GeometryMinorRadius = 45\n"
							   "  GeometryHeight = 20\n"
							   "  Body = ImmortalBody ModuleTag_Body\n"
							   "    MaxHealth = 1\n"
							   "  End\n"
							   "  Behavior = HordeAIUpdate ModuleTag_AI\n"
							   "  End\n"
							   "  Behavior = HordeContain ModuleTag_Contain\n"
							   "    Slots = 8\n"
							   "    RankInfo = RankNumber:1 UnitType:Swordsman Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
							   "    RankInfo = RankNumber:2 UnitType:Swordsman Position:X:30 Y:0 Position:X:30 Y:20 Position:X:30 Y:-20\n"
							   "    InitialPayload = Swordsman 6\n"
							   "  End\n"
							   "  LocomotorSet\n"
							   "    Locomotor = HordeLoco\n"
							   "    Condition = SET_NORMAL\n"
							   "    Speed = 50\n"
							   "  End\n"
							   "End\n";
} // namespace

TEST_CASE("script4 conditions: EVAL_TEAM_HEALTH (RW 0x7E98D2) never reads hit points (a lone unit counts 1 of 1, a horde its count of its Slots); "
		  "NAMED_BUILDING_IS_EMPTY (RW 0x7E4C56); PLAYER_HAS_OBJECT_OF_VETERANCY (RW 0x7E99F4) only for a one-player mask (RW 0x6A85B6)")
{
	combattest::CombatWorld w(kSlotHorde);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *s = w.unit("Swordsman", 'A', 200.0f, 200.0f);
	ActiveBody *body = dynamic_cast<ActiveBody *>(s->getBodyModule());
	REQUIRE(body);
	body->internalChangeHealth(-60.0f);
	REQUIRE(w.health(s) == 40.0f);
	Team *t = w.teamA();
	// op 2 is "==" (RW 0x7E99BB)
	CHECK(eval(e, cond("EVAL_TEAM_HEALTH", { sp(3, qual(t)), ip(6, 2), ip(0, 100) })));
	Object *h = w.unit("SlotHorde", 'B', 600.0f, 600.0f);
	w.frames(2);
	h->setName("H");
	// the horde interface's slot 0x17C is the Slots (8, RW 0x86C8DE), slot 0x180(0) its count (6): 6 * 100 / 8 = 75 (integer)
	CHECK(eval(e, cond("EVAL_TEAM_HEALTH", { sp(3, qual(w.teamB())), ip(6, 2), ip(0, 75) })));
	CHECK(!eval(e, cond("NAMED_BUILDING_IS_EMPTY", { sp(14, "H") })));          // a contain holding 6
	s->setName("S");
	CHECK(!eval(e, cond("NAMED_BUILDING_IS_EMPTY", { sp(14, "S") }))); // no contain: false
	// veterancy: rank 0 >= 0 for Alice's swordsman; "<All Players>" is a mask of several players -> no player (RW 0x6A85B6), false
	REQUIRE(s->getExperienceTracker());
	CHECK(eval(e, cond("PLAYER_HAS_OBJECT_OF_VETERANCY", { sp(11, "Alice"), sp(61, "Swordsman"), ip(6, 3), ip(0, 0) })));
	CHECK(!eval(e, cond("PLAYER_HAS_OBJECT_OF_VETERANCY", { sp(11, "Alice"), sp(61, "Swordsman"), ip(6, 4), ip(0, 0) })));
	CHECK(!eval(e, cond("PLAYER_HAS_OBJECT_OF_VETERANCY", { sp(11, "<All Players>"), sp(61, "Swordsman"), ip(6, 3), ip(0, 0) })));
	CHECK(e.stats().unportedConditions.empty());
}

TEST_CASE("script4 conditions: TEAM_IS_ATTACKED_AND_CANNOT_RETALIATE_ALL / _ANY (RW 0x7ED0B6 / 0x7ED09C -> RW 0x7EB046(team, 0 / 1)): an idle member "
		  "hit in the last 5 * 5 frames by a live source that it cannot attack, or can attack but neither reach from where it stands nor path to")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	// Bob's team: two Dummies (no weapon: never able to retaliate). The sources stand far away (beyond every VisionRange) so nothing acts on its own
	Object *d1 = w.unit("Dummy", 'B', 300.0f, 300.0f);
	Object *d2 = w.unit("Dummy", 'B', 300.0f, 500.0f);
	Object *far1 = w.unit("Dummy", 'A', 900.0f, 900.0f);
	Object *far2 = w.unit("Dummy", 'A', 900.0f, 700.0f);
	const std::string bob = qual(w.teamB());
	auto all = [&](const std::string &team) { return eval(e, cond("TEAM_IS_ATTACKED_AND_CANNOT_RETALIATE_ALL", { sp(3, team) })); };
	auto any = [&](const std::string &team) { return eval(e, cond("TEAM_IS_ATTACKED_AND_CANNOT_RETALIATE_ANY", { sp(3, team) })); };
	// a hit from `source` writes the body's last damage record (frame + 0xAC, source + 8); no frame is run, so every member stays idle
	auto hit = [&](Object *on, const Object *source) {
		DamageInfo d;
		d.m_input.m_amount = 1.0f;
		d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		d.m_input.m_sourceID = source ? source->getID() : INVALID_ID;
		d.m_input.m_sourcePlayerMask = source ? 1u << source->getControllingPlayer()->getPlayerIndex() : 0u;
		on->attemptDamage(d);
	};
	auto lastHit = [](Object *o) { return dynamic_cast<const ActiveBody *>(o->getBodyModule())->lastDamageFrame(); };
	CHECK_FALSE(all(bob)); // nobody was attacked
	CHECK_FALSE(any(bob));
	hit(d1, far1);
	CHECK(all(bob)); // d1 was hit and cannot answer; d2 was not hit and counts for nothing (ALL does not ask every member)
	CHECK(any(bob));
	CHECK_FALSE(all(qual(w.teamA())));
	CHECK_FALSE(all("Bob/NoSuchTeam"));
	CHECK_FALSE(any("Bob/NoSuchTeam"));
	// a member that is not idle (AI vslot 0x1B8): ALL answers false, ANY skips it
	d2->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 300.0f, 520.0f, 0.0f }, CMD_FROM_SCRIPT);
	REQUIRE_FALSE(d2->getAIUpdateInterface()->isIdle());
	CHECK_FALSE(all(bob));
	CHECK(any(bob));
	REQUIRE(w.runUntil([&] { return d2->getAIUpdateInterface()->isIdle(); }, 200) < 200); // tolerance: the 20-unit walk ends well within the limit
	// the window: last + 5 * LOGICFRAMES_PER_SECOND >= the frame (RW 0x7EB0F3 .. 0x7EB100, unsigned)
	hit(d1, far1);
	const UnsignedInt last = lastHit(d1);
	REQUIRE(last == w.logic->getFrame());
	w.runUntil([&] { return w.logic->getFrame() == last + 25u; }, 100);
	REQUIRE(w.logic->getFrame() == last + 25u);
	CHECK(all(bob));
	CHECK(any(bob));
	w.frames(1);
	CHECK_FALSE(all(bob));
	CHECK_FALSE(any(bob));
	// the source must exist and be alive (RW 0x7EB11F / 0x7EB125); a record without a source counts for nothing
	hit(d1, nullptr);
	CHECK_FALSE(all(bob));
	hit(d2, far2);
	CHECK(all(bob));
	const ObjectID far2Id = far2->getID();
	w.logic->destroyObject(far2);
	w.frames(2);
	REQUIRE(w.byId(far2Id) == nullptr);
	CHECK_FALSE(all(bob));
	CHECK_FALSE(any(bob));

	// Slashers (a melee weapon, no idle scan): a member that can retaliate
	Object *s1 = w.unit("Slasher", 'B', 600.0f, 300.0f);
	Object *nearSrc = w.unit("Dummy", 'A', 630.0f, 300.0f);
	hit(d1, far1);
	CHECK(all(bob));
	hit(s1, nearSrc); // within its VisionRange 150: the melee weapon reaches it from here (RW 0x6FF7FA)
	REQUIRE(AI::canAttackFromHere(*s1, *nearSrc));
	CHECK_FALSE(all(bob)); // one attacked member can answer
	CHECK(any(bob));       // d1 still cannot
	const ObjectID nearId = nearSrc->getID();
	w.logic->destroyObject(nearSrc);
	w.frames(30); // every record is older than the window now
	REQUIRE(w.byId(nearId) == nullptr);
	REQUIRE(s1->getAIUpdateInterface()->isIdle());
	CHECK_FALSE(any(bob));
	// a far source: not reachable from here, but a quick path to it exists on the open map (RW 0x66403D): it can answer
	hit(s1, far1);
	REQUIRE_FALSE(AI::canAttackFromHere(*s1, *far1));
	CHECK_FALSE(all(bob));
	CHECK_FALSE(any(bob));
	// the same unit IMMOBILE (status 0x31): RW 0x6F5BB0 finds no path ("Failure 1"), so it cannot answer
	s1->setStatus((unsigned)statusBit("IMMOBILE"), true);
	CHECK(all(bob));
	CHECK(any(bob));
	s1->setStatus((unsigned)statusBit("IMMOBILE"), false);
	// the possible-to-attack filter (RW 0x660CA4): a source the member may not attack (NO_ATTACK_FROM_AI, an AI-source command) cannot be answered
	CHECK_FALSE(all(bob));
	far1->setStatus((unsigned)statusBit("NO_ATTACK_FROM_AI"), true);
	CHECK(all(bob));
	far1->setStatus((unsigned)statusBit("NO_ATTACK_FROM_AI"), false);
	CHECK_FALSE(all(bob));
	CHECK(e.stats().unportedConditions.empty());
}

TEST_CASE("script4 conditions: BUILT_BY_PLAYER (RW 0x7EA59C) counts dead objects too and needs the raw name to be a template; COMPARE_NUM_PLAYERS_IN_GAME "
		  "(RW 0x6A8630(0): playable sides not defeated); PLAYER_HAS_SCIENCEPURCHASEPOINTS (RW 0x7E50AE); NAMED_ATTACKED_BY_OBJECTTYPE (RW 0x7EA374)")
{
	// PlayerScience::baseReset adds Rank 1's grant. Own the spell/rank stores
	// before constructing players: a prior retail fixture may leave its store
	// installed, where Rank 1 grants points instead of this test's zero.
	NameKeyGenerator keys;
	keys.init();
	SpellStores spellStores(keys);
	spellStores.install(); // RAII restores the previous owner after the world dies.
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *d = w.unit("Dummy", 'B', 300.0f, 300.0f);
	CHECK(eval(e, cond("BUILT_BY_PLAYER", { sp(61, "Dummy"), sp(11, "Bob") })));
	CHECK(!eval(e, cond("BUILT_BY_PLAYER", { sp(61, "Dummy"), sp(11, "Alice") })));
	CHECK(!eval(e, cond("BUILT_BY_PLAYER", { sp(61, "NoSuchThing"), sp(11, "Bob") })));
	// Alice and Bob have the playable FactionA / FactionB, the neutral player FactionNeutral is no playable side: 2 (op 2 "==")
	CHECK(eval(e, cond("COMPARE_NUM_PLAYERS_IN_GAME", { ip(6, 2), ip(0, 2) })));
	Player *alice = w.logic->players().findPlayerWithName("Alice");
	REQUIRE(alice);
	CHECK(alice->science().getSciencePurchasePoints() == 0);
	CHECK(!eval(e, cond("PLAYER_HAS_SCIENCEPURCHASEPOINTS", { sp(11, "Alice"), ip(0, 1) })));
	CHECK(eval(e, cond("PLAYER_HAS_SCIENCEPURCHASEPOINTS", { sp(11, "Alice"), ip(0, 0) })));
	alice->science().addSciencePurchasePoints(3);
	CHECK(eval(e, cond("PLAYER_HAS_SCIENCEPURCHASEPOINTS", { sp(11, "Alice"), ip(0, 3) })));
	CHECK(!eval(e, cond("PLAYER_HAS_SCIENCEPURCHASEPOINTS", { sp(11, "Alice"), ip(0, 4) })));
	d->setName("D");
	CHECK(!eval(e, cond("NAMED_ATTACKED_BY_OBJECTTYPE", { sp(14, "D"), sp(61, "Swordsman") }))); // no damage record yet
	Object *attacker = w.unit("Swordsman", 'A', 330.0f, 300.0f);
	attacker->getAIUpdateInterface()->aiAttackObject(d, CMD_FROM_SCRIPT);
	const int ran = w.runUntil([&] { return eval(e, cond("NAMED_ATTACKED_BY_OBJECTTYPE", { sp(14, "D"), sp(61, "Swordsman") })); }, 200);
	CHECK(ran < 200); // tolerance: the first hit lands within the swing time, any frame under the limit
	CHECK(!eval(e, cond("NAMED_ATTACKED_BY_OBJECTTYPE", { sp(14, "D"), sp(61, "Dummy") })));
	CHECK(e.stats().unportedConditions.empty());
}

TEST_CASE("script4 conditions: TEAM_ATTACKED_BY_OBJECTTYPE (RW 0x7EBAC5 -> RW 0x7EA41D): any member whose last damage record's source still exists and "
		  "has a template in the type set (one name or an object list)")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	// Bob's team: two Dummies (no weapon); the sources stand beyond the Swordsman's VisionRange 150 so nothing fights on its own
	Object *d1 = w.unit("Dummy", 'B', 300.0f, 300.0f);
	Object *d2 = w.unit("Dummy", 'B', 300.0f, 700.0f);
	Object *sword = w.unit("Swordsman", 'A', 900.0f, 100.0f);
	Object *dummySource = w.unit("Dummy", 'A', 900.0f, 900.0f);
	const std::string bob = qual(w.teamB());
	auto attacked = [&](const std::string &team, const char *types) {
		return eval(e, cond("TEAM_ATTACKED_BY_OBJECTTYPE", { sp(3, team), sp(61, types) }));
	};
	// a hit from `source` (the record of DamageInfo's source, RW 0x8C4294 ..), then two frames so the next hit replaces no record of this frame
	auto hit = [&](Object *on, const Object *source) {
		DamageInfo d;
		d.m_input.m_amount = 1.0f;
		d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		d.m_input.m_sourceID = source ? source->getID() : INVALID_ID;
		d.m_input.m_sourcePlayerMask = source ? 1u << source->getControllingPlayer()->getPlayerIndex() : 0u;
		on->attemptDamage(d);
		w.frames(2);
	};
	CHECK(!attacked(bob, "Swordsman")); // no member has a damage record (vslot 0x40)
	CHECK(!attacked(bob, "Dummy"));
	hit(d2, dummySource);
	CHECK(!attacked(bob, "Swordsman"));
	CHECK(attacked(bob, "Dummy"));
	hit(d1, sword);
	// one member's attacker is a Swordsman, the other's a Dummy: whichever member comes first, one of the two answers needs the walk past it
	CHECK(attacked(bob, "Swordsman"));
	CHECK(attacked(bob, "Dummy"));
	CHECK(!attacked(bob, "Archer"));
	CHECK(!attacked(bob, "swordsman")); // the names compare with case (RW 0x9A7C56)
	CHECK(!attacked(bob, ""));
	// an object list's names (RW 0x96E85F builds the set from the list)
	run(e, act("OBJECTLIST_ADDOBJECTTYPE", { sp(60, "Melee"), sp(15, "Archer") }));
	CHECK(!attacked(bob, "Melee"));
	run(e, act("OBJECTLIST_ADDOBJECTTYPE", { sp(60, "Melee"), sp(15, "Swordsman") }));
	CHECK(attacked(bob, "Melee"));
	// Alice's team was never hit; an unknown team is no team (RW 0x7EA451)
	CHECK(!attacked(qual(w.teamA()), "Dummy"));
	CHECK(!attacked("Bob/NoSuchTeam", "Swordsman"));
	// a record without a source object (RW 0x449681 finds none) and a destroyed attacker: the records stay, their sources are not found
	Object *d3 = w.unit("Dummy", 'B', 600.0f, 300.0f);
	hit(d3, nullptr);
	const ObjectID dummySourceId = dummySource->getID();
	w.logic->destroyObject(dummySource);
	w.frames(2);
	REQUIRE(w.byId(dummySourceId) == nullptr);
	CHECK(!attacked(bob, "Dummy"));
	CHECK(attacked(bob, "Swordsman"));
	const ObjectID swordId = sword->getID();
	w.logic->destroyObject(sword);
	w.frames(2);
	REQUIRE(w.byId(swordId) == nullptr);
	CHECK(!attacked(bob, "Swordsman"));
	// the real path: a Swordsman's swing writes the record of a member
	Object *second = w.unit("Swordsman", 'A', 330.0f, 700.0f);
	second->getAIUpdateInterface()->aiAttackObject(d2, CMD_FROM_SCRIPT);
	const int ran = w.runUntil([&] { return attacked(bob, "Swordsman"); }, 200);
	CHECK(ran < 200); // tolerance: the first hit lands within the swing time, any frame under the limit
	CHECK(e.stats().unportedConditions.empty());
}

TEST_CASE("script4 conditions: NAMED_SELECTED / TYPE_SELECTED (RW 0x7EA988 / 0x7E77A2) read the local player's selection outside a multiplayer game (a LAN / "
		  "Internet mode or a start with several human slots); "
		  "TYPE_SIGHTED (RW 0x7EB1C9) has no relationship filter")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Object *s = w.unit("Swordsman", 'A', 200.0f, 200.0f);
	s->setName("S");
	Player *local = w.logic->players().getLocalPlayer();
	REQUIRE(local);
	CHECK(!eval(e, cond("NAMED_SELECTED", { sp(14, "S") })));
	local->selection().push_back(s->getID());
	CHECK(eval(e, cond("NAMED_SELECTED", { sp(14, "S") })));
	CHECK(eval(e, cond("TYPE_SELECTED", { sp(61, "Swordsman") })));
	CHECK(!eval(e, cond("TYPE_SELECTED", { sp(61, "Dummy") })));
	// lane SCRIPT-4 r2 (Sol): a start with several human slots is a multiplayer session (EconomyContext::multiplayerSession, set by LiveGame from the
	// start message): false on every peer, whatever the local selection; the LAN / Internet modes too
	EconomyContext &context = w.logic->economy().context();
	context.multiplayerSession = true;
	CHECK(!eval(e, cond("NAMED_SELECTED", { sp(14, "S") })));
	CHECK(!eval(e, cond("TYPE_SELECTED", { sp(61, "Swordsman") })));
	context.multiplayerSession = false;
	context.gameMode = EconomyContext::MODE_LAN;
	CHECK(!eval(e, cond("NAMED_SELECTED", { sp(14, "S") })));
	context.gameMode = EconomyContext::MODE_SKIRMISH;
	CHECK(eval(e, cond("NAMED_SELECTED", { sp(14, "S") })));
	// an own unit within the vision range (150) is sighted; one far away is not
	Object *near = w.unit("Dummy", 'A', 260.0f, 200.0f);
	(void)near;
	w.frames(2); // the partition registers the new objects on a frame
	CHECK(eval(e, cond("TYPE_SIGHTED", { sp(14, "S"), sp(61, "Dummy"), sp(11, "Alice") })));
	CHECK(!eval(e, cond("TYPE_SIGHTED", { sp(14, "S"), sp(61, "Dummy"), sp(11, "Bob") })));
	CHECK(e.stats().unportedConditions.empty());
}

namespace
{

const char *const kCommando = "Object Commando\n"
							  "  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n"
							  "  CommandSet = Set_Commando\n"
							  "  Geometry = CYLINDER\n"
							  "  GeometryMajorRadius = 8\n"
							  "  GeometryMinorRadius = 8\n"
							  "  GeometryHeight = 20\n"
							  "  Body = ActiveBody ModuleTag_Body\n"
							  "    MaxHealth = 100\n"
							  "  End\n"
							  "  Behavior = AIUpdateInterface ModuleTag_AI\n"
							  "  End\n"
							  "  Behavior = PhysicsBehavior ModuleTag_Physics\n"
							  "  End\n"
							  "  LocomotorSet\n"
							  "    Locomotor = WalkerLoco\n"
							  "    Condition = SET_NORMAL\n"
							  "    Speed = 55\n"
							  "  End\n"
							  "End\n";

struct ButtonWorld
{
	combattest::CombatWorld w{ kCommando };
	CommandStore store;
	CommandStore *saved = nullptr;
	ButtonWorld()
	{
		saved = TheCommandStore;
		TheCommandStore = &store;
		store.setThingFactory(&w.w.things);
		w.w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		const std::string err = w.w.load("CommandButton Command_Halt\n  Command = STOP\nEnd\n"
										 "CommandButton Command_Upg\n  Command = OBJECT_UPGRADE\nEnd\n"
										 "CommandSet Set_Commando\n  1 = Command_Upg\n  2 = Command_Upg\n  3 = Command_Halt\nEnd\n",
			INI_LOAD_OVERWRITE, "cmd.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		startEngine(*w.logic);
	}
	~ButtonWorld() { TheCommandStore = saved; }
	unsigned long long noteCount(const std::string &prefix) const
	{
		unsigned long long n = 0;
		for (const auto &kv : w.logic->scriptEngine().stats().notes)
		{
			n += kv.first.rfind(prefix, 0) == 0 ? kv.second : 0;
		}
		return n;
	}
};

} // namespace

TEST_CASE("script4 NAMED_ / TEAM_USE_COMMANDBUTTON_ABILITY (RW 0x7C6243 / 0x7C11EE -> Object::doCommandButton RW 0x696FD2): the named unit runs every "
		  "slot of its command set holding the button (twice for two slots); a team runs the button by name on every group member, command set or not; "
		  "STOP idles (RW 0x5E821A); an unknown button does nothing")
{
	ButtonWorld b;
	ScriptEngine &e = b.w.logic->scriptEngine();
	Object *c = b.w.unit("Commando", 'A', 200.0f, 200.0f);
	c->setName("C");
	Object *s = b.w.unit("Swordsman", 'A', 260.0f, 200.0f); // no command set
	run(e, act("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "C"), sp(34, "Command_Upg") }));
	// lane MODCOMPAT-AI: OBJECT_UPGRADE runs through Object::doCommandButton (RW 0x6970D5: no ProductionUpdate, nothing queued), not noted any more
	CHECK(b.noteCount("[S-1190]") == 0);
	run(e, act("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "C"), sp(34, "Command_Nothing") }));
	CHECK(b.noteCount("[S-1190]") == 0);
	for (Object *o : { c, s })
	{
		o->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_SCRIPT);
		REQUIRE(o->getAIUpdateInterface()->currentStateId() != (unsigned)AI_IDLE);
	}
	run(e, act("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "C"), sp(34, "Command_Halt") }));
	CHECK(c->getAIUpdateInterface()->currentStateId() == (unsigned)AI_IDLE);
	CHECK(s->getAIUpdateInterface()->currentStateId() != (unsigned)AI_IDLE);
	run(e, act("TEAM_USE_COMMANDBUTTON_ABILITY", { sp(42, qual(b.w.teamA())), sp(34, "Command_Halt") }));
	CHECK(s->getAIUpdateInterface()->currentStateId() == (unsigned)AI_IDLE); // RW 0x7C11EE: no command set test
	CHECK(e.stats().unportedActions.empty());
}

namespace
{

// a type whose own set is missing and whose CommandSetUpgrade names a second set (the REMOVE action's module walk, RW 0x7C6803)
const char *const kCaptain = "CommandSet Set_CaptainUpg\n  1 = Command_Halt\n  6 = Command_Upg\n  7 = Command_Halt\nEnd\n"
							 "Object Captain\n"
							 "  CommandSet = Set_Missing\n"
							 "  Behavior = CommandSetUpgrade ModuleTag_CSU\n"
							 "    TriggeredBy = Upgrade_X\n"
							 "    CommandSet = Set_CaptainUpg\n"
							 "  End\n"
							 "End\n";

struct OverrideWorld : ButtonWorld
{
	OverrideWorld()
	{
		UpgradeModuleClasses::registerAll(w.w.modules);
		const std::string err = w.w.load(kCaptain, INI_LOAD_OVERWRITE, "captain.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}
	const CommandSet &set(const char *name) const
	{
		const CommandSet *s = store.findCommandSet(name);
		REQUIRE(s);
		return *s;
	}
	const CommandButton *button(const char *name) const { return store.findCommandButton(name); }
	ScriptEngine &engine() { return w.logic->scriptEngine(); }
};

ScriptActionRec removeButton(const char *button, const char *type)
{
	return act("COMMANDBAR_REMOVE_BUTTON_OBJECTTYPE", { sp(39, button), sp(15, type) });
}

ScriptActionRec addButton(const char *button, const char *type, int slot)
{
	return act("COMMANDBAR_ADD_BUTTON_OBJECTTYPE_SLOT", { sp(39, button), sp(15, type), ip(0, slot) });
}

} // namespace

TEST_CASE("script4 COMMANDBAR_REMOVE_BUTTON_OBJECTTYPE (RW 0x7C6793): every slot 0 .. 32 of the type's set holding the button by name gets an empty "
		  "override, then the same in each CommandSetUpgrade's set; CommandSet::getCommandButton (RW 0x80C837) answers the override; an unknown type, "
		  "button or set does nothing")
{
	OverrideWorld f;
	ScriptEngine &e = f.engine();
	const CommandButton *upg = f.button("Command_Upg");
	const CommandButton *halt = f.button("Command_Halt");
	REQUIRE(upg);
	REQUIRE(halt);
	const CommandSet &commando = f.set("Set_Commando");
	const CommandSet &captainUpg = f.set("Set_CaptainUpg");
	REQUIRE(commando.getCommandButton(0) == upg);
	REQUIRE(commando.getCommandButton(1) == upg);
	REQUIRE(commando.getCommandButton(2) == halt);

	run(e, removeButton("Command_Upg", "Commando"));
	CHECK(commando.getCommandButton(0) == nullptr); // both slots: no break (ZH stops at the first)
	CHECK(commando.getCommandButton(1) == nullptr);
	CHECK(commando.getCommandButton(2) == halt);
	CHECK(f.store.controlBarOverrides().size() == 2);
	CHECK(commando.m_command[0] == upg); // the parsed set itself is unchanged
	CHECK(captainUpg.getCommandButton(5) == upg); // another set holding the button: not the type's
	CHECK(e.stats().unportedActions.empty());
	CHECK(e.stats().clientRequests.empty());
	CHECK(e.pendingClientRequests().empty());

	// the names compare exactly (RW 0x4065AA); unknown names do nothing
	run(e, removeButton("command_halt", "Commando"));
	run(e, removeButton("Command_Nothing", "Commando"));
	run(e, removeButton("Command_Halt", "NoSuchType"));
	CHECK(f.store.controlBarOverrides().size() == 2);
	CHECK(commando.getCommandButton(2) == halt);

	// the Captain's own set is missing: its slots are skipped and the CommandSetUpgrade's set is still edited (every match)
	run(e, removeButton("Command_Halt", "Captain"));
	CHECK(captainUpg.getCommandButton(0) == nullptr);
	CHECK(captainUpg.getCommandButton(5) == upg);
	CHECK(captainUpg.getCommandButton(6) == nullptr);
	CHECK(f.store.controlBarOverrides().size() == 4);
	CHECK(f.store.controlBarOverrides().count({ 0, "Set_Missing" }) == 0);
	CHECK(commando.getCommandButton(2) == halt); // the key is the set's name: Set_Commando isn't the Captain's
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 COMMANDBAR_ADD_BUTTON_OBJECTTYPE_SLOT (RW 0x7BD65B): the button (final override) in slot P2 - 1 of the type's set name for 1 <= P2 <= 33; "
		  "the logic reads the overrides (NAMED_USE_COMMANDBUTTON_ABILITY's set walk) and a later REMOVE finds the added button")
{
	OverrideWorld f;
	ScriptEngine &e = f.engine();
	const CommandButton *upg = f.button("Command_Upg");
	const CommandButton *halt = f.button("Command_Halt");
	const CommandSet &commando = f.set("Set_Commando");
	Object *c = f.w.unit("Commando", 'A', 200.0f, 200.0f);
	c->setName("C");
	auto walk = [&] {
		c->getAIUpdateInterface()->aiMoveToPosition(Coord3D{ 800.0f, 800.0f, 0.0f }, CMD_FROM_SCRIPT);
		REQUIRE(c->getAIUpdateInterface()->currentStateId() != (unsigned)AI_IDLE);
	};

	// the removed STOP button isn't in the set any more: the script's use of it does nothing (RW 0x7C6243 walks the set through RW 0x80C837)
	run(e, removeButton("Command_Halt", "Commando"));
	walk();
	run(e, act("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "C"), sp(34, "Command_Halt") }));
	CHECK(c->getAIUpdateInterface()->currentStateId() != (unsigned)AI_IDLE);

	// added back in slot 1 (index 0): found again
	run(e, addButton("Command_Halt", "Commando", 1));
	CHECK(commando.getCommandButton(0) == halt);
	CHECK(commando.getCommandButton(1) == upg);
	run(e, act("NAMED_USE_COMMANDBUTTON_ABILITY", { sp(14, "C"), sp(34, "Command_Halt") }));
	CHECK(c->getAIUpdateInterface()->currentStateId() == (unsigned)AI_IDLE);

	// the slot bounds (RW 0x7BD685 .. 0x7BD68E): 0 and 34 do nothing, 33 is index 32; an unknown button or type does nothing
	const size_t before = f.store.controlBarOverrides().size();
	run(e, addButton("Command_Upg", "Commando", 0));
	run(e, addButton("Command_Upg", "Commando", 34));
	run(e, addButton("Command_Upg", "Commando", -2147483647 - 1)); // checked before the - 1 (no overflow)
	run(e, addButton("Command_Nothing", "Commando", 4));
	run(e, addButton("Command_Upg", "NoSuchType", 4));
	CHECK(f.store.controlBarOverrides().size() == before);
	run(e, addButton("Command_Upg", "Commando", 33));
	CHECK(commando.getCommandButton(32) == upg);

	// REMOVE reads the overrides: the added STOP in index 0 goes, index 2 stays empty
	run(e, removeButton("Command_Halt", "Commando"));
	CHECK(commando.getCommandButton(0) == nullptr);
	CHECK(commando.getCommandButton(2) == nullptr);
	CHECK(commando.getCommandButton(32) == upg);
	CHECK(e.stats().unportedActions.empty());
	CHECK(e.stats().clientRequests.empty());
}

TEST_CASE("script4 COMMANDBAR_ADD_BUTTON_OBJECTTYPE_SLOT (BFME2 0x7BCBA9): BFME2 1.06 accepts only slots 1 .. 32; slot 33 does nothing")
{
	OverrideWorld f2;
	f2.w.logic->setEdition(GameEdition::BFME2_106);
	ScriptEngine &e2 = f2.engine();
	const CommandButton *upg2 = f2.button("Command_Upg");
	const CommandSet &commando2 = f2.set("Set_Commando");
	const size_t before2 = f2.store.controlBarOverrides().size();
	run(e2, addButton("Command_Upg", "Commando", 33));
	CHECK(f2.store.controlBarOverrides().size() == before2);
	run(e2, addButton("Command_Upg", "Commando", 32));
	CHECK(commando2.getCommandButton(31) == upg2);
}

TEST_CASE("script4 control bar overrides (RW GameLogic + 0x24): hashed and saved only when there are any (snapshot version 7), restored by a load, "
		  "an unknown button loads as an empty slot, an older snapshot loads none, GameLogic::reset (RW 0x62D258) clears them, another world's store is left alone")
{
	OverrideWorld f;
	ScriptEngine &e = f.engine();
	GameLogic &logic = *f.w.logic;
	const CommandSet &commando = f.set("Set_Commando");
	std::string err;
	const std::uint32_t h0 = logic.computeStateHash();
	std::vector<std::uint8_t> none;
	REQUIRE_MESSAGE(logic.saveSnapshot(none, &err), err);

	run(e, removeButton("Command_Upg", "Commando"));
	run(e, addButton("Command_Halt", "Commando", 5));
	CommandButton ghost;
	ghost.m_name = "Command_Ghost"; // no button of the store
	f.store.setControlBarOverride("Set_Commando", 7, &ghost);
	const std::uint32_t h1 = logic.computeStateHash();
	CHECK(h1 != h0);
	std::vector<std::uint8_t> with;
	REQUIRE_MESSAGE(logic.saveSnapshot(with, &err), err);
	CHECK(with != none);

	// without overrides the game hashes and saves as before (no version 7)
	f.store.clearControlBarOverrides();
	CHECK(logic.computeStateHash() == h0);
	std::vector<std::uint8_t> cleared;
	REQUIRE_MESSAGE(logic.saveSnapshot(cleared, &err), err);
	CHECK(cleared == none);

	// the load restores them; the ghost's name resolves to no button: an empty slot (retail RW 0x630F9B)
	REQUIRE_MESSAGE(logic.loadSnapshot(with, &err), err);
	CHECK(f.store.controlBarOverrides().size() == 4);
	CHECK(commando.getCommandButton(0) == nullptr);
	CHECK(commando.getCommandButton(1) == nullptr);
	CHECK(commando.getCommandButton(4) == f.button("Command_Halt"));
	REQUIRE(f.store.controlBarOverrides().count({ 7, "Set_Commando" }) == 1);
	CHECK(f.store.controlBarOverrides().at({ 7, "Set_Commando" }) == nullptr);
	CHECK(logic.computeStateHash() != h0);

	// a snapshot without them clears the store's
	REQUIRE_MESSAGE(logic.loadSnapshot(none, &err), err);
	CHECK(f.store.controlBarOverrides().empty());
	CHECK(commando.getCommandButton(0) == f.button("Command_Upg"));
	CHECK(logic.computeStateHash() == h0);

	run(e, removeButton("Command_Upg", "Commando"));
	REQUIRE(!f.store.controlBarOverrides().empty());
	{
		// another world's store selected (made for no ThingFactory of this logic): the hash doesn't read it and reset leaves it alone (a LiveGame torn
		// down while a newer world is selected)
		CommandStore other;
		other.setControlBarOverride("Set_Commando", 0, nullptr);
		CommandStore *const live = TheCommandStore;
		TheCommandStore = &other;
		CHECK(logic.computeStateHash() == h0);
		logic.reset();
		CHECK(other.controlBarOverrides().size() == 1);
		TheCommandStore = live;
	}
	CHECK(!f.store.controlBarOverrides().empty());
	logic.reset();
	CHECK(f.store.controlBarOverrides().empty());
}

TEST_CASE("script4 SET_PLAYER_MONEY_TO_COUNTER (RW 0x7C3655): the mask's players' money summed; SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER (RW 0x7C38F6): only "
		  "for a one-player mask, the counter is left alone otherwise")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	const std::int32_t alice = w.cash('A'), bob = w.cash('B');
	REQUIRE(alice > 0); // tolerance: a precondition (the skirmish start money), the sum is what is tested
	run(e, act("SET_PLAYER_MONEY_TO_COUNTER", { sp(11, "Alice"), sp(4, "m") }));
	CHECK(e.counter("m").value == alice);
	run(e, act("SET_PLAYER_MONEY_TO_COUNTER", { sp(11, "<All Players>"), sp(4, "m") }));
	CHECK(e.counter("m").value == alice + bob); // the neutral player has no money
	e.counter("k").value = 42;
	run(e, act("SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER", { sp(11, "<All Players>"), sp(61, "Dummy"), sp(4, "k") }));
	CHECK(e.counter("k").value == 42); // RW 0x6A85B6: no player for a mask of several
	run(e, act("SET_PLAYER_KILLS_OF_TYPE_TO_COUNTER", { sp(11, "Alice"), sp(61, "Dummy"), sp(4, "k") }));
	CHECK(e.counter("k").value == 0);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER (RW 0x7C395E -> RW 0x79E47A): the one player's kills of the templates with the KindOf bit, over "
		  "every victim; no counter without one player")
{
	combattest::CombatWorld w;
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Player *alice = w.playerOf('A');
	Player *bob = w.playerOf('B');
	Player *neutral = w.logic->players().getNeutralPlayer();
	REQUIRE(neutral != nullptr);
	REQUIRE(neutral != bob);
	ScoreKeeper &keeper = alice->getScoreKeeper();
	keeper.setCounting(true);
	// Alice destroyed: 2 Swordsman (INFANTRY CAN_ATTACK) and 3 Dummy (INFANTRY) of Bob's, 4 SwordHorde (HORDE CAN_ATTACK) of the neutral player's, and
	// 7 of a name no template has (the null template key RW 0x79E49C skips)
	keeper.addSlaughterTransferDestroyed("Swordsman", *bob, 2);
	keeper.addSlaughterTransferDestroyed("Dummy", *bob, 3);
	keeper.addSlaughterTransferDestroyed("SwordHorde", *neutral, 4);
	keeper.addSlaughterTransferDestroyed("NoSuchTemplate", *bob, 7);
	auto kills = [&](const char *player, const char *kindOf) {
		run(e, act("SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER", { sp(11, player), ip(27, ObjectTemplateInfoBuilder::kindOfIndex(kindOf)), sp(4, "k") }));
		return e.counter("k").value;
	};
	CHECK(e.findCounter("k") == nullptr);
	CHECK(kills("Alice", "INFANTRY") == 5);   // 2 + 3, both of Bob's map
	CHECK(kills("Alice", "CAN_ATTACK") == 6); // 2 of Bob's map + 4 of the neutral player's: the 20 maps are summed
	CHECK(kills("Alice", "HORDE") == 4);
	CHECK(kills("Alice", "STRUCTURE") == 0); // none: the counter takes 0
	CHECK(kills("Bob", "INFANTRY") == 0);    // the kills are on the killer's keeper
	e.counter("k").value = 42;
	CHECK(kills("<All Players>", "INFANTRY") == 42); // RW 0x6A85B6: no player for a mask of several, the counter is left alone
	CHECK(kills("Nobody", "INFANTRY") == 42);
	e.counter("k").value = 42;
	run(e, act("SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER", { sp(11, "Alice"), ip(27, 100000), sp(4, "k") }));
	CHECK(e.counter("k").value == 0); // a bit outside the mask matches no template (retail writes past its local mask there)
	run(e, act("SET_PLAYER_KILLS_OF_KINDOF_TO_COUNTER", { sp(11, "<All Players>"), ip(27, 0), sp(4, "fresh") }));
	CHECK(e.findCounter("fresh") == nullptr); // no player: the counter is not made either
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 r2 (Sol): in a multiplayer session (several human slots at the start) the <Local Player> parameter is the current script player on every "
		  "peer (S-1181), so SET_PLAYER_MONEY_TO_COUNTER writes the same value everywhere")
{
	for (int session = 0; session < 2; ++session)
	{
		combattest::CombatWorld w;
		w.logic->economy().context().multiplayerSession = session == 1;
		Player *alice = w.playerOf('A');
		Player *bob = w.playerOf('B');
		REQUIRE(w.logic->players().getLocalPlayer() == alice);
		bob->getMoney()->deposit(1000, false);
		const std::int32_t aliceCash = w.cash('A'), bobCash = w.cash('B');
		REQUIRE(aliceCash != bobCash);
		// a script of Bob's side (the current script player) asks for <Local Player>'s money
		ScriptList neutral, aliceList, bobList;
		bobList.items.push_back(item(script("money", { { cond("CONDITION_TRUE", {}) } }, { act("SET_PLAYER_MONEY_TO_COUNTER", { sp(11, "<Local Player>"), sp(4, "m") }) },
			{}, true)));
		std::vector<ScriptEngine::SideScripts> sides(3);
		const char *names[] = { "", "Alice", "Bob" };
		ScriptList *lists[] = { &neutral, &aliceList, &bobList };
		for (size_t i = 0; i < 3; ++i)
		{
			sides[i].sideName = names[i];
			sides[i].lists.push_back(lists[i]);
		}
		ScriptEngine &e = w.logic->scriptEngine();
		e.newGame(sides, nullptr, nullptr, false);
		w.frames(1);
		const ScriptEngine::Counter *c = e.findCounter("Bob/m");
		REQUIRE(c != nullptr);
		const std::int32_t expected = session == 1 ? bobCash : aliceCash; // one machine: the local player; a session: the current script player on every peer
		CHECK(c->value == expected);
	}
}

namespace
{

// TEAM_LOAD_TRANSPORTS: carts whose Slots (the TransportContain's getContainMax, RW 0x869F86) differ from their ContainMax, riders of TransportSlotCount
// 1 and 3, a horde of walkers whose own TransportSlotCount is 2, and a TRANSPORT without a contain
std::string loadCart(const char *name, int slots, const char *filter = "ANY +INFANTRY")
{
	return std::string("Object ") + name + "\n"
	       "  KindOf = TRANSPORT SELECTABLE\n"
	       "  Geometry = CYLINDER\n"
	       "  GeometryMajorRadius = 12\n"
	       "  GeometryMinorRadius = 12\n"
	       "  GeometryHeight = 20\n"
	       "  Body = ActiveBody ModuleTag_Body\n"
	       "    MaxHealth = 500\n"
	       "  End\n"
	       "  Behavior = AIUpdateInterface ModuleTag_AI\n"
	       "  End\n"
	       "  Behavior = TransportContain ModuleTag_Contain\n"
	       "    Slots = " + std::to_string(slots) + "\n"
	       "    ContainMax = 9\n"
	       "    PassengerFilter = " + std::string(filter) + "\n"
	       "  End\n"
	       "  LocomotorSet\n"
	       "    Locomotor = WalkerLoco\n"
	       "    Condition = SET_NORMAL\n"
	       "    Speed = 30\n"
	       "  End\n"
	       "End\n";
}

const char kLoadRiders[] =
	"ChildObject Walker Swordsman\n"
	"  TransportSlotCount = 1\n"
	"End\n"
	"ChildObject Troll Swordsman\n"
	"  TransportSlotCount = 3\n"
	"End\n"
	"ChildObject Shell Swordsman\n"
	"  KindOf = INFANTRY TRANSPORT SELECTABLE\n"
	"  TransportSlotCount = 1\n"
	"End\n"
	"Object WalkerHorde\n"
	"  KindOf = HORDE INFANTRY LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK\n"
	"  TransportSlotCount = 2\n"
	"  Geometry = BOX\n"
	"  GeometryMajorRadius = 30\n"
	"  GeometryMinorRadius = 45\n"
	"  GeometryHeight = 20\n"
	"  Body = ImmortalBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = HordeAIUpdate ModuleTag_AI\n"
	"  End\n"
	"  Behavior = HordeContain ModuleTag_Contain\n"
	"    RankInfo = RankNumber:1 UnitType:Walker Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
	"    InitialPayload = Walker 3\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = HordeLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 50\n"
	"  End\n"
	"End\n";

std::string loadObjects()
{
	return std::string(kLoadRiders) + loadCart("CartFour", 4) + loadCart("CartThree", 3) + loadCart("NoHordeCart", 4, "ANY +INFANTRY -HORDE");
}

bool ordered(Object *o, Object *container)
{
	AIUpdateInterface *ai = o->getAIUpdateInterface();
	return ai->stateMachine().currentStateId() == (unsigned)AI_ENTER && ai->stateMachine().goalObjectID() == container->getID();
}

bool idle(Object *o)
{
	return o->getAIUpdateInterface()->stateMachine().currentStateId() == (unsigned)AI_IDLE;
}

} // namespace

TEST_CASE("script4 TEAM_LOAD_TRANSPORTS (RW 0x7C8F1E -> PartitionSolver RW 0x96EE48 / 0x96F0B3): the members newest first, both lists sorted largest first "
		  "(STLport: ties keep that order), each rider into the first transport with room left by Slots, the rest stay; the orders go in the sorted order")
{
	const std::string objs = loadObjects();
	combattest::CombatWorld w(objs.c_str());
	w.combat().setAutoAcquireEnabled(false);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	TeamFactory &teams = w.logic->players().teams();
	Team *t = teams.createTeam(teams.initTeam("Loaders", w.playerOf('A'), true), true);
	REQUIRE(t);
	// made oldest first: retail walks the list from the newest (RW 0x68AD89 links at the head)
	Object *cartFour = w.spawn("CartFour", 400.0f, 400.0f, 0.0f, t);
	Object *cartThree = w.spawn("CartThree", 400.0f, 460.0f, 0.0f, t);
	Object *p1 = w.spawn("Walker", 440.0f, 380.0f, 0.0f, t);
	Object *p2 = w.spawn("Troll", 440.0f, 400.0f, 0.0f, t);
	Object *p3 = w.spawn("Walker", 440.0f, 420.0f, 0.0f, t);
	Object *p4 = w.spawn("Troll", 440.0f, 440.0f, 0.0f, t);
	Object *p5 = w.spawn("Walker", 440.0f, 460.0f, 0.0f, t);
	w.frames(2);
	// retail: entries newest first p5 (1), p4 (3), p3 (1), p2 (3), p1 (1) -> sorted p4, p2, p5, p3, p1; spaces cartThree (3), cartFour (4) -> cartFour,
	// cartThree. p4 -> cartFour (4 - 3 = 1); p2 does not fit there -> cartThree (0); p5 -> cartFour (0); p3 and p1 fit nowhere
	run(e, act("TEAM_LOAD_TRANSPORTS", { sp(3, qual(t)) }));
	CHECK(ordered(p4, cartFour));
	CHECK(ordered(p2, cartThree));
	CHECK(ordered(p5, cartFour));
	CHECK(idle(p3));
	CHECK(idle(p1));
	CHECK(idle(cartFour)); // a transport is no entry
	CHECK(idle(cartThree));
	CHECK(e.stats().unportedActions.empty());
	// the orders run: the riders end inside their transports
	for (int f = 0; f < 600 && !(p4->getContainedBy() && p2->getContainedBy() && p5->getContainedBy()); ++f)
	{
		w.frames(1);
	}
	CHECK(p4->getContainedBy() == cartFour);
	CHECK(p5->getContainedBy() == cartFour);
	CHECK(p2->getContainedBy() == cartThree);
	CHECK(p3->getContainedBy() == nullptr);
	CHECK(p1->getContainedBy() == nullptr);
}

TEST_CASE("script4 TEAM_LOAD_TRANSPORTS (RW 0x7C8F1E): a horde member is replaced by its horde, listed once with the horde's TransportSlotCount; a "
		  "TRANSPORT without a contain is neither space nor entry")
{
	const std::string objs = loadObjects();
	combattest::CombatWorld w(objs.c_str());
	w.combat().setAutoAcquireEnabled(false);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	TeamFactory &teams = w.logic->players().teams();
	Team *t = teams.createTeam(teams.initTeam("Loaders", w.playerOf('A'), true), true);
	REQUIRE(t);
	// the cart refuses the horde itself (its filter), so the horde's own enter (horde slot 0x80) does nothing and only the orders' choice is seen
	Object *cart = w.spawn("NoHordeCart", 400.0f, 400.0f, 0.0f, t);
	Object *l1 = w.spawn("Walker", 440.0f, 380.0f, 0.0f, t);
	Object *l2 = w.spawn("Walker", 440.0f, 400.0f, 0.0f, t);
	Object *l3 = w.spawn("Walker", 440.0f, 420.0f, 0.0f, t);
	Object *horde = w.spawn("WalkerHorde", 520.0f, 400.0f, 0.0f, t);
	Object *shell = w.spawn("Shell", 440.0f, 440.0f, 0.0f, t);
	w.frames(2);
	REQUIRE(shell->getContain() == nullptr);
	const ContainModuleInterface::ContainedItemsList *items = horde->getContain()->getContainedItemsList();
	REQUIRE(items);
	REQUIRE(items->size() == 3u);
	for (Object *m : *items)
	{
		REQUIRE(m->getTeam() == t); // the horde's walkers are team members, newer than l1 .. l3
	}
	// retail: newest first the shell (skipped: TRANSPORT, no contain), the horde's walkers (each replaced by the horde: one entry {horde, 2}), the horde
	// (listed), l3, l2, l1 (1 each). Sorted: the horde, l3, l2, l1; the cart's 4 slots take the horde (2), l3 and l2; l1 fits nowhere.
	// Without the horde step the walkers (1 each) would take l3's and l2's room; without the duplicate test the horde would fill the cart; a shell taken
	// as an entry would take l2's place; the oldest first walk would pick l1 and l2
	run(e, act("TEAM_LOAD_TRANSPORTS", { sp(3, qual(t)) }));
	CHECK(ordered(l3, cart));
	CHECK(ordered(l2, cart));
	CHECK(idle(l1));
	CHECK(idle(shell));
	CHECK(horde->getContainedBy() == nullptr);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 TEAM_LOAD_TRANSPORTS (RW 0x7C8F1E): a team without a transport and an unknown team order nobody")
{
	const std::string objs = loadObjects();
	combattest::CombatWorld w(objs.c_str());
	w.combat().setAutoAcquireEnabled(false);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	TeamFactory &teams = w.logic->players().teams();
	Team *walkers = teams.createTeam(teams.initTeam("Walkers", w.playerOf('B'), true), true);
	REQUIRE(walkers);
	Object *a = w.spawn("Walker", 700.0f, 700.0f, 0.0f, walkers);
	Object *b = w.spawn("Troll", 740.0f, 700.0f, 0.0f, walkers);
	Object *cart = w.spawn("CartFour", 400.0f, 400.0f, 0.0f, w.teamA()); // another team's transport is not a space
	w.frames(2);
	run(e, act("TEAM_LOAD_TRANSPORTS", { sp(3, qual(walkers)) }));
	run(e, act("TEAM_LOAD_TRANSPORTS", { sp(3, "Nobody/Nothing") }));
	CHECK(idle(a));
	CHECK(idle(b));
	CHECK(idle(cart));
	CHECK(e.stats().unportedActions.empty());
}

namespace
{
// a two-slot transport and a one-slot rider (TransportContain RW 0x86A002 wants the rider's TransportSlotCount)
const char kGarrisonTeam[] =
	"Object GTRider\n"
	"  TransportSlotCount = 1\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 5\n"
	"  GeometryMinorRadius = 5\n"
	"  GeometryHeight = 20\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"    AutoAcquireEnemiesWhenIdle = No\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 20\n"
	"  End\n"
	"End\n"
	"Object GTFerry\n"
	"  TransportSlotCount = 1\n"
	"  KindOf = SELECTABLE TRANSPORT\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 25\n"
	"  GeometryMinorRadius = 25\n"
	"  GeometryHeight = 30\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"    AutoAcquireEnemiesWhenIdle = No\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  Behavior = TransportContain ModuleTag_Contain\n"
	"    Slots = 2\n"
	"    PassengerFilter = ANY +TRANSPORT\n"
	"    AllowAlliesInside = Yes\n"
	"    ObjectStatusOfContained = UNSELECTABLE ENCLOSED\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 20\n"
	"  End\n"
	"End\n"
	"Object GTBoat\n"
	"  KindOf = VEHICLE SELECTABLE TRANSPORT\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 25\n"
	"  GeometryMinorRadius = 25\n"
	"  GeometryHeight = 30\n"
	"  ArmorSet\n"
	"    Conditions = None\n"
	"    Armor = PlainArmor\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 500\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"    AutoAcquireEnemiesWhenIdle = No\n"
	"  End\n"
	"  Behavior = PhysicsBehavior ModuleTag_Physics\n"
	"  End\n"
	"  Behavior = TransportContain ModuleTag_Contain\n"
	"    Slots = 2\n"
	"    PassengerFilter = ANY +INFANTRY\n"
	"    AllowAlliesInside = Yes\n"
	"    ObjectStatusOfContained = UNSELECTABLE ENCLOSED\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 20\n"
	"  End\n"
	"End\n";
} // namespace

TEST_CASE("script4 TEAM_GARRISON_TEAM_INSTANTLY (RW 0x7C7998 -> RW 0x7C5E29 / 0x7C5DCE): both teams walked newest member first, the troops dealt out round "
		  "robin from a cursor that lives through the call; a contained troop is skipped, a member without a contain passed over, a full boat too")
{
	combattest::CombatWorld w(kGarrisonTeam);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	Player *alice = w.playerOf('A');
	TeamFactory &teams = w.logic->players().teams();
	Team *boats = teams.createTeam(teams.initTeam("Boats", alice, false), true);
	Team *troops = teams.createTeam(teams.initTeam("Troops", alice, false), true);
	Team *troops2 = teams.createTeam(teams.initTeam("Troops2", alice, false), true);
	REQUIRE(boats);
	REQUIRE(troops);
	REQUIRE(troops2);
	Object *cOld = w.unit("GTBoat", 'A', 300.0f, 300.0f);
	Object *sword = w.unit("Swordsman", 'A', 350.0f, 300.0f); // no contain: passed over
	Object *cNew = w.unit("GTBoat", 'A', 400.0f, 300.0f);
	Object *cOther = w.unit("GTBoat", 'A', 600.0f, 300.0f); // not in Boats
	for (Object *o : { cOld, sword, cNew })
	{
		o->setTeam(boats);
	}
	Object *r0 = w.unit("GTRider", 'A', 600.0f, 350.0f);
	Object *r1 = w.unit("GTRider", 'A', 300.0f, 350.0f);
	Object *r2 = w.unit("GTRider", 'A', 320.0f, 350.0f);
	Object *r3 = w.unit("GTRider", 'A', 340.0f, 350.0f);
	for (Object *o : { r0, r1, r2, r3 })
	{
		o->setTeam(troops);
	}
	Object *r4 = w.unit("GTRider", 'A', 360.0f, 350.0f);
	Object *r5 = w.unit("GTRider", 'A', 380.0f, 350.0f);
	for (Object *o : { r4, r5 })
	{
		o->setTeam(troops2);
	}
	cOther->getContain()->addToContain(r0); // already contained (Object + 0x27C): skipped (RW 0x7C7A53)
	REQUIRE(r0->getContainedBy() == cOther);
	w.frames(2);

	run(e, act("TEAM_GARRISON_TEAM_INSTANTLY", { sp(3, "Alice/NoSuchTeam"), sp(3, qual(boats)) }));
	run(e, act("TEAM_GARRISON_TEAM_INSTANTLY", { sp(3, qual(troops)), sp(3, "Alice/NoSuchTeam") }));
	CHECK(r1->getContainedBy() == nullptr);

	// retail order: boats [cNew, sword, cOld], troops [r3, r2, r1, r0]
	run(e, act("TEAM_GARRISON_TEAM_INSTANTLY", { sp(3, qual(troops)), sp(3, qual(boats)) }));
	CHECK(r3->getContainedBy() == cNew);  // cursor 0 -> 1
	CHECK(r2->getContainedBy() == cOld);  // the sword passed over, cursor -> 0
	CHECK(r1->getContainedBy() == cNew);  // round robin, not "fill the first boat first"
	CHECK(r0->getContainedBy() == cOther); // stays where it was
	CHECK(cNew->getContain()->getContainCount() == 2);
	CHECK(cOld->getContain()->getContainCount() == 1);

	// a second call starts at the first boat again: cNew is full, r5 goes to cOld, then nothing fits r4
	run(e, act("TEAM_GARRISON_TEAM_INSTANTLY", { sp(3, qual(troops2)), sp(3, qual(boats)) }));
	CHECK(r5->getContainedBy() == cOld);
	CHECK(r4->getContainedBy() == nullptr);
	CHECK(e.stats().unportedActions.empty());
}

TEST_CASE("script4 TEAM_GARRISON_TEAM_INSTANTLY: a team of two ferries that can carry each other, garrisoned into itself: the newer boards the older, the "
		  "older never enters its own passenger")
{
	combattest::CombatWorld w(kGarrisonTeam);
	startEngine(*w.logic);
	ScriptEngine &e = w.logic->scriptEngine();
	TeamFactory &teams = w.logic->players().teams();
	Team *ferries = teams.createTeam(teams.initTeam("Ferries", w.playerOf('A'), false), true);
	REQUIRE(ferries);
	Object *older = w.unit("GTFerry", 'A', 300.0f, 300.0f);
	Object *newer = w.unit("GTFerry", 'A', 400.0f, 300.0f);
	older->setTeam(ferries);
	newer->setTeam(ferries);
	REQUIRE(older->getContain()->isValidContainerFor(*newer, true, false)); // each can carry the other
	REQUIRE(newer->getContain()->isValidContainerFor(*older, true, false));
	w.frames(2);
	// newest first: the newer ferry skips itself and boards the older; the older's only candidate is the newer, which rides in it
	run(e, act("TEAM_GARRISON_TEAM_INSTANTLY", { sp(3, qual(ferries)), sp(3, qual(ferries)) }));
	CHECK(newer->getContainedBy() == older);
	CHECK(older->getContainedBy() == nullptr);
	CHECK(older->getContain()->getContainCount() == 1);
	CHECK(newer->getContain()->getContainCount() == 0);
	w.frames(2);
	CHECK(newer->getContainedBy() == older);
}

TEST_CASE("script4 TEAM_LOAD_TRANSPORTS: world teardown while a mobile cart holds a horde")
{
	const std::string objs = loadObjects();
	combattest::CombatWorld w(objs.c_str());
	w.combat().setAutoAcquireEnabled(false);
	startEngine(*w.logic);
	TeamFactory &teams = w.logic->players().teams();
	Team *t = teams.createTeam(teams.initTeam("Loaders", w.playerOf('A'), true), true);
	REQUIRE(t);
	Object *cart = w.spawn("CartFour", 400.0f, 400.0f, 0.0f, t);
	Object *horde = w.spawn("WalkerHorde", 520.0f, 400.0f, 0.0f, t);
	REQUIRE(cart);
	REQUIRE(horde);
	w.frames(2);
	SUBCASE("direct order")
	{
		horde->getAIUpdateInterface()->aiEnterObject(cart, CMD_FROM_SCRIPT);
	}
	SUBCASE("script order")
	{
		run(w.logic->scriptEngine(), act("TEAM_LOAD_TRANSPORTS", { sp(3, qual(t)) }));
	}
	REQUIRE(horde->getContainedBy() == cart);
	// End the world without another tick so the horde enter state exits from the AI destructor.
}
