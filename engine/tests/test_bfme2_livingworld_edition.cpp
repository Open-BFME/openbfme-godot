// OpenBFME. GPL-3.0.
//
// The War of the Ring's edition variant (GameLogic/LivingWorld/LivingWorldEditionRules.h): every rule that differs between BFME2 1.06 and RotWK 2.01,
// run in both editions on one synthetic world. The expected values are worked out by hand from the two binaries' functions (the addresses are in
// LivingWorldEditionRules.h and LivingWorldAIBfme2.cpp), never copied from the port's output; the exceptions are the two hashes of "RotWK
// unchanged", which the code before the editions split gave.

#include "doctest.h"

#include "IniTestUtil.h"
#include "RetailTestMount.h"

#include "Common/GameEdition.h"
#include "Common/INI.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/LivingWorld/LivingWorldAI.h"
#include "GameLogic/LivingWorld/LivingWorldData.h"
#include "GameLogic/LivingWorld/LivingWorldEditionRules.h"
#include "GameLogic/LivingWorld/LivingWorldLogic.h"
#include "GameLogic/LivingWorld/LivingWorldUnits.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/SimMath.h"

#include "GameEngineDevice/Win32Device/Common/Win32BIGFileSystem.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace LivingWorld
{
// tests: the steps and the state no order reaches directly
struct LivingWorldEditionTestAccess
{
	static std::vector<Army> &armies(LivingWorldLogic &l) { return l.m_armies; }
	static std::vector<RegionState> &regions(LivingWorldLogic &l) { return l.m_regions; }
	static std::vector<PlayerState> &players(LivingWorldLogic &l) { return l.m_players; }
	static std::vector<int> &retreatList(LivingWorldLogic &l) { return l.m_retreatList; }
	static int newArmyId(LivingWorldLogic &l) { return l.m_nextArmyId++; }
	static int newBuildingId(LivingWorldLogic &l) { return l.m_nextBuildingId++; }
	static void prepareRetreat(LivingWorldLogic &l, int army) { l.prepareRetreat(army); }
	static void prepareRetreats(LivingWorldLogic &l) { l.prepareRetreats(); }
	static void doRetreats(LivingWorldLogic &l) { l.doRetreats(); }
	static void toBattles(LivingWorldLogic &l)
	{
		l.m_phase = PHASE_BATTLES;
		l.findBattles();
	}
	static void consumeGarrison(LivingWorldLogic &l, int garrison, const Battle &b, const std::map<int, std::vector<ArmyMember>> &before)
	{
		l.consumeGarrisonUnits(garrison, b, before, {});
	}
	using Bonuses = LivingWorldLogic::PlayerBonuses;
	static Bonuses bonuses(const LivingWorldLogic &l, int player) { return l.playerBonuses(player); }
	static const std::vector<Condition> &conditions(const LivingWorldLogic &l, int kind) { return l.victoryConditions(kind); }

	// the strategic AI
	static LivingWorldAI &ai(LivingWorldLogic &l) { return *l.m_ai; }
	using PlayerAI = LivingWorldAI::PlayerAI;
	static PlayerAI &plan(LivingWorldLogic &l, int player) { return l.m_ai->m_ai[(size_t)player]; }
	// the player's step 0 on a fresh look at the world, at AI level `level`
	static PlayerAI &startPlanning(LivingWorldLogic &l, int player, int level)
	{
		PlayerAI &p = plan(l, player);
		p.level = level;
		l.m_ai->m_info.gathered = false;
		l.m_ai->step0(player, p);
		return p;
	}
	// each edition's own step, as runOrdersPhase picks it
	static void troopProducer(LivingWorldLogic &l, int player)
	{
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->step1(player, plan(l, player)) : l.m_ai->producerBfme2(player, plan(l, player));
	}
	static void builder(LivingWorldLogic &l, int player)
	{
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->step2(player, plan(l, player)) : l.m_ai->builderBfme2(player, plan(l, player));
	}
	static void garrisonMover(LivingWorldLogic &l, int player)
	{
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->step3(player, plan(l, player)) : l.m_ai->garrisonMoverBfme2(player, plan(l, player));
	}
	static void armyMover(LivingWorldLogic &l, int player)
	{
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->step4(player, plan(l, player)) : l.m_ai->armyMoverBfme2(player, plan(l, player));
	}
	static void bonusPass(LivingWorldLogic &l, int player)
	{
		PlayerAI &p = plan(l, player);
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->strategyPass(p, player, p.level) : l.m_ai->regionBonusBfme2(p, player, p.level);
	}
	static void defendHome(LivingWorldLogic &l, int player)
	{
		PlayerAI &p = plan(l, player);
		EditionRules::aiPlansByTreasury(l.edition()) ? l.m_ai->defendHomeTerritory(p, player) : l.m_ai->defendHomeBfme2(p, player);
	}
	static unsigned regionPriority(LivingWorldLogic &l, int player, int region) { return l.m_ai->regionPriorityBfme2(player, region); }
	static void garrisonExecutor(LivingWorldLogic &l, int player) { l.m_ai->executeGarrisonOrders(player, plan(l, player)); }
	static void retreatPhase(LivingWorldLogic &l, int player) { l.m_ai->processRetreats(player); }
	static int testBattle(LivingWorldLogic &l, int region, int reach, int player, int army, int level) { return l.m_ai->winTestBattle(region, reach, player, army, level); }
	static void capitals(LivingWorldLogic &l, int player, std::vector<int> &out) { l.m_ai->defeatCapitals(player, out); }
};
} // namespace LivingWorld

using namespace LivingWorld;
using T = LivingWorldEditionTestAccess;

namespace
{
constexpr GameEdition kRotwk = GameEdition::RotWK201;
constexpr GameEdition kBfme2 = GameEdition::BFME2_106;
constexpr GameEdition kEditions[] = { kRotwk, kBfme2 };

// A - B - C - D in a row, E hangs on B
enum
{
	A = 0,
	B = 1,
	C = 2,
	D = 3,
	E = 4
};

const char *const kWorld = R"(
LivingWorldPlayerTemplate PlayerGood
	Faction = FactionGood
	StartingWorldCP = 100
	MaxWorldCP = 300
	MaxHeroCP = 500
	ScenarioStartResources = 5000
	ScenarioMaxResources = 50000
	FactionDozerTemplateName = GoodPorter
	FactionInnUnitTemplateName = GoodInnUnit
End
LivingWorldPlayerTemplate PlayerEvil
	Faction = FactionEvil
	StartingWorldCP = 100
	MaxWorldCP = 300
	MaxHeroCP = 500
	ScenarioStartResources = 5000
	ScenarioMaxResources = 50000
End
AutoResolveWeapon AutoResolve_DefaultWeapon
	DamagePerRound = Damage:50 Against:AutoResolveUnit_Soldier
	DamagePerRound = Damage:50 Against:AutoResolveUnit_Archer
	DamagePerRound = Damage:50 Against:AutoResolveUnit_Hero
	MissPercentChance = 50
End
AutoResolveArmor AutoResolve_DefaultArmor
	Armor = AutoResolveUnit_Soldier 100%
End
AutoResolveBody AutoResolve_DefaultBody
	HitpointsAtLevel = Hitpoints:300 Level:0
End
AutoResolveBody AutoResolve_HeroBody
	HitpointsAtLevel = Hitpoints:2000 Level:1
	LeaveInArmySummary = Yes
End
AutoResolveCombatChain AutoResolve_DefaultCombatChain
End
AutoResolveCombatChain AntiSoldierChain
	Target = Target:AutoResolveUnit_Soldier Priority:50
End
AutoResolveReinforcementSchedule Defender
	1 = 0
	EachRemaining = +1
End
AutoResolveReinforcementSchedule Attacker
	1 = 0
	EachRemaining = +1
End
LivingWorldAITemplate DefaultAITemplate
	DesiredSoldierRatio = 40
	DesiredArcherRatio = 30
	DesiredHeroRatio = 10
	DesiredSiegeRatio = 10
	DesiredSupportRatio = 10
	BuildingScoreArmory = 50
	BuildingScoreBarracks = 40
	BuildingScoreCastle = 40
	BuildingScoreFarm = 50
End
LivingWorldPlayerArmy
	Name = GoodHeroArmy
	ArmyEntry
		ThingTemplate = GoodHero
		Quantity = 1
	End
	ArmyEntry
		ThingTemplate = GoodSoldiers
		Quantity = 2
	End
End
LivingWorldPlayerArmy
	Name = EvilHeroArmy
	ArmyEntry
		ThingTemplate = EvilHero
		Quantity = 1
	End
	ArmyEntry
		ThingTemplate = EvilOrcs
		Quantity = 2
	End
End
LivingWorldPlayerArmy
	Name = GoodRecruits
	ArmyEntry
		ThingTemplate = GoodSoldiers
		Quantity = 1
	End
End
LivingWorldPlayerArmy
	Name = GoodArcherArmy
	ArmyEntry
		ThingTemplate = GoodArchers
		Quantity = 1
	End
End
LivingWorldPlayerArmy
	Name = GoodLongbowArmy
	ArmyEntry
		ThingTemplate = GoodLongbows
		Quantity = 1
	End
End
LivingWorldPlayerArmy
	Name = GoodGuardArmy
	ArmyEntry
		ThingTemplate = GoodGuards
		Quantity = 1
	End
End
LivingWorldPlayerArmy
	Name = EvilRecruits
	ArmyEntry
		ThingTemplate = EvilOrcs
		Quantity = 1
	End
End
LivingWorldBuilding LWB_GoodFarm
	AvailableTo = PlayerGood
	TurnsToBuild = 1
	StrategicResourceCost = 200
	Type = Resource
	BuildingNugget IncreaseCommandPoints NuggetTag_WorldCP
		Type = WORLD
		Amount = +30
	End
	BuildingNugget IncreaseTreasury NuggetTag_GiveLoot
		TreasureAmount = 300
	End
End
LivingWorldBuilding LWB_GoodBarracks
	AvailableTo = PlayerGood
	TurnsToBuild = 1
	StrategicResourceCost = 500
	Type = Barracks
	BuildingNugget SpawnArmy NuggetTag_Spawner
		QueueSize = 6
		ArmyToSpawn
			PlayerArmy = GoodRecruits
			BuildTime = 1
		End
		ArmyToSpawn
			PlayerArmy = GoodArcherArmy
			BuildTime = 1
		End
		ArmyToSpawn
			PlayerArmy = GoodLongbowArmy
			BuildTime = 1
		End
	End
End
LivingWorldBuilding LWB_GoodCastle
	AvailableTo = PlayerGood
	TurnsToBuild = 1
	StrategicResourceCost = 800
	Type = Fortress
	BuildingNugget StrengthenArmy NuggetTag_Defender
		StrengtheningRange = THIS_TERRIORITY
		BonusKey = GoodCastle
		Bonus = 1 Armor:90%
	End
End
LivingWorldBuilding LWB_GoodArmory
	AvailableTo = PlayerGood
	TurnsToBuild = 1
	StrategicResourceCost = 600
	Type = Armory
	BuildingNugget UpgradeTroops NuggetTag_Upgrade
		NumUpgradesPerTurn = 1
		UpgradeableUnits = GoodPikes
	End
	BuildingNugget SpawnArmy NuggetTag_Spawner
		QueueSize = 1
		ArmyToSpawn
			PlayerArmy = GoodGuardArmy
			BuildTime = 1
		End
	End
End
LivingWorldBuilding LWB_EvilFarm
	AvailableTo = PlayerEvil
	TurnsToBuild = 1
	StrategicResourceCost = 200
	Type = Resource
	BuildingNugget IncreaseCommandPoints NuggetTag_WorldCP
		Type = WORLD
		Amount = +30
	End
	BuildingNugget IncreaseTreasury NuggetTag_GiveLoot
		TreasureAmount = 300
	End
End
LivingWorldBuilding LWB_EvilBarracks
	AvailableTo = PlayerEvil
	TurnsToBuild = 1
	StrategicResourceCost = 500
	Type = Barracks
	BuildingNugget SpawnArmy NuggetTag_Spawner
		QueueSize = 6
		ArmyToSpawn
			PlayerArmy = EvilRecruits
			BuildTime = 1
		End
	End
End
LivingWorldRegionCampaign EditionRegions
	ArmyPlacementPos = X:-85 Y:48
	ArmyRetreatRounds = 1
	Region A
		MapName = "MAP A"
		StrategicValue = 5
		FertileTerritoryBonus = 50
		CPLimit = 200
		BuildingSpot = X:1 Y:1
		BuildingSpot = X:2 Y:2
		ConnectsTo = B
	End
	Region B
		MapName = "MAP B"
		StrategicValue = 3
		CPLimit = 200
		BuildingSpot = X:1 Y:1
		ConnectsTo = A C E
	End
	Region C
		MapName = "MAP C"
		StrategicValue = 7
		CreateAutoFort = Yes
		CPLimit = 200
		BuildingSpot = X:1 Y:1
		BuildingSpot = X:1 Y:2
		BuildingSpot = X:1 Y:3
		ConnectsTo = B D
	End
	Region D
		MapName = "MAP D"
		StrategicValue = 5
		CPLimit = 200
		BuildingSpot = X:1 Y:1
		BuildingSpot = X:1 Y:2
		ConnectsTo = C
	End
	Region E
		MapName = "MAP E"
		StrategicValue = 20
		CPLimit = 200
		BuildingSpot = X:1 Y:1
		ConnectsTo = B
	End
	ConcurrentRegionBonus
		Regions = A B
		ArmyBonus = 11
		ResourceBonus = 12
		LegendaryBonus = 13
		AttackBonus = 14
		DefenseBonus = 15
		ExperienceBonus = 16
		ExtraStartResourcesBonus = 1000
		BuildingDiscountBonus = 100
		FreeInnUnitsBonus = 2
		DiscountedSeigeUnitsBonus = 3
		DiscountedHeroUnitsBonus = 4
		FreeBuilderBonus = 5
		DiscountedBarracksUnitsBonus = 60
	End
End
)";

