// OpenBFME tests: what a game does before its first frame, in the original's order. The scripts' first evaluation frames (ScriptEngine::newMap RW 0x607630 -> 0x605E03),
// the music library's logic draws (RW 0x73173A), the objects made after the map's (RW 0x62F397) and the players' spell books (RW 0x6A850B). The expected ids and
// positions of the retail case were recorded from the original RotWK 2.01 running the same match. GPL-3.0.

#include "doctest.h"

#include "ObjectTestUtil.h"
#include "ScriptTestUtil.h"
#include "StartTestUtil.h"

#include "Common/RandomValue.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameClient/LogicSnapshot.h"
#include "GameClient/MapObjectDrawables.h"
#include "GameLogic/Map/TerrainLogic.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/Object.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <array>
#include <cstdio>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

using namespace scripttest;

namespace
{
std::unique_ptr<Script> delayed(const std::string &name, const std::string &counter, int seconds)
{
	auto s = script(name, { { cond("CONDITION_TRUE", {}) } }, { act("INCREMENT_COUNTER", { ip(0, 1), sp(4, counter) }) });
	s->delayEvaluationSeconds = seconds;
	return s;
}

// the draws of the log with this line, as "low..high"
std::vector<std::string> boundsAt(const GameLogicRandom &random, int line)
{
	std::vector<std::string> out;
	for (const GameLogicRandom::Call &c : random.callLog())
	{
		if (c.line == line)
		{
			out.push_back(std::to_string(c.lo) + ".." + std::to_string(c.hi));
		}
	}
	return out;
}
} // namespace

TEST_CASE("game start: every script with a delay is first evaluated on a drawn frame, one draw per script name of a side (RW 0x605E03)")
{
	ScriptGame g;
	g.lists[1].items.push_back(item(delayed("a", "a", 1)));
	g.lists[1].items.push_back(item(delayed("plain", "plain", 0))); // no delay: no draw, runs from the first frame
	g.lists[1].items.push_back(item(delayed("b", "b", 30)));
	g.lists[1].items.push_back(item(delayed("a", "second", 1))); // the name index holds the first script of a name only: no draw
	g.lists[2].items.push_back(item(delayed("a", "a", 1)));      // another side's index
	g.lw.logic->random().enableCallLog(true);
	g.start();
	const std::vector<GameLogicRandom::Call> log = g.lw.logic->random().callLog();
	REQUIRE(log.size() == 3);
	CHECK(boundsAt(g.lw.logic->random(), 0xAB4) == std::vector<std::string>{ "0..10", "0..10", "0..10" });
	const int first = log[0].result;
	for (int frame = 1; frame <= 11; ++frame)
	{
		g.frame();
		INFO("frame " << frame << " drawn " << first);
		// from the drawn frame on, then every five frames (RW 0x60A1A6); frame 1 is the first a script can run on
		const int start = first < 1 ? 1 : first;
		const int expected = frame < start ? -999 : 1 + (frame - start) / 5;
		CHECK(g.counter("Alice/a") == expected);
		CHECK(g.counter("Alice/plain") == frame);
	}
}

TEST_CASE("game start: a War of the Ring battle draws a script's first frame from its own delay (RW 0x605E03, line 0xAB9)")
{
	ScriptGame g;
	g.lists[1].items.push_back(item(delayed("a", "a", 7)));
	std::vector<ScriptEngine::SideScripts> sides(1);
	sides[0].sideName = "Alice";
	sides[0].lists.push_back(&g.lists[1]);
	g.lw.logic->random().enableCallLog(true);
	g.engine().newGame(sides, nullptr, nullptr, true);
	CHECK(boundsAt(g.lw.logic->random(), 0xAB4).empty());
	CHECK(boundsAt(g.lw.logic->random(), 0xAB9) == std::vector<std::string>{ "0..7" });
}

