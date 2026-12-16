// OpenBFME. Tests of the script condition TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF (RotWK condition 170, RW 0x7EB894 -> RW 0x7E6A0C -> Team
// RW 0x7A04BC) and of the map script parser's KindOf parameter step (RW 0x7B67C3 .. 0x7B68E8). Synthetic data, no retail files.
#include "doctest.h"
#include "LogicTestUtil.h"
#include "MapTestUtil.h"
#include "ScriptTestUtil.h"

#include "Common/Team.h"
#include "Common/Thing/KindOfTokens.h"
#include "GameClient/MapChunks.h"
#include "GameClient/MapUtil.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/ScriptEngine/ScriptConditions.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

using namespace scripttest;

namespace
{
const char kFewerIni[] = "Object TFInfantry\n"
						 "  KindOf = SELECTABLE INFANTRY\n"
						 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
						 "End\n"
						 "Object TFHero\n"
						 "  KindOf = SELECTABLE INFANTRY HERO\n"
						 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
						 "End\n"
						 "Object TFTower\n"
						 "  KindOf = SELECTABLE STRUCTURE\n"
						 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 500\n  End\n"
						 "End\n";

int kindOf(const char *name)
{
	const int b = ObjectTemplateInfoBuilder::kindOfIndex(name);
	REQUIRE(b >= 0); // tolerance: a name of the KindOf table (-1 is unknown); the cases compare the exact indices
	return b;
}

struct FewerFx
{
	ScriptGame g;
	FewerFx()
	{
		LogicModules::registerAll(g.lw.w.modules);
		g.lw.logic->settings().bodyThresholdsLoaded = true; // ActiveBody's default thresholds (GameData)
		g.lw.logic->settings().unitDamagedThreshold = 0.7f;
		g.lw.logic->settings().unitReallyDamagedThreshold = 0.35f;
		const std::string err = g.lw.w.load(kFewerIni, INI_LOAD_OVERWRITE, "team_fewer_kindof.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		g.start();
	}
	Object *add(const char *name, const char *player = "Alice") { return g.lw.make(name, g.lw.teamOf(player)); }
	bool fewer(int count, int kindOfBit, const std::string &teamName = "Alice/teamAlice")
	{
		return ScriptConditions::evaluate(g.engine(), cond("TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF", { sp(3, teamName), ip(0, count), ip(27, kindOfBit) }));
	}
};
} // namespace

TEST_CASE("team fewer kindof: true when the count parameter is LESS than the team's members of the KindOf (RW 0x7E6A4C setl), despite the name")
{
	FewerFx f;
	const int infantry = kindOf("INFANTRY");
	// an empty team: 0 members, so only a negative parameter is less
	CHECK_FALSE(f.fewer(0, infantry));
	CHECK(f.fewer(-1, infantry));
	REQUIRE(f.add("TFInfantry"));
	REQUIRE(f.add("TFInfantry"));
	REQUIRE(f.add("TFHero"));
	REQUIRE(f.add("TFTower"));
	// three INFANTRY members (the hero is INFANTRY too)
	CHECK(f.fewer(0, infantry));
	CHECK(f.fewer(2, infantry));
	CHECK_FALSE(f.fewer(3, infantry));
	CHECK_FALSE(f.fewer(5, infantry));
	// one HERO, one STRUCTURE, no CAVALRY
	CHECK(f.fewer(0, kindOf("HERO")));
	CHECK_FALSE(f.fewer(1, kindOf("HERO")));
	CHECK(f.fewer(0, kindOf("STRUCTURE")));
	CHECK_FALSE(f.fewer(0, kindOf("CAVALRY")));
	// the condition is ported: it never reaches the unported count (S-1180)
	CHECK(f.g.engine().stats().unportedConditions.count("TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF") == 0);
}

TEST_CASE("team fewer kindof: dead members count, UNDER_CONSTRUCTION ones do not, other teams' objects do not (RW 0x7A04BC(kindOf, 0, 1))")
{
	FewerFx f;
	const int infantry = kindOf("INFANTRY");
	Object *a = f.add("TFInfantry");
	Object *b = f.add("TFInfantry");
	REQUIRE(a);
	REQUIRE(b);
	REQUIRE(f.add("TFInfantry", "Bob"));
	REQUIRE(f.add("TFInfantry", "Bob"));
	CHECK(f.fewer(1, infantry));
	CHECK_FALSE(f.fewer(2, infantry));
	// the dead test (+ 0x458 bit 0) is off: a dead member that is still on the team's list counts
	a->friend_setEffectivelyDead(true);
	REQUIRE(a->getTeam() == f.g.lw.teamOf("Alice"));
	CHECK(f.fewer(1, infantry));
	// status 2 (UNDER_CONSTRUCTION, RW 0x44DDEC(2)) is skipped
	b->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	CHECK_FALSE(f.fewer(1, infantry));
	CHECK(f.fewer(0, infantry));
	b->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	CHECK(f.fewer(1, infantry));
	// Bob's two do not count for Alice's team, and count for Bob's
	CHECK(f.fewer(1, infantry, "Bob/teamBob"));
	CHECK_FALSE(f.fewer(2, infantry, "Bob/teamBob"));
}

TEST_CASE("team fewer kindof: an unknown team is false; a KindOf index outside the mask counts nothing")
{
	FewerFx f;
	REQUIRE(f.add("TFInfantry"));
	CHECK_FALSE(f.fewer(-1, kindOf("INFANTRY"), "Alice/noSuchTeam"));
	CHECK_FALSE(f.fewer(0, -1));
	CHECK_FALSE(f.fewer(0, 224));
	CHECK_FALSE(f.fewer(0, 100000));
}

TEST_CASE("team fewer kindof: the parser finds a KindOf parameter again by its name (RW 0x7B67C3); an unknown name keeps its index (S-7710)")
{
	using namespace maptest;
	Toc t;
	auto param = [](W &w, int type, int i, float r, const std::string &str) { w.i32(type).i32(i).f32(r).astr(str); };
	auto condition = [&](int stored, const std::string &kindOfName) {
		W w;
		w.i32(170).i32(t.key("TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF", 3)).i32(3);
		param(w, 3, 0, 0, "<This Team>");
		param(w, 0, 5, 0, "");
		param(w, 27, stored, 0, kindOfName);
		w.i32(1).i32(0);
		return chunk(t, "Condition", 5, w.b);
	};
	// the retail library's HERO stored as 89 (INERT), a lower-case name, an empty name, the legacy names, and an unknown name
	const struct
	{
		int stored;
		const char *name;
	} rows[] = { { 89, "HERO" }, { 3, "structure" }, { 7, "" }, { 50, "CRUSHER" }, { 51, "Crushable" }, { 52, "OVERLAPPABLE" }, { 12, "CASH_GENERATOR" },
				 { 13, "MISSILE" }, { 42, "NOT_A_KINDOF" } };
	Bytes conds;
	for (const auto &r : rows)
	{
		conds = cat(conds, condition(r.stored, r.name));
	}
	W sh;
	sh.astr("S").astr("").astr("").astr("").u8(1).u8(0).u8(1).u8(1).u8(1).u8(0).i32(0);
	Bytes scr = chunk(t, "Script", 2, cat(sh.b, chunk(t, "OrCondition", 1, conds)));
	Bytes psl = chunk(t, "PlayerScriptsList", 6, chunk(t, "ScriptList", 1, scr));
	LoadedMap m;
	std::string err;
	MapReadOptions opt;
	REQUIRE_MESSAGE(MapReader::load(file(t, psl), "synthetic.map", opt, m, &err), err);
	REQUIRE(m.playerScripts.lists.size() == 1);
	REQUIRE(m.playerScripts.lists[0].items.size() == 1);
	const Script &s = *m.playerScripts.lists[0].items[0].script;
	REQUIRE(s.orConditions.size() == 1);
	const std::vector<ScriptCondition> &c = s.orConditions[0].conditions;
	REQUIRE(c.size() == 9);
	auto kind = [&](size_t i) -> const ScriptParameter & {
		CHECK(c[i].resolved == 170);
		REQUIRE(c[i].params.size() == 3);
		CHECK(c[i].params[2].type == 27);
		return c[i].params[2];
	};
	CHECK(kind(0).intValue == kindOf("HERO")); // 90, not the stored 89
	CHECK(kindOf("HERO") != 89);
	CHECK(kind(0).stringValue == "HERO");
	CHECK(kind(1).intValue == kindOf("STRUCTURE"));
	CHECK(kind(1).stringValue == "structure"); // the string is kept as written
	CHECK(kind(2).intValue == 7);
	CHECK(kind(2).stringValue == KindOfTokens::names()[7]); // an empty name takes the stored index's name
	CHECK(kind(3).intValue == 0); // the first table name already differs: index 0
	CHECK(kind(4).intValue == 0);
	CHECK(kind(5).intValue == 0);
	CHECK(kind(6).intValue == 12); // the stored index stays
	CHECK(kind(6).stringValue == "SUPPLY_GATHERING_CENTER");
	CHECK(kind(7).intValue == kindOf("SMALL_MISSILE"));
	CHECK(kind(7).stringValue == "SMALL_MISSILE");
	CHECK(kind(8).intValue == 42); // S-7710: retail throws ERROR_BUG here, the port keeps the stored index
	CHECK(kind(8).stringValue == "NOT_A_KINDOF");
}

TEST_CASE("team fewer kindof: a KindOf name the parser did not find is reported (S-7710); a known, legacy or empty name is not")
{
	FewerFx f;
	auto eval = [&](const char *name) {
		ScriptParameter k = ip(27, kindOf("STRUCTURE"));
		k.stringValue = name;
		return ScriptConditions::evaluate(f.g.engine(), cond("TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF", { sp(3, "Alice/teamAlice"), ip(0, 0), k }));
	};
	auto reported = [&] {
		unsigned long long n = 0;
		for (const auto &e : f.g.engine().stats().notes)
		{
			n += e.first.rfind("[S-7710]", 0) == 0 ? e.second : 0;
		}
		return n;
	};
	eval("STRUCTURE");
	eval("crusher");
	eval("");
	CHECK(reported() == 0);
	eval("NOT_A_KINDOF");
	CHECK(f.g.engine().stats().notes.count("[S-7710] TEAM_HAS_FEWER_THAN_X_UNITS_WITH_KINDOF: the KindOf name 'NOT_A_KINDOF' is not in the KindOf table; "
										   "the stored index counts (retail does not load the map, RW 0x7B68CB)") == 1);
	CHECK(reported() == 1);
}