// one campaign on the world above: `scenario` is more of its Scenario block, `campaign` more of the campaign
std::string campaignText(const std::string &name, int players, const std::string &spots, const std::string &scenario = std::string(), const std::string &campaign = std::string())
{
	return "LivingWorldCampaign " + name + "\n\tStartingCashRTS = 6000\n\tStartingCashRTSWithFort = 2500\n\tScenario\n\t\tDisplayName = LWScenario:" + name +
		"\n\t\tRegionCampaign = EditionRegions\n\t\tMaxPlayers = " + std::to_string(players) + "\n\t\tDefaultStartSpots = " + spots + "\n" + scenario + "\tEnd\n" + campaign +
		"\tAct One\n"
		"\t\tSpawnArmy\n\t\t\tScriptingName = HeroArmy1\n\t\t\tSpawnForTemplates = PlayerGood\n\t\t\tHeroTemplateName = GoodHero\n\t\t\tPlayerArmy = GoodHeroArmy\n\t\tEnd\n"
		"\t\tSpawnArmy\n\t\t\tScriptingName = HeroArmy1\n\t\t\tSpawnForTemplates = PlayerEvil\n\t\t\tHeroTemplateName = EvilHero\n\t\t\tPlayerArmy = EvilHeroArmy\n\t\tEnd\n"
		"\tEnd\nEnd\n";
}

const char *const kLoseWhenEmpty = "\t\tPlayerDefeatCondition\n\t\t\tTeams = 1 2 3\n\t\t\tNumControlledRegionsLessOrEqualTo = 0\n\t\tEnd\n";
const char *const kLoseWithCapital = "\t\tPlayerDefeatCondition\n\t\t\tTeams = 1 2 3\n\t\t\tLoseIfCapitalLost = Yes\n\t\tEnd\n";

const LivingWorldStores &stores()
{
	static const std::unique_ptr<LivingWorldStores> s = [] {
		auto made = std::make_unique<LivingWorldStores>();
		const std::string text = std::string(kWorld) + campaignText("Two", 2, "A D", kLoseWhenEmpty) + campaignText("Three", 3, "A E D", kLoseWhenEmpty) +
			campaignText("Capitals", 3, "A E D", kLoseWithCapital) + campaignText("Disabled", 2, "A D", "\t\tDisabledFactions = FactionEvil\n") +
			campaignText("Historical", 2, "A D",
				"\t\tHistoricalScenario = Yes\n"
				"\t\tStartingRestriction\n\t\t\tRegions = E\n\t\t\tFactions = FactionGood\n\t\t\tTeams = 3\n\t\tEnd\n"
				"\t\tStartingRestriction\n\t\t\tRegions = C\n\t\t\tFactions = FactionEvil\n\t\t\tTeams = 1\n\t\tEnd\n") +
			campaignText("RulesTab", 2, "A D", std::string("\t\tUseMpRulesVictoryCondition = Yes\n\t\tTeamVictoryCondition\n\t\t\tNumControlledRegionsGreaterOrEqualTo = 5\n\t\tEnd\n"),
				"\tLivingWorldVictoryType\n\t\tTeamVictoryCondition\n\t\t\tNumControlledRegionsGreaterOrEqualTo = 2\n\t\tEnd\n\tEnd\n");
		INIEnvironment env;
		made->registerBlocks(env.blocks);
		INI ini(env);
		ini.loadMemory("edition-test.ini", std::vector<std::uint8_t>(text.begin(), text.end()), INI_LOAD_OVERWRITE);
		return made;
	}();
	return *s;
}

UnitInfo units(const std::string &name)
{
	struct Row
	{
		const char *name;
		int type, commandPoints, cost;
		const char *chain;
	};
	static const Row kRows[] = {
		{ "GoodHero", AR_HERO, 0, 1000, "" },
		{ "EvilHero", AR_HERO, 0, 1000, "" },
		{ "GoodSoldiers", AR_SOLDIER, 20, 300, "" },
		{ "EvilOrcs", AR_SOLDIER, 20, 300, "" },
		{ "GoodArchers", AR_ARCHER, 40, 350, "AntiSoldierChain" },
		{ "GoodLongbows", AR_ARCHER, 30, 250, "AntiSoldierChain" },
		{ "GoodPikes", AR_PIKEMEN, 20, 200, "" },
		{ "GoodGuards", AR_SOLDIER, 50, 700, "" },
		{ "GoodRam", AR_SIEGE, 10, 400, "" },
		{ "GoodMedics", AR_SUPPORT, 10, 150, "" },
	};
	UnitInfo u;
	for (const Row &r : kRows)
	{
		if (name == r.name)
		{
			u.known = true;
			u.hero = r.type == AR_HERO;
			u.autoResolveUnitType = r.type;
			u.commandPoints = r.commandPoints;
			u.buildCost = r.cost;
			u.autoResolveCombatChain = r.chain;
			u.autoResolveBody = u.hero ? "AutoResolve_HeroBody" : "";
			if (name == "GoodPikes")
			{
				u.armoryUpgrades = { "Upgrade_Train" };
				UnitInfo::LevelUp up;
				up.triggeredBy = { "Upgrade_Train" };
				up.levelsToGain = 1;
				up.levelCap = 2;
				u.levelUps = { up };
				u.levels = { { 1, 0, 10 }, { 2, 150, 20 } };
			}
		}
	}
	return u;
}

GameSetup setup(GameEdition edition, const char *campaign, bool humans, int players = 2)
{
	GameSetup g;
	g.edition = edition;
	g.campaign = campaign;
	g.seed = 11;
	for (int i = 0; i < players; ++i)
	{
		SetupSlot s;
		s.name = i == 0 ? "Good" : i == 1 ? "Evil" : "Third";
		s.faction = i == 1 ? "FactionEvil" : "FactionGood";
		s.human = humans;
		s.team = i + 1;
		g.slots.push_back(s);
	}
	return g;
}

// a started war without AI players (no order but the test's): player 0 Good in A, player 1 Evil in D (three players: E, and player 2 in D)
std::unique_ptr<LivingWorldLogic> begin(GameEdition edition, const char *campaign = "Two", int players = 2)
{
	auto l = std::make_unique<LivingWorldLogic>(stores(), units);
	std::string err;
	REQUIRE_MESSAGE(l->start(setup(edition, campaign, true, players), &err), err);
	REQUIRE(l->edition() == edition);
	l->enableRandomCallLog(true);
	return l;
}

typedef std::vector<std::pair<std::string, int>> Roster;

Roster rosterOf(const LivingWorldLogic &l, int army)
{
	Roster out;
	const Army *a = l.findArmy(army);
	REQUIRE(a);
	for (const ArmyMember &m : a->members)
	{
		out.emplace_back(m.thingTemplate, m.quantity);
	}
	return out;
}

int addArmy(LivingWorldLogic &l, int owner, int region, const std::string &hero, const Roster &roster)
{
	Army a;
	a.id = T::newArmyId(l);
	a.owner = owner;
	a.region = region;
	a.heroTemplate = hero;
	a.garrison = hero.empty();
	Roster all = roster;
	if (!hero.empty())
	{
		all.insert(all.begin(), { hero, 1 });
	}
	for (const auto &e : all)
	{
		ArmyMember m;
		m.thingTemplate = e.first;
		m.quantity = e.second;
		m.key = a.nextKey++;
		a.members.push_back(m);
	}
	T::armies(l).push_back(a);
	return a.id;
}

