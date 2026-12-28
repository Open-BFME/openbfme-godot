// OpenBFME unit tests. GPL-3.0.
// The skirmish AI's three build tactics (GameLogic/SkirmishAI/AIBuildTactics.h): StructureCreep in both editions, FarmBuilder and LumberMillBuild in RotWK.
// The expectations are the binary facts listed in that header (RW 0x..., BFME2 0x...), never this engine's own output. Synthetic INI only, no game files.
#include "doctest.h"

#include "CombatTestUtil.h"
#include "ProdTestUtil.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Map/TerrainTrees.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SkirmishAI/AIBaseBuilder.h"
#include "GameLogic/SkirmishAI/AIBuildTactics.h"
#include "GameLogic/SkirmishAI/AITacticalAI.h"
#include "GameLogic/SkirmishAI/SkirmishAIData.h"
#include "GameLogic/SkirmishAI/SkirmishAIManager.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace
{
const char kArmy[] = "SkirmishAIData TheSkirmishAIData\n DisableWallBuilding = Yes\n DisableEconomyBuilding = Yes\nEnd\n"
					 "ArmyDefinition BetaArmy\n Side = Beta\n SecondsTillTargetsCanExpire = 100000\n"
					 " OffensiveBuildings = BetaStatue BetaTower\n ScavangedResourceBuildings = BetaMill\n"
					 " AIEconomyAssigment\n  TemplateName = BetaFarm\n End\n"
					 " AIWallNodeAssignment\n  TemplateName = None\n End\n"
					 "End\n"
					 "AIDozerAssignment BetaDozer\n Side = Beta\n Unit = BetaPorter\nEnd\n";

std::string structure(const std::string &name, const std::string &kinds, const std::string &extra = "")
{
	return "Object " + name + "\n  KindOf = STRUCTURE SELECTABLE IMMOBILE " + kinds +
		"\n  Geometry = CYLINDER\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
		"  BuildCost = 100\n  BuildTime = 2.0\n"
		"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 400\n  End\n"
		"  Behavior = GettingBuiltBehavior ModuleTag_GB\n    SpawnTimer = 1\n  End\n" +
		extra + "End\n";
}

std::string walker(const std::string &name, const std::string &kinds, const std::string &ai, const std::string &extra = "")
{
	return "Object " + name + "\n  KindOf = INFANTRY SELECTABLE " + kinds +
		"\n  TransportSlotCount = 1\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
		"  BuildCost = 50\n  BuildTime = 1.0\n"
		"  ArmorSet\n    Conditions = None\n    Armor = NoArmor\n  End\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 200\n  End\n"
		"  Behavior = " + ai + " ModuleTag_AI\n  End\n"
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 80\n  End\n" + extra + "End\n";
}

const Coord3D kBase{ 200.0f, 1000.0f, 0.0f };
const Coord3D kZone{ 1224.0f, 1000.0f, 0.0f }; // 1024 from the base: the direction's inverse length has an exact float

struct BuildWorld : combattest::CombatWorld
{
	SkirmishAIStore aiStore{ w.keys };
	INIEnvironment aiEnv;
	CommandStore buttons;
	CommandStore *savedButtons = TheCommandStore;

	explicit BuildWorld(GameEdition edition = GameEdition::RotWK201)
		: combattest::CombatWorld("", 200)
	{
		TheCommandStore = &buttons;
		buttons.setThingFactory(&w.things);
		w.fx.env.blocks.registerBlock("CommandButton", [](INI *ini) { CommandStore::parseCommandButtonDefinitionGlobal(ini); });
		w.fx.env.blocks.registerBlock("CommandSet", [](INI *ini) { CommandStore::parseCommandSetDefinitionGlobal(ini); });
		const std::string garrison = "  Behavior = GarrisonContain ModuleTag_Contain\n    ContainMax = 10\n  End\n";
		const std::string production = "  CommandSet = BetaMillCommands\n  Behavior = ProductionUpdate ModuleTag_Production\n  End\n";
		const std::string err = w.load(walker("BetaPorter", "DOZER", "DozerAIUpdate", "  CommandSet = BetaPorterCommands\n") + walker("BetaWorker", "", "AIUpdateInterface") +
				walker("BetaSoldier", "CAN_ATTACK", "AIUpdateInterface") + structure("BetaStatue", "") + structure("BetaTower", "CAN_ATTACK GARRISON", garrison) +
				structure("BetaFarm", "ECONOMY_STRUCTURE") + structure("BetaMill", "ECONOMY_STRUCTURE SUPPLY_GATHERING_CENTER", production) +
				structure("BetaFort", "DOZER_FACTORY") +
				"Object BetaTree\n  Draw = W3DTreeDraw ModuleTag_Draw\n    ModelName = PTTree01\n  End\n  KindOf = SHRUBBERY TREE\n  IsHarvestable = Yes\nEnd\n"
				"CommandButton Command_BetaWorker\n  Command = UNIT_BUILD\n  Object = BetaWorker\nEnd\n"
				"CommandButton Command_BetaTower\n  Command = DOZER_CONSTRUCT\n  Object = BetaTower\nEnd\n"
				"CommandButton Command_BetaStatue\n  Command = DOZER_CONSTRUCT\n  Object = BetaStatue\nEnd\n"
				"CommandButton Command_BetaFarm\n  Command = DOZER_CONSTRUCT\n  Object = BetaFarm\nEnd\n"
				"CommandButton Command_BetaMill\n  Command = DOZER_CONSTRUCT\n  Object = BetaMill\nEnd\n"
				"CommandSet BetaPorterCommands\n  1 = Command_BetaTower\n  2 = Command_BetaStatue\n  3 = Command_BetaFarm\n  4 = Command_BetaMill\nEnd\n"
				"CommandSet BetaMillCommands\n  2 = Command_BetaWorker\nEnd\n",
			INI_LOAD_OVERWRITE, "buildtactics.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		logic->productionSettings() = prodtest::defaultSettings();
		logic->settings().buildRulesLoaded = true;
		logic->setEdition(edition);
		aiStore.registerBlocks(aiEnv.blocks);
		INI ini(aiEnv);
		const std::string text = kArmy;
		ini.loadMemory("skirmishaidata.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		logic->skirmishAI().setStore(&aiStore);
		bob()->setSkirmishDifficulty(1); // not EASY: no AIRoamingDefenseTactic
		bob()->depositMoney(5000);
		REQUIRE(logic->skirmishAI().newGame(true) == 1);
		me().build.startPosition = kBase;
		me().brain.namedCounters["FarmKillSquad::IsRunning"] = 1;
		frames(11); // the manager runs from frame 10; the chooser makes its targets
	}
	~BuildWorld()
	{
		logic->skirmishAI().reset();
		TheCommandStore = savedButtons;
	}

	Player *bob() { return players.findPlayerWithName("Bob"); }
	AISkirmishPlayer &me() { return *const_cast<AISkirmishPlayer *>(logic->skirmishAI().findAI(bob()->getPlayerIndex())); }
	Object *porter(float x = 300.0f, float y = 1000.0f) { return spawn("BetaPorter", x, y, 0.0f, teamB()); }
	Object *mine(const char *name, float x, float y) { return spawn(name, x, y, 0.0f, teamB()); }
	Coord3D at(const Object *o) { return *o->getPosition(); }

	// a DEFENSIVE target (type 1) with `teams` of the AI's teams on it
	AITarget &defend(const Coord3D &where, int teams = 1)
	{
		std::vector<AITarget> &targets = me().brain.targets;
		AITarget t;
		t.type = 1;
		t.frame = logic->getFrame();
		t.position = where;
		t.inactive = false;
		t.teams = teams;
		t.id = me().brain.nextTargetId++;
		targets.push_back(t);
		return targets.back();
	}
	bool applies(AIBuildTactics::Kind kind) { return AIBuildTactics::applies(*logic, me(), kind); }
	bool isFree(const Object *dozer)
	{
		const std::vector<ObjectID> &free = me().build.freeDozers;
		return std::count(free.begin(), free.end(), dozer->getID()) == 1;
	}
	AITactic *tactic(const char *kind)
	{
		for (AITactic &t : me().brain.tactics)
		{
			if (t.kind == kind && !t.ended)
			{
				return &t;
			}
		}
		return nullptr;
	}
	// runs frames until `kind` has asked for its structure
	AITactic *ordered(const char *kind, int limit = 60)
	{
		for (int i = 0; i < limit; ++i)
		{
			frames(1);
			AITactic *t = tactic(kind);
			if (t && t->request)
			{
				return t;
			}
		}
		return nullptr;
	}
	int counter(const char *name)
	{
		const auto it = me().brain.namedCounters.find(name);
		return it == me().brain.namedCounters.end() ? 0 : it->second;
	}
	int ran(const char *kind)
	{
		const auto it = me().brain.tacticsByKind.find(kind);
		return it == me().brain.tacticsByKind.end() ? 0 : (int)it->second;
	}
	std::vector<Object *> all(const char *name)
	{
		std::vector<Object *> out;
		for (Object *o = logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate() && o->getTemplate()->getName() == name && !o->isEffectivelyDead())
			{
				out.push_back(o);
			}
		}
		return out;
	}
	template <typename Fn> bool until(int limit, Fn ok)
	{
		for (int i = 0; i < limit && !ok(); ++i)
		{
			frames(1);
		}
		return ok();
	}
	// saves, runs on, loads, and runs on again: the same bytes, the same hash now and `n` frames later
	void roundTrip(int n)
	{
		std::vector<std::uint8_t> saved, again;
		std::string error;
		const std::uint32_t hash = logic->computeStateHash();
		REQUIRE_MESSAGE(logic->saveSnapshot(saved, &error), error);
		frames(n);
		const std::uint32_t later = logic->computeStateHash();
		REQUIRE_MESSAGE(logic->loadSnapshot(saved, &error), error);
		CHECK(logic->computeStateHash() == hash);
		REQUIRE_MESSAGE(logic->saveSnapshot(again, &error), error);
		CHECK(again == saved);
		frames(n);
		CHECK(logic->computeStateHash() == later);
	}
	// `n` own farms in a row, far from everything
	void farms(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			mine("BetaFarm", 100.0f + 100.0f * (float)i, 1900.0f);
		}
	}
};
} // namespace