TEST_CASE("game start: the music library's scripts belong to the first side without a name and make their logic draws only (RW 0x73173A, 0x609092)")
{
	ScriptGame g;
	ScriptList music;
	music.items.push_back(item(delayed("track", "track", 2)));
	music.items.push_back(item(script("start", { { cond("CONDITION_TRUE", {}) } }, { act("SET_RANDOM_MSEC_TIMER", { sp(4, "wait"), rp(3.0f), rp(9.0f) }) }, {}, true)));
	g.lists[1].items.push_back(item(delayed("a", "a", 1)));
	const char *names[] = { "Alice", "", "Bob" };
	std::vector<ScriptEngine::SideScripts> sides(3);
	for (size_t i = 0; i < 3; ++i)
	{
		sides[i].sideName = names[i];
	}
	sides[2].lists.push_back(&g.lists[1]);
	g.lw.logic->random().enableCallLog(true);
	SUBCASE("a side without a name")
	{
		// inactive, uncalled subroutine, and delayed music scripts must not draw in musicStartDraws(); a subroutine reached via CALL_SUBROUTINE does draw,
		// and a duplicate name shared with the empty side draws once
		auto off = script("off", { { cond("CONDITION_TRUE", {}) } }, { act("SET_RANDOM_MSEC_TIMER", { sp(4, "offw"), rp(1.0f), rp(2.0f) }) }, {}, true, false);
		auto uncalledSub = script("uncalledSub", { { cond("CONDITION_TRUE", {}) } }, { act("SET_RANDOM_MSEC_TIMER", { sp(4, "subw"), rp(1.0f), rp(2.0f) }) }, {}, true);
		uncalledSub->isSubroutine = true;
		auto calledSub = script("calledSub", { { cond("CONDITION_TRUE", {}) } }, { act("SET_RANDOM_MSEC_TIMER", { sp(4, "csubw"), rp(10.0f), rp(20.0f) }) }, {}, true);
		calledSub->isSubroutine = true;
		auto caller = script("caller", { { cond("CONDITION_TRUE", {}) } }, { act("CALL_SUBROUTINE", { sp(4, "calledSub") }) }, {}, true);
		auto later = script("later", { { cond("CONDITION_TRUE", {}) } }, { act("SET_RANDOM_MSEC_TIMER", { sp(4, "latw"), rp(1.0f), rp(2.0f) }) }, {}, true);
		later->delayEvaluationSeconds = 2;
		music.items.push_back(item(std::move(off)));
		music.items.push_back(item(std::move(uncalledSub)));
		music.items.push_back(item(std::move(calledSub)));
		music.items.push_back(item(std::move(caller)));
		music.items.push_back(item(std::move(later)));
		ScriptList emptySide;
		emptySide.items.push_back(item(delayed("track", "track", 2))); // same name as music's "track": single per-side name index draws once
		sides[1].lists.push_back(&emptySide);
		g.engine().newGame(sides, nullptr, nullptr, false, { &music });
		// 3 unique delayed scripts total: emptySide/music "track" (1), music "later" (1), Bob "a" (1)
		CHECK(boundsAt(g.lw.logic->random(), 0xAB4) == std::vector<std::string>{ "0..10", "0..10", "0..10" });
		CHECK(boundsAt(g.lw.logic->random(), 0x9FC).empty());
		g.frame();
		CHECK(boundsAt(g.lw.logic->random(), 0x9FC) == std::vector<std::string>{ "3..9", "10..20" });
		g.frame();
		CHECK(boundsAt(g.lw.logic->random(), 0x9FC) == std::vector<std::string>{ "3..9", "10..20" }); // once, in the first script update
		CHECK(g.counter("wait") == -999);                                                             // the client's scripts own the timer
	}
	SUBCASE("every side named: no music")
	{
		sides[1].sideName = "Carol";
		g.engine().newGame(sides, nullptr, nullptr, false, { &music });
		g.frame();
		CHECK(boundsAt(g.lw.logic->random(), 0xAB4) == std::vector<std::string>{ "0..10" });
		CHECK(boundsAt(g.lw.logic->random(), 0x9FC).empty());
	}
}