int addBuilding(LivingWorldLogic &l, int region, const std::string &name)
{
	Building b;
	b.templateName = name;
	b.slot = (int)l.regions()[(size_t)region].buildings.size();
	b.id = T::newBuildingId(l);
	T::regions(l)[(size_t)region].buildings.push_back(b);
	return b.id;
}

void own(LivingWorldLogic &l, int player, std::initializer_list<int> regions)
{
	for (int r : regions)
	{
		T::regions(l)[(size_t)r].owner = player;
	}
}

// a war with the armies and buildings of the test only
std::unique_ptr<LivingWorldLogic> emptyWar(GameEdition edition, const char *campaign = "Two", int players = 2)
{
	auto l = begin(edition, campaign, players);
	T::armies(*l).clear();
	return l;
}

void endTurn(LivingWorldLogic &l)
{
	std::string err;
	const int turn = l.turn();
	for (size_t p = 0; p < l.players().size(); ++p)
	{
		REQUIRE_MESSAGE(l.endTurn((int)p, &err), err);
	}
	l.update();
	REQUIRE(l.turn() == turn + 1);
	REQUIRE(l.phase() == PHASE_ORDERS);
}

int keyOf(const LivingWorldLogic &l, int army, const std::string &thing)
{
	for (const ArmyMember &m : l.findArmy(army)->members)
	{
		if (m.thingTemplate == thing)
		{
			return m.key;
		}
	}
	return 0;
}

GameMessage message(int type, int sender, std::initializer_list<int> args)
{
	GameMessage m(type, sender);
	for (int a : args)
	{
		m.appendIntegerArgument(a);
	}
	return m;
}

std::string fileName(const std::string &path)
{
	return path.substr(path.find_last_of('\\') + 1);
}
// the build folder in a source path a draw is logged with: the two games were built in different ones
bool fromFolder(const std::string &path, GameEdition e)
{
	return path.rfind(e == kRotwk ? "E:\\Builds\\BFME2X\\Code\\" : "C:\\projects\\bfme2patch103\\bfme2\\Code\\", 0) == 0;
}
} // namespace

TEST_CASE("bfme2 wotr rules: the table of both editions")
{
	using namespace EditionRules;
	CHECK(bfme2(kBfme2));
	CHECK_FALSE(bfme2(kRotwk));
	// what only RotWK has
	for (const auto rule : { strategicTreasury, rotwkRegionBonuses, aiVotesToRetreat, reinforcementSecondTry, garrisonKeepsNewUnits, scenarioRestrictions, campaignVictoryTypes,
			 aiPlansByTreasury, garrisonMoveNeedsRoom, aiCapitalsFirst })
	{
		CHECK(rule(kRotwk));
		CHECK_FALSE(rule(kBfme2));
	}
	// what only BFME2 has
	for (const auto rule : { queueNeedsWorldCommandPoints, productionNeedsWorldCommandPoints, disbandWaitsForTurnEnd, cutOffArmyRetreatsHome })
	{
		CHECK_FALSE(rule(kRotwk));
		CHECK(rule(kBfme2));
	}
	CHECK(moveAllowance(kRotwk, false) == 2);
	CHECK(moveAllowance(kRotwk, true) == 1);
	CHECK(moveAllowance(kBfme2, false) == 1);
	CHECK(moveAllowance(kBfme2, true) == 1);
	CHECK(moveStepCost(kRotwk, true) == 1);
	CHECK(moveStepCost(kRotwk, false) == 2);
	CHECK(moveStepCost(kBfme2, true) == 1);
	CHECK(moveStepCost(kBfme2, false) == 1);
	for (int type = 0; type < AR_UNIT_TYPE_COUNT; ++type)
	{
		CAPTURE(type);
		CHECK(autoResolveUnitType(kRotwk, type) == type);
		CHECK(autoResolveUnitType(kBfme2, type) == (type == AR_SIEGE || type == AR_SUPPORT ? (int)AR_INVALID : type));
	}
	// {allied with the region's owner, the winner}: RotWK asks for the player's own side, BFME2 takes the attackers' win for everybody
	CHECK(aiTestBattleWon(kRotwk, true, 0));
	CHECK_FALSE(aiTestBattleWon(kRotwk, true, 1));
	CHECK_FALSE(aiTestBattleWon(kRotwk, false, 0));
	CHECK(aiTestBattleWon(kRotwk, false, 1));
	CHECK(aiTestBattleWon(kBfme2, true, 0));
	CHECK(aiTestBattleWon(kBfme2, true, 1));
	CHECK_FALSE(aiTestBattleWon(kBfme2, false, 0));
	CHECK(aiTestBattleWon(kBfme2, false, 1));
	CHECK(aiRetreatDrawLine(kRotwk) == 0xFD);
	CHECK(aiRetreatDrawLine(kBfme2) == 249);
	CHECK(aiTestBattleDrawLine(kRotwk) == 340);
	CHECK(aiTestBattleDrawLine(kBfme2) == 289);
}

TEST_CASE("bfme2 wotr treasury: RotWK pays, refunds and earns; BFME2 has no strategic treasury (addTreasure RW 0x6E1A40; BFME2 0x8FAEAA, 0x7F1C56)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = begin(e);
		std::string err;
		const PlayerArmy &recruits = *stores().findPlayerArmy("GoodRecruits");
		CHECK(l->treasury(0) == (rotwk ? 5000 : 0));
		CHECK(l->incomePerTurn(0) == (rotwk ? 50 : 0)); // A's FertileTerritoryBonus
		CHECK(l->buildingCost(0, *stores().findBuilding("LWB_GoodBarracks")) == (rotwk ? 500 : 0));
		CHECK(l->unitCost(0, "GoodSoldiers") == (rotwk ? 300 : 0));
		CHECK(l->recruitCost(0, recruits) == (rotwk ? 300 : 0));
		REQUIRE_MESSAGE(l->orderBuild(0, A, "LWB_GoodBarracks", &err), err);
		CHECK(l->treasury(0) == (rotwk ? 4500 : 0));
		REQUIRE_MESSAGE(l->orderDestroyBuilding(0, A, 0, &err), err); // under construction: refunded
		CHECK(l->treasury(0) == (rotwk ? 5000 : 0));
		REQUIRE_MESSAGE(l->orderBuild(0, A, "LWB_GoodBarracks", &err), err);
		endTurn(*l);
		CHECK(l->players()[0].lastIncome == (rotwk ? 50 : 0));
		CHECK(l->treasury(0) == (rotwk ? 4550 : 0));
		REQUIRE_MESSAGE(l->orderRecruit(0, A, 0, 0, &err), err);
		CHECK(l->treasury(0) == (rotwk ? 4250 : 0));
		REQUIRE_MESSAGE(l->orderDequeueAt(0, A, 0, 0, &err), err);
		CHECK(l->treasury(0) == (rotwk ? 4550 : 0));
		REQUIRE_MESSAGE(l->orderBuild(0, A, "LWB_GoodFarm", &err), err);
		CHECK(l->treasury(0) == (rotwk ? 4350 : 0));
		CHECK(l->commandPointLimit(0) == 100);
		endTurn(*l);
		// the farm is finished: its 300 a turn in RotWK only, its 30 command points in both
		CHECK(l->incomePerTurn(0) == (rotwk ? 350 : 0));
		CHECK(l->commandPointLimit(0) == 130);
		CHECK(l->maxWorldCommandPoints(0) == 300);
		// an empty treasury stops a RotWK order and no BFME2 order
		T::players(*l)[0].treasuryAccum = -5000;
		CHECK(l->orderRecruit(0, A, 0, 0, &err) == !rotwk);
	}
}

TEST_CASE("bfme2 wotr recruiting: BFME2 queues only what fits the player's world command points (BFME2 0x8FA83E -> 0x6E1155), RotWK checks none (RW 0x8FF50E)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = begin(e);
		std::string err;
		addBuilding(*l, A, "LWB_GoodBarracks");
		CHECK(l->commandPointsUsed(0) == 40); // the hero army's two soldiers
		for (int i = 0; i < 3; ++i)
		{
			REQUIRE_MESSAGE(l->orderRecruit(0, A, 0, 0, &err), err); // 60, 80, and 100 of 100 still fits
		}
		CHECK(l->commandPointsUsed(0) == 100);
		err.clear();
		CHECK(l->canRecruit(0, A, 0, 0, &err) == rotwk);
		CHECK(l->orderRecruit(0, A, 0, 0, &err) == rotwk);
		CHECK(err == (rotwk ? "" : "the army does not fit the player's command points"));
		CHECK(l->commandPointsUsed(0) == (rotwk ? 120 : 100));
		CHECK(l->queueOf(A, 0).size() == (rotwk ? 4u : 3u));
		// one leaves the queue and another fits again; the archers' 40 points do not
		REQUIRE_MESSAGE(l->orderDequeueAt(0, A, 0, 0, &err), err);
		CHECK(l->commandPointsUsed(0) == (rotwk ? 100 : 80));
		CHECK(l->canRecruit(0, A, 0, 1, &err) == rotwk);
		CHECK(l->canRecruit(0, A, 0, 0, &err));
	}
}

TEST_CASE("bfme2 wotr production: a BFME2 queue waits while the armies fill the world command points (BFME2 0x8FAA81 -> 0x6E112A), RotWK's does not (RW 0x8FF849)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = begin(e);
		std::string err;
		addBuilding(*l, A, "LWB_GoodBarracks");
		REQUIRE_MESSAGE(l->orderRecruit(0, A, 0, 0, &err), err);
		auto soldiers = [&]() -> ArmyMember & { return T::armies(*l)[0].members[1]; };
		REQUIRE(soldiers().thingTemplate == "GoodSoldiers");
		soldiers().quantity = 5; // the hero army alone has all 100 points
		endTurn(*l);
		auto garrison = [&]() -> const Army * {
			for (const Army &a : l->armies())
			{
				if (a.owner == 0 && a.garrison)
				{
					return &a;
				}
			}
			return nullptr;
		};
		CHECK((garrison() != nullptr) == rotwk);
		CHECK(l->queueOf(A, 0).size() == (rotwk ? 0u : 1u));
		soldiers().quantity = 4; // 80 and the recruits' 20 are exactly the limit; the queued 20 do not count twice
		endTurn(*l);
		REQUIRE(garrison());
		CHECK(rosterOf(*l, garrison()->id) == Roster{ { "GoodSoldiers", 1 } });
		CHECK(l->queueOf(A, 0).empty());
		CHECK(l->armiesCommandPoints(0) == 100);
		CHECK(l->players()[0].queuedCommandPoints == 0);
	}
}