TEST_CASE("ai build tactics: RotWK's StructureCreep needs a DEFENSIVE target with a team within 1500, 1000 money and a free dozer (RW 0x9BA3C2, 0x9BA2EA)")
{
	BuildWorld w;
	Object *porter = w.porter();
	CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP)); // no target
	SUBCASE("a target nobody was sent to")
	{
		w.defend(kZone, 0);
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
	SUBCASE("only the first target with a team is looked at")
	{
		w.defend(Coord3D{ 1701.0f, 1000.0f, 0.0f });
		w.defend(kZone);
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
	SUBCASE("exactly 1500 away is near enough")
	{
		w.defend(Coord3D{ 1700.0f, 1000.0f, 0.0f });
		CHECK(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
	SUBCASE("999 money")
	{
		w.defend(kZone);
		w.bob()->getMoney()->withdraw(w.bob()->getMoney()->countMoney() - 999, nullptr, false);
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
		w.bob()->depositMoney(1);
		CHECK(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
	SUBCASE("no free dozer")
	{
		w.defend(kZone);
		AIBaseBuilder::takeFreeDozer(w.me(), *porter);
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
	SUBCASE("one at a time, and the prototype waits 2 seconds")
	{
		w.defend(kZone);
		CHECK(w.applies(AIBuildTactics::STRUCTURE_CREEP));
		CHECK(w.me().brain.buildPrototypes[AIBuildTactics::STRUCTURE_CREEP].nextRun == w.logic->getFrame() + 10);
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
		w.me().brain.buildPrototypes[AIBuildTactics::STRUCTURE_CREEP].nextRun = w.logic->getFrame();
		w.me().brain.namedCounters["AIStructureCreep_IsRunning"] = 1;
		CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP));
		w.me().brain.namedCounters["AIStructureCreep_IsRunning"] = 0;
		CHECK(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	}
}

TEST_CASE("ai build tactics: RotWK's StructureCreep builds a tower 200 from the defended place toward the base and mans it with the porter (RW 0x9BA6D5, 0x9BABBF, 0x9B57D9)")
{
	BuildWorld w;
	Object *porter = w.porter(900.0f, 1000.0f);
	w.defend(kZone);
	AITactic *t = w.ordered("StructureCreep");
	REQUIRE(t);
	CHECK(t->teams.size() == 1u);
	CHECK(t->teams[0].members == std::vector<ObjectID>{ porter->getID() });
	CHECK(t->request->templateName == "BetaTower"); // BetaStatue cannot attack (RW 0x9BA8DD)
	CHECK(t->request->offset.x == 1024.0f);
	CHECK(t->request->offset.y == 1000.0f);
	CHECK(t->request->reserveMoney);
	CHECK_FALSE(t->request->picksDozer);
	CHECK(t->request->producer == porter->getID());
	CHECK(w.counter("AIStructureCreep_IsRunning") == 1);
	CHECK_FALSE(w.isFree(porter));
	// the dozer manager's add refuses the dozer while the tactic's team holds it (RW 0x9A1CE6: its team is not the default one)
	AIBaseBuilder::onObjectEntered(*w.logic, w.me(), *porter);
	CHECK_FALSE(w.isFree(porter));
	const ObjectID porterId = porter->getID();
	w.roundTrip(3);
	porter = w.logic->findObjectByID(porterId);
	REQUIRE(w.until(400, [&]() { return w.counter("AIStructureCreep_IsRunning") == 0; }));
	REQUIRE(w.all("BetaTower").size() == 1u);
	Object *tower = w.all("BetaTower")[0];
	CHECK_FALSE(tower->isUnderConstruction());
	CHECK(porter->getContainedBy() == tower);
	CHECK(w.isFree(porter));
	w.roundTrip(5);
}

TEST_CASE("ai build tactics: the porter in the finished tower leaves it for the AI's next structure")
{
	BuildWorld w;
	const ObjectID porterId = w.porter(900.0f, 1000.0f)->getID();
	w.defend(kZone);
	REQUIRE(w.until(500, [&]() { return w.logic->findObjectByID(porterId)->getContainedBy() != nullptr && w.isFree(w.logic->findObjectByID(porterId)); }));
	w.me().brain.targets.clear();
	auto r = std::make_shared<AIBuildRequest>();
	r->plain = true;
	r->serial = w.me().build.nextSerial++;
	r->templateName = "BetaStatue";
	r->priority = 100.0f;
	r->offset = Coord3D{ 700.0f, 1000.0f, 0.0f };
	AIBaseBuilder::startPlainRequest(w.me().build, r);
	REQUIRE(w.until(400, [&]() { return r->finished(); }));
	CHECK(r->state == 2);
	CHECK(w.logic->findObjectByID(porterId)->getContainedBy() == nullptr);
	CHECK(w.isFree(w.logic->findObjectByID(porterId)));
}

TEST_CASE("ai build tactics: a dead porter ends StructureCreep, a request that never starts ends it past 30 seconds (RW 0x9BABBF)")
{
	BuildWorld w;
	Object *porter = w.porter(900.0f, 1000.0f);
	w.defend(kZone);
	AITactic *t = w.ordered("StructureCreep");
	REQUIRE(t);
	w.me().brain.targets.clear(); // no second run
	SUBCASE("the porter is gone")
	{
		w.logic->destroyObject(porter);
		w.frames(3);
		CHECK(w.tactic("StructureCreep") == nullptr);
		CHECK(w.counter("AIStructureCreep_IsRunning") == 0);
		CHECK(w.me().build.freeDozers.empty());
	}
	SUBCASE("no money: the request keeps its porter while it waits (RW 0x8F0FF6), then the tactic gives up")
	{
		const std::shared_ptr<AIBuildRequest> request = t->request;
		const std::uint32_t deadline = t->build.deadline;
		// the order is one frame old at most and the processor runs before the brain: take the money before it starts
		REQUIRE(request->state == 0);
		w.bob()->getMoney()->withdraw(w.bob()->getMoney()->countMoney(), nullptr, false);
		w.frames(5);
		CHECK(request->state == 0);
		CHECK(request->lastCheck == 2);
		CHECK(request->producer == porter->getID());
		REQUIRE(w.until(200, [&]() { return w.counter("AIStructureCreep_IsRunning") == 0; }));
		CHECK(w.logic->getFrame() == deadline + 1u); // the first frame above the deadline (RW 0x9BAC98: ja)
		CHECK(w.isFree(porter));
		w.frames(1);
		CHECK(std::count(w.me().build.pending.begin(), w.me().build.pending.end(), request) == 0); // the destructor RW 0x9BA0A2 -> 0x9618E3
		CHECK(w.all("BetaTower").empty());
	}
}

TEST_CASE("ai build tactics: BFME2's StructureCreep builds where more than 15 of its fighters are, not at a DEFENSIVE target (BFME2 0x9AC011, 0x9ABEA2, 0x9AC549)")
{
	BuildWorld w(GameEdition::BFME2_106);
	Object *porter = w.porter(900.0f, 1000.0f);
	w.defend(kZone);
	CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP)); // RotWK's zone does nothing here
	w.me().brain.targets.clear();
	for (int i = 0; i < 15; ++i)
	{
		w.mine("BetaSoldier", kZone.x + 60.0f + 20.0f * (float)(i % 5), kZone.y - 40.0f + 20.0f * (float)(i / 5));
	}
	const auto fight = [&]() { AITacticalAI::addAttackedAtForTest(*w.logic, w.me(), kZone); };
	fight();
	REQUIRE(w.me().brain.attackedAt.size() == 1u);
	const float radius = w.me().brain.attackedAt[0].radius;
	CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP)); // 15 fighters
	w.mine("BetaSoldier", kZone.x + 60.0f, kZone.y + 40.0f);
	w.bob()->getMoney()->withdraw(w.bob()->getMoney()->countMoney() - 699, nullptr, false);
	CHECK_FALSE(w.applies(AIBuildTactics::STRUCTURE_CREEP)); // BFME2 0x9AC011: 700
	w.bob()->depositMoney(1);
	CHECK(w.applies(AIBuildTactics::STRUCTURE_CREEP));
	CHECK(w.me().brain.buildPrototypes[AIBuildTactics::STRUCTURE_CREEP].nextRun == 0xFFFFFFFFu); // no next run is written
	w.bob()->depositMoney(5000);

	AITactic *t = nullptr;
	std::shared_ptr<AIBuildRequest> request;
	const ObjectID porterId = porter->getID();
	for (int i = 0; i < 200 && !request; ++i)
	{
		fight(); // the record lives 20 frames
		w.frames(1);
		t = w.tactic("StructureCreep");
		request = t ? t->request : nullptr;
		if (t && t->build.running && !request)
		{
			CHECK_FALSE(w.isFree(porter));
		}
	}
	REQUIRE(request.get() != nullptr);
	// the first of the zone's two entries that passes: BetaStatue is no attacker, but the AI has none there yet (BFME2 0x9AC0B5)
	CHECK((request->templateName == "BetaTower" || request->templateName == "BetaStatue"));
	CHECK(request->offset.x == kZone.x - radius * 0.5f);
	CHECK(request->offset.y == kZone.y);
	const float dx = porter->getPosition()->x - kZone.x, dy = porter->getPosition()->y - kZone.y;
	CHECK(dx * dx + dy * dy <= 62500.0f); // tolerance: it orders at its first step within 250 of the zone (BFME2 0x9AC60B), where that lies depends on the walk
	w.roundTrip(3);
	porter = w.logic->findObjectByID(porterId);
	t = w.tactic("StructureCreep");
	REQUIRE(t);
	request = t->request;
	REQUIRE(request.get() != nullptr);
	int structures = 0; // of the record, before a new fight's merge starts it again at 0
	for (int i = 0; i < 300 && w.counter("AIStructureCreep_IsRunning") == 1; ++i)
	{
		// the fight goes on: a merge before the record's 20 frames are over keeps its id (BFME2 0x9AB7C4 finds the zone by it)
		REQUIRE(w.me().brain.attackedAt.size() == 1u);
		if (w.logic->getFrame() - w.me().brain.attackedAt[0].frame >= 15u)
		{
			fight();
		}
		w.frames(1);
		for (const AIAttackedAt &e : w.me().brain.attackedAt)
		{
			structures = std::max(structures, e.structures);
		}
	}
	CHECK(request->state == 2);
	CHECK(structures == 1);
	CHECK(w.counter("AIStructureCreep_IsRunning") == 0);
	CHECK(porter->getContainedBy() == nullptr); // BFME2 mans nothing; the porter walks 500 toward the base (BFME2 0x9AC40C)
	CHECK(w.isFree(porter));
	const float before = porter->getPosition()->x;
	w.frames(20);
	CHECK(porter->getPosition()->x < before); // tolerance: the direction is the statement, the distance is the locomotor's
}

TEST_CASE("ai build tactics: FarmBuilder and LumberMillBuild are RotWK's (BFME2 1.06's game.dat holds neither name)")
{
	CHECK(AIBuildTactics::exists(GameEdition::RotWK201, AIBuildTactics::STRUCTURE_CREEP));
	CHECK(AIBuildTactics::exists(GameEdition::RotWK201, AIBuildTactics::LUMBER_MILL));
	CHECK(AIBuildTactics::exists(GameEdition::RotWK201, AIBuildTactics::FARM_BUILDER));
	CHECK(AIBuildTactics::exists(GameEdition::BFME2_106, AIBuildTactics::STRUCTURE_CREEP));
	CHECK_FALSE(AIBuildTactics::exists(GameEdition::BFME2_106, AIBuildTactics::LUMBER_MILL));
	CHECK_FALSE(AIBuildTactics::exists(GameEdition::BFME2_106, AIBuildTactics::FARM_BUILDER));
}

TEST_CASE("ai build tactics: FarmBuilder waits for 4 farms and a nearly full command point limit, then builds 460 to 800 from the base away from the enemy (RW 0x9B53C6, 0x9B59A5)")
{
	BuildWorld w;
	Object *porter = w.porter();
	Player &bob = *w.bob();
	const int limit = bob.commandPointLimit();
	REQUIRE(limit < bob.commandPoints().getCap()); // tolerance: the tactic's own condition (RW 0x9B53C6), not a result
	w.me().build.economy.built = 4;
	prodtest::setUsage(bob, limit - 99);
	CHECK(w.applies(AIBuildTactics::FARM_BUILDER));
	w.me().brain.buildPrototypes[AIBuildTactics::FARM_BUILDER].nextRun = 0xFFFFFFFFu;
	SUBCASE("100 free command points are enough for the AI")
	{
		prodtest::setUsage(bob, limit - 100);
		CHECK_FALSE(w.applies(AIBuildTactics::FARM_BUILDER));
	}
	SUBCASE("3 farms")
	{
		w.me().build.economy.built = 3;
		CHECK_FALSE(w.applies(AIBuildTactics::FARM_BUILDER));
	}
	SUBCASE("599 money")
	{
		bob.getMoney()->withdraw(bob.getMoney()->countMoney() - 599, nullptr, false);
		CHECK_FALSE(w.applies(AIBuildTactics::FARM_BUILDER));
	}
	SUBCASE("the farm")
	{
		// the enemy's fortress lies west of the base: every place is east of it, up to 72 degrees off
		w.spawn("BetaFort", 60.0f, 1000.0f, 0.0f, w.teamA());
		AIBaseInstance base;
		base.position = kBase;
		w.me().build.bases.assign(1, base);
		w.me().brain.currentEnemy = w.players.findPlayerWithName("Alice")->getPlayerIndex();
		AITactic probe;
		probe.build.dozer = porter->getID();
		int places = 0;
		for (int i = 0; i < 40; ++i)
		{
			Coord3D p{};
			if (!AIBuildTactics::farmSiteForTest(*w.logic, w.me(), probe, p))
			{
				continue;
			}
			++places;
			const double dx = (double)p.x - kBase.x, dy = (double)p.y - kBase.y, r = std::sqrt(dx * dx + dy * dy);
			CHECK(r > 459.99); // tolerance: the place is rounded to float, its distance is not
			CHECK(r < 800.01); // tolerance: as above
			CHECK(std::fabs(std::atan2(dy, dx)) < 1.2567); // tolerance: 72 degrees = 1.25664 plus the float rounding of the place
		}
		CHECK(places == 40);
		AITactic *t = w.ordered("FarmBuilder");
		REQUIRE(t);
		CHECK(t->request->templateName == "BetaFarm");
		CHECK(t->request->producer == porter->getID());
		w.me().build.economy.built = 0; // one run
		const ObjectID porterId = porter->getID();
		w.roundTrip(3);
		porter = w.logic->findObjectByID(porterId);
		REQUIRE(w.until(400, [&]() { return w.counter("AIFarmBuilder_IsRunning") == 0; }));
		CHECK(w.all("BetaFarm").size() == 1u);
		CHECK(w.isFree(porter));
	}
}

TEST_CASE("ai build tactics: the count of trees around a place asks what the closest-tree query asks (RW 0x68089A -> 0x67F9B2)")
{
	BuildWorld w;
	TerrainTrees &trees = w.logic->trees();
	const Coord3D c{ 1000.0f, 1000.0f, 0.0f };
	CHECK(trees.countTrees(c, 100.0f, false, 0) == 0); // no extent, no trees
	trees.setExtent(0.0f, 0.0f, 2000.0f, 2000.0f);
	const ThingTemplate *tree = w.w.things.findTemplate("BetaTree");
	REQUIRE(tree);
	REQUIRE(trees.addTree(*tree, c, 1));
	REQUIRE(trees.addTree(*tree, Coord3D{ 1106.0f, 1000.0f, 0.0f }, 2)); // inside the radius + 7
	REQUIRE(trees.addTree(*tree, Coord3D{ 1000.0f, 893.0f, 0.0f }, 3));  // exactly the radius + 7: outside
	CHECK(trees.countTrees(c, 100.0f, false, 0) == 2);
	CHECK(trees.countTrees(c, 100.0f, false, 2) == 2);
	CHECK(trees.countTrees(c, 100.0f, false, 1) == 0); // IsGrabbable is not set
	TerrainTrees::Record *near = trees.findClosestTree(c, 10.0f, false, 0);
	REQUIRE(near);
	trees.toppleTree(*near, Coord3D{ 0.0f, 0.0f, 0.0f }, nullptr);
	CHECK(trees.countTrees(c, 100.0f, false, 0) == 2);
	CHECK(trees.countTrees(c, 100.0f, true, 0) == 1);
}

TEST_CASE("ai build tactics: LumberMillBuild puts a mill at the trees of a farm, queues three workers and sends the porter away (RW 0x9B9E06, 0x9B95EC, 0x9B8F84)")
{
	BuildWorld w;
	Object *porter = w.porter(1000.0f, 1000.0f);
	TerrainTrees &trees = w.logic->trees();
	trees.setExtent(0.0f, 0.0f, 2000.0f, 2000.0f);
	const ThingTemplate *tree = w.w.things.findTemplate("BetaTree");
	w.mine("BetaFarm", 1000.0f, 1300.0f);
	std::uint32_t id = 1;
	for (int i = 0; i < 3; ++i)
	{
		REQUIRE(trees.addTree(*tree, Coord3D{ 1256.0f, 1300.0f + 20.0f * (float)i, 0.0f }, id++));
	}
	CHECK_FALSE(w.applies(AIBuildTactics::LUMBER_MILL)); // one farm is not more than 0 mills + 1
	w.mine("BetaFarm", 100.0f, 100.0f);
	w.frames(1);
	CHECK_FALSE(w.applies(AIBuildTactics::LUMBER_MILL)); // a farm wants more than 3 trees (RW 0x9B90D6)
	REQUIRE(trees.addTree(*tree, Coord3D{ 1256.0f, 1360.0f, 0.0f }, id++));
	AITactic *t = w.ordered("LumberMillBuild");
	REQUIRE(t);
	CHECK(t->request->templateName == "BetaMill");
	// the tree 256 east of the farm, 50 back toward it, then the first legal of the steps of 45
	CHECK(t->build.site.x == 1206.0f);
	CHECK(t->build.site.y == 1300.0f);
	CHECK(t->request->offset.x == 1161.0f);
	CHECK(t->request->offset.y == 1300.0f);
	const ObjectID porterId = porter->getID();
	w.roundTrip(3);
	porter = w.logic->findObjectByID(porterId);
	REQUIRE(w.until(400, [&]() { return w.counter("AILumberMillBuild_IsRunning") == 0; }));
	REQUIRE(w.all("BetaMill").size() == 1u);
	Object *mill = w.all("BetaMill")[0];
	REQUIRE(mill->getProductionUpdate());
	CHECK(mill->getProductionUpdate()->getProductionCount() + (int)w.all("BetaWorker").size() == 3);
	CHECK(w.isFree(porter));
	const float before = porter->getPosition()->x;
	w.frames(20);
	CHECK(porter->getPosition()->x < before); // tolerance: toward the base, the distance is the locomotor's
	// a mill within 300 of the trees: they are taken
	w.me().brain.buildPrototypes[AIBuildTactics::LUMBER_MILL].nextRun = 0xFFFFFFFFu;
	w.mine("BetaFarm", 100.0f, 300.0f);
	w.mine("BetaFarm", 300.0f, 100.0f);
	w.frames(1);
	CHECK_FALSE(w.applies(AIBuildTactics::LUMBER_MILL));
}

TEST_CASE("ai build tactics: an AI that never used one hashes and saves as before; a used prototype is hashed and saved")
{
	BuildWorld w;
	w.porter();
	const std::uint32_t before = w.logic->computeStateHash();
	AIBuildPrototype &p = w.me().brain.buildPrototypes[AIBuildTactics::FARM_BUILDER];
	p.site = Coord3D{ 1.0f, 2.0f, 0.0f };
	CHECK(w.logic->computeStateHash() == before); // never applied
	p.nextRun = 7;
	const std::uint32_t used = w.logic->computeStateHash();
	CHECK(used != before);
	p.site.x = 3.0f;
	CHECK(w.logic->computeStateHash() != used);
	w.roundTrip(2);
	CHECK(w.me().brain.buildPrototypes[AIBuildTactics::FARM_BUILDER].nextRun == 7u);
	CHECK(w.me().brain.buildPrototypes[AIBuildTactics::FARM_BUILDER].site.x == 3.0f);
}