TEST_CASE("game start: a map object's GenericAIObjectType decides its template, whatever its name (RW 0x70EF74)")
{
	objtest::World w;
	REQUIRE(w.load("Object WallHubTemplate\n  KindOf = STRUCTURE\nEnd\nObject ExpansionLocatorTemplate\n  KindOf = STRUCTURE\nEnd\n"
				   "Object Rock\n  KindOf = STRUCTURE\nEnd\n").empty());
	LoadedMap map;
	map.heightMap.m_width = map.heightMap.m_height = 50;
	map.heightMap.m_dataSize = 50 * 50;
	map.heightMap.m_data.assign(50 * 50, (std::uint16_t)256);
	map.chunks.hasObjectsList = true;
	const int types[] = { 0, 1, 2, -1 }; // -1: the property is not there
	for (int type : types)
	{
		MapObject o;
		o.m_objectName = "Rock";
		o.m_location = { 50.0f, 50.0f, 0.0f };
		if (type >= 0)
		{
			o.m_properties.setInt("GenericAIObjectType", type);
		}
		map.chunks.objects.push_back(o);
	}
	map.chunks.objects[0].m_objectName = "*GenericAIObjects/GenericAIObject"; // the name every retail map gives them, no template's
	TerrainLogic terrain;
	terrain.init(map.heightMap, map.chunks, nullptr);
	MapObjectDrawables out;
	MapObjectCreation::build(map, "test", w.things, terrain, MapObjectOptions(), out);
	CHECK(out.report.byFate[MAPOBJ_GENERIC_AI] == 0);
	std::vector<std::string> made;
	for (const MapObjectDrawable &d : out.drawables)
	{
		made.push_back(d.info->name);
	}
	CHECK(made == std::vector<std::string>{ "WallHubTemplate", "ExpansionLocatorTemplate", "Rock", "Rock" });
	CHECK(out.report.errors.empty());
	// missing WallHubTemplate / ExpansionLocatorTemplate reports a named error instead of falling through silently
	objtest::World bare;
	REQUIRE(bare.load("Object Rock\n  KindOf = STRUCTURE\nEnd\n").empty());
	MapObjectDrawables missing;
	MapObjectCreation::build(map, "test", bare.things, terrain, MapObjectOptions(), missing);
	CHECK(missing.report.byFate[MAPOBJ_GENERIC_AI] == 2);
	CHECK(missing.report.errors == std::vector<std::string>{
		"object 0 '*GenericAIObjects/GenericAIObject': missing GenericAIObjectType template 'WallHubTemplate'",
		"object 1 'Rock': missing GenericAIObjectType template 'ExpansionLocatorTemplate'",
	});
}

TEST_CASE("game start: fixed tree stand-in ids stay out of GameLogic's dense id table and allocator (RW 0x62F397)")
{
	logictest::LogicWorld lw;
	REQUIRE(lw.w.load("Object TheOneTree\n  KindOf = TREE\nEnd\n").empty());
	const ThingTemplate *tt = lw.w.things.findTemplate("TheOneTree");
	REQUIRE(tt != nullptr);
	Player *neutral = lw.players.getNeutralPlayer();
	REQUIRE(neutral != nullptr);
	Object *tree = lw.logic->newObject(tt, neutral->getDefaultTeam(), ObjectStatusMaskType(), (ObjectID)99999999);
	REQUIRE(tree != nullptr);
	CHECK(lw.logic->findObjectByID((ObjectID)99999999) == tree);
	CHECK(lw.logic->idTableSizeForTest() == 0); // fixed tree ids must not resize m_objectsById to 100M entries
	CHECK(lw.logic->getNextObjectID() == (ObjectID)1);
	lw.logic->destroyObject(tree);
	lw.logic->runLogicFrame();
	CHECK(lw.logic->findObjectByID((ObjectID)99999999) == nullptr);
	// explicit id right below the tree range skips past the four fixed ids
	lw.logic->noteExplicitObjectID((ObjectID)0x5F5E0FB);
	CHECK(lw.logic->getNextObjectID() == (ObjectID)0x5F5E100);
	CHECK(lw.logic->allocateObjectID() == (ObjectID)0x5F5E100);
}