TEST_CASE("bfme2 wotr movement: a BFME2 hero army moves one region, RotWK's two in friendly land (RW 0x6B57B0, RW 0x7F88CC; BFME2 0x6B27B5, 0x60EC99)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		std::string err;
		const int hero = addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 1 } });
		const int garrison = addArmy(*l, 0, A, "", { { "GoodSoldiers", 1 } });
		// B is nobody's: a border crossing costs RotWK its two points, BFME2 one step
		CHECK(l->moveCost(0, A, B) == (rotwk ? 2 : 1));
		CHECK(l->canOrderMove(0, hero, B));
		CHECK_FALSE(l->canOrderMove(0, garrison, B)); // a garrison stays in friendly land
		own(*l, 0, { A, B, E });
		CHECK(l->moveCost(0, A, B) == 1);
		CHECK(l->moveCost(0, A, E) == 2);
		CHECK(l->canOrderMove(0, garrison, B));
		CHECK_FALSE(l->canOrderMove(0, garrison, E));
		CHECK(l->canOrderMove(0, hero, B));
		CHECK(l->orderMove(0, hero, E, &err) == rotwk);
		if (!rotwk)
		{
			CHECK(err == "A -> E: the move costs 2, the army may spend 1");
		}
		CHECK(l->findArmy(hero)->destination == (rotwk ? E : -1));
		if (rotwk)
		{
			REQUIRE(l->cancelMove(0, hero, &err));
		}
		// a member's move has the same reach: from the hero army to the garrison next door, and two regions on
		const int inB = addArmy(*l, 0, B, "", { { "GoodPikes", 1 } });
		const int inE = addArmy(*l, 0, E, "", { { "GoodPikes", 1 } });
		const int key = keyOf(*l, hero, "GoodSoldiers");
		CHECK(l->canMoveArmyMember(hero, key, inB));
		CHECK(l->canMoveArmyMember(hero, key, inE) == rotwk);
		CHECK(l->canSwapArmyMembers(hero, { key }, inB, {}));
		CHECK(l->canSwapArmyMembers(hero, { key }, inE, {}) == rotwk);
		CHECK_FALSE(l->canMoveArmyMember(garrison, keyOf(*l, garrison, "GoodSoldiers"), inE));
	}
}

TEST_CASE("bfme2 wotr disbanding: RotWK disbands at once with a refund (RW 0x6B4933), BFME2 marks and disbands when the orders end (BFME2 0x6B3F3B, 0x80DDD6)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		std::string err;
		const int hero = addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 2 }, { "GoodPikes", 1 } });
		const int armory = addBuilding(*l, A, "LWB_GoodArmory");
		const int soldiers = keyOf(*l, hero, "GoodSoldiers"), pikes = keyOf(*l, hero, "GoodPikes");
		auto member = [&](int key) -> const ArmyMember & {
			const Army *a = l->findArmy(hero);
			const auto it = std::find_if(a->members.begin(), a->members.end(), [&](const ArmyMember &m) { return m.key == key; });
			REQUIRE(it != a->members.end());
			return *it;
		};
		// a hero is never disbanded
		CHECK_FALSE(l->canDisbandArmyMember(hero, keyOf(*l, hero, "GoodHero")));
		REQUIRE(l->orderUpgradeArmyMember(0, hero, pikes, &err));
		REQUIRE(member(pikes).upgradeBuilding == armory);
		REQUIRE(l->regions()[A].buildings[0].upgradesUsed == 1);
		REQUIRE(l->disbandArmyMember(0, hero, pikes, &err));
		CHECK(l->regions()[A].buildings[0].upgradesUsed == 0); // its upgrade is cancelled in both
		if (rotwk)
		{
			CHECK(rosterOf(*l, hero) == Roster{ { "GoodHero", 1 }, { "GoodSoldiers", 2 } });
			CHECK(l->treasury(0) == 5200);
			CHECK(l->commandPointsUsed(0) == 40);
			CHECK_FALSE(l->cancelDisbandArmyMember(0, hero, soldiers, &err));
			CHECK_FALSE(l->disbandArmy(0, hero, &err));
			CHECK(err == "that army cannot be disbanded");
			continue;
		}
		CHECK(member(pikes).disbanding);
		CHECK(member(pikes).upgradeBuilding == 0);
		CHECK(l->commandPointsUsed(0) == 60); // it still counts
		CHECK(l->treasury(0) == 0);
		CHECK_FALSE(l->canDisbandArmyMember(hero, pikes)); // marked already
		CHECK_FALSE(l->disbandArmyMember(0, hero, pikes, &err));
		CHECK_FALSE(l->disbandArmyMember(1, hero, soldiers, &err)); // another player's army
		CHECK_FALSE(l->cancelDisbandArmyMember(1, hero, pikes, &err));
		REQUIRE(l->cancelDisbandArmyMember(0, hero, pikes, &err));
		CHECK_FALSE(member(pikes).disbanding);
		CHECK(member(pikes).upgradeBuilding == 0); // the upgrade stays cancelled
		CHECK(l->canDisbandArmyMember(hero, pikes));
		// the whole army: all but the hero; then the soldiers' mark is taken back
		REQUIRE_MESSAGE(l->disbandArmy(0, hero, &err), err);
		CHECK_FALSE(member(keyOf(*l, hero, "GoodHero")).disbanding);
		CHECK(member(soldiers).disbanding);
		CHECK(member(pikes).disbanding);
		REQUIRE(l->cancelDisbandArmyMember(0, hero, soldiers, &err));
		const int garrison = addArmy(*l, 0, A, "", { { "GoodSoldiers", 1 } });
		REQUIRE(l->disbandArmy(0, garrison, &err));
		endTurn(*l);
		CHECK(rosterOf(*l, hero) == Roster{ { "GoodHero", 1 }, { "GoodSoldiers", 2 } });
		CHECK(rosterOf(*l, garrison).empty()); // the army stays, empty
		CHECK(l->commandPointsUsed(0) == 40);
	}
}

TEST_CASE("bfme2 wotr messages: MSG_LW_DISBAND_ARMY 0x6B2 and MSG_LW_CANCEL_ARMY_MEMBER_DISBAND 0x6B3 run in BFME2 and stay a named stop in RotWK")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		const int army = addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 2 }, { "GoodPikes", 1 } });
		const int soldiers = keyOf(*l, army, "GoodSoldiers");
		std::string err;
		CHECK(l->dispatch(message(MSG_LW_DISBAND_ARMY, 0, { army }), 0, &err) == !rotwk);
		CHECK(l->dispatch(message(MSG_LW_CANCEL_ARMY_MEMBER_DISBAND, 0, { army, soldiers }), 0, &err) == !rotwk);
		CHECK(l->refusedOrders() == (rotwk ? 2u : 0u));
		const std::vector<ArmyMember> &members = l->findArmy(army)->members;
		REQUIRE(members.size() == 3);
		CHECK_FALSE(members[0].disbanding);
		CHECK_FALSE(members[1].disbanding);
		CHECK(members[2].disbanding == !rotwk);
		if (rotwk)
		{
			CHECK(err.find("not ported (S-1336)") != std::string::npos);
			continue;
		}
		// a damaged message, another player's army
		CHECK_FALSE(l->dispatch(message(MSG_LW_DISBAND_ARMY, 0, {}), 0, &err));
		CHECK(err.find("the argument is not an army") != std::string::npos);
		CHECK_FALSE(l->dispatch(message(MSG_LW_CANCEL_ARMY_MEMBER_DISBAND, 0, { army }), 0, &err));
		CHECK(err.find("the arguments are not (army, key)") != std::string::npos);
		CHECK_FALSE(l->dispatch(message(MSG_LW_DISBAND_ARMY, 1, { army }), 1, &err));
		CHECK(l->refusedOrders() == 3u);
	}
}

TEST_CASE("bfme2 wotr retreats: a beaten army without friendly neighbours dies in RotWK (RW 0x6BABA8); in BFME2 it goes home or to the nearest friendly land "
	"(BFME2 0x6B9FDB, 0x7EFB2E)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		struct Case
		{
			const char *name;
			std::vector<int> mine;
			int target; // BFME2's region, -1 none
			bool home;
		};
		const Case cases[] = {
			{ "home", { A, E }, A, true },     // the home region first, E is as near
			{ "nearest", { E }, E, false },    // home is lost
			{ "no land", {}, -1, false },
		};
		for (const Case &c : cases)
		{
			CAPTURE(c.name);
			auto l = emptyWar(e);
			own(*l, 1, { A, B, C, D, E });
			for (int r : c.mine)
			{
				own(*l, 0, { r });
			}
			l->clearNotices();
			const int army = addArmy(*l, 0, C, "GoodHero", { { "GoodSoldiers", 1 } });
			T::prepareRetreat(*l, army);
			REQUIRE(l->retreatList() == std::vector<int>{ army });
			T::prepareRetreats(*l);
			CHECK(l->retreatList().empty());
			if (rotwk)
			{
				CHECK(l->findArmy(army) == nullptr);
				REQUIRE(l->notices().size() == 1);
				CHECK(l->notices()[0].kind == StrategicNotice::HERO_KILLED);
				continue;
			}
			REQUIRE(l->findArmy(army));
			CHECK(l->findArmy(army)->destination == c.target);
			const bool moved = c.target != -1;
			REQUIRE(l->notices().size() == (moved ? 1u : 0u));
			if (moved)
			{
				const StrategicNotice &n = l->notices()[0];
				CHECK(n.kind == StrategicNotice::HERO_CUT_OFF);
				CHECK(n.player == 0);
				CHECK(n.hero == "GoodHero");
				CHECK(n.region == c.target);
				CHECK(n.home == c.home);
				T::doRetreats(*l);
				CHECK(l->findArmy(army)->region == c.target);
			}
		}
		// one friendly neighbour: both editions go there, without a notice
		auto l = emptyWar(e);
		own(*l, 1, { C, D, E });
		own(*l, 0, { A, B });
		l->clearNotices();
		const int army = addArmy(*l, 0, C, "GoodHero", {});
		T::prepareRetreat(*l, army);
		T::prepareRetreats(*l);
		REQUIRE(l->findArmy(army));
		CHECK(l->findArmy(army)->destination == B);
		CHECK(l->notices().empty());
	}
}

TEST_CASE("bfme2 wotr battles: a reinforcement's walk-on points: RotWK tries a second pair (RW 0x80F754), BFME2 goes on to the start position (BFME2 0x80CCC6); "
	"RotWK's region bonuses give their owner cash and units")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e, "Three", 3);
		std::string err;
		own(*l, 0, { A, B, C }); // the battle's region C is Good's: its reinforcements may use the defender's points; A and B give the bonus
		addArmy(*l, 0, C, "GoodHero", { { "GoodSoldiers", 1 } });
		const int second = addArmy(*l, 0, C, "GoodHero", { { "GoodSoldiers", 1 } });
		T::armies(*l).back().movedFrom = B;
		addArmy(*l, 1, C, "EvilHero", { { "EvilOrcs", 1 } });
		addArmy(*l, 2, C, "GoodHero", { { "GoodSoldiers", 1 } });
		T::toBattles(*l);
		REQUIRE(l->battles().size() == 1);
		REQUIRE(l->battles()[0].sides.size() == 3);
		BattleSetup battle;
		REQUIRE_MESSAGE(l->chooseRts(0, &battle, &err), err);
		const auto start = std::find_if(battle.armyStarts.begin(), battle.armyStarts.end(), [&](const BattleSetup::ArmyStart &s) { return s.armyId == second; });
		REQUIRE(start != battle.armyStarts.end());
		CHECK(start->state == 2);
		CHECK(start->arrivalFrame == 900); // 180 seconds
		typedef std::vector<std::pair<std::string, std::string>> Points;
		const std::pair<std::string, std::string> fromB{ "WOTRSpawnPoint_B_1", "WOTRGatherPoint_B_1" };
		const std::pair<std::string, std::string> defender{ "WOTRSpawnPoint_DefenderReinforcements_1", "WOTRGatherPoint_DefenderReinforcements_1" };
		const std::pair<std::string, std::string> startPosition{ "Player_2_Start", "Player_2_Start_Rally" };
		CHECK(start->spawnPoints == (rotwk ? Points{ fromB, defender, startPosition } : Points{ fromB, startPosition }));
		const auto good = std::find_if(battle.playerStarts.begin(), battle.playerStarts.end(), [](const BattleSetup::PlayerStart &p) { return p.player == 0; });
		REQUIRE(good != battle.playerStarts.end());
		CHECK(good->cash == (rotwk ? 3500u : 2500u)); // its region has a fort (StartingCashRTSWithFort), and RotWK's ExtraStartResources
		CHECK(good->bonusUnits == (rotwk ? std::vector<std::string>{ "GoodPorter", "GoodInnUnit" } : std::vector<std::string>{}));
		CHECK(good->bonusPoints == 13);
	}
}

TEST_CASE("bfme2 wotr battles: the units left in a winner's garrison: RotWK keeps and charges them (RW 0x6BC7F0), BFME2 keeps one for each it had (BFME2 0x6BBD52)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto run = [&](const Roster &before, const Roster &after, int *spent) {
			auto l = emptyWar(e);
			const int garrison = addArmy(*l, 0, A, "", before);
			std::map<int, std::vector<ArmyMember>> pre;
			pre[garrison] = l->findArmy(garrison)->members;
			T::armies(*l).clear();
			const int again = addArmy(*l, 0, A, "", after);
			T::armies(*l)[0].id = garrison;
			REQUIRE(again != garrison);
			Battle b;
			b.region = A;
			b.armies = { garrison };
			const int had = l->treasury(0);
			T::consumeGarrison(*l, garrison, b, pre);
			*spent = had - l->treasury(0);
			return rosterOf(*l, garrison);
		};
		int spent = 0;
		// before: soldiers 20, archers 40, pikes 20. After, lightest first: ram 10, soldiers 20, soldiers 20, longbows 30, guards 50.
		// BFME2: the first soldiers by name, the longbows by type, for the pikes the lightest that is no heavier (the ram). RotWK charges all but the
		// soldiers it had: 400 + 300 + 250 + 700
		const Roster after{ { "GoodGuards", 1 }, { "GoodSoldiers", 1 }, { "GoodLongbows", 1 }, { "GoodSoldiers", 1 }, { "GoodRam", 1 } };
		const Roster kept = run({ { "GoodSoldiers", 1 }, { "GoodArchers", 1 }, { "GoodPikes", 1 } }, after, &spent);
		CHECK(kept == (rotwk ? after : Roster{ { "GoodSoldiers", 1 }, { "GoodLongbows", 1 }, { "GoodRam", 1 } }));
		CHECK(spent == (rotwk ? 1650 : 0));
		// a heavier unit never replaces a lighter one, not even of its own type
		CHECK(run({ { "GoodSoldiers", 1 } }, { { "GoodGuards", 1 } }, &spent) == (rotwk ? Roster{ { "GoodGuards", 1 } } : Roster{}));
		CHECK(spent == (rotwk ? 700 : 0));
		// and a hero replaces nobody
		CHECK(run({ { "GoodSoldiers", 1 } }, { { "GoodHero", 1 } }, &spent) == (rotwk ? Roster{ { "GoodHero", 1 } } : Roster{}));
		CHECK(spent == (rotwk ? 1000 : 0));
	}
}

TEST_CASE("bfme2 wotr units: BFME2 has no SIEGE and no SUPPORT autoresolve type (names BFME2 0xDC85E0, RW 0xDADBE4)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = begin(e);
		CHECK(l->unitInfo("GoodRam").autoResolveUnitType == (rotwk ? AR_SIEGE : AR_INVALID));
		CHECK(l->unitInfo("GoodMedics").autoResolveUnitType == (rotwk ? AR_SUPPORT : AR_INVALID));
		CHECK(l->unitInfo("GoodSoldiers").autoResolveUnitType == AR_SOLDIER);
		CHECK(l->unitInfo("GoodHero").autoResolveUnitType == AR_HERO);
	}
}

TEST_CASE("bfme2 wotr region bonuses: the seven ConcurrentRegionBonus rows RotWK added and FertileTerritoryBonus do nothing in BFME2 (LivingWorldPlayer + 0x2B4 ..)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		own(*l, 0, { A, B });
		const T::Bonuses b = T::bonuses(*l, 0);
		// both games' rows
		CHECK(b.army == 11);
		CHECK(b.resource == 12);
		CHECK(b.legendary == 13);
		CHECK(b.attack == 14);
		CHECK(b.defense == 15);
		CHECK(b.experience == 16);
		// RotWK's
		CHECK(b.fertile == (rotwk ? 50 : 0));
		CHECK(b.extraStartResources == (rotwk ? 1000 : 0));
		CHECK(b.buildingDiscount == (rotwk ? 100 : 0));
		CHECK(b.freeInnUnits == (rotwk ? 2 : 0));
		CHECK(b.discountedSiegeUnits == (rotwk ? 3 : 0));
		CHECK(b.discountedHeroUnits == (rotwk ? 4 : 0));
		CHECK(b.freeBuilder == (rotwk ? 5 : 0));
		CHECK(b.discountedBarracksUnits == (rotwk ? 60 : 0));
		CHECK(l->commandPointLimit(0) == 111);
		CHECK(l->unitCost(0, "GoodSoldiers") == (rotwk ? 240 : 0));
		CHECK(l->buildingCost(0, *stores().findBuilding("LWB_GoodBarracks")) == (rotwk ? 400 : 0));
	}
}

TEST_CASE("bfme2 wotr scenarios: DisabledFactions, HistoricalScenario and the Rules tab's victory types are RotWK's (RW 0xC7A410, 0xC7A3FC, 0x9026F2)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		std::string err;
		LivingWorldLogic disabled(stores(), units);
		CHECK(disabled.start(setup(e, "Disabled", true), &err) == !rotwk);
		CHECK(err == (rotwk ? "slot 1: the scenario disables the faction 'FactionEvil'" : ""));

		auto historical = begin(e, "Historical");
		CHECK(historical->players()[0].capital == (rotwk ? E : A));
		CHECK(historical->players()[0].team == (rotwk ? 3 : 1));
		CHECK(historical->players()[1].capital == (rotwk ? C : D));
		CHECK(historical->players()[1].team == (rotwk ? 1 : 2));

		auto rules = begin(e, "RulesTab");
		const std::vector<Condition> &victory = T::conditions(*rules, 2);
		REQUIRE(victory.size() == 1);
		CHECK(victory[0].numControlledRegionsGreaterOrEqualTo == (rotwk ? 2 : 5));
	}
}

TEST_CASE("bfme2 wotr AI: its vote on a battle: RotWK fights a test battle and may retreat (RW 0x9001FB), BFME2 has no opinion (BFME2 0x8FB350)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		// the human Good, its AI ally and Evil
		GameSetup g = setup(e, "Three", true, 3);
		g.slots[2].human = false;
		g.slots[2].team = 1;
		LivingWorldLogic l(stores(), units);
		std::string err;
		REQUIRE_MESSAGE(l.start(g, &err), err);
		T::armies(l).clear();
		addArmy(l, 0, B, "GoodHero", { { "GoodSoldiers", 1 } });
		const int ally = addArmy(l, 2, B, "GoodHero", { { "GoodSoldiers", 1 } });
		addArmy(l, 1, B, "EvilHero", { { "EvilOrcs", 40 } });
		T::toBattles(l);
		REQUIRE(l.battles().size() == 1);
		l.enableRandomCallLog(true);
		l.clearRandomCalls();
		CHECK(T::ai(l).battleChoice(2, l.battles()[0]) == (rotwk ? 2 : 4));
		CHECK(l.randomCalls().empty() == !rotwk);
		BattleSetup battle;
		REQUIRE_MESSAGE(l.chooseRts(0, &battle, &err), err);
		CHECK(battle.battleIndex == 0);
		const std::vector<int> &in = l.battles()[0].armies;
		CHECK((std::find(in.begin(), in.end(), ally) != in.end()) == !rotwk); // BFME2's ally stays and fights
	}
}

TEST_CASE("bfme2 wotr AI: the draw of a retreat with a choice names its game's file and line (RW 0x900533 line 253, BFME2 0x8FB600 line 249)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		auto l = emptyWar(e);
		own(*l, 0, { A, E });
		const int army = addArmy(*l, 0, B, "GoodHero", {});
		T::retreatList(*l).push_back(army);
		l->clearRandomCalls();
		T::retreatPhase(*l, 0);
		REQUIRE(l->randomCalls().size() == 1);
		const GameLogicRandom::Call &draw = l->randomCalls()[0];
		CHECK(draw.line == (e == kRotwk ? 253 : 249));
		CHECK(fromFolder(draw.file, e));
		CHECK(fileName(draw.file) == "LivingWorldAI.cpp");
		CHECK(draw.lo == 0);
		CHECK(draw.hi == 1);
		CHECK(l->findArmy(army)->destination == (draw.result == 0 ? A : E));
	}
}