TEST_CASE("retail game start: the objects after the map's have the original's ids, order and places (Evendim, Men against a brutal Mordor)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	std::vector<MapCacheEntry> maps;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s->mount->fs, maps, &error), error);
	const PlayerTemplateStore &store = s->world->setupPlayerTemplates();
	NewGameMessage message;
	message.game.mapName = "maps/map mp evendim/map mp evendim.map";
	message.game.seed = 1234;
	const std::array<std::pair<const char *, SlotState>, 2> players{ { { "FactionMen", SLOT_PLAYER }, { "FactionMordor", SLOT_BRUTAL_AI } } };
	for (int i = 0; i < 2; ++i)
	{
		SkirmishGameSlot &slot = message.game.slots[i];
		slot.state = players[(size_t)i].second;
		slot.name = u"Player";
		slot.startPos = i + 1;
		slot.teamNumber = i;
		slot.color = i;
		for (int t = 0; t < store.getPlayerTemplateCount(); ++t)
		{
			if (store.getNthPlayerTemplate(t)->getName() == players[(size_t)i].first)
			{
				slot.playerTemplate = t;
			}
		}
	}
	NewGameStart start(RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE_MESSAGE(NewGame::prepareNewGame(message, store, s->settings, maps, RandomAlgorithm::RotWK_GameDat_LCG, start, &error), error);
	ArchiveW3DFileSource source(*s->mount->fs);
	WW3DAssetManager assets(source);
	LiveGame game(*s->world, *s->mount->fs, assets, s->options);
	LiveGame::Options o;
	o.start = &start;
	REQUIRE_MESSAGE(game.load(o, &error), error);
	const auto line = [&](unsigned id) -> std::string {
		const Object *obj = game.logic().findObjectByID((ObjectID)id);
		if (!obj)
		{
			return "none";
		}
		char b[128];
		std::snprintf(b, sizeof(b), "%s %.4f %.4f %.4f", obj->getTemplate()->getName().c_str(), (double)obj->getPosition()->x, (double)obj->getPosition()->y, (double)obj->getPosition()->z);
		return b;
	};
	CHECK(line(99999999) == "TheOneTree 0.0000 0.0000 0.0000");
	CHECK(line(99999998) == "TheNonInteractableTree 0.0000 0.0000 0.0000");
	CHECK(line(99999997) == "TheHarvestableTree 0.0000 0.0000 0.0000");
	CHECK(line(99999996) == "TheGrabbableTree 0.0000 0.0000 0.0000");
	CHECK(line(81) == "MoriarGoblinLair 3971.1765 2617.5217 71.7477"); // the map's last object
	CHECK(line(82) == "MenFortress 2672.8081 4581.5747 80.0000");
	CHECK(line(83) == "MenPorter 2765.4395 4490.3584 80.0000");
	CHECK(line(84) == "MenPorter 2835.4426 4461.3667 80.0000");
	CHECK(line(85) == "MordorFortress 4457.6973 4440.8525 80.0000");
	CHECK(line(86) == "MordorPorter 4630.5000 4270.5000 80.0000");
	CHECK(line(87) == "MordorPorter 4590.5000 4310.5000 80.0000");
	CHECK(line(88) == "MenSpellBook 0.0000 0.0000 0.0000");
	CHECK(line(89) == "MordorSpellBook 0.0000 0.0000 0.0000");
	// LiveGame::load() runs frame 1: the lairs' creeps and the two castles' parts, with the original's ids, order and places (RotWK 2.01's own object list after its
	// frame 1 of this game: the map, the seed, Men and a brutal Mordor as above). A castle's citadel is followed by its worker
	// pin: accuracy/construction-dozer-action: the two workers (ids 109 and 118) are new: the castles make their parts with the plots' function, which tells the
	// structure's GettingBuiltBehavior (RW 0x858701 -> RW 0x6AAF3B / BFME2 0x85569D); without them the next id was 117
	const char *const original[] = {
		"BarrowWight_Slaved 2688.3750 2677.0400 70.0000",
		"BarrowWight_Slaved 2297.8733 2677.9417 70.0000",
		"BarrowWight_Slaved 2266.8428 2325.2810 70.0000",
		"BarrowWight_Slaved 2704.1777 2295.4688 70.0000",
		"MordorGoblinSwordsman_Slaved 1059.9318 3849.2275 58.0078",
		"MordorGoblinSwordsman_Slaved 3901.4255 4038.3440 58.0078",
		"MordorGoblinSwordsman_Slaved 2479.8848 1033.3621 58.0078",
		"MordorGoblinSwordsman_Slaved 3948.4475 1153.7815 58.0078",
		"MordorGoblinSwordsman_Slaved 1178.6960 1040.5748 58.0078",
		"MordorGoblinSwordsman_Slaved 1048.1298 2445.7812 58.2246",
		"MordorGoblinSwordsman_Slaved 2536.3040 3983.4341 58.0078",
		"MordorGoblinSwordsman_Slaved 3991.1765 2617.5217 71.7477",
		"MenFortressExpansionPadSide 2716.6487 4625.4155 80.0000",
		"MenFortressExpansionPadSide 2628.9675 4537.7339 80.0000",
		"MenFortressExpansionPadCorner 2582.2983 4581.5747 80.0000",
		"MenFortressExpansionPadCorner 2672.8081 4491.0649 80.0000",
		"MenFortressExpansionPadCorner 2672.8081 4672.0845 80.0000",
		"MenFortressExpansionPadCorner 2763.3179 4581.5747 80.0000",
		"MenFortressCitadel 2672.8081 4581.5747 80.0000",
		"GondorWorkerNoSelect 2672.8081 4581.5747 80.0000",
		"MordorFortressExpansionPadCorner 4376.7500 4359.9053 80.0000",
		"MordorFortressExpansionPadCorner 4376.7500 4521.7998 80.0000",
		"MordorFortressExpansionPadCorner 4538.6470 4521.8022 80.0000",
		"MordorFortressExpansionPadCorner 4457.2017 4570.2524 80.0000",
		"MordorFortressExpansionPadCorner 4328.7930 4440.8525 80.0000",
		"MordorFortressExpansionPadCorner 4457.6973 4311.9482 80.0000",
		"MordorFortressExpansionPadCorner 4586.6016 4440.8525 80.0000",
		"MordorFortressCitadel 4457.6973 4440.8525 80.0000",
		"MordorWorkerNoSelect 4457.6973 4440.8525 80.0000",
	};
	for (unsigned i = 0; i < 29; ++i)
	{
		CHECK(line(90 + i) == original[i]);
	}
	// the trees' ids lie outside the counter, a saved game takes them back, and the render snapshot finds them beside its direct table
	CHECK(game.logic().getNextObjectID() == (ObjectID)119);
	CHECK(game.logic().idTableSizeForTest() < 1000u); // tolerance: dense table stays proportional to nextObjectID (119), never 100M for tree stand-in ids
	std::vector<std::uint8_t> saved;
	REQUIRE_MESSAGE(game.logic().saveSnapshot(saved, &error), error);
	REQUIRE_MESSAGE(game.loadSnapshot(saved, &error), error);
	CHECK(line(99999999) == "TheOneTree 0.0000 0.0000 0.0000");
	CHECK(game.logic().getNextObjectID() == (ObjectID)119);
	CHECK(game.logic().idTableSizeForTest() < 1000u); // tolerance: dense table stays proportional to nextObjectID (119), never 100M for tree stand-in ids
	std::vector<std::uint8_t> resaved;
	REQUIRE_MESSAGE(game.logic().saveSnapshot(resaved, &error), error);
	CHECK(resaved == saved);
	const std::shared_ptr<const LogicSnapshot> drawn = LogicSnapshot::build(game.logic(), nullptr, false, 0);
	CHECK(drawn->idToIndex.size() == 119);
	for (unsigned id : { 82u, 89u, 99999996u, 99999999u })
	{
		REQUIRE(drawn->find((ObjectID)id));
		CHECK(drawn->find((ObjectID)id)->id == (ObjectID)id);
	}
	CHECK_FALSE(drawn->find((ObjectID)119));
	CHECK_FALSE(drawn->find((ObjectID)99999995));
	// LiveGame::presentedObjectPosition: present tree id -> 1, destroyed tree id -> 0 (gone, not -1 "newer than snapshot")
	game.refreshClient(0.0, 1.0);
	Coord3D treePos{};
	CHECK(game.presentedObjectPosition((ObjectID)99999999, treePos) == 1);
	CHECK(game.presentedObjectPosition((ObjectID)119, treePos) == -1);
	Object *oneTree = game.logic().findObjectByID((ObjectID)99999999);
	REQUIRE(oneTree != nullptr);
	game.logic().destroyObject(oneTree);
	game.advance(0.2);
	game.refreshClient(0.0, 1.0);
	CHECK(game.presentedObjectPosition((ObjectID)99999999, treePos) == 0);
}

TEST_CASE("retail game start: SidesList leadByte == 0 (map wor erebor) and War of the Ring battles skip the music script library (RW 0x62FBA5 .. 0x62FBC2)")
{
	OPENBFME_REQUIRE_START(s);
	std::string error;
	std::vector<MapCacheEntry> maps;
	REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s->mount->fs, maps, &error), error);
	const PlayerTemplateStore &store = s->world->setupPlayerTemplates();
	auto setupFor = [&](const char *mapPath, bool wotr) {
		NewGameMessage message;
		message.game.mapName = mapPath;
		message.game.seed = 1234;
		message.livingWorldBattle.active = wotr;
		const std::array<std::pair<const char *, SlotState>, 2> players{ { { "FactionMen", SLOT_PLAYER }, { "FactionMordor", SLOT_BRUTAL_AI } } };
		for (int i = 0; i < 2; ++i)
		{
			SkirmishGameSlot &slot = message.game.slots[i];
			slot.state = players[(size_t)i].second;
			slot.name = u"Player";
			slot.startPos = i;
			slot.teamNumber = i;
			slot.color = i;
			for (int t = 0; t < store.getPlayerTemplateCount(); ++t)
			{
				if (store.getNthPlayerTemplate(t)->getName() == players[(size_t)i].first)
				{
					slot.playerTemplate = t;
				}
			}
		}
		NewGameStart start(RandomAlgorithm::RotWK_GameDat_LCG);
		REQUIRE_MESSAGE(NewGame::prepareNewGame(message, store, s->settings, maps, RandomAlgorithm::RotWK_GameDat_LCG, start, &error), error);
		ArchiveW3DFileSource source(*s->mount->fs);
		WW3DAssetManager assets(source);
		LiveGame game(*s->world, *s->mount->fs, assets, s->options);
		LiveGame::Options o;
		o.start = &start;
		o.logRandomCalls = true;
		REQUIRE_MESSAGE(game.load(o, &error), error);
		return std::tuple<bool, std::uint8_t, bool, std::vector<std::string>>{
			game.map().sides.hasLeadByte, game.map().sides.leadByte, game.logic().scriptEngine().hasMusicScripts(), boundsAt(game.logic().random(), 0x9FC)
		};
	};
	// Evendim skirmish has SidesList leadByte == 1 (RW 0x62FBBA): music scripts load and ___MusicScript_PhaseInit draws SET_RANDOM_MSEC_TIMER 600..900 on frame 1 (RW 0x609092)
	const auto evendimSkirmish = setupFor("maps/map mp evendim/map mp evendim.map", false);
	CHECK(std::get<0>(evendimSkirmish) == true);
	CHECK(std::get<1>(evendimSkirmish) == 1);
	CHECK(std::get<2>(evendimSkirmish) == true);
	CHECK(std::get<3>(evendimSkirmish) == std::vector<std::string>{ "600..900" });
	// Erebor has SidesList leadByte == 0 (RW 0x62FBBA): must skip music scripts
	const auto ereborSkirmish = setupFor("maps/map wor erebor/map wor erebor.map", false);
	CHECK(std::get<0>(ereborSkirmish) == true);
	CHECK(std::get<1>(ereborSkirmish) == 0);
	CHECK(std::get<2>(ereborSkirmish) == false);
	CHECK(std::get<3>(ereborSkirmish).empty());
	// Evendim War of the Ring battle (livingWorldBattle.active == true, RW 0x62FBA7): must skip music scripts even with leadByte == 1
	const auto evendimWotr = setupFor("maps/map mp evendim/map mp evendim.map", true);
	CHECK(std::get<0>(evendimWotr) == true);
	CHECK(std::get<1>(evendimWotr) == 1);
	CHECK(std::get<2>(evendimWotr) == false);
	CHECK(std::get<3>(evendimWotr).empty());
}