TEST_CASE("bfme2 wotr AI: the unit weights (RW 0x9A6BB5 nine ratios, BFME2 0x99D74B seven) and an army's mean command points (BFME2 0x902FE9)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = begin(e);
		const T::PlayerAI &p = T::plan(*l, 0);
		const float scale = SimMath::divf32(1.0f, rotwk ? 100.0f : 80.0f); // 40 + 30 + 10, and RotWK's siege 10 and support 10
		const float ratios[10] = { 40.0f, 30.0f, 0.0f, 0.0f, 0.0f, 10.0f, 0.0f, rotwk ? 10.0f : 0.0f, rotwk ? 10.0f : 0.0f, 0.0f };
		for (int type = 0; type < 10; ++type)
		{
			CAPTURE(type);
			CHECK(p.weight[type] == SimMath::mulf32(ratios[type], scale));
		}
		// the barracks: (20 + 40 + 30) / 3 = 30; the armory's guards: (30 + 50) / 1 = 80, retail's own sum
		CHECK(p.bt.averageArmyCP == (rotwk ? 0.0f : 80.0f));
		CHECK(T::plan(*l, 1).bt.averageArmyCP == (rotwk ? 0.0f : 20.0f));
		// what each plans with
		T::startPlanning(*l, 0, 5);
		CHECK(p.budget == (rotwk ? 5000 : 0));
		CHECK(p.usedCP == (rotwk ? 0 : 40));
		CHECK(p.limitCP == (rotwk ? 0 : 100));
		CHECK(p.maxCP == (rotwk ? 0 : 300));
	}
}

TEST_CASE("bfme2 wotr AI recruits: RotWK's spends the treasury (RW 0x9A747A), BFME2's the free command points (BFME2 0x99DD3F, 0x99D90C)")
{
	auto war = [](GameEdition e) {
		auto l = emptyWar(e);
		addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 2 } });
		addBuilding(*l, A, "LWB_GoodBarracks");
		return l;
	};
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		// no money, free command points: only BFME2 recruits
		auto poor = war(e);
		T::players(*poor)[0].treasuryAccum = -5000;
		T::startPlanning(*poor, 0, 2);
		T::troopProducer(*poor, 0);
		CHECK(T::plan(*poor, 0).spawnOrders.empty() == rotwk);
		// money, no free command points: only RotWK does
		auto full = war(e);
		T::armies(*full)[0].members[1].quantity = 5;
		T::startPlanning(*full, 0, 2);
		T::troopProducer(*full, 0);
		CHECK(T::plan(*full, 0).spawnOrders.empty() == !rotwk);
	}
	// BFME2's needed troops. The tallies add entry keys: hero 1, soldiers 2, in all 3. Wanted: soldiers max((int)1.5, 1) - 2 -> 0, archers
	// max((int)1.125, 1) = 1, every other type 1 but the hero 1 - 1 = 0. The barracks has soldiers and archers: archers, one of two by the draw
	auto l = war(kBfme2);
	T::PlayerAI &p = T::startPlanning(*l, 0, 2);
	l->clearRandomCalls();
	T::troopProducer(*l, 0);
	REQUIRE(l->randomCalls().size() == 1);
	const GameLogicRandom::Call draw = l->randomCalls()[0];
	CHECK(draw.line == 246);
	CHECK(fromFolder(draw.file, kBfme2));
	CHECK(fileName(draw.file) == "LivingWorldAIInformation.cpp");
	CHECK(draw.lo == 0);
	CHECK(draw.hi == 1);
	REQUIRE(p.spawnOrders.size() == 1);
	CHECK(p.spawnOrders[0].buildingId == l->regions()[A].buildings[0].id);
	CHECK(p.spawnOrders[0].unit.armyIndex == 1 + draw.result); // the archers, the longbows
	CHECK(p.usedCP == 40 + (draw.result == 0 ? 40 : 30));
	CHECK(p.want[AR_SOLDIER] == 0);
	CHECK(p.want[AR_ARCHER] == 0);
	CHECK(p.want[AR_PIKEMEN] == 1);
	CHECK(p.want[AR_HERO] == 0);
	// 30 free points: an army of 30 is not below them, so neither fits; the want goes down all the same
	auto tight = war(kBfme2);
	T::PlayerAI &q = T::startPlanning(*tight, 0, 2);
	q.limitCP = 70;
	T::troopProducer(*tight, 0);
	CHECK(q.spawnOrders.empty());
	CHECK(q.usedCP == 40);
	CHECK(q.want[AR_ARCHER] == 0);
}

TEST_CASE("bfme2 wotr AI recruits: against an enemy near by BFME2 draws a chain and an army twice and keeps the second pair (BFME2 0x99DB48, 0x90010D, 0x90024C)")
{
	auto l = emptyWar(kBfme2);
	addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 2 } });
	addArmy(*l, 1, B, "EvilHero", { { "EvilOrcs", 2 } });
	addBuilding(*l, A, "LWB_GoodBarracks");
	T::PlayerAI &p = T::startPlanning(*l, 0, 5);
	l->clearRandomCalls();
	T::troopProducer(*l, 0);
	const std::vector<GameLogicRandom::Call> &draws = l->randomCalls();
	REQUIRE(draws.size() == 4);
	const int lines[4] = { 217, 224, 291, 298 };
	for (int i = 0; i < 4; ++i)
	{
		CAPTURE(i);
		CHECK(draws[(size_t)i].line == lines[i]);
		CHECK(fromFolder(draws[(size_t)i].file, kBfme2));
		CHECK(draws[(size_t)i].lo == 0);
		// two of the barracks' chains hit soldiers first: the empty default chain (its first default type; the soldiers' own) and the anti-soldier chain,
		// which the archers and the longbows have
		CHECK(draws[(size_t)i].hi == (i % 2 == 0 || draws[(size_t)i - 1].result == 1 ? 1 : 0));
	}
	REQUIRE(p.spawnOrders.size() == 1);
	const int army = draws[2].result == 0 ? 0 : 1 + draws[3].result;
	CHECK(p.spawnOrders[0].unit.armyIndex == army);
	CHECK(p.usedCP == 40 + (army == 0 ? 20 : army == 1 ? 40 : 30));
	// at level 2 the enemy is not answered: the needed troops' one draw
	auto easy = emptyWar(kBfme2);
	addArmy(*easy, 0, A, "GoodHero", { { "GoodSoldiers", 2 } });
	addArmy(*easy, 1, B, "EvilHero", { { "EvilOrcs", 2 } });
	addBuilding(*easy, A, "LWB_GoodBarracks");
	T::startPlanning(*easy, 0, 2);
	easy->clearRandomCalls();
	T::troopProducer(*easy, 0);
	REQUIRE(easy->randomCalls().size() == 1);
	CHECK(easy->randomCalls()[0].line == 246);
}

TEST_CASE("bfme2 wotr AI recruits: from level 4 the regions near hero armies come first (BFME2 0x99D8A5)")
{
	for (const int hero : { A, D })
	{
		CAPTURE(hero);
		auto l = emptyWar(kBfme2);
		own(*l, 0, { A, D });
		const int inA = addBuilding(*l, A, "LWB_GoodBarracks"), inD = addBuilding(*l, D, "LWB_GoodBarracks");
		addArmy(*l, 0, hero, "GoodHero", {});
		T::PlayerAI &p = T::startPlanning(*l, 0, 4);
		p.limitCP = 300;
		const int other = hero == A ? D : A;
		CHECK(T::regionPriority(*l, 0, hero) == 10u);
		CHECK(T::regionPriority(*l, 0, other) == 0u); // three regions away
		T::troopProducer(*l, 0);
		REQUIRE(p.spawnOrders.size() == 2);
		CHECK(p.spawnOrders[0].buildingId == (hero == A ? inA : inD));
		CHECK(p.spawnOrders[1].buildingId == (hero == A ? inD : inA));
		// an enemy army next to both adds ten to each that is nearer than three regions
		addArmy(*l, 1, B, "EvilHero", {});
		T::startPlanning(*l, 0, 4);
		CHECK(T::regionPriority(*l, 0, hero) == 20u);
		CHECK(T::regionPriority(*l, 0, other) == 10u);
	}
}

TEST_CASE("bfme2 wotr AI builds: BFME2 plans farms and barracks from the command points without a draw (BFME2 0x99D2DA), RotWK from the treasury with draws (RW 0x9A63BD)")
{
	// a free plot in A, the enemy hero three regions away: barracks (3 - 0.5^2 / 2) * 40 * 3 = 345, a farm 3 * 50 * 1.5 = 225, an armory 3 * 75 = 225
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 2 } });
		addArmy(*l, 1, D, "EvilHero", {});
		T::startPlanning(*l, 0, 5);
		l->clearRandomCalls();
		T::builder(*l, 0);
		CHECK(l->randomCalls().empty() == !rotwk);
		for (const GameLogicRandom::Call &c : l->randomCalls())
		{
			CHECK(c.real);
			CHECK(fileName(c.file) == "LivingWorldAIBuilder.cpp");
		}
		// without money RotWK can only name the farm it falls back to (RW 0x9A6AF9), which the order then refuses; BFME2 plans as before
		T::players(*l)[0].treasuryAccum = -5000;
		T::PlayerAI &p = T::startPlanning(*l, 0, 5);
		T::builder(*l, 0);
		REQUIRE(p.buildOrders.size() == 1);
		if (rotwk)
		{
			CHECK(p.buildOrders[0].buildingTemplate == "LWB_GoodFarm");
			CHECK_FALSE(l->orderBuild(0, A, "LWB_GoodFarm", nullptr));
			continue;
		}
		CHECK_FALSE(p.buildOrders[0].destroy);
		CHECK(p.buildOrders[0].region == A);
		CHECK(p.buildOrders[0].buildingTemplate == "LWB_GoodBarracks");
		CHECK(p.limitCP == 100);
	}
	// the points are used up: no barracks is wanted (the free 0 over 80 and a half: 0), the farm ties the armory and comes first; its 30 points count at once
	{
		auto l = emptyWar(kBfme2);
		addArmy(*l, 0, A, "GoodHero", { { "GoodSoldiers", 5 } });
		addArmy(*l, 1, D, "EvilHero", {});
		T::PlayerAI &p = T::startPlanning(*l, 0, 5);
		T::builder(*l, 0);
		REQUIRE(p.buildOrders.size() == 1);
		CHECK(p.buildOrders[0].buildingTemplate == "LWB_GoodFarm");
		CHECK(p.limitCP == 130);
	}
	// B is full with a farm, the enemy next door: the farm is worth 1 * 50 * 1.5 = 75, a barracks (3 - 1.5^2 / 2) * 40 * 3 = 225, more than half as much again
	{
		auto l = emptyWar(kBfme2);
		own(*l, 0, { B });
		T::regions(*l)[A].owner = -1;
		addArmy(*l, 0, B, "GoodHero", { { "GoodSoldiers", 2 } });
		addArmy(*l, 1, C, "EvilHero", {});
		const int farm = addBuilding(*l, B, "LWB_GoodFarm");
		T::PlayerAI &p = T::startPlanning(*l, 0, 5);
		T::builder(*l, 0);
		REQUIRE(p.buildOrders.size() == 2);
		CHECK(p.buildOrders[0].destroy);
		CHECK(p.buildOrders[0].buildingId == farm);
		CHECK(p.buildOrders[0].region == B);
		CHECK_FALSE(p.buildOrders[1].destroy);
		CHECK(p.buildOrders[1].buildingTemplate == "LWB_GoodBarracks");
		CHECK(p.limitCP == 70); // the farm's 30 points are gone
	}
}

TEST_CASE("bfme2 wotr AI garrisons: BFME2's go one region towards the nearest hero without a draw (BFME2 0x99BB50), RotWK draws a goal (RW 0x9A4205); "
	"BFME2 carries the move out without asking for room (BFME2 0x8FB7B2, RW 0x9006E5)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		own(*l, 0, { A, B, E });
		addArmy(*l, 0, E, "GoodHero", {});
		const int garrison = addArmy(*l, 0, A, "", { { "GoodSoldiers", 1 } });
		T::PlayerAI &p = T::startPlanning(*l, 0, 5);
		l->clearRandomCalls();
		T::garrisonMover(*l, 0);
		if (rotwk)
		{
			REQUIRE(l->randomCalls().size() == 1);
			CHECK(l->randomCalls()[0].line == 73);
			CHECK(l->randomCalls()[0].hi == 6);
		}
		else
		{
			CHECK(l->randomCalls().empty());
			REQUIRE(p.armyOrders.size() == 1);
			CHECK(p.armyOrders[0].armyId == garrison);
			CHECK(p.armyOrders[0].region == B);
			CHECK(p.armyOrders[0].targetArmyId == 0);
			CHECK_FALSE(p.armyOrders[0].flag);
		}
		// the same order in both: no garrison waits in B
		AIArmyOrder go;
		go.armyId = garrison;
		go.region = B;
		p.armyOrders = { go };
		T::garrisonExecutor(*l, 0);
		CHECK(l->findArmy(garrison)->destination == (rotwk ? -1 : B));
		CHECK(p.armyOrders.empty());

		// a hero army next door takes the garrison's members in both editions
		auto near1 = emptyWar(e);
		own(*near1, 0, { A, B });
		const int hero = addArmy(*near1, 0, B, "GoodHero", {});
		const int men = addArmy(*near1, 0, A, "", { { "GoodSoldiers", 1 } });
		T::PlayerAI &q = T::startPlanning(*near1, 0, 5);
		near1->clearRandomCalls();
		T::garrisonMover(*near1, 0);
		CHECK(near1->randomCalls().empty());
		REQUIRE(q.armyOrders.size() == 1);
		CHECK(q.armyOrders[0].armyId == men);
		CHECK(q.armyOrders[0].targetArmyId == hero);
	}
}

TEST_CASE("bfme2 wotr AI heroes: where a hero army goes (BFME2 0x99C93C scores no building plots and no fort; RW 0x9A5807 does)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		auto l = emptyWar(e);
		own(*l, 0, { A, B });
		const int hero = addArmy(*l, 0, B, "GoodHero", {});
		T::PlayerAI &p = T::startPlanning(*l, 0, 4);
		T::armyMover(*l, 0);
		// from B, no enemy army about, Evil's D two away. BFME2: E 20 + 10 + 10 = 40, C 7 + 10 + 10 (nearer to D) + 10 = 37, home A 5 + 5 = 10.
		// RotWK: C 7 + 30 + 10 + 10 + (3 plots) 10 + (fort) 25 = 92, E 20 + 30 + 10 + 0 = 60
		REQUIRE(p.armyOrders.size() == 1);
		CHECK(p.armyOrders[0].armyId == hero);
		CHECK(p.armyOrders[0].flag);
		CHECK(p.armyOrders[0].region == (e == kRotwk ? C : E));
	}
}

TEST_CASE("bfme2 wotr AI heroes: an unowned region completes a region bonus in BFME2 (BFME2 0x99C631) and not in RotWK (RW 0x9A53E6)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		const int hero = addArmy(*l, 0, A, "GoodHero", {});
		T::PlayerAI &p = T::startPlanning(*l, 0, 4);
		T::bonusPass(*l, 0); // A is Good's, B nobody's
		REQUIRE(p.armyOrders.size() == (rotwk ? 0u : 1u));
		if (!rotwk)
		{
			CHECK(p.armyOrders[0].armyId == hero);
			CHECK(p.armyOrders[0].region == B);
		}
		// both held: nothing to complete
		own(*l, 0, { A, B });
		T::startPlanning(*l, 0, 4);
		T::bonusPass(*l, 0);
		CHECK(p.armyOrders.empty());
	}
}

TEST_CASE("bfme2 wotr AI heroes: the test battle: an unowned region always counts as won in BFME2 (BFME2 0x99C15B), RotWK must win it (RW 0x9A4EBE)")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e);
		const int hero = addArmy(*l, 0, B, "GoodHero", { { "GoodSoldiers", 1 } });
		addArmy(*l, 1, C, "EvilHero", { { "EvilOrcs", 40 } });
		addArmy(*l, 1, D, "EvilHero", { { "EvilOrcs", 1 } });
		T::startPlanning(*l, 0, 5);
		l->clearRandomCalls();
		CHECK(T::testBattle(*l, C, 1, 0, hero, 5) == (rotwk ? 2 : 0));
		// the army in D, one region on, joins by a draw in three; the one in C is there without one
		std::vector<GameLogicRandom::Call> joins;
		for (const GameLogicRandom::Call &c : l->randomCalls())
		{
			if (fileName(c.file) == "LivingWorldAIArmyMover.cpp")
			{
				joins.push_back(c);
			}
		}
		REQUIRE(joins.size() == 1);
		CHECK(joins[0].line == (rotwk ? 340 : 289));
		CHECK(joins[0].lo == 0);
		CHECK(joins[0].hi == 2);
		CHECK(fromFolder(joins[0].file, e));
		// Evil's own region: lost in both
		own(*l, 1, { C });
		T::startPlanning(*l, 0, 5);
		CHECK(T::testBattle(*l, C, 0, 0, hero, 5) == 2);
		// an ally's region which the enemy takes: BFME2 reads the other side's win as its own (BFME2 0x99C331 .. 0x99C347), RotWK asks for the ally's side
		auto allied = emptyWar(e, "Three", 3);
		T::players(*allied)[2].team = T::players(*allied)[0].team;
		own(*allied, 2, { C });
		const int helper = addArmy(*allied, 0, B, "GoodHero", { { "GoodSoldiers", 1 } });
		addArmy(*allied, 1, C, "EvilHero", { { "EvilOrcs", 40 } });
		T::startPlanning(*allied, 0, 5);
		CHECK(T::testBattle(*allied, C, 0, 0, helper, 5) == (rotwk ? 2 : 0));
	}
}

TEST_CASE("bfme2 wotr AI heroes: the capitals to take: RotWK puts each in front (RW 0x901AA3), BFME2 at the end (BFME2 0x8FCDCF); the home's defence")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		auto l = emptyWar(e, "Capitals", 3);
		std::vector<int> out;
		T::capitals(*l, 0, out);
		T::capitals(*l, 1, out);
		T::capitals(*l, 2, out);
		CHECK(out == (rotwk ? std::vector<int>{ D, A, E } : std::vector<int>{ A, E, D })); // RotWK: the new one and the first change places
		// the enemy next to Good's capital A: the hero army two friendly regions off comes home at once in RotWK (RW 0x9A4C70), one region in BFME2
		// (BFME2 0x99C010, 0x9009AA)
		own(*l, 0, { A, B, C });
		const int hero = addArmy(*l, 0, C, "GoodHero", {});
		addArmy(*l, 1, B, "EvilHero", {});
		T::PlayerAI &p = T::startPlanning(*l, 0, 5);
		T::defendHome(*l, 0);
		REQUIRE(p.armyOrders.size() == 1);
		CHECK(p.armyOrders[0].armyId == hero);
		CHECK(p.armyOrders[0].region == (rotwk ? A : B));
	}
}

TEST_CASE("bfme2 wotr AI: a whole war of two AI players runs each edition's own plans, the same way every time")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		const bool rotwk = e == kRotwk;
		std::string err;
		std::vector<std::uint32_t> hashes[2];
		for (std::vector<std::uint32_t> &h : hashes)
		{
			LivingWorldLogic l(stores(), units);
			l.enableRandomCallLog(true);
			REQUIRE_MESSAGE(l.start(setup(e, "Two", false), &err), err);
			for (int i = 0; i < 30 && !l.finished(); ++i)
			{
				l.update();
				h.push_back(l.stateHash());
				for (const PlayerState &p : l.players())
				{
					REQUIRE(l.treasury((int)(&p - l.players().data())) == (rotwk ? 5000 + p.treasuryAccum : 0));
					REQUIRE((rotwk || p.treasuryAccum == 0));
				}
			}
			CHECK(l.ai()->lookupMisses() == 0);
			int plans = 0;
			for (const GameLogicRandom::Call &c : l.randomCalls())
			{
				if (c.file.find("LivingWorldAISupport") != std::string::npos)
				{
					++plans;
					REQUIRE(fromFolder(c.file, e));
				}
			}
			CHECK(plans > 0); // tolerance: how often the AI draws is the whole war's outcome; each draw's file is checked above
		}
		CHECK(hashes[0] == hashes[1]);
	}
}

// ---- saves ----

TEST_CASE("bfme2 wotr save: a war keeps its edition and its disband marks, and plays on as the war that was never saved")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		std::string err;
		auto l = begin(e);
		addBuilding(*l, A, "LWB_GoodBarracks");
		REQUIRE_MESSAGE(l->orderRecruit(0, A, 0, 0, &err), err);
		endTurn(*l);
		const int army = l->armies()[0].id;
		const int soldiers = keyOf(*l, army, "GoodSoldiers");
		if (e == kBfme2)
		{
			const std::uint32_t before = l->stateHash();
			REQUIRE(l->disbandArmyMember(0, army, soldiers, &err));
			CHECK(l->stateHash() != before); // the mark is state
			REQUIRE(l->cancelDisbandArmyMember(0, army, soldiers, &err));
			REQUIRE(l->disbandArmyMember(0, army, soldiers, &err));
		}
		std::vector<std::uint8_t> bytes;
		REQUIRE_MESSAGE(l->saveState(bytes, &err), err);
		LivingWorldLogic copy(stores(), units);
		REQUIRE_MESSAGE(copy.loadState(setup(e, "Two", true), bytes, &err), err);
		CHECK(copy.edition() == e);
		CHECK(copy.stateHash() == l->stateHash());
		CHECK(copy.findArmy(army)->members[1].disbanding == (e == kBfme2));
		CHECK(copy.unitInfo("GoodRam").autoResolveUnitType == (e == kRotwk ? AR_SIEGE : AR_INVALID));
		for (int turn = 0; turn < 3; ++turn)
		{
			endTurn(*l);
			endTurn(copy);
			CHECK(copy.stateHash() == l->stateHash());
		}
		CHECK(rosterOf(copy, army) == (e == kRotwk ? Roster{ { "GoodHero", 1 }, { "GoodSoldiers", 2 } } : Roster{ { "GoodHero", 1 } }));

		// the other edition's game refuses it by name
		const GameEdition other = e == kRotwk ? kBfme2 : kRotwk;
		LivingWorldLogic wrong(stores(), units);
		CHECK_FALSE(wrong.loadState(setup(other, "Two", true), bytes, &err));
		CHECK(err == std::string("the War of the Ring save does not match this game's data: it is a ") + gameEditionTitle(e) + " war, this game runs " + gameEditionTitle(other));
	}
}

TEST_CASE("bfme2 wotr save: a disband mark in a RotWK war or after the orders phase is refused")
{
	for (const GameEdition e : kEditions)
	{
		CAPTURE(std::string(gameEditionName(e)));
		auto l = begin(e);
		std::string err;
		std::vector<std::uint8_t> bytes;
		T::armies(*l)[0].members[1].disbanding = true;
		if (e == kBfme2)
		{
			T::armies(*l)[0].region = T::armies(*l)[1].region; // both armies in D: a battle waits for its humans
			T::toBattles(*l);
			REQUIRE(l->phase() == PHASE_BATTLES);
		}
		REQUIRE_MESSAGE(l->saveState(bytes, &err), err);
		LivingWorldLogic copy(stores(), units);
		CHECK_FALSE(copy.loadState(setup(e, "Two", true), bytes, &err));
		CHECK(err == "the War of the Ring save does not match this game's data: army 1's member 'GoodSoldiers'");
	}
}

TEST_CASE("bfme2 wotr hash: two wars that differ in the edition alone never hash alike")
{
	CHECK(begin(kRotwk)->stateHash() != begin(kBfme2)->stateHash());
}

// The code before the editions split (main at e26e3a012) played this file's world with these setups: 40 wars of two and three AI players, 320 turns. It
// wrote both hashes and the save tests/data/wotr/edition_war_v7.bin (strategic block version 7): RotWK's wars and saves are what they were
TEST_CASE("bfme2 wotr RotWK unchanged: RotWK wars hash as before the editions split, and a version 7 save loads as a RotWK war")
{
	std::string err;
	std::uint32_t all = 0;
	int turns = 0;
	for (const char *campaign : { "Two", "Three" })
	{
		for (std::uint32_t seed = 1; seed <= 20; ++seed)
		{
			GameSetup g = setup(kRotwk, campaign, false, std::string(campaign) == "Two" ? 2 : 3);
			g.seed = seed;
			LivingWorldLogic war(stores(), units);
			REQUIRE_MESSAGE(war.start(g, &err), err);
			for (int i = 0; i < 30 && !war.finished(); ++i)
			{
				war.update();
				all = all * 31u + war.stateHash();
				++turns;
			}
		}
	}
	CHECK(turns == 320);
	CHECK(all == 1283201965u);

	LivingWorldLogic l(stores(), units);
	REQUIRE_MESSAGE(l.start(setup(kRotwk, "Two", false), &err), err);
	for (int i = 0; i < 3; ++i)
	{
		l.update();
	}
	CHECK(l.stateHash() == 4239476624u);
	std::ifstream f(std::string(OPENBFME_TEST_DATA_DIR) + "/wotr/edition_war_v7.bin", std::ios::binary);
	REQUIRE(f.good());
	const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
	LivingWorldLogic old(stores(), units);
	REQUIRE_MESSAGE(old.loadState(setup(kRotwk, "Two", false), bytes, &err), err);
	CHECK(old.edition() == kRotwk);
	CHECK(old.stateHash() == 4239476624u);
	LivingWorldLogic wrong(stores(), units);
	CHECK_FALSE(wrong.loadState(setup(kBfme2, "Two", false), bytes, &err));
	CHECK(err == "the War of the Ring save does not match this game's data: it is a RotWK 2.01 war, this game runs BFME2 1.06");
}

TEST_CASE("bfme2 wotr stops: BFME2's war reports S-7890 after RotWK's list")
{
	CHECK(stopLines(kRotwk) == stopLines());
	const std::vector<std::string> lines = stopLines(kBfme2);
	REQUIRE(lines.size() == stopLines().size() + 1);
	CHECK(std::equal(stopLines().begin(), stopLines().end(), lines.begin()));
	CHECK(lines.back().rfind("[S-7890] ", 0) == 0);
}

TEST_CASE("bfme2 wotr BFME1: BFME1's archives are no BFME2 war: the host's choice stays RotWK's rules")
{
	// what the host passes as GameSetup::edition (GodotLivingWorld::setup)
	auto hostEdition = [](const ArchiveFileSystem &fs) { return isBfme2Data(fs) ? kBfme2 : kRotwk; };
	const std::pair<std::string, std::string> legend{ "Data\\INI\\Default\\SubsystemLegend.ini", "; a legend\r\n" };
	const initest::Fixture bfme1({ legend });
	CHECK_FALSE(statedEdition(bfme1.fsys).has_value());
	CHECK(hostEdition(bfme1.fsys) == kRotwk);
	const initest::Fixture bfme2({ legend, { "Data\\INI\\AwardSystem.ini", "; awards\r\n" } });
	CHECK(statedEdition(bfme2.fsys) == kBfme2);
	CHECK(hostEdition(bfme2.fsys) == kBfme2);
	const initest::Fixture rotwk({ legend, { "Data\\INI\\AwardSystem.ini", "; awards\r\n" }, { "Data\\INI\\Default\\SubsystemLegendExpansion1.ini", "; more\r\n" } });
	CHECK(statedEdition(rotwk.fsys) == kRotwk);
	CHECK(hostEdition(rotwk.fsys) == kRotwk);
	CHECK(GameSetup().edition == kRotwk); // a setup that says nothing
}

// ---- BFME2 1.06's own data ----

TEST_CASE("bfme2 wotr retail: Capital Assault from BFME2 1.06's archives: six AI players play a war to its end by BFME2's rules, twice alike")
{
	retailtest::Mount *mount = retailtest::bfme2Mount();
	if (!mount)
	{
		retailtest::printSkip("bfme2 wotr retail");
		return;
	}
	REQUIRE_MESSAGE(mount->fs, mount->error);
	REQUIRE(isBfme2Data(*mount->fs));
	RetailObjectWorld world(*mount->fs);
	std::string err;
	REQUIRE_MESSAGE(world.load(&err), err);
	// RiskCampaign.ini is not read past its first scenario, the tutorial (AddPlayer, S-1321): the rest of the file
	if (!world.livingWorld().findCampaign("WOTRScenario001"))
	{
		const std::string file = "Data\\INI\\Campaigns\\RiskCampaign.ini", tutorial = "#include \"Scenarios\\WOTRTutorial.inc\"";
		std::vector<std::uint8_t> bytes;
		REQUIRE_MESSAGE(mount->fs->readFile(file, bytes, &err), err);
		const auto at = std::search(bytes.begin(), bytes.end(), tutorial.begin(), tutorial.end());
		REQUIRE(at != bytes.end());
		bytes.erase(bytes.begin(), at + (std::ptrdiff_t)tutorial.size()); // the #defines above it were read by the load
		INI ini(world.iniEnvironment());
		ini.loadMemory(file, bytes, INI_LOAD_OVERWRITE);
	}
	const LivingWorldStores &s = world.livingWorld();
	REQUIRE(s.findCampaign("WOTRScenario001"));
	GameSetup g;
	g.edition = kBfme2;
	g.campaign = "WOTRScenario001";
	g.seed = 7;
	setRankData(world, g);
	for (const char *faction : { "FactionMen", "FactionMordor", "FactionElves", "FactionIsengard", "FactionDwarves", "FactionWild" })
	{
		SetupSlot slot;
		slot.name = faction;
		slot.faction = faction;
		slot.team = (int)g.slots.size() % 2 + 1; // good and evil
		g.slots.push_back(slot);
	}
	std::vector<std::uint32_t> hashes[2];
	for (std::vector<std::uint32_t> &h : hashes)
	{
		LivingWorldLogic l(s, makeUnitInfoSource(world));
		l.enableRandomCallLog(true);
		REQUIRE_MESSAGE(l.start(g, &err), err);
		for (int p = 0; p < 6; ++p)
		{
			CAPTURE(p);
			CHECK(l.commandPointLimit(p) == 1500);
			CHECK(l.maxWorldCommandPoints(p) == 4500);
			CHECK(l.treasury(p) == 0);
			CHECK(l.incomePerTurn(p) == 0);
			// the AI template's seven ratios: 25 each, the heroes' 75, the fortress' 25: 225 in all
			const T::PlayerAI &ai = T::plan(l, p);
			const float scale = SimMath::divf32(1.0f, 225.0f);
			CHECK(ai.weight[AR_SOLDIER] == SimMath::mulf32(25.0f, scale));
			CHECK(ai.weight[AR_HERO] == SimMath::mulf32(75.0f, scale));
			CHECK(ai.weight[AR_SIEGE] == 0.0f);
			CHECK(ai.weight[AR_SUPPORT] == 0.0f);
			CHECK_FALSE(ai.bt.farmKey.empty());
			CHECK_FALSE(ai.bt.barracksKey.empty());
			CHECK_FALSE(ai.bt.armoryKey.empty());
			CHECK_FALSE(ai.bt.castleKey.empty());
		}
		for (int i = 0; i < 20 && !l.finished(); ++i)
		{
			l.update();
			h.push_back(l.stateHash());
		}
		CHECK(l.finished());
		CHECK(l.ai()->lookupMisses() == 0);
		for (const GameLogicRandom::Call &c : l.randomCalls())
		{
			if (c.file.find("LivingWorldAISupport") != std::string::npos)
			{
				REQUIRE(fromFolder(c.file, kBfme2));
			}
		}
		std::printf("bfme2 wotr retail: %zu turns played, %zu events\n", h.size(), l.events().size());
	}
	CHECK(hashes[0] == hashes[1]);
}
